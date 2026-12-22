#pragma once
// Reopens ZLuncher when a game started through webMAN ends. webMAN MOD runs /dev_hdd0/ingame.bat when a game
// starts and /dev_hdd0/onxmb.bat when the XMB comes back; ours are marked blocks, so other lines are kept.
//
// Starting a game passes through the XMB too, so there are two flag files: ZLuncher leaves "pending", the game's
// start turns it into "return", and only then does the next visit to the XMB open ZLuncher.
#include <string>

#include "core/fs.h"
#include "core/text.h"

namespace launcher {

constexpr const char* kReturnPending = "/dev_hdd0/tmp/zluncher.pending";
constexpr const char* kReturnReady = "/dev_hdd0/tmp/zluncher.return";

inline std::string set_script_block(const std::string& script, const std::string& block) {
    static const std::string begin = "# ZLuncher begin", end = "# ZLuncher end";
    std::string out = script;
    const size_t a = out.find(begin);
    const size_t b = a == std::string::npos ? a : out.find(end, a);
    if (b != std::string::npos) {
        size_t stop = b + end.size();
        while (stop < out.size() && (out[stop] == '\r' || out[stop] == '\n')) ++stop;
        out.erase(a, stop - a);
    }
    if (block.empty()) return out;
    if (!out.empty() && out.back() != '\n') out += "\n";
    return out + begin + "\n" + block + end + "\n";
}

inline bool update_return_scripts(const std::string& hdd, bool on) {
    const std::string pending = kReturnPending, ready = kReturnReady;
    const struct { const char* file; std::string block; } scripts[] = {
        {"ingame.bat", "if exist " + pending + "\ndel " + ready + "\nren " + pending + "=" + ready + "\nend if\n"},
        {"onxmb.bat", "if exist " + ready + "\ndel " + ready + "\n/play.ps3?ZLUN00001\nend if\n"},
    };
    bool ok = true;
    for (const auto& s : scripts) {
        const auto path = lib::join_path(hdd, s.file);
        std::string text;
        const bool exists = lib::file_exists(path);
        // Never replace a script that could not be read.
        if (exists && !lib::read_file(path, text, 64 * 1024)) { ok = false; continue; }
        const auto next = set_script_block(text, on ? s.block : "");
        if (next == text) continue;
        ok = (next.empty() ? lib::remove_file(path) : lib::write_file_atomic(path, next)) && ok;
    }
    return ok;
}

}  // namespace launcher
