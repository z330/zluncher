#pragma once
// Move/copy game images between network shares (/netN via webMAN) and local
// drives (/dev_hdd0, /dev_usbNNN). Network -> local streams over webMAN's HTTP
// file server; local -> network asks webMAN to copy (/copy.ps3) and then checks
// the destination listing, since webMAN answers 200 either way.
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "core/fs.h"
#include "core/text.h"
#include "core/worker.h"
#include "net/http.h"
#include "webman/webman_client.h"

namespace launcher {

struct TransferJob {
    std::atomic<int> percent{0};
    std::atomic<bool> cancelled{false};
    std::atomic<bool> indeterminate{false};
    std::string label;
};

inline bool is_network_path(const std::string& p) { return lib::starts_with(p, "/net"); }

// "/net0/PS3ISO/sub/Game.iso" -> "/net0", "PS3ISO/sub/Game.iso".
inline bool split_game_path(const std::string& path, std::string& mount, std::string& rest) {
    static const char* const kFolders[] = {"PS3ISO", "PS2ISO", "PSXISO", "PSPISO", "ROMS",
                                           "GAMECUBE", "GCISO", "DVDISO", "BDISO", "GAMES", "GAMEZ"};
    if (path.size() < 2 || path[0] != '/') return false;
    const size_t slash = path.find('/', 1);
    if (slash == std::string::npos) return false;
    mount = path.substr(0, slash);
    for (const char* f : kFolders) {
        const std::string needle = "/" + std::string(f) + "/";
        const size_t at = path.find(needle, slash);
        if (at != std::string::npos) {
            rest = path.substr(at + 1);
            return true;
        }
    }
    return false;
}

// Destinations offered for a game: local drives for network games and vice versa.
inline std::vector<std::string> transfer_targets(const webman::WebmanConfig& cfg, const std::string& path) {
    std::vector<std::string> out;
    if (is_network_path(path)) {
        if (lib::dir_exists("/dev_hdd0")) out.push_back("/dev_hdd0");
        for (int i = 0; i < 8; ++i) {
            const std::string usb = "/dev_usb00" + std::to_string(i);
            if (i != 7 && lib::dir_exists(usb)) out.push_back(usb);  // usb007 is PlayCube's slot
        }
    } else {
        for (const auto& m : cfg.enabled_mounts)
            if (is_network_path(m)) out.push_back(m);
    }
    return out;
}

inline std::vector<std::string> companion_files(const std::string& path) {
    std::vector<std::string> files{path};
    std::string low = path;
    for (char& c : low) c = (char)tolower((unsigned char)c);
    if (lib::ends_with(low, ".cue")) files.push_back(path.substr(0, path.size() - 4) + ".bin");
    return files;
}

inline std::string copy_net_to_local(const webman::WebmanConfig& cfg, const std::string& src, const std::string& dst,
                                     const std::shared_ptr<TransferJob>& job, const lib::CancelToken& gone,
                                     bool optional) {
    auto stop = [job, gone] { return gone->load() || job->cancelled.load(); };
    if (lib::file_exists(dst)) return {};
    if (!lib::make_dirs(lib::parent_dir(dst))) return "Cannot create " + lib::parent_dir(dst);
    const bool fat = lib::starts_with(dst, "/dev_usb");
    const std::string part = dst + ".part";
    lib::HttpRequest req;
    req.url = webman::base_url(cfg) + webman::url_encode(src);
    req.timeout_seconds = 3600;
    req.max_bytes = ~0ull;
    req.stop = stop;
    auto space = [&](uint64_t, uint64_t total, std::string& error) {
        uint64_t available = 0;
        if (fat && total >= 0xFFFFFFFFull) {
            error = "File is over 4 GB; FAT32 USB drives cannot hold it.";
            return false;
        }
        if (!lib::free_space(lib::parent_dir(dst), available) || available < total + 256ull * 1024 * 1024) {
            error = "Not enough free space on " + lib::parent_dir(dst);
            return false;
        }
        return true;
    };
    auto progress = [&](uint64_t done, uint64_t total) {
        if (total) job->percent = (int)(done * 100 / total);
        return !stop();
    };
    const auto resp = lib::http_download(req, part, progress, true, space);
    if (!resp.ok()) {
        if (stop()) return "Copy cancelled.";
        if (optional && resp.status == 404) return {};
        return lib::describe_failure(resp);
    }
    if (!lib::rename_file(part, dst)) return "Cannot finish writing " + dst;
    return {};
}

inline std::string copy_local_to_net(const webman::WebmanConfig& cfg, const std::string& src, const std::string& dst) {
    if (!lib::file_exists(src)) return {};
    std::string err;
    // webMAN copies synchronously inside the request; allow big ISOs time to finish.
    lib::HttpRequest req;
    req.url = webman::base_url(cfg) + "/copy.ps3" + webman::url_encode(src) + "&to=" + webman::url_encode(dst);
    req.timeout_seconds = 3600;
    const auto resp = lib::http_request(req);
    if (!resp.ok()) return lib::describe_failure(resp);
    // Confirm the file now shows up in the share's listing.
    lib::HttpRequest list;
    list.url = webman::base_url(cfg) + webman::url_encode(lib::parent_dir(dst));
    list.timeout_seconds = cfg.timeout_s;
    const auto listing = lib::http_request(list);
    if (!listing.ok() || listing.body.find(lib::file_name(dst)) == std::string::npos)
        return "webMAN could not write to the network share (is ps3netsrv read-only?)";
    return {};
}

// Copies the game (and a .bin beside a .cue) to the same folder layout on `target`.
// With `move`, deletes the local source after a verified copy (network sources are never deleted).
inline std::string transfer_game(const webman::WebmanConfig& cfg, const std::string& path, const std::string& target,
                                 bool move, const std::shared_ptr<TransferJob>& job, const lib::CancelToken& gone) {
    std::string mount, rest;
    if (!split_game_path(path, mount, rest)) return "Unsupported location: " + path;
    if (lib::ends_with(path, "/") || lib::starts_with(rest, "GAMES/") || lib::starts_with(rest, "GAMEZ/"))
        return "Folder games cannot be transferred yet; only ISO/ROM files.";
    const bool from_net = is_network_path(mount);
    const auto files = companion_files(path);
    for (size_t i = 0; i < files.size(); ++i) {
        std::string m, r;
        if (!split_game_path(files[i], m, r)) continue;
        const std::string dst = target + "/" + r;
        std::string err;
        if (from_net) {
            err = copy_net_to_local(cfg, files[i], dst, job, gone, i > 0);
        } else {
            job->indeterminate = true;
            err = copy_local_to_net(cfg, files[i], dst);
        }
        if (!err.empty()) return err;
    }
    if (move && !from_net) {
        for (const auto& f : files)
            if (lib::file_exists(f)) lib::remove_file(f);
    }
    return {};
}

}  // namespace launcher
