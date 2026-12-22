#include "ui/screens/common.h"

#include <algorithm>

#include "launcher/launcher.h"
#include "retro/retro_cores.h"

namespace ui {
using namespace detail;

namespace {
enum {
    kPs3, kPs2, kPs1, kPsp, kGameCube, kRoms, kInstalledEmulators, kHomebrew, kEmulators, kWebman, kSettings,
    kFirstSystem  // then one id per entry of retro::systems()
};

const char* system_icon(const std::string& system) {
    static const struct { const char* system; const char* icon; } kIcons[] = {
        {"NES", "sys_nes"}, {"Famicom Disk System", "sys_nes"}, {"SNES", "sys_snes"}, {"N64", "sys_n64"},
        {"GB", "sys_gb"}, {"GBC", "sys_gb"}, {"GBA", "sys_gba"}, {"NDS", "sys_nds"}, {"Virtual Boy", "sys_gba"},
        {"Genesis", "sys_genesis"}, {"Sega 32X", "sys_genesis"}, {"Sega CD", "sys_disc"},
        {"Master System", "sys_pad2"}, {"SG-1000", "sys_pad2"}, {"PC Engine", "sys_pad2"},
        {"Game Gear", "sys_handheld"}, {"Atari Lynx", "sys_handheld"}, {"WonderSwan", "sys_handheld"},
        {"Neo Geo Pocket", "sys_handheld"}, {"3DO", "sys_threedo"}, {"Arcade", "sys_arcade"},
        {"Neo Geo", "sys_arcade"}, {"Atari 2600", "sys_joystick"}, {"Atari 7800", "sys_joystick"},
        {"Vectrex", "sys_joystick"},
    };
    for (const auto& i : kIcons)
        if (system == i.system) return i.icon;
    return "sys_cartridge";
}

// Short enough for the rail.
std::string system_label(const std::string& system) {
    if (system == "Famicom Disk System") return "Famicom Disk";
    return system;
}
}

// A ROM system has a tab only while the library holds games for it.
std::vector<TabInfo> tab_list(const Context&) {
    const auto& db = launcher::service().db();
    std::vector<TabInfo> tabs{
        {"PS3", "games", true, kPs3}, {"PS2", "ps2", true, kPs2}, {"PS1", "ps1", true, kPs1},
        {"PSP", "psp", true, kPsp}, {"GameCube", "cube", true, kGameCube},
    };
    const auto present = db.rom_systems_present();
    const auto& systems = retro::systems();
    size_t shown = 0;
    for (size_t i = 0; i < systems.size(); ++i) {
        const auto& name = systems[i].system;
        if (std::find(present.begin(), present.end(), name) == present.end()) continue;
        tabs.push_back({system_label(name), system_icon(name), true, kFirstSystem + int(i)});
        ++shown;
    }
    // ROMs whose system is unknown are only listed here.
    if (shown != 1 || present.size() > shown) tabs.push_back({"ROMs", "sys_cartridge", true, kRoms});
    tabs.push_back({"Emulators", "homebrew", true, kInstalledEmulators});
    tabs.push_back({"Homebrew", "apps", true, kHomebrew});
    tabs.push_back({"Emulator setup", "downloads", false, kEmulators});
    tabs.push_back({"webMAN", "tools", false, kWebman});
    tabs.push_back({"Settings", "settings", false, kSettings});
    return tabs;
}

std::vector<std::string> tab_names(const Context& ctx) {
    std::vector<std::string> names;
    for (const TabInfo& tab : tab_list(ctx)) names.push_back(tab.name);
    return names;
}

std::unique_ptr<Screen> make_tab_screen(const Context& ctx, int tab) {
    using P = webman::GamePlatform;
    switch (tab) {
        case kPs3: return make_launcher_screen(ctx, tab, P::PS3);
        case kPs2: return make_launcher_screen(ctx, tab, P::PS2);
        case kPs1: return make_launcher_screen(ctx, tab, P::PS1);
        case kPsp: return make_launcher_screen(ctx, tab, P::PSP);
        case kGameCube: return make_launcher_screen(ctx, tab, P::GameCube);
        case kInstalledEmulators: return make_launcher_screen(ctx, tab, P::Emulator);
        case kHomebrew: return make_launcher_screen(ctx, tab, P::Homebrew);
        case kEmulators: return make_retro_screen(ctx, tab);
        case kWebman: return make_webman_screen(ctx, tab);
        case kSettings: return make_settings_screen(ctx, tab);
        default: break;
    }
    const auto& systems = retro::systems();
    if (tab >= kFirstSystem && size_t(tab - kFirstSystem) < systems.size())
        return make_launcher_screen(ctx, tab, P::ROM, systems[tab - kFirstSystem].system);
    return make_launcher_screen(ctx, kRoms, P::ROM);
}

}
