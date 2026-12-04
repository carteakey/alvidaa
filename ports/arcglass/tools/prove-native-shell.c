/* Offline integrated native shell. Real C/GLES and worker threads, private
 * local mock peers only. All scope/return observations here are explicit mocks. */
#define main ag_shell_unused_preview_main
#include "preview-native-home.c"
#undef main
#include "session.h"
#include "bindings.h"
#include "modal-font.h"
#include <assert.h>
enum {SL=0xf000,SR=0xf001,SU=0xf002,SD=0xf003,SO=0xf00b,SB=0xf048};
struct shell_proof {
 ag_home_shell shell;ag_home_work_loop jobs;ag_home_work_worker *worker;ag_home_control_loop *control;
 ag_home_renderer *renderer;uint64_t now,epoch;unsigned commits,frames,commands,hidden;
 ag_home_session session;unsigned barriers;
 bool gpu,fault_upload;int output,data;unsigned char *pixels;
};
static void check(bool ok,const char *msg){if(!ok)fatal(msg);}
static bool mock_barrier(void *user,ag_home_transition transition,uint64_t epoch,uint64_t now){struct shell_proof *p=user;check(transition!=AG_HOME_TRANSITION_NONE&&epoch==p->epoch&&now==p->now,"Mock barrier context mismatch");p->barriers++;return true;}
static ag_home_source_catalog source_fixture(void){
 ag_home_source_catalog c={.revision=1,.count=8};
 const char *ids[]={"HDMI3","TV","HDMI1","AV","AirPlay","AnyviewCast","HDMI2","MusicSharing"};
 const char *names[]={"Xbox Series X","TV Channels","MacBook Pro","AV","AirPlay","Screen Sharing","HDMI 2","Music Sharing"};
 for(unsigned i=0;i<c.count;i++){strcpy(c.items[i].id,ids[i]);strcpy(c.items[i].name,names[i]);c.items[i].enabled=1;}
 c.items[0].kind=AG_HOME_SOURCE_HDMI;c.items[0].signal_known=1;c.items[1].kind=AG_HOME_SOURCE_CHANNELS;
 c.items[2].active_known=c.items[2].active=1;return c;
}
static ag_home_runtime_commit_status shell_upload(void *user,const ag_home_work_result *r){
 struct shell_proof *p=user;p->commits++;if(p->fault_upload)return AG_HOME_RUNTIME_COMMIT_CONTEXT_LOST;if(!p->gpu)return AG_HOME_RUNTIME_COMMIT_APPLIED;char error[512];
 if(r->request.kind==AG_HOME_WORK_MODAL||r->request.asset.kind==AG_HOME_RUNTIME_WORK_PAGE){
  ag_home_texture_replacement item={.index=12,.texture=r->page};
  check(ag_home_renderer_replace(p->renderer,&item,1,error,sizeof(error)),error);
 }else{
  /* Shared modal/gallery slot always retires before a wallpaper transaction,
   * even when the runtime's gallery-loaded bit no longer describes that slot. */
  const unsigned char black[3]={0};ag_home_texture_replacement stub={.index=12,.texture={.width=1,.height=1,.rgba=black,.bytes=3,.format=AG_HOME_PIXEL_RGB8}};
  check(ag_home_renderer_replace(p->renderer,&stub,1,error,sizeof(error)),error);
  ag_home_texture_replacement items[3];for(unsigned i=0;i<3;i++)items[i]=(ag_home_texture_replacement){.index=i,.texture=r->assets.textures[i]};
  if(!ag_home_renderer_replace(p->renderer,items,3,error,sizeof(error)))return AG_HOME_RUNTIME_COMMIT_PAGE_RETIRED;
 }
 return AG_HOME_RUNTIME_COMMIT_APPLIED;
}
static void pump(struct shell_proof *p){
 for(unsigned i=0;i<5000;i++){
  ag_home_quad q[64];ag_home_session_effect e;check(ag_home_session_step(&p->session,20,14,shell_upload,p,++p->now,q,64,&e)&&!e.finished,"Session step failed");if(e.control.completed)p->commands++;
  ag_control_request request;
  if(!p->jobs.offered&&!p->jobs.running&&!ag_home_control_current_request(p->control,p->now,&request)&&!e.waiting)return;
  struct timespec pause={0,1000000};nanosleep(&pause,NULL);
 }fatal("Offline shell did not settle");
}
static ag_home_shell_effect shell_key(struct shell_proof *p,int symbol,int type){
 ag_home_shell_effect e;check(ag_home_session_native(&p->session,p->epoch,symbol,type,0,++p->now,&e)>=AG_HOME_INPUT_IGNORED,"Shell input rejected");return e;
}
static ag_home_shell_effect shell_tap(struct shell_proof *p,int symbol){shell_key(p,symbol,1);return shell_key(p,symbol,2);}
static void capture(struct shell_proof *p,const char *name){
 pump(p);p->now+=200;ag_home_quad q[64];size_t n;bool waiting;
 check(ag_home_shell_build(&p->shell,20,14,++p->now,q,64,&n,&waiting)&&!waiting,"Shell frame not ready");
 if(p->gpu)native_capture(p->renderer,p->output,name,q,n,p->pixels);p->frames++;
}
int main(int argc,char **argv){
 if(argc!=9)fatal("Usage: prove-native-shell <Mac-ANGLE-dir|none> <pack> <NEW-output> <private-peer-dir> <peer-uid> <peer-pid> <source-port> <scenario>");
 char pack[PATH_MAX];check(realpath(argv[2],pack)!=NULL,"Missing wallpaper pack");ag_home_wallpaper_catalog choices;read_wallpaper_catalog(pack,&choices);
 check(!mkdir(argv[3],0700),"NEW output directory required");struct shell_proof p={.epoch=1,.gpu=strcmp(argv[1],"none")!=0};
 p.output=open(argv[3],O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);check(p.output>=0&&!mkdirat(p.output,"data",0700),"Output directory failed");
 p.data=openat(p.output,"data",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);check(p.data>=0,"Data directory failed");
 ag_home_preferences prefs;check(ag_home_preferences_defaults(&prefs),"Invalid defaults");strcpy(prefs.wallpaper_id,choices.items[0].id);
 struct scene source={0};ag_home_catalog catalog;check(load_wallpaper_initial(&source,&catalog,&choices,pack,prefs.wallpaper_id)==0,"Initial wallpaper failed");
 ag_home_texture background=source.textures[2];check(background.format==AG_HOME_PIXEL_RGB8,"Proof requires RGB wallpaper pack");
 if(p.gpu){open_host(argv[1]);char error[512];p.renderer=ag_home_renderer_prepare(resolve_measured_gl,&host,source.textures,source.texture_count,error,sizeof(error));check(p.renderer!=NULL,error);p.pixels=malloc((size_t)1920*1080*4);check(p.pixels!=NULL,"Readback allocation failed");}
 for(size_t i=0;i<source.texture_count;i++)if(i!=2)free((void *)source.textures[i].rgba);
 ag_home_source_catalog sources=source_fixture();ag_home_action_catalog base,bindings;
 {char path[256],text[AG_HOME_BINDINGS_BYTES+1];int n=snprintf(path,sizeof(path),"%s/bindings.txt",argv[4]);check(n>0&&(size_t)n<sizeof(path),"Binding path too long");
  int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);check(fd>=0,"Reviewed bindings missing");ssize_t bytes=read(fd,text,sizeof(text));check(!close(fd)&&bytes>0&&ag_home_bindings_parse(text,(size_t)bytes,&base),"Reviewed bindings refused");}
 check(ag_home_source_bindings(&sources,&base,&bindings),"Source bindings rejected");
 ag_control_client_config config={.peer_uid=(uint32_t)strtoul(argv[5],NULL,10),.peer_pid=(uint32_t)strtoul(argv[6],NULL,10),.timeout_ms=1000};check(strlen(argv[4])<sizeof(config.directory),"Peer directory too long");strcpy(config.directory,argv[4]);
 p.control=ag_home_control_create(&config,&bindings,0);check(p.control!=NULL,"Control worker failed");ag_home_scene_assets assets=catalog.assets;assets.texture_count=13;
 check(ag_home_shell_init(&p.shell,p.control,&assets,&choices,0,&prefs,&sources,10,0)&&ag_home_shell_scope(&p.shell,p.epoch,true,++p.now),"Shell init/scope failed");
 ag_home_work_config wc={.reference=catalog,.choices=choices,.private_data_fd=p.data,.font=&modal_font,.source_port=(unsigned)strtoul(argv[7],NULL,10),.source_timeout_ms=300};check(strlen(pack)<sizeof(wc.pack_directory),"Pack path too long");strcpy(wc.pack_directory,pack);
 if(!strcmp(argv[8],"held-source"))wc.source_timeout_ms=1500;
 p.worker=ag_home_work_worker_create(&wc);check(p.worker&&ag_home_work_loop_init(&p.jobs,&p.shell,p.worker,&bindings,p.now),"CPU worker failed");
 check(ag_home_session_init(&p.session,&p.shell,&p.jobs,120000,!strcmp(argv[8],"denied")?NULL:mock_barrier,&p,p.now),"Session initialization failed");
 capture(&p,"deck.rgba");
 if(!strcmp(argv[8],"channels-shortcut")){
  shell_tap(&p,SD);shell_tap(&p,SR);shell_tap(&p,SR);shell_tap(&p,SO);
  check(p.shell.sources.picker.is_open&&p.shell.sources.picker.confirming&&!p.shell.sources.picker.confirm_choice&&!p.shell.sources.owns_request&&!p.jobs.refresh_requested,"Channels tile bypassed confirmation");
  capture(&p,"channels-shortcut.rgba");shell_tap(&p,SO);check(!p.shell.sources.picker.confirming,"Channel Cancel failed");goto cleanup;
 }
 if(!strcmp(argv[8],"denied")){
  ag_home_shell_effect e;check(ag_home_session_native(&p.session,p.epoch,SO,1,0,++p.now,&e)==AG_HOME_INPUT_UPDATED,"Denied test press failed");
  check(ag_home_session_native(&p.session,p.epoch,SO,2,0,++p.now,&e)==AG_HOME_INPUT_INACTIVE&&p.session.finished,"Missing provider barrier did not end session");goto cleanup;
 }
 if(!strcmp(argv[8],"expiry")){
  p.now=p.session.deadline_ms;ag_home_quad q[64];ag_home_session_effect e;
  check(ag_home_session_step(&p.session,20,14,shell_upload,&p,p.now,q,64,&e)&&e.finished&&e.recovery_required&&!e.draw,"Immutable expiry did not end session");goto cleanup;
 }
 if(!strcmp(argv[8],"context-loss")){
  p.fault_upload=true;check(ag_home_shell_open_sources(&p.shell,p.epoch,++p.now),"Fault modal entry failed");
  for(unsigned i=0;i<2000&&!p.session.finished;i++){ag_home_quad q[64];ag_home_session_effect e;
   bool ok=ag_home_session_step(&p.session,20,14,shell_upload,&p,++p.now,q,64,&e);
   if(!ok)check(e.recovery_required&&!e.draw&&p.shell.faulted,"Context loss did not request recovery");
   struct timespec pause={0,1000000};nanosleep(&pause,NULL);
  }check(p.session.finished&&p.commits==1,"Context loss kept the session alive");goto cleanup;
 }
 /* An A-to-B-to-A modal must not accept an old CPU result at the same epoch. */
 check(ag_home_shell_open_sources(&p.shell,p.epoch,++p.now),"Sources entry failed");ag_home_modal_work stale;check(ag_home_shell_take_modal(&p.shell,++p.now,&stale),"Modal reservation missing");
 shell_tap(&p,SB);check(ag_home_shell_open_sources(&p.shell,p.epoch,++p.now),"Sources re-entry failed");
 check(ag_home_shell_complete_modal(&p.shell,&stale,false,NULL,NULL,++p.now)==AG_HOME_RUNTIME_COMPLETION_STALE,"Closed modal job survived re-entry");
 capture(&p,"sources.rgba");unsigned commits=p.commits;
 shell_tap(&p,SL);capture(&p,"sources-hover.rgba");check(p.commits==commits,"Hover unnecessarily uploaded text");
 shell_tap(&p,SO);check(p.shell.sources.picker.confirming&&!p.shell.sources.owns_request,"Channel confirmation dispatched early");capture(&p,"channels-confirm.rgba");
 shell_tap(&p,SO);check(!p.shell.sources.picker.confirming,"Default Cancel failed");
 shell_tap(&p,SL);check(shell_tap(&p,SO).transition==AG_HOME_TRANSITION_SOURCE,"Source intent not forwarded");pump(&p);check(p.shell.sources.picker.feedback==AG_HOME_SOURCE_FEEDBACK_REQUESTED,"Source feedback not delivered");capture(&p,"source-requested.rgba");shell_tap(&p,SB);
 check(ag_home_work_loop_refresh(&p.jobs,++p.now),"Refresh not queued");
 if(!strcmp(argv[8],"held-source")){
  ag_home_quad q[64];ag_home_session_effect e;check(ag_home_session_step(&p.session,20,14,shell_upload,&p,++p.now,q,64,&e),"Held source start failed");
  puts("await-source");fflush(stdout);check(getchar()=='x',"Missing held-peer admission");
  for(unsigned i=0;i<500;i++){shell_tap(&p,i%2?SL:SR);check(ag_home_session_step(&p.session,20,14,shell_upload,&p,++p.now,q,64,&e)&&!e.work.completed,"Held source blocked or completed before peer release");}
  puts("owner500");fflush(stdout);
 }
 pump(&p);
 if(!strcmp(argv[8],"refresh-fail"))check(p.shell.sources.picker.catalog.revision==1,"Bad refresh changed catalog");
 else check(p.shell.sources.picker.catalog.revision==2,"Read-only source refresh failed");
 check(ag_home_shell_open_recovery(&p.shell,p.epoch,++p.now),"Recovery entry failed");capture(&p,"stock-confirm.rgba");unsigned commands=p.commands;
 shell_tap(&p,SO);pump(&p);check(!p.shell.recovery&&p.commands==commands,"Recovery Cancel dispatched a command");
 check(ag_home_shell_open_recovery(&p.shell,p.epoch,++p.now),"Recovery re-entry failed");shell_tap(&p,SR);check(shell_tap(&p,SO).transition==AG_HOME_TRANSITION_STOCK,"Confirmed recovery missing");pump(&p);
 check(p.shell.recovery&&p.shell.recovery_feedback==AG_HOME_SOURCE_FEEDBACK_DISABLED,"Unsupported stock operation pretended to succeed");shell_tap(&p,SB);
 shell_tap(&p,SU);check(shell_tap(&p,SO).transition==AG_HOME_TRANSITION_SETTINGS,"Stock Settings intent missing");pump(&p);check(p.shell.home.input.active&&p.shell.last_result.status==AG_CONTROL_UNAVAILABLE,"Settings reply changed scope");capture(&p,"settings-unavailable.rgba");shell_tap(&p,SD);
 check(shell_tap(&p,SO).transition==AG_HOME_TRANSITION_APP,"App intent missing");pump(&p);capture(&p,"before-return.rgba");
 for(unsigned i=0;i<500;i++){
  check(ag_home_session_scope(&p.session,p.epoch,false,++p.now),"Hide failed");ag_home_quad q[64];size_t n=99;bool waiting;
  check(!ag_home_shell_build(&p.shell,20,14,++p.now,q,64,&n,&waiting)&&!n,"Hidden shell produced a frame");p.hidden++;
  check(ag_home_session_scope(&p.session,++p.epoch,true,++p.now),"Return failed");
 }
 commits=p.commits;capture(&p,"after-return.rgba");check(p.commits==commits,"Warm return uploaded assets");
 /* Gallery owns the same slot, then Sources must repaint instead of reusing
  * the gallery texture under a stale modal-loaded flag. */
 shell_tap(&p,SU);shell_tap(&p,SR);shell_tap(&p,SO);capture(&p,"gallery.rgba");shell_tap(&p,SR);shell_tap(&p,SO);pump(&p);
 check(p.shell.home.picker.current==1&&!p.shell.home.picker.is_open,"Worker wallpaper transaction failed");capture(&p,"wallpaper-applied.rgba");
 check(ag_home_shell_open_sources(&p.shell,p.epoch,++p.now),"Sources after gallery failed");capture(&p,"sources-after-gallery.rgba");shell_tap(&p,SB);
 /* A deliberately invalid private staging file fails saving without erasing
  * the desired selection. BACK explicitly retries after it is repaired. */
 int bad=openat(p.data,"preferences.pending",O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0644);check(bad>=0&&!close(bad),"Failure fixture failed");
 ag_home_preferences changed=p.shell.home.preferences.desired;unsigned char tmp=changed.favorite_order[0];changed.favorite_order[0]=changed.favorite_order[1];changed.favorite_order[1]=tmp;
 check(ag_home_preference_jobs_submit(&p.shell.home.preferences,&changed),"Changed preference rejected");pump(&p);check(ag_home_preference_jobs_state(&p.shell.home.preferences)==AG_HOME_PREFERENCE_JOB_UNSAVED,"Failed save was hidden");capture(&p,"save-failed.rgba");
 check(!unlinkat(p.data,"preferences.pending",0),"Failure fixture cleanup failed");shell_tap(&p,SB);pump(&p);check(ag_home_preference_jobs_state(&p.shell.home.preferences)==AG_HOME_PREFERENCE_JOB_SAVED,"Explicit save retry failed");
 ag_home_preferences reloaded;char error[192];check(ag_home_preferences_load(p.data,&reloaded,error,sizeof(error))==AG_HOME_PREFERENCES_LOADED&&!memcmp(reloaded.favorite_order,changed.favorite_order,6),"Saved preferences did not reload");
 /* Static owner stepping stops drawing; changing the clock redraws once. */
 {ag_home_quad q[64];ag_home_session_effect e;p.now+=200;check(ag_home_session_step(&p.session,20,14,shell_upload,&p,p.now,q,64,&e),"Idle step failed");
  check(ag_home_session_step(&p.session,20,14,shell_upload,&p,++p.now,q,64,&e)&&!e.draw&&e.wait_ms==20,"Static session kept drawing");
  check(ag_home_session_step(&p.session,20,15,shell_upload,&p,++p.now,q,64,&e)&&e.draw,"Clock did not invalidate frame");}
cleanup:
 check(ag_home_session_end(&p.session,++p.now),"Final session revoke failed");
 check(ag_home_work_worker_destroy(p.worker),"CPU worker did not join");check(ag_home_control_request_stop(p.control,++p.now)&&ag_home_control_destroy(p.control),"Control worker did not join");
 if(p.gpu)ag_home_renderer_destroy(p.renderer);free((void *)background.rgba);free(p.pixels);close(p.data);close(p.output);
 printf("{\"scope\":\"offline-native-shell\",\"gpu\":%s,\"mockedLifecycle\":true,\"frames\":%u,\"hiddenSkips\":%u,\"commands\":%u,\"barriers\":%u,\"commits\":%u,\"tvContacted\":false,\"helperContacted\":false}\n",p.gpu?"true":"false",p.frames,p.hidden,p.commands,p.barriers,p.commits);return 0;
}
