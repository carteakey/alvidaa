#ifndef AG_CSP_UNREGISTER_MESSAGE_H
#define AG_CSP_UNREGISTER_MESSAGE_H

#include "csp-key-message.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact-firmware owned data only: no loader, sender, registration or release.
 * There is no wire acknowledgment decoder in this component. Constructing or
 * sending this command does not prove manager completion; the SDK's internal
 * unRegisterFinished condition signal is not an acknowledgment of this packet.
 */
#define AG_CSP_UNREGISTER_NAME_MAX 63u
#define AG_CSP_UNREGISTER_DECODED_BYTES 9u
extern const ag_csp_message_descriptor ag_csp_unregister_descriptor;

typedef struct {
    ag_csp_register_name application;
    uint8_t flag; /* Canonical zero. Server removal uses only the name. */
    ag_csp_msg_meta metadata;
    uint32_t message_ids[2];
    /* The actual generated proxy supplies NULL transport, so there is no
     * fabricated seven-word non-NULL transport record in this request. */
} ag_csp_unregister_request;

/* Only arcglass.native.<nonempty safe suffix>, lowercase letters, digits,
 * '-', '_' and '.', at most63 bytes. No independent target or flag argument.
 * Owns its bytes without self-pointers. Initial IDs are both UINT32_MAX.
 * Output remains unchanged on rejection; by-value copies are independent.
 */
int ag_csp_unregister_request_make(ag_csp_unregister_request *out,
    const void *own_name,size_t own_name_length);
int ag_csp_unregister_request_valid(const ag_csp_unregister_request *request);

/* ARM32 LE decoded body, NOT serialized network bytes. Aligned12-byte storage
 * carries a9-byte schema extent: len32 at0,pointer32 at4,flag8 at8. Supply the
 * schema extent9 to an eventual serializer, never sizeof(image). The image
 * borrows request.application.bytes; keep request alive and unmoved through
 * serialization, and rebuild the image after copying/moving the owned request.
 * Return1=made,-1=invalid,-2=unsupported architecture. No vendor code is called.
 */
typedef union { uint32_t alignment[3];uint8_t bytes[12]; } ag_csp_unregister_request_image;
int ag_csp_unregister_request_image_make(ag_csp_unregister_request_image *out,
    const ag_csp_unregister_request *request);

#ifdef __cplusplus
}
#endif
#endif
