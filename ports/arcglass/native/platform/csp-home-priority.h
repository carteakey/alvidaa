#ifndef AG_CSP_HOME_PRIORITY_H
#define AG_CSP_HOME_PRIORITY_H

#include "csp-key-message.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact-firmware owned DATA only. No connection, sender, registration, priority
 * ownership, native input or completion barrier is provided by this component.
 * Runtime use must establish own admission and safe request/clear/exit ordering
 * separately. A constructed clear is not evidence that the manager processed it.
 */
#define AG_CSP_HOME_NAME_MAX 63u
#define AG_CSP_HOME_JSON_MAX 160u
#define AG_CSP_HOME_EVENT_DECODED_BYTES 24u
extern const ag_csp_message_descriptor ag_csp_home_priority_descriptor;

typedef enum {
    AG_CSP_HOME_PRIORITY_REQUEST = 1,
    AG_CSP_HOME_PRIORITY_CLEAR = 2
} ag_csp_home_priority_action;

typedef struct {
    ag_csp_register_name source;
    char destination[4]; /* Always "apm"; never the identity we claim. */
    char json[AG_CSP_HOME_JSON_MAX + 1u];
    uint32_t json_length;
    ag_csp_home_priority_action action;
    ag_csp_msg_meta metadata;
    uint32_t message_ids[2];
    uint32_t transport_words[AG_CSP_TRANSPORT_WORDS];
} ag_csp_home_priority_message;

/* Restrict our own-name namespace to arcglass.native.<nonempty safe suffix>.
 * Name length is explicit; NUL, quotes, escapes and other app names reject.
 * No independent source/appid/target/key/priority argument exists: source and
 * JSON appid are identical, destination is apm, requested set is HOME0xf005 only,
 * priority0. There are no SOURCE/power/volume requests. Output owns its bytes,
 * has no self-pointers and stays unchanged on rejection.
 */
int ag_csp_home_priority_make(ag_csp_home_priority_message *out,
    const void *own_name, size_t own_name_length, ag_csp_home_priority_action action);
/* Check all owned fields against the narrow canonical request/clear shape.
 * This validates data only, never platform admission or key ownership.
 */
int ag_csp_home_priority_valid(const ag_csp_home_priority_message *message);

/* Borrowed ARM32 little-endian decoded image, NOT network serialization. Keep
 * the complete message alive and unmoved through eventual serialization. Copying
 * an image does not rebind its pointers to a copied message. Rebuild after moving
 * the message. All other architectures return -2 without modifying output.
 * Return1=copied,-1=invalid,-2=unsupported. No vendor code is called.
 */
typedef union { uint32_t alignment[6]; uint8_t bytes[24]; } ag_csp_home_priority_image;
int ag_csp_home_priority_image_make(ag_csp_home_priority_image *out,
    const ag_csp_home_priority_message *message);

#ifdef __cplusplus
}
#endif
#endif
