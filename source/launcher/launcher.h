#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "db/game_db.h"
#include "webman/webman_types.h"

namespace launcher {

struct SyncStatus {
    bool running = false;
    std::string stage;
    size_t found = 0;
    std::string last_error;
};

struct CoverDownloadStatus {
    bool running = false;
    size_t done = 0;
    size_t total = 0;
    size_t downloaded = 0;
    bool cancelled = false;
};

// Where the user was when a game was started.
struct Resume {
    std::string tab, path;
};

class LauncherService {
public:
    void init(const std::string& data_root, const std::string& local_system_root);
    void shutdown();

    webman::WebmanConfig config() const;
    void set_config(const webman::WebmanConfig& cfg);
    void save_config() const;

    db::GameDatabase& db() { return db_; }
    const db::GameDatabase& db() const { return db_; }
    std::string db_path() const;

    webman::WebmanVitals vitals() const;
    void poll_vitals_if_due(bool force = false);
    std::vector<webman::WebmanMount> mounts() const;
    void refresh_mounts_async();

    SyncStatus sync_status() const;
    bool sync_library_async(bool prune_missing = true);

    CoverDownloadStatus cover_status() const;
    // retry_missing asks again for covers no source had.
    bool download_covers_async(bool retry_missing = false);
    void cancel_cover_download();

    // local_path replaces a network game's path with its copy on the HDD. tab is reopened on return.
    bool launch_entry(size_t db_index, std::string& message, const std::string& local_path = "",
                      const std::string& tab = "");
    std::string resume_tab() const { return resume_.tab; }
    std::string take_resume_path();  // once
    // Has webMAN reopen ZLuncher after PS3, PS2, PS1 and PSP games.
    bool set_return_after_games(bool on);
    bool send_webman_command(const std::string& url, std::string& message);

private:
    std::string data_root_;
    std::string local_system_root_;
    Resume resume_;
    void install_needed_emulators();

    mutable std::mutex cfg_mu_;
    webman::WebmanConfig cfg_;

    db::GameDatabase db_;

    mutable std::mutex vitals_mu_;
    webman::WebmanVitals vitals_;
    std::vector<webman::WebmanMount> mounts_;
    uint64_t last_vitals_poll_ms_ = 0;
    std::atomic<bool> vitals_in_flight_{false};
    std::atomic<bool> mounts_in_flight_{false};

    mutable std::mutex sync_mu_;
    SyncStatus sync_;

    mutable std::mutex cover_mu_;
    CoverDownloadStatus cover_dl_;
    bool start_cover_download(bool after_sync);
    bool cover_pending_ = false;
    std::atomic<bool> cover_cancel_{false};
    std::atomic<bool> exiting_for_launch_{false};
    uint64_t covers_at_ms_ = 0;  // UI thread: when an interrupted cover download goes on
};

LauncherService& service();

}
