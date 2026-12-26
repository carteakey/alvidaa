// SPDX-License-Identifier: MIT
// tvos-exec: Standalone C++11 Lane 4 executable launcher with a tvOS Home
// navigation model (inspired by @SGNight's native-tvos.js).
//
// Navigation & Layout:
//   - Band 0: Top quick actions bar (Switch Launcher, Stock Settings) + clock.
//   - Band 1: Hero showcase + horizontal Inputs shelf with focus card scaling.
//   - Band 2: Direct scrollable 5-column All-Apps grid right on Home (no
//             separate Apps drawer needed). Up from row 0 returns to Inputs.

#include "../fmtv_pipe_client.hpp"

#include <algorithm>
#include <string>

using namespace alvidaa::pipe_sdk;

namespace {

enum TvOsBand {
    kBandActions = 0,
    kBandInputs = 1,
    kBandApps = 2
};

static const int kVisibleInputs = 5;
static const int kGridCols = 5;
static const int kGridVisibleRows = 2;

class TvOsLauncher {
public:
    TvOsLauncher()
        : band_(kBandInputs),
          action_idx_(0),
          status_line_("Ready") {
        state_.launcher_id = "tvos-exec";
    }

    void on_init(const picojson::object& msg) {
        state_.apply_message(msg);
        if (state_.inputs.empty() && !state_.apps.empty()) {
            band_ = kBandApps;
        } else {
            band_ = kBandInputs;
        }
        clamp_all();
        render();
    }

    void on_state(const picojson::object& msg) {
        state_.apply_message(msg);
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
            status_line_ = "Catalog updated";
            render();
            return true;
        }
        return true;
    }

    void on_key(const std::string& key, const std::string& action) {
        if (action == "release") return;
        clamp_all();

        if (key == "home") {
            band_ = state_.inputs.empty() ? kBandApps : kBandInputs;
            inputs_nav_.index = 0;
            inputs_nav_.offset = 0;
            apps_grid_.index = 0;
            apps_grid_.row_offset = 0;
            status_line_ = "Home";
            clamp_all();
            render();
            return;
        }

        if (key == "back") {
            if (band_ == kBandApps && apps_grid_.index > 0) {
                apps_grid_.index = 0;
                apps_grid_.row_offset = 0;
                if (!state_.inputs.empty()) band_ = kBandInputs;
                status_line_ = "Top of Home";
                render();
                return;
            }
            if (band_ == kBandActions && !state_.inputs.empty()) {
                band_ = kBandInputs;
                render();
                return;
            }
            if (band_ == kBandApps && !state_.inputs.empty()) {
                band_ = kBandInputs;
                render();
                return;
            }
            status_line_ = "Switching to default UI";
            render();
            pipe_.emit_launcher_select("default");
            return;
        }

        if (key == "up") {
            if (band_ == kBandApps) {
                if (!apps_grid_.move_up(static_cast<int>(state_.apps.size()), kGridCols, kGridVisibleRows)) {
                    band_ = state_.inputs.empty() ? kBandActions : kBandInputs;
                }
            } else if (band_ == kBandInputs) {
                band_ = kBandActions;
            }
            render();
            return;
        }

        if (key == "down") {
            if (band_ == kBandActions) {
                if (!state_.inputs.empty()) band_ = kBandInputs;
                else if (!state_.apps.empty()) band_ = kBandApps;
            } else if (band_ == kBandInputs) {
                if (!state_.apps.empty()) {
                    band_ = kBandApps;
                    int col = std::min(kGridCols - 1, std::max(0, inputs_nav_.index - inputs_nav_.offset));
                    apps_grid_.index = std::min(static_cast<int>(state_.apps.size()) - 1, col);
                    apps_grid_.row_offset = 0;
                    apps_grid_.clamp(static_cast<int>(state_.apps.size()), kGridCols, kGridVisibleRows);
                }
            } else if (band_ == kBandApps) {
                apps_grid_.move_down(static_cast<int>(state_.apps.size()), kGridCols, kGridVisibleRows);
            }
            render();
            return;
        }

        if (key == "left") {
            if (band_ == kBandActions) {
                action_idx_ = (action_idx_ + 1) % 2;
            } else if (band_ == kBandInputs) {
                inputs_nav_.move_left(static_cast<int>(state_.inputs.size()), kVisibleInputs, false);
            } else if (band_ == kBandApps) {
                apps_grid_.move_left(static_cast<int>(state_.apps.size()), kGridCols, kGridVisibleRows);
            }
            render();
            return;
        }

        if (key == "right") {
            if (band_ == kBandActions) {
                action_idx_ = (action_idx_ + 1) % 2;
            } else if (band_ == kBandInputs) {
                inputs_nav_.move_right(static_cast<int>(state_.inputs.size()), kVisibleInputs, false);
            } else if (band_ == kBandApps) {
                apps_grid_.move_right(static_cast<int>(state_.apps.size()), kGridCols, kGridVisibleRows);
            }
            render();
            return;
        }

        if (key == "select") {
            if (band_ == kBandActions) {
                if (action_idx_ == 0) {
                    std::string target = state_.next_launcher_id();
                    status_line_ = "Switching to " + target;
                    render();
                    pipe_.emit_launcher_select(target);
                } else {
                    status_line_ = "Opening Stock Settings";
                    render();
                    pipe_.emit_settings_open_stock();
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
            if (band_ == kBandApps && !state_.apps.empty()) {
                const AppItem& app = state_.apps[static_cast<size_t>(apps_grid_.index)];
                status_line_ = "Launching " + clip_utf8(app.name, 22);
                render();
                pipe_.emit_app_launch(app.id);
                return;
            }
        }
    }

private:
    void clamp_all() {
        inputs_nav_.clamp(static_cast<int>(state_.inputs.size()), kVisibleInputs);
        apps_grid_.clamp(static_cast<int>(state_.apps.size()), kGridCols, kGridVisibleRows);
        if (action_idx_ < 0 || action_idx_ > 1) action_idx_ = 0;
    }

    void render() {
        if (state_.suspended) return;
        clamp_all();

        FrameBuilder fb;
        // Full-screen tvOS twilight atmospheric backdrop.
        fb.gradient(0, 0, kScreenWidth, kScreenHeight, 0xff0d1526u, 0xff04070fu, 0);

        // Ambient glow tinted by the focused app or live input.
        uint32_t hero_accent = 0xff38bdf8u;
        std::string hero_title = "tvOS Home";
        std::string hero_sub = "Select an input or browse apps below";
        if (band_ == kBandActions) {
            hero_accent = action_idx_ == 0 ? 0xff38bdf8u : 0xff94a3b8u;
            hero_title = action_idx_ == 0 ? "Switch Launcher" : "Stock TV Settings";
            hero_sub = action_idx_ == 0
                ? ("Next launcher: " + state_.next_launcher_id() + "  |  OK to swap live")
                : "Hand off cleanly to Hisense stock settings";
        } else if (band_ == kBandInputs && !state_.inputs.empty()) {
            const InputItem& in = state_.inputs[static_cast<size_t>(inputs_nav_.index)];
            hero_accent = in.connected ? 0xff10b981u : 0xff64748bu;
            hero_title = clip_utf8(in.name, 28);
            hero_sub = (in.connected ? "Live signal" : "Standby");
            if (!in.port_tag.empty()) hero_sub += "  |  " + in.port_tag;
            hero_sub += "  |  OK to switch input";
        } else if (band_ == kBandApps && !state_.apps.empty()) {
            const AppItem& app = state_.apps[static_cast<size_t>(apps_grid_.index)];
            hero_accent = app.brand_color;
            hero_title = clip_utf8(app.name, 28);
            hero_sub = (app.native_app ? "Lane 4 Native App" : "Installed App") +
                       std::string("  |  ") + app.id + "  |  OK to launch";
        }
        fb.gradient(0, 0, kScreenWidth, 420, with_alpha(hero_accent, 0x26), 0x00000000u, 0);

        // Top-left live status pill.
        int live_cnt = state_.live_input_count();
        fb.rect(96, 44, 340, 44, 0x99121a28u, 22);
        fb.rect(116, 61, 10, 10, live_cnt > 0 ? 0xff34d399u : 0xff64748bu, 5);
        std::string pill = std::to_string(live_cnt) + " LIVE  |  " +
                           std::to_string(state_.apps.size()) + " APPS";
        fb.text(pill, 138, 53, 284, 18, 0xffcbd5e1u, 600, "left");

        // Top quick actions: Switch Launcher & Settings.
        const char* act_labels[2] = {"Switch Launcher", "Settings"};
        const int act_x[2] = {1040, 1280};
        const int act_w[2] = {222, 164};
        for (int i = 0; i < 2; ++i) {
            bool foc = (band_ == kBandActions && action_idx_ == i);
            int pad = foc ? 4 : 0;
            fb.bordered_rect(act_x[i] - pad, 42 - pad, act_w[i] + 2 * pad, 48 + 2 * pad,
                             foc ? 0xfff8fafcu : 0x33ffffffu,
                             foc ? 0xff22314au : 0x88131b2au,
                             foc ? 3 : 1, 24);
            fb.text(act_labels[i], act_x[i], 54, act_w[i], 20,
                    foc ? 0xffffffffu : 0xffcbd5e1u, foc ? 700 : 500, "center");
        }

        // Top-right tvOS date & clock.
        fb.text(format_date(state_.settings), 1470, 36, 354, 18, 0xff94a3b8u, 600, "right");
        fb.text(format_clock(state_.settings), 1470, 62, 354, 48, 0xfff8fafcu, 300, "right");

        // Hero title & status band.
        fb.text(hero_title, 96, 124, 1320, 56, 0xfff8fafcu, 700, "left");
        fb.rect(98, 204, 12, 12, hero_accent, 6);
        fb.text(hero_sub, 122, 196, 1460, 22, 0xffcbd5e1u, 500, "left");

        // Band 1: Top Hero Inputs Shelf.
        std::string in_hdr = "INPUTS SHELF";
        if (!state_.inputs.empty()) {
            in_hdr += "  (" + std::to_string(inputs_nav_.index + 1) + "/" +
                      std::to_string(state_.inputs.size()) + ")";
        }
        fb.text(in_hdr, 96, 250, 600, 18,
                band_ == kBandInputs ? 0xfff8fafcu : 0xff64748bu, 700, "left");

        if (state_.inputs.empty()) {
            fb.rect(96, 282, 1728, 108, 0x88111826u, 20);
            fb.text("No inputs reported — browse your apps below", 128, 320, 1000, 24,
                    0xff94a3b8u, 500, "left");
        } else {
            int in_count = static_cast<int>(state_.inputs.size());
            int in_end = std::min(in_count, inputs_nav_.offset + kVisibleInputs);
            for (int i = inputs_nav_.offset; i < in_end; ++i) {
                const InputItem& in = state_.inputs[static_cast<size_t>(i)];
                int slot = i - inputs_nav_.offset;
                int x = 96 + slot * 350;
                int y = 282;
                int w = 328;
                int h = 112;
                bool foc = (band_ == kBandInputs && i == inputs_nav_.index);
                int scale = foc ? 8 : 0;

                // Focus highlight scaling + luminous tvOS card border.
                if (foc) {
                    fb.rect(x - scale, y - scale, w + 2 * scale, h + 2 * scale, 0xeeffffffu, 24);
                    fb.gradient(x - scale + 3, y - scale + 3, w + 2 * scale - 6, h + 2 * scale - 6,
                                0xff283852u, 0xff162033u, 21);
                    fb.rect(x + 24, y - scale + 3, w - 48, 3, 0xff38bdf8u, 2);
                } else {
                    fb.bordered_rect(x, y, w, h, 0x22ffffffu, 0xcc121a28u, 1, 20);
                }

                fb.rect(x + 20, y + 22, 12, 12, in.connected ? 0xff10b981u : 0xff475569u, 6);
                fb.text(in.connected ? "LIVE" : "STANDBY", x + 42, y + 18, 140, 15,
                        in.connected ? 0xff34d399u : 0xff64748bu, 700, "left");
                if (!in.port_tag.empty()) {
                    fb.text(clip_utf8(in.port_tag, 12), x + 188, y + 18, 120, 15,
                            0xff94a3b8u, 600, "right");
                }
                fb.text(clip_utf8(in.name, 18), x + 20, y + 54, w - 40, 26,
                        foc ? 0xffffffffu : 0xffcbd5e1u, foc ? 700 : 500, "left");
            }
            if (inputs_nav_.offset > 0) {
                fb.text("<", 54, 316, 30, 36, 0xff94a3b8u, 700, "center");
            }
            if (in_end < in_count) {
                fb.text(">", 1836, 316, 30, 36, 0xff94a3b8u, 700, "center");
            }
        }

        // Band 2: Direct Scrollable All-Apps Grid right on Home.
        int app_count = static_cast<int>(state_.apps.size());
        int total_rows = apps_grid_.total_rows(app_count, kGridCols);
        std::string apps_hdr = "ALL APPS";
        if (app_count > 0) {
            apps_hdr += "  (" + std::to_string(app_count) + "  |  ROW " +
                        std::to_string(apps_grid_.current_row(kGridCols) + 1) + "/" +
                        std::to_string(std::max(1, total_rows)) + ")";
        }
        fb.text(apps_hdr, 96, 434, 800, 18,
                band_ == kBandApps ? 0xfff8fafcu : 0xff64748bu, 700, "left");

        if (app_count == 0) {
            fb.rect(96, 470, 1728, 220, 0x88111826u, 24);
            fb.text("No apps available in catalog", 136, 558, 900, 28, 0xff94a3b8u, 500, "left");
        } else {
            for (int vr = 0; vr < kGridVisibleRows; ++vr) {
                int row = apps_grid_.row_offset + vr;
                if (row >= total_rows) break;
                for (int col = 0; col < kGridCols; ++col) {
                    int idx = row * kGridCols + col;
                    if (idx >= app_count) break;
                    const AppItem& app = state_.apps[static_cast<size_t>(idx)];
                    int x = 96 + col * 350;
                    int y = 472 + vr * 246;
                    int w = 328;
                    int h = 216;
                    bool foc = (band_ == kBandApps && idx == apps_grid_.index);
                    int scale = foc ? 10 : 0;

                    if (foc) {
                        fb.rect(x - scale, y - scale, w + 2 * scale, h + 2 * scale, 0xf2ffffffu, 28);
                        fb.gradient(x - scale + 4, y - scale + 4, w + 2 * scale - 8, h + 2 * scale - 8,
                                    0xff27364fu, 0xff141d2eu, 24);
                        fb.rect(x + 24, y - scale + 4, w - 48, 4, app.brand_color, 2);
                    } else {
                        fb.bordered_rect(x, y, w, h, 0x20ffffffu, 0xcc111827u, 1, 24);
                    }

                    // App icon tile / monogram badge.
                    fb.rect(x + (w - 84) / 2, y + 32, 84, 84, app.brand_color, 22);
                    fb.text(app_monogram(app.name), x + (w - 84) / 2, y + 50, 84, 38,
                            0xffffffffu, 700, "center");

                    fb.text(clip_utf8(app.name, 18), x + 16, y + 136, w - 32, 26,
                            foc ? 0xffffffffu : 0xffcbd5e1u, foc ? 700 : 500, "center");
                    if (app.native_app) {
                        fb.text("NATIVE", x + 16, y + 174, w - 32, 15, 0xff38bdf8u, 700, "center");
                    }
                }
            }
            // Scroll indicator along right gutter when > 2 rows exist.
            if (total_rows > kGridVisibleRows) {
                int track_y = 472;
                int track_h = 462;
                fb.rect(1852, track_y, 8, track_h, 0x28ffffffu, 4);
                int thumb_h = std::max(60, (track_h * kGridVisibleRows) / total_rows);
                int max_off = std::max(1, total_rows - kGridVisibleRows);
                int thumb_y = track_y + ((track_h - thumb_h) * apps_grid_.row_offset) / max_off;
                fb.rect(1852, thumb_y, 8, thumb_h, 0xfff8fafcu, 4);
            }
        }

        // Footer hints + status.
        fb.rect(96, 992, 1728, 54, 0x880b1120u, 16);
        fb.text("UP/DOWN Actions, Inputs & All-Apps Grid   |   OK Launch / Switch   |   BACK Top / Default",
                124, 1007, 1220, 20, 0xff94a3b8u, 500, "left");
        fb.text(clip_utf8(status_line_, 32), 1370, 1007, 426, 20, 0xff38bdf8u, 600, "right");

        pipe_.emit_frame(fb);
    }

    SessionState state_;
    PipeClient pipe_;
    TvOsBand band_;
    int action_idx_;
    RowNav inputs_nav_;
    GridNav apps_grid_;
    std::string status_line_;
};

}  // namespace

int main() {
    TvOsLauncher launcher;
    return run_pipe_loop(launcher);
}
