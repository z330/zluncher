#include "ui/screens/common.h"

#include "core/i18n.h"

namespace ui {
using namespace detail;

std::vector<TabInfo> tab_list(const Context&) {
    return {
        {"PS3", "games", true},
        {"PS2", "ps2", true},
        {"PS1", "ps1", true},
        {"PSP", "psp", true},
        {"GameCube", "cube", true},
        {"ROMs", "emulators", true},
        {"Emulators", "homebrew", true},
        {"Homebrew", "apps", true},
        {"webMAN", "tools", false},
        {"Settings", "settings", false},
    };
}

std::vector<std::string> tab_names(const Context& ctx) {
    std::vector<std::string> names;
    for (const TabInfo& tab : tab_list(ctx)) names.push_back(tab.name);
    return names;
}

std::unique_ptr<Screen> make_tab_screen(const Context& ctx, int tab) {
    switch (tab) {
        case 0: return make_launcher_screen(ctx, tab, webman::GamePlatform::PS3);
        case 1: return make_launcher_screen(ctx, tab, webman::GamePlatform::PS2);
        case 2: return make_launcher_screen(ctx, tab, webman::GamePlatform::PS1);
        case 3: return make_launcher_screen(ctx, tab, webman::GamePlatform::PSP);
        case 4: return make_launcher_screen(ctx, tab, webman::GamePlatform::GameCube);
        case 5: return make_launcher_screen(ctx, tab, webman::GamePlatform::ROM);
        case 6: return make_launcher_screen(ctx, tab, webman::GamePlatform::Emulator);
        case 7: return make_launcher_screen(ctx, tab, webman::GamePlatform::Homebrew);
        case 8: return make_webman_screen(ctx, tab);
        default: return make_settings_screen(ctx, tab);
    }
}

}
