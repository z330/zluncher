#include "retro/retro_cores.h"
#include "retro/core_settings.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "net/http.h"

#ifdef LIB_PS3
#include <sys/process.h>
#endif

namespace retro {

namespace {

std::string to_lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

constexpr const char* kOwnTitleId = "ZLUN00001";
constexpr const char* kOwnUsrdir = "/dev_hdd0/game/ZLUN00001/USRDIR";

std::vector<std::string> candidate_title_ids(const std::string& preferred_id) {
    std::vector<std::string> ids;
    auto push_unique = [&ids](const std::string& id) {
        if (id.empty()) return;
        for (const auto& existing : ids) {
            if (existing == id) return;
        }
        ids.push_back(id);
    };
    // Our own builds come first: they are the ones that return here when a game closes.
    push_unique(kOwnTitleId);
    push_unique(preferred_id);
    push_unique("RRSX00001");
    push_unique("SSNE10000");
    push_unique("ZRET00001");
    return ids;
}

std::string friendly_core_label(const std::string& filename) {
    const std::string low = to_lower(filename);
    for (const auto& sys : systems()) {
        for (const auto& c : sys.cores) {
            if (low.find(c.id) != std::string::npos) return c.label;
        }
    }
    return filename;
}

bool is_self_file(const std::string& name) {
    const std::string low = to_lower(name);
    return lib::ends_with(low, ".self") || lib::ends_with(low, ".bin");
}

}  // namespace

const std::vector<SystemInfo>& systems() {
    static const std::vector<SystemInfo> kSystems = {
        {"SNES", "Nintendo - Super Nintendo Entertainment System",
         {{"snes9x2010_libretro", "Snes9x 2010"}, {"snes9x_libretro", "Snes9x"}, {"snes9x2005_libretro", "Snes9x 2005"}},
         "", ""},
        {"NES", "Nintendo - Nintendo Entertainment System",
         {{"fceumm_libretro", "FCEUmm"}, {"nestopia_libretro", "Nestopia UE"}, {"quicknes_libretro", "QuickNES"}},
         "", ""},
        {"Famicom Disk System", "Nintendo - Family Computer Disk System",
         {{"fceumm_libretro", "FCEUmm"}, {"nestopia_libretro", "Nestopia UE"}},
         "disksys.rom", "https://raw.githubusercontent.com/Abdess/retrobios/main/bios/Arcade/FBNeo/fdsbios.nes", 8192},
        {"GBA", "Nintendo - Game Boy Advance",
         {{"mgba_libretro", "mGBA"}, {"vba_next_libretro", "VBA Next"}, {"gpsp_libretro", "gpSP"}},
         "", ""},
        {"GBC", "Nintendo - Game Boy Color",
         {{"gambatte_libretro", "Gambatte"}, {"gearboy_libretro", "Gearboy"}, {"mgba_libretro", "mGBA"}},
         "", ""},
        {"GB", "Nintendo - Game Boy",
         {{"gambatte_libretro", "Gambatte"}, {"gearboy_libretro", "Gearboy"}, {"mgba_libretro", "mGBA"}},
         "", ""},
        {"Genesis", "Sega - Mega Drive - Genesis",
         {{"genesis_plus_gx_libretro", "Genesis Plus GX"}, {"picodrive_libretro", "PicoDrive"}},
         "", ""},
        {"Sega CD", "Sega - Mega-CD - Sega CD",
         {{"genesis_plus_gx_libretro", "Genesis Plus GX"}, {"picodrive_libretro", "PicoDrive"}},
         "bios_CD_U.bin", "https://raw.githubusercontent.com/Abdess/retrobios/main/bios/Sega/Mega%20CD/bios_CD_U.bin", 131072},
        {"Sega 32X", "Sega - 32X", {{"picodrive_libretro", "PicoDrive"}}, "", ""},
        {"Master System", "Sega - Master System - Mark III",
         {{"genesis_plus_gx_libretro", "Genesis Plus GX"}, {"picodrive_libretro", "PicoDrive"}},
         "", ""},
        {"Game Gear", "Sega - Game Gear",
         {{"genesis_plus_gx_libretro", "Genesis Plus GX"}, {"picodrive_libretro", "PicoDrive"}},
         "", ""},
        {"PS1", "Sony - PlayStation",
         {{"pcsx_rearmed_libretro", "PCSX ReARMed"}, {"mednafen_psx_libretro", "Beetle PSX"}},
         "scph5501.bin", "https://raw.githubusercontent.com/Abdess/retrobios/main/bios/Sony/PlayStation/scph5501.bin", 524288},
        {"Arcade", "FBNeo - Arcade Games",
         {{"fbneo_libretro", "FinalBurn Neo"}, {"fbalpha2012_libretro", "FB Alpha 2012"}, {"mame2003_plus_libretro", "MAME 2003-Plus"}, {"mame2010_libretro", "MAME 2010"}, {"mame2000_libretro", "MAME 2000"}},
         "", ""},
        {"N64", "Nintendo - Nintendo 64",
         {{"salsa64", "Salsa64"}},
         "", ""},
        {"PC Engine", "NEC - PC Engine - TurboGrafx 16",
         {{"mednafen_pce_fast_libretro", "Beetle PCE Fast"}, {"mednafen_pce_libretro", "Beetle PCE"}},
         "", ""},
        {"Atari 2600", "Atari - 2600",
         {{"stella2014_libretro", "Stella 2014"}, {"stella_libretro", "Stella"}},
         "", ""},
        {"3DO", "The 3DO Company - 3DO",
         {{"opera_libretro", "Opera (3DO)"}, {"4do_libretro", "4DO"}},
         "panafz10.bin", "", 1048576},
        {"SG-1000", "Sega - SG-1000", {{"genesis_plus_gx_libretro", "Genesis Plus GX"}}, "", ""},
        {"Atari 7800", "Atari - 7800", {{"prosystem_libretro", "ProSystem"}}, "", ""},
        {"Atari Lynx", "Atari - Lynx", {{"handy_libretro", "Handy"}}, "", ""},
        {"Neo Geo", "SNK - Neo Geo", {{"fbneo_neogeo_libretro", "FinalBurn Neo (Neo Geo)"}, {"fbneo_libretro", "FinalBurn Neo"}, {"fbalpha2012_neogeo_libretro", "FB Alpha 2012 Neo Geo"}, {"fbalpha2012_libretro", "FB Alpha 2012"}}, "", ""},
        {"Neo Geo Pocket", "SNK - Neo Geo Pocket", {{"mednafen_ngp_libretro", "Beetle NeoPop"}}, "", ""},
        {"WonderSwan", "Bandai - WonderSwan", {{"mednafen_wswan_libretro", "Beetle WonderSwan"}}, "", ""},
        {"Virtual Boy", "Nintendo - Virtual Boy", {{"mednafen_vb_libretro", "Beetle VB"}}, "", ""},
        {"Vectrex", "GCE - Vectrex", {{"vecx_libretro", "VecX"}}, "", ""},
        {"NDS", "Nintendo - Nintendo DS",
         {{"salsads", "SalsaDS"}},
         "", ""},
        {"PSP", "Sony - PlayStation Portable",
         {{"ppsspp_libretro", "PPSSPP"}},
         "", ""},
    };
    return kSystems;
}

const SystemInfo* find_system(const std::string& system_name) {
    const std::string low = to_lower(system_name);
    for (const auto& s : systems()) {
        if (to_lower(s.system) == low) return &s;
    }
    return nullptr;
}

std::string active_title_id(const std::string& preferred_id) {
    for (const auto& id : candidate_title_ids(preferred_id)) {
        const std::string cores = "/dev_hdd0/game/" + id + "/USRDIR/cores";
        if (lib::dir_exists(cores)) return id;
    }
    for (const auto& id : candidate_title_ids(preferred_id)) {
        const std::string usrdir = "/dev_hdd0/game/" + id + "/USRDIR";
        if (lib::dir_exists(usrdir)) return id;
    }
    return preferred_id.empty() ? "SSNE10000" : preferred_id;
}

std::string retroarch_usrdir(const std::string& preferred_id) {
    return "/dev_hdd0/game/" + active_title_id(preferred_id) + "/USRDIR";
}

std::string cores_dir(const std::string& preferred_id) {
    return retroarch_usrdir(preferred_id) + "/cores";
}

std::string system_dir(const std::string& preferred_id) {
    std::string cfg;
    if (lib::read_file(cfg_path(preferred_id), cfg, 2 * 1024 * 1024)) {
        for (const auto& line : lib::split(cfg, '\n')) {
            const size_t eq = line.find('=');
            if (eq == std::string::npos || lib::trim(line.substr(0, eq)) != "system_directory") continue;
            std::string dir = lib::trim(line.substr(eq + 1));
            if (dir.size() >= 2 && dir.front() == '"' && dir.back() == '"')
                dir = dir.substr(1, dir.size() - 2);
            if (!dir.empty() && dir.front() == '/') return dir;
        }
    }
    const auto usrdir = retroarch_usrdir(preferred_id);
    const auto current = lib::join_path(usrdir, "system");
    if (lib::dir_exists(current)) return current;
    return lib::join_path(usrdir, "cores/system");
}

std::string cfg_path(const std::string& preferred_id) {
    if (active_title_id(preferred_id) == kOwnTitleId) {
        // Our cores keep each user's settings in their home folder.
        std::vector<lib::DirEntry> users;
        lib::list_dir("/dev_hdd0/home", users, false);
        for (const auto& user : users) {
            const std::string path = "/dev_hdd0/home/" + user.name + "/zluncher/retroarch.cfg";
            if (user.is_dir && lib::file_exists(path)) return path;
        }
        return "/dev_hdd0/home/00000001/zluncher/retroarch.cfg";
    }
    return retroarch_usrdir(preferred_id) + "/retroarch.cfg";
}

std::vector<InstalledCore> scan_installed_cores(const std::string& preferred_id) {
    std::vector<InstalledCore> out;
    std::unordered_set<std::string> seen;
    for (const auto& id : candidate_title_ids(preferred_id)) {
        const std::string dir = "/dev_hdd0/game/" + id + "/USRDIR/cores";
        if (!lib::dir_exists(dir)) continue;
        std::vector<lib::DirEntry> entries;
        if (!lib::list_dir(dir, entries)) continue;
        for (const auto& e : entries) {
            if (e.is_dir || !is_self_file(e.name)) continue;
            if (to_lower(e.name) == "core.self") continue;
            if (!seen.insert(to_lower(e.name)).second) continue;
            InstalledCore ic;
            ic.filename = e.name;
            ic.full_path = lib::join_path(dir, e.name);
            ic.title_id = id;
            ic.label = friendly_core_label(e.name);
            out.push_back(std::move(ic));
        }
    }
    std::sort(out.begin(), out.end(), [](const InstalledCore& a, const InstalledCore& b) {
        return a.label < b.label;
    });
    return out;
}

std::string own_cores_dir() { return std::string(kOwnUsrdir) + "/cores"; }

std::string resolve_core_path(const std::string& preferred_id, const std::string& rom_system,
                              const std::string& preferred_core) {
    return pick_core(scan_installed_cores(preferred_id), rom_system, preferred_core);
}

std::string pick_core(const std::vector<InstalledCore>& installed, const std::string& rom_system,
                      const std::string& preferred_core) {
    const SystemInfo* sys = find_system(rom_system);
    for (const bool own : {true, false}) {
        const auto find = [&](std::string want) -> std::string {
            want = to_lower(want);
            if (lib::ends_with(want, ".self")) want.resize(want.size() - 5);
            if (want.empty()) return "";
            for (const auto& ic : installed)
                if ((ic.title_id == kOwnTitleId) == own && lib::starts_with(to_lower(ic.filename), want)) return ic.full_path;
            return "";
        };
        std::string path = find(preferred_core);
        if (path.empty() && sys)
            for (const auto& cand : sys->cores)
                if (path.empty()) path = find(cand.id);
        if (!path.empty()) return path;
    }
    // The stock Salsa64 opens a game too, but stays in its own menu afterwards.
    const std::string salsa = "/dev_hdd0/game/SLSA00064/USRDIR/EBOOT.BIN";
    if (rom_system == "N64" && lib::file_exists(salsa)) return salsa;
    return "";
}

std::vector<std::string> launch_arguments(const std::string& rom_path, bool return_always) {
    // Not EBOOT.BIN: that one is an NPDRM program, which only the XMB can start. ZLuncher.self is the same
    // program signed like the emulators.
    std::vector<std::string> args{rom_path, std::string("--return=") + kOwnUsrdir + "/ZLuncher.self"};
    if (return_always) args.push_back("--return-always");
    return args;
}

bool check_launch(const std::string& preferred_id, const std::string& rom_system, const std::string& preferred_core,
                  const std::string& rom_path, std::string& message) {
    if (rom_system == "PS1") {
        message = "PS1 discs run in the PS3's own PS1 emulator. Move this game to a PSXISO folder and sync.";
        return false;
    }
    if (rom_system == "NDS" && !lib::ends_with(to_lower(rom_path), ".nds")) {
        message = "SalsaDS opens .nds files only. Unpack this game first.";
        return false;
    }
    if (resolve_core_path(preferred_id, rom_system, preferred_core).empty()) {
        message = "No emulator installed for " + rom_system + ". Open Emulator setup to install it.";
        return false;
    }
    const auto* sys = find_system(rom_system);
    if (sys && rom_system != "PS1" && !bios_present(preferred_id, *sys)) {
        message = rom_system + " needs " + sys->bios_file + " in " + system_dir(preferred_id);
        return false;
    }
    return true;
}

bool launch_rom(const std::string& preferred_id, const std::string& rom_system,
                const std::string& preferred_core, const std::string& rom_path,
                std::string& message, bool return_always) {
    if (!check_launch(preferred_id, rom_system, preferred_core, rom_path, message)) return false;
    const std::string target = resolve_core_path(preferred_id, rom_system, preferred_core);
    const auto args = launch_arguments(rom_path, return_always);
    LOG("retro: starting %s with %s", target.c_str(), rom_path.c_str());
    if (target.find("_libretro") != std::string::npos && lib::starts_with(target, kOwnUsrdir))
        install_core_settings(lib::join_path(lib::parent_dir(cfg_path(kOwnTitleId)), "config"));
    lib::log_flush();
#ifdef LIB_PS3
    // LV2 adds the executable path as argv[0]. The API is ../Salsa64/src/frontend/launcher_api.h.
    // RetroArch builds that do not know --return ignore every argument after the game.
    const char* argv[] = {args[0].c_str(), args[1].c_str(), args.size() > 2 ? args[2].c_str() : nullptr, nullptr};
    sysProcessExitSpawn2(target.c_str(), argv, nullptr, nullptr, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
    message = "Launching " + rom_system + "...";
    return true;
#else
    message = "Would launch " + target;
    return true;
#endif
}

bool launch_menu(const std::string& preferred_id, std::string& message) {
    const std::string tid = active_title_id(preferred_id);
    // Our own EBOOT.BIN is ZLuncher. A core started without a game opens RetroArch's menu.
    const std::string eboot = tid == kOwnTitleId ? "" : "/dev_hdd0/game/" + tid + "/USRDIR/EBOOT.BIN";
    const std::string core_self = "/dev_hdd0/game/" + tid + "/USRDIR/cores/CORE.SELF";
    std::string target;
    if (!eboot.empty() && lib::file_exists(eboot)) target = eboot;
    else if (lib::file_exists(core_self)) target = core_self;
    else {
        const auto installed = scan_installed_cores(preferred_id);
        for (const auto& core : installed)
            if (target.empty() && core.full_path.find("_libretro") != std::string::npos) target = core.full_path;
    }
    if (target.empty()) {
        message = "RetroArch (" + tid + ") not found on /dev_hdd0/game/.";
        return false;
    }
#ifdef LIB_PS3
    const char* argv[] = {target.c_str(), nullptr};
    sysProcessExitSpawn2(target.c_str(), argv, nullptr, nullptr, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
    message = "Opening RetroArch (" + tid + ")...";
    return true;
#else
    message = "Would launch " + target;
    return true;
#endif
}

RetroConfig load_retro_cfg(const std::string& preferred_id) {
    RetroConfig cfg;
    std::string text;
    if (!lib::read_file(cfg_path(preferred_id), text, 2 * 1024 * 1024)) return cfg;
    for (const auto& raw : lib::split(lib::replace_all(text, "\r", ""), '\n')) {
        const size_t eq = raw.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = lib::trim(raw.substr(0, eq));
        std::string v = lib::trim(raw.substr(eq + 1));
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
        const bool b = (v == "true" || v == "1");
        if (k == "video_smooth") cfg.video_smooth = b;
        else if (k == "video_vsync") cfg.video_vsync = b;
        else if (k == "rewind_enable") cfg.rewind_enable = b;
        else if (k == "savestate_auto_save") cfg.savestate_auto_save = b;
        else if (k == "savestate_auto_load") cfg.savestate_auto_load = b;
        else if (k == "audio_mute_enable") cfg.audio_mute_enable = b;
        else if (k == "fps_show") cfg.fps_show = b;
        else if (k == "menu_driver" && !v.empty()) cfg.menu_driver = v;
    }
    return cfg;
}

bool save_retro_cfg(const std::string& preferred_id, const RetroConfig& cfg) {
    const std::string path = cfg_path(preferred_id);
    std::string text;
    lib::read_file(path, text, 2 * 1024 * 1024);

    std::unordered_map<std::string, std::string> updates = {
        {"video_smooth", cfg.video_smooth ? "\"true\"" : "\"false\""},
        {"video_vsync", cfg.video_vsync ? "\"true\"" : "\"false\""},
        {"rewind_enable", cfg.rewind_enable ? "\"true\"" : "\"false\""},
        {"savestate_auto_save", cfg.savestate_auto_save ? "\"true\"" : "\"false\""},
        {"savestate_auto_load", cfg.savestate_auto_load ? "\"true\"" : "\"false\""},
        {"audio_mute_enable", cfg.audio_mute_enable ? "\"true\"" : "\"false\""},
        {"fps_show", cfg.fps_show ? "\"true\"" : "\"false\""},
        {"menu_driver", "\"" + cfg.menu_driver + "\""},
    };

    std::vector<std::string> lines;
    if (!text.empty()) lines = lib::split(lib::replace_all(text, "\r", ""), '\n');
    std::unordered_set<std::string> written;
    for (auto& line : lines) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = lib::trim(line.substr(0, eq));
        auto it = updates.find(k);
        if (it != updates.end()) {
            line = k + " = " + it->second;
            written.insert(k);
        }
    }
    for (const auto& kv : updates) {
        if (!written.count(kv.first)) lines.push_back(kv.first + " = " + kv.second);
    }

    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) out.push_back('\n');
        out += lines[i];
    }
    if (out.empty() || out.back() != '\n') out.push_back('\n');
    lib::make_dirs(lib::parent_dir(path));
    return lib::write_file_atomic(path, out);
}

bool bios_present(const std::string& preferred_id, const SystemInfo& sys) {
    if (sys.bios_file.empty()) return true;
    const std::string dir = system_dir(preferred_id);
    if (lib::file_size(lib::join_path(dir, sys.bios_file)) == sys.bios_size) return true;
    return sys.system == "Sega CD" &&
           (lib::file_size(lib::join_path(dir, "bios_CD_E.bin")) == sys.bios_size ||
            lib::file_size(lib::join_path(dir, "bios_CD_J.bin")) == sys.bios_size);
}

bool download_bios(const std::string& preferred_id, const SystemInfo& sys, std::string& message) {
    if (sys.bios_file.empty() || sys.bios_url.empty()) {
        message = "No BIOS required for " + sys.system;
        return true;
    }
    const std::string dir = system_dir(preferred_id);
    lib::make_dirs(dir);
    lib::HttpRequest req;
    req.url = sys.bios_url;
    req.timeout_seconds = 15;
    req.max_bytes = 16 * 1024 * 1024;
    const lib::HttpResponse resp = lib::http_request(req);
    if (!resp.ok() || resp.body.size() != sys.bios_size) {
        message = "Failed to download " + sys.bios_file + " (" + resp.error + ")";
        return false;
    }
    const std::string dest = lib::join_path(dir, sys.bios_file);
    if (!lib::write_file_atomic(dest, resp.body)) {
        message = "Failed to write " + dest;
        return false;
    }
    message = "Downloaded " + sys.bios_file;
    return true;
}

}  // namespace retro
