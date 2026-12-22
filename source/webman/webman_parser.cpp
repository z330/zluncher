#include "webman/webman_parser.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#include "core/fs.h"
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

// The core each system uses unless the game names another. N64 and NDS have no PS3 libretro
// core: Salsa64 and SalsaDS run them.
struct SystemCore {
    const char* system;
    const char* core;
};
const SystemCore kSystemCores[] = {
    {"NES", "nestopia_libretro_ps3.SELF"},
    {"Famicom Disk System", "nestopia_libretro_ps3.SELF"},
    {"SNES", "snes9x2010_libretro_ps3.SELF"},
    {"N64", "salsa64.self"},
    {"NDS", "salsads.self"},
    {"GB", "gambatte_libretro_ps3.SELF"},
    {"GBC", "gambatte_libretro_ps3.SELF"},
    {"GBA", "mgba_libretro_ps3.SELF"},
    {"Virtual Boy", "mednafen_vb_libretro_ps3.SELF"},
    {"Genesis", "genesis_plus_gx_libretro_ps3.SELF"},
    {"Sega CD", "genesis_plus_gx_libretro_ps3.SELF"},
    {"Sega 32X", "picodrive_libretro_ps3.SELF"},
    {"Master System", "genesis_plus_gx_libretro_ps3.SELF"},
    {"Game Gear", "genesis_plus_gx_libretro_ps3.SELF"},
    {"SG-1000", "genesis_plus_gx_libretro_ps3.SELF"},
    {"Arcade", "fbneo_libretro_ps3.SELF"},
    {"Neo Geo", "fbneo_libretro_ps3.SELF"},
    {"Neo Geo Pocket", "mednafen_ngp_libretro_ps3.SELF"},
    {"PC Engine", "mednafen_pce_fast_libretro_ps3.SELF"},
    {"3DO", "opera_libretro_ps3.SELF"},
    {"Atari 2600", "stella2014_libretro_ps3.SELF"},
    {"Atari 7800", "prosystem_libretro_ps3.SELF"},
    {"Atari Lynx", "handy_libretro_ps3.SELF"},
    {"WonderSwan", "mednafen_wswan_libretro_ps3.SELF"},
    {"Vectrex", "vecx_libretro_ps3.SELF"},
};

// Extensions that belong to one system.
struct RomRule {
    const char* ext;
    const char* system;
};
const RomRule kRomRules[] = {
    {".nes", "NES"},           {".unf", "NES"},          {".unif", "NES"},         {".fds", "Famicom Disk System"},
    {".sfc", "SNES"},          {".smc", "SNES"},         {".fig", "SNES"},         {".swc", "SNES"},
    {".n64", "N64"},           {".z64", "N64"},          {".v64", "N64"},          {".nds", "NDS"},
    {".gb", "GB"},             {".sgb", "GB"},           {".gbc", "GBC"},          {".cgb", "GBC"},
    {".gba", "GBA"},           {".agb", "GBA"},          {".vb", "Virtual Boy"},   {".md", "Genesis"},
    {".gen", "Genesis"},       {".smd", "Genesis"},      {".32x", "Sega 32X"},     {".sms", "Master System"},
    {".gg", "Game Gear"},      {".sg", "SG-1000"},       {".pce", "PC Engine"},    {".sgx", "PC Engine"},
    {".ngp", "Neo Geo Pocket"}, {".ngc", "Neo Geo Pocket"}, {".a26", "Atari 2600"}, {".a78", "Atari 7800"},
    {".lnx", "Atari Lynx"},    {".ws", "WonderSwan"},    {".wsc", "WonderSwan"},   {".vec", "Vectrex"},
};

// Folder names, reduced to lower case letters and digits. A whole folder name must match, so a game's own
// folder ("Arcade Classics") is never taken for a system.
struct FolderRule {
    const char* folder;
    const char* system;
};
const FolderRule kFolderRules[] = {
    {"nes", "NES"}, {"fc", "NES"}, {"famicom", "NES"}, {"nintendo", "NES"}, {"nintendoentertainmentsystem", "NES"},
    {"fds", "Famicom Disk System"}, {"famicomdisksystem", "Famicom Disk System"},
    {"familycomputerdisksystem", "Famicom Disk System"},
    {"snes", "SNES"}, {"sfc", "SNES"}, {"superfamicom", "SNES"}, {"supernintendo", "SNES"}, {"supernes", "SNES"},
    {"supernintendoentertainmentsystem", "SNES"},
    {"n64", "N64"}, {"nintendo64", "N64"},
    {"nds", "NDS"}, {"ds", "NDS"}, {"nintendods", "NDS"},
    {"gb", "GB"}, {"gameboy", "GB"}, {"gbc", "GBC"}, {"gameboycolor", "GBC"},
    {"gba", "GBA"}, {"gameboyadvance", "GBA"},
    {"vb", "Virtual Boy"}, {"virtualboy", "Virtual Boy"},
    {"genesis", "Genesis"}, {"megadrive", "Genesis"}, {"md", "Genesis"}, {"segagenesis", "Genesis"},
    {"segamegadrive", "Genesis"}, {"megadrivegenesis", "Genesis"}, {"genesismegadrive", "Genesis"},
    {"32x", "Sega 32X"}, {"sega32x", "Sega 32X"},
    {"segacd", "Sega CD"}, {"megacd", "Sega CD"}, {"scd", "Sega CD"}, {"segamegacd", "Sega CD"},
    {"megacdsegacd", "Sega CD"},
    {"mastersystem", "Master System"}, {"sms", "Master System"}, {"segamastersystem", "Master System"},
    {"mastersystemmarkiii", "Master System"},
    {"gamegear", "Game Gear"}, {"gg", "Game Gear"}, {"segagamegear", "Game Gear"},
    {"sg1000", "SG-1000"}, {"segasg1000", "SG-1000"},
    {"arcade", "Arcade"}, {"fba", "Arcade"}, {"fbneo", "Arcade"}, {"finalburnneo", "Arcade"}, {"fbalpha", "Arcade"},
    {"fbalpha2012", "Arcade"}, {"cps", "Arcade"}, {"cps1", "Arcade"}, {"cps2", "Arcade"},
    {"mame", "Arcade"}, {"mame2003", "Arcade"}, {"mame2003plus", "Arcade"}, {"mame2010", "Arcade"},
    {"neogeo", "Neo Geo"}, {"snkneogeo", "Neo Geo"},
    {"neogeopocket", "Neo Geo Pocket"}, {"neogeopocketcolor", "Neo Geo Pocket"}, {"ngp", "Neo Geo Pocket"},
    {"ngpc", "Neo Geo Pocket"},
    {"pcengine", "PC Engine"}, {"pce", "PC Engine"}, {"tg16", "PC Engine"}, {"turbografx16", "PC Engine"},
    {"turbografx", "PC Engine"}, {"supergrafx", "PC Engine"}, {"pcengineturbografx16", "PC Engine"},
    {"3do", "3DO"}, {"3d0", "3DO"}, {"panasonic3do", "3DO"}, {"the3docompany3do", "3DO"},
    {"atari2600", "Atari 2600"}, {"a2600", "Atari 2600"}, {"2600", "Atari 2600"},
    {"atari7800", "Atari 7800"}, {"a7800", "Atari 7800"}, {"7800", "Atari 7800"},
    {"atarilynx", "Atari Lynx"}, {"lynx", "Atari Lynx"},
    {"wonderswan", "WonderSwan"}, {"wonderswancolor", "WonderSwan"}, {"wswan", "WonderSwan"}, {"ws", "WonderSwan"},
    {"vectrex", "Vectrex"},
};

std::string file_ext(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    return to_lower(path.substr(dot));
}

bool is_archive_ext(const std::string& ext) { return ext == ".zip" || ext == ".7z" || ext == ".rar"; }

std::string folder_system(const std::string& folder) {
    const auto lookup = [](const std::string& text) -> std::string {
        std::string key;
        for (unsigned char c : text)
            if (std::isalnum(c)) key += (char)std::tolower(c);
        for (const char* tail : {"roms", "games"})
            if (key.size() > std::strlen(tail) && lib::ends_with(key, tail)) key.resize(key.size() - std::strlen(tail));
        for (const auto& rule : kFolderRules)
            if (key == rule.folder) return rule.system;
        return "";
    };
    std::string name = folder.substr(0, folder.find_first_of("(["));
    std::string found = lookup(name);
    // No-Intro and Redump sets are named "Maker - System".
    const size_t dash = name.find(" - ");
    if (found.empty() && dash != std::string::npos) found = lookup(name.substr(dash + 3));
    return found;
}

// The nearest parent folder named after a system.
std::string rom_system_from_folder(const std::string& path) {
    size_t end = path.find_last_of('/');
    while (end != std::string::npos && end > 0) {
        const size_t start = path.find_last_of('/', end - 1);
        if (start == std::string::npos) break;
        const std::string found = folder_system(path.substr(start + 1, end - start - 1));
        if (!found.empty()) return found;
        end = start;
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

std::string system_core(const std::string& system) {
    for (const auto& s : kSystemCores)
        if (system == s.system) return s.core;
    return "";
}

std::string system_for_folder(const std::string& folder) { return folder_system(folder); }

bool rom_system_is_guess(const std::string& path) {
    const std::string ext = file_ext(path);
    for (const auto& rule : kRomRules)
        if (ext == rule.ext) return false;
    return rom_system_from_folder(path).empty();
}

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

bool is_bios_file(const std::string& path) {
    static const char* const kNames[] = {"panafz1.bin", "panafz10.bin", "panafz10-norsa.bin", "panafz10e-anvil.bin",
        "goldstar.bin", "sanyotry.bin", "3do_arcade_saot.bin", "disksys.rom", "bios_cd_u.bin", "bios_cd_e.bin",
        "bios_cd_j.bin", "gba_bios.bin", "gb_bios.bin", "gbc_bios.bin", "bios7.bin", "bios9.bin", "firmware.bin",
        "syscard3.pce", "lynxboot.img", "neogeo.zip"};
    const std::string name = to_lower(lib::file_name(path));
    for (const char* bios : kNames)
        if (name == bios) return true;
    return false;
}

bool is_rom_collection(const std::string& path, const std::string& rom_system, uint64_t size) {
    static const char* const kCartridges[] = {"NES", "SNES", "N64", "GB", "GBC", "GBA", "Virtual Boy", "Genesis",
        "Sega 32X", "Master System", "Game Gear", "SG-1000", "Neo Geo Pocket", "Atari 2600", "Atari 7800",
        "Atari Lynx", "WonderSwan", "Vectrex"};
    if (size <= 64ull * 1024 * 1024 || !is_archive_ext(file_ext(path))) return false;
    for (const char* system : kCartridges)
        if (rom_system == system) return true;
    return false;
}

std::unordered_set<std::string> redundant_dumps(const std::vector<std::string>& files) {
    // GoodTools tags: [a1] alternate, [b1] bad, [f1] fixed, [h1] hack, [o1] overdump, [p1] pirate, [t1] trainer.
    const auto altered = [](const std::string& name) {
        for (size_t at = name.find('['); at != std::string::npos; at = name.find('[', at + 1)) {
            size_t i = at + 1;
            if (i >= name.size() || !std::strchr("abfhopt", name[i])) continue;
            for (++i; i < name.size() && std::isalnum((unsigned char)name[i]); ++i) {}
            if (i < name.size() && name[i] == ']' && (i == at + 2 || std::isdigit((unsigned char)name[at + 2]))) return true;
        }
        return false;
    };
    const auto base = [](const std::string& path) { return lib::trim(path.substr(0, path.find('[', path.find_last_of('/') + 1))); };
    const auto stem = [](const std::string& path) {
        const size_t dot = path.find_last_of('.');
        return dot == std::string::npos ? path : path.substr(0, dot);
    };
    std::unordered_set<std::string> clean, redundant;
    for (const auto& f : files)
        if (!altered(lib::file_name(f))) clean.insert(base(stem(f)));
    for (const auto& f : files)
        if (altered(lib::file_name(f)) && clean.count(base(stem(f)))) redundant.insert(f);
    return redundant;
}

std::string title_from_filename(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    // "Dr. Mario" and "Emit Vol. 1" have a dot but no extension.
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        const std::string ext = name.substr(dot + 1);
        const bool plain = !ext.empty() && ext.size() <= 5 &&
                           std::all_of(ext.begin(), ext.end(), [](unsigned char c) { return std::isalnum(c); });
        const bool letters = std::any_of(ext.begin(), ext.end(), [](unsigned char c) { return std::isalpha(c); });
        if (plain && letters) name.resize(dot);
    }
    name = lib::replace_all(name, "_", " ");
    // "verified dump" and "checksum" say nothing about the game.
    for (const char* tag : {"[!]", "[c]"}) name = lib::replace_all(name, tag, "");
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

    const bool in_roms = lp.find("/roms") != std::string::npos;
    std::string sys;
    for (const auto& rule : kRomRules)
        if (ext == rule.ext) sys = rule.system;
    if (sys.empty() || sys == "Genesis") {
        const std::string folder = in_roms ? rom_system_from_folder(path) : "";
        // 32X games often carry a Mega Drive extension.
        if (sys.empty() || folder == "Sega 32X") sys = folder;
        if (sys == "Genesis" && to_lower(lib::file_name(path)).find(" 32x") != std::string::npos) sys = "Sega 32X";
    }
    if (!sys.empty() || in_roms) {
        if (sys.empty() && is_archive_ext(ext)) sys = "Arcade";
        if (emulator_core) *emulator_core = system_core(sys);
        if (rom_system) *rom_system = sys.empty() ? "ROM" : sys;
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
    return parse_directory_html(html, base_path, nullptr);
}

std::vector<std::string> parse_directory_html(const std::string& html, const std::string& base_path,
                                              std::unordered_set<std::string>* directories,
                                              std::unordered_map<std::string, uint64_t>* sizes) {
    std::vector<std::string> entries;
    if (html.empty()) return entries;
    const std::string lower = to_lower(html);
    size_t pos = 0;
    while ((pos = lower.find("href=", pos)) != std::string::npos) {
        const size_t tag = lower.rfind('<', pos);
        const std::string attrs = tag == std::string::npos ? "" : lower.substr(tag, pos - tag);
        const bool directory = attrs.find("class=\"d\"") != std::string::npos ||
                               attrs.find("class='d'") != std::string::npos;
        pos += 5;
        char q = 0;
        if (pos < html.size() && (html[pos] == '"' || html[pos] == '\'')) q = html[pos++];
        size_t end = pos;
        while (end < html.size() && (q ? html[end] != q : !std::isspace((unsigned char)html[end]) && html[end] != '>')) {
            ++end;
        }
        std::string href = url_decode(decode_entities(html.substr(pos, end - pos)));
        pos = end;
        // The size column: <a href="/mount.ps3/net0/..." title="367,707,301 b">
        if (sizes && lib::starts_with(href, "/mount.ps3/")) {
            const size_t close = html.find('>', end);
            const size_t title = lower.find("title=\"", end);
            if (close != std::string::npos && title < close) {
                uint64_t size = 0;
                size_t at = title + 7;
                for (; at < close && (std::isdigit((unsigned char)html[at]) || html[at] == ','); ++at)
                    if (html[at] != ',') size = size * 10 + (html[at] - '0');
                if (size && lower.compare(at, 3, " b\"") == 0) (*sizes)[href.substr(10)] = size;
            }
        }
        if (href.empty() || href == "/" || href == "../" || href == "./" || href[0] == '?' || href[0] == '#') continue;
        if (lib::starts_with(href, "http://") || lib::starts_with(href, "https://")) continue;
        std::string full = href[0] == '/' ? href : (base_path + (base_path.empty() || base_path.back() == '/' ? "" : "/") + href);
        if (!full.empty() && full.back() == '/') full.pop_back();
        if (!lib::starts_with(full, base_path + "/") || full.find("/../") != std::string::npos || lib::ends_with(full, "/..")) continue;
        if (full == base_path || full.size() <= base_path.size()) continue;
        if (directories && directory) directories->insert(full);
        entries.push_back(std::move(full));
    }
    std::sort(entries.begin(), entries.end());
    entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
    return entries;
}

}
