#pragma once
#include <string>
#include <vector>

#include "webman/webman_types.h"

namespace webman {

WebmanVitals parse_cpursx_html(const std::string& html);
std::vector<WebmanGameEntry> parse_mygames_xml(const std::string& xml);
std::vector<WebmanGameEntry> parse_games_html(const std::string& html, const std::string& base_url = "");
std::vector<WebmanMount> parse_mounts_html(const std::string& html);
std::vector<std::string> parse_directory_html(const std::string& html, const std::string& base_path);

GamePlatform classify_path_platform(const std::string& path, std::string* rom_system = nullptr,
                                    std::string* emulator_core = nullptr);
std::string mount_of_path(const std::string& path);
std::string title_from_filename(const std::string& path);
std::string extract_title_id(const std::string& text);

}
