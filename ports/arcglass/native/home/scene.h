#ifndef ARCGLASS_HOME_SCENE_H
#define ARCGLASS_HOME_SCENE_H

#include "renderer.h"
#include "preferences.h"

#define AG_HOME_FAVORITES 6
#define AG_HOME_APPS 11
#define AG_HOME_CLOCK_GLYPHS 11
#define AG_HOME_CARDS (AG_HOME_FAVORITES + AG_HOME_APPS)

typedef struct { int texture_index; float uv[4]; } ag_home_sprite;
typedef struct {
    ag_home_sprite sprite;
    float width, height, advance;
} ag_home_glyph;

/* The caller atomically supplies a prepared texture catalogue. Revision changes
 * require an explicit scene_rebind before new catalogue geometry can be drawn.
 * No image decoding, uploads, clock lookup or platform access occurs here. */
typedef struct {
    uint64_t revision;
    unsigned texture_count;
    ag_home_sprite wallpaper, deck_blur, grid_frost, grid_deck_blur;
    ag_home_sprite glass_tint, shelf_shadow, focus_shadow, topbar, top_focus, title;
    ag_home_sprite favorites[AG_HOME_FAVORITES], apps[AG_HOME_APPS];
    ag_home_glyph glyphs[AG_HOME_CLOCK_GLYPHS];
} ag_home_scene_assets;

typedef enum { AG_HOME_AREA_TOP, AG_HOME_AREA_DOCK, AG_HOME_AREA_GRID } ag_home_area;
typedef enum {
    AG_HOME_KEY_LEFT, AG_HOME_KEY_RIGHT, AG_HOME_KEY_UP, AG_HOME_KEY_DOWN,
    AG_HOME_KEY_OK, AG_HOME_KEY_BACK, AG_HOME_KEY_HOME
} ag_home_scene_key;
typedef enum {
    AG_HOME_INTENT_NONE, AG_HOME_INTENT_FAVORITE, AG_HOME_INTENT_APP,
    AG_HOME_INTENT_SETTINGS, AG_HOME_INTENT_WALLPAPERS, AG_HOME_INTENT_SOURCES,
    AG_HOME_INTENT_DOCK_ORDER
} ag_home_intent_kind;
typedef struct { ag_home_intent_kind kind; unsigned index; } ag_home_scene_intent;

/* Public for allocation-free embedding and read-only diagnostic reporting.
 * Callers must not mutate fields; use the functions below. Millisecond values
 * are one caller-supplied monotonic timebase in [0, INT64_MAX]. */
typedef struct {
    uint64_t marker, revision, last_ms, view_started_ms;
    ag_home_area area;
    unsigned index, last_dock;
    float scroll_from, scroll_target, frost_from, frost_target;
    float scale_from[AG_HOME_CARDS], scale_target[AG_HOME_CARDS];
    float brightness_from[AG_HOME_CARDS], brightness_target[AG_HOME_CARDS];
    uint64_t card_started_ms[AG_HOME_CARDS];
    /* Display slot -> immutable favourite ID/artwork index. Draft changes are
     * local until a DOCK_ORDER intent; persistence belongs to the caller. */
    uint64_t dock_revision; /* Advances on order changes and editing transitions. */
    uint8_t favorite_order[AG_HOME_FAVORITES], reorder_snapshot[AG_HOME_FAVORITES];
    uint8_t reordering;
} ag_home_scene;

bool ag_home_scene_init(ag_home_scene *scene, uint64_t revision, uint64_t now_ms);
bool ag_home_scene_rebind(ag_home_scene *scene, uint64_t revision, uint64_t now_ms);
/* Apply a complete permutation while not editing, preserving the focused slot.
 * Changes advance dock_revision so an old OK press cannot target replacement art.
 * Begin needs a focused dock tile. Cancel restores order and the grabbed app's
 * original position; it is safe when not editing. All failures are atomic. */
bool ag_home_scene_set_order(ag_home_scene *scene,
        const uint8_t order[AG_HOME_FAVORITES], uint64_t now_ms);
bool ag_home_scene_reorder_begin(ag_home_scene *scene, uint64_t now_ms);
bool ag_home_scene_reorder_cancel(ag_home_scene *scene, uint64_t now_ms);
/* Keys are semantic intents from an eventual validated input adapter, not Linux,
 * SDK or vendor numeric codes. OK represents one completed activation. Returned
 * favourite intents carry the stable ID, not its displayed slot. While editing,
 * LEFT/RIGHT swap, UP/DOWN stay put, OK confirms (DOCK_ORDER iff changed), and
 * BACK/HOME cancel. This module executes no actions or file writes. */
bool ag_home_scene_input(ag_home_scene *scene, ag_home_scene_key key,
        uint64_t now_ms, ag_home_scene_intent *intent);
bool ag_home_scene_sample(const ag_home_scene *scene, uint64_t now_ms,
        float *scroll, float *frost);
/* On failure count is zero, quads/state are unchanged, and no intent/value is
 * fabricated. Clock is an explicit caller-local hour/minute, never host lookup.
 * Grid row y726 uses the reference page's 28px title-line-height assumption. */
bool ag_home_scene_build(ag_home_scene *scene, const ag_home_scene_assets *assets,
        int hour, int minute, uint64_t now_ms,
        ag_home_quad *quads, size_t capacity, size_t *count);

#endif
