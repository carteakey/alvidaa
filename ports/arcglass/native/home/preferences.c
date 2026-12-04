#include "preferences.h"

#include <stdio.h>
#include <string.h>

static const char *const favorite_names[AG_HOME_PREFERENCES_FAVORITES] = {
    "stremio", "nuvio", "youtube", "appletv", "netflix", "spotify"
};

static bool reject(char *error, size_t size, const char *message) {
    if (error && size) {
        size_t length = strlen(message);
        if (length >= size) length = size - 1;
        memcpy(error, message, length);
        error[length] = 0;
    }
    return false;
}

const char *ag_home_favorite_id_name(unsigned id) {
    return id < AG_HOME_PREFERENCES_FAVORITES ? favorite_names[id] : NULL;
}

static bool wallpaper_valid(const char id[AG_HOME_PREFERENCES_WALLPAPER_BYTES]) {
    size_t length = 0;
    while (length < AG_HOME_PREFERENCES_WALLPAPER_BYTES && id[length]) {
        char c = id[length];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) return false;
        length++;
    }
    return length > 0 && length < AG_HOME_PREFERENCES_WALLPAPER_BYTES;
}

bool ag_home_preferences_valid(const ag_home_preferences *preferences) {
    if (!preferences || !wallpaper_valid(preferences->wallpaper_id)) return false;
    unsigned seen = 0;
    for (unsigned i = 0; i < AG_HOME_PREFERENCES_FAVORITES; i++) {
        unsigned id = preferences->favorite_order[i];
        if (id >= AG_HOME_PREFERENCES_FAVORITES || (seen & (1u << id))) return false;
        seen |= 1u << id;
    }
    return seen == (1u << AG_HOME_PREFERENCES_FAVORITES) - 1;
}

bool ag_home_preferences_defaults(ag_home_preferences *out) {
    if (!out) return false;
    ag_home_preferences next = {0};
    for (unsigned i = 0; i < AG_HOME_PREFERENCES_FAVORITES; i++) next.favorite_order[i] = (uint8_t)i;
    memcpy(next.wallpaper_id, "cappadocia", sizeof("cappadocia"));
    *out = next;
    return true;
}

static bool space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

bool ag_home_preferences_parse(const char *data, size_t bytes,
    ag_home_preferences *out, char *error, size_t error_size) {
    if (!data || !out || !bytes || bytes > AG_HOME_PREFERENCES_BYTES)
        return reject(error, error_size, "Invalid preferences input size");
    for (size_t i = 0; i < bytes; i++) {
        unsigned char c = (unsigned char)data[i];
        if (c > 126 || (c < 32 && c != '\n' && c != '\r' && c != '\t'))
            return reject(error, error_size, "Preferences require printable ASCII");
    }
    ag_home_preferences next = {0};
    bool header = false, dock = false, wallpaper = false;
    size_t position = 0, lines = 0;
    while (position < bytes) {
        size_t start = position;
        while (position < bytes && data[position] != '\n') position++;
        size_t length = position - start;
        if (position < bytes) position++;
        if (++lines > 32 || length > 255)
            return reject(error, error_size, "Preferences line size/count exceeded");
        char line[256];
        memcpy(line, data + start, length); line[length] = 0;
        char *comment = strchr(line, '#'); if (comment) *comment = 0;
        char *tokens[7], *cursor = line;
        size_t count = 0;
        while (*cursor) {
            while (space(*cursor)) cursor++;
            if (!*cursor) break;
            if (count == 7) return reject(error, error_size, "Preferences token count exceeded");
            tokens[count++] = cursor;
            while (*cursor && !space(*cursor)) cursor++;
            if (*cursor) *cursor++ = 0;
        }
        if (!count) continue;
        if (!strcmp(tokens[0], "arcglass-preferences")) {
            if (header || count != 2 || strcmp(tokens[1], "1"))
                return reject(error, error_size, "Unsupported/duplicate preferences header");
            header = true;
        } else if (!header) {
            return reject(error, error_size, "Preferences header must be first");
        } else if (!strcmp(tokens[0], "dock")) {
            if (dock || count != 7) return reject(error, error_size, "Invalid/duplicate dock order");
            unsigned seen = 0;
            for (unsigned i = 0; i < AG_HOME_PREFERENCES_FAVORITES; i++) {
                unsigned id = 0;
                while (id < AG_HOME_PREFERENCES_FAVORITES && strcmp(tokens[i + 1], favorite_names[id])) id++;
                if (id == AG_HOME_PREFERENCES_FAVORITES || (seen & (1u << id)))
                    return reject(error, error_size, "Unknown/duplicate favorite ID");
                next.favorite_order[i] = (uint8_t)id; seen |= 1u << id;
            }
            dock = true;
        } else if (!strcmp(tokens[0], "wallpaper")) {
            if (wallpaper || count != 2 || strlen(tokens[1]) >= AG_HOME_PREFERENCES_WALLPAPER_BYTES)
                return reject(error, error_size, "Invalid/duplicate wallpaper ID");
            memcpy(next.wallpaper_id, tokens[1], strlen(tokens[1]) + 1);
            if (!wallpaper_valid(next.wallpaper_id)) return reject(error, error_size, "Invalid wallpaper ID");
            wallpaper = true;
        } else {
            return reject(error, error_size, "Unknown preferences record");
        }
    }
    if (!header || !dock || !wallpaper || !ag_home_preferences_valid(&next))
        return reject(error, error_size, "Missing/invalid preferences fields");
    *out = next;
    if (error && error_size) error[0] = 0;
    return true;
}

bool ag_home_preferences_format(const ag_home_preferences *preferences,
    char *out, size_t capacity, size_t *written, char *error, size_t error_size) {
    if (written) *written = 0;
    if (!written || !out || !ag_home_preferences_valid(preferences))
        return reject(error, error_size, "Invalid preferences/output");
    char next[AG_HOME_PREFERENCES_BYTES + 1u];
    int count = snprintf(next, sizeof(next),
        "arcglass-preferences 1\ndock %s %s %s %s %s %s\nwallpaper %s\n",
        favorite_names[preferences->favorite_order[0]], favorite_names[preferences->favorite_order[1]],
        favorite_names[preferences->favorite_order[2]], favorite_names[preferences->favorite_order[3]],
        favorite_names[preferences->favorite_order[4]], favorite_names[preferences->favorite_order[5]],
        preferences->wallpaper_id);
    if (count < 0 || (size_t)count >= sizeof(next) || (size_t)count >= capacity)
        return reject(error, error_size, "Preferences output capacity exceeded");
    memcpy(out, next, (size_t)count + 1);
    *written = (size_t)count;
    if (error && error_size) error[0] = 0;
    return true;
}
