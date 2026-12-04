#include "control-message.h"

#include <string.h>

static size_t target_length(const char target[AG_CONTROL_TARGET_BYTES]) {
    size_t n=0;
    while (n<AG_CONTROL_TARGET_BYTES && target[n]) n++;
    return n;
}
bool ag_control_request_valid(const ag_control_request *request) {
    if (!request || !request->token || !request->epoch || !request->revision) return false;
    size_t length=target_length(request->target);
    if (length==AG_CONTROL_TARGET_BYTES) return false;
    if (request->kind==AG_CONTROL_STOCK_SETTINGS || request->kind==AG_CONTROL_STOCK_HOME)
        return length==0;
    if ((request->kind!=AG_CONTROL_APP && request->kind!=AG_CONTROL_SOURCE) || !length) return false;
    for (size_t i=0;i<length;i++) {
        unsigned char c=(unsigned char)request->target[i];
        if (!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
            (c>='0' && c<='9') || c=='_' || c=='-' || c=='.' || c==':')) return false;
    }
    return true;
}
bool ag_control_response_valid(const ag_control_response *response) {
    if (!response || !ag_control_request_valid(&response->request)) return false;
    switch (response->status) {
    case AG_CONTROL_REQUESTED: return response->reason==AG_CONTROL_REASON_NONE;
    case AG_CONTROL_UNAVAILABLE: return response->reason==AG_CONTROL_REASON_UNSUPPORTED ||
        response->reason==AG_CONTROL_REASON_TRANSPORT;
    case AG_CONTROL_REJECTED: return response->reason==AG_CONTROL_REASON_TARGET;
    case AG_CONTROL_FAILED: return response->reason==AG_CONTROL_REASON_TRANSPORT;
    case AG_CONTROL_UNCERTAIN: return response->reason==AG_CONTROL_REASON_DEADLINE ||
        response->reason==AG_CONTROL_REASON_TRANSPORT;
    default: return false;
    }
}
bool ag_control_request_equal(const ag_control_request *a, const ag_control_request *b) {
    return ag_control_request_valid(a) && ag_control_request_valid(b) && a->kind==b->kind &&
        a->token==b->token && a->epoch==b->epoch && a->revision==b->revision &&
        !strcmp(a->target,b->target);
}
bool ag_control_response_matches(const ag_control_response *response, const ag_control_request *request) {
    return ag_control_response_valid(response) && ag_control_request_equal(&response->request,request);
}
static void put64(unsigned char *out, uint64_t value) {
    for (unsigned i=0;i<8;i++) out[i]=(unsigned char)(value>>(56-8*i));
}
static uint64_t get64(const unsigned char *data) {
    uint64_t value=0;
    for (unsigned i=0;i<8;i++) value=(value<<8)|data[i];
    return value;
}
static void encode_body(const ag_control_request *request, unsigned char out[AG_CONTROL_FRAME_BYTES]) {
    out[4]=(unsigned char)request->kind;
    put64(out+8,request->token); put64(out+16,request->epoch); put64(out+24,request->revision);
    memcpy(out+32,request->target,target_length(request->target));
}
static bool decode_body(const unsigned char *data, ag_control_request *out) {
    ag_control_request request={.kind=(ag_control_kind)data[4],.token=get64(data+8),
        .epoch=get64(data+16),.revision=get64(data+24)};
    memcpy(request.target,data+32,AG_CONTROL_TARGET_BYTES);
    if (!ag_control_request_valid(&request)) return false;
    size_t length=target_length(request.target);
    for (size_t i=length;i<AG_CONTROL_TARGET_BYTES;i++) if (request.target[i]) return false;
    *out=request; return true;
}
bool ag_control_request_encode(const ag_control_request *request, unsigned char *out, size_t capacity) {
    if (!out || capacity<AG_CONTROL_FRAME_BYTES || !ag_control_request_valid(request)) return false;
    unsigned char data[AG_CONTROL_FRAME_BYTES]={0}; memcpy(data,"AGC1",4); encode_body(request,data);
    memcpy(out,data,sizeof(data)); return true;
}
bool ag_control_request_decode(const unsigned char *data, size_t bytes, ag_control_request *out) {
    if (!data || !out || bytes!=AG_CONTROL_FRAME_BYTES || memcmp(data,"AGC1",4) || data[5] || data[6] || data[7]) return false;
    return decode_body(data,out);
}
bool ag_control_response_encode(const ag_control_response *response, unsigned char *out, size_t capacity) {
    if (!out || capacity<AG_CONTROL_FRAME_BYTES || !ag_control_response_valid(response)) return false;
    unsigned char data[AG_CONTROL_FRAME_BYTES]={0}; memcpy(data,"AGR1",4);
    encode_body(&response->request,data); data[5]=(unsigned char)response->status; data[6]=(unsigned char)response->reason;
    memcpy(out,data,sizeof(data)); return true;
}
bool ag_control_response_decode(const unsigned char *data, size_t bytes, ag_control_response *out) {
    if (!data || !out || bytes!=AG_CONTROL_FRAME_BYTES || memcmp(data,"AGR1",4) || data[7]) return false;
    ag_control_response response={.status=(ag_control_status)data[5],.reason=(ag_control_reason)data[6]};
    if (!decode_body(data,&response.request) || !ag_control_response_valid(&response)) return false;
    *out=response; return true;
}
