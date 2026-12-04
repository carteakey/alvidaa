#include "replay-script.h"

#include <string.h>

static bool fail(char *error, size_t size, const char *message) {
    if (error && size) {
        size_t n = strlen(message);
        if (n >= size) n = size - 1;
        memcpy(error, message, n);
        error[n] = 0;
    }
    return false;
}

static bool number(const char *text, uint64_t limit, bool hex, uint64_t *out) {
    unsigned base = 10;
    if (hex && text[0] == '0' && text[1] == 'x') { text += 2; base = 16; }
    if (!*text) return false;
    uint64_t value = 0;
    for (; *text; text++) {
        unsigned digit;
        if (*text >= '0' && *text <= '9') digit = (unsigned)(*text - '0');
        else if (base == 16 && *text >= 'a' && *text <= 'f') digit = (unsigned)(*text - 'a') + 10;
        else if (base == 16 && *text >= 'A' && *text <= 'F') digit = (unsigned)(*text - 'A') + 10;
        else return false;
        if (digit >= base || value > (limit - digit) / base) return false;
        value = value * base + digit;
    }
    *out = value;
    return true;
}

static bool epoch(const char *text, uint64_t *out) {
    return number(text, UINT64_MAX, false, out) && *out != 0;
}

static bool word(const char *text, uint32_t *out) {
    uint64_t value;
    if (!number(text, UINT32_MAX, true, &value)) return false;
    *out = (uint32_t)value;
    return true;
}

static bool space(char character) { return character == ' ' || character == '\t' || character == '\r'; }

static bool frame_name(const char *name) {
    size_t n = strlen(name);
    if (n < 12 || n > 127 || strncmp(name, "frame-", 6) || strcmp(name + n - 5, ".rgba"))
        return false;
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
    }
    return true;
}

/* The host preview commonly runs on a case-insensitive Mac filesystem. Reject
 * aliases before rendering, independent of the eventual output filesystem. */
static bool same_frame(const char *a, const char *b) {
    while (*a && *b) {
        char first = *a++, second = *b++;
        if (first >= 'A' && first <= 'Z') first = (char)(first - 'A' + 'a');
        if (second >= 'A' && second <= 'Z') second = (char)(second - 'A' + 'a');
        if (first != second) return false;
    }
    return *a == *b;
}

static bool clock_value(const char *text, int *hour, int *minute) {
    if (strlen(text) != 5 || text[2] != ':' ||
        text[0] < '0' || text[0] > '9' || text[1] < '0' || text[1] > '9' ||
        text[3] < '0' || text[3] > '9' || text[4] < '0' || text[4] > '9') return false;
    *hour = (text[0] - '0') * 10 + text[1] - '0';
    *minute = (text[3] - '0') * 10 + text[4] - '0';
    return *hour < 24 && *minute < 60;
}

bool ag_home_replay_parse(const char *data, size_t bytes, uint64_t final_ms,
    ag_home_replay_script *out, char *error, size_t error_size) {
    if (!data || !out || bytes > AG_HOME_REPLAY_MAX_BYTES || final_ms > AG_HOME_REPLAY_MAX_MS)
        return fail(error, error_size, "Invalid replay input or duration");
    for (size_t i = 0; i < bytes; i++) {
        unsigned char c = (unsigned char)data[i];
        if (c > 126 || (c < 32 && c != '\n' && c != '\r' && c != '\t'))
            return fail(error, error_size, "Replay requires printable ASCII or whitespace");
    }
    ag_home_replay_script next = {0};
    size_t position = 0, lines = 0;
    uint64_t previous = 0;
    while (position < bytes) {
        size_t start = position;
        while (position < bytes && data[position] != '\n') position++;
        size_t length = position - start;
        if (position < bytes) position++;
        if (++lines > 512 || length >= 512)
            return fail(error, error_size, "Replay line size or count exceeded");
        char line[512];
        memcpy(line, data + start, length); line[length] = 0;
        char *comment = strchr(line, '#'); if (comment) *comment = 0;
        char *tokens[6], *p = line;
        size_t count = 0;
        while (*p) {
            while (space(*p)) p++;
            if (!*p) break;
            if (count == 6) return fail(error, error_size, "Too many replay arguments");
            tokens[count++] = p;
            while (*p && !space(*p)) p++;
            if (*p) *p++ = 0;
        }
        if (!count) continue;
        if (next.count == AG_HOME_REPLAY_MAX_EVENTS || count < 2)
            return fail(error, error_size, "Replay event count or command invalid");
        ag_home_replay_event event = {0};
        if (!number(tokens[0], AG_HOME_REPLAY_MAX_MS, false, &event.ms) ||
            event.ms < previous || event.ms > final_ms)
            return fail(error, error_size, "Replay timestamp is invalid or unordered");
        if (!strcmp(tokens[1], "MOCK_SCOPE")) {
            if (count != 4 || !epoch(tokens[2], &event.epoch) ||
                (strcmp(tokens[3], "active") && strcmp(tokens[3], "inactive")))
                return fail(error, error_size, "Invalid mocked scope event");
            event.kind = AG_HOME_REPLAY_SCOPE;
            event.active = !strcmp(tokens[3], "active");
        } else if (!strcmp(tokens[1], "NATIVE")) {
            if (count != 6 || !epoch(tokens[2], &event.epoch) ||
                !word(tokens[3], &event.symbol) || !word(tokens[4], &event.type) ||
                !word(tokens[5], &event.flags))
                return fail(error, error_size, "Invalid native key fields");
            event.kind = AG_HOME_REPLAY_NATIVE;
        } else if (!strcmp(tokens[1], "TICK")) {
            if (count != 3 || !epoch(tokens[2], &event.epoch))
                return fail(error, error_size, "Invalid replay tick");
            event.kind = AG_HOME_REPLAY_TICK;
        } else if (!strcmp(tokens[1], "FRAME")) {
            if (count != 3 || next.frames == AG_HOME_REPLAY_MAX_FRAMES || !frame_name(tokens[2]))
                return fail(error, error_size, "Invalid replay frame name or count");
            for (size_t i = 0; i < next.count; i++)
                if (next.events[i].kind == AG_HOME_REPLAY_FRAME && same_frame(next.events[i].frame, tokens[2]))
                    return fail(error, error_size, "Duplicate replay frame output");
            event.kind = AG_HOME_REPLAY_FRAME;
            memcpy(event.frame, tokens[2], strlen(tokens[2]) + 1);
            next.frames++;
        } else if (!strcmp(tokens[1], "CLOCK")) {
            if (count != 3 || !clock_value(tokens[2], &event.hour, &event.minute))
                return fail(error, error_size, "Invalid replay clock");
            event.kind = AG_HOME_REPLAY_CLOCK;
        } else return fail(error, error_size, "Unknown replay command or mixed key domain");
        previous = event.ms;
        next.events[next.count++] = event;
    }
    *out = next;
    if (error && error_size) error[0] = 0;
    return true;
}
