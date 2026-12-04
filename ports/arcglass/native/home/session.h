#ifndef AG_HOME_SESSION_H
#define AG_HOME_SESSION_H
#include "work-loop.h"
/* Local event-loop driver. Provider/surface/process ownership is deliberately
 * injected; this module cannot enroll/focus an app or acknowledge native keys.
 * The finite lease is fixed at initialization and cannot be renewed by keys.
 * Default absent transition barrier ends the session before queued commands
 * reach poll. A validated host must invalidate return eligibility here first.
 * Mock barriers are fixtures, never native ownership evidence. */
typedef bool (*ag_home_transition_barrier)(void *user,ag_home_transition transition,uint64_t epoch,uint64_t now_ms);
typedef struct {
 ag_home_shell *shell;
 ag_home_work_loop *work;
 uint64_t last_ms,deadline_ms,animate_until_ms;
 int hour,minute;
 bool dirty,finished;
 ag_home_transition_barrier barrier;void *barrier_user;
} ag_home_session;
typedef struct {
 bool draw,waiting,finished,recovery_required;
 unsigned wait_ms;
 ag_home_preference_job_state preferences;
 ag_home_control_effect control;
 ag_home_work_effect work;
 size_t count;
} ag_home_session_effect;
bool ag_home_session_init(ag_home_session *session,ag_home_shell *shell,ag_home_work_loop *work,
 unsigned lifetime_ms,ag_home_transition_barrier barrier,void *user,uint64_t now_ms);
bool ag_home_session_scope(ag_home_session *session,uint64_t epoch,bool active,uint64_t now_ms);
bool ag_home_session_sources(ag_home_session *session,uint64_t epoch,uint64_t now_ms);
ag_home_input_status ag_home_session_native(ag_home_session *session,uint64_t epoch,
 int64_t symbol,int64_t type,int64_t flags,uint64_t now_ms,ag_home_shell_effect *effect);
/* Same owner: tick→control result→CPU result/dispatch→frame build. Call draw
 * only if draw=true; idle/hidden steps prepare no graphics.20ms visible ticks
 * preserve dock holds. Caller handles compositor pacing/dispatch and presents
 * the prepared frame with its owned context, then waits at most wait_ms. */
bool ag_home_session_step(ag_home_session *session,int hour,int minute,ag_home_work_upload upload,
 void *user,uint64_t now_ms,ag_home_quad *quads,size_t capacity,ag_home_session_effect *effect);
/* Explicit immutable-lifetime end. Revoke scope/commands first. The supervisor
 * must stop/join CPU worker, stop/join control worker and tear down surface,
 * then use independent stock recovery. No arbitrary vendor process is killed. */
bool ag_home_session_end(ag_home_session *session,uint64_t now_ms);
#endif
