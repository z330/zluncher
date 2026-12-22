#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

#include "webman/webman_types.h"

namespace webman {

WebmanVitals parse_cpursx_html(const std::string& html);
std::vector<WebmanGameEntry> parse_mygames_xml(const std::string& xml);
std::vector<WebmanGameEntry> parse_games_html(const std::string& html, const std::string& base_url = "");
std::vector<WebmanMount> parse_mounts_html(const std::string& html);
std::vector<std::string> parse_directory_html(const std::string& html, const std::string& base_path);
std::vector<std::string> parse_directory_html(const std::string& html, const std::string& base_path,
                                              std::unordered_set<std::string>* directories,
                                              std::unordered_map<std::string, uint64_t>* sizes = nullptr);
// System files people keep beside their games ("panafz10.bin").
bool is_bios_file(const std::string& path);
// A cartridge archive too large for one game is a whole set ("NES Mega Pack.zip").
bool is_rom_collection(const std::string& path, const std::string& rom_system, uint64_t size);
// Files of one folder to leave out: alternate, hacked and bad dumps ("Game (U) [b1].bin") that have a
// clean copy of the same game ("Game (U) [!].bin") beside them.
std::unordered_set<std::string> redundant_dumps(const std::vector<std::string>& files);


GamePlatform classify_path_platform(const std::string& path, std::string* rom_system = nullptr,
                                    std::string* emulator_core = nullptr);
std::string mount_of_path(const std::string& path);
// The emulator core a ROM system uses by default; empty for an unknown system.
std::string system_core(const std::string& system);
// The system a folder is named after ("Nintendo - Game Boy (Verified)" -> "GB"), or empty.
std::string system_for_folder(const std::string& folder);
// True when neither the extension nor a folder names the system: the file itself has to be read.
bool rom_system_is_guess(const std::string& path);
std::string title_from_filename(const std::string& path);
std::string extract_title_id(const std::string& text);

}
