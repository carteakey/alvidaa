#include "csp-session.h"

#include <stddef.h>
#include <stdatomic.h>

/* Exact saved ARM32 consumed layouts, never asserted as host ABI equivalence. */
#if defined(__arm__)
_Static_assert(UINTPTR_MAX == UINT32_MAX, "CSP target requires ARM32 pointers");
_Static_assert(sizeof(int32_t) == 4 && sizeof(uint32_t) == 4, "CSP words");
#define AG_OFFSET(type, field, value) \
    _Static_assert(offsetof(type, field) == value, "CSP offset: " #field)
AG_OFFSET(ag_csp_session_module_params, server, 0);
AG_OFFSET(ag_csp_session_module_params, optional_client, 4);
AG_OFFSET(ag_csp_session_module_params, user_data, 8);
AG_OFFSET(ag_csp_session_module_params, receive_buffer_bytes, 12);
AG_OFFSET(ag_csp_session_module_params, timeout_function_null, 16);
_Static_assert(sizeof(ag_csp_session_module_params) == 20, "CSP module size");
AG_OFFSET(ag_csp_session_service_params, name, 0);
AG_OFFSET(ag_csp_session_service_params, name_length, 4);
AG_OFFSET(ag_csp_session_service_params, mode, 8);
AG_OFFSET(ag_csp_session_service_params, zero_padding, 9);
AG_OFFSET(ag_csp_session_service_params, user_data, 12);
AG_OFFSET(ag_csp_session_service_params, ignored_zero_word, 16);
AG_OFFSET(ag_csp_session_service_params, send_buffer_bytes, 20);
AG_OFFSET(ag_csp_session_service_params, listener_null, 24);
_Static_assert(sizeof(ag_csp_session_service_params) == 28, "CSP service size");
#undef AG_OFFSET
#endif

/* No caller-owned session storage/reset can create another process attempt. */
static atomic_flag in_operation = ATOMIC_FLAG_INIT;
static struct {
    uint8_t attempted, finished, module_start_attempted, service_start_attempted;
    ag_csp_session_mock_ops ops;
    void *tcp, *server, *module, *service;
    ag_csp_session_module_params module_params;
    ag_csp_session_service_params service_params;
    ag_csp_session_finish_result finish;
} session;

static int complete_ops(const ag_csp_session_mock_ops *ops) {
    return ops && ops->assert_mocked_own_entry && ops->tcp_create &&
        ops->tcp_get_server && ops->module_create && ops->module_start &&
        ops->service_create && ops->service_start && ops->service_stop &&
        ops->module_stop;
}

ag_csp_session_start_result ag_csp_session_start_mocked(
    const ag_csp_session_mock_ops *ops) {
    ag_csp_session_start_result r = {
        .evidence = AG_CSP_SESSION_MOCKED_ONLY,
        .status = AG_CSP_SESSION_BUSY,
        .phase = AG_CSP_SESSION_NOT_ATTEMPTED
    };
    if (atomic_flag_test_and_set_explicit(&in_operation, memory_order_acquire))
        return r;
    if (session.attempted || session.finished) {
        r.status = AG_CSP_SESSION_ALREADY_ATTEMPTED;
        goto done;
    }
    session.attempted = 1;
    r.status = AG_CSP_SESSION_INVALID_OPS;
    if (!complete_ops(ops)) goto done;
    session.ops = *ops;
    r.phase = AG_CSP_SESSION_MOCKED_ENTRY_ASSERTION;
    r.status = AG_CSP_SESSION_MOCKED_ENTRY_DENIED;
    if (session.ops.assert_mocked_own_entry() !=
        AG_CSP_SESSION_MOCKED_OWN_ENTRY_ASSERTED) goto done;

    r.status = AG_CSP_SESSION_OPERATION_FAILED;
    r.phase = AG_CSP_SESSION_TCP_CREATE;
    session.tcp = session.ops.tcp_create("127.0.0.1:12321");
    if (!session.tcp) goto done;
    r.phase = AG_CSP_SESSION_TCP_GET_SERVER;
    session.server = session.ops.tcp_get_server(session.tcp);
    if (!session.server) goto done;
    session.module_params = (ag_csp_session_module_params){
        .server = session.server, .receive_buffer_bytes = 81720
    };
    r.phase = AG_CSP_SESSION_MODULE_CREATE;
    session.module = session.ops.module_create(&session.module_params);
    if (!session.module) goto done;
    r.phase = AG_CSP_SESSION_MODULE_START;
    session.module_start_attempted = 1;
    r.has_operation_status = 1;
    r.operation_status = session.ops.module_start(session.module);
    if (r.operation_status < 0) goto done;
    r.has_operation_status = 0;
    r.operation_status = 0;
    session.service_params = (ag_csp_session_service_params){
        .name = "appmanager", .name_length = 10, .mode = 3,
        .send_buffer_bytes = 16384
    };
    r.phase = AG_CSP_SESSION_SERVICE_CREATE;
    session.service = session.ops.service_create(&session.service_params);
    if (!session.service) goto done;
    r.phase = AG_CSP_SESSION_SERVICE_START;
    session.service_start_attempted = 1;
    r.has_operation_status = 1;
    r.operation_status = session.ops.service_start(session.service, session.module);
    if (r.operation_status < 0) goto done;
    r.status = AG_CSP_SESSION_LOCAL_START_RETURNED;
done:
    atomic_flag_clear_explicit(&in_operation, memory_order_release);
    return r;
}

ag_csp_session_finish_result ag_csp_session_finish_mocked(void) {
    ag_csp_session_finish_result r = {
        .evidence = AG_CSP_SESSION_MOCKED_ONLY,
        .disposition = AG_CSP_SESSION_PROCESS_EXIT_REQUIRED,
        .status = AG_CSP_SESSION_FINISH_BUSY
    };
    if (atomic_flag_test_and_set_explicit(&in_operation, memory_order_acquire))
        return r;
    if (session.finished) {
        r = session.finish;
        r.status = AG_CSP_SESSION_FINISH_ALREADY_REQUESTED;
        goto done;
    }
    session.finished = 1;
    r.status = session.attempted ? AG_CSP_SESSION_STOP_ATTEMPTS_RETURNED :
        AG_CSP_SESSION_FINISH_BEFORE_START;
    if (session.service_start_attempted) {
        r.service_stop_attempted = 1;
        r.service_stop_status = session.ops.service_stop(session.service);
        r.service_stop_returned = 1;
    }
    if (session.module_start_attempted) {
        r.module_stop_attempted = 1;
        r.module_stop_status = session.ops.module_stop(session.module);
        r.module_stop_returned = 1;
    }
    session.finish = r;
done:
    atomic_flag_clear_explicit(&in_operation, memory_order_release);
    return r;
}
