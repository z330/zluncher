#pragma once
#include <stdint.h>

#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "webman/webman_types.h"

namespace db {

enum class SortMode {
    NameAsc = 0,
    NameDesc = 1,
    MostPlayed = 2,
    RecentlyPlayed = 3,
    Platform = 4,
    Mount = 5,
};

struct QueryFilter {
    webman::GamePlatform platform = webman::GamePlatform::PS3;
    bool all_platforms = false;
    std::string search;
    std::string mount;
    std::string rom_system;
    bool favorites_only = false;
    SortMode sort = SortMode::NameAsc;
};

struct DbStats {
    size_t total = 0;
    size_t by_platform[9]{};
    uint64_t last_sync_ms = 0;
};

class GameDatabase {
public:
    bool load(const std::string& db_path);
    bool save(const std::string& db_path) const;

    void merge_scan(std::vector<webman::WebmanGameEntry>&& scanned, uint64_t now_ms, bool prune_missing = true);
    void clear();

    size_t count() const;
    size_t count(webman::GamePlatform p) const;
    DbStats stats() const;

    std::vector<size_t> query(const QueryFilter& f) const;
    bool get(size_t index, webman::WebmanGameEntry& out) const;
    std::vector<std::string> mounts_present() const;
    std::vector<std::string> rom_systems_present() const;

    bool toggle_favorite(size_t index);
    void record_launch(size_t index, uint64_t now_ms);
    void set_cover_url(size_t index, const std::string& cover_url, const std::string& expected_path = "");

private:
    void rebuild_indexes_locked();

    mutable std::mutex mu_;
    std::vector<webman::WebmanGameEntry> entries_;
    std::unordered_map<std::string, size_t> path_index_;
    std::vector<std::string> rom_systems_;
    std::vector<size_t> platform_buckets_[9];
    uint64_t last_sync_ms_ = 0;
};

}
