#ifndef AG_CSP_RUNNING_MESSAGE_H
#define AG_CSP_RUNNING_MESSAGE_H

#include "csp-registration-message.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Owned-data projection only: no transport, registration, ACK or authority.
 * The two incoming variants share a 16-byte ARM32 decoded layout containing
 * separate name and forwarded-argument string views. This portable record is
 * not that pointer image. A message contains neither an event-name token nor
 * the three strings used by register_ok.
 */
extern const ag_csp_message_descriptor ag_csp_notify_running_descriptor;
extern const ag_csp_message_descriptor ag_csp_directed_running_descriptor;

#define AG_CSP_RUNNING_ARGUMENT_MAX_BYTES 255u /* Our bound, not a vendor limit. */

typedef struct {
    size_t length;
    uint8_t bytes[AG_CSP_RUNNING_ARGUMENT_MAX_BYTES + 1u];
} ag_csp_running_argument;

typedef struct {
    ag_csp_msg_meta metadata;
    const uint32_t *transport_words;
    size_t transport_word_count;
    ag_csp_string_view application;
    ag_csp_string_view argument;
} ag_csp_running_view;

typedef struct {
    ag_csp_msg_meta metadata;
    uint32_t transport_words[AG_CSP_TRANSPORT_WORDS];
    ag_csp_register_name application;
    ag_csp_running_argument argument;
} ag_csp_owned_running;

/* Copies only exact Notify(class1) or directed Reply(class2) OnRunning metadata
 * addressed to the complete own name. The argument may be empty; its bytes have
 * no imposed success meaning. The service word is runtime data, not identity.
 * Caller-provided views must be readable for their declared lengths throughout
 * this call. No borrowed pointers survive. Output is unchanged on rejection.
 * Success observes an own-name lifecycle message only: it does not authenticate
 * the sender, establish admission/focus, or correlate a connection/generation.
 */
int ag_csp_running_copy(ag_csp_owned_running *out,
                        const ag_csp_register_name *own_register_name,
                        const ag_csp_running_view *view);

#ifdef __cplusplus
}
#endif

#endif
