#ifndef ARCGLASS_HOME_PREFERENCES_H
#define ARCGLASS_HOME_PREFERENCES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AG_HOME_PREFERENCES_BYTES 1024u
#define AG_HOME_PREFERENCES_WALLPAPER_BYTES 64u
#define AG_HOME_PREFERENCES_FAVORITES 6u

/* Stable artwork/app identities, independent of displayed dock positions. */
typedef enum {
    AG_HOME_FAVORITE_STREMIO = 0,
    AG_HOME_FAVORITE_NUVIO = 1,
    AG_HOME_FAVORITE_YOUTUBE = 2,
    AG_HOME_FAVORITE_APPLETV = 3,
    AG_HOME_FAVORITE_NETFLIX = 4,
    AG_HOME_FAVORITE_SPOTIFY = 5
} ag_home_favorite_id;

typedef struct {
    uint8_t favorite_order[AG_HOME_PREFERENCES_FAVORITES];
    char wallpaper_id[AG_HOME_PREFERENCES_WALLPAPER_BYTES];
} ag_home_preferences;

/* Pure portable data codec: no allocation, files, settings, GPU or platform
 * calls. Wallpaper IDs identify a caller-owned catalogue entry; they are never
 * paths, URLs or proof that a wallpaper/bundle is available.
 * All pointer extents must be readable/writable as declared and input/output/
 * diagnostics/written storage must not alias.
 */
const char *ag_home_favorite_id_name(unsigned id); /* NULL for an unknown ID. */
bool ag_home_preferences_defaults(ag_home_preferences *out);
bool ag_home_preferences_valid(const ag_home_preferences *preferences);

/* Schema1 requires one first header `arcglass-preferences 1`, one complete
 * `dock <six stable IDs>` permutation and one `wallpaper <id>`. Other records,
 * duplicate/missing fields and unknown versions reject. After the header the
 * dock/wallpaper records may appear in either order. Blank/# comment lines and
 * ASCII space/tab/CR are accepted, within1024 bytes,32 lines and255 characters
 * per line. Wallpaper IDs are1..63 lowercase letters/digits/_/- only.
 * Failure leaves out unchanged. A supplied nonempty error buffer is terminated;
 * success clears it. No NUL-terminated source buffer is required.
 */
bool ag_home_preferences_parse(const char *data, size_t bytes,
    ag_home_preferences *out, char *error, size_t error_size);

/* Canonical header/dock/wallpaper order, with one final newline. written excludes
 * the terminating NUL; capacity must include it. On failure written is0 and the
 * output buffer is untouched. No partial serialization is committed.
 */
bool ag_home_preferences_format(const ag_home_preferences *preferences,
    char *out, size_t capacity, size_t *written, char *error, size_t error_size);

#endif
