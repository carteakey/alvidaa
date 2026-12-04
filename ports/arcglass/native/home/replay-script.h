#ifndef ARCGLASS_HOME_REPLAY_SCRIPT_H
#define ARCGLASS_HOME_REPLAY_SCRIPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AG_HOME_REPLAY_MAX_EVENTS 256u
#define AG_HOME_REPLAY_MAX_FRAMES 16u
#define AG_HOME_REPLAY_MAX_BYTES 65536u
#define AG_HOME_REPLAY_MAX_MS UINT64_C(60000)

typedef enum {
    AG_HOME_REPLAY_SCOPE,
    AG_HOME_REPLAY_NATIVE,
    AG_HOME_REPLAY_TICK,
    AG_HOME_REPLAY_FRAME,
    AG_HOME_REPLAY_CLOCK
} ag_home_replay_event_kind;

typedef struct {
    uint64_t ms;
    ag_home_replay_event_kind kind;
    uint64_t epoch;
    bool active;
    uint32_t symbol, type, flags;
    char frame[128];
    int hour, minute;
} ag_home_replay_event;

typedef struct {
    ag_home_replay_event events[AG_HOME_REPLAY_MAX_EVENTS];
    size_t count, frames;
} ag_home_replay_script;

/* Pure, allocation-free parser for explicitly mocked native replay. No file,
 * GPU, provider or platform access. MOCK_SCOPE is a local test instruction,
 * never evidence of actual focus/ownership. Scope ordering is checked by the
 * replay executor; syntactically valid stale epochs are intentionally retained.
 * Lines are `ms MOCK_SCOPE epoch active|inactive`, `ms NATIVE epoch symbol
 * type flags`, `ms TICK epoch`, `ms FRAME frame-name.rgba` or `ms CLOCK HH:MM`.
 * Epoch/time are decimal; native words may also use lowercase 0x hex prefixes.
 * Semantic key commands are excluded. At most512 lines, each shorter than512
 * characters, are accepted; blank lines and # comments are allowed.
 * Frame output names must be unique under ASCII case-insensitive comparison.
 * Output is unchanged on failure. A supplied nonempty error buffer is always
 * terminated; on success it is empty. Data/output/error storage must not alias.
 */
bool ag_home_replay_parse(const char *data, size_t bytes, uint64_t final_ms,
    ag_home_replay_script *out, char *error, size_t error_size);

#endif
