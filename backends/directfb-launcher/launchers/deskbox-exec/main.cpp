// SPDX-License-Identifier: MIT
// deskbox-exec: Standalone C++11 Lane 4 executable launcher with a Deskbox
// Console navigation model (inspired by @lhenr1que's deskbox-home.js).
//
// Navigation & Layout:
//   - Centered 1768px console stage (x=76..1844) with top status bar & actions.
//   - 11-app horizontal Favorites row with smooth sliding-window pagination
//     plus trailing All Apps entry.
//   - 4-card bottom Input Dock across the full 1768px console stage.
//   - Toggleable full-library All Apps overlay (5-column scrollable grid).

#include "../fmtv_pipe_client.hpp"

#include <algorithm>
#include <string>
#include <vector>

using namespace alvidaa::pipe_sdk;

namespace {

static const int kStageX = 76;
static const int kStageW = 1768;
static const int kMaxFavorites = 11;
static const int kVisibleFavCards = 6;
static const int kVisibleInputCards = 4;
static const int kLibCols = 5;
static const int kLibVisibleRows = 3;

enum DeskboxBand {
    kBandTopBar = 0,
    kBandFavorites = 1,
    kBandInputs = 2
};

class DeskboxLauncher {
public:
    DeskboxLauncher()
        : band_(kBandFavorites),
          topbar_idx_(0),
          library_open_(false),
          status_line_("Console Ready") {
        state_.launcher_id = "deskbox-exec";
    }

    void on_init(const picojson::object& msg) {
        state_.apply_message(msg);
        rebuild_favorites();
        clamp_all();
        render();
    }

    void on_state(const picojson::object& msg) {
        state_.apply_message(msg);
        rebuild_favorites();
        clamp_all();
        render();
    }

    bool on_event(const std::string& ev, const picojson::object& params) {
        if (ev == "session.suspend") {
            state_.suspended = true;
            std::string reason = json_str(params, "reason", "");
            if (reason == "launcher-swap" || reason == "stock-settings" || reason == "shutdown") {
                return false;
            }
            return true;
        }
        if (ev == "session.resume") {
            state_.suspended = false;
            status_line_ = "Resumed";
            render();
            return true;
        }
        if (ev == "input.changed") {
            std::string id = json_str(params, "inputId", "");
            if (!id.empty()) {
                state_.active_input_id = id;
                status_line_ = "Input: " + id;
            }
            render();
            return true;
        }
        if (ev == "catalog.updated") {
            status_line_ = "Library updated";
            render();
            return true;
        }
        return true;
    }

    void on_key(const std::string& key, const std::string& action) {
        if (action == "release") return;
        clamp_all();

        if (library_open_) {
            handle_library_key(key);
            return;
        }

        if (key == "home") {
            band_ = kBandFavorites;
            fav_nav_.index = 0;
            fav_nav_.offset = 0;
            status_line_ = "Console Home";
            clamp_all();
            render();
            return;
        }

        if (key == "back") {
            if (band_ != kBandFavorites) {
                band_ = kBandFavorites;
                render();
                return;
            }
            status_line_ = "Returning to default UI";
            render();
            pipe_.emit_launcher_select("default");
            return;
        }

        if (key == "up") {
            if (band_ == kBandInputs) band_ = kBandFavorites;
            else if (band_ == kBandFavorites) band_ = kBandTopBar;
            render();
            return;
        }

        if (key == "down") {
            if (band_ == kBandTopBar) band_ = kBandFavorites;
            else if (band_ == kBandFavorites && !state_.inputs.empty()) band_ = kBandInputs;
            render();
            return;
        }

        if (key == "left") {
            if (band_ == kBandTopBar) {
                topbar_idx_ = (topbar_idx_ + 2) % 3;
            } else if (band_ == kBandFavorites) {
                fav_nav_.move_left(fav_slot_count(), kVisibleFavCards, false);
            } else if (band_ == kBandInputs) {
                inputs_nav_.move_left(static_cast<int>(state_.inputs.size()), kVisibleInputCards, false);
            }
            render();
            return;
        }

        if (key == "right") {
            if (band_ == kBandTopBar) {
                topbar_idx_ = (topbar_idx_ + 1) % 3;
            } else if (band_ == kBandFavorites) {
                fav_nav_.move_right(fav_slot_count(), kVisibleFavCards, false);
            } else if (band_ == kBandInputs) {
                inputs_nav_.move_right(static_cast<int>(state_.inputs.size()), kVisibleInputCards, false);
            }
            render();
            return;
        }

        if (key == "select") {
            if (band_ == kBandTopBar) {
                if (topbar_idx_ == 0) {
                    open_library();
                } else if (topbar_idx_ == 1) {
                    status_line_ = "Opening Stock Settings";
                    render();
                    pipe_.emit_settings_open_stock();
                } else {
                    std::string target = state_.next_launcher_id();
                    status_line_ = "Switching to " + target;
                    render();
                    pipe_.emit_launcher_select(target);
                }
                return;
            }
            if (band_ == kBandFavorites) {
                int fav_cnt = static_cast<int>(favorites_.size());
                if (fav_nav_.index >= fav_cnt) {
                    open_library();
                } else if (fav_cnt > 0) {
                    const AppItem& app = state_.apps[favorites_[static_cast<size_t>(fav_nav_.index)]];
                    status_line_ = "Launching " + clip_utf8(app.name, 22);
                    render();
                    pipe_.emit_app_launch(app.id);
                }
                return;
            }
            if (band_ == kBandInputs && !state_.inputs.empty()) {
                const InputItem& in = state_.inputs[static_cast<size_t>(inputs_nav_.index)];
                status_line_ = "Switching to " + clip_utf8(in.name, 22);
                render();
                pipe_.emit_input_switch(in.id);
                return;
            }
        }
    }

private:
    int fav_slot_count() const {
        // Up to 11 favorites + 1 trailing "All Apps" library tile.
        return static_cast<int>(favorites_.size()) + 1;
    }

    void rebuild_favorites() {
        favorites_.clear();
        // First add explicitly flagged favorites, then fill up to 11 from catalog order.
        for (size_t i = 0; i < state_.apps.size() && static_cast<int>(favorites_.size()) < kMaxFavorites; ++i) {
            if (state_.apps[i].favorite) favorites_.push_back(i);
        }
        for (size_t i = 0; i < state_.apps.size() && static_cast<int>(favorites_.size()) < kMaxFavorites; ++i) {
            if (!state_.apps[i].favorite) favorites_.push_back(i);
        }
    }

    void clamp_all() {
        fav_nav_.clamp(fav_slot_count(), kVisibleFavCards);
        inputs_nav_.clamp(static_cast<int>(state_.inputs.size()), kVisibleInputCards);
        lib_grid_.clamp(static_cast<int>(state_.apps.size()), kLibCols, kLibVisibleRows);
        if (topbar_idx_ < 0 || topbar_idx_ > 2) topbar_idx_ = 0;
    }

    void open_library() {
        library_open_ = true;
        lib_grid_.clamp(static_cast<int>(state_.apps.size()), kLibCols, kLibVisibleRows);
        status_line_ = "All Apps (" + std::to_string(state_.apps.size()) + ")";
        render();
    }

    void handle_library_key(const std::string& key) {
        int app_count = static_cast<int>(state_.apps.size());
        if (key == "back" || key == "home") {
            library_open_ = false;
            status_line_ = "Console Ready";
            render();
            return;
        }
        if (key == "left") {
            lib_grid_.move_left(app_count, kLibCols, kLibVisibleRows);
            render();
        } else if (key == "right") {
            lib_grid_.move_right(app_count, kLibCols, kLibVisibleRows);
            render();
        } else if (key == "up") {
            lib_grid_.move_up(app_count, kLibCols, kLibVisibleRows);
            render();
        } else if (key == "down") {
            lib_grid_.move_down(app_count, kLibCols, kLibVisibleRows);
            render();
        } else if (key == "select" && app_count > 0) {
            const AppItem& app = state_.apps[static_cast<size_t>(lib_grid_.index)];
            status_line_ = "Launching " + clip_utf8(app.name, 22);
            render();
            pipe_.emit_app_launch(app.id);
        }
    }

    void render_top_status_bar(FrameBuilder& fb) {
        int live_cnt = state_.live_input_count();
        // Centered 1768px console top status bar.
        fb.gradient(kStageX, 32, kStageW, 72, 0xe8141e2fu, 0xe80d1421u, 18);
        fb.rect(kStageX + 24, 62, 12, 12, 0xff38bdf8u, 6);
        fb.text("DESKBOX  |  CONSOLE", kStageX + 48, 56, 360, 20, 0xffe2e8f0u, 700, "left");

        // Clock & date centered in left-middle strip.
        std::string clock_date = format_clock(state_.settings) + "   |   " + format_date(state_.settings);
        fb.text(clock_date, kStageX + 410, 55, 470, 21, 0xfff8fafcu, 600, "center");

        // Live signal indicator pill.
        fb.rect(kStageX + 898, 46, 198, 44, live_cnt > 0 ? 0x3010b981u : 0x18ffffffu, 14);
        std::string live_txt = live_cnt > 0
            ? (std::to_string(live_cnt) + " LIVE INPUT" + (live_cnt == 1 ? "" : "S"))
            : "STANDBY";
        fb.text(live_txt, kStageX + 898, 57, 198, 17,
                live_cnt > 0 ? 0xff34d399u : 0xff94a3b8u, 700, "center");

        // Top-right quick actions: All Apps, Settings, Switch.
        const char* labels[3] = {"All Apps", "Settings", "Switch"};
        for (int i = 0; i < 3; ++i) {
            int ax = kStageX + 1122 + i * 212;
            int aw = 196;
            bool foc = (!library_open_ && band_ == kBandTopBar && topbar_idx_ == i);
            bool active_lib = (library_open_ && i == 0);
            fb.bordered_rect(ax, 44, aw, 48,
                             foc ? 0xff38bdf8u : (active_lib ? 0xff34d399u : 0x26ffffffu),
                             foc ? 0xff1e3550u : (active_lib ? 0xff13382du : 0xff111927u),
                             foc ? 3 : 1, 14);
            fb.text(labels[i], ax, 56, aw, 19,
                    foc ? 0xffffffffu : 0xffcbd5e1u, foc ? 700 : 500, "center");
        }
    }

    void render_library_overlay(FrameBuilder& fb) {
        int app_count = static_cast<int>(state_.apps.size());
        int total_rows = lib_grid_.total_rows(app_count, kLibCols);

        // Full 1768px console library overlay.
        fb.bordered_rect(kStageX, 126, kStageW, 822, 0xff38bdf8u, 0xf20b1220u, 2, 24);
        fb.rect(kStageX + 24, 152, 6, 36, 0xff38bdf8u, 3);
        std::string hdr = "ALL APPS LIBRARY  (" + std::to_string(app_count) + " APPS)";
        fb.text(hdr, kStageX + 44, 156, 860, 26, 0xfff8fafcu, 700, "left");

        std::string page_txt = "ROW " + std::to_string(lib_grid_.current_row(kLibCols) + 1) +
                               "/" + std::to_string(std::max(1, total_rows)) +
                               "   |   BACK TO CLOSE";
        fb.text(page_txt, kStageX + 940, 160, 796, 20, 0xff7dd3fcu, 600, "right");

        if (app_count == 0) {
            fb.text("No apps available in catalog", kStageX + 44, 340, 900, 28, 0xff94a3b8u, 500, "left");
        } else {
            const int card_w = 324;
            const int card_h = 192;
            const int gap = 20;
            const int start_x = kStageX + 34;

            for (int vr = 0; vr < kLibVisibleRows; ++vr) {
                int row = lib_grid_.row_offset + vr;
                if (row >= total_rows) break;
                for (int col = 0; col < kLibCols; ++col) {
                    int idx = row * kLibCols + col;
                    if (idx >= app_count) break;
                    const AppItem& app = state_.apps[static_cast<size_t>(idx)];
                    int x = start_x + col * (card_w + gap);
                    int y = 214 + vr * (card_h + 18);
                    bool foc = (idx == lib_grid_.index);

                    fb.bordered_rect(x, y, card_w, card_h,
                                     foc ? 0xff38bdf8u : 0x22ffffffu,
                                     foc ? 0xff1d2d44u : 0xff111927u,
                                     foc ? 3 : 1, 18);
                    if (foc) {
                        fb.rect(x + 24, y + 3, card_w - 48, 4, app.brand_color, 2);
                    }
                    fb.rect(x + (card_w - 72) / 2, y + 28, 72, 72, app.brand_color, 18);
                    fb.text(app_monogram(app.name), x + (card_w - 72) / 2, y + 43, 72, 34,
                            0xffffffffu, 700, "center");
                    fb.text(clip_utf8(app.name, 19), x + 14, y + 118, card_w - 28, 24,
                            foc ? 0xffffffffu : 0xffcbd5e1u, foc ? 700 : 500, "center");
                    fb.text(clip_utf8(app.id, 22), x + 14, y + 152, card_w - 28, 15,
                            0xff64748bu, 500, "center");
                }
            }

            // Bottom detail bar inside overlay.
            const AppItem& sel = state_.apps[static_cast<size_t>(lib_grid_.index)];
            fb.rect(kStageX + 34, 862, kStageW - 68, 62, 0xff111a2au, 14);
            fb.rect(kStageX + 54, 882, 14, 22, sel.brand_color, 4);
            fb.text("Selected: " + clip_utf8(sel.name, 34) + "  (" + sel.id + ")",
                    kStageX + 82, 879, 1080, 22, 0xfff8fafcu, 600, "left");
            fb.text("OK Launch   |   BACK Return to Console",
                    kStageX + 1180, 881, 530, 19, 0xff7dd3fcu, 600, "right");
        }
    }

    void render_main_stage(FrameBuilder& fb) {
        // Hero Telemetry Panel inside 1768px console stage.
        std::string hero_badge = "DESKBOX CONSOLE";
        std::string hero_title = "Console Stage";
        std::string hero_sub = "11-app favorites row + 4-card input dock";
        std::string hero_mono = "DB";
        uint32_t accent = 0xff38bdf8u;

        if (band_ == kBandTopBar) {
            hero_badge = "CONSOLE ACTION";
            if (topbar_idx_ == 0) {
                hero_title = "All Apps Library";
                hero_sub = std::to_string(state_.apps.size()) + " installed apps  |  OK to toggle library overlay";
                hero_mono = "AA";
            } else if (topbar_idx_ == 1) {
                hero_title = "Stock TV Settings";
                hero_sub = "Suspend Deskbox and open vendor TV settings";
                hero_mono = "TV";
            } else {
                hero_title = "Switch Launcher";
                hero_sub = "Swap live to " + state_.next_launcher_id();
                hero_mono = "SW";
            }
        } else if (band_ == kBandFavorites) {
            int fav_cnt = static_cast<int>(favorites_.size());
            if (fav_nav_.index >= fav_cnt) {
                hero_badge = "FULL LIBRARY";
                hero_title = "All Apps (" + std::to_string(state_.apps.size()) + ")";
                hero_sub = "Open the full scrollable app library overlay";
                hero_mono = "++";
                accent = 0xff38bdf8u;
            } else if (fav_cnt > 0) {
                const AppItem& app = state_.apps[favorites_[static_cast<size_t>(fav_nav_.index)]];
                hero_badge = "FAVORITE  " + std::to_string(fav_nav_.index + 1) + " / " +
                             std::to_string(fav_cnt);
                hero_title = clip_utf8(app.name, 26);
                hero_sub = (app.native_app ? "Lane 4 Native App" : "Favorite App") +
                           std::string("  |  ") + app.id + "  |  OK to launch";
                hero_mono = app_monogram(app.name);
                accent = app.brand_color;
            }
        } else if (band_ == kBandInputs && !state_.inputs.empty()) {
            const InputItem& in = state_.inputs[static_cast<size_t>(inputs_nav_.index)];
            hero_badge = in.connected ? "LIVE INPUT" : "INPUT DOCK";
            hero_title = clip_utf8(in.name, 26);
            hero_sub = (in.port_tag.empty() ? in.id : in.port_tag) + "  |  OK to switch input";
            hero_mono = app_monogram(in.name);
            accent = in.connected ? 0xff10b981u : 0xff38bdf8u;
        }

        fb.gradient(kStageX, 126, 1160, 168, 0xe8131c2cu, 0xe80b101cu, 22);
        fb.gradient(kStageX + 1180, 126, 588, 168, 0xe8131c2cu, 0xe80b101cu, 22);
        fb.gradient(kStageX + 1180, 126, 588, 168, with_alpha(accent, 0x36), 0x00000000u, 22);

        fb.rect(kStageX + 24, 152, 6, 116, accent, 3);
        fb.rect(kStageX + 48, 148, 226, 30, with_alpha(accent, 0x36), 10);
        fb.text(hero_badge, kStageX + 48, 154, 226, 15, accent, 700, "center");
        fb.text(hero_title, kStageX + 48, 190, 1080, 44, 0xfff8fafcu, 700, "left");
        fb.text(hero_sub, kStageX + 48, 248, 1080, 21, 0xff94a3b8u, 500, "left");

        fb.rect(kStageX + 1424, 160, 100, 100, accent, 24);
        fb.text(hero_mono, kStageX + 1424, 182, 100, 46, 0xffffffffu, 700, "center");

        // Row 1: 11-App Horizontal Favorites Row (6 visible cards across 1768px stage).
        int fav_cnt = static_cast<int>(favorites_.size());
        int total_slots = fav_slot_count();
        std::string fav_hdr = "FAVORITES  (" + std::to_string(fav_cnt) + "/" +
                              std::to_string(kMaxFavorites) + " SLOTS)";
        fb.text(fav_hdr, kStageX, 314, 700, 18,
                band_ == kBandFavorites ? 0xff38bdf8u : 0xff64748bu, 700, "left");
        std::string fav_pos = "SLOT " + std::to_string(fav_nav_.index + 1) + " / " +
                              std::to_string(total_slots);
        fb.text(fav_pos, kStageX + 1268, 314, 500, 18, 0xff94a3b8u, 600, "right");

        int fav_end = std::min(total_slots, fav_nav_.offset + kVisibleFavCards);
        for (int i = fav_nav_.offset; i < fav_end; ++i) {
            int vis = i - fav_nav_.offset;
            int x = kStageX + vis * (278 + 20);
            int y = 346;
            int w = 278;
            int h = 218;
            bool foc = (band_ == kBandFavorites && i == fav_nav_.index);
            bool is_all_apps = (i >= fav_cnt);

            fb.bordered_rect(x, y, w, h,
                             foc ? 0xff38bdf8u : 0x20ffffffu,
                             foc ? 0xff1e2f47u : 0xff111927u,
                             foc ? 3 : 1, 20);
            if (foc) {
                fb.rect(x + 22, y + h - 6, w - 44, 4, 0xff38bdf8u, 2);
            }

            if (is_all_apps) {
                fb.rect(x + (w - 76) / 2, y + 36, 76, 76, 0xff1e3a5fu, 20);
                fb.text("ALL", x + (w - 76) / 2, y + 57, 76, 26, 0xff7dd3fcu, 700, "center");
                fb.text("All Apps", x + 12, y + 132, w - 24, 24,
                        foc ? 0xffffffffu : 0xffcbd5e1u, 700, "center");
                fb.text(std::to_string(state_.apps.size()) + " total", x + 12, y + 166, w - 24, 16,
                        0xff7dd3fcu, 600, "center");
            } else {
                const AppItem& app = state_.apps[favorites_[static_cast<size_t>(i)]];
                fb.text(std::to_string(i + 1), x + 16, y + 14, 34, 15,
                        foc ? 0xff7dd3fcu : 0xff475569u, 700, "left");
                fb.rect(x + (w - 76) / 2, y + 34, 76, 76, app.brand_color, 18);
                fb.text(app_monogram(app.name), x + (w - 76) / 2, y + 50, 76, 36,
                        0xffffffffu, 700, "center");
                fb.text(clip_utf8(app.name, 17), x + 12, y + 130, w - 24, 23,
                        foc ? 0xffffffffu : 0xffcbd5e1u, foc ? 700 : 500, "center");
                if (app.native_app) {
                    fb.text("NATIVE", x + 12, y + 166, w - 24, 15, 0xff38bdf8u, 700, "center");
                }
            }
        }
        if (fav_nav_.offset > 0) {
            fb.text("<", 34, 434, 30, 38, 0xff38bdf8u, 700, "center");
        }
        if (fav_end < total_slots) {
            fb.text(">", 1856, 434, 30, 38, 0xff38bdf8u, 700, "center");
        }

        // Row 2: 4-Card Bottom Input Dock across full 1768px stage.
        std::string dock_hdr = "INPUTS DOCK  (4-CARD STAGE)";
        if (!state_.inputs.empty()) {
            dock_hdr = "INPUTS DOCK  (" + std::to_string(inputs_nav_.index + 1) + "/" +
                       std::to_string(state_.inputs.size()) + ")";
        }
        fb.text(dock_hdr, kStageX, 598, 700, 18,
                band_ == kBandInputs ? 0xff38bdf8u : 0xff64748bu, 700, "left");

        if (state_.inputs.empty()) {
            fb.bordered_rect(kStageX, 632, kStageW, 294, 0x20ffffffu, 0xff111927u, 1, 20);
            fb.text("No inputs reported", kStageX + 36, 756, 800, 26, 0xff94a3b8u, 500, "left");
        } else {
            int in_count = static_cast<int>(state_.inputs.size());
            int in_end = std::min(in_count, inputs_nav_.offset + kVisibleInputCards);
            for (int i = inputs_nav_.offset; i < in_end; ++i) {
                const InputItem& in = state_.inputs[static_cast<size_t>(i)];
                int slot = i - inputs_nav_.offset;
                int x = kStageX + slot * (424 + 24);
                int y = 632;
                int w = 424;
                int h = 294;
                bool foc = (band_ == kBandInputs && i == inputs_nav_.index);

                fb.bordered_rect(x, y, w, h,
                                 foc ? 0xff38bdf8u : 0x20ffffffu,
                                 foc ? 0xff1c2d45u : 0xff111927u,
                                 foc ? 3 : 1, 22);
                if (foc) {
                    fb.rect(x + 28, y + h - 6, w - 56, 4, 0xff38bdf8u, 2);
                }

                // Live/Standby badge + slot number badge.
                fb.rect(x + 24, y + 24, 114, 30, in.connected ? 0x3010b981u : 0x16ffffffu, 12);
                fb.text(in.connected ? "LIVE" : (in.is_boot ? "BOOT" : "STANDBY"),
                        x + 24, y + 30, 114, 15,
                        in.connected ? 0xff34d399u : 0xff94a3b8u, 700, "center");
                fb.rect(x + w - 56, y + 22, 34, 34, foc ? 0x4438bdf8u : 0x14ffffffu, 10);
                fb.text(std::to_string(i + 1), x + w - 56, y + 28, 34, 18,
                        foc ? 0xff7dd3fcu : 0xff94a3b8u, 700, "center");

                // Input console icon monogram.
                fb.rect(x + (w - 86) / 2, y + 84, 86, 86,
                        in.connected ? 0xff0f766eu : 0xff1e293bu, 22);
                fb.text(app_monogram(in.name), x + (w - 86) / 2, y + 104, 86, 36,
                        0xffffffffu, 700, "center");

                fb.text(clip_utf8(in.name, 20), x + 20, y + 196, w - 40, 28,
                        foc ? 0xffffffffu : 0xffcbd5e1u, foc ? 700 : 600, "center");
                fb.text(clip_utf8(in.port_tag.empty() ? in.id : in.port_tag, 22),
                        x + 20, y + 238, w - 40, 18, 0xff64748bu, 500, "center");
            }
            if (inputs_nav_.offset > 0) {
                fb.text("<", 34, 756, 30, 38, 0xff38bdf8u, 700, "center");
            }
            if (in_end < in_count) {
                fb.text(">", 1856, 756, 30, 38, 0xff38bdf8u, 700, "center");
            }
        }
    }

    void render() {
        if (state_.suspended) return;
        clamp_all();

        FrameBuilder fb;
        fb.gradient(0, 0, kScreenWidth, kScreenHeight, 0xff0c1424u, 0xff050912u, 0);

        render_top_status_bar(fb);
        if (library_open_) {
            render_library_overlay(fb);
        } else {
            render_main_stage(fb);
        }

        // Bottom console telemetry footer (1768px aligned).
        fb.rect(kStageX, 968, kStageW, 60, 0xaa0b111eu, 16);
        fb.text(library_open_
                    ? "ARROWS Browse Library   |   OK Launch App   |   BACK Close Overlay"
                    : "UP Top Bar / All Apps   |   LEFT/RIGHT Favorites & Dock   |   DOWN Input Dock   |   OK Open",
                kStageX + 26, 986, 1260, 20, 0xff94a3b8u, 500, "left");
        fb.text(clip_utf8(status_line_, 32), kStageX + 1310, 986, 430, 20, 0xff38bdf8u, 600, "right");

        pipe_.emit_frame(fb);
    }

    SessionState state_;
    PipeClient pipe_;
    DeskboxBand band_;
    int topbar_idx_;
    bool library_open_;
    std::vector<size_t> favorites_;
    RowNav fav_nav_;
    RowNav inputs_nav_;
    GridNav lib_grid_;
    std::string status_line_;
};

}  // namespace

int main() {
    DeskboxLauncher launcher;
    return run_pipe_loop(launcher);
}
