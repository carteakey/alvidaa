#include "session.h"
#include <limits.h>
#include <string.h>
static bool valid(const ag_home_session *s,uint64_t now){return s&&s->shell&&s->work&&now<=INT64_MAX&&now>=s->last_ms;}
static void changed(ag_home_session *s,uint64_t now){s->dirty=true;s->animate_until_ms=now>INT64_MAX-150?INT64_MAX:now+150;}
bool ag_home_session_init(ag_home_session *s,ag_home_shell *home,ag_home_work_loop *work,unsigned lifetime,ag_home_transition_barrier barrier,void *user,uint64_t now){
 if(!s||!home||!work||work->shell!=home||!lifetime||lifetime>120000||now>INT64_MAX-lifetime)return false;
 *s=(ag_home_session){.shell=home,.work=work,.last_ms=now,.deadline_ms=now+lifetime,.hour=-1,.minute=-1,.dirty=true,.barrier=barrier,.barrier_user=user};changed(s,now);return true;
}
bool ag_home_session_end(ag_home_session *s,uint64_t now){
 if(!valid(s,now))return false;if(s->finished)return true;
 bool ok=true;uint64_t epoch=s->shell->home.input.epoch;
 if(epoch)ok=ag_home_shell_scope(s->shell,epoch,false,now);
 s->finished=true;s->dirty=false;s->last_ms=now;
 bool stopped=ag_home_control_request_stop(s->shell->control,now);
 bool worker_stopped=ag_home_work_worker_stop(s->work->worker);return ok&&stopped&&worker_stopped;
}
bool ag_home_session_scope(ag_home_session *s,uint64_t epoch,bool active,uint64_t now){
 if(!valid(s,now)||s->finished||now>=s->deadline_ms||!ag_home_shell_scope(s->shell,epoch,active,now))return false;
 s->last_ms=now;changed(s,now);return true;
}
bool ag_home_session_sources(ag_home_session *s,uint64_t epoch,uint64_t now){
 if(!valid(s,now)||s->finished||now>=s->deadline_ms||!ag_home_shell_open_sources(s->shell,epoch,now))return false;
 if(!ag_home_work_loop_refresh(s->work,now))s->shell->source_refresh_failed=true;
 s->last_ms=now;changed(s,now);return true;
}
static bool barrier(ag_home_session *s,const ag_home_shell_effect *e,uint64_t now){
 if(e->transition==AG_HOME_TRANSITION_NONE)return true;
 if(s->barrier&&s->barrier(s->barrier_user,e->transition,s->shell->home.input.epoch,now))return true;
 (void)ag_home_session_end(s,now);return false;
}
ag_home_input_status ag_home_session_native(ag_home_session *s,uint64_t epoch,int64_t symbol,int64_t type,int64_t flags,uint64_t now,ag_home_shell_effect *effect){
 if(effect)*effect=(ag_home_shell_effect){0};if(!effect||!valid(s,now))return AG_HOME_INPUT_INVALID;
 if(s->finished)return AG_HOME_INPUT_INACTIVE;
 if(now>=s->deadline_ms){(void)ag_home_session_end(s,now);return AG_HOME_INPUT_INACTIVE;}
 bool sources_were_open=s->shell->sources.picker.is_open;
 ag_home_input_status result=ag_home_shell_native(s->shell,epoch,symbol,type,flags,now,effect);
 if(result>AG_HOME_INPUT_INACTIVE&&!sources_were_open&&s->shell->sources.picker.is_open&&!s->shell->sources.picker.confirming&&!ag_home_work_loop_refresh(s->work,now))s->shell->source_refresh_failed=true;
 if(result>AG_HOME_INPUT_INACTIVE){s->last_ms=now;changed(s,now);if(!barrier(s,effect,now)){*effect=(ag_home_shell_effect){0};return AG_HOME_INPUT_INACTIVE;}}
 return result;
}
bool ag_home_session_step(ag_home_session *s,int hour,int minute,ag_home_work_upload upload,void *user,uint64_t now,ag_home_quad *q,size_t cap,ag_home_session_effect *out){
 if(out)*out=(ag_home_session_effect){0};if(!out||!q||!valid(s,now)||hour<0||hour>23||minute<0||minute>59)return false;
 if(s->finished||now>=s->deadline_ms){if(!s->finished)(void)ag_home_session_end(s,now);out->finished=out->recovery_required=true;return true;}
 s->last_ms=now;if(s->hour!=hour||s->minute!=minute){s->hour=hour;s->minute=minute;s->dirty=true;}
 ag_home_shell_effect tick;ag_home_input_status status=ag_home_shell_tick(s->shell,s->shell->home.input.epoch,now,&tick);
 if(status==AG_HOME_INPUT_INVALID)goto failure;
 if(status==AG_HOME_INPUT_UPDATED||tick.preferences_changed){changed(s,now);if(!barrier(s,&tick,now)){out->finished=out->recovery_required=true;return true;}}
 if(!ag_home_shell_poll(s->shell,now,&out->control)||!ag_home_work_loop_poll(s->work,upload,user,now,&out->work))goto failure;
 if(s->shell->modal_failed||s->shell->home.graphics_failed)goto failure;
 if(out->control.drained||out->work.completed)changed(s,now);
 out->preferences=ag_home_preference_jobs_state(&s->shell->home.preferences);
 bool visible=s->shell->home.input.active&&!s->shell->faulted;
 if(visible&&(s->dirty||now<s->animate_until_ms)){
  if(!ag_home_shell_build(s->shell,hour,minute,now,q,cap,&out->count,&out->waiting))goto failure;
  out->draw=true;s->dirty=false;
 }
 out->wait_ms=visible?(now<s->animate_until_ms?16:20):100;return true;
failure:(void)ag_home_session_end(s,now);out->finished=out->recovery_required=true;return false;
}
