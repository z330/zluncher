#include "ui/screens/common.h"

#include <algorithm>
#include <atomic>

#include "core/i18n.h"
#include "core/log.h"
#include "core/text.h"
#include "core/redraw.h"
#include "core/worker.h"
#include "launcher/launcher.h"
#include "retro/emulator_store.h"
#include "retro/retro_cores.h"
#include "ui/sound.h"

namespace ui {
namespace detail {

namespace {

class RetroScreen : public Screen {
public:
    RetroScreen(const Context& context, int tab) : Screen(context), tab_(tab) { refresh(); }
    int tab() const override { return tab_; }

    std::vector<Hint> hints() const override {
        return {{kCircle, "Library"}, {kSquare, "Refresh"}, {kTriangle, "Options"}, {kCross, installing_ ? "Cancel" : "Install needed", true, true}};
    }

    void resumed() override { refresh(); }

    void update(const Input& in) override {
        const bool installing = retro::emulator_store().status().running;
        if (bios_refresh_.exchange(false) || installing != installing_) refresh();
        installing_ = installing;
        if (in.press(kDown)) {
            const int last = std::max(0, int(rows_.size() + 1) / 2 - 1);
            first_row_ = std::min(first_row_ + 1, last);
        }
        if (in.press(kUp)) first_row_ = std::max(0, first_row_ - 1);
        if (in.press(kCircle)) {
            ctx.app.switch_tab(0);
            return;
        }
        if (in.press(kSquare)) {
            refresh();
            sound(Sfx::Adjust);
            ctx.app.toast("Refreshed emulators and BIOS files");
            return;
        }
        if (in.press(kTriangle)) {
            open_actions();
            return;
        }
        if (in.press(kCross)) {
            auto& store = retro::emulator_store();
            if (installing_) { store.cancel(); return; }
            std::string msg;
            const bool started = store.install_async(launcher::service().config(),
                                                     launcher::service().db().rom_systems_present(), msg);
            sound(started ? Sfx::Select : Sfx::Adjust);
            ctx.app.toast(msg);
        }
    }

    void draw(Canvas& c) override {
        const auto& t = theme();
        const auto& m = ctx.metrics;
        const int x = m.margin_x;
        const int y = m.grid_y;
        gfx::draw_text(c, Face::SansBold, 34, x, m.content_top, "Emulator setup", t.text);

        const int pitch = m.content_w / 3;
        auto card = [&](int i, const char* label, const std::string& value, Color val_color) {
            const int left = x + i * pitch;
            c.fill_rounded({left, y, pitch - 16, 126}, 16, t.surface);
            gfx::draw_text(c, Face::SansSemiBold, m.small_px, left + 24, y + 20, label, t.muted);
            const std::string ell = gfx::ellipsize(Face::SansBold, 36, value, pitch - 64);
            gfx::draw_text(c, Face::SansBold, 36, left + 24, y + 58, ell, val_color);
        };

        const auto job = retro::emulator_store().status();
        if (job.running)
            card(0, "Installing", job.current + "  " + std::to_string(job.percent) + "%", t.accent);
        else if (!job.error.empty()) card(0, "Last install", job.error, t.warning);
        else card(0, "Your library", needed_ ? std::to_string(needed_) + " to install" : "Ready", needed_ ? t.warning : t.accent);
        card(1, "Installed Cores", std::to_string(cores_.size()), cores_.empty() ? t.warning : t.accent);
        card(2, "BIOS Ready", std::to_string(bios_ready_) + " / " + std::to_string(bios_total_),
             bios_ready_ == bios_total_ ? t.accent : t.warning);

        const int list_y = y + 150;
        gfx::draw_text(c, Face::SansSemiBold, m.body_px, x, list_y, "Systems found in your library come first", t.text);

        const int cols = 2;
        const int col_w = (m.content_w - 24) / cols;
        const int row_h = 46;
        int row = 0;
        int col = 0;
        for (size_t i = first_row_ * cols; i < rows_.size(); ++i) {
            const auto& sys = rows_[i];
            const int cx = x + col * (col_w + 24);
            const int cy = list_y + 48 + row * row_h;
            if (cy + row_h > m.footer_top - 48) break;


            c.fill_rounded({cx, cy, col_w, row_h - 8}, 10, gfx::with_alpha(t.surface, 180));
            gfx::draw_text(c, Face::SansSemiBold, m.small_px, cx + 16, cy + 8, sys.system, sys.present ? t.text : t.muted);

            const int sw = gfx::text_width(Face::Sans, m.small_px, sys.status);
            gfx::draw_text(c, Face::Sans, m.small_px, cx + col_w - 16 - sw, cy + 8, sys.status,
                           sys.present && !sys.ready ? t.warning : t.muted);

            ++col;
            if (col >= cols) {
                col = 0;
                ++row;
            }
        }

        gfx::draw_text(c, Face::Sans, m.small_px, x, m.footer_top - 36,
                       "Games open in our own builds and come back here when you quit them.", t.muted);
    }

private:
    void refresh() {
        const std::string tid = launcher::service().config().retroarch_title_id;
        active_id_ = retro::active_title_id(tid);
        cores_ = retro::scan_installed_cores(tid);
        bios_ready_ = 0;
        bios_total_ = 0;
        rows_.clear();
        const auto present = launcher::service().db().rom_systems_present();
        needed_ = retro::emulator_store().missing(present).size();
        for (const auto& sys : retro::systems()) {
            if (sys.system == "PS1" || sys.system == "PSP") continue;  // webMAN runs these
            Row row;
            row.system = sys.system;
            row.present = std::find(present.begin(), present.end(), sys.system) != present.end();
            const std::string core = retro::pick_core(cores_, sys.system, "");
            const bool bios = retro::bios_present(tid, sys);
            row.ready = !core.empty() && bios;
            row.status = core.empty() ? "Not installed"
                         : lib::starts_with(core, retro::own_cores_dir()) ? "Ready"
                                                                         : "Older build, does not return here";
            if (!bios) row.status += "  |  needs " + sys.bios_file;
            rows_.push_back(std::move(row));
            if (!sys.bios_file.empty()) {
                ++bios_total_;
                if (retro::bios_present(tid, sys)) ++bios_ready_;
            }
        }
        std::stable_sort(rows_.begin(), rows_.end(), [](const Row& a, const Row& b) { return a.present > b.present; });
    }

    struct Row {
        std::string system, status;
        bool present = false, ready = false;
    };
    std::vector<Row> rows_;
    size_t needed_ = 0;
    bool installing_ = false;

    void open_actions() {
        const std::string tid = launcher::service().config().retroarch_title_id;
        std::vector<MenuItem> items;

        items.push_back({"Launch RetroArch Menu", nullptr, [this, tid] {
                             std::string msg;
                             if (!retro::launch_menu(tid, msg)) {
                                 sound(Sfx::Error);
                                 ctx.app.toast(msg);
                             } else {
                                 ctx.app.toast(msg);
                             }
                         }});

        items.push_back({"Download Missing BIOS Files", nullptr, [this, tid] {
                             if (bios_downloading_.exchange(true)) {
                                 ctx.app.toast("BIOS download already in progress");
                                 return;
                             }
                             ctx.app.toast("Downloading missing BIOS files...");
                             lib::run_async([this, tid] {
                                 int got = 0;
                                 int failed = 0;
                                 for (const auto& sys : retro::systems()) {
                                     if (sys.bios_file.empty() || retro::bios_present(tid, sys)) continue;
                                     std::string msg;
                                     if (retro::download_bios(tid, sys, msg)) ++got;
                                     else ++failed;
                                 }
                                 bios_downloading_ = false;
                                 bios_refresh_ = true;
                                 lib::request_redraw();
                                 LOG("retro: BIOS download complete (got=%d failed=%d)", got, failed);
                             });
                         }});

        items.push_back({"RetroArch Config (retroarch.cfg)", nullptr, [this] { open_cfg_menu(); }});

        items.push_back({"List Installed Cores (" + std::to_string(cores_.size()) + ")", nullptr, [this] {
                             std::vector<MenuItem> list;
                             if (cores_.empty()) {
                                 list.push_back({"No .SELF cores found in USRDIR/cores", nullptr, [] {}});
                             } else {
                                 for (const auto& ic : cores_) {
                                     list.push_back({ic.label + " (" + ic.title_id + ")", nullptr,
                                                     [this, ic] { ctx.app.toast(ic.full_path); }});
                                 }
                             }
                             open_menu(ctx, "Installed RetroArch Cores", std::move(list));
                         }});

        open_menu(ctx, "RetroArch", std::move(items));
    }

    void open_cfg_menu() {
        const std::string tid = launcher::service().config().retroarch_title_id;
        auto cfg = retro::load_retro_cfg(tid);
        auto onoff = [](bool b) -> std::string { return b ? "On" : "Off"; };
        std::vector<MenuItem> items;

        items.push_back({"Bilinear Filtering: " + onoff(cfg.video_smooth), nullptr, [this, tid, cfg]() mutable {
                             cfg.video_smooth = !cfg.video_smooth;
                             retro::save_retro_cfg(tid, cfg);
                             ctx.app.toast(std::string("Bilinear filtering: ") + (cfg.video_smooth ? "On" : "Off"));
                         }});
        items.push_back({"VSync: " + onoff(cfg.video_vsync), nullptr, [this, tid, cfg]() mutable {
                             cfg.video_vsync = !cfg.video_vsync;
                             retro::save_retro_cfg(tid, cfg);
                             ctx.app.toast(std::string("VSync: ") + (cfg.video_vsync ? "On" : "Off"));
                         }});
        items.push_back({"Rewind: " + onoff(cfg.rewind_enable), nullptr, [this, tid, cfg]() mutable {
                             cfg.rewind_enable = !cfg.rewind_enable;
                             retro::save_retro_cfg(tid, cfg);
                             ctx.app.toast(std::string("Rewind: ") + (cfg.rewind_enable ? "On" : "Off"));
                         }});
        items.push_back({"Auto-Save State: " + onoff(cfg.savestate_auto_save), nullptr, [this, tid, cfg]() mutable {
                             cfg.savestate_auto_save = !cfg.savestate_auto_save;
                             retro::save_retro_cfg(tid, cfg);
                             ctx.app.toast(std::string("Auto-Save State: ") + (cfg.savestate_auto_save ? "On" : "Off"));
                         }});
        items.push_back({"Auto-Load State: " + onoff(cfg.savestate_auto_load), nullptr, [this, tid, cfg]() mutable {
                             cfg.savestate_auto_load = !cfg.savestate_auto_load;
                             retro::save_retro_cfg(tid, cfg);
                             ctx.app.toast(std::string("Auto-Load State: ") + (cfg.savestate_auto_load ? "On" : "Off"));
                         }});
        items.push_back({"Show FPS: " + onoff(cfg.fps_show), nullptr, [this, tid, cfg]() mutable {
                             cfg.fps_show = !cfg.fps_show;
                             retro::save_retro_cfg(tid, cfg);
                             ctx.app.toast(std::string("Show FPS: ") + (cfg.fps_show ? "On" : "Off"));
                         }});
        items.push_back({"Menu Driver: " + cfg.menu_driver, nullptr, [this, tid, cfg]() mutable {
                             if (cfg.menu_driver == "xmb") cfg.menu_driver = "ozone";
                             else if (cfg.menu_driver == "ozone") cfg.menu_driver = "rgui";
                             else cfg.menu_driver = "xmb";
                             retro::save_retro_cfg(tid, cfg);
                             ctx.app.toast("RetroArch menu driver: " + cfg.menu_driver);
                         }});

        open_menu(ctx, "retroarch.cfg (" + active_id_ + ")", std::move(items));
    }

    int tab_;
    std::string active_id_;
    std::vector<retro::InstalledCore> cores_;
    int bios_ready_ = 0;
    int bios_total_ = 0;
    std::atomic<bool> bios_downloading_{false};
    std::atomic<bool> bios_refresh_{false};
    int first_row_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_retro_screen(const Context& ctx, int tab) {
    return std::make_unique<RetroScreen>(ctx, tab);
}

}  // namespace detail
}  // namespace ui
