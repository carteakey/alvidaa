#ifndef ARCGLASS_HOME_PREFERENCES_STORE_H
#define ARCGLASS_HOME_PREFERENCES_STORE_H

#include "preferences.h"

typedef enum {
    AG_HOME_PREFERENCES_LOAD_ERROR = -1,
    AG_HOME_PREFERENCES_DEFAULTED = 0,
    AG_HOME_PREFERENCES_LOADED = 1
} ag_home_preferences_load_status;

typedef enum {
    AG_HOME_PREFERENCES_SAVE_ERROR = -1,
    /* Atomic publication happened, but durability/close could not be proved.
     * Do not assume the old file remains or blindly perform a reverse write. */
    AG_HOME_PREFERENCES_PUBLISHED_UNSYNCED = 0,
    AG_HOME_PREFERENCES_SAVED = 1
} ag_home_preferences_save_status;

/* Only an already-open, caller-owned private data directory is accepted. It
 * must be a directory owned by the current effective UID, with no group/world
 * permission bits. The borrowed descriptor is never closed. The caller keeps
 * it alive and exclusively reserves this namespace for cooperating ArcGlass
 * processes; this is not protection against a hostile process with the same UID.
 *
 * Fixed names are preferences.txt, preferences.lock and preferences.pending.
 * Existing entries must be current-UID regular, single-link files of mode0600.
 * Reads are bounded/nonblocking and reject changed extents or name replacement.
 * Missing active preferences return explicit DEFAULTED; other errors leave out
 * unchanged. There are no TV paths, provider calls, credential changes or retries
 * of a failed operation. Callers must compare statuses exactly, not as booleans.
 * Preferences/output/error storage must not alias.
 */
ag_home_preferences_load_status ag_home_preferences_load(
    int private_directory_fd, ag_home_preferences *out,
    char *error, size_t error_size);

/* Serializes before any filesystem mutation, takes a nonblocking advisory lock,
 * stages mode0600, fsyncs the file, atomically renames, then fsyncs the directory.
 * The lock entry is never removed. Under that lock, a stale bounded pending file
 * may be removed only after its ownership/type/mode/link validation. Invalid
 * entries are retained and rejected. Prepublication failures retain the active
 * file; own failed staging is removed only if its identity still matches.
 * No global umask, startup configuration or outside pathname is changed.
 */
ag_home_preferences_save_status ag_home_preferences_save(
    int private_directory_fd, const ag_home_preferences *preferences,
    char *error, size_t error_size);

#endif
