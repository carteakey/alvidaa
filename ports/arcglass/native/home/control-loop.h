#ifndef AG_HOME_CONTROL_LOOP_H
#define AG_HOME_CONTROL_LOOP_H
#include "actions.h"
#include "control-worker.h"
typedef struct ag_home_control_loop ag_home_control_loop;
typedef struct {
 bool completed,stale,faulted;
 ag_control_client_result completion;
 ag_home_action_effect action;
 /* Routing identity only. Stale completion payload/status stays suppressed. */
 bool drained;
 ag_control_request drained_request;
} ag_home_control_effect;
/* Management-only creation/destruction. The private endpoint config and exact
 * catalogue are supplied by the caller, never discovered from URLs/app names.
 * Create starts a sleeping worker; it makes no socket/provider request. */
ag_home_control_loop *ag_home_control_create(const ag_control_client_config *config,
 const ag_home_action_catalog *catalog,uint64_t now_ms);
/* These calls and poll belong to the same owner thread. They perform no socket
 * wait, allocation or join. Scope is local bookkeeping, not native focus proof.
 * Scope/rebind cancels queued actions and asks to cancel stale dispatched work;
 * already dispatched effects remain uncertain until their completion drains. */
bool ag_home_control_scope(ag_home_control_loop *loop,uint64_t epoch,bool active,uint64_t now_ms);
bool ag_home_control_rebind(ag_home_control_loop *loop,const ag_home_action_catalog *catalog,uint64_t now_ms);
ag_home_action_status ag_home_control_submit(ag_home_control_loop *loop,uint64_t epoch,
 ag_home_scene_intent intent,uint64_t now_ms,ag_home_action_effect *out);
ag_home_action_status ag_home_control_source(ag_home_control_loop *loop,uint64_t epoch,
 unsigned index,uint64_t now_ms,ag_home_action_effect *out);
/* Revision and exact ID, independent of presentation order/display/CEC names. */
ag_home_action_status ag_home_control_source_id(ag_home_control_loop *loop,uint64_t epoch,
 uint64_t revision,const char target[AG_CONTROL_TARGET_BYTES],uint64_t now_ms,ag_home_action_effect *out);
/* Read/cancel only an owned command identity; no scope change or backend undo. */
bool ag_home_control_current_request(const ag_home_control_loop *loop,uint64_t now_ms,ag_control_request *out);
bool ag_home_control_cancel(ag_home_control_loop *loop,const ag_control_request *request,uint64_t now_ms);
ag_home_action_status ag_home_control_stock_home(ag_home_control_loop *loop,uint64_t epoch,
 bool confirmed,uint64_t now_ms,ag_home_action_effect *out);
/* Poll drains at most one completion and offers at most one queued request.
 * A contended worker mailbox leaves the action queued and cancellable. It never
 * marks a refused submit as sent, retries an accepted request, or derives a
 * visibility/focus/app-exit transition from a result. Stale results drain their
 * slot but publish no completion payload. Unexpected worker/coordinator state
 * faults the loop, stops submissions and retains its storage for destruction. */
bool ag_home_control_poll(ag_home_control_loop *loop,uint64_t now_ms,ag_home_control_effect *out);
/* A failed wake can return false after stop was applied. The loop remains
 * stopped; management destruction retries notification before joining. */
bool ag_home_control_request_stop(ag_home_control_loop *loop,uint64_t now_ms);
bool ag_home_control_worker_exited(const ag_home_control_loop *loop);
/* Blocking management-only join. All owner calls cease first. False retains
 * the stopped loop/worker; success frees them. No backend drain/reversal claim. */
bool ag_home_control_destroy(ag_home_control_loop *loop);
#endif
