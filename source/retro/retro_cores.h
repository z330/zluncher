#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace retro {

struct CoreCandidate {
    std::string id;
    std::string label;
};

struct SystemInfo {
    std::string system;
    std::string libretro_db;
    std::vector<CoreCandidate> cores;
    std::string bios_file;
    std::string bios_url;
    std::size_t bios_size = 0;
};

struct InstalledCore {
    std::string filename;
    std::string full_path;
    std::string title_id;
    std::string label;
};

struct RetroConfig {
    bool video_smooth = false;
    bool video_vsync = true;
    bool rewind_enable = false;
    bool savestate_auto_save = false;
    bool savestate_auto_load = false;
    bool audio_mute_enable = false;
    bool fps_show = false;
    std::string menu_driver = "xmb";
};

const std::vector<SystemInfo>& systems();
const SystemInfo* find_system(const std::string& system_name);

std::string active_title_id(const std::string& preferred_id);
std::string retroarch_usrdir(const std::string& preferred_id);
std::string cores_dir(const std::string& preferred_id);
std::string system_dir(const std::string& preferred_id);
std::string cfg_path(const std::string& preferred_id);

std::vector<InstalledCore> scan_installed_cores(const std::string& preferred_id);
std::string resolve_core_path(const std::string& preferred_id, const std::string& rom_system,
                              const std::string& preferred_core);

// The same choice from an earlier scan_installed_cores, for screens that ask about many systems.
std::string pick_core(const std::vector<InstalledCore>& installed, const std::string& rom_system,
                      const std::string& preferred_core);
// USRDIR/cores of ZLuncher itself, where emulators are installed.
std::string own_cores_dir();
// What an emulator is started with: the game, then --return=<ZLuncher>.
std::vector<std::string> launch_arguments(const std::string& rom_path, bool return_always = false);
// Whether a game could start: an emulator is installed and its BIOS is there.
bool check_launch(const std::string& preferred_id, const std::string& rom_system, const std::string& preferred_core,
                  const std::string& rom_path, std::string& message);

bool launch_rom(const std::string& preferred_id, const std::string& rom_system,
                const std::string& preferred_core, const std::string& rom_path,
                std::string& message, bool return_always = false);
bool launch_menu(const std::string& preferred_id, std::string& message);

RetroConfig load_retro_cfg(const std::string& preferred_id);
bool save_retro_cfg(const std::string& preferred_id, const RetroConfig& cfg);

bool bios_present(const std::string& preferred_id, const SystemInfo& sys);
bool download_bios(const std::string& preferred_id, const SystemInfo& sys, std::string& message);

}  // namespace retro
