#include "ui/screens/common.h"

#include "core/i18n.h"
#include "launcher/launcher.h"
#include "ui/sound.h"
#include "webman/webman_client.h"

namespace ui {
namespace detail {

namespace {

struct ActionRow {
    std::string label;
    std::string detail;
    std::function<void()> run;
    bool destructive = false;
};

class WebmanScreen : public Screen {
public:
    WebmanScreen(const Context& context, int tab) : Screen(context), tab_(tab) {}
    int tab() const override { return tab_; }

    std::vector<Hint> hints() const override {
        return {{kCircle, "Library"}, {kSquare, "Refresh"}, {kCross, "Controls", true, true}};
    }

    void update(const Input& in) override {
        if (in.press(kCircle)) { ctx.app.switch_tab(0); return; }
        if (in.press(kSquare)) {
            LOG("webMAN: manual refresh");
            launcher::service().poll_vitals_if_due(true);
            launcher::service().refresh_mounts_async();
            ctx.app.toast("Refreshing webMAN status...");
        }
        if (in.press(kCross)) {
            if (actions_.empty()) rebuild_actions();
            std::vector<MenuItem> items;
            for (const auto& row : actions_) {
                MenuItem item{row.label, nullptr, row.run, nullptr};
                item.destructive = row.destructive;
                items.push_back(std::move(item));
            }
            open_menu(ctx, "webMAN controls", std::move(items));
        }
    }

    void draw(Canvas& c) override {
        const auto& t = theme();
        const auto& m = ctx.metrics;
        const int x = m.margin_x, y = m.grid_y;
        const auto v = launcher::service().vitals();
        gfx::draw_text(c, Face::SansBold, 34, x, m.content_top, "webMAN", t.text);
        const int pitch = m.content_w / 3;
        auto metric = [&](int i, const char* label, int value, const char* unit) {
            const int left = x + i*pitch;
            c.fill_rounded({left,y,pitch-16,136},16,t.surface);
            gfx::draw_text(c, Face::SansSemiBold, m.small_px, left+24, y+20, label, t.muted);
            const auto text = v.reachable && value >= 0 ? std::to_string(value) + unit : "--";
            gfx::draw_text(c, Face::SansBold, 42, left+24, y+58, text, t.accent);
        };
        metric(0, "CPU", v.cpu_c, " C");
        metric(1, "RSX", v.rsx_c, " C");
        metric(2, "Fan", v.fan_percent, "%");
        gfx::draw_text(c, Face::SansSemiBold, m.body_px, x, y+180, "Storage", t.text);
        std::string mounts;
        for (const auto& mount : launcher::service().mounts()) {
            if (!mounts.empty()) mounts += "   /   ";
            mounts += mount.name;
        }
        gfx::draw_wrapped(c, Face::Sans, m.small_px, x, y+234, m.content_w,
            mounts.empty() ? "Press Square to check connected drives." : mounts, t.muted);
        gfx::draw_text(c, Face::Sans, m.small_px, x, y+350,
                       "Press X for library sync, disc and fan controls.", t.muted);
    }

private:
    void run_cmd(const std::string& url, const std::string& toast_ok) {
        std::string msg;
        if (launcher::service().send_webman_command(url, msg)) ctx.app.toast(toast_ok);
        else ctx.app.toast(msg);
    }

    void rebuild_actions() {
        actions_.clear();

        actions_.push_back({"Sync ZLuncher Database", "Scan webMAN, PS3 HDD, USB, Net & ROMs", [this] {
                                if (launcher::service().sync_library_async(true)) {
                                    ctx.app.toast("Syncing library...");
                                } else {
                                    ctx.app.toast("Sync already running");
                                }
                            }});
        actions_.push_back({"Refresh webMAN XML & Categories", "/refresh.ps3", [this] {
                                run_cmd(webman::refresh_xml_url(launcher::service().config()),
                                        "webMAN XML refresh requested");
                            }});
        actions_.push_back({"Unmount Current Game / ISO", "/mount.ps3?unmount", [this] {
                                run_cmd(webman::unmount_url(launcher::service().config()), "Unmounted");
                            }});
        actions_.push_back({"Fan Control (Manual / Dynamic / SYSCON)", "Adjust PS3 fan curve", [this] {
                                std::vector<MenuItem> items;
                                items.push_back({"SYSCON (PS3 Default)", nullptr, [this] {
                                                     run_cmd(webman::fan_syscon_url(launcher::service().config()),
                                                             "Fan set to SYSCON");
                                                 }});
                                for (int temp : {60, 65, 68, 70, 75}) {
                                    items.push_back({"Dynamic Auto (Max " + std::to_string(temp) + " C)", nullptr,
                                                     [this, temp] {
                                                         run_cmd(webman::fan_auto_url(launcher::service().config(), temp),
                                                                 "Fan Auto Max " + std::to_string(temp) + " C");
                                                     }});
                                }
                                for (int pct : {30, 35, 40, 50, 60, 70, 80}) {
                                    items.push_back({"Manual " + std::to_string(pct) + "%", nullptr, [this, pct] {
                                                         run_cmd(
                                                             webman::fan_manual_url(launcher::service().config(), pct),
                                                             "Fan set to " + std::to_string(pct) + "%");
                                                     }});
                                }
                                open_menu(ctx, "Fan Control", std::move(items));
                            }});
        actions_.push_back({"Send XMB Popup Message", "/popup.ps3", [this] {
                                open_keyboard(ctx, "Message to show on PS3 XMB", "Hello from ZLuncher!",
                                              KeyboardKind::Text, [this](const std::string& text) {
                                                  if (!text.empty()) {
                                                      run_cmd(webman::popup_url(launcher::service().config(), text),
                                                              "Popup sent to PS3");
                                                  }
                                              });
                            }});
        actions_.push_back({"Eject / Insert Disc", "/eject.ps3 | /insert.ps3", [this] {
                                std::vector<MenuItem> items;
                                items.push_back({"Eject Disc", nullptr, [this] {
                                                     run_cmd(webman::eject_url(launcher::service().config()),
                                                             "Eject command sent");
                                                 }});
                                items.push_back({"Insert Disc", nullptr, [this] {
                                                     run_cmd(webman::insert_url(launcher::service().config()),
                                                             "Insert command sent");
                                                 }});
                                open_menu(ctx, "Disc Drive", std::move(items));
                            }});
        actions_.push_back({"Disable CFW Syscalls", "/syscall.ps3?0", [this] {
                                run_cmd(webman::disable_syscalls_url(launcher::service().config()),
                                        "CFW syscalls disabled");
                            }});
        actions_.push_back({"Restart PS3", "/restart.ps3",
                            [this] {
                                std::vector<MenuItem> items;
                                items.push_back({"Cancel", nullptr, [] {}, nullptr});
                                MenuItem soft{"Soft Restart", nullptr, [this] {
                                                  run_cmd(webman::restart_url(launcher::service().config(), false),
                                                          "Restarting PS3...");
                                              }};
                                soft.destructive = true;
                                MenuItem hard{"Hard Restart", nullptr, [this] {
                                                  run_cmd(webman::restart_url(launcher::service().config(), true),
                                                          "Hard restarting PS3...");
                                              }};
                                hard.destructive = true;
                                items.push_back(std::move(soft));
                                items.push_back(std::move(hard));
                                open_menu(ctx, "Restart PS3?", std::move(items));
                            },
                            true});
        actions_.push_back({"Shutdown PS3", "/shutdown.ps3",
                            [this] {
                                std::vector<MenuItem> items;
                                items.push_back({"Cancel", nullptr, [] {}, nullptr});
                                MenuItem off{"Shutdown Console", nullptr, [this] {
                                                 run_cmd(webman::shutdown_url(launcher::service().config()),
                                                         "Shutting down PS3...");
                                             }};
                                off.destructive = true;
                                items.push_back(std::move(off));
                                open_menu(ctx, "Shutdown PS3?", std::move(items));
                            },
                            true});
    }

    int tab_;
    std::vector<ActionRow> actions_;
};

}  // namespace

std::unique_ptr<Screen> make_webman_screen(const Context& ctx, int tab) {
    return std::make_unique<WebmanScreen>(ctx, tab);
}

}
}
