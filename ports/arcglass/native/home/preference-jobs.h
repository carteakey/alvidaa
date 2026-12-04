#ifndef ARCGLASS_HOME_PREFERENCE_JOBS_H
#define ARCGLASS_HOME_PREFERENCE_JOBS_H

#include "preferences-store.h"

typedef enum {
    AG_HOME_PREFERENCE_JOB_INVALID = -1,
    /* Initial caller-supplied snapshot; no write requested or durability claim. */
    AG_HOME_PREFERENCE_JOB_CLEAN = 0,
    AG_HOME_PREFERENCE_JOB_PENDING,
    AG_HOME_PREFERENCE_JOB_IN_FLIGHT,
    AG_HOME_PREFERENCE_JOB_SAVED,
    AG_HOME_PREFERENCE_JOB_UNSAVED,
    AG_HOME_PREFERENCE_JOB_PUBLISHED_UNSYNCED
} ag_home_preference_job_state;

/* Value copied to the serialized storage worker. Never lend mutable event-loop
 * storage to a worker. Completion returns the exact token, not a pointer to it. */
typedef struct {
    uint64_t token, revision;
    ag_home_preferences preferences;
} ag_home_preference_job;

/* Allocation-free, single-owner event-loop state. Public for embedding and
 * read-only diagnostics; use the functions to mutate it. One dispatched write
 * is retained unchanged, and later edits coalesce into one latest pending
 * snapshot. There is no I/O, worker thread, timer, provider or callback here.
 * The caller posts worker completion to the same owner thread. Reinitializing
 * requires revoking all work/completions from the previous owned lifetime.
 * Input/output extents must be valid and may not alias this state.
 */
typedef struct {
    uint64_t marker, revision, last_token;
    ag_home_preferences desired;
    ag_home_preference_job running;
    ag_home_preference_job_state latest_state;
    uint8_t pending, in_flight;
} ag_home_preference_jobs;

bool ag_home_preference_jobs_init(ag_home_preference_jobs *jobs,
    const ag_home_preferences *initial);

/* A changed valid snapshot advances revision and queues only the latest value.
 * Same-value submission is a successful no-op, including after failed saving;
 * retry must be explicit. Failure/exhaustion leaves all state unchanged.
 */
bool ag_home_preference_jobs_submit(ag_home_preference_jobs *jobs,
    const ag_home_preferences *preferences);

/* Queue the latest snapshot after UNSAVED/PUBLISHED_UNSYNCED only. No automatic
 * retries occur. A retry retains its revision but receives a fresh take token.
 */
bool ag_home_preference_jobs_retry(ag_home_preference_jobs *jobs);

/* Copies a pending immutable snapshot and marks exactly one write in flight.
 * Returns false with output/state unchanged when unavailable, invalid or token
 * exhausted. Serial execution is required even if the caller owns many workers:
 * dispatch the next write only after accepting completion of the previous one.
 */
bool ag_home_preference_jobs_take(ag_home_preference_jobs *jobs,
    ag_home_preference_job *out);

/* Accept an exact, outstanding token once and a known save status. Completion
 * of an older desired revision never marks the newer pending revision saved.
 * PUBLISHED_UNSYNCED stays distinct: publication may already have occurred;
 * no reverse write or automatic retry is attempted. Invalid/duplicate/stale
 * completions leave state unchanged.
 */
bool ag_home_preference_jobs_complete(ag_home_preference_jobs *jobs,
    uint64_t token, ag_home_preferences_save_status status);

/* Status of the latest desired snapshot, not the most recently finished job. */
ag_home_preference_job_state ag_home_preference_jobs_state(
    const ag_home_preference_jobs *jobs);

#endif
