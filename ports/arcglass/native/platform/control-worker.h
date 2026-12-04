#ifndef ARCGLASS_CONTROL_WORKER_H
#define ARCGLASS_CONTROL_WORKER_H

#include "control-client.h"

typedef struct ag_control_worker ag_control_worker;

#define AG_CONTROL_WORKER_STACK_BYTES ((size_t)256u * 1024u)

/* One dedicated pthread, one immutable request and one retained completion.
 * Create/destroy belong to management/teardown, never input/render callbacks.
 * Creation copies validated config and creates only an owned nonblocking wake
 * pipe and worker thread with an explicit256KiB stack request (default guard
 * retained; host runtime may round/add bookkeeping). Constructor fails if that
 * stack setting is not accepted. No connection/file/
 * provider operation is performed. Actual TV memory remains unvalidated.
 * No callback or pointer into the owner runtime is retained.
 */
ag_control_worker *ag_control_worker_create(const ag_control_client_config *config);

/* Single-owner, nonblocking mailbox operations use pthread_mutex_trylock and
 * return false if temporarily contended, stopped or busy. No heap/socket work
 * occurs on this path. A successful submit owns a value copy until result is
 * taken; requests are never coalesced, replaced or retried. Tokens must strictly
 * increase for this worker lifetime so a late cancellation cannot target a new
 * request. False submit leaves ownership with the caller and performs no send.
 * Input/output extents must be valid and must not alias worker storage.
 */
bool ag_control_worker_submit(ag_control_worker *worker, const ag_control_request *request);
bool ag_control_worker_take_result(ag_control_worker *worker, ag_control_client_result *out);

/* Best effort cancellation of this exact outstanding token. An operation may
 * already have executed; client result distinguishes pre-send failure from
 * UNCERTAIN after a full frame. A completed result is not rewritten by cancel.
 * Notification is a bounded nonblocking pipe write; no file/socket wait.
 * Cancel may return false on a failed notification after its flag was set;
 * retrying the same outstanding token attempts notification again.
 * Stop atomically prevents further submissions and requests cancellation. It
 * may return false if the wake write was interrupted; the stop flag is still
 * set. A management destroy retries notification before joining.
 */
bool ag_control_worker_cancel(ag_control_worker *worker, uint64_t token);
bool ag_control_worker_request_stop(ag_control_worker *worker);
bool ag_control_worker_is_exited(const ag_control_worker *worker);

/* Blocking management-only stop/join. Thread-exited observation is not proof
 * pthread_join cannot schedule/wait. No descriptors/storage are closed/freed
 * until join succeeds; false leaves the stopped object owned by the caller.
 * Client quiescence/join does NOT establish server-backend drain or reversal.
 * All owner calls must cease before destroy; no concurrent destruction/reuse.
 */
bool ag_control_worker_destroy(ag_control_worker *worker);

#endif
