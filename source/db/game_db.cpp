#include "db/game_db.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>

#include "core/fs.h"
#include "webman/webman_parser.h"

namespace db {

namespace {

constexpr char kMagic[4] = {'Z', 'L', 'D', 'B'};
constexpr uint32_t kVersion = 1;

void write_u8(std::string& out, uint8_t v) { out.push_back((char)v); }
void write_u32(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back((char)((v >> (i * 8)) & 0xFF));
}
void write_u64(std::string& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back((char)((v >> (i * 8)) & 0xFF));
}
void write_str(std::string& out, const std::string& s) {
    const uint32_t len = (uint32_t)std::min<size_t>(s.size(), 65535);
    write_u32(out, len);
    out.append(s.data(), len);
}

bool read_u8(const std::string& in, size_t& off, uint8_t& v) {
    if (off + 1 > in.size()) return false;
    v = (uint8_t)in[off++];
    return true;
}
bool read_u32(const std::string& in, size_t& off, uint32_t& v) {
    if (off + 4 > in.size()) return false;
    v = 0;
    for (int i = 0; i < 4; ++i) v |= ((uint32_t)(uint8_t)in[off++]) << (i * 8);
    return true;
}
bool read_u64(const std::string& in, size_t& off, uint64_t& v) {
    if (off + 8 > in.size()) return false;
    v = 0;
    for (int i = 0; i < 8; ++i) v |= ((uint64_t)(uint8_t)in[off++]) << (i * 8);
    return true;
}
bool read_str(const std::string& in, size_t& off, std::string& s) {
    uint32_t len = 0;
    if (!read_u32(in, off, len) || off + len > in.size()) return false;
    s.assign(in.data() + off, len);
    off += len;
    return true;
}

std::string to_lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool icontains(const std::string& haystack, const std::string& needle_lower) {
    if (needle_lower.empty()) return true;
    return to_lower(haystack).find(needle_lower) != std::string::npos;
}

// Reclassify older databases as well as fresh scans. Disc games have separate paths.
void classify_install(webman::WebmanGameEntry& g) {
    using P = webman::GamePlatform;
    if (!g.is_installed_pkg || g.platform != P::PS3) return;
    const auto& id = g.id;
    for (const char* emulator : {"SCZG00001", "SSNE10000", "PCSR00002", "SLDS00030", "PGBA00001", "PS3VECX01"})
        if (id == emulator) { g.platform = P::Emulator; return; }
    // Only recognized retail/PSN game namespaces belong in the PS3 library.
    if (id.size() == 9 && id.find_first_not_of("0123456789", 4) == std::string::npos) {
        for (const char* prefix : {"NPUB","NPUA","NPEB","NPEA","NPJB","NPJA","NPJJ","NPHB","NPHA",
                                   "NPKB","NPKA","BLUS","BCUS","BLES","BCES","BLJS","BCJS","BLJM",
                                   "BCAS","BLAS","BCKS","BLKS","BCJM"})
            if (id.compare(0,4,prefix) == 0 && id.compare(0,5,"BLES8") != 0) return;
    }
    g.platform = P::Homebrew;
}

}  // namespace

void GameDatabase::rebuild_indexes_locked() {
    path_index_.clear();
    path_index_.reserve(entries_.size());
    std::set<std::string> systems;
    for (auto& b : platform_buckets_) b.clear();
    for (size_t i = 0; i < entries_.size(); ++i) {
        auto& game = entries_[i];
        classify_install(game);
        if (game.platform == webman::GamePlatform::ROM) {
            std::string system, core;
            // A system read from the file itself is better than the path's guess.
            if (webman::classify_path_platform(game.path, &system, &core) == webman::GamePlatform::ROM &&
                !system.empty() && !webman::rom_system_is_guess(game.path)) {
                game.rom_system = std::move(system);
                game.emulator_core = std::move(core);
            }
        }
        if (game.platform == webman::GamePlatform::ROM && !game.rom_system.empty()) systems.insert(game.rom_system);
        if (!entries_[i].path.empty()) path_index_[entries_[i].path] = i;
        const size_t p = (size_t)entries_[i].platform;
        if (p < 9) platform_buckets_[p].push_back(i);
    }
    rom_systems_.assign(systems.begin(), systems.end());
}

bool GameDatabase::load(const std::string& db_path) {
    std::string data;
    if (!lib::read_file(db_path, data, 128ull * 1024 * 1024)) return false;
    if (data.size() < 20 || std::memcmp(data.data(), kMagic, 4) != 0) return false;

    size_t off = 4;
    uint32_t ver = 0, cnt = 0;
    uint64_t sync_ms = 0;
    if (!read_u32(data, off, ver) || ver != kVersion) return false;
    if (!read_u32(data, off, cnt)) return false;
    if (!read_u64(data, off, sync_ms)) return false;

    std::vector<webman::WebmanGameEntry> loaded;
    loaded.reserve(cnt);
    for (uint32_t i = 0; i < cnt; ++i) {
        webman::WebmanGameEntry g;
        uint8_t plat = 0, lkind = 0, flags = 0;
        if (!read_str(data, off, g.id) || !read_str(data, off, g.title) || !read_str(data, off, g.path) ||
            !read_str(data, off, g.mount) || !read_str(data, off, g.cover_url) ||
            !read_str(data, off, g.backdrop_url) || !read_str(data, off, g.rom_system) ||
            !read_str(data, off, g.emulator_core) || !read_str(data, off, g.version) ||
            !read_u64(data, off, g.size_bytes) || !read_u32(data, off, g.play_count) ||
            !read_u64(data, off, g.last_played_ms) || !read_u8(data, off, plat) || !read_u8(data, off, lkind) ||
            !read_u8(data, off, flags)) {
            return false;
        }
        g.platform = plat <= 8 ? (webman::GamePlatform)plat : webman::GamePlatform::Other;
        g.launch_kind = lkind <= 4 ? (webman::LaunchKind)lkind : webman::LaunchKind::WebmanMountAndPlay;
        g.is_iso = (flags & 1) != 0;
        g.is_folder = (flags & 2) != 0;
        g.is_installed_pkg = (flags & 4) != 0;
        g.favorite = (flags & 8) != 0;
        loaded.push_back(std::move(g));
    }

    std::lock_guard<std::mutex> lock(mu_);
    entries_ = std::move(loaded);
    last_sync_ms_ = sync_ms;
    rebuild_indexes_locked();
    return true;
}

bool GameDatabase::save(const std::string& db_path) const {
    std::string out;
    {
        std::lock_guard<std::mutex> lock(mu_);
        out.reserve(20 + entries_.size() * 128);
        out.append(kMagic, 4);
        write_u32(out, kVersion);
        write_u32(out, (uint32_t)entries_.size());
        write_u64(out, last_sync_ms_);

        for (const auto& g : entries_) {
            write_str(out, g.id);
            write_str(out, g.title);
            write_str(out, g.path);
            write_str(out, g.mount);
            write_str(out, g.cover_url);
            write_str(out, g.backdrop_url);
            write_str(out, g.rom_system);
            write_str(out, g.emulator_core);
            write_str(out, g.version);
            write_u64(out, g.size_bytes);
            write_u32(out, g.play_count);
            write_u64(out, g.last_played_ms);
            write_u8(out, (uint8_t)g.platform);
            write_u8(out, (uint8_t)g.launch_kind);
            const uint8_t flags = (g.is_iso ? 1 : 0) | (g.is_folder ? 2 : 0) | (g.is_installed_pkg ? 4 : 0) |
                                  (g.favorite ? 8 : 0);
            write_u8(out, flags);
        }
    }
    return lib::write_file_atomic(db_path, out);
}

void GameDatabase::merge_scan(std::vector<webman::WebmanGameEntry>&& scanned, uint64_t now_ms, bool prune_missing) {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<webman::WebmanGameEntry> next;
    next.reserve(scanned.size() + (prune_missing ? 0 : entries_.size()));
    std::unordered_map<std::string, size_t> seen_new;
    seen_new.reserve(scanned.size());

    for (auto& g : scanned) {
        if (g.path.empty()) continue;
        if (!seen_new.emplace(g.path, next.size()).second) continue;
        auto it = path_index_.find(g.path);
        if (it != path_index_.end()) {
            const auto& prev = entries_[it->second];
            g.play_count = prev.play_count;
            g.last_played_ms = prev.last_played_ms;
            g.favorite = prev.favorite;
            if (g.cover_url.empty()) g.cover_url = prev.cover_url;
            if (g.backdrop_url.empty()) g.backdrop_url = prev.backdrop_url;
        }
        next.push_back(std::move(g));
    }

    if (!prune_missing) {
        for (const auto& old : entries_) {
            if (seen_new.find(old.path) == seen_new.end()) {
                seen_new.emplace(old.path, next.size());
                next.push_back(old);
            }
        }
    }

    entries_ = std::move(next);
    last_sync_ms_ = now_ms;
    rebuild_indexes_locked();
}

void GameDatabase::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    entries_.clear();
    path_index_.clear();
    rom_systems_.clear();
    for (auto& b : platform_buckets_) b.clear();
    last_sync_ms_ = 0;
}

size_t GameDatabase::count() const {
    std::lock_guard<std::mutex> lock(mu_);
    return entries_.size();
}

size_t GameDatabase::count(webman::GamePlatform p) const {
    std::lock_guard<std::mutex> lock(mu_);
    const size_t idx = (size_t)p;
    return idx < 9 ? platform_buckets_[idx].size() : 0;
}

DbStats GameDatabase::stats() const {
    std::lock_guard<std::mutex> lock(mu_);
    DbStats s;
    s.total = entries_.size();
    s.last_sync_ms = last_sync_ms_;
    for (size_t i = 0; i < 9; ++i) s.by_platform[i] = platform_buckets_[i].size();
    return s;
}

std::vector<size_t> GameDatabase::query(const QueryFilter& f) const {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<size_t> out;
    const std::string q = to_lower(f.search);

    auto consider = [&](size_t idx) {
        const auto& g = entries_[idx];
        if (f.favorites_only && !g.favorite) return;
        if (!f.mount.empty() && g.mount != f.mount) return;
        if (!f.rom_system.empty()) {
            if (f.rom_system.find(',') != std::string::npos) {
                bool match = false;
                size_t start = 0;
                while (start <= f.rom_system.size()) {
                    const size_t comma = f.rom_system.find(',', start);
                    const size_t len = (comma == std::string::npos ? f.rom_system.size() : comma) - start;
                    if (g.rom_system.size() == len && f.rom_system.compare(start, len, g.rom_system) == 0) {
                        match = true;
                        break;
                    }
                    if (comma == std::string::npos) break;
                    start = comma + 1;
                }
                if (!match) return;
            } else if (g.rom_system != f.rom_system) {
                return;
            }
        }
        if (!q.empty() && !icontains(g.title, q) && !icontains(g.id, q) && !icontains(g.rom_system, q)) return;
        out.push_back(idx);
    };

    if (f.all_platforms) {
        out.reserve(entries_.size());
        for (size_t i = 0; i < entries_.size(); ++i) consider(i);
    } else {
        const size_t p = (size_t)f.platform;
        if (p < 9) {
            out.reserve(platform_buckets_[p].size());
            for (size_t idx : platform_buckets_[p]) consider(idx);
        }
    }

    std::sort(out.begin(), out.end(), [&](size_t a, size_t b) {
        const auto& ea = entries_[a];
        const auto& eb = entries_[b];
        const bool art_a = !ea.cover_url.empty() && ea.cover_url.front() == '/';
        const bool art_b = !eb.cover_url.empty() && eb.cover_url.front() == '/';
        if (art_a != art_b) return art_a;
        switch (f.sort) {
            case SortMode::NameDesc: return ea.title > eb.title;
            case SortMode::MostPlayed:
                if (ea.play_count != eb.play_count) return ea.play_count > eb.play_count;
                return ea.title < eb.title;
            case SortMode::RecentlyPlayed:
                if (ea.last_played_ms != eb.last_played_ms) return ea.last_played_ms > eb.last_played_ms;
                return ea.title < eb.title;
            case SortMode::Platform:
                if (ea.platform != eb.platform) return ea.platform < eb.platform;
                return ea.title < eb.title;
            case SortMode::Mount:
                if (ea.mount != eb.mount) return ea.mount < eb.mount;
                return ea.title < eb.title;
            case SortMode::NameAsc:
            default:
                if (ea.favorite != eb.favorite) return ea.favorite > eb.favorite;
                return ea.title < eb.title;
        }
    });
    return out;
}

bool GameDatabase::get(size_t index, webman::WebmanGameEntry& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    if (index >= entries_.size()) return false;
    out = entries_[index];
    return true;
}

std::vector<std::string> GameDatabase::mounts_present() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::set<std::string> s;
    for (const auto& g : entries_)
        if (!g.mount.empty()) s.insert(g.mount);
    return std::vector<std::string>(s.begin(), s.end());
}

std::vector<std::string> GameDatabase::rom_systems_present() const {
    std::lock_guard<std::mutex> lock(mu_);
    return rom_systems_;
}

bool GameDatabase::toggle_favorite(size_t index) {
    std::lock_guard<std::mutex> lock(mu_);
    if (index >= entries_.size()) return false;
    entries_[index].favorite = !entries_[index].favorite;
    return entries_[index].favorite;
}

void GameDatabase::record_launch(size_t index, uint64_t now_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    if (index >= entries_.size()) return;
    ++entries_[index].play_count;
    entries_[index].last_played_ms = now_ms;
}

void GameDatabase::set_cover_url(size_t index, const std::string& cover_url, const std::string& expected_path) {
    std::lock_guard<std::mutex> lock(mu_);
    if (index >= entries_.size()) return;
    if (!expected_path.empty() && entries_[index].path != expected_path) return;
    entries_[index].cover_url = cover_url;
}

}
