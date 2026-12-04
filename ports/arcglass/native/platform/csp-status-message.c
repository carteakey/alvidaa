#include "csp-status-message.h"

#include <string.h>

const ag_csp_message_descriptor ag_csp_get_status_descriptor = {
    UINT32_C(0x1ccd7773), UINT32_C(0x28671247), 0,
    "__csp_EndianTable_appmanagerMsgCmdGetAppStatus_t"
};
const ag_csp_message_descriptor ag_csp_directed_status_descriptor = {
    UINT32_C(0x1ccd7774), UINT32_C(0x28671271), 2,
    "__csp_EndianTable_appmanagerMsgReplyAppGetStatus_t"
};
_Static_assert(sizeof(ag_csp_status_request_image)==16,"Two ARM32 string views");
_Static_assert(_Alignof(ag_csp_status_request_image)>=4,"ARM32 image alignment");

static int own_name_valid(const void *name,size_t length) {
    static const char prefix[]="arcglass.native.";
    if(!name||length<sizeof(prefix)||length>AG_CSP_STATUS_NAME_MAX||
       memcmp(name,prefix,sizeof(prefix)-1))return 0;
    const unsigned char *bytes=name;
    for(size_t i=sizeof(prefix)-1;i<length;i++) {
        const unsigned char c=bytes[i];
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return 0;
    }
    return 1;
}

int ag_csp_status_request_make(ag_csp_status_request *out,
    const void *name,size_t length) {
    if(!out||!own_name_valid(name,length))return 0;
    ag_csp_status_request request;memset(&request,0,sizeof(request));
    if(!ag_csp_register_name_copy(&request.application,name,length))return 0;
    request.metadata.service_word=UINT32_MAX;
    request.metadata.interface_word=ag_csp_get_status_descriptor.interface_word;
    request.metadata.message_word=ag_csp_get_status_descriptor.message_word;
    request.metadata.message_class=ag_csp_get_status_descriptor.message_class;
    request.message_ids[0]=request.message_ids[1]=UINT32_MAX;
    *out=request;return 1;
}

int ag_csp_status_request_valid(const ag_csp_status_request *request) {
    ag_csp_status_request expected;
    if(!request||!ag_csp_status_request_make(&expected,request->application.bytes,
                                           request->application.length))return 0;
    return !memcmp(request->application.bytes,expected.application.bytes,
                   sizeof(expected.application.bytes))&&
        request->metadata.service_word==expected.metadata.service_word&&
        request->metadata.interface_word==expected.metadata.interface_word&&
        request->metadata.message_word==expected.metadata.message_word&&
        request->metadata.message_class==expected.metadata.message_class&&
        !memcmp(request->message_ids,expected.message_ids,sizeof(expected.message_ids));
}

int ag_csp_status_reply_copy(ag_csp_owned_status *out,
    const ag_csp_register_name *own,const ag_csp_status_reply_view *view) {
    static const struct { const char *text;size_t length;ag_csp_app_status value; } known[]={
        {"stopped",7,AG_CSP_APP_STATUS_STOPPED},
        {"started",7,AG_CSP_APP_STATUS_STARTED},
        {"paused",6,AG_CSP_APP_STATUS_PAUSED},
        {"resumed",7,AG_CSP_APP_STATUS_RESUMED},
        {"background",10,AG_CSP_APP_STATUS_BACKGROUND},
        {"failed",6,AG_CSP_APP_STATUS_FAILED}
    };
    if(!out||!own||!own_name_valid(own->bytes,own->length)||!view||
       view->metadata.interface_word!=ag_csp_directed_status_descriptor.interface_word||
       view->metadata.message_word!=ag_csp_directed_status_descriptor.message_word||
       view->metadata.message_class!=ag_csp_directed_status_descriptor.message_class||
       !view->transport_words||view->transport_word_count!=AG_CSP_TRANSPORT_WORDS||
       !view->requester.bytes||view->requester.length!=own->length||
       !view->target.bytes||view->target.length!=own->length||
       !view->status.bytes||!view->status.length||view->status.length>AG_CSP_STATUS_TEXT_MAX)
        return 0;
    if(memcmp(view->requester.bytes,own->bytes,own->length)||
       memcmp(view->target.bytes,own->bytes,own->length))return 0;
    for(size_t i=0;i<sizeof(known)/sizeof(known[0]);i++) {
        if(view->status.length!=known[i].length||
           memcmp(view->status.bytes,known[i].text,known[i].length))continue;
        ag_csp_owned_status copied;memset(&copied,0,sizeof(copied));
        copied.metadata=view->metadata;
        memcpy(copied.transport_words,view->transport_words,sizeof(copied.transport_words));
        if(!ag_csp_register_name_copy(&copied.application,own->bytes,own->length))return 0;
        copied.status=known[i].value;copied.status_length=known[i].length;
        memcpy(copied.status_text,view->status.bytes,known[i].length);
        *out=copied;return 1;
    }
    return 0;
}

#if defined(__arm__) && UINTPTR_MAX==UINT32_MAX && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__
static void put(uint8_t *p,uint32_t value) {
    for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(value>>(8*i));
}
int ag_csp_status_request_image_make(ag_csp_status_request_image *out,
    const ag_csp_status_request *request) {
    if(!out||!ag_csp_status_request_valid(request))return -1;
    ag_csp_status_request_image image={{0}};
    const uint32_t length=(uint32_t)request->application.length;
    const uint32_t pointer=(uint32_t)(uintptr_t)request->application.bytes;
    put(image.bytes,length);put(image.bytes+4,pointer);
    put(image.bytes+8,length);put(image.bytes+12,pointer);
    *out=image;return 1;
}
#else
int ag_csp_status_request_image_make(ag_csp_status_request_image *out,
    const ag_csp_status_request *request) {
    (void)out;(void)request;return -2;
}
#endif
