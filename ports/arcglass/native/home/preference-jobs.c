#include "preference-jobs.h"

#include <string.h>

#define JOBS_MARKER UINT64_C(0x4147484f4d45504a)

static bool equal_preferences(const ag_home_preferences *a,
        const ag_home_preferences *b) {
    return !memcmp(a->favorite_order,b->favorite_order,sizeof(a->favorite_order)) &&
        !strcmp(a->wallpaper_id,b->wallpaper_id);
}

static bool valid(const ag_home_preference_jobs *jobs) {
    if (!jobs || jobs->marker!=JOBS_MARKER || !jobs->revision ||
        !ag_home_preferences_valid(&jobs->desired) || jobs->pending>1 ||
        jobs->in_flight>1 || jobs->latest_state<AG_HOME_PREFERENCE_JOB_CLEAN ||
        jobs->latest_state>AG_HOME_PREFERENCE_JOB_PUBLISHED_UNSYNCED) return false;
    if (jobs->pending) {
        if (jobs->latest_state!=AG_HOME_PREFERENCE_JOB_PENDING) return false;
    } else if (jobs->latest_state==AG_HOME_PREFERENCE_JOB_PENDING) return false;
    if (jobs->in_flight) {
        if (!jobs->running.token || jobs->running.token!=jobs->last_token ||
            !jobs->running.revision || jobs->running.revision>jobs->revision ||
            !ag_home_preferences_valid(&jobs->running.preferences)) return false;
        if (jobs->running.revision==jobs->revision) {
            if (jobs->pending || jobs->latest_state!=AG_HOME_PREFERENCE_JOB_IN_FLIGHT ||
                !equal_preferences(&jobs->running.preferences,&jobs->desired)) return false;
        } else if (!jobs->pending) return false;
    } else if (jobs->latest_state==AG_HOME_PREFERENCE_JOB_IN_FLIGHT) return false;
    return true;
}

bool ag_home_preference_jobs_init(ag_home_preference_jobs *jobs,
        const ag_home_preferences *initial) {
    if (!jobs || !ag_home_preferences_valid(initial)) return false;
    ag_home_preference_jobs next={0};
    next.marker=JOBS_MARKER;next.revision=1;next.desired=*initial;
    next.latest_state=AG_HOME_PREFERENCE_JOB_CLEAN;*jobs=next;return true;
}

bool ag_home_preference_jobs_submit(ag_home_preference_jobs *jobs,
        const ag_home_preferences *preferences) {
    if (!valid(jobs) || !ag_home_preferences_valid(preferences)) return false;
    if (equal_preferences(&jobs->desired,preferences)) return true;
    if (jobs->revision==UINT64_MAX) return false;
    jobs->desired=*preferences;jobs->revision++;
    jobs->pending=1;jobs->latest_state=AG_HOME_PREFERENCE_JOB_PENDING;return true;
}

bool ag_home_preference_jobs_retry(ag_home_preference_jobs *jobs) {
    if (!valid(jobs) || (jobs->latest_state!=AG_HOME_PREFERENCE_JOB_UNSAVED &&
        jobs->latest_state!=AG_HOME_PREFERENCE_JOB_PUBLISHED_UNSYNCED)) return false;
    jobs->pending=1;jobs->latest_state=AG_HOME_PREFERENCE_JOB_PENDING;return true;
}

bool ag_home_preference_jobs_take(ag_home_preference_jobs *jobs,
        ag_home_preference_job *out) {
    if (!valid(jobs) || !out || !jobs->pending || jobs->in_flight ||
        jobs->last_token==UINT64_MAX) return false;
    ag_home_preference_job next={.token=jobs->last_token+1,
        .revision=jobs->revision,.preferences=jobs->desired};
    jobs->last_token=next.token;jobs->running=next;jobs->in_flight=1;
    jobs->pending=0;jobs->latest_state=AG_HOME_PREFERENCE_JOB_IN_FLIGHT;
    *out=next;return true;
}

bool ag_home_preference_jobs_complete(ag_home_preference_jobs *jobs,
        uint64_t token, ag_home_preferences_save_status status) {
    if (!valid(jobs) || !jobs->in_flight || token!=jobs->running.token ||
        (status!=AG_HOME_PREFERENCES_SAVE_ERROR && status!=AG_HOME_PREFERENCES_SAVED &&
         status!=AG_HOME_PREFERENCES_PUBLISHED_UNSYNCED)) return false;
    if (jobs->running.revision==jobs->revision) {
        jobs->latest_state=status==AG_HOME_PREFERENCES_SAVED?AG_HOME_PREFERENCE_JOB_SAVED:
            status==AG_HOME_PREFERENCES_PUBLISHED_UNSYNCED?
            AG_HOME_PREFERENCE_JOB_PUBLISHED_UNSYNCED:AG_HOME_PREFERENCE_JOB_UNSAVED;
    }
    jobs->in_flight=0;memset(&jobs->running,0,sizeof(jobs->running));return true;
}

ag_home_preference_job_state ag_home_preference_jobs_state(
        const ag_home_preference_jobs *jobs) {
    return valid(jobs)?jobs->latest_state:AG_HOME_PREFERENCE_JOB_INVALID;
}
