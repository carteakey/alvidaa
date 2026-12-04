#ifndef AG_CSP_STATUS_MESSAGE_H
#define AG_CSP_STATUS_MESSAGE_H

#include "csp-registration-message.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Owned data only: no sender, registration, status query or completion barrier.
 * Source evidence is exact-firmware. Requester and target are always the same
 * arcglass.native.<safe suffix> name; there is no arbitrary-app query argument.
 */
#define AG_CSP_STATUS_NAME_MAX 63u
#define AG_CSP_STATUS_TEXT_MAX 10u
extern const ag_csp_message_descriptor ag_csp_get_status_descriptor;
extern const ag_csp_message_descriptor ag_csp_directed_status_descriptor;

typedef struct {
    ag_csp_register_name application;
    ag_csp_msg_meta metadata;
    uint32_t message_ids[2];
    /* The generated command passes NULL transport. There is deliberately no
     * fabricated non-NULL transport record in this request. */
} ag_csp_status_request;

typedef enum {
    AG_CSP_APP_STATUS_STOPPED = 1,
    AG_CSP_APP_STATUS_STARTED,
    AG_CSP_APP_STATUS_PAUSED,
    AG_CSP_APP_STATUS_RESUMED,
    AG_CSP_APP_STATUS_BACKGROUND,
    AG_CSP_APP_STATUS_FAILED
} ag_csp_app_status;

typedef struct {
    ag_csp_msg_meta metadata;
    const uint32_t *transport_words;
    size_t transport_word_count;
    ag_csp_string_view requester;
    ag_csp_string_view target;
    ag_csp_string_view status;
} ag_csp_status_reply_view;

typedef struct {
    ag_csp_msg_meta metadata;
    uint32_t transport_words[AG_CSP_TRANSPORT_WORDS];
    ag_csp_register_name application; /* Both incoming names matched this. */
    ag_csp_app_status status;
    size_t status_length;
    char status_text[AG_CSP_STATUS_TEXT_MAX + 1u];
} ag_csp_owned_status;

/* Output stays unchanged on rejection. Request owns its bytes, has no internal
 * pointers and may be copied by value. Initial IDs are both UINT32_MAX. */
int ag_csp_status_request_make(ag_csp_status_request *out,
    const void *own_name, size_t own_name_length);
int ag_csp_status_request_valid(const ag_csp_status_request *request);

/* Accept only directed ReplyAppGetStatus, two exact own names and one known
 * literal. Copies all borrowed data before return. A matching reply does not
 * authenticate a sender or prove admission, focus or key ownership. The actual
 * manager builds NEW default MsgIds; it does not echo the query's IDs.
 *
 * Any completion interpretation requires a fresh retained caller session, one
 * outstanding own query, no older query reply, and an independently established
 * same-route order after the final clear. These conditions are not supplied by
 * this codec. Unknown/absent status is never success. Return 1=copied,0=rejected.
 */
int ag_csp_status_reply_copy(ag_csp_owned_status *out,
    const ag_csp_register_name *own_name, const ag_csp_status_reply_view *view);

/* Borrowed ARM32 LE decoded image (two len/pointer views), NOT network bytes.
 * Keep request unmoved and alive through serialization; rebuild after copying.
 * Return 1=made,-1=invalid,-2=unsupported architecture; no vendor code or I/O.
 */
typedef union { uint32_t alignment[4]; uint8_t bytes[16]; } ag_csp_status_request_image;
int ag_csp_status_request_image_make(ag_csp_status_request_image *out,
    const ag_csp_status_request *request);

#ifdef __cplusplus
}
#endif
#endif
