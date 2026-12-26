// SPDX-License-Identifier: MIT
// Shared tiny C++11 fmtv-pipe Launcher SDK header for standalone Lane 4
// executable launchers.
//
// Zero external dependencies beyond C++11 standard library and vendored
// alvidaa/vendor/picojson.h. Reads newline-delimited JSON messages from stdin
// (init, state, key, event, shutdown) and emits validated FMTV2 scene frames
// and TV runtime action requests on stdout.

#pragma once

#include "../alvidaa/vendor/picojson.h"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <string>
#include <vector>

namespace alvidaa {
namespace pipe_sdk {

static const int kScreenWidth = 1920;
static const int kScreenHeight = 1080;
static const size_t kMaxFrameCommands = 1024;
static const size_t kMaxTextBytes = 250;

// Signal flag for clean termination on SIGTERM / SIGINT.
inline volatile sig_atomic_t& stop_flag() {
    static volatile sig_atomic_t flag = 0;
    return flag;
}

inline void handle_termination_signal(int) {
    stop_flag() = 1;
}

inline void install_signal_handlers() {
    std::signal(SIGTERM, handle_termination_signal);
    std::signal(SIGINT, handle_termination_signal);
    std::signal(SIGPIPE, SIG_IGN);
}

// Clip a UTF-8 string to at most max_chars Unicode codepoints without
// splitting multi-byte sequences, strips control characters, and enforces the
// fmtv-pipe 256-byte text payload ceiling.
inline std::string clip_utf8(const std::string& input,
                             size_t max_chars,
                             bool append_ellipsis = true) {
    std::string clean;
    clean.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(input[i]);
        if (c == '\n' || c == '\r' || c == '\t') {
            clean.push_back(' ');
        } else if (c >= 0x20u && c != 0x7fu) {
            clean.push_back(static_cast<char>(c));
        }
    }

    size_t pos = 0;
    size_t chars = 0;
    const size_t max_bytes = append_ellipsis ? (kMaxTextBytes - 3) : kMaxTextBytes;
    while (pos < clean.size() && chars < max_chars) {
        unsigned char b = static_cast<unsigned char>(clean[pos]);
        size_t step = 1;
        if (b < 0x80u) step = 1;
        else if ((b & 0xe0u) == 0xc0u) step = 2;
        else if ((b & 0xf0u) == 0xe0u) step = 3;
        else if ((b & 0xf8u) == 0xf0u) step = 4;
        if (pos + step > clean.size()) break;
        if (pos + step > max_bytes) break;
        pos += step;
        ++chars;
    }

    if (pos < clean.size()) {
        std::string out = clean.substr(0, pos);
        if (append_ellipsis) out += "...";
        return out;
    }
    return clean;
}

// Extract a 1-2 character uppercase ASCII monogram initial for iconless app cards.
inline std::string app_monogram(const std::string& label) {
    std::string out;
    bool take_next = true;
    for (size_t i = 0; i < label.size() && out.size() < 2; ++i) {
        unsigned char c = static_cast<unsigned char>(label[i]);
        if (std::isalnum(c)) {
            if (take_next) {
                out.push_back(static_cast<char>(std::toupper(c)));
                take_next = false;
            }
        } else if (c == ' ' || c == '-' || c == '_') {
            take_next = true;
        }
    }
    if (out.empty()) return "?";
    return out;
}

// Format 0xAARRGGBB into "#aarrggbb" accepted by fmtv_pipe_host::parse_argb_color.
inline std::string format_argb(uint32_t argb) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%08x", static_cast<unsigned int>(argb));
    return std::string(buf);
}

inline uint32_t with_alpha(uint32_t argb, uint8_t alpha) {
    return (argb & 0x00ffffffu) | (static_cast<uint32_t>(alpha) << 24);
}

// Deterministic tasteful brand color for apps that don't supply one.
inline uint32_t brand_color_for(const std::string& id, const std::string& name) {
    std::string low;
    low.reserve(name.size() + id.size() + 1);
    for (size_t i = 0; i < name.size(); ++i)
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(name[i]))));
    low.push_back(' ');
    for (size_t i = 0; i < id.size(); ++i)
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(id[i]))));

    if (low.find("netflix") != std::string::npos) return 0xffe50914u;
    if (low.find("youtube") != std::string::npos) return 0xffff0000u;
    if (low.find("prime") != std::string::npos) return 0xff00a8e1u;
    if (low.find("disney") != std::string::npos) return 0xff113ccfu;
    if (low.find("plex") != std::string::npos) return 0xffe5a00du;
    if (low.find("jellyfin") != std::string::npos) return 0xff8b5cf6u;
    if (low.find("spotify") != std::string::npos) return 0xff1db954u;
    if (low.find("kodi") != std::string::npos) return 0xff17b2e7u;
    if (low.find("twitch") != std::string::npos) return 0xff9146ffu;
    if (low.find("moonlight") != std::string::npos) return 0xff38bdf8u;
    if (low.find("doom") != std::string::npos) return 0xffdc2626u;
    if (low.find("homebrew") != std::string::npos) return 0xff0ea5e9u;
    if (low.find("hulu") != std::string::npos) return 0xff1ce783u;
    if (low.find("apple") != std::string::npos) return 0xff334155u;

    static const uint32_t kPalette[] = {
        0xff2563ebu, 0xff0891b2u, 0xff059669u, 0xffd97706u,
        0xff7c3aedu, 0xffdb2777u, 0xff4f46e5u, 0xff0d9488u,
    };
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < id.size(); ++i) {
        hash ^= static_cast<unsigned char>(id[i]);
        hash *= 16777619u;
    }
    return kPalette[hash % (sizeof(kPalette) / sizeof(kPalette[0]))];
}

// Parse optional "#RRGGBB" / "#AARRGGBB" / numeric color from JSON.
inline bool parse_color_value(const picojson::value& v, uint32_t& out) {
    if (v.is<double>()) {
        double d = v.get<double>();
        if (d < 0.0 || d > 4294967295.0) return false;
        out = static_cast<uint32_t>(d);
        return true;
    }
    if (!v.is<std::string>()) return false;
    std::string s = v.get<std::string>();
    if (s.empty()) return false;
    if (s[0] == '#') s.erase(0, 1);
    else if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s.erase(0, 2);
    if (s.size() != 6 && s.size() != 8) return false;
    uint32_t val = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        uint32_t nib = 0;
        if (c >= '0' && c <= '9') nib = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') nib = static_cast<uint32_t>(10 + (c - 'a'));
        else if (c >= 'A' && c <= 'F') nib = static_cast<uint32_t>(10 + (c - 'A'));
        else return false;
        val = (val << 4) | nib;
    }
    if (s.size() == 6) val |= 0xff000000u;
    out = val;
    return true;
}

inline std::string json_str(const picojson::object& o, const char* key, const std::string& def = "") {
    picojson::object::const_iterator it = o.find(key);
    if (it != o.end() && it->second.is<std::string>()) {
        return it->second.get<std::string>();
    }
    return def;
}

inline bool json_bool(const picojson::object& o, const char* key, bool def = false) {
    picojson::object::const_iterator it = o.find(key);
    if (it != o.end() && it->second.is<bool>()) {
        return it->second.get<bool>();
    }
    return def;
}

inline int json_int(const picojson::object& o, const char* key, int def = 0) {
    picojson::object::const_iterator it = o.find(key);
    if (it != o.end() && it->second.is<double>()) {
        return static_cast<int>(it->second.get<double>());
    }
    return def;
}

// Local wall-clock formatting with optional settings overrides for deterministic tests.
inline std::string format_clock(const picojson::object& settings) {
    std::string override_str = json_str(settings, "clock_override", "");
    if (!override_str.empty()) return clip_utf8(override_str, 24, false);
    bool use_12h = json_bool(settings, "alvidaa_clock_12h", false);
    std::time_t now = std::time(nullptr);
    struct tm tm_now;
    std::memset(&tm_now, 0, sizeof(tm_now));
    localtime_r(&now, &tm_now);
    char buf[32];
    if (use_12h) {
        int h = tm_now.tm_hour % 12;
        if (h == 0) h = 12;
        std::snprintf(buf, sizeof(buf), "%d:%02d %s", h, tm_now.tm_min,
                      tm_now.tm_hour >= 12 ? "PM" : "AM");
    } else {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", tm_now.tm_hour, tm_now.tm_min);
    }
    return std::string(buf);
}

inline std::string format_date(const picojson::object& settings) {
    std::string override_str = json_str(settings, "date_override", "");
    if (!override_str.empty()) return clip_utf8(override_str, 48, false);
    std::time_t now = std::time(nullptr);
    struct tm tm_now;
    std::memset(&tm_now, 0, sizeof(tm_now));
    localtime_r(&now, &tm_now);
    char buf[64];
    if (std::strftime(buf, sizeof(buf), "%A, %B %d", &tm_now) == 0) {
        return "Today";
    }
    return std::string(buf);
}

// Parsed catalog / runtime models received from init & state messages.
struct AppItem {
    std::string id;
    std::string name;
    std::string icon_key;
    uint32_t brand_color;
    bool favorite;
    bool native_app;

    AppItem() : brand_color(0xff38bdf8u), favorite(false), native_app(false) {}
};

struct InputItem {
    std::string id;
    std::string name;
    std::string port_tag;
    std::string icon_key;
    bool connected;
    bool is_boot;

    InputItem() : connected(false), is_boot(false) {}
};

struct LauncherItem {
    std::string id;
    std::string name;
    std::string renderer;
    bool builtin;
    bool active;

    LauncherItem() : builtin(false), active(false) {}
};

struct SessionState {
    std::string launcher_id;
    int width;
    int height;
    bool suspended;
    std::string active_input_id;
    std::vector<AppItem> apps;
    std::vector<InputItem> inputs;
    std::vector<LauncherItem> launchers;
    picojson::object settings;

    SessionState()
        : width(kScreenWidth),
          height(kScreenHeight),
          suspended(false) {}

    std::string setting_string(const char* key, const std::string& def = "") const {
        return json_str(settings, key, def);
    }

    bool setting_bool(const char* key, bool def = false) const {
        return json_bool(settings, key, def);
    }

    int live_input_count() const {
        int n = 0;
        for (size_t i = 0; i < inputs.size(); ++i) {
            if (inputs[i].connected) ++n;
        }
        return n;
    }

    // Choose the next installed launcher (skipping our own id), falling back to "default".
    std::string next_launcher_id() const {
        if (launchers.empty()) return "default";
        size_t self_idx = launchers.size();
        for (size_t i = 0; i < launchers.size(); ++i) {
            if (launchers[i].id == launcher_id) {
                self_idx = i;
                break;
            }
        }
        if (self_idx < launchers.size() && launchers.size() > 1) {
            return launchers[(self_idx + 1) % launchers.size()].id;
        }
        for (size_t i = 0; i < launchers.size(); ++i) {
            if (launchers[i].id != launcher_id) return launchers[i].id;
        }
        return "default";
    }

    void apply_message(const picojson::object& msg) {
        std::string lid = json_str(msg, "launcherId", "");
        if (!lid.empty()) launcher_id = lid;
        int w = json_int(msg, "width", 0);
        int h = json_int(msg, "height", 0);
        if (w > 0) width = w;
        if (h > 0) height = h;

        const picojson::object* cat = nullptr;
        picojson::object::const_iterator cit = msg.find("catalog");
        if (cit != msg.end() && cit->second.is<picojson::object>()) {
            cat = &cit->second.get<picojson::object>();
        }

        // Apps: catalog.apps preferred, fallback to top-level apps.
        const picojson::array* apps_arr = nullptr;
        if (cat) {
            picojson::object::const_iterator ait = cat->find("apps");
            if (ait != cat->end() && ait->second.is<picojson::array>()) {
                apps_arr = &ait->second.get<picojson::array>();
            }
        }
        if (!apps_arr) {
            picojson::object::const_iterator ait = msg.find("apps");
            if (ait != msg.end() && ait->second.is<picojson::array>()) {
                apps_arr = &ait->second.get<picojson::array>();
            }
        }
        if (apps_arr) {
            apps.clear();
            for (size_t i = 0; i < apps_arr->size(); ++i) {
                if (!(*apps_arr)[i].is<picojson::object>()) continue;
                const picojson::object& ao = (*apps_arr)[i].get<picojson::object>();
                AppItem item;
                item.id = json_str(ao, "id", "");
                if (item.id.empty()) item.id = json_str(ao, "appId", "");
                if (item.id.empty()) continue;
                item.name = json_str(ao, "name", "");
                if (item.name.empty()) item.name = json_str(ao, "label", item.id);
                item.icon_key = json_str(ao, "iconKey", "");
                item.favorite = json_bool(ao, "favorite", false);
                item.native_app = (item.id.compare(0, 7, "native_") == 0) || json_bool(ao, "native", false);
                uint32_t col = 0;
                picojson::object::const_iterator bc = ao.find("brandColor");
                if (bc != ao.end() && parse_color_value(bc->second, col)) {
                    item.brand_color = col;
                } else {
                    item.brand_color = brand_color_for(item.id, item.name);
                }
                apps.push_back(item);
            }
        }

        // Inputs: top-level inputs preferred, fallback to catalog.inputs.
        const picojson::array* inputs_arr = nullptr;
        picojson::object::const_iterator iit = msg.find("inputs");
        if (iit != msg.end() && iit->second.is<picojson::array>()) {
            inputs_arr = &iit->second.get<picojson::array>();
        } else if (cat) {
            picojson::object::const_iterator ciit = cat->find("inputs");
            if (ciit != cat->end() && ciit->second.is<picojson::array>()) {
                inputs_arr = &ciit->second.get<picojson::array>();
            }
        }
        if (inputs_arr) {
            inputs.clear();
            for (size_t i = 0; i < inputs_arr->size(); ++i) {
                if (!(*inputs_arr)[i].is<picojson::object>()) continue;
                const picojson::object& io = (*inputs_arr)[i].get<picojson::object>();
                InputItem item;
                item.id = json_str(io, "id", "");
                if (item.id.empty()) item.id = json_str(io, "inputId", "");
                if (item.id.empty()) continue;
                item.name = json_str(io, "name", "");
                if (item.name.empty()) item.name = json_str(io, "label", item.id);
                item.port_tag = json_str(io, "portTag", "");
                if (item.port_tag.empty()) item.port_tag = json_str(io, "portName", "");
                item.icon_key = json_str(io, "iconKey", "");
                item.connected = json_bool(io, "connected", false);
                item.is_boot = json_bool(io, "isBoot", false);
                inputs.push_back(item);
            }
        }

        // Launchers list.
        picojson::object::const_iterator lit = msg.find("launchers");
        if (lit != msg.end() && lit->second.is<picojson::array>()) {
            const picojson::array& la = lit->second.get<picojson::array>();
            launchers.clear();
            for (size_t i = 0; i < la.size(); ++i) {
                if (!la[i].is<picojson::object>()) continue;
                const picojson::object& lo = la[i].get<picojson::object>();
                LauncherItem item;
                item.id = json_str(lo, "id", "");
                if (item.id.empty()) continue;
                item.name = json_str(lo, "name", item.id);
                item.renderer = json_str(lo, "renderer", "");
                item.builtin = json_bool(lo, "builtin", item.id == "default");
                item.active = json_bool(lo, "active", false);
                launchers.push_back(item);
            }
        }

        // Settings object.
        picojson::object::const_iterator sit = msg.find("settings");
        if (sit != msg.end() && sit->second.is<picojson::object>()) {
            settings = sit->second.get<picojson::object>();
        }
    }
};

// Horizontal windowed row navigation helper.
struct RowNav {
    int index;
    int offset;

    RowNav() : index(0), offset(0) {}

    void clamp(int count, int visible) {
        if (count <= 0) {
            index = 0;
            offset = 0;
            return;
        }
        if (index < 0) index = 0;
        if (index >= count) index = count - 1;
        if (visible < 1) visible = 1;
        if (index < offset) offset = index;
        if (index >= offset + visible) offset = index - visible + 1;
        int max_off = std::max(0, count - visible);
        if (offset > max_off) offset = max_off;
        if (offset < 0) offset = 0;
    }

    bool move_left(int count, int visible, bool wrap = false) {
        if (count <= 0) return false;
        int prev = index;
        if (index > 0) --index;
        else if (wrap) index = count - 1;
        clamp(count, visible);
        return index != prev;
    }

    bool move_right(int count, int visible, bool wrap = false) {
        if (count <= 0) return false;
        int prev = index;
        if (index + 1 < count) ++index;
        else if (wrap) index = 0;
        clamp(count, visible);
        return index != prev;
    }
};

// 2D scrollable grid navigation helper (row-major).
struct GridNav {
    int index;
    int row_offset;

    GridNav() : index(0), row_offset(0) {}

    void clamp(int count, int cols, int visible_rows) {
        if (cols < 1) cols = 1;
        if (visible_rows < 1) visible_rows = 1;
        if (count <= 0) {
            index = 0;
            row_offset = 0;
            return;
        }
        if (index < 0) index = 0;
        if (index >= count) index = count - 1;
        int cur_row = index / cols;
        int total_rows = (count + cols - 1) / cols;
        if (cur_row < row_offset) row_offset = cur_row;
        if (cur_row >= row_offset + visible_rows) row_offset = cur_row - visible_rows + 1;
        int max_off = std::max(0, total_rows - visible_rows);
        if (row_offset > max_off) row_offset = max_off;
        if (row_offset < 0) row_offset = 0;
    }

    int current_row(int cols) const {
        return cols > 0 ? (index / cols) : 0;
    }

    int current_col(int cols) const {
        return cols > 0 ? (index % cols) : 0;
    }

    int total_rows(int count, int cols) const {
        if (count <= 0 || cols <= 0) return 0;
        return (count + cols - 1) / cols;
    }

    bool move_left(int count, int cols, int visible_rows) {
        if (count <= 0 || index <= 0) return false;
        --index;
        clamp(count, cols, visible_rows);
        return true;
    }

    bool move_right(int count, int cols, int visible_rows) {
        if (count <= 0 || index + 1 >= count) return false;
        ++index;
        clamp(count, cols, visible_rows);
        return true;
    }

    // Returns false if already on row 0 (caller can move focus to a shelf above).
    bool move_up(int count, int cols, int visible_rows) {
        if (count <= 0 || cols <= 0) return false;
        if (index < cols) return false;
        index -= cols;
        clamp(count, cols, visible_rows);
        return true;
    }

    // Returns false if already on the last row (caller can move focus below).
    bool move_down(int count, int cols, int visible_rows) {
        if (count <= 0 || cols <= 0) return false;
        int cur_row = index / cols;
        int last_row = (count - 1) / cols;
        if (cur_row >= last_row) return false;
        index = std::min(count - 1, index + cols);
        clamp(count, cols, visible_rows);
        return true;
    }
};

// Builder for validated fmtv-pipe JSON scene frames.
class FrameBuilder {
public:
    void clear() { cmds_.clear(); }
    size_t size() const { return cmds_.size(); }

    void rect(int x, int y, int w, int h, uint32_t color, int radius = 0) {
        if (cmds_.size() >= kMaxFrameCommands) return;
        if (w <= 0 || h <= 0 || x >= kScreenWidth || y >= kScreenHeight || x + w <= 0 || y + h <= 0) return;
        picojson::object o;
        o["op"] = picojson::value(std::string("rect"));
        o["x"] = picojson::value(static_cast<double>(x));
        o["y"] = picojson::value(static_cast<double>(y));
        o["w"] = picojson::value(static_cast<double>(w));
        o["h"] = picojson::value(static_cast<double>(h));
        o["color"] = picojson::value(format_argb(color));
        o["r"] = picojson::value(static_cast<double>(std::max(0, radius)));
        cmds_.push_back(picojson::value(o));
    }

    void gradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom, int radius = 0) {
        if (cmds_.size() >= kMaxFrameCommands) return;
        if (w <= 0 || h <= 0 || x >= kScreenWidth || y >= kScreenHeight || x + w <= 0 || y + h <= 0) return;
        picojson::object o;
        o["op"] = picojson::value(std::string("gradient"));
        o["x"] = picojson::value(static_cast<double>(x));
        o["y"] = picojson::value(static_cast<double>(y));
        o["w"] = picojson::value(static_cast<double>(w));
        o["h"] = picojson::value(static_cast<double>(h));
        o["top"] = picojson::value(format_argb(top));
        o["bottom"] = picojson::value(format_argb(bottom));
        o["r"] = picojson::value(static_cast<double>(std::max(0, radius)));
        cmds_.push_back(picojson::value(o));
    }

    // Draw a bordered card by layering an outer border rect and inner fill rect.
    void bordered_rect(int x, int y, int w, int h, uint32_t border_color, uint32_t fill_color,
                       int border_px, int radius = 0) {
        if (border_px > 0) {
            rect(x, y, w, h, border_color, radius);
            int inner_r = std::max(0, radius - border_px);
            rect(x + border_px, y + border_px, w - 2 * border_px, h - 2 * border_px, fill_color, inner_r);
        } else {
            rect(x, y, w, h, fill_color, radius);
        }
    }

    void text(const std::string& raw,
              int x,
              int y,
              int w,
              int size_px,
              uint32_t color,
              int weight = 500,
              const char* align = "left",
              int h_override = 0) {
        if (cmds_.size() >= kMaxFrameCommands) return;
        std::string txt = clip_utf8(raw, 120, false);
        if (txt.empty()) return;
        size_px = std::max(8, std::min(200, size_px));
        weight = std::max(100, std::min(900, weight));
        int h = h_override > 0 ? h_override : (size_px * 135 + 99) / 100;
        if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > kScreenWidth || y + h > kScreenHeight) {
            return;
        }
        picojson::object o;
        o["op"] = picojson::value(std::string("text"));
        o["text"] = picojson::value(txt);
        o["x"] = picojson::value(static_cast<double>(x));
        o["y"] = picojson::value(static_cast<double>(y));
        o["w"] = picojson::value(static_cast<double>(w));
        o["h"] = picojson::value(static_cast<double>(h));
        o["size"] = picojson::value(static_cast<double>(size_px));
        o["weight"] = picojson::value(static_cast<double>(weight));
        o["color"] = picojson::value(format_argb(color));
        o["align"] = picojson::value(std::string(align ? align : "left"));
        cmds_.push_back(picojson::value(o));
    }

    void image(const std::string& key, int x, int y, int w, int h, uint32_t tint = 0) {
        if (cmds_.size() >= kMaxFrameCommands) return;
        if (key.empty() || key.size() > 80) return;
        if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > kScreenWidth || y + h > kScreenHeight) return;
        picojson::object o;
        o["op"] = picojson::value(std::string("image"));
        o["key"] = picojson::value(key);
        o["x"] = picojson::value(static_cast<double>(x));
        o["y"] = picojson::value(static_cast<double>(y));
        o["w"] = picojson::value(static_cast<double>(w));
        o["h"] = picojson::value(static_cast<double>(h));
        o["tint"] = picojson::value(static_cast<double>(tint));
        cmds_.push_back(picojson::value(o));
    }

    picojson::object build(uint32_t revision) const {
        picojson::object frame;
        frame["type"] = picojson::value(std::string("frame"));
        frame["revision"] = picojson::value(static_cast<double>(revision));
        frame["commands"] = picojson::value(cmds_);
        return frame;
    }

private:
    picojson::array cmds_;
};

// Stdout JSON emitter for fmtv-pipe launchers.
class PipeClient {
public:
    PipeClient() : revision_(0) {}

    uint32_t revision() const { return revision_; }

    void emit_json(const picojson::object& obj) {
        std::string line = picojson::value(obj).serialize();
        line.push_back('\n');
        std::fwrite(line.data(), 1, line.size(), stdout);
        std::fflush(stdout);
    }

    void emit_frame(const FrameBuilder& fb) {
        ++revision_;
        emit_json(fb.build(revision_));
    }

    void emit_action(const std::string& method, const picojson::object& params) {
        picojson::object msg;
        msg["type"] = picojson::value(std::string("action"));
        msg["method"] = picojson::value(method);
        msg["params"] = picojson::value(params);
        emit_json(msg);
    }

    void emit_app_launch(const std::string& app_id) {
        picojson::object p;
        p["appId"] = picojson::value(app_id);
        emit_action("app.launch", p);
    }

    void emit_input_switch(const std::string& input_id) {
        picojson::object p;
        p["inputId"] = picojson::value(input_id);
        emit_action("input.switch", p);
    }

    void emit_settings_set(const std::string& key, const picojson::value& val) {
        picojson::object p;
        p["key"] = picojson::value(key);
        p["value"] = val;
        emit_action("settings.set", p);
    }

    void emit_settings_open_stock() {
        emit_action("settings.open_stock", picojson::object());
    }

    void emit_launcher_select(const std::string& launcher_id) {
        picojson::object p;
        p["id"] = picojson::value(launcher_id);
        emit_action("launcher.select", p);
    }
private:
    uint32_t revision_;
};

// Main stdin/stdout loop driving any Launcher object exposing:
//   void on_init(const picojson::object& msg)
//   void on_state(const picojson::object& msg)
//   void on_key(const std::string& key, const std::string& action)
//   bool on_event(const std::string& event, const picojson::object& params)
//        (return false to exit cleanly)
template <typename LauncherT>
inline int run_pipe_loop(LauncherT& launcher) {
    install_signal_handlers();
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string line;
    while (!stop_flag() && std::getline(std::cin, line)) {
        if (!line.empty() && line[line.size() - 1] == '\r') {
            line.erase(line.size() - 1);
        }
        if (line.empty()) continue;

        picojson::value v;
        std::string perr = picojson::parse(v, line);
        if (!perr.empty() || !v.is<picojson::object>()) {
            continue;
        }
        const picojson::object& obj = v.get<picojson::object>();
        const std::string mtype = json_str(obj, "type", "");
        if (mtype == "init") {
            launcher.on_init(obj);
        } else if (mtype == "state") {
            launcher.on_state(obj);
        } else if (mtype == "key") {
            std::string key = json_str(obj, "key", "");
            std::string action = json_str(obj, "action", "tap");
            if (!key.empty()) launcher.on_key(key, action);
        } else if (mtype == "event") {
            std::string ev = json_str(obj, "event", "");
            picojson::object params;
            picojson::object::const_iterator pit = obj.find("params");
            if (pit != obj.end() && pit->second.is<picojson::object>()) {
                params = pit->second.get<picojson::object>();
            }
            if (!launcher.on_event(ev, params)) {
                return 0;
            }
        } else if (mtype == "shutdown") {
            return 0;
        }
    }
    return 0;
}

}  // namespace pipe_sdk
}  // namespace alvidaa
