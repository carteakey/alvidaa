#include "source-menu.h"
#include <string.h>
#define MENU_MARKER UINT64_C(0x4147534f554d454e)
static bool valid(const ag_home_source_menu *m,uint64_t now){
 ag_home_source_view view;
 return m&&m->marker==MENU_MARKER&&m->control&&ag_home_source_picker_view(&m->picker,now,&view)&&
  (!m->owns_request||(ag_control_request_valid(&m->command)&&m->command.kind==AG_CONTROL_SOURCE&&
   ag_home_source_request_current(&m->picker,&m->selection,now)));
}
static void forget(ag_home_source_menu *m){m->owns_request=false;memset(&m->command,0,sizeof(m->command));memset(&m->selection,0,sizeof(m->selection));}
static void cancel(ag_home_source_menu *m,uint64_t now){
 /* Only our exact identity can be cancelled. A drained command may no longer
  * exist; failure is not permission to cancel a different owner's command. */
 if(m->owns_request)(void)ag_home_control_cancel(m->control,&m->command,now);
 forget(m);
}
bool ag_home_source_menu_init(ag_home_source_menu *m,ag_home_control_loop *control,const ag_home_source_catalog *catalog,uint64_t now){
 if(!m||!control)return false;
 ag_home_source_menu next={.marker=MENU_MARKER,.control=control};
 if(!ag_home_source_picker_init(&next.picker,catalog,now))return false;*m=next;return true;
}
bool ag_home_source_menu_scope(ag_home_source_menu *m,uint64_t epoch,bool active,uint64_t now){
 if(!valid(m,now))return false;ag_home_source_picker next=m->picker;
 if(!ag_home_source_picker_scope(&next,epoch,active,now))return false;
 cancel(m,now);m->picker=next;return true;
}
bool ag_home_source_menu_rebind(ag_home_source_menu *m,const ag_home_source_catalog *catalog,uint64_t now){
 if(!valid(m,now))return false;ag_home_source_picker next=m->picker;
 if(!ag_home_source_picker_rebind(&next,catalog,now))return false;
 cancel(m,now);m->picker=next;return true;
}
bool ag_home_source_menu_open(ag_home_source_menu *m,uint64_t epoch,uint64_t now){
 return valid(m,now)&&ag_home_source_picker_open(&m->picker,epoch,now);
}
bool ag_home_source_menu_close(ag_home_source_menu *m,uint64_t epoch,uint64_t now){
 if(!valid(m,now))return false;ag_home_source_picker next=m->picker;
 if(!ag_home_source_picker_close(&next,epoch,now))return false;
 cancel(m,now);m->picker=next;return true;
}
ag_home_source_status ag_home_source_menu_native(ag_home_source_menu *m,uint64_t epoch,int64_t symbol,int64_t type,int64_t flags,uint64_t now,ag_home_source_effect *out){
 if(out)*out=(ag_home_source_effect){0};if(!out||!valid(m,now))return AG_HOME_SOURCE_INVALID;
 ag_home_source_effect effect;ag_home_source_picker next=m->picker;
 ag_home_source_status status=ag_home_source_picker_native(&next,epoch,symbol,type,flags,now,&effect);
 if(status==AG_HOME_SOURCE_INVALID||status==AG_HOME_SOURCE_INACTIVE)return status;
 if(effect.closed)cancel(m,now);
 m->picker=next;*out=effect;
 if(effect.choose){
  ag_home_action_effect action;
  ag_home_action_status submitted=ag_home_control_source_id(m->control,effect.request.epoch,effect.request.revision,effect.request.id,now,&action);
  if(submitted==AG_HOME_ACTION_QUEUED){
   ag_control_request command;
   if(!ag_home_control_current_request(m->control,now,&command)||command.kind!=AG_CONTROL_SOURCE||
      command.epoch!=effect.request.epoch||command.revision!=effect.request.revision||strcmp(command.target,effect.request.id))return AG_HOME_SOURCE_INVALID;
   m->owns_request=true;m->selection=effect.request;m->command=command;
  }else{
   ag_home_source_feedback feedback=submitted==AG_HOME_ACTION_BUSY?AG_HOME_SOURCE_FEEDBACK_BUSY:
    submitted==AG_HOME_ACTION_UNAVAILABLE?AG_HOME_SOURCE_FEEDBACK_DISABLED:AG_HOME_SOURCE_FEEDBACK_REJECTED;
   if(!ag_home_source_picker_finish(&m->picker,&effect.request,feedback,now))return AG_HOME_SOURCE_INVALID;
  }
 }
 return status;
}
ag_home_source_status ag_home_source_menu_consume(ag_home_source_menu *m,const ag_home_control_effect *e,uint64_t now){
 if(!e||!valid(m,now))return AG_HOME_SOURCE_INVALID;
 if(!m->owns_request)return AG_HOME_SOURCE_IGNORED;
 if(!e->faulted&&(!e->drained||!ag_control_request_equal(&e->drained_request,&m->command)))return AG_HOME_SOURCE_IGNORED;
 ag_home_source_feedback feedback=AG_HOME_SOURCE_FEEDBACK_UNCERTAIN;
 if(!e->faulted&&!e->stale){
  if(!e->completed||!e->action.has_result||!ag_control_response_matches(&e->completion.response,&m->command)||
     !ag_control_response_matches(&e->action.result,&m->command)||e->action.result.status!=e->completion.response.status||
     e->action.result.reason!=e->completion.response.reason)return AG_HOME_SOURCE_INVALID;
  switch(e->completion.response.status){
   case AG_CONTROL_REQUESTED:feedback=AG_HOME_SOURCE_FEEDBACK_REQUESTED;break;
   case AG_CONTROL_UNAVAILABLE:feedback=AG_HOME_SOURCE_FEEDBACK_DISABLED;break;
   case AG_CONTROL_REJECTED:feedback=AG_HOME_SOURCE_FEEDBACK_REJECTED;break;
   case AG_CONTROL_FAILED:feedback=AG_HOME_SOURCE_FEEDBACK_FAILED;break;
   case AG_CONTROL_UNCERTAIN:break;
  }
 }
 if(!ag_home_source_picker_finish(&m->picker,&m->selection,feedback,now))return AG_HOME_SOURCE_INVALID;
 forget(m);return AG_HOME_SOURCE_UPDATED;
}
bool ag_home_source_menu_view(const ag_home_source_menu *m,uint64_t now,ag_home_source_view *out){
 return valid(m,now)&&ag_home_source_picker_view(&m->picker,now,out);
}
