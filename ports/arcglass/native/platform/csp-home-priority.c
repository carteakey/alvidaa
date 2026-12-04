#include "csp-home-priority.h"
#include <stdio.h>
#include <string.h>

const ag_csp_message_descriptor ag_csp_home_priority_descriptor = {
    UINT32_C(0x1ccd7773), UINT32_C(0x28671245), 0,
    "__csp_EndianTable_appmanagerMsgNotifyApmEventMessage_t"
};
_Static_assert(sizeof(ag_csp_home_priority_image)==24,"Three ARM32 string views");
_Static_assert(_Alignof(ag_csp_home_priority_image)>=4,"ARM32 image alignment");

static int own_name_valid(const void *name,size_t length) {
    static const char prefix[]="arcglass.native.";
    if(!name||length<sizeof(prefix)||length>AG_CSP_HOME_NAME_MAX||
       memcmp(name,prefix,sizeof(prefix)-1))return 0;
    const unsigned char *bytes=name;
    for(size_t i=sizeof(prefix)-1;i<length;i++) {
        const unsigned char c=bytes[i];
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return 0;
    }
    return 1;
}

int ag_csp_home_priority_make(ag_csp_home_priority_message *out,
    const void *own_name,size_t length,ag_csp_home_priority_action action) {
    if(!out||!own_name_valid(own_name,length)||
       (action!=AG_CSP_HOME_PRIORITY_REQUEST&&action!=AG_CSP_HOME_PRIORITY_CLEAR))return 0;
    ag_csp_home_priority_message m;memset(&m,0,sizeof(m));
    if(!ag_csp_register_name_copy(&m.source,own_name,length))return 0;
    memcpy(m.destination,"apm",4);m.action=action;
    const int n=snprintf(m.json,sizeof(m.json),
        action==AG_CSP_HOME_PRIORITY_REQUEST?
        "{\"type\":\"KeySet\",\"appid\":\"%s\",\"action\":\"request\",\"keyset\":[61445],\"priority\":0}":
        "{\"type\":\"KeySet\",\"appid\":\"%s\",\"action\":\"clear\"}",(const char *)m.source.bytes);
    if(n<=0||(size_t)n>AG_CSP_HOME_JSON_MAX)return 0;
    m.json_length=(uint32_t)n;
    m.metadata.service_word=UINT32_MAX;
    m.metadata.interface_word=ag_csp_home_priority_descriptor.interface_word;
    m.metadata.message_word=ag_csp_home_priority_descriptor.message_word;
    m.metadata.message_class=ag_csp_home_priority_descriptor.message_class;
    m.message_ids[0]=m.message_ids[1]=UINT32_MAX;
    for(size_t i=0;i<AG_CSP_TRANSPORT_WORDS;i++)m.transport_words[i]=UINT32_MAX;
    m.transport_words[2]=0;*out=m;return 1;
}

int ag_csp_home_priority_valid(const ag_csp_home_priority_message *m) {
    ag_csp_home_priority_message e;
    if(!m||!ag_csp_home_priority_make(&e,m->source.bytes,m->source.length,m->action))return 0;
    /* Compare fields, not struct padding whose values are not a C contract. */
    return !memcmp(m->source.bytes,e.source.bytes,sizeof(e.source.bytes))&&
        !memcmp(m->destination,e.destination,sizeof(e.destination))&&
        !memcmp(m->json,e.json,sizeof(e.json))&&m->json_length==e.json_length&&
        m->metadata.service_word==e.metadata.service_word&&
        m->metadata.interface_word==e.metadata.interface_word&&
        m->metadata.message_word==e.metadata.message_word&&
        m->metadata.message_class==e.metadata.message_class&&
        !memcmp(m->message_ids,e.message_ids,sizeof(e.message_ids))&&
        !memcmp(m->transport_words,e.transport_words,sizeof(e.transport_words));
}

#if defined(__arm__) && UINTPTR_MAX==UINT32_MAX && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__
static void put(uint8_t *p,uint32_t value){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(value>>(8*i));}
int ag_csp_home_priority_image_make(ag_csp_home_priority_image *out,
    const ag_csp_home_priority_message *m) {
    if(!out||!ag_csp_home_priority_valid(m))return -1;
    ag_csp_home_priority_image image={{0}};
    put(image.bytes,(uint32_t)m->source.length);put(image.bytes+4,(uint32_t)(uintptr_t)m->source.bytes);
    put(image.bytes+8,3);put(image.bytes+12,(uint32_t)(uintptr_t)m->destination);
    put(image.bytes+16,m->json_length);put(image.bytes+20,(uint32_t)(uintptr_t)m->json);
    *out=image;return 1;
}
#else
int ag_csp_home_priority_image_make(ag_csp_home_priority_image *out,
    const ag_csp_home_priority_message *message) {
    (void)out;(void)message;return -2;
}
#endif
