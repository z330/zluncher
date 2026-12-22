#include "webman/webman_client.h"

#include <algorithm>
#include <chrono>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <unordered_set>
#include <map>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "net/http.h"
#include "pal/services.h"
#include "retro/retro_cores.h"
#include "store/sfo.h"
#include "webman/rom_identify.h"
#include "webman/webman_parser.h"

#ifdef LIB_PS3
#include <sys/process.h>
#endif

namespace webman {

namespace {

std::string to_lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool is_game_file(const std::string& path, GamePlatform hint) {
    if (hint == GamePlatform::ROM && is_bios_file(path)) return false;
    const size_t slash = path.find_last_of('/');
    const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    if (name.empty() || name[0] == '.') return false;
    const size_t dot = name.find_last_of('.');
    const std::string ext = dot == std::string::npos ? "" : to_lower(name.substr(dot));
    if (hint == GamePlatform::GameCube)
        return ext == ".iso" || ext == ".rvz" || ext == ".gcm" || ext == ".gcz" || ext == ".ciso";
    if (hint == GamePlatform::ROM) {
        if (ext == ".zip" || ext == ".7z" || ext == ".iso" || ext == ".chd" || ext == ".img" || ext == ".rom" ||
            ext == ".cue" || ext == ".bin" || ext == ".m3u" || ext == ".pbp") return true;
        return classify_path_platform("/" + name) == GamePlatform::ROM;
    }
    return ext == ".iso" || ext == ".bin" || ext == ".img" || ext == ".mdf" || ext == ".cso" || ext == ".cue";
}

// The data tracks of a .cue are part of that entry. In a folder that holds a whole system, only tracks named
// after the sheet are, so Mega Drive .bin games stay.
class CueTracks {
public:
    CueTracks(const std::string& dir, const std::vector<std::string>& files)
        : all_(system_for_folder(lib::file_name(dir)).empty()) {
        for (const auto& file : files) {
            const std::string low = to_lower(lib::file_name(file));
            if (lib::ends_with(low, ".cue")) stems_.push_back(low.substr(0, low.size() - 4));
        }
    }
    bool covers(const std::string& file) const {
        const std::string low = to_lower(lib::file_name(file));
        if (stems_.empty() || (!lib::ends_with(low, ".bin") && !lib::ends_with(low, ".img"))) return false;
        return all_ || std::any_of(stems_.begin(), stems_.end(),
                                   [&](const std::string& stem) { return lib::starts_with(low, stem); });
    }

private:
    bool all_;
    std::vector<std::string> stems_;
};

// Reads the start of a ROM whose name says nothing about its system.
// webMAN runs inside the XMB. When it stops answering, more requests only keep it (and the console) stuck,
// so after two silent ones nothing is sent for a minute.
std::atomic<int> g_silent{0};
std::atomic<int64_t> g_quiet_until{0};

lib::HttpResponse ask(const lib::HttpRequest& req) {
    const auto now = [] {
        return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    };
    if (now() < g_quiet_until) {
        lib::HttpResponse r;
        r.error = "webMAN is not answering";
        return r;
    }
    lib::HttpResponse r = lib::http_request(req);
    if (r.status > 0) g_silent = 0;
    else if (++g_silent >= 2) {
        g_silent = 0;
        g_quiet_until = now() + 60000;
        LOG("webman: no answer twice, leaving it alone for a minute");
    }
    return r;
}

constexpr int kMaxRemoteReads = 150;
void identify_unknown(const WebmanConfig& cfg, WebmanGameEntry& g, bool remote, int* reads) {
    if (g.platform != GamePlatform::ROM || !rom_system_is_guess(g.path)) return;
    std::string head;
    if (remote) {
        if (!reads || *reads >= kMaxRemoteReads) return;
        ++*reads;
        lib::HttpRequest req;
        req.url = base_url(cfg) + url_encode(g.path);
        req.timeout_seconds = cfg.timeout_s;
        req.max_bytes = kIdentifyBytes;
        req.headers.push_back({"Range", "bytes=0-" + std::to_string(kIdentifyBytes - 1)});
        const auto resp = ask(req);
        if (!resp.ok()) return;
        head = resp.body;
    } else if (FILE* f = lib::open_file(g.path, "rb")) {
        head.resize(kIdentifyBytes);
        head.resize(fread(&head[0], 1, head.size(), f));
        fclose(f);
    }
    const std::string system = identify_rom(head);
    if (system.empty()) return;
    LOG("rom scan: %s is %s by its header", g.path.c_str(), system.c_str());
    g.rom_system = system;
    g.emulator_core = system_core(system);
}

void scan_local_dir_recursive(const WebmanConfig& cfg, const std::string& dir, const std::string& mount_name, GamePlatform hint, int depth,
                              std::vector<WebmanGameEntry>& out, const ScanProgress& progress) {
    if (depth > 3) return;
    std::vector<lib::DirEntry> entries;
    if (!lib::list_dir(dir, entries)) return;
    std::vector<std::string> names;
    if (hint == GamePlatform::ROM)
        for (const auto& e : entries)
            if (!e.is_dir) names.push_back(e.name);
    const CueTracks tracks(dir, names);
    const auto redundant = redundant_dumps(names);
    for (const auto& e : entries) {
        if (e.name.empty() || e.name[0] == '.') continue;
        const std::string full = lib::join_path(dir, e.name);
        if (e.is_dir) {
            if (hint == GamePlatform::PS3 && (lib::file_exists(lib::join_path(full, "PS3_GAME/PARAM.SFO")) ||
                                              lib::file_exists(lib::join_path(full, "PARAM.SFO")))) {
                WebmanGameEntry g;
                g.path = full;
                g.mount = mount_name;
                g.title = e.name;
                g.platform = GamePlatform::PS3;
                g.launch_kind = LaunchKind::WebmanMountAndPlay;
                g.is_folder = true;
                std::string sfo_bytes;
                const std::string sfo_path = lib::file_exists(lib::join_path(full, "PS3_GAME/PARAM.SFO"))
                                                 ? lib::join_path(full, "PS3_GAME/PARAM.SFO")
                                                 : lib::join_path(full, "PARAM.SFO");
                if (lib::read_file(sfo_path, sfo_bytes, 256 * 1024)) {
                    const std::string t = store::sfo_string(sfo_bytes, "TITLE");
                    const std::string tid = store::sfo_string(sfo_bytes, "TITLE_ID");
                    const std::string ver = store::sfo_string(sfo_bytes, "APP_VER");
                    if (!t.empty()) g.title = t;
                    if (!tid.empty()) g.id = tid;
                    if (!ver.empty()) g.version = ver;
                }
                if (g.id.empty()) g.id = extract_title_id(e.name);
                const std::string icon = lib::join_path(full, "PS3_GAME/ICON0.PNG");
                if (lib::file_exists(icon)) g.cover_url = icon;
                const std::string pic = lib::join_path(full, "PS3_GAME/PIC1.PNG");
                if (lib::file_exists(pic)) g.backdrop_url = pic;
                out.push_back(std::move(g));
            } else {
                scan_local_dir_recursive(cfg, full, mount_name, hint, depth + 1, out, progress);
            }
        } else if (is_game_file(full, hint) && !tracks.covers(e.name) && !redundant.count(e.name)) {
            WebmanGameEntry g;
            g.path = full;
            g.mount = mount_name;
            g.title = title_from_filename(full);
            g.id = extract_title_id(e.name);
            g.size_bytes = e.size;
            g.platform = classify_path_platform(full, &g.rom_system, &g.emulator_core);
            if (is_rom_collection(full, g.rom_system, g.size_bytes)) continue;
            identify_unknown(cfg, g, false, nullptr);
            if (hint == GamePlatform::GameCube || (g.platform == GamePlatform::Other && hint != GamePlatform::Other)) g.platform = hint;
            g.is_iso = hint != GamePlatform::ROM;
            g.launch_kind =
                g.platform == GamePlatform::ROM ? LaunchKind::RetroArchCore : LaunchKind::WebmanMountAndPlay;
            out.push_back(std::move(g));
        }
        if (progress && (out.size() % 100) == 0) progress("Scanning " + mount_name, out.size());
    }
}

void scan_installed_pkg_games(const std::string& game_dir, std::vector<WebmanGameEntry>& out,
                              const ScanProgress& progress) {
    std::vector<lib::DirEntry> entries;
    if (!lib::list_dir(game_dir, entries)) return;
    for (const auto& e : entries) {
        if (!e.is_dir || e.name.empty() || e.name[0] == '.') continue;
        const std::string full = lib::join_path(game_dir, e.name);
        const std::string sfo_path = lib::join_path(full, "PARAM.SFO");
        std::string sfo_bytes;
        if (!lib::read_file(sfo_path, sfo_bytes, 256 * 1024)) continue;
        const std::string cat = store::sfo_string(sfo_bytes, "CATEGORY");
        if (cat == "GD" || cat == "AC") continue;

        const std::string tid = store::sfo_string(sfo_bytes, "TITLE_ID");
        const std::string title = store::sfo_string(sfo_bytes, "TITLE");
        WebmanGameEntry g;
        g.id = !tid.empty() ? tid : e.name;
        g.title = !title.empty() ? title : e.name;
        g.version = store::sfo_string(sfo_bytes, "APP_VER");
        g.path = full;
        g.mount = "dev_hdd0";
        g.is_installed_pkg = true;
        g.launch_kind = LaunchKind::LocalEboot;
        g.platform = classify_path_platform(full + "/" + g.title);
        if (tid == "SCZG00001") g.platform = GamePlatform::Emulator;
        else if (cat == "2P" || cat == "2G") g.platform = GamePlatform::PS2;
        else if (cat == "1P") g.platform = GamePlatform::PS1;
        else if (cat == "PE" || cat == "MN") g.platform = GamePlatform::PSP;
        else if (g.platform == GamePlatform::Other) g.platform = GamePlatform::PS3;

        const std::string icon = lib::join_path(full, "ICON0.PNG");
        if (lib::file_exists(icon)) g.cover_url = icon;
        const std::string pic = lib::join_path(full, "PIC1.PNG");
        if (lib::file_exists(pic)) g.backdrop_url = pic;
        out.push_back(std::move(g));
        if (progress && (out.size() % 100) == 0) progress("Scanning installed titles", out.size());
    }
}

struct RemoteWalk {
    int reads = 0;            // file headers fetched, see identify_unknown
    bool incomplete = false;  // a folder could not be read
    bool down = false;        // webMAN stopped answering: leave the rest for the next sync
    std::vector<std::string> cut;  // folders with more files than webMAN lists
};

// webMAN lists as many files as fit in the memory it gets, and says nothing about the rest. The limit
// changes from one request to the next: 123, 369, 738 (steps of 123) and 788 were seen.
bool listing_looks_cut(size_t entries) { return entries == 788 || (entries && entries % 123 == 0); }

void scan_webman_dir_recursive(const WebmanConfig& cfg, const std::string& remote_dir, const std::string& mount_name,
                               GamePlatform hint, int depth, std::vector<WebmanGameEntry>& out,
                               const ScanProgress& progress, const std::unordered_set<std::string>* indexed = nullptr,
                               RemoteWalk* walk = nullptr) {
    if (walk && walk->down) return;
    if (depth > (hint == GamePlatform::ROM ? 5 : 2)) return;
    lib::HttpRequest req;
    req.url = base_url(cfg) + url_encode(remote_dir);
    req.timeout_seconds = hint == GamePlatform::ROM ? std::max(15, cfg.timeout_s) : cfg.timeout_s;
    req.max_bytes = 2 * 1024 * 1024;
    // After a few hundred requests webMAN can refuse connections for some seconds.
    if (hint == GamePlatform::ROM) req.retry = {5, 2000, 10000, 30};
    const lib::HttpResponse resp = ask(req);
    if (!resp.ok() || resp.body.empty()) {
        if (walk && resp.status <= 0) walk->down = true;
        if (hint == GamePlatform::ROM && resp.status != 404) {
            LOG("rom scan: %s failed (%s)", remote_dir.c_str(), lib::describe_failure(resp).c_str());
            if (walk) {
                walk->incomplete = true;
            }
        }
        return;
    }

    std::unordered_set<std::string> directories;
    std::unordered_map<std::string, uint64_t> sizes;
    auto children = parse_directory_html(resp.body, remote_dir, &directories, &sizes);
    if (hint == GamePlatform::ROM && walk && listing_looks_cut(children.size())) {
        for (int again = 0; again < 6; ++again) {
            if (pal::installed()) pal::clock().sleep_ms(700);
            const lib::HttpResponse more = ask(req);
            if (!more.ok()) break;
            const auto listed = parse_directory_html(more.body, remote_dir, &directories, &sizes);
            const size_t had = children.size();
            children.insert(children.end(), listed.begin(), listed.end());
            std::sort(children.begin(), children.end());
            children.erase(std::unique(children.begin(), children.end()), children.end());
            LOG("rom scan: %s listed %zu entries, asked again: %zu", remote_dir.c_str(), had, listed.size());
            if (!listing_looks_cut(children.size())) break;
        }
        if (listing_looks_cut(children.size())) walk->cut.push_back(remote_dir);
    }
    if (hint == GamePlatform::ROM && depth == 0) {
        // Index cartridge folders before large disc collections with one folder per game.
        const auto first = std::find(children.begin(), children.end(), remote_dir + "/3DO");
        if (first != children.end()) std::rotate(first, first + 1, children.end());
        LOG("rom scan: %s discovered %zu folders", remote_dir.c_str(), directories.size());
    }
    const auto before = out.size();
    const CueTracks tracks(remote_dir, hint == GamePlatform::ROM ? children : std::vector<std::string>());
    const auto redundant = redundant_dumps(hint == GamePlatform::ROM ? children : std::vector<std::string>());
    for (const std::string& child : children) {
        const bool dir = directories.count(child) || lib::file_name(child).find('.') == std::string::npos;
        if (!dir && is_game_file(child, hint)) {
            if (tracks.covers(child) || redundant.count(child)) continue;
            WebmanGameEntry g;
            g.path = child;
            g.mount = mount_name;
            g.title = title_from_filename(child);
            g.id = extract_title_id(child);
            g.platform = classify_path_platform(child, &g.rom_system, &g.emulator_core);
            const auto size = sizes.find(child);
            if (size != sizes.end()) g.size_bytes = size->second;
            if (is_rom_collection(child, g.rom_system, g.size_bytes)) {
                LOG("rom scan: %s is a whole set, not a game; unpack it to use it", child.c_str());
                continue;
            }
            identify_unknown(cfg, g, true, walk ? &walk->reads : nullptr);
            if (hint == GamePlatform::GameCube || (g.platform == GamePlatform::Other && hint != GamePlatform::Other)) g.platform = hint;
            g.is_iso = hint != GamePlatform::ROM;
            g.launch_kind =
                g.platform == GamePlatform::ROM ? LaunchKind::RetroArchCore : LaunchKind::WebmanMountAndPlay;
            out.push_back(std::move(g));
            if (progress && (out.size() % 100) == 0) progress("Scanning " + mount_name, out.size());
        } else if (dir) {
            if (indexed && indexed->count(child)) continue;
            scan_webman_dir_recursive(cfg, child, mount_name, hint, depth + 1, out, progress, indexed, walk);
        }
    }
    if (hint == GamePlatform::ROM && depth <= 1)
        LOG("rom scan: %s indexed=%zu links=%zu folders=%zu", remote_dir.c_str(),
            out.size() - before, children.size(), directories.size());
}

}  // namespace

void end_quiet_time() {
    g_silent = 0;
    g_quiet_until = 0;
}

std::string url_encode(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    static const char kHex[] = "0123456789ABCDEF";
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
            out.push_back((char)c);
        } else if (c == ' ') {
            out.append("%20");
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

std::string base_url(const WebmanConfig& cfg) {
    const std::string host = cfg.host.empty() ? "127.0.0.1" : cfg.host;
    if (cfg.port <= 0 || cfg.port == 80) return "http://" + host;
    return "http://" + host + ":" + std::to_string(cfg.port);
}

std::string mount_url(const WebmanConfig& cfg, const std::string& path) {
    std::string p = path;
    if (!p.empty() && p[0] != '/') p = "/" + p;
    return base_url(cfg) + "/mount_ps3" + url_encode(p);
}

std::string play_url(const WebmanConfig& cfg) { return base_url(cfg) + "/play.ps3"; }
std::string auto_play_url(const WebmanConfig& cfg) { return base_url(cfg) + "/wait.ps3?xmb;/wait.ps3?2;/play.ps3"; }
std::string play_title_url(const WebmanConfig& cfg, const std::string& title_id) {
    return base_url(cfg) + "/wait.ps3?xmb;/wait.ps3?2;/play.ps3?" + url_encode(title_id);
}
std::string unmount_url(const WebmanConfig& cfg) { return base_url(cfg) + "/mount.ps3?unmount"; }
std::string refresh_xml_url(const WebmanConfig& cfg) { return base_url(cfg) + "/refresh.ps3"; }
std::string cpursx_url(const WebmanConfig& cfg) { return base_url(cfg) + "/cpursx.ps3"; }

std::string fan_manual_url(const WebmanConfig& cfg, int percent) {
    const int p = std::clamp(percent, 20, 99);
    return base_url(cfg) + "/cpursx.ps3?fan=" + std::to_string(p);
}

std::string fan_auto_url(const WebmanConfig& cfg, int max_temp_c) {
    const int t = std::clamp(max_temp_c, 45, 85);
    return base_url(cfg) + "/cpursx.ps3?max=" + std::to_string(t);
}

std::string fan_syscon_url(const WebmanConfig& cfg) { return base_url(cfg) + "/cpursx.ps3?mode=0"; }

std::string popup_url(const WebmanConfig& cfg, const std::string& message) {
    return base_url(cfg) + "/popup.ps3?" + url_encode(message);
}

std::string restart_url(const WebmanConfig& cfg, bool hard) {
    return base_url(cfg) + (hard ? "/restart.ps3?hard" : "/restart.ps3");
}

std::string shutdown_url(const WebmanConfig& cfg) { return base_url(cfg) + "/shutdown.ps3"; }
std::string disable_syscalls_url(const WebmanConfig& cfg) { return base_url(cfg) + "/syscall.ps3?0"; }
std::string eject_url(const WebmanConfig& cfg) { return base_url(cfg) + "/eject.ps3"; }
std::string insert_url(const WebmanConfig& cfg) { return base_url(cfg) + "/insert.ps3"; }

WebmanVitals fetch_vitals(const WebmanConfig& cfg, std::string* error) {
    lib::HttpRequest req;
    req.url = cpursx_url(cfg);
    req.timeout_seconds = cfg.timeout_s;
    req.max_bytes = 512 * 1024;
    const lib::HttpResponse resp = ask(req);
    if (!resp.ok()) {
        if (error) *error = lib::describe_failure(resp);
        return WebmanVitals{};
    }
    WebmanVitals v = parse_cpursx_html(resp.body);
    if (pal::installed()) v.fetched_ms = pal::clock().now_ms();
    return v;
}

SetupForm fetch_setup(const WebmanConfig& cfg, std::string* error) {
    lib::HttpRequest req;
    req.url = base_url(cfg) + "/setup.ps3";
    req.timeout_seconds = std::max(10, cfg.timeout_s);
    req.max_bytes = 512 * 1024;
    const lib::HttpResponse resp = ask(req);
    SetupForm form;
    if (!resp.ok()) {
        if (error) *error = lib::describe_failure(resp);
        return form;
    }
    form = parse_setup_form(resp.body);
    if (!form.complete && error) *error = "webMAN sent only part of its settings. Load them again.";
    return form;
}

bool save_setup(const WebmanConfig& cfg, const SetupForm& form, std::string& error) {
    if (!form.complete) {
        error = "webMAN's settings are not fully loaded.";
        return false;
    }
    lib::HttpRequest req;
    req.url = base_url(cfg) + "/setup.ps3?" + setup_query(form);
    // webMAN reads at most 2047 bytes of a request, headers included, and would lose the settings after that.
    if (req.url.size() > 1600) {
        error = "These settings are too long for webMAN. Shorten a path.";
        return false;
    }
    req.timeout_seconds = std::max(10, cfg.timeout_s);
    req.max_bytes = 512 * 1024;
    const lib::HttpResponse resp = ask(req);
    if (!resp.ok()) {
        error = lib::describe_failure(resp);
        return false;
    }
    return true;
}

std::vector<WebmanMount> fetch_mounts(const WebmanConfig& cfg, const std::string& local_system_root) {
    std::vector<WebmanMount> mounts;
    std::unordered_set<std::string> seen;

    lib::HttpRequest req;
    req.url = base_url(cfg) + "/";
    req.timeout_seconds = cfg.timeout_s;
    req.max_bytes = 512 * 1024;
    const lib::HttpResponse resp = ask(req);
    if (resp.ok()) {
        for (auto& m : parse_mounts_html(resp.body)) {
            if (seen.insert(m.path).second) mounts.push_back(std::move(m));
        }
    }

    const char* local_checks[] = {"/dev_hdd0", "/dev_usb000", "/dev_usb001", "/dev_usb002", "/dev_usb003", "/dev_bdvd"};
    for (const char* mp : local_checks) {
        std::string check_path = local_system_root.empty() ? std::string(mp) : lib::join_path(local_system_root, mp + 1);
        if (lib::dir_exists(check_path) && seen.insert(mp).second) {
            WebmanMount m;
            m.path = mp;
            m.name = std::string(mp).substr(1);
            m.kind = std::string(mp).find("usb") != std::string::npos ? "usb"
                   : std::string(mp).find("bdvd") != std::string::npos ? "disc"
                                                                      : "hdd";
            m.available = true;
            lib::free_space(check_path, m.free_bytes);
            mounts.push_back(std::move(m));
        }
    }
    return mounts;
}

std::vector<WebmanGameEntry> scan_all_sources(const WebmanConfig& cfg, const std::string& local_system_root,
                                              const ScanProgress& progress, std::string* warning) {
    std::vector<WebmanGameEntry> all;
    std::unordered_set<std::string> seen_paths;

    auto add_unique = [&](std::vector<WebmanGameEntry>&& batch) {
        for (auto& g : batch) {
            if (g.path.empty()) continue;
            if (seen_paths.insert(g.path).second) all.push_back(std::move(g));
        }
    };

    if (progress) progress("Reading webMAN XML", 0);
    std::string mygames_xml;
    const std::string local_xml =
        local_system_root.empty() ? "/dev_hdd0/xmlhost/game_plugin/mygames.xml"
                                  : lib::join_path(local_system_root, "dev_hdd0/xmlhost/game_plugin/mygames.xml");
    if (lib::read_file(local_xml, mygames_xml, 16 * 1024 * 1024)) {
        add_unique(parse_mygames_xml(mygames_xml));
    } else {
        lib::HttpRequest req;
        req.url = base_url(cfg) + "/dev_hdd0/xmlhost/game_plugin/mygames.xml";
        req.timeout_seconds = cfg.timeout_s;
        req.max_bytes = 16 * 1024 * 1024;
        const lib::HttpResponse resp = ask(req);
        if (resp.ok()) add_unique(parse_mygames_xml(resp.body));
    }

    if (progress) progress("Reading webMAN games.html", all.size());
    {
        lib::HttpRequest req;
        req.url = base_url(cfg) + "/games.html";
        req.timeout_seconds = cfg.timeout_s;
        req.max_bytes = 16 * 1024 * 1024;
        const lib::HttpResponse resp = ask(req);
        if (resp.ok()) {
            add_unique(parse_games_html(resp.body, base_url(cfg)));
        } else if (all.empty() && warning) {
            *warning = "Could not reach webMAN at " + base_url(cfg) + " (" + lib::describe_failure(resp) + ")";
        }
    }

    struct Subdir {
        const char* dir;
        GamePlatform hint;
    };
    static const Subdir kSubdirs[] = {
        {"PS3ISO", GamePlatform::PS3}, {"GAMES", GamePlatform::PS3},   {"GAMEZ", GamePlatform::PS3},
        {"PS2ISO", GamePlatform::PS2}, {"PSXISO", GamePlatform::PS1},  {"PSPISO", GamePlatform::PSP},
        {"ROMS", GamePlatform::ROM},
    };

    bool scanned_cube = false;
    for (const std::string& mount : cfg.enabled_mounts) {
        if (!scanned_cube && lib::starts_with(mount, "/net")) {
            scanned_cube = true;
            if (lib::starts_with(cfg.gamecube_share, "/net") && cfg.gamecube_share.size() > 6) {
                std::vector<WebmanGameEntry> games;
                const auto mount = cfg.gamecube_share.substr(1, 4);
                if (progress) progress("Reading GameCube library", all.size());
                scan_webman_dir_recursive(cfg, cfg.gamecube_share, mount, GamePlatform::GameCube, 0, games, progress);
                // Prefer a PlayCube HDD copy to the same release over the network.
                games.erase(std::remove_if(games.begin(), games.end(), [&](const WebmanGameEntry& game) {
                    return seen_paths.count("/dev_hdd0/GCISO/" + lib::file_name(game.path)) != 0;
                }), games.end());
                add_unique(std::move(games));
            }
        }
        if (mount.empty()) continue;
        const std::string mname = mount[0] == '/' ? mount.substr(1) : mount;
        const std::string local_mount =
            local_system_root.empty() ? mount : lib::join_path(local_system_root, mname);

        if (lib::dir_exists(local_mount)) {
            if (progress) progress("Scanning " + mname, all.size());
            if (mname == "dev_hdd0") {
                std::vector<WebmanGameEntry> pkgs;
                scan_installed_pkg_games(lib::join_path(local_mount, "game"), pkgs, progress);
                add_unique(std::move(pkgs));
            }
            const auto gc = lib::join_path(local_mount, "GCISO");
            if (lib::dir_exists(gc) && mname != "dev_usb007") {
                std::vector<WebmanGameEntry> games;
                scan_local_dir_recursive(cfg, gc, mname, GamePlatform::GameCube, 0, games, progress);
                add_unique(std::move(games));
            }
            for (const auto& s : kSubdirs) {
                const std::string sub = lib::join_path(local_mount, s.dir);
                if (lib::dir_exists(sub)) {
                    std::vector<WebmanGameEntry> found;
                    scan_local_dir_recursive(cfg, sub, mname, s.hint, 0, found, progress);
                    add_unique(std::move(found));
                }
            }
        } else if (lib::starts_with(mount, "/net") || lib::starts_with(mount, "/dev_ntfs")) {
            if (progress) progress("Scanning remote " + mname, all.size());
            for (const auto& s : kSubdirs) {
                std::vector<WebmanGameEntry> found;
                std::unordered_set<std::string> indexed;
                if (s.hint == GamePlatform::PS1) {
                    for (const auto& g : all)
                        if (g.platform == s.hint && g.mount == mname)
                            indexed.insert(lib::parent_dir(g.path));
                }
                RemoteWalk walk;
                scan_webman_dir_recursive(cfg, mount + "/" + s.dir, mname, s.hint, 0, found, progress, &indexed, &walk);
                if (warning && walk.down) *warning = "webMAN stopped answering during the ROM scan. Sync again to get the rest.";
                else if (warning && walk.incomplete) *warning = "ROM scan incomplete on " + mname + ". See the diagnostic log.";
                else if (warning && !walk.cut.empty())
                    *warning = "webMAN lists only part of " + walk.cut[0] + ". Split it into smaller folders, such as A-M and N-Z.";
                add_unique(std::move(found));
            }
        }
    }

    std::map<std::pair<std::string, std::string>, size_t> rom_counts;
    for (const auto& g : all) {
        if (g.platform == GamePlatform::ROM) ++rom_counts[{g.mount, g.rom_system}];
    }
    for (const auto& [system, count] : rom_counts)
        LOG("rom index: %s / %s = %zu", system.first.c_str(), system.second.c_str(), count);
    LOG("webman: scan complete, %zu total unique titles", all.size());
    return all;
}

bool send_command_with_timeout(const WebmanConfig& cfg, const std::string& url, int timeout_s, std::string& error) {
    lib::HttpRequest req;
    req.url = url;
    req.timeout_seconds = timeout_s;
    req.max_bytes = 512 * 1024;
    const lib::HttpResponse resp = ask(req);
    if (!resp.ok()) {
        error = lib::describe_failure(resp);
        return false;
    }
    return true;
}

bool send_command(const WebmanConfig& cfg, const std::string& url, std::string& error) {
    return send_command_with_timeout(cfg, url, cfg.timeout_s, error);
}

namespace {

// webMAN answers 200 even when a mount fails; the reason is only in the page text.
bool mount_reported_failure(const std::string& body, std::string& reason) {
    std::string low = body;
    for (char& c : low) c = (char)tolower((unsigned char)c);
    static const char* const kMarkers[] = {"not found", "mount failed", "error mounting", "cannot mount", "invalid path"};
    for (const char* m : kMarkers) {
        if (low.find(m) != std::string::npos) {
            reason = m;
            return true;
        }
    }
    return false;
}

bool mount_game(const WebmanConfig& cfg, const std::string& path, std::string& error) {
    lib::HttpRequest req;
    req.url = mount_url(cfg, path);
    req.timeout_seconds = std::max(cfg.timeout_s, 10);  // ISO mounts over /net can be slow
    req.max_bytes = 512 * 1024;
    const lib::HttpResponse resp = ask(req);
    if (!resp.ok()) {
        error = lib::describe_failure(resp);
        return false;
    }
    std::string reason;
    if (mount_reported_failure(resp.body, reason)) {
        error = "webMAN: " + reason;
        return false;
    }
    return true;
}

bool supports_auto_play(const WebmanGameEntry& game) {
    if (game.launch_kind != LaunchKind::WebmanMountAndPlay) return false;
    switch (game.platform) {
        case GamePlatform::PS3:
        case GamePlatform::PS2:
        case GamePlatform::PS1:
        case GamePlatform::PSP: return true;
        default: return false;
    }
}

}

// webMAN runs the chain by itself: it waits for the XMB to come back after we exit, gives it 2 s to settle, then
// starts the game. The short timeout keeps us from waiting on webMAN while it waits on us; a timeout is expected,
// a refused connection is not (nothing is queued then, and leaving would be pointless).
static bool queue_from_xmb(const WebmanConfig&, const std::string& url, const std::string& title, std::string& message,
                           bool* exit_to_xmb) {
    lib::HttpRequest req;
    req.url = url;
    req.timeout_seconds = 1;
    req.max_bytes = 4096;
    LOG("webman: queue %s", url.c_str());
    const lib::HttpResponse resp = lib::http_request(req);
    if (resp.status < 0 && lib::starts_with(resp.error, "Could not connect to")) {
        LOG("webman: queue failed: %s", resp.error.c_str());
        message = "webMAN is not answering, so " + title + " cannot be started.";
        return false;
    }
    if (exit_to_xmb) *exit_to_xmb = true;
    message = "Returning to the XMB to start " + title;
    return true;
}

bool launch_game(const WebmanConfig& cfg, const WebmanGameEntry& game, std::string& message, bool* exit_to_xmb) {
    std::string err;
    if (game.platform == GamePlatform::GameCube) {
        const std::string player = "/dev_hdd0/game/SCZG00001/USRDIR/EBOOT.BIN";
        if (!lib::file_exists(player)) {
            message = "PlayCube (SCZG00001) is missing.";
            return false;
        }
        if (lib::starts_with(game.path, "/net")) {
            if (!lib::starts_with(game.path, cfg.gamecube_share + "/")) {
                message = "GameCube source changed. Sync the library.";
                return false;
            }
            if (!lib::file_exists("/dev_usb007/GCISO/" + lib::file_name(game.path))) {
                message = "Prepare the selected game for PlayCube first.";
                return false;
            }
        }
#ifdef LIB_PS3
        const char* argv[] = {player.c_str(), nullptr};
        sysProcessExitSpawn2(player.c_str(), argv, nullptr, nullptr, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
#endif
        message = "Open PlayCube from XMB and choose " + game.title;
        return false;
    }
    if (game.launch_kind == LaunchKind::RetroArchCore) {
        return retro::launch_rom(cfg.retroarch_title_id, game.rom_system, game.emulator_core,
                                 game.path, message, cfg.ps_quit_returns);
    }

    if (game.launch_kind == LaunchKind::LocalEboot) {
        // A program cannot start a store title itself (NPDRM), so webMAN does it from the XMB once ZLuncher is gone.
        if (game.platform == GamePlatform::PS1 || game.platform == GamePlatform::PS2 || game.platform == GamePlatform::PSP) {
            message = std::string(platform_name(game.platform)) + " titles from the store start only from the XMB, under Game.";
            return false;
        }
        return queue_from_xmb(cfg, play_title_url(cfg, lib::file_name(game.path)), game.title, message, exit_to_xmb);
    }

    if (game.path.empty()) {
        message = "Game has no path. Sync the library.";
        return false;
    }
    if (!mount_game(cfg, game.path, err)) {
        message = "webMAN mount failed: " + err;
        return false;
    }
    if (cfg.auto_play_after_mount && supports_auto_play(game)) {
        if (!queue_from_xmb(cfg, auto_play_url(cfg), game.title, message, exit_to_xmb))
            message = "Mounted " + game.title + " - start it from the XMB (auto-play failed)";
        return true;
    }
    message = "Mounted " + game.title + " via webMAN";
    return true;
}

static std::string cover_system_name(const WebmanGameEntry& game) {
    if (game.platform == GamePlatform::GameCube) return "Nintendo - GameCube";
    if (game.platform == GamePlatform::PS1) return "Sony - PlayStation";
    if (game.platform == GamePlatform::PS2) return "Sony - PlayStation 2";
    if (game.platform == GamePlatform::PSP) return "Sony - PlayStation Portable";
    if (const auto* rsys = retro::find_system(game.rom_system)) return rsys->libretro_db;
    return "";
}

std::string cover_repository(const WebmanGameEntry& game) {
    return lib::replace_all(cover_system_name(game), " ", "_");
}

std::vector<std::string> cover_candidates(const WebmanConfig& cfg, const WebmanGameEntry& game) {
    std::vector<std::string> urls;
    if (cfg.art_source == 3) return urls;
    if (!game.cover_url.empty() && cfg.art_source == 0) {
        if (lib::starts_with(game.cover_url, "http://") || lib::starts_with(game.cover_url, "https://")) {
            urls.push_back(game.cover_url);
        } else if (game.cover_url[0] == '/') {
            if (!lib::file_exists(game.cover_url)) {
                urls.push_back(base_url(cfg) + url_encode(game.cover_url));
            }
        }
    }

    if (!game.id.empty() && game.platform == GamePlatform::PS3) {
        urls.push_back("https://art.gametdb.com/ps3/cover/US/" + game.id + ".jpg");
        urls.push_back("https://art.gametdb.com/ps3/cover/EN/" + game.id + ".jpg");
        urls.push_back("https://art.gametdb.com/ps3/cover/JA/" + game.id + ".jpg");
    }

    const std::string sys = cover_repository(game);
    if (!sys.empty() && !game.title.empty()) {
        std::string clean = game.title;
        if (clean.find('/') != std::string::npos && game.platform == GamePlatform::PS1)
            clean = lib::file_name(clean);
        const size_t br = clean.find(" [");
        if (br != std::string::npos) clean = clean.substr(0, br);
        const std::string& repo = sys;
        const std::string root = "https://raw.githubusercontent.com/libretro-thumbnails/" + repo + "/master/Named_Boxarts/";
        clean = lib::trim(clean);
        for (char& ch : clean)
            if (std::string("&*/:`<>?\\|").find(ch) != std::string::npos) ch = '_';
        const size_t first = urls.size();
        const std::string filename = title_from_filename(game.path);
        if (game.platform == GamePlatform::ROM && !filename.empty()) {
            std::string exact = filename;
            for (char& ch : exact)
                if (std::string("&*/:`<>?\\|").find(ch) != std::string::npos) ch = '_';
            if (exact != clean) urls.push_back(root + url_encode(exact) + ".png");
        }
        const size_t paren = clean.find(" (");
        if (paren == std::string::npos) {
            urls.push_back(root + url_encode(clean + " (USA)") + ".png");
            urls.push_back(root + url_encode(clean + " (World)") + ".png");
            urls.push_back(root + url_encode(clean + " (Europe)") + ".png");
            if (game.rom_system == "3DO")
                urls.push_back(root + url_encode(clean + " (USA, Europe)") + ".png");
        }
        urls.push_back(root + url_encode(clean) + ".png");
        const auto rev = clean.find(" (Rev ");
        if (rev != std::string::npos) urls.push_back(root + url_encode(clean.substr(0, rev)) + ".png");
        if (paren != std::string::npos) {
            const std::string base = lib::trim(clean.substr(0, paren));
            if (!base.empty()) urls.push_back(root + url_encode(base + " (USA)") + ".png");
        }
        if (cfg.art_source == 2) {
            for (size_t i = first; i < urls.size(); ++i)
                urls[i] = "https://cdn.jsdelivr.net/gh/libretro-thumbnails/" + repo +
                          "@master/Named_Boxarts/" + urls[i].substr(root.size());
        }
    }
    return urls;
}

}
