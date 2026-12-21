#include "content/ps3/ps3_keys.h"
#include "content/ps3/ps3_package_backend.h"
#include "content/api/backend.h"
#include "content/ps3/rules_ps3.h"
#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/text.h"
#include "content/ps3/installer_ps3.h"
#include "content/ps3/ps3_install_task.h"
#include "content/ps3/ps3_license.h"
#include "content/ps3/ps3_pkg.h"
#include "content/ps3/ps3_psn_art.h"

#ifndef PS3_APPID
#define PS3_APPID "ZLUN00001"
#endif
#ifndef ZLUN_UPDATE_REPO
#define ZLUN_UPDATE_REPO "ZeeO/zluncher"
#endif

namespace content {

namespace {

using store::Category;
using store::InstallResult;
using store::Item;

class Ps3Backend final : public Ps3PackageBackend {
public:
    Ps3Backend() {
        caps_.pending_tasks = true;
        caps_.background_download = true;
        caps_.licenses = true;
        caps_.copy_from_ext_drives = true;
        caps_.github_releases = false;
        caps_.title_id_covers = true;
        caps_.app_icon = true;
    }

    const Capabilities& caps() const override { return caps_; }
    const Strings& strings() const override { return strings_; }
    const char* self_title_id() const override { return PS3_APPID; }
    const UpdateSource& update_source() const override { return update_; }

    std::string about(const std::string& version) const override {
        return lib::Tf("ZLuncher {1} for PS3 - Built by ZeeO.", {version}) + "\n" +
               lib::T("A fast PS3 game & ROM launcher powered by webMAN MOD, supporting PS3, PS2, PS1, PSP, GameCube, ROMs, "
                      "and emulators across all internal, USB, and network mounts.") + "\n" +
               lib::T("Stores a compact local database so large libraries load instantly without hammering webMAN.") + "\n" +
               lib::Tf("Database and settings live in {1}.", {"/dev_hdd0/game/" PS3_APPID "/USRDIR/data"});
    }
    std::string credits() const override {
        return std::string("- ") + lib::T("Created by ZeeO.") + "\n- " +
               lib::T("Built with PSL1GHT and webMAN MOD HTTP API.");
    }

    const std::vector<Category>& tab_order() const override { return ps3::tab_order(); }
    Category classify_game(const Item& item) const override { return ps3::classify_game(item); }
    Box box(const Item& item) const override { return ps3::box(item); }
    void first_start(store::Config& config, const std::function<void()>& save_config) override {
        if (store::offer_homebrew_catalog(config)) {
            LOG("catalog: the Homebrew tab uses the built-in homebrew catalog (Settings > Content sources changes it)");
            save_config();
        }
        ps3::import_pkgi_lists(config, save_config);
    }
    std::string download_root() const override { return "/dev_hdd0/packages/"; }
    std::string system_root() const override { return "/dev_hdd0"; }

    bool on_fat32_drive(const std::string& path) const override { return lib::starts_with(path, "/dev_usb"); }

    bool license_missing(const std::string& rap) const override { return store::license::rap_missing(rap); }
    const char* license_label(const std::string& rap) const override { return ps3::license_label(rap); }
    LicenseResult prepare_license(const Item& item) override {
        const store::license::Result r = store::license::prepare(item);
        LicenseResult out;
        out.ok = r.ok;
        out.message = r.message;
        return out;
    }

    Installed scan_installed() override { return ps3::scan_installed(system_root()); }
    uint64_t rescan_interval_ms() const override { return 15000; }
    std::string installed_sfo(const Item& item) override { return ps3::installed_sfo(system_root(), item); }
    std::string delete_problem(const Item& item) override { return ps3::delete_problem(system_root(), item, self_title_id()); }

    InstallResult install_local(const std::string& file, const Item& item) override {
        return store::ps3::platform_install_local(file, item);
    }
    store::InstallTaskProgress query_task(int32_t task) override { return store::ps3::query_install_task(task); }
    bool release_task(int32_t task, bool stop, std::string& problem) override {
        return store::ps3::release_install_task(task, stop, problem);
    }
    const char* start_place(const Item& item) override { return ps3::start_place(item, installed_sfo(item)); }
    std::string installed_content_id(const Item& item) override { return ps3::installed_content_id(system_root(), item); }
    InstallResult remove(const Item& item) override { return store::ps3::delete_app(item); }

    bool waiting_install(const Item& item) override { return store::ps3::waiting_for_xmb(item); }
    bool in_downloads(const Item& item) override { return store::ps3::in_xmb_downloads(item); }
    std::vector<PendingInstall> pending_installs() override {
        std::vector<PendingInstall> out;
        for (const auto& pending : store::ps3task::pending_installs()) out.push_back({pending.content_id, pending.path});
        return out;
    }
    bool remove_waiting(const Item& item, std::string& message) override {
        return store::ps3::remove_waiting_for_xmb(item, message);
    }
    std::string background_download_problem(const Item& item) override {
        return store::ps3::background_download_problem(item);
    }
    InstallResult download_in_background(const Item& item) override { return store::ps3::download_in_background(item); }
    bool remove_from_downloads(const Item& item, std::string& message) override {
        return store::ps3::remove_from_xmb_downloads(item, message);
    }

    bool set_app_icon(const std::string& png, std::string& problem) override {
        const std::string path = "/dev_hdd0/game/" PS3_APPID "/ICON0.PNG";
        std::string current;
        if (lib::read_file(path, current, 1 << 20) && current == png) return true;
        if (lib::write_file_atomic(path, png)) return true;
        problem = N_("Could not change the app icon.");
        return false;
    }

private:
    Capabilities caps_;
    Strings strings_{
        "PS3",
        "PS3",
        N_("Send to XMB"),
        "Package Manager > Install Package Files > Standard",
        "Game > Package Manager > Install Package Files",
        store::ps3::kXmbInstallPlace,
        N_("In RPCS3: quit ZLuncher, choose File > Boot VSH/XMB and press the PS button once. In the Game column, "
           "select \xE2\x98\x85 Install with this title and press X, then leave with Emulation > Stop."),
        N_("Waiting in XMB - in RPCS3: File > Boot VSH/XMB, then Game > \xE2\x98\x85 Install"),
    };
    UpdateSource update_{ZLUN_UPDATE_REPO, "/dev_hdd0/packages", "/dev_hdd0/packages/ZLuncher-update.pkg"};
};

Ps3Backend g_ps3;

}

Backend& platform_backend() {
    store::license::use_console_paths(true);
    return g_ps3;
}

}
