#pragma once
#include <functional>
#include <string>
#include <vector>

#include "webman/webman_setup.h"
#include "webman/webman_types.h"

namespace webman {

std::string url_encode(const std::string& s);
std::string base_url(const WebmanConfig& cfg);
std::string mount_url(const WebmanConfig& cfg, const std::string& path);
std::string play_url(const WebmanConfig& cfg);
std::string auto_play_url(const WebmanConfig& cfg);
// Starts an installed title by its folder name in /dev_hdd0/game once the XMB is back.
std::string play_title_url(const WebmanConfig& cfg, const std::string& title_id);
std::string unmount_url(const WebmanConfig& cfg);
std::string refresh_xml_url(const WebmanConfig& cfg);
std::string cpursx_url(const WebmanConfig& cfg);
std::string fan_manual_url(const WebmanConfig& cfg, int percent);
std::string fan_auto_url(const WebmanConfig& cfg, int max_temp_c);
std::string fan_syscon_url(const WebmanConfig& cfg);
std::string popup_url(const WebmanConfig& cfg, const std::string& message);
std::string restart_url(const WebmanConfig& cfg, bool hard = false);
std::string shutdown_url(const WebmanConfig& cfg);
std::string disable_syscalls_url(const WebmanConfig& cfg);
std::string eject_url(const WebmanConfig& cfg);
std::string insert_url(const WebmanConfig& cfg);

SetupForm fetch_setup(const WebmanConfig& cfg, std::string* error = nullptr);
bool save_setup(const WebmanConfig& cfg, const SetupForm& form, std::string& error);

WebmanVitals fetch_vitals(const WebmanConfig& cfg, std::string* error = nullptr);
std::vector<WebmanMount> fetch_mounts(const WebmanConfig& cfg, const std::string& local_system_root = "");

// Ends the pause that follows two unanswered requests.
void end_quiet_time();

using ScanProgress = std::function<void(const std::string& stage, size_t found)>;
std::vector<WebmanGameEntry> scan_all_sources(const WebmanConfig& cfg, const std::string& local_system_root = "",
                                              const ScanProgress& progress = nullptr, std::string* warning = nullptr);

bool send_command(const WebmanConfig& cfg, const std::string& url, std::string& error);
bool launch_game(const WebmanConfig& cfg, const WebmanGameEntry& game, std::string& message, bool* exit_to_xmb = nullptr);
std::string cover_repository(const WebmanGameEntry& game);
std::vector<std::string> cover_candidates(const WebmanConfig& cfg, const WebmanGameEntry& game);

}
