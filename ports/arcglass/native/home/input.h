#ifndef ARCGLASS_HOME_INPUT_H
#define ARCGLASS_HOME_INPUT_H

#include "scene.h"

/* Local presentation only. A scope is a caller-supplied activation generation,
 * not proof of native focus, enrollment, transport identity or key ownership.
 * A future validated provider must establish those separately. This module
 * performs no I/O, key acknowledgment, app launch or native focus operation.
 */
#define AG_HOME_OK_HOLD_MS UINT64_C(600)

typedef struct {
    ag_home_scene_intent activation;
    bool hold_favorite;
    unsigned favorite_index;
} ag_home_input_effect;

typedef enum {
    AG_HOME_INPUT_INVALID = -1,
    AG_HOME_INPUT_INACTIVE = 0,
    AG_HOME_INPUT_IGNORED = 1,
    AG_HOME_INPUT_UPDATED = 2
} ag_home_input_status;

/* Allocation-free state owned by one event-loop thread. Callers may inspect but
 * must not mutate its fields or call into the same instance concurrently. */
typedef struct {
    uint64_t marker, epoch, last_ms, pressed_ms, pressed_revision, pressed_dock_revision;
    ag_home_area pressed_area;
    unsigned pressed_index;
    uint8_t active, ok_pressed, ok_consumed;
} ag_home_input;

bool ag_home_input_init(ag_home_input *input, uint64_t now_ms);
/* Every activation requires a strictly newer nonzero epoch. Deactivation may
 * use the current epoch and always cancels pending press/hold state. A late
 * deactivation with an older epoch cannot revoke a newer presentation scope.
 */
bool ag_home_input_scope(ag_home_input *input, uint64_t epoch, bool active,
                         uint64_t now_ms);

/* Fields are the copied native symbol/type/flags, never evdev or SDK codes.
 * now_ms is the caller's processing time on the scene's monotonic timebase;
 * the raw RPC correlation word is NOT a clock for this API.
 * Arrows/BACK apply on down/repeat. OK requires a fresh down and matching up.
 * Dock holds emit one intent; editing/persisting dock order belongs to the
 * caller. Hold consumption prevents an app activation on release. While the
 * scene is editing, a fresh OK completes on release without another hold.
 * The target fingerprint includes dock order/edit generations, so replacing
 * artwork or cancelling/reentering edit cannot retarget a pending release.
 * INVALID and INACTIVE leave both states unchanged; every call clears effect.
 * Status is presentation processing only and MUST NOT become a native ACK.
 */
ag_home_input_status ag_home_input_native(ag_home_input *input,
    ag_home_scene *scene, uint64_t epoch, int64_t symbol, int64_t type,
    int64_t flags, uint64_t now_ms, ag_home_input_effect *effect);

/* Call from the local scheduler so holding OK works without repeat events.
 * Selection/revision changes cancel the pending activation. No wall clock,
 * allocation, rendering or timer registration occurs inside this function.
 */
ag_home_input_status ag_home_input_tick(ag_home_input *input,
    const ag_home_scene *scene, uint64_t epoch, uint64_t now_ms,
    ag_home_input_effect *effect);

#endif
