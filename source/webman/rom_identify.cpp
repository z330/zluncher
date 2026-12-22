#include "webman/rom_identify.h"

#include <cctype>
#include <cstring>

#include "webman/webman_parser.h"
#include "webman/webman_types.h"

namespace webman {
namespace {

bool at(const std::string& d, size_t offset, const char* bytes, size_t size) {
    return offset + size <= d.size() && std::memcmp(d.data() + offset, bytes, size) == 0;
}

template <size_t N>
bool at(const std::string& d, size_t offset, const char (&text)[N]) {
    return at(d, offset, text, N - 1);
}

unsigned le16(const std::string& d, size_t offset) {
    return (unsigned char)d[offset] | (unsigned)(unsigned char)d[offset + 1] << 8;
}

// The internal header stores a checksum and its complement; the title is printable.
bool snes_header(const std::string& d, size_t base) {
    if (base + 0x20 > d.size()) return false;
    if (le16(d, base + 0x1C) + le16(d, base + 0x1E) != 0xFFFF) return false;
    for (size_t i = 0; i < 21; ++i)
        if ((unsigned char)d[base + i] < 0x20) return false;
    return true;
}

std::string zip_entry_system(const std::string& d) {
    if (d.size() < 30) return "";
    const size_t length = le16(d, 26);
    if (!length || 30 + length > d.size()) return "";
    const std::string name = d.substr(30, length);
    std::string system;
    if (classify_path_platform("/" + name, &system) == GamePlatform::ROM && !rom_system_is_guess("/" + name)) return system;
    return "";
}

}  // namespace

std::string identify_rom(const std::string& d) {
    if (at(d, 0, "PK\x03\x04")) return zip_entry_system(d);
    if (at(d, 0, "NES\x1A") || at(d, 0, "UNIF")) return "NES";
    if (at(d, 0, "FDS\x1A") || at(d, 0, "\x01*NINTENDO-HVC*")) return "Famicom Disk System";
    if (at(d, 0, "\x80\x37\x12\x40") || at(d, 0, "\x37\x80\x40\x12") || at(d, 0, "\x40\x12\x37\x80")) return "N64";
    if (at(d, 0, "LYNX", 5)) return "Atari Lynx";
    if (at(d, 1, "ATARI7800")) return "Atari 7800";
    if (at(d, 0, "COPYRIGHT BY SNK") || at(d, 0, " LICENSED BY SNK")) return "Neo Geo Pocket";
    if (at(d, 0, "g GCE")) return "Vectrex";
    // The boot logos every licensed cartridge has to carry.
    if (at(d, 0xC0, "\x24\xFF\xAE\x51\x69\x9A\xA2\x21")) return "NDS";
    if (at(d, 0x04, "\x24\xFF\xAE\x51\x69\x9A\xA2\x21")) return "GBA";
    if (at(d, 0x104, "\xCE\xED\x66\x66\xCC\x0D\x00\x0B")) return ((unsigned char)d[0x143] & 0x80) ? "GBC" : "GB";
    // Discs, as 2048-byte sectors and as raw 2352-byte ones.
    for (size_t base : {size_t(0), size_t(16)}) {
        if (at(d, base, "\x01\x5A\x5A\x5A\x5A\x5A\x01")) return "3DO";
        if (at(d, base, "SEGADISCSYSTEM") || at(d, base, "SEGABOOTDISC")) return "Sega CD";
    }
    if (at(d, 0x8008, "PLAYSTATION") || at(d, 0x9320, "PLAYSTATION")) return "PS1";
    if (at(d, 0x100, "SEGA 32X")) return "Sega 32X";
    if (at(d, 0x100, "SEGA") || at(d, 0x101, "SEGA")) return "Genesis";
    for (size_t base : {size_t(0x7FF0), size_t(0x3FF0), size_t(0x1FF0)}) {
        if (!at(d, base, "TMR SEGA")) continue;
        const int region = (unsigned char)d[base + 15] >> 4;
        return region >= 5 && region <= 7 ? "Game Gear" : "Master System";
    }
    for (size_t base : {size_t(0x7FC0), size_t(0xFFC0), size_t(0x81C0), size_t(0x101C0)})
        if (snes_header(d, base)) return "SNES";
    return "";
}

std::string nds_game_code(const std::string& d) {
    if (!at(d, 0xC0, "\x24\xFF\xAE\x51\x69\x9A\xA2\x21")) return "";
    const std::string code = d.substr(0x0C, 4);
    for (unsigned char c : code)
        if (!std::isupper(c) && !std::isdigit(c)) return "";
    return code;
}

}
