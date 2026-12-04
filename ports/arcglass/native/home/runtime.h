#ifndef ARCGLASS_HOME_RUNTIME_H
#define ARCGLASS_HOME_RUNTIME_H

#include "input.h"
#include "wallpaper-picker.h"
#include "preference-jobs.h"

/* Portable resident Home controller. One owner thread, no allocation, files,
 * threads, GPU setup, native registration, focus, ACK or application calls.
 * Local visibility is supplied by a future validated platform adapter; it is
 * not proof of ownership. Keep this state and prepared resources while hidden.
 * Choices are borrowed immutable storage for the entire initialized lifetime.
 * Before reinitializing, drain/revoke all workers and callbacks of that lifetime.
 */
typedef enum {
    AG_HOME_RUNTIME_WORK_PAGE = 1,
    AG_HOME_RUNTIME_WORK_WALLPAPER = 2
} ag_home_runtime_work_kind;
typedef struct {
    ag_home_runtime_work_kind kind;
    uint64_t token, epoch, generation, view_revision, asset_revision;
    unsigned index; /* page number or wallpaper catalogue index */
} ag_home_runtime_work;

/* Invoked only on the owner thread, after CPU preparation and all model
 * validation. The callback uploads already prepared resources, never reads
 * files, waits for workers, calls platform services or reenters this runtime.
 * PAGE changes slot12 only. WALLPAPER changes slots0..2 and retires slot12 to
 * the RGB placeholder first when necessary, under existing renderer budgets.
 * APPLIED promises the whole requested GPU transaction succeeded. A failed
 * wallpaper upload can report PAGE_RETIRED if only gallery retirement succeeded.
 * Context loss is terminal; the runtime does not claim texture rollback fixes it.
 */
typedef enum {
    AG_HOME_RUNTIME_COMMIT_RETAINED = 0,
    AG_HOME_RUNTIME_COMMIT_APPLIED = 1,
    AG_HOME_RUNTIME_COMMIT_PAGE_RETIRED = 2,
    AG_HOME_RUNTIME_COMMIT_CONTEXT_LOST = 3
} ag_home_runtime_commit_status;
typedef ag_home_runtime_commit_status (*ag_home_runtime_commit)(
    void *user, const ag_home_runtime_work *work);
typedef enum {
    AG_HOME_RUNTIME_COMPLETION_INVALID = -1,
    AG_HOME_RUNTIME_COMPLETION_STALE = 0,
    AG_HOME_RUNTIME_COMPLETION_FAILED = 1,
    AG_HOME_RUNTIME_COMPLETION_APPLIED = 2,
    AG_HOME_RUNTIME_COMPLETION_CONTEXT_LOST = 3
} ag_home_runtime_completion;

typedef struct {
    ag_home_scene_intent action; /* Data only; adapter decides dispatch/scope. */
    bool preferences_changed;
} ag_home_runtime_effect;

typedef struct {
    uint64_t marker, last_ms, work_serial, view_revision, failed_page_view;
    ag_home_scene scene;
    ag_home_input input;
    ag_home_wallpaper_picker picker;
    ag_home_scene_assets assets;
    ag_home_preference_jobs preferences;
    const ag_home_wallpaper_catalog *choices;
    ag_home_runtime_work running;
    int loaded_page;
    uint8_t busy, graphics_failed;
} ag_home_runtime;

/* Fixed prepared wallpaper profile:12 Home textures plus gallery slot12.
 * Caller must use the validated wallpaper bundle loader/profile and prepare
 * these actual textures before initialization; scene metadata alone cannot
 * establish pixel extents/formats or prove GPU resource identity.
 * Saved selection has already been resolved/loaded by the caller. Initialization
 * never rewrites a missing/unavailable saved ID. It validates drawable metadata.
 */
bool ag_home_runtime_init(ag_home_runtime *runtime,
    const ag_home_scene_assets *assets, const ag_home_wallpaper_catalog *choices,
    unsigned current, const ag_home_preferences *preferences, uint64_t now_ms);
bool ag_home_runtime_scope(ag_home_runtime *runtime, uint64_t epoch,
    bool active, uint64_t now_ms);
/* Owner-modal entry: cancel gallery/hold/reorder without losing Home position
 * or preferences. Invalidate old page work before another modal uses slot12.
 * No upload, playback operation, scope grant or storage write. */
bool ag_home_runtime_interrupt(ag_home_runtime *runtime,uint64_t now_ms);
ag_home_input_status ag_home_runtime_native(ag_home_runtime *runtime,
    uint64_t epoch, int64_t symbol, int64_t type, int64_t flags,
    uint64_t now_ms, ag_home_runtime_effect *effect);
/* The owner scheduler must tick during visible Home so a dock hold can mature
 * without repeat events. Building a frame alone does not process input/timers.
 * Modal ticks never run a hidden Home hold behind the wallpaper picker.
 */
ag_home_input_status ag_home_runtime_tick(ag_home_runtime *runtime,
    uint64_t epoch, uint64_t now_ms, ag_home_runtime_effect *effect);

/* At most one CPU asset job may be dispatched at once. Workers receive a value
 * copy, read files separately, then post completion to the owner. Navigation
 * coalesces to the newest desired page/wallpaper; stale work must still complete
 * to release this bounded slot. No cancellation/wait or automatic failure loop.
 * Caller owns/frees every prepared buffer, including rejected stale results.
 * take_work returns false without changing out when no work can be dispatched.
 */
bool ag_home_runtime_take_work(ag_home_runtime *runtime,
    uint64_t now_ms, ag_home_runtime_work *out);
bool ag_home_runtime_work_current(const ag_home_runtime *runtime,
    const ag_home_runtime_work *work, uint64_t now_ms);
/* prepared=false reports a CPU load failure (callback is not invoked). PAGE
 * requires assets=NULL. WALLPAPER requires prepared matching scene metadata;
 * static bindings, texture layout and glyphs must remain identical. Freshness,
 * next scene/picker and preference queue are validated before the GPU callback.
 * Caller must use the validated warm loader to check pixel extents/formats,
 * bundle identity and static metadata before marking a background prepared.
 * Duplicate/foreign completions are invalid; known stale completions release
 * the worker slot and perform zero GPU/model publication. Time is monotonic.
 */
ag_home_runtime_completion ag_home_runtime_complete(ag_home_runtime *runtime,
    const ag_home_runtime_work *work, bool prepared,
    const ag_home_scene_assets *assets, ag_home_runtime_commit commit,
    void *user, uint64_t now_ms);

/* Returns false while hidden/graphics-failed/invalid. Output count is always0
 * on failure; quads are untouched. waiting=true means a gallery page is not yet
 * ready: the previous Home remains drawable, never the wrong page's cards.
 * A caller may add its own loading indication. No I/O/upload/wait occurs here.
 */
bool ag_home_runtime_build(ag_home_runtime *runtime, int hour, int minute,
    uint64_t now_ms, ag_home_quad *quads, size_t capacity,
    size_t *count, bool *waiting);

#endif
