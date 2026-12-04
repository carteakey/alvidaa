#include "csp-unregister-message.h"

#include <string.h>

const ag_csp_message_descriptor ag_csp_unregister_descriptor = {
    UINT32_C(0x1ccd7773),UINT32_C(0x28671237),0,
    "__csp_EndianTable_appmanagerMsgCmdUnRegisterApp_t"
};
_Static_assert(sizeof(ag_csp_unregister_request_image)==12,"Aligned storage for9-byte schema");
_Static_assert(_Alignof(ag_csp_unregister_request_image)>=4,"ARM32 image alignment");

static int own_name_valid(const void *name,size_t length) {
    static const char prefix[]="arcglass.native.";
    if(!name||length<sizeof(prefix)||length>AG_CSP_UNREGISTER_NAME_MAX||
       memcmp(name,prefix,sizeof(prefix)-1))return 0;
    const unsigned char *bytes=name;
    for(size_t i=sizeof(prefix)-1;i<length;i++) {
        const unsigned char c=bytes[i];
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return 0;
    }
    return 1;
}

int ag_csp_unregister_request_make(ag_csp_unregister_request *out,
    const void *name,size_t length) {
    if(!out||!own_name_valid(name,length))return 0;
    ag_csp_unregister_request request;memset(&request,0,sizeof(request));
    if(!ag_csp_register_name_copy(&request.application,name,length))return 0;
    request.flag=0;
    request.metadata.service_word=UINT32_MAX;
    request.metadata.interface_word=ag_csp_unregister_descriptor.interface_word;
    request.metadata.message_word=ag_csp_unregister_descriptor.message_word;
    request.metadata.message_class=ag_csp_unregister_descriptor.message_class;
    request.message_ids[0]=request.message_ids[1]=UINT32_MAX;
    *out=request;return 1;
}

int ag_csp_unregister_request_valid(const ag_csp_unregister_request *request) {
    ag_csp_unregister_request expected;
    if(!request||!ag_csp_unregister_request_make(&expected,request->application.bytes,
                                                request->application.length))return 0;
    return !memcmp(request->application.bytes,expected.application.bytes,
                   sizeof(expected.application.bytes))&&request->flag==0&&
        request->metadata.service_word==expected.metadata.service_word&&
        request->metadata.interface_word==expected.metadata.interface_word&&
        request->metadata.message_word==expected.metadata.message_word&&
        request->metadata.message_class==expected.metadata.message_class&&
        !memcmp(request->message_ids,expected.message_ids,sizeof(expected.message_ids));
}

#if defined(__arm__) && UINTPTR_MAX==UINT32_MAX && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__
static void put(uint8_t *out,uint32_t value) {
    for(unsigned i=0;i<4;i++)out[i]=(uint8_t)(value>>(8*i));
}
int ag_csp_unregister_request_image_make(ag_csp_unregister_request_image *out,
    const ag_csp_unregister_request *request) {
    if(!out||!ag_csp_unregister_request_valid(request))return -1;
    ag_csp_unregister_request_image image={{0}};
    put(image.bytes,(uint32_t)request->application.length);
    put(image.bytes+4,(uint32_t)(uintptr_t)request->application.bytes);
    image.bytes[8]=0;
    *out=image;return 1;
}
#else
int ag_csp_unregister_request_image_make(ag_csp_unregister_request_image *out,
    const ag_csp_unregister_request *request) {
    (void)out;(void)request;return -2;
}
#endif
