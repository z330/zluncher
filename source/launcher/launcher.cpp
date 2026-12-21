#ifdef LIB_PS3
#include "platform/live_log.h"
#endif
#include "launcher/launcher.h"

#include <atomic>
#include <thread>
#include "gfx/image.h"
#include "gfx/image_cache.h"

#include "core/fs.h"
#include "core/json.h"
#include "core/log.h"
#include "core/redraw.h"
#include "core/worker.h"
#include "net/http.h"
#include "pal/services.h"
#include "webman/webman_client.h"

namespace launcher {

namespace {
LauncherService g_service;
uint64_t fnv1a_64(const std::string& s);
bool looks_like_image(const std::string& bytes);
}

LauncherService& service() { return g_service; }

std::string LauncherService::db_path() const { return lib::join_path(data_root_, "zluncher.db"); }

void LauncherService::init(const std::string& data_root, const std::string& local_system_root) {
    data_root_ = data_root;
    const auto shots = lib::join_path(data_root, "Screenshots");
    lib::make_dirs(shots);
    gfx::image_set_fetcher([this, shots](const std::string& url, std::string& bytes) {
        const auto at = url.find("/Named_Snaps/");
        if (at == std::string::npos) return false;
        const auto path = lib::join_path(shots, std::to_string(fnv1a_64(url)) + ".png");
        if (lib::read_file(path, bytes, 2 * 1024 * 1024) && looks_like_image(bytes)) return true;
        if (config().art_source == 3) return false;
        lib::HttpRequest req;
        req.url = url;
        req.max_bytes = 2 * 1024 * 1024;
        req.timeout_seconds = 10;
        auto response = lib::http_request(req);
        if (!response.ok() || !looks_like_image(response.body)) return false;
        bytes = std::move(response.body);
        return lib::write_file_atomic(path, bytes);
    });
    local_system_root_ = local_system_root == "/dev_hdd0" ? "" : local_system_root;

    std::string cfg_text;
    if (lib::read_file(lib::join_path(data_root_, "zluncher.json"), cfg_text, 1024 * 1024)) {
        bool ok = false;
        const lib::Json j = lib::Json::parse(cfg_text, &ok);
        if (ok && j.is_object()) {
            std::lock_guard<std::mutex> lock(cfg_mu_);
            if (j.has("host")) cfg_.host = j["host"].str("127.0.0.1");
            if (j.has("port")) cfg_.port = (int)j["port"].integer(80);
            if (j.has("timeout_s")) cfg_.timeout_s = (int)j["timeout_s"].integer(6);
            if (j.has("vitals_poll_ms")) cfg_.vitals_poll_ms = (int)j["vitals_poll_ms"].integer(5000);
            if (j.has("auto_play_after_mount")) cfg_.auto_play_after_mount = j["auto_play_after_mount"].boolean(true);
            const auto source = j["art_source"].integer(0);
            if (source >= 0 && source <= 3) cfg_.art_source = (int)source;
            if (j.has("gamecube_share")) cfg_.gamecube_share = j["gamecube_share"].str();
            if (j.has("retroarch_title_id")) cfg_.retroarch_title_id = j["retroarch_title_id"].str("SSNE10000");
            if (j["enabled_mounts"].is_array()) {
                cfg_.enabled_mounts.clear();
                for (const auto& m : j["enabled_mounts"].items()) {
                    const std::string s = m.str();
                    if (!s.empty()) cfg_.enabled_mounts.push_back(s);
                }
            }
        }
    }

    if (db_.load(db_path())) {
        LOG("zluncher: loaded %zu titles from local database", db_.count());
    } else {
        LOG("zluncher: no existing database yet at %s", db_path().c_str());
    }
}

void LauncherService::shutdown() { cancel_cover_download(); db_.save(db_path()); }

webman::WebmanConfig LauncherService::config() const {
    std::lock_guard<std::mutex> lock(cfg_mu_);
    return cfg_;
}

void LauncherService::set_config(const webman::WebmanConfig& cfg) {
    {
        std::lock_guard<std::mutex> lock(cfg_mu_);
        cfg_ = cfg;
    }
    save_config();
}

void LauncherService::save_config() const {
    webman::WebmanConfig c = config();
    lib::Json j = lib::Json::object();
    j.set("host", c.host);
    j.set("port", c.port);
    j.set("timeout_s", c.timeout_s);
    j.set("vitals_poll_ms", c.vitals_poll_ms);
    j.set("auto_play_after_mount", c.auto_play_after_mount);
    j.set("art_source", c.art_source);
    j.set("gamecube_share", c.gamecube_share);
    j.set("retroarch_title_id", c.retroarch_title_id);
    lib::Json mounts = lib::Json::array();
    for (const auto& m : c.enabled_mounts) mounts.push(m);
    j.set("enabled_mounts", std::move(mounts));
    lib::write_file_atomic(lib::join_path(data_root_, "zluncher.json"), j.dump(true));
}

webman::WebmanVitals LauncherService::vitals() const {
    std::lock_guard<std::mutex> lock(vitals_mu_);
    return vitals_;
}

void LauncherService::poll_vitals_if_due(bool force) {
    const uint64_t now = pal::installed() ? pal::clock().now_ms() : 0;
    const webman::WebmanConfig c = config();
    {
        std::lock_guard<std::mutex> lock(vitals_mu_);
        if (!force && last_vitals_poll_ms_ != 0 && now >= last_vitals_poll_ms_ &&
            now - last_vitals_poll_ms_ < (uint64_t)std::max(1500, c.vitals_poll_ms)) {
            return;
        }
    }
    if (vitals_in_flight_.exchange(true)) return;

    lib::run_async([this, c, now] {
        std::string err;
        webman::WebmanVitals v = webman::fetch_vitals(c, &err);
        {
            std::lock_guard<std::mutex> lock(vitals_mu_);
            last_vitals_poll_ms_ = now;
            if (v.reachable) vitals_ = std::move(v);
            else vitals_.reachable = false;
        }
        vitals_in_flight_ = false;
        lib::request_redraw();
    });
}

std::vector<webman::WebmanMount> LauncherService::mounts() const {
    std::lock_guard<std::mutex> lock(vitals_mu_);
    return mounts_;
}

void LauncherService::refresh_mounts_async() {
    if (mounts_in_flight_.exchange(true)) return;
    const webman::WebmanConfig c = config();
    const std::string sys_root = local_system_root_;
    lib::run_async([this, c, sys_root] {
        auto m = webman::fetch_mounts(c, sys_root);
        {
            std::lock_guard<std::mutex> lock(vitals_mu_);
            mounts_ = std::move(m);
        }
        mounts_in_flight_ = false;
        lib::request_redraw();
    });
}

SyncStatus LauncherService::sync_status() const {
    std::lock_guard<std::mutex> lock(sync_mu_);
    return sync_;
}

bool LauncherService::sync_library_async(bool prune_missing) {
    if (cover_status().running) return false;
    {
        std::lock_guard<std::mutex> lock(sync_mu_);
        if (sync_.running) return false;
        sync_.running = true;
        sync_.stage = "Connecting to webMAN...";
        sync_.found = 0;
        sync_.last_error.clear();
    }

    const webman::WebmanConfig c = config();
    const std::string sys_root = local_system_root_;
    const std::string dbp = db_path();
    const uint64_t now = pal::installed() ? pal::clock().now_ms() : 0;

    lib::run_async([this, c, sys_root, dbp, now, prune_missing] {
        std::string warn;
        auto found = webman::scan_all_sources(
            c, sys_root,
            [this](const std::string& stage, size_t count) {
                std::lock_guard<std::mutex> lock(sync_mu_);
                sync_.stage = stage;
                sync_.found = count;
                lib::request_redraw();
            },
            &warn);

        db_.merge_scan(std::move(found), now, prune_missing);
        db_.save(dbp);

        {
            std::lock_guard<std::mutex> lock(sync_mu_);
            sync_.running = false;
            sync_.found = db_.count();
            sync_.stage = "Complete";
            sync_.last_error = warn;
        }
        lib::request_redraw();
        download_covers_async();
    });
    return true;
}

namespace {

uint64_t fnv1a_64(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

bool looks_like_image(const std::string& bytes) {
    if (bytes.size() < 16) return false;
    int w = 0, h = 0;
    return gfx::image_dimensions(bytes, w, h) && w > 0 && h > 0 && int64_t(w) * h <= 2304000;
}

}  // namespace

CoverDownloadStatus LauncherService::cover_status() const {
    std::lock_guard<std::mutex> lock(cover_mu_);
    return cover_dl_;
}

void LauncherService::cancel_cover_download() { cover_cancel_ = true; }

bool LauncherService::download_covers_async() {
    if (sync_status().running) return false;
    {
        std::lock_guard<std::mutex> lock(cover_mu_);
        if (cover_dl_.running) return false;
        cover_dl_.running = true;
        cover_dl_.done = 0;
        cover_dl_.total = 0;
        cover_dl_.downloaded = 0;
        cover_dl_.cancelled = false;
    }
    cover_cancel_ = false;

    const std::string covers_dir = lib::join_path(data_root_, "Covers");
    lib::make_dirs(covers_dir);
    const webman::WebmanConfig cfg = config();
    const std::string dbp = db_path();

    lib::run_async([this, covers_dir, cfg, dbp] {
        // Keep only indices in the queue. Each worker owns one response at a time.
        std::vector<size_t> queue;
        const auto cached = [&covers_dir](const webman::WebmanGameEntry& g) {
            const auto key = g.id.empty() ? std::to_string(fnv1a_64(g.path)) : g.id;
            return lib::join_path(covers_dir, key + ".img");
        };
        const size_t n = db_.count();
        for (size_t i = 0; i < n && !cover_cancel_; ++i) {
            webman::WebmanGameEntry g;
            if (!db_.get(i, g)) continue;
            if (!g.cover_url.empty() && g.cover_url[0] == '/' && lib::file_exists(g.cover_url)) continue;

            const auto local_path = cached(g);
            if (lib::file_exists(local_path)) {
                db_.set_cover_url(i, local_path);
                continue;
            }
            // Drop stale webMAN paths so unavailable artwork sorts below cached images.
            if (!g.cover_url.empty() && g.cover_url.front() == '/') db_.set_cover_url(i, "");
            auto urls = webman::cover_candidates(cfg, g);
            if (!urls.empty()) queue.push_back(i);
        }

        {
            std::lock_guard<std::mutex> lock(cover_mu_);
            cover_dl_.total = queue.size();
        }
        lib::request_redraw();

        if (!queue.empty()) {
            std::atomic<size_t> next_idx{0};
            constexpr int kThreads = 2;
            std::vector<std::thread> workers;
            workers.reserve(kThreads);

            for (int t = 0; t < kThreads; ++t) {
                workers.emplace_back([&] {
                    while (!cover_cancel_) {
                        const size_t qi = next_idx.fetch_add(1);
                        if (qi >= queue.size()) break;
                        const size_t index = queue[qi];
                        webman::WebmanGameEntry game;
                        if (!db_.get(index, game)) continue;
                        const auto local_path = cached(game);
                        bool got = false;
                        for (const std::string& url : webman::cover_candidates(cfg, game)) {
                            if (cover_cancel_) break;
                            lib::HttpRequest req;
                            req.url = url;
                            req.timeout_seconds = 6;
                            req.max_bytes = 2 * 1024 * 1024;
                            const lib::HttpResponse resp = lib::http_request(req);
                            if (resp.ok() && looks_like_image(resp.body)) {
                                if (lib::write_file_atomic(local_path, resp.body)) {
                                    db_.set_cover_url(index, local_path);
                                    got = true;
                                }
                                break;
                            }
                        }
                        {
                            std::lock_guard<std::mutex> lock(cover_mu_);
                            ++cover_dl_.done;
                            if (got) ++cover_dl_.downloaded;
                        }
                        lib::request_redraw();
                    }
                });
            }
            for (auto& w : workers) w.join();
        }
        db_.save(dbp);

        {
            std::lock_guard<std::mutex> lock(cover_mu_);
            cover_dl_.running = false;
            cover_dl_.cancelled = cover_cancel_.load();
        }
        lib::request_redraw();
    });
    return true;
}

bool LauncherService::launch_entry(size_t db_index, std::string& message) {
    // Once we are exiting to the XMB for auto-play, ignore further presses:
    // a second mount would replace the queued game.
    if (exiting_for_launch_.load()) {
        message = "Launching...";
        return false;
    }
    webman::WebmanGameEntry entry;
    if (!db_.get(db_index, entry)) {
        message = "Game entry not found.";
        return false;
    }
    const uint64_t now = pal::installed() ? pal::clock().now_ms() : 0;
    bool exit_to_xmb = false;
    const bool ok = webman::launch_game(config(), entry, message, &exit_to_xmb);
    if (ok) {
        db_.record_launch(db_index, now);
        db_.save(db_path());
#ifdef LIB_PS3
        if (exit_to_xmb && pal::installed()) {
            // Return through App::shutdown before exiting to the XMB.
            exiting_for_launch_.store(true);
            platform::request_remote_exit();
        }
#else
        (void)exit_to_xmb;
#endif
    }
    return ok;
}

bool LauncherService::send_webman_command(const std::string& url, std::string& message) {
    std::string err;
    if (webman::send_command(config(), url, err)) {
        message = "Command sent to webMAN";
        poll_vitals_if_due(true);
        return true;
    }
    message = err.empty() ? "webMAN command failed" : err;
    return false;
}

}
