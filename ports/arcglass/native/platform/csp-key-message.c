#include "csp-key-message.h"

#include <limits.h>
#include <string.h>

_Static_assert(CHAR_BIT == 8, "The decoded profile requires 8-bit bytes");
_Static_assert(sizeof(uint32_t) == 4 && sizeof(int32_t) == 4,
               "The decoded profile requires 32-bit scalar words");
_Static_assert(sizeof(ag_csp_key_storage) == 68, "Key storage extent");
_Static_assert(sizeof(ag_csp_key_reply_payload) == 8, "Response POD extent");
_Static_assert(_Alignof(ag_csp_key_storage) >= 4, "Key storage alignment");
_Static_assert(_Alignof(ag_csp_key_reply_payload) >= 4, "Response alignment");
_Static_assert(sizeof(ag_csp_msg_meta) == 16, "Own metadata image extent");
_Static_assert(offsetof(ag_csp_msg_meta, message_class) == 12,
               "Own metadata class offset");
_Static_assert(offsetof(ag_csp_key_reply, message_ids) % 4 == 0 &&
               offsetof(ag_csp_key_reply, transport_words) % 4 == 0 &&
               offsetof(ag_csp_key_reply, payload) % 4 == 0,
               "Reply POD, metadata and IDs need word alignment");

const ag_csp_message_descriptor ag_csp_notify_key_descriptor = {
    UINT32_C(0x1ccd7774), UINT32_C(0x28671258), 1,
    "__csp_EndianTable_appmanagerMsgNotifyAppKeyEvent_t"
};
const ag_csp_message_descriptor ag_csp_directed_key_descriptor = {
    UINT32_C(0x1ccd7774), UINT32_C(0x2867126d), 2,
    "__csp_EndianTable_appmanagerMsgReplyAppKeyEvent_t"
};
const ag_csp_message_descriptor ag_csp_reply_key_descriptor = {
    UINT32_C(0x1ccd7773), UINT32_C(0x28671246), 0,
    "__csp_EndianTable_appmanagerMsgCmdKeyEventResp_t"
};

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_le32(uint8_t *p, uint32_t word) {
    p[0] = (uint8_t)word;
    p[1] = (uint8_t)(word >> 8);
    p[2] = (uint8_t)(word >> 16);
    p[3] = (uint8_t)(word >> 24);
}

static int valid_name(const ag_csp_register_name *name) {
    return name && name->length > 0 &&
           name->length <= AG_CSP_NAME_MAX_BYTES;
}

static int key_metadata(const ag_csp_msg_meta *meta) {
    return meta->interface_word == ag_csp_notify_key_descriptor.interface_word &&
           ((meta->message_word == ag_csp_notify_key_descriptor.message_word &&
             meta->message_class == ag_csp_notify_key_descriptor.message_class) ||
            (meta->message_word == ag_csp_directed_key_descriptor.message_word &&
             meta->message_class == ag_csp_directed_key_descriptor.message_class));
    /* service_word varies at runtime; it is copied, not authenticated here. */
}

int ag_csp_register_name_copy(ag_csp_register_name *out,
                              const void *bytes, size_t length) {
    ag_csp_register_name copied;
    if (!out || !bytes || !length || length > AG_CSP_NAME_MAX_BYTES) return 0;
    memset(&copied, 0, sizeof(copied));
    copied.length = length;
    memcpy(copied.bytes, bytes, length);
    *out = copied;
    return 1;
}

int ag_csp_key_copy(ag_csp_owned_key *out,
                    const ag_csp_register_name *own_register_name,
                    const ag_csp_key_view *view) {
    ag_csp_owned_key copied;
    if (!out || !valid_name(own_register_name) || !view ||
        !key_metadata(&view->metadata) || !view->name_bytes ||
        view->name_length != own_register_name->length ||
        !view->key_bytes || view->key_length != AG_CSP_KEY_BYTES ||
        !view->transport_words ||
        view->transport_word_count != AG_CSP_TRANSPORT_WORDS) return 0;
    if (memcmp(view->name_bytes, own_register_name->bytes,
               own_register_name->length)) return 0;

    memset(&copied, 0, sizeof(copied));
    copied.application.length = own_register_name->length;
    memcpy(copied.application.bytes, view->name_bytes, view->name_length);
    copied.metadata.service_word = view->metadata.service_word;
    copied.metadata.interface_word = view->metadata.interface_word;
    copied.metadata.message_word = view->metadata.message_word;
    copied.metadata.message_class = view->metadata.message_class;
    memcpy(copied.transport_words, view->transport_words,
           sizeof(copied.transport_words));
    memcpy(copied.key.bytes, view->key_bytes, sizeof(copied.key.bytes));
    *out = copied;
    return 1;
}

ag_csp_reply_status ag_csp_key_reply_make(ag_csp_key_reply *out,
                                         const ag_csp_owned_key *key,
                                         int32_t result) {
    ag_csp_key_reply reply;
    if (!out || !key || !valid_name(&key->application) ||
        !key_metadata(&key->metadata) ||
        (result != AG_CSP_KEY_HANDLED && result != AG_CSP_KEY_UNHANDLED))
        return AG_CSP_REPLY_INVALID;
    if (read_le32(key->key.bytes + 4) == UINT32_C(5))
        return AG_CSP_REPLY_SUPPRESSED;

    memset(&reply, 0, sizeof(reply));
    reply.metadata.service_word = UINT32_MAX;
    reply.metadata.interface_word = ag_csp_reply_key_descriptor.interface_word;
    reply.metadata.message_word = ag_csp_reply_key_descriptor.message_word;
    reply.metadata.message_class = ag_csp_reply_key_descriptor.message_class;
    reply.message_ids[0] = reply.message_ids[1] = UINT32_MAX;
    for (size_t i = 0; i < AG_CSP_TRANSPORT_WORDS; ++i)
        reply.transport_words[i] = UINT32_MAX;
    reply.transport_words[2] = 0;
    write_le32(reply.payload.bytes, read_le32(key->key.bytes + 0x18));
    write_le32(reply.payload.bytes + 4, (uint32_t)result);
    *out = reply;
    return AG_CSP_REPLY_READY;
}
