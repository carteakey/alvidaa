#ifndef AG_HOME_WORK_LOOP_H
#define AG_HOME_WORK_LOOP_H
#include "work-worker.h"
typedef struct {
 ag_home_shell *shell;
 ag_home_work_worker *worker;
 ag_home_action_catalog bindings;
 ag_home_work_request request;
 uint64_t serial,last_ms;
 bool offered,running,refresh_requested,faulted;
} ag_home_work_loop;
typedef ag_home_runtime_commit_status (*ag_home_work_upload)(void *user,const ag_home_work_result *result);
typedef struct {
 bool completed,source_refreshed,source_failed,save_completed,faulted;
 ag_home_work_kind kind;
 ag_home_runtime_completion completion;
 ag_home_preferences_save_status saved;
} ag_home_work_effect;
/* Same-owner orchestration, borrowed shell/worker. Schedules one copied job:
 * modal paint, pending save, explicit source refresh, wallpaper work. It owns
 * the reservation until worker submit succeeds; mailbox contention cannot lose
 * an already-taken runtime/save job. No socket/file wait/allocation here.
 * Callback uploads prepared bytes on the owner, never loads files or reenters.
 * Provider changes/polling/recovery are still outside this portable loop. */
bool ag_home_work_loop_init(ag_home_work_loop *loop,ag_home_shell *shell,
 ag_home_work_worker *worker,const ag_home_action_catalog *bindings,uint64_t now_ms);
bool ag_home_work_loop_refresh(ag_home_work_loop *loop,uint64_t now_ms);
bool ag_home_work_loop_rebind(ag_home_work_loop *loop,const ag_home_source_catalog *sources,
 const ag_home_action_catalog *bindings,uint64_t now_ms);
bool ag_home_work_loop_retry_save(ag_home_work_loop *loop,uint64_t now_ms);
bool ag_home_work_loop_poll(ag_home_work_loop *loop,ag_home_work_upload upload,void *user,
 uint64_t now_ms,ag_home_work_effect *out);
/* Management: stop submissions, stop/join worker first, then close shell and
 * control loop/surface. No borrowed storage may be freed while work survives. */
#endif
