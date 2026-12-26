// SPDX-License-Identifier: MIT
// fmtv-exec: Standalone C++11 Lane 4 executable launcher with a Free My TV
// navigation model (inspired by @JacksonDCollins et al.'s free-my-tv-native.js).
//
// Navigation & Layout:
//   - Large calm centered clock & date hero with quiet focus/live status pill.
//   - Curated horizontal shelf combining inputs and apps in a clean row.
//   - Bottom utility bar with live Light / Dark / OLED-Black palette toggle
//     (persisted via settings.set "fmtv_palette"), Stock Settings, and Switch
//     Launcher shortcuts.

#include "../fmtv_pipe_client.hpp"

#include <algorithm>
#include <string>
#include <vector>

using namespace alvidaa::pipe_sdk;

namespace {

static const int kVisibleShelfCards = 6;

enum FmtvBand {
    kBandShelf = 0,
    kBandActions = 1
};

enum FmtvPaletteId {
    kPaletteDark = 0,
    kPaletteLight = 1,
    kPaletteOled = 2
};

struct Palette {
    const char* id;
    const char* label;
    uint32_t bg_top;
    uint32_t bg_bottom;
    uint32_t pill_bg;
    uint32_t card_bg;
    uint32_t card_focus_bg;
    uint32_t card_border;
    uint32_t focus_border;
    uint32_t text_primary;
    uint32_t text_secondary;
    uint32_t text_muted;
    uint32_t accent;
    uint32_t live_color;
    uint32_t footer_bg;
};

inline Palette get_palette(FmtvPaletteId p) {
    if (p == kPaletteLight) {
        Palette pal = {
            "light", "Light",
            0xfff5f7fbu, 0xffe2e8f0u,
            0xeeffffffu,
            0xf5ffffffu, 0xffffffffu,
            0xffcbd5e1u, 0xff0284c7u,
            0xff0f172au, 0xff334155u, 0xff64748bu,
            0xff0284c7u, 0xff059669u, 0xdde2e8f0u
        };
        return pal;
    }
    if (p == kPaletteOled) {
        Palette pal = {
            "oled", "OLED Black",
            0xff000000u, 0xff000000u,
            0xff0d1016u,
            0xff0a0c10u, 0xff161b24u,
            0xff1f2937u, 0xfffbbf24u,
            0xffffffffu, 0xffd1d5dbu, 0xff9ca3afu,
            0xfffbbf24u, 0xff34d399u, 0xff08090cu
        };
        return pal;
    }
    Palette pal = {
        "dark", "Dark",
        0xff0e1422u, 0xff06080fu,
        0xc8151a26u,
        0xd8141a26u, 0xff222b3eu,
        0x28ffffffu, 0xfff59e0bu,
        0xfff8fafcu, 0xffcbd5e1u, 0xff94a3b8u,
        0xfff59e0bu, 0xff10b981u, 0xaa0b0f19u
    };
    return pal;
}

inline FmtvPaletteId parse_palette_name(const std::string& name) {
    if (name == "light") return kPaletteLight;
    if (name == "oled" || name == "oled-black" || name == "black") return kPaletteOled;
    return kPaletteDark;
}

struct ShelfEntry {
    bool is_input;
    size_t index;
    ShelfEntry(bool in, size_t idx) : is_input(in), index(idx) {}
};

class FmtvLauncher {
public:
    FmtvLauncher()
        : band_(kBandShelf),
          action_idx_(0),
          palette_(kPaletteDark),
          status_line_("Calm & ad-free") {
        state_.launcher_id = "fmtv-exec";
    }

    void on_init(const picojson::object& msg) {
        state_.apply_message(msg);
        sync_palette_from_settings();
        rebuild_shelf();
        clamp_all();
        render();
    }

    void on_state(const picojson::object& msg) {
        state_.apply_message(msg);
        sync_palette_from_settings();
        rebuild_shelf();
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
            status_line_ = "Shelf refreshed";
            render();
            return true;
        }
        return true;
    }

    void on_key(const std::string& key, const std::string& action) {
        if (action == "release") return;
        clamp_all();

        if (key == "home") {
            band_ = kBandShelf;
            shelf_nav_.index = 0;
            shelf_nav_.offset = 0;
            status_line_ = "Home";
            clamp_all();
            render();
            return;
        }

        if (key == "back") {
            if (band_ == kBandActions) {
                band_ = kBandShelf;
                render();
                return;
            }
            status_line_ = "Switching to default UI";
            render();
            pipe_.emit_launcher_select("default");
            return;
        }

        if (key == "down") {
            if (band_ == kBandShelf) {
                band_ = kBandActions;
                render();
            }
            return;
        }

        if (key == "up") {
            if (band_ == kBandActions && !shelf_.empty()) {
                band_ = kBandShelf;
                render();
            }
            return;
        }

        if (key == "left") {
            if (band_ == kBandShelf) {
                shelf_nav_.move_left(static_cast<int>(shelf_.size()), kVisibleShelfCards, false);
            } else {
                action_idx_ = (action_idx_ + 2) % 3;
            }
            render();
            return;
        }

        if (key == "right") {
            if (band_ == kBandShelf) {
                shelf_nav_.move_right(static_cast<int>(shelf_.size()), kVisibleShelfCards, false);
            } else {
                action_idx_ = (action_idx_ + 1) % 3;
            }
            render();
            return;
        }

        if (key == "select") {
            if (band_ == kBandShelf && !shelf_.empty()) {
                const ShelfEntry& entry = shelf_[static_cast<size_t>(shelf_nav_.index)];
                if (entry.is_input) {
                    const InputItem& in = state_.inputs[entry.index];
                    status_line_ = "Switching to " + clip_utf8(in.name, 24);
                    render();
                    pipe_.emit_input_switch(in.id);
                } else {
                    const AppItem& app = state_.apps[entry.index];
                    status_line_ = "Launching " + clip_utf8(app.name, 24);
                    render();
                    pipe_.emit_app_launch(app.id);
                }
                return;
            }
            if (band_ == kBandActions) {
                if (action_idx_ == 0) {
                    cycle_palette();
                } else if (action_idx_ == 1) {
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
        }
    }

private:
    void sync_palette_from_settings() {
        std::string p = state_.setting_string("fmtv_palette", "");
        if (p.empty()) p = state_.setting_string("palette", "");
        if (!p.empty()) {
            palette_ = parse_palette_name(p);
        }
    }

    void cycle_palette() {
        int next = (static_cast<int>(palette_) + 1) % 3;
        palette_ = static_cast<FmtvPaletteId>(next);
        Palette pal = get_palette(palette_);
        state_.settings["fmtv_palette"] = picojson::value(std::string(pal.id));
        status_line_ = std::string("Palette: ") + pal.label;
        render();
        pipe_.emit_settings_set("fmtv_palette", picojson::value(std::string(pal.id)));
    }

    void rebuild_shelf() {
        shelf_.clear();
        for (size_t i = 0; i < state_.inputs.size(); ++i) {
            shelf_.push_back(ShelfEntry(true, i));
        }
        for (size_t i = 0; i < state_.apps.size(); ++i) {
            shelf_.push_back(ShelfEntry(false, i));
        }
        if (shelf_.empty()) {
            band_ = kBandActions;
        }
    }

    void clamp_all() {
        shelf_nav_.clamp(static_cast<int>(shelf_.size()), kVisibleShelfCards);
        if (action_idx_ < 0 || action_idx_ > 2) action_idx_ = 0;
    }

    void render() {
        if (state_.suspended) return;
        clamp_all();
        const Palette pal = get_palette(palette_);

        FrameBuilder fb;
        // Full-screen calm backdrop matching active Light / Dark / OLED-Black palette.
        fb.gradient(0, 0, kScreenWidth, kScreenHeight, pal.bg_top, pal.bg_bottom, 0);

        // Quiet top header: subtle brand wordmark + live palette indicator badge.
        fb.text("FREE MY TV", 96, 44, 420, 20, pal.text_muted, 700, "left");
        fb.bordered_rect(1556, 38, 268, 42, pal.card_border, pal.pill_bg, 1, 21);
        fb.rect(1576, 54, 10, 10, pal.accent, 5);
        fb.text(std::string("PALETTE: ") + pal.label, 1596, 48, 214, 17, pal.text_secondary, 600, "left");

        // Monumental centered calm clock & date hero.
        fb.text(format_clock(state_.settings), 160, 96, 1600, 148, pal.text_primary, 300, "center");
        fb.text(format_date(state_.settings), 160, 294, 1600, 28, pal.text_secondary, 500, "center");

        // Quiet centered status / focus cue pill.
        std::string cue = "Ready";
        uint32_t cue_dot = pal.accent;
        if (band_ == kBandShelf && !shelf_.empty()) {
            const ShelfEntry& entry = shelf_[static_cast<size_t>(shelf_nav_.index)];
            if (entry.is_input) {
                const InputItem& in = state_.inputs[entry.index];
                cue = clip_utf8(in.name, 28) + "  |  " + (in.connected ? "LIVE SIGNAL" : "INPUT");
                cue_dot = in.connected ? pal.live_color : pal.text_muted;
            } else {
                const AppItem& app = state_.apps[entry.index];
                cue = clip_utf8(app.name, 28) + "  |  OK TO LAUNCH";
                cue_dot = app.brand_color;
            }
        } else {
            if (action_idx_ == 0) {
                cue = std::string("Palette: ") + pal.label + "  |  OK to cycle Dark / Light / OLED";
            } else if (action_idx_ == 1) {
                cue = "Stock TV Settings  |  OK to open";
            } else {
                cue = "Switch Launcher  |  Next: " + state_.next_launcher_id();
            }
        }
        fb.bordered_rect(510, 356, 900, 52, pal.card_border, pal.pill_bg, 1, 26);
        fb.rect(536, 376, 12, 12, cue_dot, 6);
        fb.text(cue, 560, 369, 824, 21, pal.text_primary, 600, "center");

        // Band 0: Curated Horizontal Shelf.
        std::string shelf_hdr = "CURATED SHELF";
        if (!shelf_.empty()) {
            shelf_hdr += "  (" + std::to_string(shelf_nav_.index + 1) + "/" +
                         std::to_string(shelf_.size()) + ")";
        }
        fb.text(shelf_hdr, 96, 444, 700, 19,
                band_ == kBandShelf ? pal.accent : pal.text_muted, 700, "left");

        if (shelf_.empty()) {
            fb.bordered_rect(96, 480, 1728, 240, pal.card_border, pal.card_bg, 1, 24);
            fb.text("No inputs or apps in catalog", 136, 582, 900, 26, pal.text_muted, 500, "left");
        } else {
            int count = static_cast<int>(shelf_.size());
            int end = std::min(count, shelf_nav_.offset + kVisibleShelfCards);
            for (int i = shelf_nav_.offset; i < end; ++i) {
                const ShelfEntry& entry = shelf_[static_cast<size_t>(i)];
                int vis = i - shelf_nav_.offset;
                int x = 96 + vis * (272 + 19);
                int y = 480;
                int w = 272;
                int h = 248;
                bool foc = (band_ == kBandShelf && i == shelf_nav_.index);

                fb.bordered_rect(x, y, w, h,
                                 foc ? pal.focus_border : pal.card_border,
                                 foc ? pal.card_focus_bg : pal.card_bg,
                                 foc ? 3 : 1, 24);
                if (foc) {
                    fb.rect(x + 36, y + h - 7, w - 72, 4, pal.accent, 2);
                }

                if (entry.is_input) {
                    const InputItem& in = state_.inputs[entry.index];
                    fb.rect(x + 22, y + 22, 10, 10, in.connected ? pal.live_color : pal.text_muted, 5);
                    fb.text(in.connected ? "LIVE INPUT" : "INPUT", x + 40, y + 18, 160, 15,
                            in.connected ? pal.live_color : pal.text_muted, 700, "left");
                    fb.rect(x + (w - 78) / 2, y + 66, 78, 78,
                            in.connected ? pal.live_color : pal.accent, 20);
                    fb.text(app_monogram(in.name), x + (w - 78) / 2, y + 83, 78, 34,
                            0xffffffffu, 700, "center");
                    fb.text(clip_utf8(in.name, 16), x + 16, y + 166, w - 32, 24,
                            pal.text_primary, foc ? 700 : 600, "center");
                    fb.text(clip_utf8(in.port_tag.empty() ? in.id : in.port_tag, 18),
                            x + 16, y + 202, w - 32, 16, pal.text_muted, 500, "center");
                } else {
                    const AppItem& app = state_.apps[entry.index];
                    fb.text(app.native_app ? "NATIVE APP" : "APP", x + 22, y + 18, 160, 15,
                            pal.text_muted, 700, "left");
                    fb.rect(x + (w - 78) / 2, y + 66, 78, 78, app.brand_color, 20);
                    fb.text(app_monogram(app.name), x + (w - 78) / 2, y + 83, 78, 34,
                            0xffffffffu, 700, "center");
                    fb.text(clip_utf8(app.name, 16), x + 16, y + 166, w - 32, 24,
                            pal.text_primary, foc ? 700 : 600, "center");
                    fb.text(clip_utf8(app.id, 18), x + 16, y + 202, w - 32, 16,
                            pal.text_muted, 500, "center");
                }
            }
            if (shelf_nav_.offset > 0) {
                fb.text("<", 48, 580, 32, 38, pal.accent, 700, "center");
            }
            if (end < count) {
                fb.text(">", 1840, 580, 32, 38, pal.accent, 700, "center");
            }
        }

        // Band 1: Clean Palette Toggle + Stock Settings + Switch Launcher bar.
        const std::string act_labels[3] = {
            std::string("Palette: ") + pal.label,
            "Stock Settings",
            "Switch Launcher"
        };
        const std::string act_subs[3] = {
            "Light / Dark / OLED",
            "Vendor TV menu",
            "Next: " + state_.next_launcher_id()
        };
        for (int i = 0; i < 3; ++i) {
            int x = 384 + i * (360 + 36);
            int y = 796;
            int w = 360;
            int h = 104;
            bool foc = (band_ == kBandActions && action_idx_ == i);
            fb.bordered_rect(x, y, w, h,
                             foc ? pal.focus_border : pal.card_border,
                             foc ? pal.card_focus_bg : pal.card_bg,
                             foc ? 3 : 1, 22);
            if (foc) {
                fb.rect(x + 48, y + h - 6, w - 96, 4, pal.accent, 2);
            }
            fb.text(act_labels[i], x + 16, y + 22, w - 32, 24,
                    pal.text_primary, foc ? 700 : 600, "center");
            fb.text(act_subs[i], x + 16, y + 58, w - 32, 17,
                    foc ? pal.accent : pal.text_muted, 500, "center");
        }

        // Quiet footer.
        fb.rect(96, 972, 1728, 56, pal.footer_bg, 16);
        fb.text("LEFT/RIGHT Curated Shelf   |   DOWN Palette & Shortcuts   |   OK Select   |   BACK Default UI",
                124, 988, 1260, 20, pal.text_muted, 500, "left");
        fb.text(clip_utf8(status_line_, 32), 1404, 988, 392, 20, pal.accent, 600, "right");

        pipe_.emit_frame(fb);
    }

    SessionState state_;
    PipeClient pipe_;
    FmtvBand band_;
    int action_idx_;
    FmtvPaletteId palette_;
    std::vector<ShelfEntry> shelf_;
    RowNav shelf_nav_;
    std::string status_line_;
};

}  // namespace

int main() {
    FmtvLauncher launcher;
    return run_pipe_loop(launcher);
}
