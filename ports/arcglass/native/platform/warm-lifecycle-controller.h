#ifndef AG_WARM_LIFECYCLE_CONTROLLER_H
#define AG_WARM_LIFECYCLE_CONTROLLER_H

#include "csp-registration-message.h"
#include "csp-running-message.h"
#include "csp-status-message.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Pure single-owner protocol state. There is no I/O, loader, registration,
 * timer, input mapping, focus call or platform authorization. An optional HOME
 * request is an action description only and can be offered only after PREPARED.
 * The caller must establish a fresh retained same-route session, immutable own
 * nonpreloaded bg profile, strict supervised child, unique comm/securityLabel,
 * no older own operations/replies, and the reviewed serialized listener/FIFO
 * contract. Epochs/tickets correlate OUR calls only; the server does not echo
 * them. The owner supplies the epoch from its retained locally bound callback
 * session, never from message bytes, and validates provider/transport ownership
 * before feeding records. A matching event does not authenticate its sender.
 *
 * The owner must queue callbacks until the outstanding send-completion call
 * returns. No concurrent controller calls are supported. Never retry/re-init an
 * uncertain session under the same identity: EARLY_UNKNOWN leaves metadata
 * and context reconciliation to the independent supervisor, retaining stock
 * HOME/default. PRIORITY_RELEASE_UNKNOWN requires independent supervised exit;
 * do not erase context by unregister before its watcher can clear priority.
 */
typedef enum {
    AG_WARM_READY_PRIME = 1,
    AG_WARM_WAIT_PRIME,
    AG_WARM_READY_TAIL_BARRIER,
    AG_WARM_WAIT_TAIL_BARRIER,
    AG_WARM_READY_FLAG,
    AG_WARM_WAIT_FLAG,
    AG_WARM_READY_WARM_STATUS,
    AG_WARM_WAIT_WARM_STATUS,
    AG_WARM_READY_WARM_UNREGISTER,
    AG_WARM_READY_FRESH,
    AG_WARM_WAIT_FRESH,
    AG_WARM_READY_WATCH_BARRIER,
    AG_WARM_WAIT_WATCH_BARRIER,
    AG_WARM_PREPARED,
    AG_WARM_READY_HOME_REQUEST,
    AG_WARM_HOME_REQUEST_SUBMITTED,
    AG_WARM_READY_CLEAR,
    AG_WARM_READY_FINAL_STATUS,
    AG_WARM_WAIT_FINAL_STATUS,
    AG_WARM_PRIORITY_RELEASE_CONFIRMED,
    AG_WARM_EXIT_REQUIRED,
    AG_WARM_EXIT_REQUIRED_UNREGISTER_UNCONFIRMED,
    AG_WARM_EARLY_UNKNOWN,
    AG_WARM_PRIORITY_RELEASE_UNKNOWN
} ag_warm_phase;

typedef enum {
    AG_WARM_ACTION_REGISTER_ZERO = 1,
    AG_WARM_ACTION_REGISTER_ONE,
    AG_WARM_ACTION_STATUS_WARM,
    AG_WARM_ACTION_UNREGISTER_WARM,
    AG_WARM_ACTION_REQUEST_HOME,
    AG_WARM_ACTION_CLEAR_HOME,
    AG_WARM_ACTION_STATUS_FINAL,
    AG_WARM_ACTION_UNREGISTER_FINAL
} ag_warm_action_kind;

typedef enum {
    AG_WARM_FAILURE_NONE = 0,
    AG_WARM_FAILURE_SEND,
    AG_WARM_FAILURE_DISCONNECT,
    AG_WARM_FAILURE_TIMEOUT,
    AG_WARM_FAILURE_SUPERVISOR,
    AG_WARM_FAILURE_STATUS,
    AG_WARM_FAILURE_RUNNING_ARGUMENT,
    AG_WARM_FAILURE_UNEXPECTED_EVENT
} ag_warm_failure;

typedef struct {
    uint64_t session_epoch;
    uint32_t ticket;
    ag_warm_action_kind kind;
    ag_csp_register_name application;
    uint8_t register_flag; /* Only meaningful for the two register actions. */
} ag_warm_action;

typedef struct {
    uint64_t session_epoch;
    ag_csp_register_name application;
    ag_warm_phase phase;
    ag_warm_failure failure;
    uint32_t next_ticket;
    uint32_t pending_ticket;
    ag_warm_action_kind pending_action;
    uint8_t saw_register_ok;
    uint8_t saw_running;
    uint8_t warm_status_consumed;
    uint8_t final_fresh_offered;
    uint8_t final_status_consumed;
    uint8_t home_offered;
    uint8_t producer_enabled;
    uint8_t stop_requested;
} ag_warm_controller;

/* One fresh own session only, nonzero owner-generated epoch. On rejection all
 * functions leave controller/output unchanged. Return 1=accepted (including a
 * terminal uncertainty caused by a valid unexpected own event), 0=rejected or
 * no ready action. Constructing state provides none of the caller gates above.
 */
int ag_warm_init(ag_warm_controller *out, const void *own_name,
                 size_t own_name_length, uint64_t session_epoch);
/* Separate explicit resume: caller has proved cached needWaitByProc=true in
 * this unchanged manager from an earlier PREPARED session, that producer has
 * exited/reaped, and no prior own async admission is pending. The owner clears
 * own priority and synchronously unregisters before this fresh flag1 sequence.
 * This function supplies no such evidence or transport operation itself. */
int ag_warm_init_prearmed(ag_warm_controller *out,const void *own_name,
                         size_t own_name_length,uint64_t session_epoch);
int ag_warm_next_action(ag_warm_controller *controller, uint64_t session_epoch,
                        ag_warm_action *out);
/* completed=1 means the caller's send operation returned successfully, not that
 * the manager accepted/completed it. completed=0 makes the session UNKNOWN.
 */
int ag_warm_send_completed(ag_warm_controller *controller, uint64_t session_epoch,
                           uint32_t ticket, int completed);
int ag_warm_on_admission(ag_warm_controller *controller, uint64_t session_epoch,
                         const ag_csp_admission_view *view);
/* Optional observation only; never required for readiness. Independent generic
 * proxies can call the server's OnRunning path with an empty active-app NAME,
 * yielding no own OnRunning at all. A repeated register's ACK is the async-tail
 * barrier. A nonempty exact-own forwarded argument remains ambiguous/UNKNOWN.
 */
int ag_warm_on_running(ag_warm_controller *controller, uint64_t session_epoch,
                       const ag_csp_running_view *view);
/* One status query outstanding at most. Warm/final phases are disjoint and an
 * earlier reply must already be fully consumed. Any known own status is only a
 * same-route listener-completion witness, never admission success. A final reply
 * witnesses same-route clear ordering only, NEVER absent context, admission
 * nonce, watcher receipt, focus restoration or safe process exit.
 */
int ag_warm_on_status(ag_warm_controller *controller, uint64_t session_epoch,
                      const ag_csp_status_reply_view *view);
/* An explicit optional HOME request, available only after the final fresh
 * registration's extra existing-context ACK proves its watch tail returned.
 * Its send completion is only submission, not a key-ownership receipt.
 */
int ag_warm_begin_home(ag_warm_controller *controller, uint64_t session_epoch);
/* Disables our local request producer immediately. An already offered HOME
 * send must report completion before clear is offered. Clear -> final status
 * completion -> unregister submission -> EXIT_REQUIRED. No context-absence
 * claim is made; data/profile remain until independently verified whole exit.
 */
int ag_warm_stop(ag_warm_controller *controller, uint64_t session_epoch);
/* No clock is read and timeout never proves cleanup. After the final clear
 * witness, failure preserves that fact in EXIT_REQUIRED_UNREGISTER_UNCONFIRMED;
 * the independent owner still must finish/reconcile whole-process exit.
 */
int ag_warm_fail(ag_warm_controller *controller, uint64_t session_epoch,
                 ag_warm_failure failure);

#ifdef __cplusplus
}
#endif
#endif
