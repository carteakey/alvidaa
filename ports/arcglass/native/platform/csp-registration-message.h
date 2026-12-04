#ifndef AG_CSP_REGISTRATION_MESSAGE_H
#define AG_CSP_REGISTRATION_MESSAGE_H

#include "csp-key-message.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Pure owned data. No loader, transport, registration or enrollment operation.
 * The service is appmanager, subscribed to by the real proxy; it is distinct
 * from the independently provisioned application RegisterName.
 */
extern const ag_csp_message_descriptor ag_csp_register_descriptor;
/* Broadcast/fallback Notify remains the existing descriptor name. */
extern const ag_csp_message_descriptor ag_csp_admission_descriptor;
/* Installed destination transport receives directed ReplyAppEventMessage. */
extern const ag_csp_message_descriptor ag_csp_directed_admission_descriptor;

typedef struct {
    ag_csp_register_name application;
    uint8_t flag; /* Ordinary constructor:0; explicit supervised constructor:1. */
    ag_csp_msg_meta metadata;
    uint32_t message_ids[2];
    uint32_t transport_words[AG_CSP_TRANSPORT_WORDS];
} ag_csp_register_request;

/* Portable separate views, not the native ARM32 24-byte pointer image. */
typedef struct {
    const void *bytes;
    size_t length;
} ag_csp_string_view;

typedef struct {
    ag_csp_msg_meta metadata;
    const uint32_t *transport_words;
    size_t transport_word_count;
    ag_csp_string_view source;
    ag_csp_string_view application;
    ag_csp_string_view event;
} ag_csp_admission_view;

typedef struct {
    ag_csp_msg_meta metadata;
    uint32_t transport_words[AG_CSP_TRANSPORT_WORDS];
    ag_csp_register_name source;
    ag_csp_register_name application;
    ag_csp_register_name event;
} ag_csp_owned_admission;

typedef enum {
    AG_CSP_ADMISSION_INVALID = -1,
    AG_CSP_ADMISSION_UNCONFIRMED = 0,
    AG_CSP_ADMISSION_ACCEPTED = 1
} ag_csp_admission_status;

/* Owns the name without self-pointers, so the result can be copied by value.
 * This is not the vendor's 9-byte ARM32 POD. No pointer-image adapter or
 * unregister emission is supplied. Output is unchanged on rejection.
 */
int ag_csp_register_request_make(ag_csp_register_request *out,
                                 const void *own_name, size_t own_name_length);

#define AG_CSP_SUPERVISED_NAME_MAX_BYTES 63u /* Our independent own-name limit. */

/* Explicit data-only flag1 candidate, restricted to arcglass.native.<suffix>,
 * with a nonempty suffix of lowercase ASCII letters, digits, '-', '_' or '.'.
 * The reviewed server accepts fresh flag1; this is not the SDK C++ reRegisterApp
 * helper (which requires prior register_ok), nor proof of watcher commitment.
 * Background profile, strictly dropped supervised worker, fresh connection,
 * cache warming/ordered status and producer/cleanup policy are caller concerns.
 * This constructs no transport operation or registration authority. Output is
 * unchanged on rejection. The ordinary constructor above remains flag0.
 */
int ag_csp_supervised_register_request_make(ag_csp_register_request *out,
                                            const void *own_name,
                                            size_t own_name_length);

/* ACCEPTED recognizes only ('apm', exact own name, 'register_ok') with either
 * exact NotifyAppEventMessage/class1 or ReplyAppEventMessage/class2 metadata.
 * The manager chooses Reply when the destination transport is installed and
 * Notify otherwise; asynchronous admission can race initial route installation.
 * All borrowed bytes are copied before return.
 * It does not authenticate a sender, prove unique enrollment/focus, or correlate
 * a transaction: the event has no registration nonce. Caller connection/pending
 * context remains required. RPC return zero, UI 'failed', timeout and other
 * events are never turned into acceptance or a proved rejection here.
 * Output remains unchanged unless ACCEPTED is returned.
 */
ag_csp_admission_status ag_csp_admission_copy(
    ag_csp_owned_admission *out,
    const ag_csp_register_name *own_register_name,
    const ag_csp_admission_view *view);

#ifdef __cplusplus
}
#endif

#endif
