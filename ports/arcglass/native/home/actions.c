#include "actions.h"

#include <limits.h>
#include <string.h>

#define ACTIONS_MARKER UINT64_C(0x4147484f4d454143)

static bool binding_valid(const ag_home_action_binding *binding, bool source) {
    if (!binding) return false;
    if (!binding->kind) return !source && !binding->target[0];
    if (source ? binding->kind!=AG_CONTROL_SOURCE :
        (binding->kind!=AG_CONTROL_APP && binding->kind!=AG_CONTROL_SOURCE &&
         binding->kind!=AG_CONTROL_STOCK_SETTINGS)) return false;
    ag_control_request request={.kind=binding->kind,.token=1,.epoch=1,.revision=1};
    memcpy(request.target,binding->target,sizeof(request.target));
    return ag_control_request_valid(&request);
}
bool ag_home_action_catalog_valid(const ag_home_action_catalog *catalog) {
    if (!catalog || !catalog->revision || catalog->source_count>AG_HOME_ACTION_MAX_SOURCES) return false;
    for (unsigned i=0;i<AG_HOME_FAVORITES;i++)
        if (!binding_valid(&catalog->favorites[i],false)) return false;
    for (unsigned i=0;i<AG_HOME_APPS;i++)
        if (!binding_valid(&catalog->apps[i],false)) return false;
    for (unsigned i=0;i<catalog->source_count;i++) {
        if (!binding_valid(&catalog->sources[i],true)) return false;
        for (unsigned j=0;j<i;j++)
            if (!strcmp(catalog->sources[i].target,catalog->sources[j].target)) return false;
    }
    return true;
}
static bool valid(const ag_home_actions *actions, uint64_t now) {
    if (!actions || actions->marker!=ACTIONS_MARKER || now>INT64_MAX ||
        now<actions->last_ms || actions->active>1 || actions->has_queued>1 ||
        actions->in_flight>1 || actions->running_cancelled>1 ||
        (actions->running_cancelled&&!actions->in_flight) || (actions->active&&!actions->epoch) ||
        !actions->catalog.revision || actions->has_queued+actions->in_flight>1) return false;
    if (actions->has_queued && (!actions->active ||
        !ag_control_request_valid(&actions->queued) || actions->queued.token!=actions->last_token ||
        actions->queued.epoch!=actions->epoch || actions->queued.revision!=actions->catalog.revision)) return false;
    if (actions->in_flight && (!ag_control_request_valid(&actions->running) ||
        actions->running.token!=actions->last_token || actions->running.epoch>actions->epoch ||
        actions->running.revision>actions->catalog.revision)) return false;
    return true;
}
static void clear_effect(ag_home_action_effect *effect) {
    if (effect) *effect=(ag_home_action_effect){0};
}
static bool current(const ag_home_actions *actions, uint64_t epoch) {
    return actions->active && epoch==actions->epoch;
}
static void cancel_queued(ag_home_actions *actions) {
    actions->has_queued=0;
    memset(&actions->queued,0,sizeof(actions->queued));
}
bool ag_home_actions_init(ag_home_actions *actions,
    const ag_home_action_catalog *catalog, uint64_t now) {
    if (!actions || now>INT64_MAX || !ag_home_action_catalog_valid(catalog)) return false;
    ag_home_actions next={0};
    next.marker=ACTIONS_MARKER;next.catalog=*catalog;next.last_ms=now;*actions=next;return true;
}
bool ag_home_actions_scope(ag_home_actions *actions, uint64_t epoch, bool active, uint64_t now) {
    if (!valid(actions,now) || !epoch || epoch<actions->epoch ||
        (active&&epoch==actions->epoch)) return false;
    ag_home_actions next=*actions;
    cancel_queued(&next);next.epoch=epoch;next.active=active?1:0;next.last_ms=now;
    *actions=next;return true;
}
bool ag_home_actions_rebind(ag_home_actions *actions,
    const ag_home_action_catalog *catalog, uint64_t now) {
    if (!valid(actions,now) || !ag_home_action_catalog_valid(catalog) ||
        catalog->revision<=actions->catalog.revision) return false;
    ag_home_actions next=*actions;
    cancel_queued(&next);next.catalog=*catalog;next.last_ms=now;*actions=next;return true;
}
static ag_home_action_status queue(ag_home_actions *actions, uint64_t epoch,
    const ag_home_action_binding *binding, uint64_t now) {
    if (!binding->kind) return AG_HOME_ACTION_UNAVAILABLE;
    if (actions->has_queued || actions->in_flight) return AG_HOME_ACTION_BUSY;
    if (actions->last_token==UINT64_MAX) return AG_HOME_ACTION_INVALID;
    ag_control_request request={.kind=binding->kind,.token=actions->last_token+1,
        .epoch=epoch,.revision=actions->catalog.revision};
    memcpy(request.target,binding->target,sizeof(request.target));
    if (!ag_control_request_valid(&request)) return AG_HOME_ACTION_INVALID;
    actions->queued=request;actions->last_token=request.token;actions->has_queued=1;
    actions->last_ms=now;return AG_HOME_ACTION_QUEUED;
}
ag_home_action_status ag_home_actions_submit(ag_home_actions *actions, uint64_t epoch,
    ag_home_scene_intent intent, uint64_t now, ag_home_action_effect *effect) {
    clear_effect(effect);
    if (!effect || !valid(actions,now)) return AG_HOME_ACTION_INVALID;
    if (!current(actions,epoch)) return AG_HOME_ACTION_INACTIVE;
    switch (intent.kind) {
    case AG_HOME_INTENT_FAVORITE:
        if (intent.index>=AG_HOME_FAVORITES) return AG_HOME_ACTION_INVALID;
        return queue(actions,epoch,&actions->catalog.favorites[intent.index],now);
    case AG_HOME_INTENT_APP:
        if (intent.index>=AG_HOME_APPS) return AG_HOME_ACTION_INVALID;
        return queue(actions,epoch,&actions->catalog.apps[intent.index],now);
    case AG_HOME_INTENT_SETTINGS: {
        if (intent.index) return AG_HOME_ACTION_INVALID;
        const ag_home_action_binding binding={.kind=AG_CONTROL_STOCK_SETTINGS};
        return queue(actions,epoch,&binding,now);
    }
    case AG_HOME_INTENT_SOURCES:
        if (actions->has_queued || actions->in_flight) return AG_HOME_ACTION_BUSY;
        effect->open_sources=true;actions->last_ms=now;return AG_HOME_ACTION_LOCAL;
    case AG_HOME_INTENT_NONE:
    case AG_HOME_INTENT_WALLPAPERS:
    case AG_HOME_INTENT_DOCK_ORDER:
        return AG_HOME_ACTION_IGNORED;
    default:
        return AG_HOME_ACTION_INVALID;
    }
}
ag_home_action_status ag_home_actions_source(ag_home_actions *actions, uint64_t epoch,
    unsigned index, uint64_t now, ag_home_action_effect *effect) {
    clear_effect(effect);
    if (!effect || !valid(actions,now)) return AG_HOME_ACTION_INVALID;
    if (!current(actions,epoch)) return AG_HOME_ACTION_INACTIVE;
    if (index>=actions->catalog.source_count) return AG_HOME_ACTION_INVALID;
    return queue(actions,epoch,&actions->catalog.sources[index],now);
}
ag_home_action_status ag_home_actions_stock_home(ag_home_actions *actions, uint64_t epoch,
    bool confirmed, uint64_t now, ag_home_action_effect *effect) {
    clear_effect(effect);
    if (!effect || !valid(actions,now)) return AG_HOME_ACTION_INVALID;
    if (!current(actions,epoch)) return AG_HOME_ACTION_INACTIVE;
    if (!confirmed) return AG_HOME_ACTION_IGNORED;
    const ag_home_action_binding binding={.kind=AG_CONTROL_STOCK_HOME};
    return queue(actions,epoch,&binding,now);
}
bool ag_home_actions_peek(const ag_home_actions *actions,uint64_t now,ag_control_request *out){
    if(!out||!valid(actions,now)||!actions->has_queued||actions->in_flight)return false;
    *out=actions->queued;return true;
}
bool ag_home_actions_cancel(ag_home_actions *actions,const ag_control_request *request,uint64_t now){
    if(!valid(actions,now)||!ag_control_request_valid(request))return false;
    if(actions->has_queued&&ag_control_request_equal(request,&actions->queued))cancel_queued(actions);
    else if(actions->in_flight&&ag_control_request_equal(request,&actions->running))actions->running_cancelled=1;
    else return false;
    actions->last_ms=now;return true;
}
bool ag_home_actions_take(ag_home_actions *actions, uint64_t now, ag_control_request *out) {
    if (!out || !valid(actions,now) || !actions->has_queued || actions->in_flight) return false;
    ag_control_request request=actions->queued;
    cancel_queued(actions);actions->running=request;actions->in_flight=1;actions->last_ms=now;
    *out=request;return true;
}
ag_home_action_completion ag_home_actions_complete(ag_home_actions *actions,
    const ag_control_response *response, uint64_t now, ag_home_action_effect *effect) {
    clear_effect(effect);
    if (!effect || !valid(actions,now) || !response || !actions->in_flight ||
        !ag_control_response_matches(response,&actions->running))
        return AG_HOME_ACTION_COMPLETION_INVALID;
    bool fresh=!actions->running_cancelled && current(actions,response->request.epoch) &&
        response->request.revision==actions->catalog.revision;
    actions->in_flight=actions->running_cancelled=0;memset(&actions->running,0,sizeof(actions->running));actions->last_ms=now;
    if (!fresh) return AG_HOME_ACTION_COMPLETION_STALE;
    effect->has_result=true;effect->result=*response;return AG_HOME_ACTION_COMPLETION_ACCEPTED;
}
