#include "input.h"
#include "native-key-symbols.h"

#include <limits.h>

#define INPUT_MARKER UINT64_C(0x415243494e505431)

static void clear_effect(ag_home_input_effect *effect) {
    if (effect) *effect = (ag_home_input_effect){0};
}

static bool valid(const ag_home_input *input, uint64_t now) {
    if (!input || input->marker != INPUT_MARKER || now > INT64_MAX ||
        now < input->last_ms || input->active > 1 || input->ok_pressed > 1 ||
        input->ok_consumed > 1 || (input->active && !input->epoch)) return false;
    if (input->ok_pressed && (!input->active || !input->pressed_revision ||
        input->pressed_ms > input->last_ms ||
        input->pressed_area < AG_HOME_AREA_TOP ||
        input->pressed_area > AG_HOME_AREA_GRID ||
        (input->pressed_area==AG_HOME_AREA_DOCK&&!input->pressed_dock_revision) ||
        input->pressed_index >= (input->pressed_area == AG_HOME_AREA_TOP ? 2u :
            input->pressed_area == AG_HOME_AREA_DOCK ? AG_HOME_FAVORITES :
            AG_HOME_APPS))) return false;
    return true;
}

static bool scene_valid(const ag_home_scene *scene, uint64_t now) {
    float scroll, frost;
    return ag_home_scene_sample(scene, now, &scroll, &frost);
}

static void clear_press(ag_home_input *input) {
    input->ok_pressed = input->ok_consumed = 0;
    input->pressed_ms = input->pressed_revision = input->pressed_dock_revision = 0;
    input->pressed_area = AG_HOME_AREA_TOP;
    input->pressed_index = 0;
}

static bool same_target(const ag_home_input *input, const ag_home_scene *scene) {
    return input->pressed_revision == scene->revision &&
        input->pressed_area == scene->area && input->pressed_index == scene->index &&
        (scene->area!=AG_HOME_AREA_DOCK||input->pressed_dock_revision==scene->dock_revision);
}

/* Uses processing time, never the native correlation word. */
static void advance_hold(ag_home_input *input, const ag_home_scene *scene,
                         uint64_t now, ag_home_input_effect *effect) {
    if (!input->ok_pressed || input->ok_consumed) return;
    if (!same_target(input, scene)) {
        input->ok_consumed = 1;
        return;
    }
    if (input->pressed_area == AG_HOME_AREA_DOCK && !scene->reordering &&
        now - input->pressed_ms >= AG_HOME_OK_HOLD_MS) {
        input->ok_consumed = 1;
        effect->hold_favorite = true;
        effect->favorite_index = input->pressed_index;
    }
}

bool ag_home_input_init(ag_home_input *input, uint64_t now) {
    if (!input || now > INT64_MAX) return false;
    ag_home_input next = {0};
    next.marker = INPUT_MARKER;
    next.last_ms = now;
    *input = next;
    return true;
}

bool ag_home_input_scope(ag_home_input *input, uint64_t epoch, bool active,
                         uint64_t now) {
    if (!valid(input, now) || !epoch || epoch < input->epoch ||
        (active && epoch == input->epoch)) return false;
    ag_home_input next = *input;
    clear_press(&next);
    next.epoch = epoch;
    next.active = active ? 1 : 0;
    next.last_ms = now;
    *input = next;
    return true;
}

static ag_home_input_status check_scope(const ag_home_input *input,
    const ag_home_scene *scene, uint64_t epoch, uint64_t now,
    ag_home_input_effect *effect) {
    if (!effect || !valid(input, now)) return AG_HOME_INPUT_INVALID;
    if (!input->active || epoch != input->epoch) return AG_HOME_INPUT_INACTIVE;
    if (!scene_valid(scene, now)) return AG_HOME_INPUT_INVALID;
    return AG_HOME_INPUT_UPDATED;
}

ag_home_input_status ag_home_input_tick(ag_home_input *input,
    const ag_home_scene *scene, uint64_t epoch, uint64_t now,
    ag_home_input_effect *effect) {
    clear_effect(effect);
    ag_home_input_status status = check_scope(input, scene, epoch, now, effect);
    if (status != AG_HOME_INPUT_UPDATED) return status;
    ag_home_input next = *input;
    advance_hold(&next, scene, now, effect);
    next.last_ms = now;
    *input = next;
    return effect->hold_favorite ? AG_HOME_INPUT_UPDATED : AG_HOME_INPUT_IGNORED;
}

static bool word(int64_t value) { return value >= 0 && value <= UINT32_MAX; }

static ag_home_scene_key scene_key(ag_native_key_semantic key) {
    switch (key) {
    case AG_NATIVE_KEY_LEFT: return AG_HOME_KEY_LEFT;
    case AG_NATIVE_KEY_RIGHT: return AG_HOME_KEY_RIGHT;
    case AG_NATIVE_KEY_UP: return AG_HOME_KEY_UP;
    case AG_NATIVE_KEY_DOWN: return AG_HOME_KEY_DOWN;
    case AG_NATIVE_KEY_BACK: return AG_HOME_KEY_BACK;
    default: return AG_HOME_KEY_OK; /* Unreachable: caller excludes OK/UNKNOWN. */
    }
}

ag_home_input_status ag_home_input_native(ag_home_input *input,
    ag_home_scene *scene, uint64_t epoch, int64_t symbol, int64_t type,
    int64_t flags, uint64_t now, ag_home_input_effect *effect) {
    clear_effect(effect);
    ag_home_input_status status = check_scope(input, scene, epoch, now, effect);
    if (status != AG_HOME_INPUT_UPDATED) return status;
    if (!word(symbol) || !word(type) || !word(flags)) return AG_HOME_INPUT_INVALID;
    ag_native_key_semantic key = ag_native_key_symbol_decode(symbol);
    ag_native_key_phase phase = ag_native_key_phase_decode(type, flags);
    ag_home_input next = *input;
    ag_home_scene next_scene = *scene;

    if (next.ok_pressed && !same_target(&next, scene)) next.ok_consumed = 1;
    if (key != AG_NATIVE_KEY_OK && phase != AG_NATIVE_PHASE_UP &&
        phase != AG_NATIVE_PHASE_UNKNOWN && next.ok_pressed)
        next.ok_consumed = 1;

    /* A release arriving after the deadline must not activate an app merely
     * because the caller's animation scheduler has not ticked yet. */
    advance_hold(&next, scene, now, effect);
    bool changed = effect->hold_favorite;
    if (key != AG_NATIVE_KEY_UNKNOWN && phase != AG_NATIVE_PHASE_UNKNOWN) {
        if (key == AG_NATIVE_KEY_OK) {
            if (phase == AG_NATIVE_PHASE_DOWN && !next.ok_pressed) {
                next.ok_pressed = 1;
                next.ok_consumed = 0;
                next.pressed_ms = now;
                next.pressed_revision = scene->revision;
                next.pressed_dock_revision = scene->area==AG_HOME_AREA_DOCK?scene->dock_revision:0;
                next.pressed_area = scene->area;
                next.pressed_index = scene->index;
                changed = true;
            } else if (phase == AG_NATIVE_PHASE_UP && next.ok_pressed) {
                if (!next.ok_consumed && same_target(&next, scene)) {
                    if (!ag_home_scene_input(&next_scene, AG_HOME_KEY_OK, now,
                                             &effect->activation)) {
                        clear_effect(effect);
                        return AG_HOME_INPUT_INVALID;
                    }
                    changed = true;
                }
                clear_press(&next);
            }
        } else if (phase == AG_NATIVE_PHASE_DOWN || phase == AG_NATIVE_PHASE_REPEAT) {
            if (!ag_home_scene_input(&next_scene, scene_key(key), now,
                                     &effect->activation)) {
                clear_effect(effect);
                return AG_HOME_INPUT_INVALID;
            }
            changed = true;
        }
    }
    next.last_ms = now;
    *input = next;
    *scene = next_scene;
    return changed ? AG_HOME_INPUT_UPDATED : AG_HOME_INPUT_IGNORED;
}
