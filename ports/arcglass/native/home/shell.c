#include "shell.h"
#include "native-key-symbols.h"
#include <limits.h>
#include <string.h>
#define MARKER UINT64_C(0x4147485348454c4c)
static bool valid(const ag_home_shell *s,uint64_t now){return s&&s->marker==MARKER&&s->control&&now<=INT64_MAX&&now>=s->last_ms;}
static bool active(const ag_home_shell *s,uint64_t epoch){return !s->faulted&&s->home.input.active&&s->home.input.epoch==epoch;}
static bool modal(const ag_home_shell *s){return s->recovery||s->sources.picker.is_open;}
static bool content(const ag_home_shell *s,uint64_t now,ag_home_modal_content *out){
 *out=(ag_home_modal_content){.recovery=s->recovery,.recovery_feedback=s->recovery_feedback,.source_refresh_failed=s->source_refresh_failed};
 if(modal(s))return s->recovery||ag_home_source_menu_view(&s->sources,now,&out->sources);
 if(s->home.picker.is_open)return false;
 ag_home_preference_job_state state=ag_home_preference_jobs_state(&s->home.preferences);
 out->notice=state==AG_HOME_PREFERENCE_JOB_UNSAVED?1:state==AG_HOME_PREFERENCE_JOB_PUBLISHED_UNSYNCED?2:0;
 if(!out->notice&&s->has_result&&s->last_result.status!=AG_CONTROL_REQUESTED)out->notice=s->last_result.status==AG_CONTROL_UNAVAILABLE||s->last_result.status==AG_CONTROL_REJECTED?3:s->last_result.status==AG_CONTROL_FAILED?4:5;
 if(!out->notice&&(s->refusal==AG_HOME_ACTION_UNAVAILABLE||s->refusal==AG_HOME_ACTION_BUSY))out->notice=s->refusal==AG_HOME_ACTION_BUSY?6:3;
 return out->notice!=0;
}
static void cancel_recovery(ag_home_shell *s,uint64_t now){
 if(s->recovery_pending)(void)ag_home_control_cancel(s->control,&s->recovery_command,now);
 s->recovery=s->watch=s->pressed=s->consumed=s->pressed_watch=s->recovery_pending=false;
 s->recovery_feedback=AG_HOME_SOURCE_FEEDBACK_NONE;memset(&s->recovery_command,0,sizeof(s->recovery_command));
}
bool ag_home_shell_init(ag_home_shell *s,ag_home_control_loop *control,const ag_home_scene_assets *assets,
 const ag_home_wallpaper_catalog *choices,unsigned current,const ag_home_preferences *prefs,const ag_home_source_catalog *sources,unsigned stock_tile,uint64_t now){
 if(!s||!control||stock_tile>AG_HOME_APPS)return false;
 ag_home_shell next={.marker=MARKER,.last_ms=now,.control=control,.stock_tile=stock_tile};
 if(!ag_home_runtime_init(&next.home,assets,choices,current,prefs,now)||!ag_home_source_menu_init(&next.sources,control,sources,now))return false;
 *s=next;return true;
}
bool ag_home_shell_scope(ag_home_shell *s,uint64_t epoch,bool visible,uint64_t now){
 if(!valid(s,now)||(visible&&s->faulted)||s->modal_generation==UINT64_MAX)return false;
 ag_home_runtime home=s->home;ag_home_source_picker picker=s->sources.picker;
 if(!ag_home_runtime_scope(&home,epoch,visible,now)||!ag_home_source_picker_scope(&picker,epoch,visible,now))return false;
 if(!ag_home_control_scope(s->control,epoch,visible,now))return false;
 cancel_recovery(s,now);
 if(!ag_home_source_menu_scope(&s->sources,epoch,visible,now)){s->faulted=true;return false;}
 s->home=home;s->modal_generation++;s->modal_loaded=s->modal_failed=false;s->has_result=s->retry_held=false;s->refusal=AG_HOME_ACTION_IGNORED;s->last_ms=now;return true;
}
bool ag_home_shell_sources_rebind(ag_home_shell *s,const ag_home_source_catalog *sources,const ag_home_action_catalog *bindings,uint64_t now){
 if(!valid(s,now)||s->faulted||s->modal_generation==UINT64_MAX||!ag_home_source_catalog_valid(sources)||!ag_home_action_catalog_valid(bindings)||sources->revision!=bindings->revision)return false;
 ag_home_source_picker probe=s->sources.picker;
 ag_home_action_catalog expected;
 if(!ag_home_source_picker_rebind(&probe,sources,now)||!ag_home_source_bindings(sources,bindings,&expected)||expected.source_count!=bindings->source_count)return false;
 for(unsigned i=0;i<expected.source_count;i++)if(expected.sources[i].kind!=bindings->sources[i].kind||strcmp(expected.sources[i].target,bindings->sources[i].target))return false;
 if(!ag_home_control_rebind(s->control,bindings,now))return false;
 if(!ag_home_source_menu_rebind(&s->sources,sources,now)){s->faulted=true;return false;}
 cancel_recovery(s,now);s->source_refresh_failed=false;s->modal_generation++;s->modal_loaded=s->modal_failed=false;s->last_ms=now;return true;
}
bool ag_home_shell_open_sources(ag_home_shell *s,uint64_t epoch,uint64_t now){
 if(!valid(s,now)||!active(s,epoch)||s->modal_generation==UINT64_MAX)return false;
 if(s->sources.picker.is_open)return true;
 ag_home_runtime home=s->home;if(!ag_home_runtime_interrupt(&home,now))return false;
 if(!ag_home_source_menu_open(&s->sources,epoch,now))return false;
 cancel_recovery(s,now);s->home=home;s->modal_generation++;s->modal_loaded=s->modal_failed=false;s->last_ms=now;return true;
}
bool ag_home_shell_open_recovery(ag_home_shell *s,uint64_t epoch,uint64_t now){
 if(!valid(s,now)||!active(s,epoch)||s->modal_generation==UINT64_MAX)return false;
 ag_home_runtime home=s->home;if(!ag_home_runtime_interrupt(&home,now))return false;
 if(!ag_home_source_menu_close(&s->sources,epoch,now))return false;
 cancel_recovery(s,now);s->recovery=true;s->home=home;s->modal_generation++;s->modal_loaded=s->modal_failed=false;s->last_ms=now;return true;
}
bool ag_home_shell_retry_modal(ag_home_shell *s,uint64_t epoch,uint64_t now){
 if(!valid(s,now)||!active(s,epoch)||!modal(s)||!s->modal_failed||s->modal_busy)return false;
 s->modal_failed=false;s->last_ms=now;return true;
}
static ag_home_source_feedback feedback(ag_home_action_status status){return status==AG_HOME_ACTION_BUSY?AG_HOME_SOURCE_FEEDBACK_BUSY:status==AG_HOME_ACTION_UNAVAILABLE?AG_HOME_SOURCE_FEEDBACK_DISABLED:AG_HOME_SOURCE_FEEDBACK_REJECTED;}
static bool dispatch(ag_home_shell *s,ag_home_runtime_effect *r,uint64_t now,ag_home_shell_effect *out){
 out->preferences_changed=r->preferences_changed;
 if(r->action.kind==AG_HOME_INTENT_NONE||r->action.kind==AG_HOME_INTENT_DOCK_ORDER)return true;
 if(r->action.kind==AG_HOME_INTENT_SOURCES)return ag_home_shell_open_sources(s,s->home.input.epoch,now);
 if(r->action.kind==AG_HOME_INTENT_APP&&r->action.index==2){
  if(!ag_home_shell_open_sources(s,s->home.input.epoch,now))return false;
  (void)ag_home_source_picker_focus(&s->sources.picker,s->home.input.epoch,"TV",true,now);return true;
 }
 if(r->action.kind==AG_HOME_INTENT_APP&&r->action.index==s->stock_tile)return ag_home_shell_open_recovery(s,s->home.input.epoch,now);
 ag_home_action_effect e;out->action_status=ag_home_control_submit(s->control,s->home.input.epoch,r->action,now,&e);
 if(out->action_status==AG_HOME_ACTION_INVALID)return false;
 s->refusal=out->action_status;
 if(out->action_status==AG_HOME_ACTION_QUEUED){s->has_result=false;out->transition=r->action.kind==AG_HOME_INTENT_SETTINGS?AG_HOME_TRANSITION_SETTINGS:AG_HOME_TRANSITION_APP;}
 return true;
}
ag_home_input_status ag_home_shell_native(ag_home_shell *s,uint64_t epoch,int64_t symbol,int64_t type,int64_t flags,uint64_t now,ag_home_shell_effect *out){
 if(out)*out=(ag_home_shell_effect){0};if(!out||!valid(s,now)||symbol<0||symbol>UINT32_MAX||type<0||type>UINT32_MAX||flags<0||flags>UINT32_MAX)return AG_HOME_INPUT_INVALID;
 if(!active(s,epoch))return AG_HOME_INPUT_INACTIVE;
 ag_home_input_status result=AG_HOME_INPUT_IGNORED;
 if(s->sources.picker.is_open){
  ag_home_source_effect e;ag_home_source_status status=ag_home_source_menu_native(&s->sources,epoch,symbol,type,flags,now,&e);
  if(status==AG_HOME_SOURCE_INVALID)return AG_HOME_INPUT_INVALID;
  result=(ag_home_input_status)status;out->closed_modal=e.closed;
  if(e.choose&&s->sources.owns_request){out->action_status=AG_HOME_ACTION_QUEUED;out->transition=AG_HOME_TRANSITION_SOURCE;}
  if(e.closed){if(s->modal_generation==UINT64_MAX||!ag_home_runtime_interrupt(&s->home,now)){s->faulted=true;return AG_HOME_INPUT_INVALID;}s->modal_generation++;s->modal_loaded=false;}
 }else if(s->recovery){
  ag_native_key_semantic key=ag_native_key_symbol_decode(symbol);ag_native_key_phase phase=ag_native_key_phase_decode(type,flags);
  if(key!=AG_NATIVE_KEY_OK&&(phase==AG_NATIVE_PHASE_DOWN||phase==AG_NATIVE_PHASE_REPEAT)&&s->pressed)s->consumed=true;
  if(key==AG_NATIVE_KEY_BACK&&(phase==AG_NATIVE_PHASE_DOWN||phase==AG_NATIVE_PHASE_REPEAT)){cancel_recovery(s,now);out->closed_modal=true;result=AG_HOME_INPUT_UPDATED;}
  else if(!s->recovery_pending){
   if((key==AG_NATIVE_KEY_LEFT||key==AG_NATIVE_KEY_RIGHT)&&(phase==AG_NATIVE_PHASE_DOWN||phase==AG_NATIVE_PHASE_REPEAT)){s->watch=key==AG_NATIVE_KEY_RIGHT;result=AG_HOME_INPUT_UPDATED;}
   if(key==AG_NATIVE_KEY_OK&&phase==AG_NATIVE_PHASE_DOWN&&!s->pressed){s->pressed=true;s->consumed=false;s->pressed_watch=s->watch;}
   if(key==AG_NATIVE_KEY_OK&&phase==AG_NATIVE_PHASE_UP&&s->pressed){
    bool apply=!s->consumed&&s->pressed_watch==s->watch;s->pressed=s->consumed=false;
    if(apply&&!s->watch){cancel_recovery(s,now);out->closed_modal=true;}
    else if(apply){ag_home_action_effect e;out->action_status=ag_home_control_stock_home(s->control,epoch,true,now,&e);
     if(out->action_status==AG_HOME_ACTION_QUEUED){
      if(!ag_home_control_current_request(s->control,now,&s->recovery_command)||s->recovery_command.kind!=AG_CONTROL_STOCK_HOME){s->faulted=true;return AG_HOME_INPUT_INVALID;}
      s->recovery_pending=true;out->transition=AG_HOME_TRANSITION_STOCK;
     }else s->recovery_feedback=feedback(out->action_status);
    }result=AG_HOME_INPUT_UPDATED;
   }
  }
  if(out->closed_modal){if(s->modal_generation==UINT64_MAX||!ag_home_runtime_interrupt(&s->home,now)){s->faulted=true;return AG_HOME_INPUT_INVALID;}s->modal_generation++;s->modal_loaded=false;}
 }else{
  ag_native_key_semantic key=ag_native_key_symbol_decode(symbol);ag_native_key_phase phase=ag_native_key_phase_decode(type,flags);
  if(key==AG_NATIVE_KEY_BACK&&phase==AG_NATIVE_PHASE_UP)s->retry_held=false;
  if(!s->home.picker.is_open&&key==AG_NATIVE_KEY_BACK&&phase==AG_NATIVE_PHASE_DOWN&&!s->retry_held){
   s->retry_held=true;ag_home_preference_job_state state=ag_home_preference_jobs_state(&s->home.preferences);
   if((state==AG_HOME_PREFERENCE_JOB_UNSAVED||state==AG_HOME_PREFERENCE_JOB_PUBLISHED_UNSYNCED)&&!ag_home_preference_jobs_retry(&s->home.preferences))return AG_HOME_INPUT_INVALID;
  }
  ag_home_runtime_effect e;result=ag_home_runtime_native(&s->home,epoch,symbol,type,flags,now,&e);
  if(result<=AG_HOME_INPUT_INACTIVE)return result;
  if(!dispatch(s,&e,now,out)){s->faulted=true;return AG_HOME_INPUT_INVALID;}
 }
 s->last_ms=now;return result;
}
ag_home_input_status ag_home_shell_tick(ag_home_shell *s,uint64_t epoch,uint64_t now,ag_home_shell_effect *out){
 if(out)*out=(ag_home_shell_effect){0};if(!out||!valid(s,now))return AG_HOME_INPUT_INVALID;
 if(!active(s,epoch))return AG_HOME_INPUT_INACTIVE;
 s->last_ms=now;if(modal(s))return AG_HOME_INPUT_IGNORED;
 ag_home_runtime_effect e;ag_home_input_status result=ag_home_runtime_tick(&s->home,epoch,now,&e);
 if(result>AG_HOME_INPUT_INACTIVE&&!dispatch(s,&e,now,out)){s->faulted=true;return AG_HOME_INPUT_INVALID;}return result;
}
bool ag_home_shell_poll(ag_home_shell *s,uint64_t now,ag_home_control_effect *e){
 if(!valid(s,now)||!e||!ag_home_control_poll(s->control,now,e))return false;
 if(ag_home_source_menu_consume(&s->sources,e,now)==AG_HOME_SOURCE_INVALID){s->faulted=true;return false;}
 if(s->recovery_pending&&e->drained&&ag_control_request_equal(&s->recovery_command,&e->drained_request)){
  s->recovery_pending=false;s->recovery_feedback=AG_HOME_SOURCE_FEEDBACK_UNCERTAIN;
  if(e->completed){switch(e->completion.response.status){
   case AG_CONTROL_REQUESTED:s->recovery_feedback=AG_HOME_SOURCE_FEEDBACK_REQUESTED;break;
   case AG_CONTROL_UNAVAILABLE:s->recovery_feedback=AG_HOME_SOURCE_FEEDBACK_DISABLED;break;
   case AG_CONTROL_REJECTED:s->recovery_feedback=AG_HOME_SOURCE_FEEDBACK_REJECTED;break;
   case AG_CONTROL_FAILED:s->recovery_feedback=AG_HOME_SOURCE_FEEDBACK_FAILED;break;
   case AG_CONTROL_UNCERTAIN:break;}}
 }
 if(e->completed){s->has_result=true;s->last_result=e->completion.response;}
 if(e->faulted)s->faulted=true;s->last_ms=now;return true;
}
static bool same_work(const ag_home_modal_work *a,const ag_home_modal_work *b){return a&&b&&a->token==b->token&&a->epoch==b->epoch&&a->asset_revision==b->asset_revision&&a->generation==b->generation&&a->wallpaper_index==b->wallpaper_index&&ag_home_modal_content_equal(&a->content,&b->content);}
bool ag_home_shell_modal_current(const ag_home_shell *s,const ag_home_modal_work *w,uint64_t now){
 ag_home_modal_content c;return valid(s,now)&&w&&s->modal_busy&&same_work(w,&s->running)&&active(s,w->epoch)&&w->generation==s->modal_generation&&w->asset_revision==s->home.assets.revision&&content(s,now,&c)&&ag_home_modal_content_equal(&w->content,&c);
}
bool ag_home_shell_take_modal(ag_home_shell *s,uint64_t now,ag_home_modal_work *out){
 ag_home_modal_content c;if(!out||!valid(s,now)||s->modal_busy||s->modal_failed||!active(s,s->home.input.epoch)||s->home.busy||!content(s,now,&c)||s->modal_serial==UINT64_MAX)return false;
 if(s->modal_loaded&&s->loaded.asset_revision==s->home.assets.revision&&ag_home_modal_content_equal(&s->loaded.content,&c))return false;
 s->running=(ag_home_modal_work){.token=++s->modal_serial,.epoch=s->home.input.epoch,.asset_revision=s->home.assets.revision,.generation=s->modal_generation,.wallpaper_index=s->home.picker.current,.content=c};s->modal_busy=true;s->last_ms=now;*out=s->running;return true;
}
ag_home_runtime_completion ag_home_shell_complete_modal(ag_home_shell *s,const ag_home_modal_work *w,bool prepared,ag_home_modal_upload upload,void *user,uint64_t now){
 if(!valid(s,now)||!s->modal_busy||!same_work(w,&s->running))return AG_HOME_RUNTIME_COMPLETION_INVALID;
 bool fresh=ag_home_shell_modal_current(s,w,now);s->modal_busy=false;s->last_ms=now;
 if(!fresh)return AG_HOME_RUNTIME_COMPLETION_STALE;
 if(!prepared||!upload||!upload(user)){s->modal_failed=true;return AG_HOME_RUNTIME_COMPLETION_FAILED;}
 s->loaded=*w;s->modal_loaded=true;return AG_HOME_RUNTIME_COMPLETION_APPLIED;
}
bool ag_home_shell_build(ag_home_shell *s,int hour,int minute,uint64_t now,ag_home_quad *q,size_t cap,size_t *count,bool *waiting){
 if(count)*count=0;if(waiting)*waiting=false;
 if(!q||!count||!waiting||!valid(s,now)||!active(s,s->home.input.epoch))return false;
 ag_home_quad out[AG_HOME_MAX_QUADS];size_t n;bool pending;ag_home_runtime copy=s->home;
 if(!ag_home_runtime_build(&copy,hour,minute,now,out,AG_HOME_MAX_QUADS,&n,&pending))return false;
 ag_home_modal_content c;if(content(s,now,&c)){
  bool ready=s->modal_loaded&&s->loaded.asset_revision==s->home.assets.revision&&ag_home_modal_content_equal(&s->loaded.content,&c);
  if(ready){if(!ag_home_modal_quads(&c,s->recovery?s->watch:c.sources.watch_selected,12,out,AG_HOME_MAX_QUADS,&n))return false;}
  else{if(n==AG_HOME_MAX_QUADS)return false;out[n++]=(ag_home_quad){.x=0,.y=0,.w=1280,.h=720,.opacity=.8f,.color={.02f,.025f,.04f,1},.texture_index=-1};pending=true;}
 }
 if(n>cap)return false;memcpy(q,out,n*sizeof(*q));s->home=copy;s->last_ms=now;*count=n;*waiting=pending;return true;
}
void ag_home_shell_fault(ag_home_shell *s){if(s&&s->marker==MARKER)s->faulted=true;}
