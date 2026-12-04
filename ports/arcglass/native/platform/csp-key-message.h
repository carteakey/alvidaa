#ifndef AG_CSP_KEY_MESSAGE_H
#define AG_CSP_KEY_MESSAGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Owned-data codec only: no provider loading, registration, transport or ack I/O.
 * Matching a name/message does not authenticate enrollment, focus or the sender.
 * These are our portable records, not vendor C++ types or a native Notify image.
 */
#define AG_CSP_NAME_MAX_BYTES 255u /* Our copy bound, not a vendor name limit. */
#define AG_CSP_KEY_BYTES 68u
#define AG_CSP_TRANSPORT_WORDS 7u

typedef struct {
    size_t length;
    uint8_t bytes[AG_CSP_NAME_MAX_BYTES + 1u];
} ag_csp_register_name;

typedef struct {
    uint32_t service_word;
    uint32_t interface_word;
    uint32_t message_word;
    uint8_t message_class;
} ag_csp_msg_meta;

typedef struct {
    uint32_t interface_word;
    uint32_t message_word;
    uint8_t message_class;
    const char *schema_export_name;
} ag_csp_message_descriptor;

/* Borrowed constants naming vendor exports; no vendor table bytes are embedded. */
extern const ag_csp_message_descriptor ag_csp_notify_key_descriptor;
/* Directed incoming ReplyAppKeyEvent; distinct from outgoing CmdKeyEventResp. */
extern const ag_csp_message_descriptor ag_csp_directed_key_descriptor;
extern const ag_csp_message_descriptor ag_csp_reply_key_descriptor;

typedef union {
    uint32_t alignment_words[AG_CSP_KEY_BYTES / 4u];
    uint8_t bytes[AG_CSP_KEY_BYTES];
} ag_csp_key_storage;

/* All borrowed views must be readable for their declared extents during copy.
 * Notify(class1) and directed Reply(class2) share the verified decoded name+key
 * layout. Key bytes are the decoded ARM32 little-endian 68-byte key storage. Keeping
 * name separate avoids pretending a host pointer fits the native 76-byte image.
 */
typedef struct {
    ag_csp_msg_meta metadata;
    const uint32_t *transport_words;
    size_t transport_word_count;
    const void *name_bytes;
    size_t name_length;
    const void *key_bytes;
    size_t key_length;
} ag_csp_key_view;

typedef struct {
    ag_csp_register_name application;
    ag_csp_msg_meta metadata;
    uint32_t transport_words[AG_CSP_TRANSPORT_WORDS];
    ag_csp_key_storage key;
} ag_csp_owned_key;

typedef union {
    uint32_t alignment_words[2];
    uint8_t bytes[8];
} ag_csp_key_reply_payload;

typedef struct {
    ag_csp_msg_meta metadata;
    uint32_t message_ids[2]; /* Transport output IDs; not the key event ID. */
    uint32_t transport_words[AG_CSP_TRANSPORT_WORDS];
    /* Decoded ARM32 little-endian POD, not a serialized network message. */
    ag_csp_key_reply_payload payload;
} ag_csp_key_reply;

typedef enum {
    AG_CSP_KEY_HANDLED = 0,
    AG_CSP_KEY_UNHANDLED = 1
} ag_csp_key_result;

typedef enum {
    AG_CSP_REPLY_INVALID = -1,
    AG_CSP_REPLY_SUPPRESSED = 0,
    AG_CSP_REPLY_READY = 1
} ag_csp_reply_status;

/* Exact byte names, including embedded NULs, are compared by length and content.
 * A convenience trailing NUL is owned but never participates in comparison.
 * Functions leave their output unchanged on rejection or reply suppression.
 */
int ag_csp_register_name_copy(ag_csp_register_name *out,
                              const void *bytes, size_t length);
int ag_csp_key_copy(ag_csp_owned_key *out,
                    const ag_csp_register_name *own_register_name,
                    const ag_csp_key_view *view);

/* Both incoming forms use the same response policy. Original unsigned
 * correlation is raw key+0x18; state/type is raw key+4.
 * Suppress only numeric state 5. Accept only signed result 0/1, without UI flag
 * conversion. READY only constructs data; it neither sends nor acknowledges.
 */
ag_csp_reply_status ag_csp_key_reply_make(ag_csp_key_reply *out,
                                         const ag_csp_owned_key *key,
                                         int32_t result);

#ifdef __cplusplus
}
#endif

#endif
