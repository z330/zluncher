#pragma once
// Emulators run as programs of their own and cannot open webMAN's /net paths, so a network ROM is copied to
// the HDD before it starts. The most recently played games stay there.
#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "launcher/transfer.h"

namespace launcher {

// The files a .cue or .m3u names, as plain names beside it. A name with a folder in it is refused.
inline std::vector<std::string> sheet_files(const std::string& text, bool cue) {
    std::vector<std::string> out;
    for (auto line : lib::split(text, '\n')) {
        line = lib::trim(line);
        if (cue) {
            if (line.size() < 6 || (line.compare(0, 5, "FILE ") != 0 && line.compare(0, 5, "file ") != 0)) continue;
            const size_t open = line.find('"'), close = line.rfind('"');
            if (open != std::string::npos && close > open) line = line.substr(open + 1, close - open - 1);
            else line = line.substr(5, line.find_last_of(' ') - 5);
        } else if (line.empty() || line[0] == '#') continue;
        if (line.empty() || line[0] == '.' || line.find_first_of("/\\") != std::string::npos) continue;
        if (std::find(out.begin(), out.end(), line) == out.end()) out.push_back(line);
    }
    return out;
}

inline std::string lower_ext(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    std::string ext = dot == std::string::npos ? "" : path.substr(dot);
    for (char& c : ext) c = (char)tolower((unsigned char)c);
    return ext;
}

inline std::string fetch_rom(const webman::WebmanConfig& cfg, const std::string& path, const std::string& dir,
                             const std::shared_ptr<TransferJob>& job, const lib::CancelToken& gone, int depth = 0) {
    const auto local = lib::join_path(dir, lib::file_name(path));
    auto error = copy_net_to_local(cfg, path, local, job, gone, false);
    if (!error.empty() || depth > 1) return error;
    const auto ext = lower_ext(path);
    if (ext != ".cue" && ext != ".m3u") return "";
    std::string text;
    if (!lib::read_file(local, text, 1024 * 1024)) return "Cannot read " + local;
    for (const auto& name : sheet_files(text, ext == ".cue")) {
        job->percent = 0;
        error = fetch_rom(cfg, lib::join_path(lib::parent_dir(path), name), dir, job, gone, depth + 1);
        if (!error.empty()) return name + ": " + error;
    }
    return "";
}

inline uint64_t folder_bytes(const std::string& dir) {
    std::vector<lib::DirEntry> files;
    uint64_t total = 0;
    if (lib::list_dir(dir, files))
        for (const auto& f : files) total += f.size;
    return total;
}

struct CacheEntry {
    std::string name, system;  // folder in RomCache; empty system: from before ZLuncher kept it
};

inline std::vector<CacheEntry> read_cache_index(const std::string& root) {
    std::string text;
    lib::read_file(lib::join_path(root, "index.txt"), text, 256 * 1024);
    std::vector<CacheEntry> order;
    for (const auto& line : lib::split(text, '\n')) {
        const auto name = line.substr(0, 16);
        if (name.size() == 16 && name.find_first_not_of("0123456789abcdef") == std::string::npos &&
            (line.size() == 16 || line[16] == ' '))
            order.push_back({name, line.size() > 17 ? line.substr(17) : ""});
    }
    return order;
}

inline void write_cache_index(const std::string& root, const std::vector<CacheEntry>& order) {
    std::string out;
    for (const auto& entry : order) out += entry.name + (entry.system.empty() ? "" : " " + entry.system) + "\n";
    lib::write_file_atomic(lib::join_path(root, "index.txt"), out);
}

// Limits in bytes; 0 is no limit.
struct CacheLimits {
    uint64_t total = 0;
    std::function<uint64_t(const std::string& system)> system;
};

inline CacheLimits cache_limits(const webman::WebmanConfig& cfg) {
    constexpr uint64_t kGb = 1024ull * 1024 * 1024;
    return {(uint64_t)std::max(0, cfg.cache_total_gb) * kGb,
            [cfg](const std::string& system) { return (uint64_t)std::max(0, webman::cache_limit_gb(cfg, system)) * kGb; }};
}

// Drops the games played longest ago until each system and the whole fit their limits, and until needed bytes are
// free on the disk. order is newest first; its first entry, the game about to start, always stays. incoming is what
// that game will take when it is not copied yet.
inline void trim_rom_cache(const std::string& root, std::vector<CacheEntry>& order, const CacheLimits& limits,
                           uint64_t incoming = 0) {
    std::map<std::string, uint64_t> used;
    uint64_t total = 0;
    std::vector<CacheEntry> kept;
    for (const auto& entry : order) {
        const auto dir = lib::join_path(root, entry.name);
        const uint64_t size = kept.empty() ? std::max(incoming, folder_bytes(dir)) : folder_bytes(dir);
        const uint64_t limit = limits.system ? limits.system(entry.system) : 0;
        const uint64_t mine = used[entry.system] += size;
        bool fits = !limit || mine <= limit;
        if (fits) {
            total += size;
            fits = !limits.total || total <= limits.total;
        }
        if (kept.empty() || fits) kept.push_back(entry);
        else {
            LOG("rom cache: removing %s (%s)", entry.name.c_str(), entry.system.c_str());
            lib::remove_tree(dir);
        }
    }
    constexpr uint64_t kSpare = 512ull * 1024 * 1024;
    uint64_t available = 0;
    while (incoming && kept.size() > 1 && lib::free_space(root, available) &&
           available + folder_bytes(lib::join_path(root, kept.front().name)) < incoming + kSpare) {
        lib::remove_tree(lib::join_path(root, kept.back().name));
        kept.pop_back();
    }
    order = std::move(kept);
}

// Bytes used by each system's cached games.
inline std::map<std::string, uint64_t> cache_usage(const std::string& data_root) {
    const auto root = lib::join_path(data_root, "RomCache");
    std::map<std::string, uint64_t> used;
    for (const auto& entry : read_cache_index(root)) used[entry.system] += folder_bytes(lib::join_path(root, entry.name));
    return used;
}

inline void clear_rom_cache(const std::string& data_root) { lib::remove_tree(lib::join_path(data_root, "RomCache")); }

// Copies a network game into the cache. Sets local to the copy; returns an error text or nothing.
inline std::string prepare_rom(const webman::WebmanConfig& cfg, const std::string& path, const std::string& system,
                               uint64_t size, const std::string& data_root, const std::shared_ptr<TransferJob>& job,
                               const lib::CancelToken& gone, std::string& local, const CacheLimits& limits) {
    if (!is_network_path(path) || path.find("/../") != std::string::npos) return "Unsupported location: " + path;
    uint64_t hash = 1469598103934665603ull;
    for (unsigned char c : path) hash = (hash ^ c) * 1099511628211ull;
    char name[17];
    snprintf(name, sizeof name, "%016llx", (unsigned long long)hash);
    const auto root = lib::join_path(data_root, "RomCache");
    const auto dir = lib::join_path(root, name);
    local = lib::join_path(dir, lib::file_name(path));
    if (local.size() > 250) return "This game's file name is too long.";

    std::vector<CacheEntry> order{{name, system}};
    for (auto& entry : read_cache_index(root))
        if (entry.name != name) order.push_back(std::move(entry));
    if (!lib::make_dirs(dir)) return "Cannot create " + dir;
    trim_rom_cache(root, order, limits, size);
    write_cache_index(root, order);
    const auto error = fetch_rom(cfg, path, dir, job, gone);
    if (!error.empty()) return error;
    trim_rom_cache(root, order, limits);  // a disc's tracks count now as well
    write_cache_index(root, order);
    return "";
}

}  // namespace launcher
