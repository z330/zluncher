#include "webman/webman_parser.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#include "core/text.h"

namespace webman {

namespace {

std::string to_lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string decode_entities(std::string s) {
    s = lib::replace_all(s, "&amp;", "&");
    s = lib::replace_all(s, "&lt;", "<");
    s = lib::replace_all(s, "&gt;", ">");
    s = lib::replace_all(s, "&quot;", "\"");
    s = lib::replace_all(s, "&#39;", "'");
    s = lib::replace_all(s, "&apos;", "'");
    s = lib::replace_all(s, "&nbsp;", " ");
    s = lib::replace_all(s, "&deg;", " ");
    return s;
}

std::string url_decode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            const int hi = hex(s[i + 1]);
            const int lo = hex(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back((char)((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        if (s[i] == '+') out.push_back(' ');
        else out.push_back(s[i]);
    }
    return out;
}

std::string strip_tags(const std::string& html) {
    std::string out;
    out.reserve(html.size());
    bool in_tag = false;
    bool in_script = false;
    const std::string lower = to_lower(html);
    for (size_t i = 0; i < html.size(); ++i) {
        if (!in_tag && lower.compare(i, 7, "<script") == 0) in_script = true;
        if (!in_tag && lower.compare(i, 6, "<style") == 0) in_script = true;
        if (html[i] == '<') {
            in_tag = true;
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
            continue;
        }
        if (html[i] == '>') {
            in_tag = false;
            if (in_script && i >= 8 &&
                (lower.compare(i - 8, 9, "</script>") == 0 || lower.compare(i - 7, 8, "</style>") == 0)) {
                in_script = false;
            }
            continue;
        }
        if (!in_tag && !in_script) out.push_back(html[i]);
    }
    return decode_entities(out);
}

int parse_first_int_after(const std::string& lower_text, const std::string& key, int min_v, int max_v) {
    size_t pos = lower_text.find(key);
    while (pos != std::string::npos) {
        size_t i = pos + key.size();
        while (i < lower_text.size() && (lower_text[i] == ' ' || lower_text[i] == ':' || lower_text[i] == '=' ||
                                         lower_text[i] == '\t' || lower_text[i] == '\r' || lower_text[i] == '\n')) {
            ++i;
        }
        if (i < lower_text.size() && std::isdigit((unsigned char)lower_text[i])) {
            int val = 0;
            while (i < lower_text.size() && (std::isdigit((unsigned char)lower_text[i]) || lower_text[i] == ',')) {
                if (lower_text[i] != ',') val = val * 10 + (lower_text[i] - '0');
                ++i;
            }
            if (val >= min_v && val <= max_v) return val;
        }
        pos = lower_text.find(key, pos + key.size());
    }
    return -1;
}

std::string parse_line_value(const std::string& text, const std::string& lower_text, const std::string& key) {
    const size_t pos = lower_text.find(key);
    if (pos == std::string::npos) return "";
    size_t i = pos + key.size();
    while (i < text.size() && (text[i] == ' ' || text[i] == ':')) ++i;
    size_t end = text.find_first_of("\r\n|<>", i);
    if (end == std::string::npos) end = std::min(text.size(), i + 64);
    std::string val = lib::trim(text.substr(i, end - i));
    if (val.size() > 64) val.resize(64);
    return val;
}

uint64_t parse_size_after(const std::string& lower_text, const std::string& key) {
    const size_t pos = lower_text.find(key);
    if (pos == std::string::npos) return 0;
    size_t i = pos + key.size();
    while (i < lower_text.size() && !std::isdigit((unsigned char)lower_text[i])) {
        if (i - pos > 24) return 0;
        ++i;
    }
    if (i >= lower_text.size()) return 0;
    char* end = nullptr;
    const double num = std::strtod(lower_text.c_str() + i, &end);
    if (!end || end == lower_text.c_str() + i) return 0;
    while (*end == ' ') ++end;
    if (std::strncmp(end, "tb", 2) == 0) return (uint64_t)(num * 1024.0 * 1024.0 * 1024.0 * 1024.0);
    if (std::strncmp(end, "gb", 2) == 0) return (uint64_t)(num * 1024.0 * 1024.0 * 1024.0);
    if (std::strncmp(end, "mb", 2) == 0) return (uint64_t)(num * 1024.0 * 1024.0);
    if (std::strncmp(end, "kb", 2) == 0) return (uint64_t)(num * 1024.0);
    return (uint64_t)num;
}

struct RomRule {
    const char* ext;
    const char* system;
    const char* core;
};

const RomRule kRomRules[] = {
    {".nes", "NES", "nestopia_libretro_ps3.SELF"},
    {".fds", "NES", "nestopia_libretro_ps3.SELF"},
    {".unf", "NES", "nestopia_libretro_ps3.SELF"},
    {".sfc", "SNES", "snes9x_libretro_ps3.SELF"},
    {".smc", "SNES", "snes9x_libretro_ps3.SELF"},
    {".fig", "SNES", "snes9x_libretro_ps3.SELF"},
    {".gba", "GBA", "mgba_libretro_ps3.SELF"},
    {".gbc", "GBC", "gambatte_libretro_ps3.SELF"},
    {".gb", "GB", "gambatte_libretro_ps3.SELF"},
    {".md", "Genesis", "genesis_plus_gx_libretro_ps3.SELF"},
    {".gen", "Genesis", "genesis_plus_gx_libretro_ps3.SELF"},
    {".smd", "Genesis", "genesis_plus_gx_libretro_ps3.SELF"},
    {".sms", "Master System", "genesis_plus_gx_libretro_ps3.SELF"},
    {".gg", "Game Gear", "genesis_plus_gx_libretro_ps3.SELF"},
    {".pce", "PC Engine", "mednafen_pce_fast_libretro_ps3.SELF"},
    {".sgx", "PC Engine", "mednafen_pce_fast_libretro_ps3.SELF"},
    {".ngp", "Neo Geo Pocket", "mednafen_ngp_libretro_ps3.SELF"},
    {".ngc", "Neo Geo Pocket", "mednafen_ngp_libretro_ps3.SELF"},
    {".a26", "Atari 2600", "stella_libretro_ps3.SELF"},
    {".a78", "Atari 7800", "prosystem_libretro_ps3.SELF"},
    {".lnx", "Atari Lynx", "handy_libretro_ps3.SELF"},
    {".ws", "WonderSwan", "mednafen_wswan_libretro_ps3.SELF"},
    {".wsc", "WonderSwan", "mednafen_wswan_libretro_ps3.SELF"},
    {".n64", "N64", "mupen64plus_next_libretro_ps3.SELF"},
    {".z64", "N64", "mupen64plus_next_libretro_ps3.SELF"},
    {".v64", "N64", "mupen64plus_next_libretro_ps3.SELF"},
    {".nds", "NDS", "desmume_libretro_ps3.SELF"},
    {".vb", "Virtual Boy", "mednafen_vb_libretro_ps3.SELF"},
    {".vec", "Vectrex", "vecx_libretro_ps3.SELF"},
};

std::string file_ext(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    return to_lower(path.substr(dot));
}

bool is_archive_ext(const std::string& ext) { return ext == ".zip" || ext == ".7z" || ext == ".rar"; }

std::string rom_system_from_folder(const std::string& lower_path, std::string* core_out) {
    struct FolderMap {
        const char* folder;
        const char* system;
        const char* core;
    };
    static const FolderMap kFolders[] = {
        {"/snes", "SNES", "snes9x_libretro_ps3.SELF"},
        {"/sfc", "SNES", "snes9x_libretro_ps3.SELF"},
        {"/nes", "NES", "nestopia_libretro_ps3.SELF"},
        {"/fc", "NES", "nestopia_libretro_ps3.SELF"},
        {"/gba", "GBA", "mgba_libretro_ps3.SELF"},
        {"/gbc", "GBC", "gambatte_libretro_ps3.SELF"},
        {"/gb/", "GB", "gambatte_libretro_ps3.SELF"},
        {"/genesis", "Genesis", "genesis_plus_gx_libretro_ps3.SELF"},
        {"/megadrive", "Genesis", "genesis_plus_gx_libretro_ps3.SELF"},
        {"/md/", "Genesis", "genesis_plus_gx_libretro_ps3.SELF"},
        {"/sms", "Master System", "genesis_plus_gx_libretro_ps3.SELF"},
        {"/gg", "Game Gear", "genesis_plus_gx_libretro_ps3.SELF"},
        {"/fba", "Arcade", "fbneo_libretro_ps3.SELF"},
        {"/fbneo", "Arcade", "fbneo_libretro_ps3.SELF"},
        {"/mame", "Arcade", "mame2003_plus_libretro_ps3.SELF"},
        {"/neogeo", "Neo Geo", "fbneo_libretro_ps3.SELF"},
        {"/pce", "PC Engine", "mednafen_pce_fast_libretro_ps3.SELF"},
        {"/n64", "N64", "mupen64plus_next_libretro_ps3.SELF"},
        {"/atari2600", "Atari 2600", "stella_libretro_ps3.SELF"},
        {"/a2600", "Atari 2600", "stella_libretro_ps3.SELF"},
        {"/lynx", "Atari Lynx", "handy_libretro_ps3.SELF"},
        {"/wswan", "WonderSwan", "mednafen_wswan_libretro_ps3.SELF"},
    };
    for (const auto& f : kFolders) {
        if (lower_path.find(f.folder) != std::string::npos) {
            if (core_out) *core_out = f.core;
            return f.system;
        }
    }
    return "";
}

std::string normalize_mount_path(std::string raw) {
    raw = url_decode(decode_entities(lib::trim(raw)));
    if (lib::starts_with(raw, "http://")) {
        const size_t s = raw.find('/', 7);
        if (s != std::string::npos) raw = raw.substr(s);
    }
    if (lib::starts_with(raw, "/mount_ps3")) raw = raw.substr(10);
    else if (lib::starts_with(raw, "/mount.ps3?")) raw = raw.substr(11);
    else if (lib::starts_with(raw, "/mount.ps3")) raw = raw.substr(10);

    if (!raw.empty() && raw[0] != '/') raw = "/" + raw;
    return raw;
}

bool is_title_id_token(const std::string& tok) {
    if (tok.size() != 9) return false;
    for (int i = 0; i < 4; ++i)
        if (!std::isalpha((unsigned char)tok[i])) return false;
    for (int i = 4; i < 9; ++i)
        if (!std::isdigit((unsigned char)tok[i])) return false;
    return true;
}

}  // namespace

std::string extract_title_id(const std::string& text) {
    std::string upper = text;
    for (char& c : upper) c = (char)std::toupper((unsigned char)c);
    for (size_t i = 0; i + 9 <= upper.size(); ++i) {
        const bool left_ok = i == 0 || !std::isalnum((unsigned char)upper[i - 1]);
        const bool right_ok = i + 9 == upper.size() || !std::isalnum((unsigned char)upper[i + 9]);
        if (left_ok && right_ok && is_title_id_token(upper.substr(i, 9))) return upper.substr(i, 9);
    }
    return "";
}

std::string mount_of_path(const std::string& path) {
    if (path.size() < 2 || path[0] != '/') return "";
    const size_t slash = path.find('/', 1);
    return slash == std::string::npos ? path.substr(1) : path.substr(1, slash - 1);
}

std::string title_from_filename(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        const std::string ext = to_lower(name.substr(dot));
        if (ext == ".iso" || ext == ".bin" || ext == ".cue" || ext == ".img" || ext == ".cso" || ext == ".pkg" ||
            is_archive_ext(ext) || !ext.empty()) {
            name = name.substr(0, dot);
        }
    }
    name = lib::replace_all(name, "_", " ");
    return lib::trim(name);
}

GamePlatform classify_path_platform(const std::string& path, std::string* rom_system, std::string* emulator_core) {
    const std::string lp = to_lower(path);
    const std::string ext = file_ext(lp);
    if (rom_system) rom_system->clear();
    if (emulator_core) emulator_core->clear();

    if (lp.find("/gamecube/") != std::string::npos || lp.find("/gciso/") != std::string::npos) return GamePlatform::GameCube;
    if (lp.find("/ps3iso/") != std::string::npos || lp.find("/games/") != std::string::npos ||
        lp.find("/gamez/") != std::string::npos) {
        return GamePlatform::PS3;
    }
    if (lp.find("/ps2iso/") != std::string::npos) return GamePlatform::PS2;
    if (lp.find("/psxiso/") != std::string::npos || lp.find("/ps1iso/") != std::string::npos) return GamePlatform::PS1;
    if (lp.find("/pspiso/") != std::string::npos) return GamePlatform::PSP;

    for (const auto& rule : kRomRules) {
        if (ext == rule.ext) {
            if (rom_system) *rom_system = rule.system;
            if (emulator_core) *emulator_core = rule.core;
            return GamePlatform::ROM;
        }
    }
    if (lp.find("/roms/") != std::string::npos || lp.find("/roms") != std::string::npos) {
        std::string core;
        std::string sys = rom_system_from_folder(lp, &core);
        if (sys.empty() && is_archive_ext(ext)) sys = "Arcade";
        if (core.empty() && sys == "Arcade") core = "fbneo_libretro_ps3.SELF";
        if (rom_system) *rom_system = sys.empty() ? "ROM" : sys;
        if (emulator_core) *emulator_core = core;
        return GamePlatform::ROM;
    }
    if (lp.find("/dev_hdd0/game/") != std::string::npos) {
        if (lp.find("retroarch") != std::string::npos || lp.find("ssne10000") != std::string::npos ||
            lp.find("scumm") != std::string::npos || lp.find("dosbox") != std::string::npos ||
            lp.find("fbneo") != std::string::npos) {
            return GamePlatform::Emulator;
        }
        return GamePlatform::PS3;
    }
    return GamePlatform::Other;
}

WebmanVitals parse_cpursx_html(const std::string& html) {
    WebmanVitals v;
    if (html.empty()) return v;
    v.reachable = true;
    const std::string plain = strip_tags(html);
    const std::string lower = to_lower(plain);

    v.cpu_c = parse_first_int_after(lower, "cpu", 20, 105);
    v.rsx_c = parse_first_int_after(lower, "rsx", 20, 105);
    v.fan_percent = parse_first_int_after(lower, "fan", 10, 100);
    if (v.fan_percent < 0) v.fan_percent = parse_first_int_after(lower, "fan speed", 10, 100);

    if (lower.find("syscon") != std::string::npos) v.fan_mode = "SYSCON";
    else if (lower.find("manual") != std::string::npos) v.fan_mode = "Manual";
    else if (lower.find("auto #2") != std::string::npos) v.fan_mode = "Auto #2";
    else if (lower.find("dynamic") != std::string::npos || lower.find("auto") != std::string::npos) {
        v.fan_mode = "Dynamic";
        v.target_temp_c = parse_first_int_after(lower, "max", 45, 85);
    }

    v.hdd_free_bytes = parse_size_after(lower, "hdd");
    if (v.hdd_free_bytes == 0) v.hdd_free_bytes = parse_size_after(lower, "free");

    const int mem_kb = parse_first_int_after(lower, "mem", 64, 262144);
    if (mem_kb > 0) v.ram_free_kb = (uint64_t)mem_kb;

    v.firmware = parse_line_value(plain, lower, "firmware");
    if (v.firmware.empty()) v.firmware = parse_line_value(plain, lower, "fw");
    v.uptime = parse_line_value(plain, lower, "uptime");
    v.play_time = parse_line_value(plain, lower, "play");
    v.ip_address = parse_line_value(plain, lower, "ip");
    v.mac_address = parse_line_value(plain, lower, "mac");
    v.syscalls_disabled = lower.find("syscalls disabled") != std::string::npos ||
                          lower.find("cfw syscalls: disabled") != std::string::npos;

    return v;
}

std::vector<WebmanGameEntry> parse_mygames_xml(const std::string& xml) {
    std::vector<WebmanGameEntry> out;
    if (xml.empty()) return out;

    size_t pos = 0;
    const bool compact = xml.find("<T ") != std::string::npos;
    const std::string close = compact ? "</T>" : "</Table>";
    while ((pos = xml.find(compact ? "<T " : "<Table", pos)) != std::string::npos) {
        const size_t end = xml.find(close, pos);
        if (end == std::string::npos) break;
        const std::string block = xml.substr(pos, end - pos);
        pos = end + close.size();

        auto read_pair = [&](const std::string& key) -> std::string {
            const std::string needle = "key=\"" + key + "\"";
            const size_t kp = block.find(needle);
            if (kp == std::string::npos) return "";
            if (compact) {
                const auto start = block.find("<>", kp);
                if (start == std::string::npos) return "";
                const auto end = block.find("</>", start + 2);
                if (end == std::string::npos) return "";
                return decode_entities(lib::trim(block.substr(start + 2, end - start - 2)));
            }
            const size_t sp = block.find("<String>", kp);
            const size_t ep = block.find("</String>", kp);
            if (sp == std::string::npos || ep == std::string::npos || ep <= sp + 8) return "";
            return decode_entities(lib::trim(block.substr(sp + 8, ep - (sp + 8))));
        };

        const std::string title = read_pair("title");
        const std::string icon = read_pair("icon");
        std::string action = read_pair("module_action");
        if (action.empty() && !compact) action = read_pair("info");
        if (title.empty() || action.empty()) continue;

        const std::string path = normalize_mount_path(action);
        if (path.empty() || path == "/refresh.ps3" || path == "/mount.ps3?unmount") continue;

        WebmanGameEntry g;
        g.title = title;
        g.path = path;
        g.mount = mount_of_path(path);
        g.cover_url = lib::starts_with(icon, "/dev_") ? lib::replace_all(icon, "//", "/") : icon;
        if (g.cover_url.find("/wm_icons/") != std::string::npos) g.cover_url.clear();
        g.id = extract_title_id(title + " " + path);
        g.platform = classify_path_platform(path, &g.rom_system, &g.emulator_core);
        const std::string lp = to_lower(path);
        g.is_iso = lp.find(".iso") != std::string::npos || lp.find(".bin") != std::string::npos ||
                   lp.find(".cso") != std::string::npos;
        g.is_folder = !g.is_iso && g.platform == GamePlatform::PS3;
        g.launch_kind = g.platform == GamePlatform::ROM ? LaunchKind::RetroArchCore : LaunchKind::WebmanMountAndPlay;
        out.push_back(std::move(g));
    }
    return out;
}

std::vector<WebmanGameEntry> parse_games_html(const std::string& html, const std::string& base_url) {
    std::vector<WebmanGameEntry> out;
    if (html.empty()) return out;
    const std::string lower = to_lower(html);

    size_t pos = 0;
    while ((pos = lower.find("<a ", pos)) != std::string::npos) {
        const size_t tag_end = html.find('>', pos);
        if (tag_end == std::string::npos) break;
        const size_t close_a = lower.find("</a>", tag_end);
        if (close_a == std::string::npos) break;

        const std::string attrs = html.substr(pos, tag_end - pos);
        const std::string inner = html.substr(tag_end + 1, close_a - (tag_end + 1));
        pos = close_a + 4;

        const std::string lattrs = to_lower(attrs);
        size_t hp = lattrs.find("href=");
        if (hp == std::string::npos) continue;
        hp += 5;
        char quote = 0;
        if (hp < attrs.size() && (attrs[hp] == '"' || attrs[hp] == '\'')) {
            quote = attrs[hp++];
        }
        size_t he = hp;
        while (he < attrs.size() && (quote ? attrs[he] != quote : !std::isspace((unsigned char)attrs[he]))) ++he;
        const std::string href = decode_entities(attrs.substr(hp, he - hp));
        const std::string lhref = to_lower(href);
        if (lhref.find("/mount_ps3") == std::string::npos && lhref.find("/mount.ps3") == std::string::npos) continue;

        const std::string path = normalize_mount_path(href);
        if (path.empty() || path.find("unmount") != std::string::npos) continue;

        std::string title = lib::trim(strip_tags(inner));
        if (title.empty()) title = title_from_filename(path);

        std::string img;
        const std::string linner = to_lower(inner);
        size_t ip = linner.find("src=");
        if (ip != std::string::npos) {
            ip += 4;
            char iq = 0;
            if (ip < inner.size() && (inner[ip] == '"' || inner[ip] == '\'')) iq = inner[ip++];
            size_t ie = ip;
            while (ie < inner.size() && (iq ? inner[ie] != iq : !std::isspace((unsigned char)inner[ie]))) ++ie;
            img = decode_entities(inner.substr(ip, ie - ip));
            if (!img.empty() && img[0] == '/' && !base_url.empty()) img = base_url + img;
        }

        WebmanGameEntry g;
        g.title = title;
        g.path = path;
        g.mount = mount_of_path(path);
        g.cover_url = img;
        g.id = extract_title_id(title + " " + path);
        g.platform = classify_path_platform(path, &g.rom_system, &g.emulator_core);
        const std::string lp = to_lower(path);
        g.is_iso = lp.find(".iso") != std::string::npos || lp.find(".bin") != std::string::npos ||
                   lp.find(".cso") != std::string::npos;
        g.is_folder = !g.is_iso && g.platform == GamePlatform::PS3;
        g.launch_kind = g.platform == GamePlatform::ROM ? LaunchKind::RetroArchCore : LaunchKind::WebmanMountAndPlay;
        out.push_back(std::move(g));
    }
    return out;
}

std::vector<WebmanMount> parse_mounts_html(const std::string& html) {
    std::vector<WebmanMount> mounts;
    struct Known {
        const char* path;
        const char* kind;
    };
    static const Known kKnown[] = {
        {"/dev_hdd0", "hdd"},   {"/dev_usb000", "usb"}, {"/dev_usb001", "usb"}, {"/dev_usb002", "usb"},
        {"/dev_usb003", "usb"}, {"/dev_usb004", "usb"}, {"/dev_usb005", "usb"}, {"/dev_usb006", "usb"},
        {"/dev_usb007", "usb"}, {"/net0", "net"},       {"/net1", "net"},       {"/net2", "net"},
        {"/net3", "net"},       {"/net4", "net"},       {"/dev_bdvd", "disc"},  {"/dev_ntfs0", "ntfs"},
        {"/dev_ntfs1", "ntfs"},
    };
    const std::string lower = to_lower(html);
    for (const auto& k : kKnown) {
        if (lower.find(k.path) != std::string::npos) {
            WebmanMount m;
            m.path = k.path;
            m.name = std::string(k.path).substr(1);
            m.kind = k.kind;
            m.available = true;
            mounts.push_back(std::move(m));
        }
    }
    return mounts;
}

std::vector<std::string> parse_directory_html(const std::string& html, const std::string& base_path) {
    std::vector<std::string> entries;
    if (html.empty()) return entries;
    const std::string lower = to_lower(html);
    size_t pos = 0;
    while ((pos = lower.find("href=", pos)) != std::string::npos) {
        pos += 5;
        char q = 0;
        if (pos < html.size() && (html[pos] == '"' || html[pos] == '\'')) q = html[pos++];
        size_t end = pos;
        while (end < html.size() && (q ? html[end] != q : !std::isspace((unsigned char)html[end]) && html[end] != '>')) {
            ++end;
        }
        std::string href = url_decode(decode_entities(html.substr(pos, end - pos)));
        pos = end;
        if (href.empty() || href == "/" || href == "../" || href == "./" || href[0] == '?' || href[0] == '#') continue;
        if (lib::starts_with(href, "http://") || lib::starts_with(href, "https://")) continue;
        std::string full = href[0] == '/' ? href : (base_path + (base_path.empty() || base_path.back() == '/' ? "" : "/") + href);
        if (!full.empty() && full.back() == '/') full.pop_back();
        if (!lib::starts_with(full, base_path + "/") || full.find("/../") != std::string::npos || lib::ends_with(full, "/..")) continue;
        if (full == base_path || full.size() <= base_path.size()) continue;
        entries.push_back(std::move(full));
    }
    std::sort(entries.begin(), entries.end());
    entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
    return entries;
}

}
