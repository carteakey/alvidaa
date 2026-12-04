#include "csp-running-message.h"

#include <string.h>

const ag_csp_message_descriptor ag_csp_notify_running_descriptor = {
    UINT32_C(0x1ccd7774), UINT32_C(0x28671248), 1,
    "__csp_EndianTable_appmanagerMsgNotifyAppOnRunning_t"
};
const ag_csp_message_descriptor ag_csp_directed_running_descriptor = {
    UINT32_C(0x1ccd7774), UINT32_C(0x2867125d), 2,
    "__csp_EndianTable_appmanagerMsgReplyAppOnRunning_t"
};

static int running_metadata(const ag_csp_msg_meta *meta) {
    return meta->interface_word == ag_csp_notify_running_descriptor.interface_word &&
           ((meta->message_word == ag_csp_notify_running_descriptor.message_word &&
             meta->message_class == ag_csp_notify_running_descriptor.message_class) ||
            (meta->message_word == ag_csp_directed_running_descriptor.message_word &&
             meta->message_class == ag_csp_directed_running_descriptor.message_class));
}

int ag_csp_running_copy(ag_csp_owned_running *out,
                        const ag_csp_register_name *own_register_name,
                        const ag_csp_running_view *view) {
    ag_csp_owned_running copied;
    if (!out || !own_register_name || !own_register_name->length ||
        own_register_name->length > AG_CSP_NAME_MAX_BYTES || !view ||
        !running_metadata(&view->metadata) || !view->application.bytes ||
        view->application.length != own_register_name->length ||
        view->argument.length > AG_CSP_RUNNING_ARGUMENT_MAX_BYTES ||
        (view->argument.length && !view->argument.bytes) ||
        !view->transport_words ||
        view->transport_word_count != AG_CSP_TRANSPORT_WORDS)
        return 0;
    if (memcmp(view->application.bytes, own_register_name->bytes,
               own_register_name->length)) return 0;

    memset(&copied, 0, sizeof(copied));
    copied.metadata.service_word = view->metadata.service_word;
    copied.metadata.interface_word = view->metadata.interface_word;
    copied.metadata.message_word = view->metadata.message_word;
    copied.metadata.message_class = view->metadata.message_class;
    memcpy(copied.transport_words, view->transport_words,
           sizeof(copied.transport_words));
    copied.application.length = own_register_name->length;
    memcpy(copied.application.bytes, view->application.bytes,
           view->application.length);
    copied.argument.length = view->argument.length;
    if (view->argument.length)
        memcpy(copied.argument.bytes, view->argument.bytes, view->argument.length);
    *out = copied;
    return 1;
}
