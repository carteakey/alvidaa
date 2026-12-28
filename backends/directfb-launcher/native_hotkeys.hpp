// SPDX-License-Identifier: MIT
// Remote control hotkey table for VIDAA / DirectFB launcher sessions.
// Built-in defaults are explicit DirectFB hex values verified against 55A7KAU live
// remote captures (fmtv-20261202T100325Z) and /usr/local/etc/apm/application-config-eu-au.ini.
// At runtime, [appHotkey] entries from the model profile's hotkeyConfigPath INI
// (staged read-only by alvidaa-supervisor) can extend or override app bindings.
#pragma once
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace native_hotkeys {

enum class Kind : int {
    None = 0,
    Source,
    Settings,
    Picture,
    Sound,
    VolumeUp,
    VolumeDown,
    Mute,
    App,
};

struct Hotkey {
    Kind kind;
    const char* app_id;
    const char* name;
    constexpr Hotkey(Kind k = Kind::None, const char* id = nullptr, const char* label = nullptr)
        : kind(k), app_id(id), name(label) {}
};

// DirectFB DIEF_REPEAT bit observed in live 55A7KAU key holds (flags = 761 | 0x400 = 1785).
static constexpr int kRepeatFlag = 0x400;
static constexpr size_t kMaxDynamicEntries = 256;
static constexpr size_t kMaxIniBytes = 128 * 1024;

inline bool repeats(Kind kind) {
    return kind == Kind::VolumeUp || kind == Kind::VolumeDown;
}

inline bool wakes_from_source(Kind kind) {
    return kind == Kind::Source || kind == Kind::Settings ||
           kind == Kind::Picture || kind == Kind::Sound || kind == Kind::App;
}

inline const char* kind_name(Kind kind) {
    switch (kind) {
    case Kind::Source: return "source";
    case Kind::Settings: return "settings";
    case Kind::Picture: return "picture";
    case Kind::Sound: return "sound";
    case Kind::VolumeUp: return "volume-up";
    case Kind::VolumeDown: return "volume-down";
    case Kind::Mute: return "mute";
    case Kind::App: return "app";
    case Kind::None:
    default: return "none";
    }
}

inline Hotkey default_lookup(int key_symbol) {
    switch (key_symbol) {
    // Navigation, input and TV settings hotkeys.
    case 0xF068: return {Kind::Source, nullptr, "Source"};        // DIKS_SOURCE
    case 0xF012: return {Kind::Settings, nullptr, "Settings"};    // DIKS_MENU
    case 0xF0B7: return {Kind::Settings, nullptr, "Settings"};    // DIKS_SETTINGS
    case 0xF063: return {Kind::Settings, nullptr, "Settings"};    // DIKS_SETUP
    case 0xF06F: return {Kind::Picture, nullptr, "Picture"};      // DIKS_PICTURE
    case 0xF0BE: return {Kind::Sound, nullptr, "Sound"};          // DIKS_SOUND

    // Audio hotkeys (internal speakers; CEC/eARC audio is handled via CECVolKey).
    case 0xF04C: return {Kind::VolumeUp, nullptr, "Volume +"};    // DIKS_VOLUME_UP
    case 0xF04D: return {Kind::VolumeDown, nullptr, "Volume -"};  // DIKS_VOLUME_DOWN
    case 0xF04E: return {Kind::Mute, nullptr, "Mute"};            // DIKS_MUTE

    // Dedicated app hotkeys ([appHotkey] in application-config-eu-au.ini + live 55A7KAU capture).
    case 0xF081: return {Kind::App, "1", "Netflix"};
    case 0xF099: return {Kind::App, "2", "Prime Video"};
    case 0xF082: return {Kind::App, "3", "YouTube"};
    case 0xF0D9: return {Kind::App, "3", "YouTube Music"};
    case 0xF0BB: return {Kind::App, "16", "Browser"};
    case 0xF0DD: return {Kind::App, "38", "YouTube Kids"};
    case 0xFA1E: return {Kind::App, "42", "Plex"};
    case 0xF0E0: return {Kind::App, "47", "Deezer"};
    case 0xFA09: return {Kind::App, "101", "Stan"};
    case 0xF098: return {Kind::App, "164", "App Store"};
    case 0xFB14: return {Kind::App, "164", "App Store"};
    case 0xF0CD: return {Kind::App, "169", "Freeview Play"};
    case 0xF0D7: return {Kind::App, "184", "VIDAA Free"};
    case 0xF0DC: return {Kind::App, "185", "VIDAA Art"};
    case 0xF0DF: return {Kind::App, "193", "YouTube TV"};
    case 0xFA03: return {Kind::App, "216", "Tubi"};
    case 0xFA0A: return {Kind::App, "225", "ABC iview"};
    case 0xFA7E: return {Kind::App, "233", "Kidoodle"};
    case 0xFA7C: return {Kind::App, "284", "VIDAA+"};
    case 0xFA16: return {Kind::App, "291", "Kayo"};
    case 0xFA1A: return {Kind::App, "295", "Disney+"};
    case 0xFA3A: return {Kind::App, "334", "Paramount+"};
    case 0xFB0E: return {Kind::App, "351", "Apple TV+"};
    case 0xFB0A: return {Kind::App, "1456", "Binge"};
    case 0xFB38: return {Kind::App, "2372", "Crunchyroll"};
    case 0xFB2F: return {Kind::App, "2378", "Max"};
    default: return {};
    }
}

namespace detail {

struct DynamicEntry {
    int symbol;
    std::string app_id;
    std::string name;
};

inline std::vector<DynamicEntry>& dynamic_table() {
    static std::vector<DynamicEntry> table;
    return table;
}

inline std::string trim_ascii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

inline bool parse_hex_symbol(const std::string& token, int& out) {
    if (token.size() < 3 || token.size() > 10) return false;
    if (token[0] != '0' || (token[1] != 'x' && token[1] != 'X')) return false;
    uint32_t value = 0;
    for (size_t i = 2; i < token.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(token[i]);
        uint32_t digit = 0;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') digit = 10 + (c - 'A');
        else return false;
        if (value > 0x07FFFFFFu) return false;
        value = (value << 4) | digit;
    }
    if (value == 0) return false;
    out = static_cast<int>(value);
    return true;
}

inline bool is_valid_app_id(const std::string& s) {
    if (s.empty() || s.size() > 16) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
    }
    return true;
}

inline std::string sanitize_label(const std::string& raw) {
    if (raw.empty() || raw.size() > 64) return std::string();
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c < 0x20 || c > 0x7E) return std::string();
        out.push_back(c == '_' ? ' ' : static_cast<char>(c));
    }
    return trim_ascii(out);
}

}  // namespace detail

inline void clear_overrides() {
    detail::dynamic_table().clear();
}

inline size_t override_count() {
    return detail::dynamic_table().size();
}

// Parse [appHotkey] entries ("0xHEX=Name,AppId") from a VIDAA APM INI document.
// Must be called during single-threaded initialization before lookup() is used
// concurrently from APM/DirectFB callbacks. Replaces any previous overrides.
inline size_t load_apm_ini_text(const std::string& text) {
    std::vector<detail::DynamicEntry> parsed;
    bool in_app_hotkey = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? text.size() : (nl + 1);

        std::string trimmed = detail::trim_ascii(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') continue;
        if (trimmed[0] == '[') {
            size_t close = trimmed.find(']');
            if (close != std::string::npos) {
                std::string sec = detail::trim_ascii(trimmed.substr(1, close - 1));
                in_app_hotkey = (sec == "appHotkey");
            } else {
                in_app_hotkey = false;
            }
            continue;
        }
        if (!in_app_hotkey) continue;

        size_t eq = trimmed.find('=');
        if (eq == std::string::npos) continue;
        std::string lhs = detail::trim_ascii(trimmed.substr(0, eq));
        std::string rhs = detail::trim_ascii(trimmed.substr(eq + 1));
        int symbol = 0;
        if (!detail::parse_hex_symbol(lhs, symbol)) continue;

        // Never let an [appHotkey] entry shadow core system/navigation/volume keys.
        const Hotkey builtin = default_lookup(symbol);
        if (builtin.kind != Kind::None && builtin.kind != Kind::App) continue;

        size_t comma = rhs.find(',');
        if (comma == std::string::npos) continue;
        std::string raw_name = detail::trim_ascii(rhs.substr(0, comma));
        std::string rest = rhs.substr(comma + 1);
        size_t next_comma = rest.find(',');
        std::string app_id = detail::trim_ascii(next_comma == std::string::npos ? rest : rest.substr(0, next_comma));
        if (!detail::is_valid_app_id(app_id)) continue;

        std::string label = detail::sanitize_label(raw_name);
        if (label.empty()) continue;

        // Preserve curated display labels when the INI confirms the same (symbol, app_id).
        if (builtin.kind == Kind::App && builtin.app_id && builtin.name && app_id == builtin.app_id) {
            label = builtin.name;
        }

        bool updated = false;
        for (size_t i = 0; i < parsed.size(); ++i) {
            if (parsed[i].symbol == symbol) {
                parsed[i].app_id = app_id;
                parsed[i].name = label;
                updated = true;
                break;
            }
        }
        if (!updated) {
            if (parsed.size() >= kMaxDynamicEntries) continue;
            detail::DynamicEntry entry;
            entry.symbol = symbol;
            entry.app_id = app_id;
            entry.name = label;
            parsed.push_back(entry);
        }
    }
    detail::dynamic_table().swap(parsed);
    return detail::dynamic_table().size();
}

// Read and parse a staged APM hotkey INI file (bounded, O_NOFOLLOW, regular file).
// On error or missing file, leaves existing table untouched and returns 0.
inline size_t load_apm_ini_file(const char* path) {
    if (!path || !path[0]) return 0;
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return 0;
    struct stat st = {};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        static_cast<uint64_t>(st.st_size) > kMaxIniBytes) {
        close(fd);
        return 0;
    }
    std::string content;
    content.reserve(static_cast<size_t>(st.st_size));
    char buf[4096];
    while (content.size() < kMaxIniBytes) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return 0;
        }
        if (n == 0) break;
        if (content.size() + static_cast<size_t>(n) > kMaxIniBytes) {
            close(fd);
            return 0;
        }
        content.append(buf, static_cast<size_t>(n));
    }
    close(fd);
    return load_apm_ini_text(content);
}

inline Hotkey lookup(int key_symbol) {
    // DIKS_CHANNEL_UP/DOWN belong to the foreground app, even if an INI
    // entry tries to assign them to launcher shortcuts.
    if(key_symbol==0xF046||key_symbol==0xF047)return {};
    const Hotkey builtin = default_lookup(key_symbol);
    if (builtin.kind != Kind::None && builtin.kind != Kind::App) {
        return builtin;
    }
    const std::vector<detail::DynamicEntry>& table = detail::dynamic_table();
    for (size_t i = 0; i < table.size(); ++i) {
        if (table[i].symbol == key_symbol) {
            return {Kind::App, table[i].app_id.c_str(), table[i].name.c_str()};
        }
    }
    return builtin;
}

}  // namespace native_hotkeys

