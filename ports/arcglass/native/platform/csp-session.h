#ifndef AG_CSP_SESSION_H
#define AG_CSP_SESSION_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Offline executor for trusted MOCK callbacks only. There is no native binding,
 * loader, socket, provider address, registration or send API in this component.
 * Mock entry assertion is test provenance, never authentication or permission
 * to call native code. A future binding requires a separately validated actual
 * own-entry guard, exact ARM32 profile/dependencies and supervised worker.
 */
#define AG_CSP_SESSION_NATIVE_ENABLED 0

/* Natural pointer-containing target types. On ARM32 the implementation asserts
 * every offset and size against the saved consumed parameter images. On a
 * 64-bit host these are logical MOCK inputs, NOT vendor ABI parameter images.
 * Unknown timeout/listener types are deliberately not callable declarations:
 * only null values are supplied. Handles and server addresses remain opaque.
 */
typedef struct {
    void *server;
    void *optional_client;
    void *user_data;
    uint32_t receive_buffer_bytes;
    const void *timeout_function_null;
} ag_csp_session_module_params;

typedef struct {
    const char *name;
    int32_t name_length;
    uint8_t mode;
    uint8_t zero_padding[3];
    void *user_data;
    uint32_t ignored_zero_word;
    uint32_t send_buffer_bytes;
    const void *listener_null;
} ag_csp_session_service_params;

typedef enum {
    AG_CSP_SESSION_MOCKED_OWN_ENTRY_REJECTED = 0,
    AG_CSP_SESSION_MOCKED_OWN_ENTRY_ASSERTED = 1
} ag_csp_session_mocked_entry;

/* Our injected MOCK interface, with the external register arguments/results
 * projected from the exact saved facades. It is not a vendor header or binder.
 * Opaque wrapper pointers must never be dereferenced, freed or copied as C++
 * objects. No context argument is inserted into the facade projections.
 */
typedef struct {
    ag_csp_session_mocked_entry (*assert_mocked_own_entry)(void);
    void *(*tcp_create)(const char *uri); /* kmqPOSIXSimpleTcpCreate */
    void *(*tcp_get_server)(const void *tcp); /* kmqPOSIXSimpleTcpGetKmqServer */
    void *(*module_create)(const ag_csp_session_module_params *params);
    int32_t (*module_start)(const void *module); /* frameStartKmqIOModule */
    void *(*service_create)(const ag_csp_session_service_params *params);
    int32_t (*service_start)(const void *service, const void *module);
    int32_t (*service_stop)(const void *service); /* frameStopKmqIOService */
    int32_t (*module_stop)(const void *module); /* frameStopKmqIOModule */
} ag_csp_session_mock_ops;

typedef enum {
    AG_CSP_SESSION_NOT_ATTEMPTED = 0,
    AG_CSP_SESSION_MOCKED_ENTRY_ASSERTION,
    AG_CSP_SESSION_TCP_CREATE,
    AG_CSP_SESSION_TCP_GET_SERVER,
    AG_CSP_SESSION_MODULE_CREATE,
    AG_CSP_SESSION_MODULE_START,
    AG_CSP_SESSION_SERVICE_CREATE,
    AG_CSP_SESSION_SERVICE_START
} ag_csp_session_phase;

typedef enum {
    AG_CSP_SESSION_BUSY = -5,
    AG_CSP_SESSION_ALREADY_ATTEMPTED = -4,
    AG_CSP_SESSION_INVALID_OPS = -3,
    AG_CSP_SESSION_MOCKED_ENTRY_DENIED = -2,
    AG_CSP_SESSION_OPERATION_FAILED = -1,
    /* Local nonnegative Start return only: NO remote readiness/admission. */
    AG_CSP_SESSION_LOCAL_START_RETURNED = 1
} ag_csp_session_start_status;

typedef enum {
    AG_CSP_SESSION_MOCKED_ONLY = 1
} ag_csp_session_evidence;

typedef struct {
    ag_csp_session_evidence evidence;
    ag_csp_session_start_status status;
    ag_csp_session_phase phase;
    /* Valid only when has_operation_status == 1; factories return pointers. */
    uint8_t has_operation_status;
    int32_t operation_status;
} ag_csp_session_start_result;

typedef enum {
    AG_CSP_SESSION_FINISH_BUSY = -1,
    AG_CSP_SESSION_FINISH_BEFORE_START = 0,
    AG_CSP_SESSION_STOP_ATTEMPTS_RETURNED = 1,
    AG_CSP_SESSION_FINISH_ALREADY_REQUESTED = 2
} ag_csp_session_finish_status;

typedef enum {
    AG_CSP_SESSION_PROCESS_EXIT_REQUIRED = 1
} ag_csp_session_finish_disposition;

typedef struct {
    ag_csp_session_evidence evidence;
    ag_csp_session_finish_disposition disposition;
    ag_csp_session_finish_status status;
    uint8_t service_stop_attempted;
    uint8_t service_stop_returned;
    int32_t service_stop_status;
    uint8_t module_stop_attempted;
    uint8_t module_stop_returned;
    int32_t module_stop_status;
} ag_csp_session_finish_result;

/* Exactly one start attempt per process, even after invalid ops, denied mock
 * assertion or failure. No reset/retry. All ops are required and checked before
 * ANY callback. Mock own-entry must return exactly MOCKED_OWN_ENTRY_ASSERTED
 * before the first facade callback. Ops are copied and retained internally.
 * Fixed inputs: explicit 127.0.0.1:12321, borrowed server; module 81720-byte
 * receive buffer and three optional nulls; appmanager length 10, subscription
 * mode 3, zero padding/user data/ignored word, 16384-byte send buffer, no listener.
 * These functions run synchronously on the owned worker; they are not bounded.
 */
ag_csp_session_start_result ag_csp_session_start_mocked(
    const ag_csp_session_mock_ops *ops);

/* One terminal stop attempt: service iff StartService was attempted, then
 * module iff StartModule was attempted, including failed/partial starts. Stop
 * errors do not prevent the next stop attempt. StopService can mask earlier
 * disconnect/stop errors; module Start/Stop and TCP creation/destruction can
 * block. No destroy/unload/free/drain is attempted or implied. All params,
 * callbacks, user state, opaque handles and any future libraries must remain
 * alive for the WHOLE supervised process lifetime, even after zero stop returns.
 * Every result requires process exit; parent supervision is separate. Finishing
 * before start also closes the lifetime. Concurrent/reentrant calls return BUSY
 * without callbacks. A fork is not a fresh worker lifetime; use a new process.
 */
ag_csp_session_finish_result ag_csp_session_finish_mocked(void);

#ifdef __cplusplus
}
#endif

#endif
