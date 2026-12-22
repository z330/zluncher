#include "ui/screens/common.h"
#include "ui/sound.h"
#include "core/i18n.h"
#include "launcher/launcher.h"
#include "launcher/rom_cache.h"
#include "core/worker.h"
#include "retro/retro_cores.h"
#include "net/url.h"
#include "store/endpoints.h"

namespace ui {
using namespace detail;

namespace {
struct SettingsPlace {
    int section = 0, offset = 0;
};
SettingsPlace g_settings_place;

// webMAN's own settings as last loaded, with the changes made here. UI thread only.
struct WebmanSetupState {
    webman::SetupForm form;
    std::string saved;  // the query of what webMAN has
    std::string note;
    bool busy = false;
    bool changed() const { return form.complete && webman::setup_query(form) != saved; }
};
WebmanSetupState& webman_setup() {
    static WebmanSetupState state;
    return state;
}

struct CacheUse {
    std::map<std::string, uint64_t> bytes;
    bool busy = false, loaded = false;
};
CacheUse& cache_use() {
    static CacheUse use;
    return use;
}

int step_gb(int now, int step) {
    static const int kSteps[] = {0, 1, 2, 3, 5, 10, 15, 25, 50, 100, 200};
    const int n = sizeof kSteps / sizeof *kSteps;
    int i = 0;
    while (i + 1 < n && kSteps[i + 1] <= now) ++i;
    return kSteps[(i + step + n) % n];
}
}

class SettingsScreen : public Screen {
public:
    SettingsScreen(const Context& context, int tab) : Screen(context), tab_(tab) {
        section_ = g_settings_place.section;
        offset_ = g_settings_place.offset;
        build();
        place();
    }

    int tab() const override { return tab_; }

    std::string subject() const override {
        if (in_list_) return section_ < (int)heads_.size() ? rows_[heads_[section_]].label : "";
        return index_ >= 0 && index_ < (int)rows_.size() ? rows_[index_].label : "";
    }

    bool point_at(int id) override {
        if (id >= kSectionId) {
            const int k = id - kSectionId;
            if (k < 0 || k >= (int)heads_.size()) return false;
            if (k != section_) offset_ = 0;
            section_ = k;
            in_list_ = true;
            place();
            return true;
        }
        if (id < section_begin(section_) || id >= section_end(section_) || rows_[id].heading) return false;
        offset_ = id - section_begin(section_);
        in_list_ = false;
        place();
        return true;
    }
    bool click(int id, int x, int) override {
        if (id >= kSectionId || !point_at(id)) return false;
        Row& r = rows_[index_];
        if (r.activate || !r.adjust) return false;
        const Metrics& m = ctx.metrics;
        const std::string v = "\xE2\x80\xB9  " + std::string(T(r.value)) + "  \xE2\x80\xBA";
        const int right = m.margin_x + m.content_w - 30, vw = gfx::text_width(Face::SansSemiBold, m.body_px, v);
        r.adjust(x >= right - vw && x < right - vw / 2 ? -1 : 1);
        sound(Sfx::Adjust);
        build();
        return true;
    }

    void update(const Input& in) override {
        if (right_latched_ && !in.down(kRight)) right_latched_ = false;
        if (in.press(kCircle)) {
            if (!in_list_) {
                in_list_ = true;
                sound(Sfx::Back);
                return;
            }
            ctx.app.switch_tab(0);
            return;
        }
        build();
        place();
        const int sections = (int)heads_.size();
        if (in_list_) {
            const int was = section_;
            if (in.repeat(kUp) && section_ > 0) --section_;
            if (in.repeat(kDown) && section_ < sections - 1) ++section_;
            if (section_ != was) {
                offset_ = 0;
                place();
                sound(Sfx::Move);
            }
            if ((in.press(kCross) || in.repeat(kRight)) && section_end(section_) > section_begin(section_)) {
                in_list_ = false;
                right_latched_ = in.repeat(kRight) || in.down(kRight);
                sound(Sfx::Select);
            }
            return;
        }
        const int count = section_end(section_) - section_begin(section_);
        const int was = offset_;
        if (in.repeat(kUp) && offset_ > 0) --offset_;
        if (in.repeat(kDown) && offset_ < count - 1) ++offset_;
        if (offset_ != was) {
            place();
            sound(Sfx::Move);
        }
        Row& r = rows_[index_];
        if (in.press(kCross) && r.activate && !r.disabled) r.activate();
        const bool right = in.repeat(kRight) && !right_latched_;
        if (r.adjust && (in.repeat(kLeft) || right)) {
            r.adjust(right ? 1 : -1);
            sound(Sfx::Adjust);
            build();
        } else if (in.press(kLeft)) {
            in_list_ = true;
            sound(Sfx::Back);
        }
    }

    std::vector<Hint> hints() const override {
        if (in_list_) return {{kCircle, N_("Back")}, {kCross, N_("Select")}};
        const bool row = index_ >= 0 && index_ < (int)rows_.size();
        if (row && rows_[index_].adjust && !rows_[index_].activate)
            return {{kCircle, N_("Sections")}, {kLeft | kRight, N_("Change")}};
        return {{kCircle, N_("Sections")}, {kCross, N_("Select")}};
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const bool classic = style().classic;
        const Metrics& m = ctx.metrics;
        const int body = m.body_px;
        gfx::draw_text(c, Face::SansBold, classic ? 40 : 44, m.margin_x, m.content_top, T("Settings"), t.text);
        const int line = gfx::font_metrics(Face::SansSemiBold, body).line_height;
        const int view_top = m.settings_top, view_h = m.footer_top - 14 - view_top;
        const int list_w = std::max(280, m.content_w * 3 / 10), gap = 32;
        {
            int y = view_top + 8;
            for (int k = 0; k < (int)heads_.size(); ++k) {
                const Rect row{m.margin_x, y, list_w, kRowH - 12};
                ctx.app.add_target(row, kSectionId + k);
                const bool current = k == section_, focused = current && in_list_;
                const Color ink = focused && !classic ? t.accent_text : current ? t.text : t.muted;
                if (focused) {
                    if (classic) {
                        c.fill_rounded(row, 14, t.surface_hi);
                        c.stroke_rounded({row.x - 3, row.y - 3, row.w + 6, row.h + 6}, 17, 3, t.focus);
                    } else {
                        c.fill_rounded(row, 12, t.accent);
                    }
                } else if (current) {
                    c.fill_rounded(row, 12, gfx::with_alpha(t.surface, 200));
                    c.fill_rounded({row.x, row.y + 14, 5, row.h - 28}, 2, t.accent);
                }
                const std::string label = gfx::ellipsize(Face::SansSemiBold, body, T(rows_[heads_[k]].label), row.w - 60);
                gfx::draw_text(c, Face::SansSemiBold, body, row.x + 30, row.y + (row.h - line) / 2, label, ink);
                y += kRowH;
            }
        }
        const int pane_x = m.margin_x + list_w + gap, pane_w = m.content_w - list_w - gap;
        const int first = section_begin(section_), last = section_end(section_);
        const int total = 8 + (last - first) * kRowH;
        const int selected_top = 8 + (index_ - first) * kRowH;
        if (in_list_) scroll_ = 0;
        if (selected_top - 6 < scroll_) scroll_ = selected_top - 6;
        if (selected_top + kRowH > scroll_ + view_h) scroll_ = selected_top + kRowH - view_h;
        scroll_ = std::max(0, std::min(scroll_, std::max(0, total - view_h)));
        int y = view_top + 8 - scroll_;
        const Rect view{pane_x - 8, view_top, pane_w + 16, view_h};
        c.push_clip(view);
        for (int i = first; i < last; ++i) {
            const Row& r = rows_[i];
            const std::string label = T(r.label);
            const bool on = i == index_ && !in_list_;
            const Rect row{pane_x, y, pane_w, kRowH - 12};
            const Rect shown = row.intersect(view);
            if (!shown.empty()) ctx.app.add_target(shown, i, shown.h != row.h);
            const Color ink = r.disabled ? t.faint : on && !classic ? t.accent_text : t.text;
            if (classic) {
                c.fill_rounded(row, 14, on ? t.surface_hi : gfx::with_alpha(t.surface, 170));
                if (on) c.stroke_rounded({row.x - 3, row.y - 3, row.w + 6, row.h + 6}, 17, 3, t.focus);
            } else {
                const Color focus = r.disabled ? gfx::with_alpha(t.text, 30) : t.accent;
                c.fill_rounded(row, 12, on ? focus : gfx::with_alpha(t.surface, in_list_ ? 140 : 200));
            }
            const int ty = row.y + (row.h - line) / 2;
            const int lw = gfx::text_width(Face::SansSemiBold, body, label);
            gfx::draw_text(c, Face::SansSemiBold, body, row.x + 30, ty, label, ink);
            if (!r.value.empty() || (r.activate && !r.adjust && !r.disabled)) {
                std::string v = r.value.empty() ? std::string() : std::string(T(r.value));
                if (r.adjust) v = "\xE2\x80\xB9  " + v + "  \xE2\x80\xBA";
                else if (r.activate) v += v.empty() ? "\xE2\x80\xBA" : "  \xE2\x80\xBA";
                const int avail = row.w - 60 - lw - 40;
                v = gfx::ellipsize(Face::SansSemiBold, body, v, avail);
                const int vw = gfx::text_width(Face::SansSemiBold, body, v);
                gfx::draw_text(c, Face::SansSemiBold, body, row.right() - 30 - vw, ty, v, on ? ink : t.muted);
            }
            if (r.progress >= 0)
                draw_progress(c, {row.x + 30, row.bottom() - 12, row.w - 60, 6}, r.progress, on && !classic ? ink : 0);
            y += kRowH;
        }
        c.pop_clip();
        if (total > view_h) {
            const int h = std::max(40, view_h * view_h / total);
            const int at = view_top + (int)((int64_t)(view_h - h) * scroll_ / std::max(1, total - view_h));
            c.fill_rounded({m.right + 14, view_top, 6, view_h}, 3, gfx::with_alpha(t.text, 30));
            c.fill_rounded({m.right + 14, at, 6, h}, 3, gfx::with_alpha(t.text, 140));
        }
    }

private:
    static constexpr int kRowH = 76;
    static constexpr int kSectionId = 1000;
    int scroll_ = 0;
    std::vector<int> heads_;
    int section_ = 0, offset_ = 0;
    bool in_list_ = true;
    bool right_latched_ = false;
    int section_begin(int k) const { return k < (int)heads_.size() ? heads_[k] + 1 : 0; }
    int section_end(int k) const {
        return k + 1 < (int)heads_.size() ? heads_[k + 1] : k < (int)heads_.size() ? (int)rows_.size() : 0;
    }
    void place() {
        section_ = std::max(0, std::min(section_, (int)heads_.size() - 1));
        const int count = section_end(section_) - section_begin(section_);
        offset_ = std::max(0, std::min(offset_, count - 1));
        index_ = section_begin(section_) + offset_;
        g_settings_place = {section_, offset_};
    }
    struct Row {
        std::string label, value;
        std::function<void()> activate;
        std::function<void(int)> adjust;
        bool heading = false;
        float progress = -1;
        bool disabled = false;
    };

    void build() {
        auto cat = ctx.store.catalog();
        auto& cfg = cat->config();
        rows_.clear();
        auto onoff = [](bool b) { return std::string(b ? N_("On") : N_("Off")); };

        {
            const auto wcfg = launcher::service().config();
            rows_.push_back({N_("webMAN & Launcher"), "", nullptr, nullptr, true});
            rows_.push_back({N_("webMAN host / IP"), wcfg.host, [&ctx = ctx] {
                                 auto c = launcher::service().config();
                                 open_keyboard(ctx, N_("webMAN IP or hostname (127.0.0.1 on PS3)"), c.host,
                                               KeyboardKind::Url, [&ctx = ctx](const std::string& val) {
                                                   auto c2 = launcher::service().config();
                                                   c2.host = lib::trim(val).empty() ? "127.0.0.1" : lib::trim(val);
                                                   launcher::service().set_config(c2);
                                                   launcher::service().poll_vitals_if_due(true);
                                                   ctx.app.toast("webMAN host set to " + c2.host);
                                               });
                             },
                             nullptr, false});
            rows_.push_back({N_("Auto-play after mount"), onoff(wcfg.auto_play_after_mount),
                             [&ctx = ctx] {
                                 auto c = launcher::service().config();
                                 c.auto_play_after_mount = !c.auto_play_after_mount;
                                 launcher::service().set_config(c);
                             },
                             [&ctx = ctx](int) {
                                 auto c = launcher::service().config();
                                 c.auto_play_after_mount = !c.auto_play_after_mount;
                                 launcher::service().set_config(c);
                             },
                             false});
            const auto toggle_return = [&ctx = ctx] {
                const bool on = !launcher::service().config().return_after_games;
                if (!launcher::service().set_return_after_games(on))
                    ctx.app.toast("Cannot write webMAN's start and exit scripts");
            };
            rows_.push_back({"Return here after disc games", wcfg.return_after_games ? "On" : "Off", toggle_return,
                             [toggle_return](int) { toggle_return(); }, false});
            const auto toggle_ps = [](int) {
                auto c = launcher::service().config();
                c.ps_quit_returns = !c.ps_quit_returns;
                launcher::service().set_config(c);
            };
            rows_.push_back({"PS button Quit in emulators", wcfg.ps_quit_returns ? "Back to ZLuncher (test)" : "XMB",
                             [toggle_ps] { toggle_ps(0); }, toggle_ps, false});
            rows_.push_back({"Emulator downloads", wcfg.emulator_source.empty() ? "Automatic" : wcfg.emulator_source,
                             [&ctx = ctx] {
                                 open_keyboard(ctx, "Folder with emulators: web address or /net0 path, empty for automatic",
                                               launcher::service().config().emulator_source, KeyboardKind::Text,
                                               [](const std::string& val) {
                                                   auto c = launcher::service().config();
                                                   c.emulator_source = lib::trim(val);
                                                   launcher::service().set_config(c);
                                               });
                             },
                             nullptr, false});
            static const char* sources[] = {"Automatic", "GitHub + GameTDB", "jsDelivr + GameTDB", "Local only"};
            rows_.push_back({"Missing artwork", sources[wcfg.art_source], nullptr, [](int step) {
                auto c = launcher::service().config();
                c.art_source = (c.art_source + step + 4) % 4;
                launcher::service().set_config(c);
            }, false});
            rows_.push_back({N_("RetroArch Title ID"), wcfg.retroarch_title_id, [&ctx = ctx] {
                                 auto c = launcher::service().config();
                                 open_keyboard(ctx, N_("RetroArch PS3 Title ID (default SSNE10000)"),
                                               c.retroarch_title_id, KeyboardKind::Text,
                                               [&ctx = ctx](const std::string& val) {
                                                   auto c2 = launcher::service().config();
                                                   if (!lib::trim(val).empty()) c2.retroarch_title_id = lib::trim(val);
                                                   launcher::service().set_config(c2);
                                               });
                             },
                             nullptr, false});
            rows_.push_back({N_("Sync library now"),
                             std::to_string(launcher::service().db().count()) + " titles",
                             [&ctx = ctx] {
                                 if (launcher::service().sync_library_async(true))
                                     ctx.app.toast("Syncing webMAN & mounts...");
                                 else
                                     ctx.app.toast("Sync already in progress");
                             },
                             nullptr, false});
            rows_.push_back({N_("Download missing covers"), "",
                             [&ctx = ctx] {
                                 if (launcher::service().download_covers_async(true))
                                     ctx.app.toast("Downloading covers...");
                                 else
                                     ctx.app.toast("Cover download already running");
                             },
                             nullptr, false});
            rows_.push_back({N_("Clear local database"), "", [&ctx = ctx] {
                                 launcher::service().db().clear();
                                 launcher::service().db().save(launcher::service().db_path());
                                 ctx.app.toast("Local database cleared");
                             },
                             nullptr, false});
        }

        add_folders();
        add_cache();
        add_webman_setup();

        rows_.push_back({N_("General"), "", nullptr, nullptr, true});
        rows_.push_back({N_("Language"), language_name(cfg.language), [&ctx = ctx] { open_language_menu(ctx); },
                         [cat, &ctx = ctx](int step) {
                             size_t count = 0;
                             const lib::Language* all = lib::languages(count);
                             size_t i = 0;
                             for (size_t k = 0; k < count; ++k)
                                 if (cat->config().language == all[k].code) i = k;
                             cat->config().language = all[(i + count + (size_t)step) % count].code;
                             apply_appearance(ctx, cat->config());
                             cat->save_config();
                         },
                         false});
        {
            const auto names = tab_names(ctx);
            std::string shown = names.empty() ? std::string() : names[0];
            for (const auto& n : names)
                if (n == cfg.start_tab) shown = n;
            rows_.push_back({N_("Start on"), shown, nullptr,
                             [cat, names](int step) {
                                 if (names.empty()) return;
                                 int i = 0;
                                 for (int k = 0; k < (int)names.size(); ++k)
                                     if (names[k] == cat->config().start_tab) i = k;
                                 i = (i + step + (int)names.size()) % (int)names.size();
                                 cat->config().start_tab = i == 0 ? std::string() : names[i];
                                 cat->save_config();
                             },
                             false});
        }
        rows_.push_back({N_("Look & sound"), "", nullptr, nullptr, true});
        rows_.push_back({N_("Theme"), theme_label(theme_from_name(cfg.theme)), nullptr,
                         [cat, &ctx = ctx](int step) {
                             const ThemeId next = next_theme(theme_from_name(cat->config().theme), step);
                             cat->config().theme = theme_name(next);
                             cat->config().theme_chosen = true;
                             apply_appearance(ctx, cat->config());
                             cat->save_config();
                         },
                         false});
        {
            const ThemeId id = theme_from_name(cfg.theme);
            if (palette_count(id) > 1)
                rows_.push_back({N_("Colours"), palette_label(id, palette_index()), nullptr,
                                 [cat, id, &ctx = ctx](int step) {
                                     const int n = palette_count(id);
                                     const int next = (palette_index() + step + n) % n;
                                     if (next == 0) cat->config().palettes.erase(theme_name(id));
                                     else cat->config().palettes[theme_name(id)] = next;
                                     apply_appearance(ctx, cat->config());
                                     cat->save_config();
                                 },
                                 false});
        }
        rows_.push_back({N_("Grid size"), Tf("{1} a row", {std::to_string(ctx.metrics.grid_columns(cfg.grid_columns))}), nullptr,
                         [cat, &ctx = ctx](int step) {
                             auto& c = cat->config();
                             c.grid_columns = std::max(kMinColumns, std::min(kMaxColumns, c.grid_columns + step));
                             apply_appearance(ctx, c);
                             cat->save_config();
                         },
                         false});

        if (ctx.display().offers_resolution_choice()) {
            static int full = -1;
            if (full < 0) full = ctx.display().full_resolution() ? 1 : 0;
            rows_.push_back({N_("Resolution"), full ? N_("1080p (sharper)") : N_("720p (smoother)"), nullptr,
                             [&ctx = ctx](int) {
                                 full = !full;
                                 ctx.display().set_full_resolution(full != 0);
                                 ctx.app.toast(N_("Restart ZLuncher to use the new resolution."));
                             },
                             false});
        }
        rows_.push_back({N_("Dim when idle"),
                         cfg.idle_dim_minutes ? Tf("{1} min", {std::to_string(cfg.idle_dim_minutes)}) : std::string(N_("Off")), nullptr,
                         [cat](int step) {
                             auto& c = cat->config();
                             c.idle_dim_minutes = store::next_idle_dim(c.idle_dim_minutes, step);
                             cat->save_config();
                         },
                         false});
        rows_.push_back({N_("Sound effects"), onoff(cfg.sound_effects), nullptr,
                         [cat](int) {
                             cat->config().sound_effects = !cat->config().sound_effects;
                             apply_sound(cat->config());
                             cat->save_config();
                         },
                         false});
        rows_.push_back({N_("Music"), lib::audio::track_label(lib::audio::track_from_name(cfg.music)), nullptr,
                         [cat](int step) {
                             const auto next = lib::audio::next_track(lib::audio::track_from_name(cat->config().music), step);
                             cat->config().music = lib::audio::track_name(next);
                             apply_sound(cat->config());
                             cat->save_config();
                         },
                         false});
        if (lib::audio::track_from_name(cfg.music) != lib::audio::Track::Off)
            rows_.push_back({N_("Music volume"), std::to_string(cfg.music_volume) + "%", nullptr,
                             [cat](int step) {
                                 auto& c = cat->config();
                                 c.music_volume = std::max(10, std::min(100, c.music_volume + 10 * step));
                                 apply_sound(c);
                                 cat->save_config();
                             },
                             false});

        rows_.push_back({N_("System"), "", nullptr, nullptr, true});
        rows_.push_back({N_("About ZLuncher"), "", [&ctx = ctx] { open_about(ctx); }, nullptr, false});
        rows_.push_back({N_("Diagnostics"), diagnostics_label(diagnostics_mode(cfg.diagnostics)), nullptr,
                         [cat](int step) {
                             auto& shown = cat->config().diagnostics;
                             shown = diagnostics_name(next_diagnostics(diagnostics_mode(shown), step));
                             cat->save_config();
                         },
                         false});
        rows_.push_back({N_("Debug logging"), onoff(cfg.debug_log), nullptr,
                         [cat](int) {
                             cat->config().debug_log = !cat->config().debug_log;
                             lib::log_set_debug(cat->config().debug_log);
                             cat->save_config();
                         },
                         false});
        heads_.clear();
        for (int i = 0; i < (int)rows_.size(); ++i)
            if (rows_[i].heading) heads_.push_back(i);
    }

    // Rows of sections that are not open are left out: webMAN alone has more than a hundred.
    bool open_section() {
        int headings = 0;
        for (const auto& r : rows_) headings += r.heading;
        return headings - 1 == section_;
    }

    void add_folders() {
        rows_.push_back({"Library folders", "", nullptr, nullptr, true});
        if (!open_section()) return;
        const auto cfg = launcher::service().config();
        std::vector<std::string> mounts{"/dev_hdd0"};
        for (int i = 0; i < 8; ++i) mounts.push_back("/dev_usb00" + std::to_string(i));
        for (int i = 0; i < 5; ++i) mounts.push_back("/net" + std::to_string(i));
        mounts.push_back("/dev_ntfs");
        for (const auto& m : cfg.enabled_mounts)
            if (std::find(mounts.begin(), mounts.end(), m) == mounts.end()) mounts.push_back(m);
        for (const auto& mount : mounts) {
            const bool on = std::find(cfg.enabled_mounts.begin(), cfg.enabled_mounts.end(), mount) != cfg.enabled_mounts.end();
            const auto toggle = [mount](int) {
                auto c = launcher::service().config();
                const auto it = std::find(c.enabled_mounts.begin(), c.enabled_mounts.end(), mount);
                if (it == c.enabled_mounts.end()) c.enabled_mounts.push_back(mount);
                else c.enabled_mounts.erase(it);
                launcher::service().set_config(c);
            };
            rows_.push_back({mount, on ? "On" : "Off", [toggle] { toggle(0); }, toggle, false});
        }
        rows_.push_back({"GameCube folder", cfg.gamecube_share, [&ctx = ctx] {
                             open_keyboard(ctx, "Network folder with GameCube games", launcher::service().config().gamecube_share,
                                           KeyboardKind::Text, [](const std::string& val) {
                                               auto c = launcher::service().config();
                                               c.gamecube_share = lib::trim(val);
                                               launcher::service().set_config(c);
                                           });
                         }, nullptr, false});
    }

    void add_cache() {
        rows_.push_back({"Game cache", "", nullptr, nullptr, true});
        auto& use = cache_use();
        if (!open_section()) { use.loaded = false; return; }
        if (!use.busy && !use.loaded) {
            use.busy = true;
            lib::async<std::map<std::string, uint64_t>>(lib::make_token(),
                [root = ctx.storage().data_root()] { return launcher::cache_usage(root); },
                [](std::map<std::string, uint64_t>& bytes) { cache_use().bytes = bytes; cache_use().busy = false; cache_use().loaded = true; });
        }
        const auto cfg = launcher::service().config();
        uint64_t total = 0;
        for (const auto& u : use.bytes) total += u.second;
        const auto change_total = [](int step) {
            auto c = launcher::service().config();
            c.cache_total_gb = step_gb(c.cache_total_gb, step);
            launcher::service().set_config(c);
        };
        rows_.push_back({"All systems together", (cfg.cache_total_gb ? std::to_string(cfg.cache_total_gb) + " GB" : std::string("No limit")) +
                         ", " + lib::format_bytes(total) + " used", nullptr, change_total, false});
        auto systems = launcher::service().db().rom_systems_present();
        for (const auto& u : use.bytes)
            if (!u.first.empty() && std::find(systems.begin(), systems.end(), u.first) == systems.end()) systems.push_back(u.first);
        for (const auto& system : systems) {
            const int gb = webman::cache_limit_gb(cfg, system);
            const auto it = use.bytes.find(system);
            rows_.push_back({system, (gb ? std::to_string(gb) + " GB" : std::string("No limit")) + ", " +
                             lib::format_bytes(it == use.bytes.end() ? 0 : it->second) + " used", nullptr, [system](int step) {
                                 auto c = launcher::service().config();
                                 c.cache_gb[system] = step_gb(webman::cache_limit_gb(c, system), step);
                                 launcher::service().set_config(c);
                             }, false});
        }
        rows_.push_back({"Remove all cached games", "", [&ctx = ctx] {
                             const std::string root = ctx.storage().data_root();
                             lib::async<bool>(lib::make_token(), [root] { launcher::clear_rom_cache(root); return true; },
                                              [](bool&) { cache_use().loaded = false; });
                             ctx.app.toast("Removing the copies. The games stay on the network.");
                         }, nullptr, false});
    }

    void load_webman_setup() {
        auto& setup = webman_setup();
        if (setup.busy) return;
        setup.busy = true;
        setup.note = "Loading...";
        struct Loaded { webman::SetupForm form; std::string error; };
        lib::async<Loaded>(lib::make_token(), [cfg = launcher::service().config()] {
            Loaded l;
            l.form = webman::fetch_setup(cfg, &l.error);
            return l;
        }, [](Loaded& l) {
            auto& s = webman_setup();
            s.busy = false;
            s.note = l.error;
            if (!l.form.complete) return;
            s.form = std::move(l.form);
            s.saved = webman::setup_query(s.form);
        });
    }

    void save_webman_setup() {
        auto& setup = webman_setup();
        if (setup.busy || !setup.changed()) return;
        setup.busy = true;
        setup.note = "Saving...";
        struct Saved { webman::SetupForm form; std::string error; };
        lib::async<Saved>(lib::make_token(), [cfg = launcher::service().config(), form = setup.form] {
            Saved r;
            if (webman::save_setup(cfg, form, r.error)) r.form = webman::fetch_setup(cfg, &r.error);  // what it kept
            return r;
        }, [&ctx = ctx](Saved& r) {
            auto& s = webman_setup();
            s.busy = false;
            s.note = r.error;
            if (!r.form.complete) { ctx.app.toast("webMAN: " + r.error); return; }
            const bool same = webman::setup_query(r.form) == webman::setup_query(s.form);
            s.form = std::move(r.form);
            s.saved = webman::setup_query(s.form);
            ctx.app.toast(same ? "Saved in webMAN. Some settings need a restart." : "Saved, but webMAN changed or refused some values.");
        });
    }

    // Short names that fit the list; webMAN's last two groups share one.
    static std::string webman_section(const std::string& name) {
        if (lib::starts_with(name, "Scan")) return "webMAN: folders";
        if (lib::starts_with(name, "webMAN")) return "webMAN: setup";
        if (lib::starts_with(name, "IDPS")) return "webMAN: advanced";
        if (lib::starts_with(name, "XMB") || lib::starts_with(name, "Wait")) return "webMAN: buttons";
        return "webMAN: " + name;
    }

    void add_webman_setup() {
        auto& setup = webman_setup();
        if (!setup.form.complete) {
            rows_.push_back({"webMAN settings", "", nullptr, nullptr, true});
            if (open_section())
                rows_.push_back({"Load webMAN's settings", setup.note, [this] { load_webman_setup(); }, nullptr, false});
            return;
        }
        std::string section;
        bool open = false;
        for (size_t i = 0; i < setup.form.fields.size(); ++i) {
            const auto& f = setup.form.fields[i];
            if (webman_section(f.section) != section) {
                section = webman_section(f.section);
                rows_.push_back({section, "", nullptr, nullptr, true});
                open = open_section();
                if (open) {
                    rows_.push_back({"Save to webMAN", setup.busy ? setup.note : setup.changed() ? "Changes not saved yet" : "No changes",
                                     [this] { save_webman_setup(); }, nullptr, false, -1, setup.busy || !setup.changed()});
                    rows_.push_back({"Load again", "", [this] { load_webman_setup(); }, nullptr, false, -1, setup.busy});
                }
            }
            if (!open || f.secret) continue;
            const auto field = [i]() -> webman::SetupField* {
                auto& fields = webman_setup().form.fields;
                return i < fields.size() && !webman_setup().busy ? &fields[i] : nullptr;
            };
            if (f.kind == webman::SetupField::Check) {
                const auto toggle = [field](int) { if (auto* x = field()) x->checked = !x->checked; };
                rows_.push_back({f.label, f.checked ? "On" : "Off", [toggle] { toggle(0); }, toggle, false});
            } else if (f.kind == webman::SetupField::Radio) {
                const auto pick = [field] {
                    auto* x = field();
                    if (!x) return;
                    for (auto& other : webman_setup().form.fields)
                        if (other.kind == webman::SetupField::Radio && other.name == x->name) other.checked = false;
                    x->checked = true;
                };
                const std::string group = f.name == "temp" ? "Fan: " : f.name == "b" ? "Wait for USB: " : f.name == "s" ? "Wait for each USB drive: " : "";
                rows_.push_back({group + f.label, f.checked ? "Selected" : "", pick, nullptr, false});
            } else if (f.kind == webman::SetupField::Select) {
                std::string shown = f.value;
                for (const auto& o : f.options)
                    if (o.first == f.value) shown = o.second;
                rows_.push_back({f.label, shown, nullptr, [field](int step) {
                                     auto* x = field();
                                     if (!x || x->options.empty()) return;
                                     int at = 0;
                                     const int n = (int)x->options.size();
                                     for (int k = 0; k < n; ++k)
                                         if (x->options[k].first == x->value) at = k;
                                     x->value = x->options[(at + step + n) % n].first;
                                 }, false});
            } else {
                std::function<void(int)> adjust;
                const bool number = f.kind == webman::SetupField::Number;
                if (number && f.max <= 255)
                    adjust = [field](int step) {
                        if (auto* x = field()) x->value = std::to_string(std::max(x->min, std::min(x->max, atoi(x->value.c_str()) + step)));
                    };
                rows_.push_back({f.label, f.value, [&ctx = ctx, field, number, label = f.label, value = f.value] {
                                     open_keyboard(ctx, label, value, KeyboardKind::Text, [field, number](const std::string& val) {
                                         auto* x = field();
                                         if (!x) return;
                                         const auto text = lib::trim(val);
                                         if (!number) x->value = text;
                                         else if (!text.empty() && text.size() < 6 && text.find_first_not_of("0123456789") == std::string::npos)
                                             x->value = std::to_string(std::max(x->min, std::min(x->max, atoi(text.c_str()))));
                                     });
                                 }, adjust, false});
            }
        }
    }

    static void open_about(const Context& ctx);

    int tab_;
    std::vector<Row> rows_;
    int index_ = 1;
};

void SettingsScreen::open_about(const Context& ctx) { ctx.app.push(make_about_screen(ctx)); }

namespace detail {
std::unique_ptr<Screen> make_settings_screen(const Context& ctx, int tab) {
    return std::make_unique<SettingsScreen>(ctx, tab);
}
}

}
