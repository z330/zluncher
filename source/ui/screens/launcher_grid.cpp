#include "ui/screens/common.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "core/i18n.h"
#include "launcher/launcher.h"
#include "launcher/game_info.h"
#include "launcher/playcube.h"
#include "launcher/rom_cache.h"
#include "launcher/transfer.h"
#include "retro/retro_cores.h"
#include "ui/screens/backdrop.h"
#include "ui/sound.h"
#include "webman/webman_client.h"

namespace ui {
namespace detail {

namespace {

BoxStyle platform_box(webman::GamePlatform p) {
    switch (p) {
        case webman::GamePlatform::Homebrew: return BoxStyle::Homebrew;
        case webman::GamePlatform::Emulator: return BoxStyle::Emulator;
        case webman::GamePlatform::ROM: return BoxStyle::ROM;
        case webman::GamePlatform::GameCube: return BoxStyle::GameCube;
        case webman::GamePlatform::PS1: return BoxStyle::PS1;
        case webman::GamePlatform::PS2: return BoxStyle::PS2;
        case webman::GamePlatform::PSP: return BoxStyle::PSP;
        default: return BoxStyle::PS3;
    }
}

const char* platform_tag(const webman::WebmanGameEntry& g) {
    if (g.platform == webman::GamePlatform::GameCube) return nullptr;
    if (!g.rom_system.empty()) return g.rom_system.c_str();
    if (g.is_installed_pkg) return "HDD";
    if (g.is_iso) return "ISO";
    if (g.is_folder) return "DIR";
    return nullptr;
}

class LauncherGridScreen : public Screen {
public:
    LauncherGridScreen(const Context& context, int tab, webman::GamePlatform platform, const std::string& rom_system = "")
        : Screen(context), tab_(tab), platform_(platform), rom_system_filter_(rom_system) {
        std::string mode;
        flow_ = lib::read_file(view_path(), mode, 16) && mode == "flow";
        rebuild();
        const auto back = launcher::service().take_resume_path();
        for (size_t i = 0; i < indices_.size() && !back.empty(); ++i) {
            webman::WebmanGameEntry game;
            if (!launcher::service().db().get(indices_[i], game) || game.path != back) continue;
            nav_.index = (int)i;
            rebuild();
            break;
        }
    }

    int tab() const override { return tab_; }
    bool own_background() const override { return true; }
    bool animating() const override {
        return (flow_ && fabsf(position_ - nav_.index) > 0.001f) || resort_ || copy_ || transfer_ || !preview_.empty() || launcher::service().sync_status().running || launcher::service().cover_status().running;
    }

    std::vector<Hint> hints() const override {
        if (copy_) return {{kCircle, "Cancel copy"}};
        if (transfer_) return {{kCircle, "Cancel transfer"}};
        if (!preview_.empty()) return {{kCircle, N_("Back")}};
        if (details_) return {{kCircle, "Back"}, {kTriangle, "Options"},
                              {kCross, platform_ == webman::GamePlatform::GameCube ? "PlayCube" : "Quick launch", true, true}};
        std::vector<Hint> h = {
            {kCircle, search_.empty() ? N_("Quit") : N_("Clear search")},
            {kTriangle, N_("Sort & sync")},
            {kSquare, N_("Search")},
            {kSelect, flow_ ? "Grid" : "Cover Flow"},
        };
        if (!indices_.empty()) {
            h.push_back({kCross, N_("Details"), true, true});
            h.push_back({kStart, N_("Quick launch"), true});
        }
        return h;
    }

    void resumed() override {
        launcher::service().poll_vitals_if_due();
        rebuild();
    }

    void update(const Input& in) override {
        launcher::service().poll_vitals_if_due();
        const auto sync = launcher::service().sync_status();
        const auto cov = launcher::service().cover_status();
        const bool busy = sync.running || cov.running;
        if ((was_busy_ && !busy) || (resort_ && !sync.running)) {
            resort_ = false;
            rebuild();
        }
        was_busy_ = busy;

        if (transfer_) {
            if (in.press(kCircle)) transfer_->cancelled = true;
            return;
        }
        if (copy_) {
            if (in.press(kCircle)) copy_->cancelled = true;
            return;
        }
        if (!preview_.empty()) {
            if (in.press(kCircle) || in.press(kCross)) preview_.clear();
            return;
        }
        if (sync.running) return;

        const uint64_t now_count = launcher::service().db().count();
        if (now_count != last_db_count_) rebuild();

        if (details_) {
            if (in.press(kCircle) || selected_ >= now_count) { details_ = false; return; }
            if (in.repeat(kUp)) scroll_ = std::max(0, scroll_ - 64);
            if (in.repeat(kDown)) scroll_ = std::min(max_scroll_, scroll_ + 64);
            if (in.press(kTriangle)) open_game_menu(selected_);
            if (in.press(kCross) || in.press(kStart)) {
                sound(Sfx::Select);
                std::string msg;
                launch(selected_, msg);
                ctx.app.toast(msg);
            }
            return;
        }
        if (in.press(kCircle)) {
            if (!search_.empty()) {
                sound(Sfx::Back);
                search_.clear();
                rebuild();
                return;
            }
            std::vector<MenuItem> items;
            items.push_back({N_("Cancel"), nullptr, [] {}, nullptr});
            MenuItem leave{N_("Quit ZLuncher"), nullptr, [&ctx = ctx] { ctx.app.quit(); }, nullptr};
            leave.destructive = true;
            items.push_back(std::move(leave));
            open_menu(ctx, N_("Quit ZLuncher?"), std::move(items));
            return;
        }

        if (in.press(kTriangle)) {
            open_options();
            return;
        }

        if (in.press(kSelect)) {
            toggle_view();
            return;
        }
        if (in.press(kSquare)) {
            std::vector<KeyboardExtra> extras;
            if (!search_.empty()) {
                extras.push_back({N_("Clear search"), [this](const std::string&) {
                                      search_.clear();
                                      rebuild();
                                  }});
            }
            open_keyboard(ctx, N_("Search games, IDs, or ROM systems"), search_, KeyboardKind::Text,
                          [this](const std::string& text) {
                              search_ = lib::trim(text);
                              rebuild();
                          },
                          std::move(extras));
            return;
        }

        if (indices_.empty()) return;

        const GridFit fit = current_fit();
        const int rows = std::max(1, (ctx.metrics.footer_top - ctx.metrics.grid_y) / std::max(1, fit.row_pitch));
        if (flow_) {
            const int before = nav_.index;
            const int step = (in.repeat(kRight) ? 1 : 0) - (in.repeat(kLeft) ? 1 : 0)
                           + (in.repeat(kR2) || in.repeat(kDown) ? 5 : 0)
                           - (in.repeat(kL2) || in.repeat(kUp) ? 5 : 0);
            nav_.index = std::clamp(before + step, 0, (int)indices_.size()-1);
            if (before != nav_.index) sound(Sfx::Move);
        } else {
            nav_.update(in, (int)indices_.size(), fit.cols, rows);
        }

        if (in.press(kStart) && nav_.index < (int)indices_.size()) {
            sound(Sfx::Select);
            std::string msg;
            launch(indices_[nav_.index], msg);
            ctx.app.toast(msg);
            rebuild();
            return;
        }

        if (in.press(kCross) && nav_.index < (int)indices_.size()) {
            sound(Sfx::Select);
            selected_ = indices_[nav_.index];
            if (launcher::service().db().get(selected_, detail_game_)) {
                info_ = launcher::game_info(ctx.storage().assets_root(), detail_game_);
                scroll_ = max_scroll_ = 0;
                details_ = true;
            }
            return;
        }
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        const auto sync = launcher::service().sync_status();

        if (transfer_) {
            c.fill({0, 0, c.width(), c.height()}, t.bg);
            const int pct = transfer_->percent.load();
            const bool busy = transfer_->indeterminate.load();
            draw_loading(c, m, {m.margin_x,m.grid_y,m.content_w,m.footer_top-m.grid_y},
                transfer_->label + (busy ? "   (webMAN copying...)" : "   " + std::to_string(pct) + "%"));
            if (!busy) draw_progress(c, {m.margin_x, m.footer_top-50,m.content_w,10}, pct/100.f, t.accent);
            return;
        }
        if (copy_) {
            c.fill({0, 0, c.width(), c.height()}, t.bg);
            const int pct = copy_->percent.load();
            draw_loading(c, m, {m.margin_x,m.grid_y,m.content_w,m.footer_top-m.grid_y},
                "Copying one game to HDD for PlayCube   " + std::to_string(pct) + "%");
            draw_progress(c, {m.margin_x, m.footer_top-50,m.content_w,10}, pct/100.f, t.accent);
            return;
        }
        if (!preview_.empty()) {
            c.fill({0, 0, c.width(), c.height()}, t.bg);
            const Rect area{m.margin_x, m.grid_y, m.content_w, m.footer_top - m.grid_y - 20};
            draw_ticker(c, Face::SansBold, 32, m.margin_x, m.content_top, m.content_w, preview_title_, t.text, true);
            if (const auto* img = gfx::image_get_texture(preview_, area.w, area.h)) {
                c.draw_image_in(*img, {area.x + (area.w-img->lw())/2, area.y + (area.h-img->lh())/2, img->lw(), img->lh()});
            } else if (gfx::image_state(preview_) == gfx::ImageState::Failed) {
                draw_message(c, m, area, "No preview available", "Press Circle to return to your games.");
            } else draw_loading(c, m, area, "Loading preview...");
            return;
        }
        if (details_) {
            auto& game = detail_game_;
            launcher::service().db().get(selected_, game);
            backdrop_.draw(ctx, c, game.cover_url);
            const int w = m.content_w / 4, x = m.margin_x + w + 48;
            const int y = m.grid_y, right_w = m.right - x - 24, bottom = m.footer_top - 20;
            draw_ticker(c, Face::SansBold, 36, m.margin_x, m.content_top, m.content_w, game.title, t.text, true);
            draw_game_box(c, {m.margin_x,y,w,std::min(box_height(w),bottom-y)}, game.cover_url, game.title,
                          platform_box(game.platform), true, platform_tag(game), w);
            c.fill_rounded({x-24,y,right_w+48,bottom-y}, 20, gfx::with_alpha(t.surface,235));
            c.push_clip({x,y+14,right_w,bottom-y-28});
            int line = y + 20 - scroll_;
            const auto paragraph = [&](const std::string& text, Color color, bool bold = false) {
                if (!text.empty()) line += gfx::draw_wrapped(c, bold ? Face::SansBold : Face::Sans,
                    m.body_px, x, line, right_w, text, color) + 16;
            };
            paragraph(std::string(webman::platform_name(game.platform)) + "   /   " + game.mount +
                      (game.favorite ? "   /   Favorite" : ""), t.accent, true);
            paragraph(info_.genre, t.text, true);
            paragraph(info_.developer, t.muted);
            paragraph(info_.description.empty() ? "No description available for this edition." : info_.description, t.text);
            if (!info_.source.empty()) paragraph("Source   " + info_.source, t.muted);
            paragraph(game.path, t.muted);
            c.pop_clip();
            {
                const std::string label = game.platform == webman::GamePlatform::GameCube ? "X   Open PlayCube" : "X   Quick launch";
                const int bw = gfx::text_width(Face::SansBold, 26, label) + 56, bh = 54;
                const Rect b{m.margin_x + (w - bw) / 2, std::min(bottom - bh, y + box_height(w) + 24), bw, bh};
                c.fill_rounded(b, bh / 2, t.accent);
                gfx::draw_text(c, Face::SansBold, 26, b.x + 28, b.y + 12, label, t.bg);
            }
            max_scroll_ = std::max(0, line + scroll_ - bottom + 18);
            if (max_scroll_) draw_scrollbar(c, {m.right-10,y+16,5,bottom-y-32},scroll_,bottom-y,max_scroll_+bottom-y);
            return;
        }
        std::string art;
        if (!indices_.empty() && nav_.index < (int)indices_.size()) {
            webman::WebmanGameEntry sel;
            if (launcher::service().db().get(indices_[nav_.index], sel)) {
                art = !sel.backdrop_url.empty() ? sel.backdrop_url : sel.cover_url;
                if (!art.empty() && art.front() != '/') art.clear();
            }
        }
        backdrop_.draw(ctx, c, art);

        const std::string title = rom_system_filter_.empty() ? webman::platform_name(platform_) : rom_system_filter_;
        const int title_y = m.content_top - 4;
        const int tw = gfx::draw_text(c, Face::SansBold, 34, m.margin_x, title_y, title, t.text);
        const std::string count_str = std::to_string(indices_.size()) + " " +
                                      (indices_.size() == 1 ? std::string("title") : std::string("titles"));
        gfx::draw_text(c, Face::Sans, m.small_px, m.margin_x + tw + 18, title_y + 8, count_str, t.muted);

        if (sync.running) {
            const std::string st = sync.stage + " (" + std::to_string(sync.found) + ")";
            const int sw = gfx::text_width(Face::Sans, m.small_px, st);
            gfx::draw_text(c, Face::Sans, m.small_px, m.right - sw, title_y + 8, st, t.accent);
        } else if (!search_.empty()) {
            const std::string q = "Search: " + search_;
            const int qw = gfx::text_width(Face::Sans, m.small_px, q);
            gfx::draw_text(c, Face::Sans, m.small_px, m.right - qw, title_y + 8, q, t.accent);
        }

        const Rect area{m.margin_x, m.grid_y, m.content_w, m.footer_top - m.grid_y};
        if (indices_.empty()) {
            if (sync.running) {
                draw_loading(c, m, area, sync.stage);
            } else if (launcher::service().db().count() == 0) {
                draw_message(c, m, area, "No games in database yet",
                             "Press Triangle and choose 'Sync library from webMAN & mounts' to scan your PS3, USB, "
                             "network mounts, and ROMs.");
            } else {
                draw_message(c, m, area, "No matching titles",
                             "Try clearing the search or filter, or press Triangle to sync.");
            }
            return;
        }

        if (flow_) draw_flow(c, area);
        else draw_grid(c, area);

        const auto cov = launcher::service().cover_status();
        if (cov.running && cov.total) {
            const int w = 260;
            const std::string info = "Covers   " + std::to_string(cov.done) + " / " + std::to_string(cov.total);
            gfx::draw_text(c, Face::SansSemiBold, 20, m.right-w, title_y+2, info, t.accent);
            draw_progress(c, {m.right-w, title_y+32, w, 5}, float(cov.done)/cov.total, t.accent);
        }
    }

private:
    void draw_grid(Canvas& c, const Rect& area) {
        const auto& m = ctx.metrics;
        const auto& t = theme();
        const GridFit fit = current_fit();
        const int visible_rows = std::max(1, area.h / std::max(1, fit.row_pitch));
        const int total_rows = ((int)indices_.size() + fit.cols - 1) / fit.cols;
        const int box_h = box_height(fit.box_w);

        c.push_clip(area);
        for (int r = 0; r < visible_rows + 1; ++r) {
            const int row = nav_.top_row + r;
            if (row >= total_rows) break;
            for (int col = 0; col < fit.cols; ++col) {
                const int idx = row * fit.cols + col;
                if (idx >= (int)indices_.size()) break;
                webman::WebmanGameEntry g;
                if (!launcher::service().db().get(indices_[idx], g)) continue;

                const int x = m.margin_x + col * fit.col_pitch;
                const int y = m.grid_y + r * fit.row_pitch;
                const Rect box{x, y, fit.box_w, box_h};
                const bool focused = idx == nav_.index;

                draw_game_box(c, box, lib::starts_with(g.cover_url, "/") ? g.cover_url : "", g.title, platform_box(g.platform), true, platform_tag(g),
                              fit.box_w);
                check_art(g,indices_[idx]);
                if (g.favorite) {
                    c.fill_circle(box.x + box.w - 14, box.y + 14, 7, t.accent);
                }
                if (focused) draw_focus_ring(c, box, style().cover_radius + 4);

                const int label_y = box.y + box.h + 8;
                draw_ticker(c, focused ? Face::SansSemiBold : Face::Sans, m.small_px, box.x, label_y, fit.box_w,
                            g.title, focused ? t.text : t.muted, focused);
                const std::string sub = !g.rom_system.empty() ? g.rom_system + " - " + g.mount : g.mount;
                gfx::draw_text(c, Face::Sans, std::max(16, m.small_px - 4), box.x, label_y + 26, sub, t.faint);
            }
        }
        c.pop_clip();

        if (total_rows > visible_rows) {
            const Rect track{m.right + 8, m.grid_y, 6, area.h - 12};
            draw_scrollbar(c, track, nav_.top_row, visible_rows, total_rows);
        }

    }

    std::string view_path() const { return lib::join_path(ctx.storage().data_root(), "view.txt"); }

    void toggle_view() {
        flow_ = !flow_;
        position_ = float(nav_.index);
        last_frame_ = 0;
        if (!lib::write_file_atomic(view_path(), flow_ ? "flow" : "grid"))
            ctx.app.toast("Unable to save view preference");
        rebuild();
        sound(Sfx::Adjust);
    }

    void check_art(const webman::WebmanGameEntry& g, size_t index) {
        if (!g.cover_url.empty() && gfx::image_state(g.cover_url) == gfx::ImageState::Failed &&
            failed_.insert(g.cover_url).second) {
            launcher::service().db().set_cover_url(index, "", g.path);
            resort_ = true;
        }
    }

    void draw_flow(Canvas& c, const Rect& area) {
        const auto& t = theme();
        const auto now = ctx.clock().now_ms();
        const float dt = last_frame_ ? float(std::min<uint64_t>(64, now-last_frame_)) : 64.f;
        last_frame_ = now;
        position_ += (nav_.index-position_) * (1.f-expf(-dt/69.f));
        if (fabsf(position_-nav_.index) < 0.012f) position_ = float(nav_.index);
        const int center = (int)lroundf(position_);
        const int cx = area.x + area.w/2;
        const int height = area.h - 116;
        const int width = std::min(area.w/4, (height-18)*1000/1255);
        const int cy = area.y + height/2;
        const int count = (int)indices_.size();
        c.push_clip(area);
        // Draw the far cases first. A common decode size avoids resizing textures every frame.
        for (int depth = 3; depth >= 0; --depth) {
            for (int side : {-1,1}) {
                if (!depth && side == 1) continue;
                const int i = center + depth*side;
                if (i < 0 || i >= count) continue;
                webman::WebmanGameEntry game;
                if (!launcher::service().db().get(indices_[i],game)) continue;
                const float d = i-position_, distance = fabsf(d);
                const float scale = 0.48f + 0.52f*expf(-distance*distance*0.85f);
                const int w = int(width*scale), h = box_height(w);
                const int x = cx + int(width*(0.54f*d + 0.41f*tanhf(2.f*d)));
                const Rect r{x-w/2,cy-h/2+int(8*distance),w,h};
                if (r.x+w <= area.x || r.x >= area.x+area.w) continue;
                const auto& art = game.cover_url;
                draw_game_box(c,r,lib::starts_with(art,"/") ? art : "",game.title,
                              platform_box(game.platform),true,platform_tag(game),width);
                check_art(game,indices_[i]);
                if (distance > 0.05f)
                    c.fill_rounded(r, std::max(4,w/28), gfx::with_alpha(t.bg,int(std::min(165.f,85.f*distance))));
                if (game.favorite) c.fill_circle(r.x+w-16,r.y+16,7,t.accent);
                if (i == nav_.index) draw_focus_ring(c,r,std::max(4,w/28)+4);
            }
        }
        c.pop_clip();
        webman::WebmanGameEntry selected;
        if (!launcher::service().db().get(indices_[nav_.index],selected)) return;
        const auto title = gfx::ellipsize(Face::SansBold,34,selected.title,area.w-40);
        const int tw = gfx::text_width(Face::SansBold,34,title);
        gfx::draw_text(c,Face::SansBold,34,cx-tw/2,area.y+height+4,title,t.text);
        const auto info = selected.mount + "     /     " + std::to_string(nav_.index+1) + " of " + std::to_string(count);
        const int iw = gfx::text_width(Face::SansSemiBold,21,info);
        gfx::draw_text(c,Face::SansSemiBold,21,cx-iw/2,area.y+height+55,info,t.accent);
        const int span = std::min(380,area.w/3);
        c.fill_rounded({cx-span/2,area.bottom()-20,span,4},2,t.divider);
        c.fill_circle(cx-span/2+int(span*position_/std::max(1,count-1)),area.bottom()-18,6,t.accent);
    }

    GridFit current_fit() const {
        GridFit f = fit_grid(ctx.metrics.content_w, ctx.metrics.grid_columns(grid_columns()));
        // Game boxes are taller than wide; leave room for the box plus title + mount lines.
        f.row_pitch = box_height(f.box_w) + 8 + 26 + std::max(16, ctx.metrics.small_px - 4) + 22;
        return f;
    }

    void rebuild() {
        db::QueryFilter f;
        f.platform = platform_;
        f.search = search_;
        f.mount = mount_filter_;
        f.rom_system = rom_system_filter_;
        f.favorites_only = favorites_only_;
        f.sort = sort_;
        const auto previous = nav_.index < (int)indices_.size() ? indices_[nav_.index] : size_t(-1);
        indices_ = launcher::service().db().query(f);
        auto found = std::find(indices_.begin(),indices_.end(),previous);
        if (found != indices_.end()) nav_.index = (int)(found-indices_.begin());
        last_db_count_ = launcher::service().db().count();
        const GridFit fit = current_fit();
        const int rows = std::max(1, (ctx.metrics.footer_top - ctx.metrics.grid_y) / std::max(1, fit.row_pitch));
        nav_.clamp((int)indices_.size(), fit.cols, rows);
        position_ = float(nav_.index);
    }

    std::shared_ptr<launcher::CubeCopy> copy_;
    std::shared_ptr<launcher::TransferJob> transfer_;
    void launch(size_t index, std::string& msg) {
        auto& svc = launcher::service();
        webman::WebmanGameEntry game;
        if (!svc.db().get(index, game)) { msg = "Game no longer available."; return; }
        if (game.platform == webman::GamePlatform::ROM && launcher::is_network_path(game.path)) {
            launch_network_rom(index, game, msg);
            return;
        }
        if (game.platform != webman::GamePlatform::GameCube || !lib::starts_with(game.path, "/net")) {
            svc.launch_entry(index, msg, "", tab_name());
            return;
        }
        if (copy_) return;
        copy_ = std::make_shared<launcher::CubeCopy>();
        msg = "Preparing " + game.title;
        lib::async<std::string>(token_,
            [config=svc.config(), path=game.path, root=ctx.storage().data_root(), job=copy_, gone=token_] {
                return launcher::prepare_cube(config, path, root, job, gone);
            },
            [this,index,path=game.path](std::string& result) {
                const bool cancelled = copy_->cancelled;
                copy_.reset();
                if (cancelled) { ctx.app.toast("Copy cancelled."); return; }
                webman::WebmanGameEntry current;
                auto& svc = launcher::service();
                if (!svc.db().get(index,current) || current.path != path) result = "Library changed. Select the game again.";
                if (result.empty()) svc.launch_entry(index, result, "", tab_name());
                ctx.app.toast(result);
            });
    }

    std::string tab_name() const {
        for (const auto& t : tab_list(ctx))
            if (t.id == tab_) return t.name;
        return "";
    }

    struct Prepared {
        std::string error, local;
    };
    void launch_network_rom(size_t index, const webman::WebmanGameEntry& game, std::string& msg) {
        if (transfer_ || copy_) return;
        const auto cfg = launcher::service().config();
        // Say what is missing before a long copy, not after it.
        if (!retro::check_launch(cfg.retroarch_title_id, game.rom_system, game.emulator_core, game.path, msg)) return;
        transfer_ = std::make_shared<launcher::TransferJob>();
        transfer_->label = "Loading " + game.title;
        lib::async<Prepared>(token_,
            [cfg, path = game.path, system = game.rom_system, size = game.size_bytes, root = ctx.storage().data_root(), job = transfer_, gone = token_] {
                Prepared p;
                p.error = launcher::prepare_rom(cfg, path, system, size, root, job, gone, p.local, launcher::cache_limits(cfg));
                return p;
            },
            [this, index, path = game.path](Prepared& p) {
                const bool cancelled = transfer_->cancelled;
                transfer_.reset();
                webman::WebmanGameEntry current;
                std::string text = p.error;
                if (cancelled) text = "Cancelled.";
                else if (!launcher::service().db().get(index, current) || current.path != path)
                    text = "Library changed. Select the game again.";
                if (text.empty()) launcher::service().launch_entry(index, text, p.local, tab_name());
                ctx.app.toast(text);
            });
    }

    void start_transfer(const std::string& path, const std::string& target, bool move) {
        if (transfer_ || copy_) return;
        transfer_ = std::make_shared<launcher::TransferJob>();
        transfer_->label = (move ? "Moving " : "Copying ") + lib::file_name(path) + " to " + target;
        lib::async<std::string>(token_,
            [config = launcher::service().config(), path, target, move, job = transfer_, gone = token_] {
                return launcher::transfer_game(config, path, target, move, job, gone);
            },
            [this, target](std::string& result) {
                const bool cancelled = transfer_->cancelled;
                transfer_.reset();
                if (cancelled) { ctx.app.toast("Transfer cancelled."); return; }
                if (!result.empty()) { ctx.app.toast(result); return; }
                ctx.app.toast("Done. Rescanning library...");
                launcher::service().sync_library_async(true);
            });
    }

    void open_game_menu(size_t db_index) {
        webman::WebmanGameEntry g;
        if (!launcher::service().db().get(db_index, g)) return;

        const bool cube = g.platform == webman::GamePlatform::GameCube;
        std::string note = std::string(webman::platform_name(g.platform)) + "   /   " + g.mount;
        if (!g.version.empty()) note += "   /   v" + g.version;
        note += "\n" + g.path;
        if (cube) note += "\nChoose this title in PlayCube. Network games are cached on HDD and shown one at a time on USB007.";
        if (!g.id.empty()) note += "  |  ID: " + g.id;
        if (!g.rom_system.empty()) note += "\nSystem: " + g.rom_system + " (" + g.emulator_core + ")";
        if (g.size_bytes > 0) note += "\nSize: " + lib::format_bytes(g.size_bytes);
        if (g.play_count > 0) note += "  |  Plays: " + std::to_string(g.play_count);

        std::vector<MenuItem> items;
        items.push_back({cube ? N_("Open PlayCube") : N_("Launch game"), nullptr, [this, db_index] {
                             std::string msg;
                             launch(db_index, msg);
                             ctx.app.toast(msg);
                             rebuild();
                         }});
        std::string shot = g.backdrop_url;
        if (shot.empty()) {
            auto cfg = launcher::service().config();
            if (cfg.art_source == 3) cfg.art_source = 0; // Local-only fetcher still checks disk.
            for (const auto& url : webman::cover_candidates(cfg, g)) {
                if (url.find("/Named_Boxarts/") == std::string::npos) continue;
                shot = lib::replace_all(url, "/Named_Boxarts/", "/Named_Snaps/");
                break;
            }
        }
        if (!shot.empty()) items.push_back({g.backdrop_url.empty() ? "Screenshot  /  Libretro" : "View background",
            nullptr, [this, shot, title = g.title] { preview_ = shot; preview_title_ = title; }});
        if (!cube && g.launch_kind == webman::LaunchKind::WebmanMountAndPlay) {
            items.push_back({N_("Mount only (return to XMB)"), nullptr, [this, g] {
                                 std::string msg;
                                 const auto cfg = launcher::service().config();
                                 launcher::service().send_webman_command(webman::mount_url(cfg, g.path), msg);
                                 ctx.app.toast("Mounted " + g.title);
                             }});
        }
        if (!cube) {
            const auto cfg = launcher::service().config();
            const bool net = launcher::is_network_path(g.path);
            for (const auto& target : launcher::transfer_targets(cfg, g.path)) {
                items.push_back({(net ? "Copy to " : "Copy to network ") + target, nullptr,
                                 [this, path = g.path, target] { start_transfer(path, target, false); }});
                if (!net)
                    items.push_back({"Move to network " + target, nullptr,
                                     [this, path = g.path, target] { start_transfer(path, target, true); }});
            }
        }
        items.push_back({g.favorite ? N_("Remove from favorites") : N_("Add to favorites"), nullptr,
                         [this, db_index] {
                             launcher::service().db().toggle_favorite(db_index);
                             launcher::service().db().save(launcher::service().db_path());
                             rebuild();
                         }});
        items.push_back({N_("Close"), nullptr, [] {}, nullptr});
        open_menu(ctx, g.title, std::move(items), note);
    }

    void open_options() {
        std::vector<MenuItem> items;
        items.push_back({flow_ ? "View as grid" : "View as Cover Flow", nullptr, [this] { toggle_view(); }});
        if (launcher::service().cover_status().running)
            items.push_back({"Stop downloading covers", nullptr, [] { launcher::service().cancel_cover_download(); }});
        items.push_back({N_("Sync library from webMAN & mounts"), nullptr, [this] {
                             if (launcher::service().sync_library_async(true)) {
                                 ctx.app.toast("Scanning webMAN & mounts...");
                             } else {
                                 ctx.app.toast("Sync already in progress");
                             }
                         }});
        items.push_back({N_("Download missing cover art"), nullptr, [this] {
                             if (launcher::service().download_covers_async(true)) {
                                 ctx.app.toast("Downloading missing covers...");
                             } else {
                                 ctx.app.toast("Cover download already running");
                             }
                         }});
        items.push_back({favorites_only_ ? N_("Show all titles") : N_("Favorites only"), nullptr, [this] {
                             favorites_only_ = !favorites_only_;
                             rebuild();
                         }});
        items.push_back({N_("Sort: Name A-Z"), nullptr, [this] {
                             sort_ = db::SortMode::NameAsc;
                             rebuild();
                         }});
        items.push_back({N_("Sort: Name Z-A"), nullptr, [this] {
                             sort_ = db::SortMode::NameDesc;
                             rebuild();
                         }});
        items.push_back({N_("Sort: Most played"), nullptr, [this] {
                             sort_ = db::SortMode::MostPlayed;
                             rebuild();
                         }});
        items.push_back({N_("Sort: Recently played"), nullptr, [this] {
                             sort_ = db::SortMode::RecentlyPlayed;
                             rebuild();
                         }});
        items.push_back({N_("Filter by mount"), nullptr, [this] {
                             std::vector<MenuItem> mitems;
                             mitems.push_back({N_("All mounts"), nullptr, [this] {
                                                   mount_filter_.clear();
                                                   rebuild();
                                               }});
                             for (const auto& m : launcher::service().db().mounts_present()) {
                                 mitems.push_back({m, nullptr, [this, m] {
                                                       mount_filter_ = m;
                                                       rebuild();
                                                   }});
                             }
                             open_menu(ctx, N_("Filter by mount"), std::move(mitems));
                         }});
        if (platform_ == webman::GamePlatform::ROM) {
            items.push_back({N_("Filter by ROM system"), nullptr, [this] {
                                 std::vector<MenuItem> sitems;
                                 sitems.push_back({N_("All systems"), nullptr, [this] {
                                                       rom_system_filter_.clear();
                                                       rebuild();
                                                   }});
                                 for (const auto& s : launcher::service().db().rom_systems_present()) {
                                     sitems.push_back({s, nullptr, [this, s] {
                                                           rom_system_filter_ = s;
                                                           rebuild();
                                                       }});
                                 }
                                 open_menu(ctx, N_("Filter by ROM system"), std::move(sitems));
                             }});
        }
        items.push_back({N_("Close"), nullptr, [] {}, nullptr});
        open_menu(ctx, N_("Sort, filter & sync"), std::move(items));
    }

    int tab_;
    webman::GamePlatform platform_;
    bool details_ = false;
    size_t selected_ = 0;
    int scroll_ = 0, max_scroll_ = 0;
    launcher::GameInfo info_;
    webman::WebmanGameEntry detail_game_;
    std::string preview_, preview_title_;
    std::string search_;
    std::string mount_filter_;
    std::string rom_system_filter_;
    bool favorites_only_ = false;
    db::SortMode sort_ = db::SortMode::NameAsc;
    std::vector<size_t> indices_;
    size_t last_db_count_ = 0;
    bool was_busy_ = false;
    bool flow_ = false, resort_ = false;
    std::unordered_set<std::string> failed_;
    float position_ = 0;
    uint64_t last_frame_ = 0;
    GridNav nav_;
    Backdrop backdrop_;
};

}  // namespace

std::unique_ptr<Screen> make_launcher_screen(const Context& ctx, int tab, webman::GamePlatform platform,
                                             const std::string& rom_system) {
    return std::make_unique<LauncherGridScreen>(ctx, tab, platform, rom_system);
}

}
}
