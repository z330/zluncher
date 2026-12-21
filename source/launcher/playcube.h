#pragma once
#include <atomic>
#include <cstdio>
#include <cstring>
#include "core/fs.h"
#include "core/text.h"
#include "core/worker.h"
#include "net/http.h"
#include "webman/webman_client.h"

namespace launcher {
struct CubeCopy {
    std::atomic<int> percent{0};
    std::atomic<bool> cancelled{false};
};

// One cache directory per release. PlayCube only sees the selected directory.
inline std::string prepare_cube(const webman::WebmanConfig& cfg, const std::string& source,
                                const std::string& data_root, const std::shared_ptr<CubeCopy>& job,
                                const lib::CancelToken& gone) {
    if (!lib::starts_with(source, cfg.gamecube_share + "/") || source.find("/../") != std::string::npos)
        return "GameCube source changed. Sync the library.";
    if (lib::dir_exists("/dev_usb007")) return "USB007 is occupied. Disconnect that drive first.";
    const auto name = lib::file_name(source);
    uint64_t hash = 1469598103934665603ull;
    for (unsigned char c : source) hash = (hash ^ c) * 1099511628211ull;
    const auto dir = lib::join_path(data_root, "PlayCube/" + std::to_string(hash));
    const auto file = lib::join_path(dir, name);
    auto stop = [job,gone] { return gone->load() || job->cancelled.load(); };
    if (!lib::file_exists(file)) {
        if (!lib::make_dirs(dir)) return "Cannot create the PlayCube cache.";
        lib::HttpRequest req;
        req.url = webman::base_url(cfg) + webman::url_encode(source);
        req.timeout_seconds = 1200;
        req.stop = stop;
        auto space = [&](uint64_t, uint64_t total, std::string& error) {
            uint64_t available = 0;
            if (total < 1024 || total > 2ull*1024*1024*1024) {
                error = "Unexpected GameCube file size.";
                return false;
            }
            if (!lib::free_space(dir, available) || available < total + 512ull*1024*1024) {
                error = "Not enough free HDD space for this game.";
                return false;
            }
            return true;
        };
        auto progress = [&](uint64_t done, uint64_t total) {
            if (total) job->percent = (int)(done * 100 / total);
            return !stop() && done <= total;
        };
        auto response = lib::http_download(req, file, progress, false, space);
        if (!response.ok()) return stop() ? "Copy cancelled." : lib::describe_failure(response);
    }
    if (stop()) return "Copy cancelled.";
    FILE* fp = lib::open_file(file, "rb");
    if (!fp) return "Cannot read the cached game.";
    char header[32]{};
    const size_t n = fread(header, 1, sizeof(header), fp);
    fclose(fp);
    if (n != sizeof(header) || header[0] == '<' ||
        (lib::ends_with(name, ".rvz") && memcmp(header, "RVZ", 3) != 0))
        return "Invalid GameCube image in the local cache.";
    std::string error;
    if (lib::dir_exists("/dev_usb007") ||
        !webman::send_command(cfg, webman::base_url(cfg) + "/remap_ps3/dev_usb007/GCISO&to=" +
                              webman::url_encode(dir), error) ||
        lib::file_size("/dev_usb007/GCISO/" + name) != lib::file_size(file))
        return "USB007 mapping failed. " + error;
    return {};
}
}
