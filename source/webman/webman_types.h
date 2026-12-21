#pragma once
#include <stdint.h>

#include <string>
#include <vector>

namespace webman {

enum class GamePlatform : uint8_t {
    PS3 = 0,
    PS2 = 1,
    PS1 = 2,
    PSP = 3,
    ROM = 4,
    Emulator = 5,
    Homebrew = 6,
    Other = 7,
    GameCube = 8,
};

enum class LaunchKind : uint8_t {
    WebmanMountAndPlay = 0,
    WebmanMountOnly = 1,
    WebmanXmbLaunch = 2,
    RetroArchCore = 3,
    LocalEboot = 4,
};

struct WebmanVitals {
    bool reachable = false;
    int cpu_c = -1;
    int rsx_c = -1;
    int fan_percent = -1;
    int target_temp_c = -1;
    std::string fan_mode;
    std::string firmware;
    std::string webman_version;
    std::string ip_address;
    std::string mac_address;
    std::string uptime;
    std::string play_time;
    uint64_t hdd_free_bytes = 0;
    uint64_t hdd_total_bytes = 0;
    uint64_t ram_free_kb = 0;
    std::string mounted_title;
    std::string mounted_path;
    bool syscalls_disabled = false;
    bool ftp_enabled = true;
    uint64_t fetched_ms = 0;
};

struct WebmanMount {
    std::string name;
    std::string path;
    std::string kind;
    bool available = false;
    uint64_t free_bytes = 0;
    uint64_t total_bytes = 0;
};

struct WebmanGameEntry {
    std::string id;
    std::string title;
    std::string path;
    std::string mount;
    std::string cover_url;
    std::string backdrop_url;
    std::string rom_system;
    std::string emulator_core;
    std::string version;
    uint64_t size_bytes = 0;
    uint32_t play_count = 0;
    uint64_t last_played_ms = 0;
    GamePlatform platform = GamePlatform::PS3;
    LaunchKind launch_kind = LaunchKind::WebmanMountAndPlay;
    bool is_iso = false;
    bool is_folder = false;
    bool is_installed_pkg = false;
    bool favorite = false;
};

struct WebmanConfig {
#ifdef LIB_PS3
    std::string host = "127.0.0.1";
#else
    std::string host = "192.168.1.100";  // desktop builds: set your PS3 IP in Settings
#endif
    int port = 80;
    int timeout_s = 6;
    int vitals_poll_ms = 5000;
    bool auto_play_after_mount = true;
    int art_source = 0;  // automatic, GitHub, jsDelivr, local only
    std::string gamecube_share = "/net0/GAMECUBE";
    std::string retroarch_title_id = "SSNE10000";
    std::vector<std::string> enabled_mounts{
        "/dev_hdd0", "/dev_usb000", "/dev_usb001", "/dev_usb002", "/dev_usb003", "/dev_usb004", "/dev_usb005", "/dev_usb006", "/dev_usb007", "/net0",
    };
};

inline const char* platform_name(GamePlatform p) {
    switch (p) {
        case GamePlatform::PS3: return "PS3";
        case GamePlatform::PS2: return "PS2";
        case GamePlatform::PS1: return "PS1";
        case GamePlatform::PSP: return "PSP";
        case GamePlatform::GameCube: return "GameCube";
        case GamePlatform::ROM: return "ROMs";
        case GamePlatform::Emulator: return "Emulators";
        case GamePlatform::Homebrew: return "Homebrew";
        default: return "Other";
    }
}

}
