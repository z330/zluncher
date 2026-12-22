#ifdef LIB_PS3
#include "platform/live_log.h"
#endif
#include "launcher/launcher.h"
#include "launcher/cover_names.h"
#include "launcher/webman_return.h"
#include "retro/emulator_store.h"
#include "retro/retro_cores.h"
#include "webman/rom_identify.h"

#include <atomic>
#include <chrono>
#include <unordered_set>
#include <thread>
#include <algorithm>
#include <cctype>
#include <unordered_map>
#include "core/text.h"
#include "gfx/image.h"
#include "gfx/image_cache.h"

#include "core/fs.h"
#include "core/json.h"
#include "core/log.h"
#include "core/redraw.h"
#include "core/worker.h"
#include "net/http.h"
#include "pal/services.h"
#include "webman/webman_client.h"
#include "webman/webman_parser.h"

namespace launcher {

namespace {
LauncherService g_service;
uint64_t fnv1a_64(const std::string& s);
bool looks_like_image(const std::string& bytes);
}

LauncherService& service() { return g_service; }

std::string LauncherService::db_path() const { return lib::join_path(data_root_, "zluncher.db"); }

void LauncherService::init(const std::string& data_root, const std::string& local_system_root) {
    data_root_ = data_root;
    const auto shots = lib::join_path(data_root, "Screenshots");
    lib::make_dirs(shots);
    gfx::image_set_fetcher([this, shots](const std::string& url, std::string& bytes) {
        const auto at = url.find("/Named_Snaps/");
        if (at == std::string::npos) return false;
        const auto path = lib::join_path(shots, std::to_string(fnv1a_64(url)) + ".png");
        if (lib::read_file(path, bytes, 2 * 1024 * 1024) && looks_like_image(bytes)) return true;
        if (config().art_source == 3) return false;
        lib::HttpRequest req;
        req.url = url;
        req.max_bytes = 2 * 1024 * 1024;
        req.timeout_seconds = 10;
        auto response = lib::http_request(req);
        if (!response.ok() || !looks_like_image(response.body)) return false;
        bytes = std::move(response.body);
        return lib::write_file_atomic(path, bytes);
    });
    local_system_root_ = local_system_root == "/dev_hdd0" ? "" : local_system_root;

    std::string cfg_text;
    if (lib::read_file(lib::join_path(data_root_, "zluncher.json"), cfg_text, 1024 * 1024)) {
        bool ok = false;
        const lib::Json j = lib::Json::parse(cfg_text, &ok);
        if (ok && j.is_object()) {
            std::lock_guard<std::mutex> lock(cfg_mu_);
            if (j.has("host")) cfg_.host = j["host"].str("127.0.0.1");
            if (j.has("port")) cfg_.port = (int)j["port"].integer(80);
            if (j.has("timeout_s")) cfg_.timeout_s = (int)j["timeout_s"].integer(6);
            if (j.has("vitals_poll_ms")) cfg_.vitals_poll_ms = (int)j["vitals_poll_ms"].integer(5000);
            if (j.has("auto_play_after_mount")) cfg_.auto_play_after_mount = j["auto_play_after_mount"].boolean(true);
            const auto source = j["art_source"].integer(0);
            if (source >= 0 && source <= 3) cfg_.art_source = (int)source;
            if (j.has("gamecube_share")) cfg_.gamecube_share = j["gamecube_share"].str();
            if (j.has("retroarch_title_id")) cfg_.retroarch_title_id = j["retroarch_title_id"].str("SSNE10000");
            cfg_.emulator_source = j["emulator_source"].str();
            cfg_.return_after_games = j["return_after_games"].boolean(false);
            cfg_.ps_quit_returns = j["ps_quit_returns"].boolean(false);
            cfg_.cache_total_gb = (int)std::clamp<int64_t>(j["cache_total_gb"].integer(0), 0, 4000);
            for (const auto& limit : j["cache_gb"].members())
                cfg_.cache_gb[limit.first] = (int)std::clamp<int64_t>(limit.second.integer(1), 0, 4000);
            if (j["enabled_mounts"].is_array()) {
                cfg_.enabled_mounts.clear();
                for (const auto& m : j["enabled_mounts"].items()) {
                    const std::string s = m.str();
                    if (!s.empty()) cfg_.enabled_mounts.push_back(s);
                }
            }
        }
    }

    std::string resume;
    const auto resume_file = lib::join_path(data_root_, "resume.txt");
    if (lib::read_file(resume_file, resume, 4096)) {
        const auto lines = lib::split(resume, '\n');
        if (lines.size() >= 2) resume_ = {lines[0], lines[1]};
        lib::remove_file(resume_file);
    }
    const auto assets = pal::installed() && pal::services().storage ? pal::services().storage->assets_root() : "";
    if (!assets.empty()) retro::emulator_store().load(assets, retro::own_cores_dir());

    if (db_.load(db_path())) {
        LOG("zluncher: loaded %zu titles from local database", db_.count());
        if (!resume_.tab.empty()) {
            // Back from a game: webMAN is busy with the change of program, and nothing here is new.
            LOG("zluncher: back from a game, no sync; covers go on in a minute");
            covers_at_ms_ = (pal::installed() ? pal::clock().now_ms() : 0) + 60 * 1000;
        } else if (!lib::file_exists(lib::join_path(data_root_, "rom-index-v3"))) {
            LOG("rom index: refreshing the existing library for the scanner update");
            sync_library_async();
        } else if (db_.count() && config().art_source != 3) {
            download_covers_async();
        }
    } else {
        LOG("zluncher: no existing database yet at %s", db_path().c_str());
    }
}

void LauncherService::shutdown() { cancel_cover_download(); db_.save(db_path()); }

webman::WebmanConfig LauncherService::config() const {
    std::lock_guard<std::mutex> lock(cfg_mu_);
    return cfg_;
}

void LauncherService::set_config(const webman::WebmanConfig& cfg) {
    {
        std::lock_guard<std::mutex> lock(cfg_mu_);
        cfg_ = cfg;
    }
    save_config();
}

void LauncherService::save_config() const {
    webman::WebmanConfig c = config();
    lib::Json j = lib::Json::object();
    j.set("host", c.host);
    j.set("port", c.port);
    j.set("timeout_s", c.timeout_s);
    j.set("vitals_poll_ms", c.vitals_poll_ms);
    j.set("auto_play_after_mount", c.auto_play_after_mount);
    j.set("art_source", c.art_source);
    j.set("gamecube_share", c.gamecube_share);
    j.set("retroarch_title_id", c.retroarch_title_id);
    j.set("emulator_source", c.emulator_source);
    j.set("return_after_games", c.return_after_games);
    j.set("ps_quit_returns", c.ps_quit_returns);
    j.set("cache_total_gb", c.cache_total_gb);
    lib::Json limits = lib::Json::object();
    for (const auto& limit : c.cache_gb) limits.set(limit.first, limit.second);
    j.set("cache_gb", std::move(limits));
    lib::Json mounts = lib::Json::array();
    for (const auto& m : c.enabled_mounts) mounts.push(m);
    j.set("enabled_mounts", std::move(mounts));
    lib::write_file_atomic(lib::join_path(data_root_, "zluncher.json"), j.dump(true));
}

webman::WebmanVitals LauncherService::vitals() const {
    std::lock_guard<std::mutex> lock(vitals_mu_);
    return vitals_;
}

void LauncherService::poll_vitals_if_due(bool force) {
    const uint64_t now = pal::installed() ? pal::clock().now_ms() : 0;
    const webman::WebmanConfig c = config();
    if (covers_at_ms_ && now >= covers_at_ms_ && !exiting_for_launch_) {
        covers_at_ms_ = 0;
        if (db_.count() && c.art_source != 3) start_cover_download(false);
    }
    {
        std::lock_guard<std::mutex> lock(vitals_mu_);
        if (!force && last_vitals_poll_ms_ != 0 && now >= last_vitals_poll_ms_ &&
            now - last_vitals_poll_ms_ < (uint64_t)std::max(1500, c.vitals_poll_ms)) {
            return;
        }
    }
    if (vitals_in_flight_.exchange(true)) return;

    lib::run_async([this, c, now] {
        std::string err;
        webman::WebmanVitals v = webman::fetch_vitals(c, &err);
        {
            std::lock_guard<std::mutex> lock(vitals_mu_);
            last_vitals_poll_ms_ = now;
            if (v.reachable) vitals_ = std::move(v);
            else vitals_.reachable = false;
        }
        vitals_in_flight_ = false;
        lib::request_redraw();
    });
}

std::vector<webman::WebmanMount> LauncherService::mounts() const {
    std::lock_guard<std::mutex> lock(vitals_mu_);
    return mounts_;
}

void LauncherService::refresh_mounts_async() {
    if (mounts_in_flight_.exchange(true)) return;
    const webman::WebmanConfig c = config();
    const std::string sys_root = local_system_root_;
    lib::run_async([this, c, sys_root] {
        auto m = webman::fetch_mounts(c, sys_root);
        {
            std::lock_guard<std::mutex> lock(vitals_mu_);
            mounts_ = std::move(m);
        }
        mounts_in_flight_ = false;
        lib::request_redraw();
    });
}

SyncStatus LauncherService::sync_status() const {
    std::lock_guard<std::mutex> lock(sync_mu_);
    return sync_;
}

bool LauncherService::sync_library_async(bool prune_missing) {
    if (cover_status().running) return false;
    {
        std::lock_guard<std::mutex> lock(sync_mu_);
        if (sync_.running) return false;
        sync_.running = true;
        sync_.stage = "Connecting to webMAN...";
        sync_.found = 0;
        sync_.last_error.clear();
    }

    const webman::WebmanConfig c = config();
    const std::string sys_root = local_system_root_;
    const std::string dbp = db_path();
    const uint64_t now = pal::installed() ? pal::clock().now_ms() : 0;

    lib::run_async([this, c, sys_root, dbp, now, prune_missing] {
        std::string warn;
        auto found = webman::scan_all_sources(
            c, sys_root,
            [this](const std::string& stage, size_t count) {
                std::lock_guard<std::mutex> lock(sync_mu_);
                sync_.stage = stage;
                sync_.found = count;
                lib::request_redraw();
            },
            &warn);

        db_.merge_scan(std::move(found), now, prune_missing && warn.empty());
        // One try: an incomplete scan is reported, and Sync library does the rest.
        if (db_.save(dbp))
            lib::write_file_atomic(lib::join_path(data_root_, "rom-index-v3"), "3\n");

        {
            std::lock_guard<std::mutex> lock(sync_mu_);
            sync_.running = false;
            sync_.found = db_.count();
            sync_.stage = "Complete";
            sync_.last_error = warn;
        }
        lib::request_redraw();
        install_needed_emulators();
        start_cover_download(true);
    });
    return true;
}

namespace {

uint64_t fnv1a_64(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

bool looks_like_image(const std::string& bytes) {
    if (bytes.size() < 16) return false;
    int w = 0, h = 0;
    return gfx::image_dimensions(bytes, w, h) && w > 0 && h > 0 && int64_t(w) * h <= 2304000;
}

// A DS card names its game in the header, which GameTDB files covers under.
std::string nds_id(const webman::WebmanConfig& cfg, const std::string& path) {
    std::string head;
    if (lib::ends_with(path, ".zip")) return "";
    if (lib::starts_with(path, "/net")) {
        lib::HttpRequest req;
        req.url = webman::base_url(cfg) + webman::url_encode(path);
        req.headers.push_back({"Range", "bytes=0-511"});
        req.max_bytes = 512;
        req.timeout_seconds = cfg.timeout_s;
        head = lib::http_request(req).body;
    } else if (FILE* f = lib::open_file(path, "rb")) {
        head.resize(512);
        head.resize(fread(&head[0], 1, head.size(), f));
        fclose(f);
    }
    return webman::nds_game_code(head);
}

std::string boxart_url(int source, const std::string& repository, const std::string& name) {
    const std::string root = source == 2 ?
        "https://cdn.jsdelivr.net/gh/libretro-thumbnails/" + repository + "@master/" :
        "https://raw.githubusercontent.com/libretro-thumbnails/" + repository + "/master/";
    return root + "Named_Boxarts/" + lib::url_encode(name) + ".png";
}

}  // namespace

CoverDownloadStatus LauncherService::cover_status() const {
    std::lock_guard<std::mutex> lock(cover_mu_);
    return cover_dl_;
}

void LauncherService::cancel_cover_download() {
    std::lock_guard<std::mutex> lock(cover_mu_);
    cover_pending_ = false;
    cover_cancel_ = true;
}

bool LauncherService::download_covers_async(bool retry_missing) {
    if (retry_missing && !cover_status().running) lib::remove_file(lib::join_path(data_root_, "covers-missing.txt"));
    return start_cover_download(false);
}

bool LauncherService::start_cover_download(bool after_sync) {
    if (sync_status().running) return false;
    {
        std::lock_guard<std::mutex> lock(cover_mu_);
        if (cover_dl_.running) {
            if (after_sync) cover_pending_ = true;
            return false;
        }
        cover_dl_.running = true;
        cover_dl_.done = 0;
        cover_dl_.total = 0;
        cover_dl_.downloaded = 0;
        cover_dl_.cancelled = false;
        cover_cancel_ = false;
    }

    const std::string covers_dir = lib::join_path(data_root_, "Covers");
    lib::make_dirs(covers_dir);
    const webman::WebmanConfig cfg = config();
    const std::string dbp = db_path();

    const auto assets = pal::installed() && pal::services().storage ? pal::services().storage->assets_root() : "";
    const auto indices_dir = assets.empty() ? "" : lib::join_path(assets, "covers");
    lib::run_async([this, covers_dir, cfg, dbp, indices_dir] {
        // Keep only indices in the queue. Each worker owns one response at a time.
        std::vector<size_t> queue;
        std::vector<std::pair<std::string, size_t>> roms;
        // Games no source has a cover for. They are not asked for again, so a stopped download goes on where it was.
        const auto missing_file = lib::join_path(data_root_, "covers-missing.txt");
        std::unordered_set<std::string> known_missing;
        {
            std::string text;
            if (lib::read_file(missing_file, text, 4 * 1024 * 1024))
                for (auto& line : lib::split(text, '\n'))
                    if (!line.empty()) known_missing.insert(std::move(line));
        }
        std::mutex missing_mu;
        std::string new_missing;
        const auto cover_key = [](const webman::WebmanGameEntry& g) { return std::to_string(fnv1a_64(g.path + g.title)); };
        size_t cached_count = 0, no_source = 0;
        const auto cached = [&covers_dir](const webman::WebmanGameEntry& g) {
            const auto key = (g.platform == webman::GamePlatform::ROM || g.id.empty()) ? std::to_string(fnv1a_64(g.path)) : g.id;
            return lib::join_path(covers_dir, key + ".img");
        };
        const size_t n = db_.count();
        for (size_t i = 0; i < n && !cover_cancel_; ++i) {
            webman::WebmanGameEntry g;
            if (!db_.get(i, g)) continue;
            if (!g.cover_url.empty() && g.cover_url[0] == '/' && lib::file_exists(g.cover_url)) {
                ++cached_count;
                continue;
            }

            const auto local_path = cached(g);
            if (lib::file_exists(local_path)) {
                db_.set_cover_url(i, local_path, g.path);
                ++cached_count;
                continue;
            }
            if (known_missing.count(cover_key(g))) { ++no_source; continue; }
            auto urls = webman::cover_candidates(cfg, g);
            if (urls.empty() && !g.cover_url.empty() && g.cover_url.front() == '/') db_.set_cover_url(i, "", g.path);
            if (urls.empty()) ++no_source;
            else if (g.platform == webman::GamePlatform::ROM) roms.emplace_back(g.rom_system, i);
            else queue.push_back(i);
        }

        std::sort(roms.begin(), roms.end());
        std::vector<size_t> other = std::move(queue);
        queue.clear();
        queue.reserve(roms.size() + other.size());
        for (const auto& rom : roms) queue.push_back(rom.second);
        queue.insert(queue.end(), other.begin(), other.end());
        LOG("covers: start queued=%zu ROMs=%zu cached=%zu no-source=%zu provider=%d",
            queue.size(), roms.size(), cached_count, no_source, cfg.art_source);
        std::atomic<size_t> misses{0};
        {
            std::lock_guard<std::mutex> lock(cover_mu_);
            cover_dl_.total = queue.size();
        }
        lib::request_redraw();

        if (!queue.empty()) {
            std::atomic<size_t> next_idx{0};
            constexpr int kThreads = 3;  // they mostly wait for the network
            std::vector<std::thread> workers;
            workers.reserve(kThreads);

            for (int t = 0; t < kThreads; ++t) {
                workers.emplace_back([&] {
                    CoverNames art_names(indices_dir);
                    while (!cover_cancel_) {
                        const size_t qi = next_idx.fetch_add(1);
                        if (qi >= queue.size()) break;
                        const size_t index = queue[qi];
                        webman::WebmanGameEntry game;
                        if (!db_.get(index, game)) continue;
                        const auto local_path = cached(game);
                        bool got = false;
                        auto urls = webman::cover_candidates(cfg, game);
                        const auto repo = webman::cover_repository(game);
                        const auto match = urls.empty() ? "" : art_names.match(repo, game);
                        if (!match.empty()) {
                            const auto url = boxart_url(cfg.art_source, repo, match);
                            urls.erase(std::remove(urls.begin(), urls.end(), url), urls.end());
                            urls.insert(urls.begin(), url);
                            // Some games have no box scan but do have their title screen.
                            urls.push_back(lib::replace_all(url, "/Named_Boxarts/", "/Named_Titles/"));
                        }
                        if (game.rom_system == "NDS" && !urls.empty()) {
                            const auto id = nds_id(cfg, game.path);
                            if (!id.empty())
                                for (const char* region : {"US", "EN", "JA"})
                                    urls.push_back("https://art.gametdb.com/ds/cover/" + std::string(region) + "/" + id + ".jpg");
                        }
                        long status = 0;
                        int attempts = 0;
                        for (size_t attempt = 0; attempt < urls.size() && !cover_cancel_; ++attempt) {
                            lib::HttpRequest req;
                            req.url = urls[attempt];
                            req.timeout_seconds = 6;
                            req.max_bytes = 2 * 1024 * 1024;
                            auto resp = lib::http_request(req);
                            ++attempts;
                            status = resp.status;
                            if (resp.ok() && !looks_like_image(resp.body) && resp.body.size() < 384 &&
                                req.url.find("/Named_Boxarts/") != std::string::npos) {
                                auto alias = lib::trim(resp.body);
                                if (lib::starts_with(alias, "./")) alias.erase(0, 2);
                                if (lib::ends_with(alias, ".png") && alias.find_first_of("/\\<>\r\n") == std::string::npos) {
                                    req.url = boxart_url(cfg.art_source, repo, alias.substr(0, alias.size() - 4));
                                    resp = lib::http_request(req);
                                    ++attempts;
                                    status = resp.status;
                                }
                            }
                            if (resp.ok() && looks_like_image(resp.body)) {
                                if (lib::write_file_atomic(local_path, resp.body)) {
                                    db_.set_cover_url(index, local_path, game.path);
                                    got = true;
                                } else {
                                    LOG("covers: write failed %s", local_path.c_str());
                                }
                                break;
                            }
                        }
                        if (!got && !cover_cancel_ && status == 404) {
                            std::lock_guard<std::mutex> lock(missing_mu);
                            new_missing += cover_key(game) + "\n";
                        }
                        if (!got && !cover_cancel_ && misses.fetch_add(1) < 20)
                            LOG("covers: missing [%s] %s (attempts=%d HTTP=%ld index=%s)",
                                game.rom_system.c_str(), game.title.c_str(), attempts, status,
                                match.empty() ? "no match" : match.c_str());
                        {
                            std::lock_guard<std::mutex> lock(cover_mu_);
                            ++cover_dl_.done;
                            if (got) ++cover_dl_.downloaded;
                        }
                        lib::request_redraw();
                    }
                });
            }
            for (auto& w : workers) w.join();
        }
        if (!new_missing.empty()) {
            std::string text;
            for (const auto& key : known_missing) text += key + "\n";
            lib::write_file_atomic(missing_file, text + new_missing);
        }
        db_.save(dbp);

        bool retry;
        {
            std::lock_guard<std::mutex> lock(cover_mu_);
            retry = cover_pending_;
            cover_pending_ = false;
            cover_dl_.running = false;
            cover_dl_.cancelled = cover_cancel_.load();
            LOG("covers: done=%zu/%zu saved=%zu missing=%zu cached=%zu cancelled=%d",
                cover_dl_.done, cover_dl_.total, cover_dl_.downloaded, misses.load(),
                cached_count, int(cover_dl_.cancelled));
        }
        lib::request_redraw();
        if (retry) download_covers_async();
    });
    return true;
}

void LauncherService::install_needed_emulators() {
    auto& store = retro::emulator_store();
    const auto systems = db_.rom_systems_present();
    const auto cfg = config();
    if (store.missing(systems).empty() || store.source(cfg).empty()) return;
    std::string message;
    store.install_async(cfg, systems, message);
    LOG("emulators: after the scan: %s", message.c_str());
}

bool LauncherService::set_return_after_games(bool on) {
    auto c = config();
    c.return_after_games = on;
    if (!update_return_scripts("/dev_hdd0", on)) return false;
    if (!on) {
        lib::remove_file(kReturnPending);
        lib::remove_file(kReturnReady);
    }
    set_config(c);
    return true;
}

std::string LauncherService::take_resume_path() {
    const std::string path = std::move(resume_.path);
    resume_ = {};
    return path;
}

bool LauncherService::launch_entry(size_t db_index, std::string& message, const std::string& local_path,
                                   const std::string& tab) {
    // Once we are exiting to the XMB for auto-play, ignore further presses:
    // a second mount would replace the queued game.
    if (exiting_for_launch_.load()) {
        message = "Launching...";
        return false;
    }
    webman::WebmanGameEntry entry;
    if (!db_.get(db_index, entry)) {
        message = "Game entry not found.";
        return false;
    }
    const uint64_t now = pal::installed() ? pal::clock().now_ms() : 0;
    bool exit_to_xmb = false;
    const auto cfg = config();
    const bool rom = entry.launch_kind == webman::LaunchKind::RetroArchCore;
    if ((rom || entry.launch_kind == webman::LaunchKind::LocalEboot) && sync_status().running) {
        message = "The library is still syncing. Start the game when it is done.";
        return false;
    }
    if (!local_path.empty()) entry.path = local_path;
    if (rom && !retro::check_launch(cfg.retroarch_title_id, entry.rom_system, entry.emulator_core, entry.path, message))
        return false;
    webman::WebmanGameEntry listed;
    db_.get(db_index, listed);
    const auto resume_file = lib::join_path(data_root_, "resume.txt");
    if (!tab.empty()) lib::write_file_atomic(resume_file, tab + "\n" + listed.path + "\n");
    // Starting an emulator or an installed title replaces this process, so nothing after it runs.
    const bool replaces = rom;
    {
        // Let downloads end first, so the next program does not start over open connections.
        cancel_cover_download();
        for (int i = 0; i < 40 && cover_status().running; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (replaces) {
        db_.record_launch(db_index, now);
        db_.save(db_path());
    }
    if (cfg.return_after_games && !rom)
        lib::write_file_atomic(kReturnPending, "1\n");
    const bool ok = webman::launch_game(cfg, entry, message, &exit_to_xmb);
    if (!ok) {
        lib::remove_file(resume_file);
        lib::remove_file(kReturnPending);
        lib::remove_file(kReturnReady);
    }
    if (ok && !replaces && !exit_to_xmb) {
        // Only mounted: ZLuncher stays open and the game is started by hand.
        lib::remove_file(resume_file);
        lib::remove_file(kReturnPending);
    }
    if (ok) {
        if (!replaces) {
            db_.record_launch(db_index, now);
            db_.save(db_path());
        }
#ifdef LIB_PS3
        if (exit_to_xmb && pal::installed()) {
            // Return through App::shutdown before exiting to the XMB.
            exiting_for_launch_.store(true);
            platform::request_remote_exit();
        }
#else
        (void)exit_to_xmb;
#endif
    }
    return ok;
}

bool LauncherService::send_webman_command(const std::string& url, std::string& message) {
    std::string err;
    if (webman::send_command(config(), url, err)) {
        message = "Command sent to webMAN";
        poll_vitals_if_due(true);
        return true;
    }
    message = err.empty() ? "webMAN command failed" : err;
    return false;
}

}
