#include "csp-registration-message.h"

#include <string.h>

_Static_assert(_Alignof(ag_csp_register_request) >= 4,
               "Registration request word alignment");
_Static_assert(offsetof(ag_csp_register_request, metadata) % 4 == 0 &&
               offsetof(ag_csp_register_request, message_ids) % 4 == 0 &&
               offsetof(ag_csp_register_request, transport_words) % 4 == 0,
               "Registration metadata and IDs need word alignment");

const ag_csp_message_descriptor ag_csp_register_descriptor = {
    UINT32_C(0x1ccd7773), UINT32_C(0x28671236), 0,
    "__csp_EndianTable_appmanagerMsgCmdRegisterApp_t"
};
const ag_csp_message_descriptor ag_csp_admission_descriptor = {
    UINT32_C(0x1ccd7774), UINT32_C(0x2867125b), 1,
    "__csp_EndianTable_appmanagerMsgNotifyAppEventMessage_t"
};
const ag_csp_message_descriptor ag_csp_directed_admission_descriptor = {
    UINT32_C(0x1ccd7774), UINT32_C(0x28671270), 2,
    "__csp_EndianTable_appmanagerMsgReplyAppEventMessage_t"
};

static int admission_metadata(const ag_csp_msg_meta *metadata) {
    return metadata->interface_word == ag_csp_admission_descriptor.interface_word &&
        ((metadata->message_word == ag_csp_admission_descriptor.message_word &&
          metadata->message_class == ag_csp_admission_descriptor.message_class) ||
         (metadata->message_word == ag_csp_directed_admission_descriptor.message_word &&
          metadata->message_class == ag_csp_directed_admission_descriptor.message_class));
}

static int valid_view(ag_csp_string_view view) {
    return view.length <= AG_CSP_NAME_MAX_BYTES &&
           (view.length == 0 || view.bytes != NULL);
}

static int equal_view(ag_csp_string_view view, const void *bytes, size_t length) {
    return view.length == length && !memcmp(view.bytes, bytes, length);
}

static void copy_meta(ag_csp_msg_meta *out, const ag_csp_msg_meta *in) {
    out->service_word = in->service_word;
    out->interface_word = in->interface_word;
    out->message_word = in->message_word;
    out->message_class = in->message_class;
}

int ag_csp_register_request_make(ag_csp_register_request *out,
                                 const void *own_name, size_t own_name_length) {
    ag_csp_register_request request;
    if (!out) return 0;
    memset(&request, 0, sizeof(request));
    if (!ag_csp_register_name_copy(&request.application, own_name,
                                    own_name_length)) return 0;
    request.flag = 0;
    request.metadata.service_word = UINT32_MAX;
    request.metadata.interface_word = ag_csp_register_descriptor.interface_word;
    request.metadata.message_word = ag_csp_register_descriptor.message_word;
    request.metadata.message_class = ag_csp_register_descriptor.message_class;
    request.message_ids[0] = request.message_ids[1] = UINT32_MAX;
    for (size_t i = 0; i < AG_CSP_TRANSPORT_WORDS; ++i)
        request.transport_words[i] = UINT32_MAX;
    request.transport_words[2] = 0;
    *out = request;
    return 1;
}

int ag_csp_supervised_register_request_make(ag_csp_register_request *out,
                                            const void *own_name,
                                            size_t own_name_length) {
    static const char prefix[] = "arcglass.native.";
    ag_csp_register_request request;
    if (!out || !own_name || own_name_length < sizeof(prefix) ||
        own_name_length > AG_CSP_SUPERVISED_NAME_MAX_BYTES ||
        memcmp(own_name, prefix, sizeof(prefix) - 1u)) return 0;
    const uint8_t *bytes = own_name;
    for (size_t i = sizeof(prefix) - 1u; i < own_name_length; ++i) {
        const uint8_t c = bytes[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_' || c == '.')) return 0;
    }
    if (!ag_csp_register_request_make(&request, own_name, own_name_length)) return 0;
    request.flag = 1;
    *out = request;
    return 1;
}

ag_csp_admission_status ag_csp_admission_copy(
    ag_csp_owned_admission *out,
    const ag_csp_register_name *own_register_name,
    const ag_csp_admission_view *view) {
    ag_csp_owned_admission admission;
    if (!out || !own_register_name || !own_register_name->length ||
        own_register_name->length > AG_CSP_NAME_MAX_BYTES || !view ||
        !view->transport_words ||
        view->transport_word_count != AG_CSP_TRANSPORT_WORDS ||
        !valid_view(view->source) || !valid_view(view->application) ||
        !valid_view(view->event) || !admission_metadata(&view->metadata))
        return AG_CSP_ADMISSION_INVALID;

    if (!equal_view(view->source, "apm", 3) ||
        !equal_view(view->application, own_register_name->bytes,
                    own_register_name->length) ||
        !equal_view(view->event, "register_ok", 11))
        return AG_CSP_ADMISSION_UNCONFIRMED;

    memset(&admission, 0, sizeof(admission));
    copy_meta(&admission.metadata, &view->metadata);
    memcpy(admission.transport_words, view->transport_words,
           sizeof(admission.transport_words));
    /* Positive matching already established nonempty, valid bounded views. */
    if (!ag_csp_register_name_copy(&admission.source, view->source.bytes,
                                    view->source.length) ||
        !ag_csp_register_name_copy(&admission.application, view->application.bytes,
                                    view->application.length) ||
        !ag_csp_register_name_copy(&admission.event, view->event.bytes,
                                    view->event.length))
        return AG_CSP_ADMISSION_INVALID;
    *out = admission;
    return AG_CSP_ADMISSION_ACCEPTED;
}
