#include "ui/tab_glyphs.h"

#include <string>

#include "ui/tab_glyphs/glyph_png.h"

namespace ui {
namespace {
struct Glyph { const char* name; const tab_glyphs::GlyphPng* data; };
const Glyph kGlyphs[] = {
    {"games", &tab_glyphs::games},
    {"ps1", &tab_glyphs::ps1},
    {"ps2", &tab_glyphs::ps2},
    {"psp", &tab_glyphs::psp},
    {"dlc", &tab_glyphs::dlc},
    {"themes", &tab_glyphs::themes},
    {"avatars", &tab_glyphs::avatars},
    {"demos", &tab_glyphs::demos},
    {"updates", &tab_glyphs::updates},
    {"apps", &tab_glyphs::apps},
    {"tools", &tab_glyphs::tools},
    {"homebrew", &tab_glyphs::homebrew},
    {"emulators", &tab_glyphs::emulators},
    {"downloads", &tab_glyphs::downloads},
    {"settings", &tab_glyphs::settings},
    {"sys_nes", &tab_glyphs::sys_nes},
    {"sys_snes", &tab_glyphs::sys_snes},
    {"sys_n64", &tab_glyphs::sys_n64},
    {"sys_gb", &tab_glyphs::sys_gb},
    {"sys_gba", &tab_glyphs::sys_gba},
    {"sys_nds", &tab_glyphs::sys_nds},
    {"sys_genesis", &tab_glyphs::sys_genesis},
    {"sys_pad2", &tab_glyphs::sys_pad2},
    {"sys_handheld", &tab_glyphs::sys_handheld},
    {"sys_disc", &tab_glyphs::sys_disc},
    {"sys_threedo", &tab_glyphs::sys_threedo},
    {"sys_arcade", &tab_glyphs::sys_arcade},
    {"sys_joystick", &tab_glyphs::sys_joystick},
    {"sys_cartridge", &tab_glyphs::sys_cartridge},
    {"store", &tab_glyphs::store},
};
}

std::string tab_glyph_png(const std::string& name) {
    size_t at = sizeof(kGlyphs) / sizeof(kGlyphs[0]) - 1;
    for (size_t i = 0; i < sizeof(kGlyphs) / sizeof(kGlyphs[0]); ++i)
        if (name == kGlyphs[i].name) at = i;
    return std::string((const char*)kGlyphs[at].data->png, kGlyphs[at].data->size);
}
}
