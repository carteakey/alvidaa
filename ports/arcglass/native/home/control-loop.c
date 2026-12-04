#include "control-loop.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
struct ag_home_control_loop {
 ag_home_actions actions;
 ag_control_worker *worker;
 uint64_t last_ms;
 bool stopped,faulted;
};
static bool valid(const ag_home_control_loop *l,uint64_t now){return l&&l->worker&&now<=INT64_MAX&&now>=l->last_ms;}
static bool mutable(const ag_home_control_loop *l,uint64_t now){return valid(l,now)&&!l->stopped&&!l->faulted;}
static void cancel_stale(ag_home_control_loop *l){
 if(l->actions.in_flight&&(l->actions.running_cancelled||!l->actions.active||l->actions.running.epoch!=l->actions.epoch||l->actions.running.revision!=l->actions.catalog.revision))
  (void)ag_control_worker_cancel(l->worker,l->actions.running.token);
}
static void fault(ag_home_control_loop *l){l->faulted=true;l->stopped=true;(void)ag_control_worker_request_stop(l->worker);}
ag_home_control_loop *ag_home_control_create(const ag_control_client_config *config,const ag_home_action_catalog *catalog,uint64_t now){
 if(now>INT64_MAX||!ag_control_client_config_valid(config)||!ag_home_action_catalog_valid(catalog))return NULL;
 ag_home_control_loop *l=calloc(1,sizeof(*l));if(!l)return NULL;
 if(!ag_home_actions_init(&l->actions,catalog,now)){free(l);return NULL;}
 l->worker=ag_control_worker_create(config);if(!l->worker){free(l);return NULL;}l->last_ms=now;return l;
}
bool ag_home_control_scope(ag_home_control_loop *l,uint64_t epoch,bool active,uint64_t now){
 if(!mutable(l,now)||!ag_home_actions_scope(&l->actions,epoch,active,now))return false;
 l->last_ms=now;cancel_stale(l);return true;
}
bool ag_home_control_rebind(ag_home_control_loop *l,const ag_home_action_catalog *catalog,uint64_t now){
 if(!mutable(l,now)||!ag_home_actions_rebind(&l->actions,catalog,now))return false;
 l->last_ms=now;cancel_stale(l);return true;
}
ag_home_action_status ag_home_control_submit(ag_home_control_loop *l,uint64_t epoch,ag_home_scene_intent intent,uint64_t now,ag_home_action_effect *out){
 if(out)*out=(ag_home_action_effect){0};if(!out||!mutable(l,now))return AG_HOME_ACTION_INVALID;
 ag_home_action_status status=ag_home_actions_submit(&l->actions,epoch,intent,now,out);
 if(status!=AG_HOME_ACTION_INVALID)l->last_ms=now;return status;
}
ag_home_action_status ag_home_control_source(ag_home_control_loop *l,uint64_t epoch,unsigned index,uint64_t now,ag_home_action_effect *out){
 if(out)*out=(ag_home_action_effect){0};if(!out||!mutable(l,now))return AG_HOME_ACTION_INVALID;
 ag_home_action_status status=ag_home_actions_source(&l->actions,epoch,index,now,out);
 if(status!=AG_HOME_ACTION_INVALID)l->last_ms=now;return status;
}
ag_home_action_status ag_home_control_source_id(ag_home_control_loop *l,uint64_t epoch,uint64_t revision,const char target[AG_CONTROL_TARGET_BYTES],uint64_t now,ag_home_action_effect *out){
 if(out)*out=(ag_home_action_effect){0};if(!out||!mutable(l,now)||!target||!revision)return AG_HOME_ACTION_INVALID;
 ag_control_request probe={.kind=AG_CONTROL_SOURCE,.token=1,.epoch=epoch,.revision=revision};
 size_t length=0;while(length<sizeof(probe.target)&&target[length])length++;
 if(!length||length==sizeof(probe.target))return AG_HOME_ACTION_INVALID;memcpy(probe.target,target,length);
 if(!ag_control_request_valid(&probe))return AG_HOME_ACTION_INVALID;
 l->last_ms=now;
 if(!l->actions.active||epoch!=l->actions.epoch||revision!=l->actions.catalog.revision)return AG_HOME_ACTION_INACTIVE;
 for(unsigned i=0;i<l->actions.catalog.source_count;i++)if(!strcmp(target,l->actions.catalog.sources[i].target))return ag_home_control_source(l,epoch,i,now,out);
 return AG_HOME_ACTION_UNAVAILABLE;
}
bool ag_home_control_current_request(const ag_home_control_loop *l,uint64_t now,ag_control_request *out){
 if(!out||!valid(l,now))return false;
 if(l->actions.in_flight){*out=l->actions.running;return true;}
 return ag_home_actions_peek(&l->actions,now,out);
}
bool ag_home_control_cancel(ag_home_control_loop *l,const ag_control_request *request,uint64_t now){
 if(!valid(l,now)||l->faulted||!ag_home_actions_cancel(&l->actions,request,now))return false;
 l->last_ms=now;cancel_stale(l);return true;
}
ag_home_action_status ag_home_control_stock_home(ag_home_control_loop *l,uint64_t epoch,bool confirmed,uint64_t now,ag_home_action_effect *out){
 if(out)*out=(ag_home_action_effect){0};if(!out||!mutable(l,now))return AG_HOME_ACTION_INVALID;
 ag_home_action_status status=ag_home_actions_stock_home(&l->actions,epoch,confirmed,now,out);
 if(status!=AG_HOME_ACTION_INVALID)l->last_ms=now;return status;
}
bool ag_home_control_poll(ag_home_control_loop *l,uint64_t now,ag_home_control_effect *out){
 if(out)*out=(ag_home_control_effect){0};if(!out||!valid(l,now))return false;
 l->last_ms=now;
 if(l->faulted){out->faulted=true;return true;}
 cancel_stale(l);
 ag_control_client_result result;
 if(ag_control_worker_take_result(l->worker,&result)){
  ag_home_action_completion status=ag_home_actions_complete(&l->actions,&result.response,now,&out->action);
  if(status==AG_HOME_ACTION_COMPLETION_INVALID){fault(l);out->faulted=true;return true;}
  out->drained=true;out->drained_request=result.response.request;
  if(status==AG_HOME_ACTION_COMPLETION_STALE)out->stale=true;
  else{out->completed=true;out->completion=result;}
 }
 if(!l->stopped){
  if(ag_control_worker_is_exited(l->worker)){fault(l);out->faulted=true;return true;}
  ag_control_request request,taken;
  if(ag_home_actions_peek(&l->actions,now,&request)&&ag_control_worker_submit(l->worker,&request)){
   if(!ag_home_actions_take(&l->actions,now,&taken)||!ag_control_request_equal(&request,&taken)){fault(l);out->faulted=true;}
  }
 }
 return true;
}
bool ag_home_control_request_stop(ag_home_control_loop *l,uint64_t now){
 if(!valid(l,now))return false;
 if(!l->stopped){uint64_t epoch=l->actions.epoch?l->actions.epoch:1;
  if(!ag_home_actions_scope(&l->actions,epoch,false,now))return false;l->stopped=true;}
 l->last_ms=now;return ag_control_worker_request_stop(l->worker);
}
bool ag_home_control_worker_exited(const ag_home_control_loop *l){return l&&l->worker&&ag_control_worker_is_exited(l->worker);}
bool ag_home_control_destroy(ag_home_control_loop *l){
 if(!l||!l->worker)return false;l->stopped=true;
 if(!ag_control_worker_destroy(l->worker))return false;l->worker=NULL;free(l);return true;
}
