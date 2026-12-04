#ifndef ARCGLASS_HOME_WALLPAPER_PICKER_H
#define ARCGLASS_HOME_WALLPAPER_PICKER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AG_HOME_WALLPAPER_MAX_ITEMS 64u
#define AG_HOME_WALLPAPER_MAX_PAGES 8u
#define AG_HOME_WALLPAPER_PAGE_ITEMS 9u
#define AG_HOME_WALLPAPER_CATALOG_BYTES 16384u

typedef struct { char id[64], bundle[64]; } ag_home_wallpaper_item;
typedef struct {
    char pages[AG_HOME_WALLPAPER_MAX_PAGES][128];
    ag_home_wallpaper_item items[AG_HOME_WALLPAPER_MAX_ITEMS];
    size_t page_count, count;
} ag_home_wallpaper_catalog;

/* Pure, bounded ASCII metadata. Header first, pages before items:
 * arcglass-wallpapers 1
 * page page-0.rgb
 * item cappadocia wall-cappadocia
 * IDs/bundles are lower-case identifiers, not paths. Page names are direct RGB
 * basenames. IDs, bundles and case-insensitive page names must be unique.
 * Exactly ceil(count/9) pages are required. No file/provider/GPU operation.
 * Failure leaves out unchanged; diagnostics are bounded and NUL-terminated.
 * Data/output/diagnostic extents must be valid and must not alias.
 */
bool ag_home_wallpaper_catalog_valid(const ag_home_wallpaper_catalog *catalog);
bool ag_home_wallpaper_catalog_parse(const char *data, size_t bytes,
    ag_home_wallpaper_catalog *out, char *error, size_t error_size);

typedef enum {
    AG_HOME_WALLPAPER_INVALID = -1,
    AG_HOME_WALLPAPER_INACTIVE = 0,
    AG_HOME_WALLPAPER_IGNORED = 1,
    AG_HOME_WALLPAPER_UPDATED = 2
} ag_home_wallpaper_status;

typedef struct {
    bool apply;
    unsigned index;
    uint64_t generation;
    bool closed;
} ag_home_wallpaper_effect;

/* Single-event-loop state, public for allocation-free embedding and read-only
 * diagnostics. Callers must not mutate it or call concurrently. count/current
 * refer to a caller-owned immutable catalogue. A local scope is not evidence of
 * native focus, enrollment, key ownership or callback authentication.
 * Initialize once per owned lifetime; before reinitializing storage/catalogue,
 * the caller must revoke every callback from its previous lifetime.
 */
typedef struct {
    uint64_t marker, epoch, last_ms, generation, pending_generation;
    unsigned count, current, selected, pressed_index, pending_index;
    uint8_t active, is_open, pending, ok_pressed, ok_consumed, last_error;
} ag_home_wallpaper_picker;

bool ag_home_wallpaper_picker_init(ag_home_wallpaper_picker *picker,
    unsigned count, unsigned current, uint64_t now_ms);
/* Every activation requires a strictly newer positive epoch. Current/newer
 * deactivation is accepted. Accepted scope changes always close and cancel;
 * stale rejected ones cannot revoke a newer scope. Request generations persist.
 */
bool ag_home_wallpaper_picker_scope(ag_home_wallpaper_picker *picker,
    uint64_t epoch, bool active, uint64_t now_ms);
bool ag_home_wallpaper_picker_open(ag_home_wallpaper_picker *picker,
    uint64_t epoch, uint64_t now_ms);
bool ag_home_wallpaper_picker_close(ag_home_wallpaper_picker *picker,
    uint64_t epoch, uint64_t now_ms);

/* Copied native AppManager words only, not evdev/SDK numbers. now_ms is local
 * processing time in one monotonic [0,INT64_MAX] timebase, never wire correlation.
 * 3-column rows cross 3-row pages vertically, clamping incomplete target rows.
 * LEFT/RIGHT never wrap. Arrows/BACK act on down/repeat; OK needs a fresh pair.
 * Any other known-phase down consumes OK and cancels an in-flight apply. A
 * fresh OK down also cancels an older request. Repeats/duplicates never apply.
 * No long-hold action. UPDATED/IGNORED are local statuses, never native ACKs.
 * Invalid/inactive operations leave picker unchanged; every call clears effect.
 */
ag_home_wallpaper_status ag_home_wallpaper_picker_native(
    ag_home_wallpaper_picker *picker, uint64_t epoch, int64_t symbol,
    int64_t type, int64_t flags, uint64_t now_ms,
    ag_home_wallpaper_effect *effect);

/* A completed OK emits a strictly increasing, nonwrapping request generation.
 * The caller loads/prepares separately, then returns the exact epoch/token/item.
 * Stale completions cannot change current. Success updates current and closes;
 * failure leaves the old current, keeps the picker open and sets last_error.
 * This acknowledgment neither changes preferences nor proves GPU/platform work.
 */
/* Read-only eligibility check for immediately before a resource commit on the
 * same event loop. It does not reserve work or permit cross-thread mutation. */
bool ag_home_wallpaper_picker_request_current(const ag_home_wallpaper_picker *picker,
    uint64_t epoch, uint64_t generation, unsigned index, uint64_t now_ms);
bool ag_home_wallpaper_picker_finish(ag_home_wallpaper_picker *picker,
    uint64_t epoch, uint64_t generation, unsigned index,
    bool success, uint64_t now_ms);

#endif
