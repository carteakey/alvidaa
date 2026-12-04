#include "work-loop.h"
#include <limits.h>
#include <string.h>
static bool valid(const ag_home_work_loop *l,uint64_t now){return l&&l->shell&&l->worker&&!l->faulted&&now<=INT64_MAX&&now>=l->last_ms;}
bool ag_home_work_loop_init(ag_home_work_loop *l,ag_home_shell *s,ag_home_work_worker *w,const ag_home_action_catalog *bindings,uint64_t now){
 if(!l||!s||!w||now>INT64_MAX||!ag_home_action_catalog_valid(bindings)||bindings->revision!=s->sources.picker.catalog.revision)return false;
 *l=(ag_home_work_loop){.shell=s,.worker=w,.bindings=*bindings,.last_ms=now};return true;
}
bool ag_home_work_loop_refresh(ag_home_work_loop *l,uint64_t now){
 if(!valid(l,now)||l->bindings.revision==UINT64_MAX)return false;l->refresh_requested=true;l->last_ms=now;return true;
}
bool ag_home_work_loop_rebind(ag_home_work_loop *l,const ag_home_source_catalog *sources,const ag_home_action_catalog *bindings,uint64_t now){
 if(!valid(l,now)||!ag_home_shell_sources_rebind(l->shell,sources,bindings,now))return false;
 l->bindings=*bindings;if(bindings->revision==UINT64_MAX)l->refresh_requested=false;l->last_ms=now;return true;
}
bool ag_home_work_loop_retry_save(ag_home_work_loop *l,uint64_t now){
 if(!valid(l,now)||!ag_home_preference_jobs_retry(&l->shell->home.preferences))return false;l->last_ms=now;return true;
}
struct commit {ag_home_work_upload upload;void *user;const ag_home_work_result *result;ag_home_runtime_commit_status status;};
static ag_home_runtime_commit_status runtime_upload(void *user,const ag_home_runtime_work *w){struct commit *c=user;(void)w;c->status=c->upload(c->user,c->result);return c->status;}
static bool modal_upload(void *user){struct commit *c=user;c->status=c->upload(c->user,c->result);return c->status==AG_HOME_RUNTIME_COMMIT_APPLIED;}
static bool same_request(const ag_home_work_request *a,const ag_home_work_request *b){
 if(a->token!=b->token||a->kind!=b->kind)return false;
 switch(a->kind){
 case AG_HOME_WORK_ASSET:return a->asset.kind==b->asset.kind&&a->asset.token==b->asset.token&&a->asset.epoch==b->asset.epoch&&a->asset.generation==b->asset.generation&&a->asset.view_revision==b->asset.view_revision&&a->asset.asset_revision==b->asset.asset_revision&&a->asset.index==b->asset.index;
 case AG_HOME_WORK_MODAL:return a->modal.token==b->modal.token&&a->modal.epoch==b->modal.epoch&&a->modal.generation==b->modal.generation&&a->modal.asset_revision==b->modal.asset_revision&&a->modal.wallpaper_index==b->modal.wallpaper_index&&ag_home_modal_content_equal(&a->modal.content,&b->modal.content);
 case AG_HOME_WORK_SAVE:return a->save.token==b->save.token&&a->save.revision==b->save.revision&&!memcmp(a->save.preferences.favorite_order,b->save.preferences.favorite_order,AG_HOME_FAVORITES)&&!strcmp(a->save.preferences.wallpaper_id,b->save.preferences.wallpaper_id);
 case AG_HOME_WORK_SOURCES:return a->source_revision==b->source_revision;
 }return false;
}
static bool accept(ag_home_work_loop *l,ag_home_work_result *r,ag_home_work_upload upload,void *user,uint64_t now,ag_home_work_effect *out){
 if(!l->running||!same_request(&l->request,&r->request))return false;
 l->running=false;out->completed=true;out->kind=r->request.kind;
 struct commit c={.upload=upload,.user=user,.result=r,.status=AG_HOME_RUNTIME_COMMIT_RETAINED};
 if(r->request.kind==AG_HOME_WORK_ASSET){
  ag_home_scene_assets assets=r->assets.catalog.assets;assets.texture_count=13;
  out->completion=ag_home_runtime_complete(&l->shell->home,&r->request.asset,r->prepared,
   r->request.asset.kind==AG_HOME_RUNTIME_WORK_WALLPAPER&&r->prepared?&assets:NULL,
   upload?runtime_upload:NULL,&c,now);
  if(out->completion==AG_HOME_RUNTIME_COMPLETION_APPLIED||out->completion==AG_HOME_RUNTIME_COMPLETION_CONTEXT_LOST||c.status==AG_HOME_RUNTIME_COMMIT_PAGE_RETIRED)l->shell->modal_loaded=false;
 }else if(r->request.kind==AG_HOME_WORK_MODAL){
  out->completion=ag_home_shell_complete_modal(l->shell,&r->request.modal,r->prepared,upload?modal_upload:NULL,&c,now);
  if(c.status==AG_HOME_RUNTIME_COMMIT_CONTEXT_LOST||c.status==AG_HOME_RUNTIME_COMMIT_PAGE_RETIRED){ag_home_shell_fault(l->shell);return false;}
 }else if(r->request.kind==AG_HOME_WORK_SAVE){
  if(!ag_home_preference_jobs_complete(&l->shell->home.preferences,r->request.save.token,r->saved))return false;
  out->save_completed=true;out->saved=r->saved;
 }else{
  if(r->request.source_revision<=l->bindings.revision)return true;
  if(r->prepared&&r->sources.revision==r->request.source_revision&&r->sources.revision>l->bindings.revision){
   ag_home_action_catalog bindings;
   if(!ag_home_source_bindings(&r->sources,&l->bindings,&bindings)||!ag_home_shell_sources_rebind(l->shell,&r->sources,&bindings,now))return false;
   l->bindings=bindings;out->source_refreshed=true;
  }else{out->source_failed=true;l->shell->source_refresh_failed=true;}
 }
 return out->completion!=AG_HOME_RUNTIME_COMPLETION_INVALID;
}
static bool reserve(ag_home_work_loop *l,uint64_t now){
 if(l->serial==UINT64_MAX)return false;
 ag_home_work_request q={.token=l->serial+1};
 if(ag_home_shell_take_modal(l->shell,now,&q.modal))q.kind=AG_HOME_WORK_MODAL;
 else if(ag_home_preference_jobs_take(&l->shell->home.preferences,&q.save))q.kind=AG_HOME_WORK_SAVE;
 else if(l->refresh_requested){q.kind=AG_HOME_WORK_SOURCES;q.source_revision=l->bindings.revision+1;l->refresh_requested=false;}
 else if(!l->shell->recovery&&!l->shell->sources.picker.is_open&&!l->shell->modal_busy&&ag_home_runtime_take_work(&l->shell->home,now,&q.asset))q.kind=AG_HOME_WORK_ASSET;
 else return false;
 l->request=q;l->serial=q.token;l->offered=true;return true;
}
bool ag_home_work_loop_poll(ag_home_work_loop *l,ag_home_work_upload upload,void *user,uint64_t now,ag_home_work_effect *out){
 if(out)*out=(ag_home_work_effect){0};if(!out||!valid(l,now))return false;
 l->last_ms=now;ag_home_work_result result;
 if(ag_home_work_worker_take(l->worker,&result)){
  bool accepted=accept(l,&result,upload,user,now,out);ag_home_work_result_release(&result);if(!accepted)goto fault;
 }
 if(ag_home_work_worker_exited(l->worker))goto fault;
 if(!l->running){
  if(!l->offered)(void)reserve(l,now);
  if(l->offered){
   /* Discard an unsubmitted stale UI reservation through its normal owner
    * completion. Saves are deliberately independent of visible scope. */
   bool stale=l->request.kind==AG_HOME_WORK_ASSET?!ag_home_runtime_work_current(&l->shell->home,&l->request.asset,now):
    l->request.kind==AG_HOME_WORK_MODAL?!ag_home_shell_modal_current(l->shell,&l->request.modal,now):false;
   if(stale){ag_home_work_result stale_result={.request=l->request};l->running=true;l->offered=false;if(!accept(l,&stale_result,upload,user,now,out))goto fault;}
   else if(ag_home_work_worker_submit(l->worker,&l->request)){l->offered=false;l->running=true;}
  }
 }
 return true;
fault:l->faulted=true;out->faulted=true;ag_home_shell_fault(l->shell);(void)ag_home_work_worker_stop(l->worker);return false;
}
