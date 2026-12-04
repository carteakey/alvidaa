#ifndef AG_WARM_LIFECYCLE_DRIVER_H
#define AG_WARM_LIFECYCLE_DRIVER_H
#include "warm-lifecycle-controller.h"

/* Owned host/ARM orchestration, NOT an enabled native provider. No vendor
 * symbols, sockets, enrollment or renderer/focus authority exist here. A
 * separately admitted provider must serialize each supplied action before
 * returning1. Returning0 means uncertain send, never a safe automatic retry.
 *
 * pump/home/stop/phase are single-owner calls. Validated callback views may
 * arrive on a separate serialized provider thread or reentrantly inside send;
 * they are copied and queued until send completion. No mutex is held over the
 * sender. No callback may race destroy: detach/join the provider first.
 * Epoch is bound by the caller's retained connection, never message bytes.
 */
typedef struct ag_warm_driver ag_warm_driver;
typedef int (*ag_warm_driver_send)(void *context,const ag_warm_action *action);
ag_warm_driver *ag_warm_driver_create(const void *own,size_t length,uint64_t epoch,
    uint64_t start_ms,uint32_t duration_ms,ag_warm_driver_send sender,void *context);
ag_warm_driver *ag_warm_driver_create_prearmed(const void *own,size_t length,uint64_t epoch,
    uint64_t start_ms,uint32_t duration_ms,ag_warm_driver_send sender,void *context);
void ag_warm_driver_destroy(ag_warm_driver *driver);

/* Each pump processes at most8 queued events, sends at most one action, then
 * processes at most8 callbacks queued during that send. Caller owns the clock;
 * its monotonic values cannot move backward. Deadline/overflow/disconnect make
 * the protocol UNKNOWN, not cleaned. An independent supervisor must then act.
 * A pump's1 means accepted local invocation, never native admission/readiness.
 */
int ag_warm_driver_pump(ag_warm_driver *driver,uint64_t now_ms);
int ag_warm_driver_home(ag_warm_driver *driver);
int ag_warm_driver_stop(ag_warm_driver *driver);
ag_warm_phase ag_warm_driver_phase(const ag_warm_driver *driver);
/* Owner-thread diagnostic only; does not consume events or authorize a retry. */
ag_warm_failure ag_warm_driver_failure(const ag_warm_driver *driver);
/* Disconnect is thread-safe and sticky. Only pump mutates the controller. */
void ag_warm_driver_disconnected(ag_warm_driver *driver);

/*1=copied to this finite queue,0=rejected/closed/full. Successful copy confers
 * no authority. Foreign/malformed/stale-epoch views do not advance state.
 * Overflow is sticky UNKNOWN on next owner pump; records are never overwritten.
 */
int ag_warm_driver_admission(ag_warm_driver *driver,uint64_t epoch,
    const ag_csp_admission_view *view);
int ag_warm_driver_running(ag_warm_driver *driver,uint64_t epoch,
    const ag_csp_running_view *view);
int ag_warm_driver_status(ag_warm_driver *driver,uint64_t epoch,
    const ag_csp_status_reply_view *view);
#endif
