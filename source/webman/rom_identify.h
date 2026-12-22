#pragma once
#include <stddef.h>

#include <string>

namespace webman {

// Enough of a file for every signature below. SNES headers sit last, at 0x101C0 with a copier header.
constexpr size_t kIdentifyBytes = 0x10200;

// The ROM system a file's first bytes belong to, or empty. An archive is named by its first entry's
// extension, since its data is compressed.
std::string identify_rom(const std::string& head);

// The four-letter code in a Nintendo DS header ("ADME"), or empty.
std::string nds_game_code(const std::string& head);

}
