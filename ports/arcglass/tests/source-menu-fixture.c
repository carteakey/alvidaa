#define _POSIX_C_SOURCE 200809L
#include "source-menu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
enum {LEFT=0xf000,RIGHT=0xf001,UP=0xf002,DOWN=0xf003,OK=0xf00b,BACK=0xf048};
static uint64_t now;
static ag_home_source_catalog catalog(void){
 ag_home_source_catalog c={.revision=1,.count=8};
 const char *ids[]={"HDMI3","TV","HDMI1","AV","AirPlay","AnyviewCast","HDMI2","MusicSharing"};
 const char *names[]={"Xbox Series X","TV Channels","MacBook Pro","AV","AirPlay","Screen Sharing","Console du salon","Music Sharing"};
 for(unsigned i=0;i<c.count;i++){strcpy(c.items[i].id,ids[i]);strcpy(c.items[i].name,names[i]);c.items[i].enabled=1;c.items[i].kind=AG_HOME_SOURCE_OTHER;}
 c.items[0].kind=c.items[2].kind=c.items[6].kind=AG_HOME_SOURCE_HDMI;
 c.items[0].signal_known=1; /* Disconnected input is still selectable. */
 c.items[1].kind=AG_HOME_SOURCE_CHANNELS;c.items[2].active_known=c.items[2].active=1;
 return c;
}
static ag_home_source_picker picker(ag_home_source_catalog *c){
 ag_home_source_picker p;assert(ag_home_source_picker_init(&p,c,++now));assert(ag_home_source_picker_scope(&p,1,true,++now));assert(ag_home_source_picker_open(&p,1,++now));return p;
}
static ag_home_source_effect key(ag_home_source_picker *p,int symbol,int phase){
 ag_home_source_effect e;assert(ag_home_source_picker_native(p,1,symbol,phase==3?1:phase,phase==3?0x400:0,++now,&e)>=AG_HOME_SOURCE_INACTIVE);return e;
}
static ag_home_source_effect tap(ag_home_source_picker *p,int symbol){ag_home_source_effect down=key(p,symbol,1),up=key(p,symbol,2);return down.closed?down:up;}
static void unit(const char *mode){
 ag_home_source_catalog c=catalog();
 if(!strcmp(mode,"catalog")){
  strcpy(c.items[0].name,"Téléviseur — 東京 🎮");assert(ag_home_source_catalog_valid(&c));
  strcpy(c.items[2].name,c.items[0].name);assert(ag_home_source_catalog_valid(&c));
  const char *bad[]={"\xc0\xaf","\xed\xa0\x80","\xf4\x90\x80\x80","\xe2\x82","\x80","line\nfeed","\xc2\x80","\xe2\x80\xa8",""};
  for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++){ag_home_source_catalog b=c;strcpy(b.items[0].name,bad[i]);assert(!ag_home_source_catalog_valid(&b));}
  ag_home_source_catalog b=c;memset(b.items[0].name,'x',sizeof(b.items[0].name));assert(!ag_home_source_catalog_valid(&b));
  b=c;strcpy(b.items[1].id,b.items[0].id);assert(!ag_home_source_catalog_valid(&b));
  b=c;strcpy(b.items[0].id,"Xbox 🎮");assert(!ag_home_source_catalog_valid(&b));
  b=c;b.items[0].signal_known=0;b.items[0].signal=1;assert(!ag_home_source_catalog_valid(&b));
  b=c;b.items[0].active=2;assert(!ag_home_source_catalog_valid(&b));
  ag_home_action_catalog base={.revision=1},bindings;base.favorites[0].kind=AG_CONTROL_APP;strcpy(base.favorites[0].target,"exact.app");
  c.items[3].enabled=0;assert(ag_home_source_bindings(&c,&base,&bindings));assert(bindings.source_count==7&&!strcmp(bindings.sources[3].target,"AirPlay")&&!strcmp(bindings.favorites[0].target,"exact.app"));
  return;
 }
 if(!strcmp(mode,"cancel")){
  ag_home_action_catalog b={.revision=1,.source_count=1};b.sources[0].kind=AG_CONTROL_SOURCE;strcpy(b.sources[0].target,"HDMI3");ag_home_actions a;ag_home_action_effect e;
  assert(ag_home_actions_init(&a,&b,++now)&&ag_home_actions_scope(&a,1,true,++now));
  assert(ag_home_actions_source(&a,1,0,++now,&e)==AG_HOME_ACTION_QUEUED);ag_control_request q;assert(ag_home_actions_peek(&a,now,&q));ag_control_request foreign=q;foreign.token++;
  ag_home_actions before=a;assert(!ag_home_actions_cancel(&a,&foreign,++now)&&!memcmp(&before,&a,sizeof(a)));
  assert(ag_home_actions_cancel(&a,&q,++now)&&!ag_home_actions_take(&a,now,&foreign));
  assert(ag_home_actions_source(&a,1,0,++now,&e)==AG_HOME_ACTION_QUEUED&&ag_home_actions_take(&a,now,&foreign)&&foreign.token>q.token);
  assert(ag_home_actions_cancel(&a,&foreign,++now)&&a.in_flight);assert(ag_home_actions_source(&a,1,0,++now,&e)==AG_HOME_ACTION_BUSY);
  ag_control_response response={.request=foreign,.status=AG_CONTROL_REQUESTED,.reason=AG_CONTROL_REASON_NONE};
  assert(ag_home_actions_complete(&a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_STALE&&!e.has_result&&!a.in_flight);
  return;
 }
 if(!strcmp(mode,"empty")){
  c.count=0;ag_home_source_picker p=picker(&c);ag_home_source_view v;assert(!tap(&p,OK).choose&&!tap(&p,DOWN).choose);
  assert(ag_home_source_picker_view(&p,now,&v)&&v.empty&&v.is_open&&!v.count&&!v.pages);assert(tap(&p,BACK).closed);return;
 }
 ag_home_source_picker p=picker(&c);ag_home_source_view v;assert(p.selected==2);
 if(!strcmp(mode,"navigation")){
  tap(&p,RIGHT);assert(p.selected==2);tap(&p,DOWN);assert(p.selected==5);tap(&p,DOWN);assert(p.selected==7);
  assert(ag_home_source_picker_view(&p,now,&v)&&v.page==1&&v.pages==2&&v.count==2&&v.cards[1].selected&&v.cards[1].target_scale>1);
  ag_home_source_view owned=v;strcpy(p.catalog.items[7].name,"changed");assert(!strcmp(owned.cards[1].item.name,"Music Sharing"));
  tap(&p,UP);assert(p.selected==4);tap(&p,UP);assert(p.selected==1);tap(&p,LEFT);assert(p.selected==0);
  assert(ag_home_source_picker_view(&p,now,&v)&&v.cards[0].selected&&v.cards[0].item.signal_known&&!v.cards[0].item.signal);
  ag_home_source_effect e=tap(&p,OK);assert(e.choose&&!strcmp(e.request.id,"HDMI3")&&!e.request.channel_confirmed);assert(p.pending&&p.is_open);
  assert(!tap(&p,RIGHT).choose&&p.selected==0&&!tap(&p,OK).choose);
 }else if(!strcmp(mode,"fresh")){
  assert(!key(&p,OK,2).choose&&!key(&p,OK,3).choose&&!key(&p,OK,2).choose);
  key(&p,OK,1);tap(&p,LEFT);assert(!key(&p,OK,2).choose); /* navigation consumes old press */
  key(&p,OK,1);key(&p,0x1234,1);assert(!key(&p,OK,2).choose);
  key(&p,OK,1);assert(!key(&p,OK,3).choose);ag_home_source_effect e=key(&p,OK,2);assert(!e.choose&&p.confirming); /* TV confirmation */
  assert(!tap(&p,OK).choose&&!p.confirming); /* default Cancel */
 }else if(!strcmp(mode,"channels")){
  tap(&p,LEFT);assert(p.selected==1&&!tap(&p,OK).choose&&p.confirming&&!p.confirm_choice);
  assert(!key(&p,OK,3).choose);assert(!key(&p,OK,2).choose); /* held repeats cannot confirm */
  key(&p,OK,1);tap(&p,RIGHT);assert(!key(&p,OK,2).choose&&p.confirming&&p.confirm_choice);
  ag_home_source_effect e=tap(&p,OK);assert(e.choose&&e.request.channel_confirmed&&!strcmp(e.request.id,"TV"));
  assert(ag_home_source_picker_finish(&p,&e.request,AG_HOME_SOURCE_FEEDBACK_REQUESTED,++now)&&p.is_open&&!p.pending&&!p.catalog.items[1].active);
  assert(!tap(&p,OK).choose&&p.confirming);assert(!tap(&p,BACK).closed&&!p.confirming&&p.is_open);assert(tap(&p,BACK).closed);
  c.items[1].kind=AG_HOME_SOURCE_OTHER;p=picker(&c);tap(&p,LEFT);assert(!tap(&p,OK).choose&&p.confirming); /* exact TV ID also guarded */
 }else if(!strcmp(mode,"disabled")){
  c.items[2].enabled=0;p=picker(&c);ag_home_source_effect e=tap(&p,OK);assert(e.unavailable&&!e.choose&&!p.pending&&p.feedback==AG_HOME_SOURCE_FEEDBACK_DISABLED);
 }else if(!strcmp(mode,"refresh")){
  key(&p,OK,1);ag_home_source_catalog next=c;next.revision=2;next.items[2]=c.items[0];next.items[0]=c.items[2];strcpy(next.items[0].name,"Ordinateur — 東京");
  assert(ag_home_source_picker_rebind(&p,&next,++now)&&p.selected==0&&!key(&p,OK,2).choose);
  ag_home_source_effect e=tap(&p,OK);assert(e.choose&&!strcmp(e.request.id,"HDMI1")&&e.request.revision==2);
  ag_home_source_request wrong=e.request;wrong.generation++;assert(!ag_home_source_picker_finish(&p,&wrong,AG_HOME_SOURCE_FEEDBACK_REQUESTED,++now)&&p.pending);
  next.revision=3;assert(ag_home_source_picker_rebind(&p,&next,++now)&&!p.pending&&!ag_home_source_request_current(&p,&e.request,now));
  assert(!ag_home_source_picker_finish(&p,&e.request,AG_HOME_SOURCE_FEEDBACK_REQUESTED,++now));
  e=tap(&p,OK);assert(e.choose&&e.request.generation>wrong.generation-1);
 }else if(!strcmp(mode,"scope")){
  ag_home_source_effect e=tap(&p,OK);assert(e.choose);assert(ag_home_source_picker_scope(&p,1,false,++now)&&!p.pending&&!p.is_open);
  ag_home_source_picker before=p;assert(!ag_home_source_picker_scope(&p,1,true,++now)&&!memcmp(&before,&p,sizeof(p)));
  assert(ag_home_source_picker_scope(&p,2,true,++now)&&ag_home_source_picker_open(&p,2,++now));
  assert(!ag_home_source_request_current(&p,&e.request,now));assert(ag_home_source_picker_native(&p,1,OK,1,0,++now,&e)==AG_HOME_SOURCE_INACTIVE&&!e.choose);
  before=p;assert(ag_home_source_picker_native(&p,2,-1,1,0,++now,&e)==AG_HOME_SOURCE_INVALID&&!memcmp(&before,&p,sizeof(p)));
  assert(!ag_home_source_picker_view(&p,0,&v));
 }else if(!strcmp(mode,"limit")){
  p.generation=UINT64_MAX;key(&p,OK,1);ag_home_source_picker before=p;ag_home_source_effect e;
  assert(ag_home_source_picker_native(&p,1,OK,2,0,++now,&e)==AG_HOME_SOURCE_INVALID&&!e.choose&&!memcmp(&before,&p,sizeof(p)));
 }else assert(0);
}
static uint64_t clock_ms(void){struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static ag_home_source_effect menu_key(ag_home_source_menu *m,int symbol,int type){ag_home_source_effect e;assert(ag_home_source_menu_native(m,1,symbol,type,0,++now,&e)>=AG_HOME_SOURCE_INACTIVE);return e;}
static void menu_tap(ag_home_source_menu *m,int symbol){menu_key(m,symbol,1);menu_key(m,symbol,2);}
static void integration(int argc,char **argv){
 assert(argc==5);const char *mode=argv[1];ag_home_source_catalog c=catalog();
 ag_home_action_catalog base={.revision=1},bindings;base.favorites[0].kind=AG_CONTROL_APP;strcpy(base.favorites[0].target,"exact.app");
 c.items[0].enabled=0; /* compaction differs from UI indices */
 assert(ag_home_source_bindings(&c,&base,&bindings));
 ag_control_client_config config={.peer_uid=(uint32_t)strtoul(argv[3],0,10),.peer_pid=(uint32_t)strtoul(argv[4],0,10),.timeout_ms=!strcmp(mode,"cancel-sent")?2000:150};strcpy(config.directory,argv[2]);
 ag_home_control_loop *loop=ag_home_control_create(&config,&bindings,0);assert(loop&&ag_home_control_scope(loop,1,true,++now));
 ag_home_source_menu m;assert(ag_home_source_menu_init(&m,loop,&c,now)&&ag_home_source_menu_scope(&m,1,true,++now)&&ag_home_source_menu_open(&m,1,++now));
 ag_home_control_effect result={0};ag_home_action_effect action;
 if(!strcmp(mode,"foreign")){
  assert(ag_home_control_submit(loop,1,(ag_home_scene_intent){AG_HOME_INTENT_FAVORITE,0},++now,&action)==AG_HOME_ACTION_QUEUED);
  menu_tap(&m,OK);assert(!m.owns_request&&!m.picker.pending&&m.picker.feedback==AG_HOME_SOURCE_FEEDBACK_BUSY);
  menu_tap(&m,BACK); /* must not cancel somebody else's app */
 }else if(!strcmp(mode,"renamed")){
  key(&m.picker,OK,1);ag_home_source_catalog next=c;next.revision=2;next.items[2]=c.items[6];next.items[6]=c.items[2];strcpy(next.items[6].name,"Apple MacBook — 東京");
  assert(ag_home_source_bindings(&next,&bindings,&bindings));assert(ag_home_control_rebind(loop,&bindings,++now)&&ag_home_source_menu_rebind(&m,&next,now));
  menu_key(&m,OK,2);assert(!m.owns_request);menu_tap(&m,OK);assert(m.owns_request&&!strcmp(m.command.target,"HDMI1"));
 }else if(!strcmp(mode,"channels-command")){
  menu_tap(&m,LEFT);menu_tap(&m,OK);assert(m.picker.confirming&&!m.owns_request);
  assert(ag_home_control_poll(loop,++now,&result)&&!result.drained);
  menu_tap(&m,RIGHT);menu_tap(&m,OK);assert(m.owns_request&&m.selection.channel_confirmed&&!strcmp(m.command.target,"TV"));
 }else if(!strcmp(mode,"stale-revision")){
  bindings.revision=2;assert(ag_home_control_rebind(loop,&bindings,++now));menu_tap(&m,OK);
  assert(!m.owns_request&&!m.picker.pending&&m.picker.feedback==AG_HOME_SOURCE_FEEDBACK_REJECTED);
 }else{menu_tap(&m,OK);assert(m.owns_request&&!strcmp(m.command.target,"HDMI1"));}
 if(!strcmp(mode,"cancel-queued")||!strcmp(mode,"refresh-queued")||!strcmp(mode,"scope-queued")){
  ag_control_request owned=m.command,foreign=owned;foreign.token++;
  assert(!ag_home_control_cancel(loop,&foreign,++now));
  if(!strcmp(mode,"cancel-queued"))menu_tap(&m,BACK);
  else if(!strcmp(mode,"refresh-queued")){c.revision=2;assert(ag_home_source_menu_rebind(&m,&c,++now));}
  else{assert(ag_home_source_menu_scope(&m,1,false,++now));assert(ag_home_control_scope(loop,1,false,now));}
  assert(!m.owns_request&&!ag_home_control_current_request(loop,now,&foreign));
  assert(ag_home_control_poll(loop,++now,&result)&&!result.drained);
 }else if(strcmp(mode,"stale-revision")){
  assert(ag_home_control_poll(loop,++now,&result));
  if(!strcmp(mode,"cancel-sent")){
   assert(getchar()=='x');menu_tap(&m,BACK);assert(!m.owns_request); /* peer observed full command */
  }
  uint64_t start=clock_ms();
  while(!result.drained){assert(clock_ms()-start<3000);assert(ag_home_control_poll(loop,++now,&result));struct timespec pause={0,1000000};nanosleep(&pause,0);}
  if(!strcmp(mode,"cancel-sent"))assert(result.stale&&!result.completed&&!result.action.has_result);
  else{
   ag_home_source_menu before=m;ag_home_control_effect wrong=result;wrong.drained_request.token++;
   assert(ag_home_source_menu_consume(&m,&wrong,now)==AG_HOME_SOURCE_IGNORED&&!memcmp(&before,&m,sizeof(m)));
   if(strcmp(mode,"foreign")){
    wrong=result;wrong.completion.response.request.token++;
    assert(ag_home_source_menu_consume(&m,&wrong,now)==AG_HOME_SOURCE_INVALID&&!memcmp(&before,&m,sizeof(m)));
   }
   assert(ag_home_source_menu_consume(&m,&result,now)==(!strcmp(mode,"foreign")?AG_HOME_SOURCE_IGNORED:AG_HOME_SOURCE_UPDATED));
   if(strcmp(mode,"foreign")){assert(!m.owns_request&&!m.picker.pending&&m.picker.is_open);assert(m.picker.feedback==(!strcmp(mode,"timeout")?AG_HOME_SOURCE_FEEDBACK_UNCERTAIN:AG_HOME_SOURCE_FEEDBACK_REQUESTED));assert(m.picker.catalog.items[m.picker.selected].active==(!strcmp(mode,"channels-command")?0:1));}
  }
  assert(ag_home_source_menu_consume(&m,&result,now)==AG_HOME_SOURCE_IGNORED);
 }
 for(unsigned i=0;i<20;i++)assert(ag_home_control_poll(loop,++now,&result)&&!result.drained); /* never replay */
 if(strcmp(mode,"scope-queued"))assert(ag_home_source_menu_close(&m,1,++now));
 assert(ag_home_control_request_stop(loop,++now)&&ag_home_control_destroy(loop));
 puts("passed integration");
}
int main(int argc,char **argv){assert(argc>=2);if(argc==2){unit(argv[1]);puts("passed unit");}else integration(argc,argv);return 0;}
