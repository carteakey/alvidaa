#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "work-worker.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
struct ag_home_work_worker {
 ag_home_work_config config;
 pthread_t thread;pthread_mutex_t mutex;int wake[2],data_fd;
 _Atomic bool stop,exited;
 bool busy,ready,joined;
 uint64_t last_token;
 ag_home_work_request request;
 ag_home_work_result result;
 ag_home_texture background;
 uint64_t background_revision;
};
void ag_home_work_result_release(ag_home_work_result *r){if(!r)return;ag_home_assets_release(&r->assets);free((void *)r->page.rgba);memset(r,0,sizeof(*r));}
static bool cancelled(void *user){return atomic_load_explicit(&((ag_home_work_worker *)user)->stop,memory_order_acquire);}
static bool notify(ag_home_work_worker *w){unsigned char b=1;ssize_t n;do{n=write(w->wake[1],&b,1);}while(n<0&&errno==EINTR);return n==1||(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK));}
static bool request_valid(const ag_home_work_worker *w,const ag_home_work_request *r){
 if(!r||!r->token||r->kind<AG_HOME_WORK_ASSET||r->kind>AG_HOME_WORK_SOURCES)return false;
 if(r->kind==AG_HOME_WORK_ASSET)return r->asset.token&&r->asset.epoch&&r->asset.asset_revision&&
  ((r->asset.kind==AG_HOME_RUNTIME_WORK_PAGE&&r->asset.index<w->config.choices.page_count)||
   (r->asset.kind==AG_HOME_RUNTIME_WORK_WALLPAPER&&r->asset.index<w->config.choices.count));
 if(r->kind==AG_HOME_WORK_MODAL)return r->modal.token&&r->modal.epoch&&r->modal.asset_revision&&r->modal.wallpaper_index<w->config.choices.count;
 if(r->kind==AG_HOME_WORK_SAVE)return r->save.token&&r->save.revision&&ag_home_preferences_valid(&r->save.preferences);
 return r->source_revision!=0;
}
static bool background(ag_home_work_worker *w,const ag_home_modal_work *q){
 if(w->background_revision==q->asset_revision)return true;
 const ag_home_wallpaper_item *item=&w->config.choices.items[q->wallpaper_index];char path[640],error[192];
 int n=snprintf(path,sizeof(path),"%s/%s",w->config.pack_directory,item->bundle);ag_home_loaded_assets assets={0};
 if(n<=0||(size_t)n>=sizeof(path)||!ag_home_wallpaper_assets_load(path,item->id,&w->config.reference,&assets,error,sizeof(error)))return false;
 bool ok=false;ag_home_sprite sprite=assets.catalog.assets.grid_frost;
 if(assets.catalog.assets.revision!=q->asset_revision||sprite.texture_index<0||sprite.texture_index>2)goto done;
 ag_home_texture source=assets.textures[sprite.texture_index];
 int x=(int)lroundf(sprite.uv[0]*source.width),y=(int)lroundf(sprite.uv[1]*source.height),width=(int)lroundf(sprite.uv[2]*source.width),height=(int)lroundf(sprite.uv[3]*source.height);
 if(source.format!=AG_HOME_PIXEL_RGB8||x<0||y<0||width<=0||height<=0||x+width>(int)source.width||y+height>(int)source.height)goto done;
 unsigned char *p=malloc((size_t)width*height*3);if(!p)goto done;
 for(int row=0;row<height;row++)memcpy(p+(size_t)row*width*3,source.rgba+((size_t)(y+row)*source.width+x)*3,(size_t)width*3);
 free((void *)w->background.rgba);w->background=(ag_home_texture){.width=(uint32_t)width,.height=(uint32_t)height,.rgba=p,.bytes=(size_t)width*height*3,.format=AG_HOME_PIXEL_RGB8};w->background_revision=q->asset_revision;ok=true;
done:ag_home_assets_release(&assets);return ok;
}
static ag_home_work_result execute(ag_home_work_worker *w,const ag_home_work_request *q){
 ag_home_work_result r={.request=*q,.saved=AG_HOME_PREFERENCES_SAVE_ERROR};
 if(cancelled(w))return r;
 if(q->kind==AG_HOME_WORK_SAVE){r.saved=ag_home_preferences_save(w->data_fd,&q->save.preferences,r.error,sizeof(r.error));r.prepared=r.saved==AG_HOME_PREFERENCES_SAVED;}
 else if(q->kind==AG_HOME_WORK_SOURCES)r.prepared=ag_home_source_fetch(w->config.source_port,q->source_revision,w->config.source_timeout_ms,cancelled,w,w->wake[0],&r.sources);
 else if(q->kind==AG_HOME_WORK_MODAL){
  size_t n=(size_t)1280*720*3;unsigned char *p=malloc(n);
  if(p&&background(w,&q->modal)&&ag_home_modal_paint(&q->modal.content,w->config.font,&w->background,p,n)){
   r.page=(ag_home_texture){.width=1280,.height=720,.rgba=p,.bytes=n,.format=AG_HOME_PIXEL_RGB8};r.prepared=true;
  }else free(p);
 }else if(q->asset.kind==AG_HOME_RUNTIME_WORK_PAGE)r.prepared=ag_home_wallpaper_page_load(w->config.pack_directory,w->config.choices.pages[q->asset.index],&r.page,r.error,sizeof(r.error));
 else{
  const ag_home_wallpaper_item *item=&w->config.choices.items[q->asset.index];char path[640];int n=snprintf(path,sizeof(path),"%s/%s",w->config.pack_directory,item->bundle);
  if(n>0&&(size_t)n<sizeof(path))r.prepared=ag_home_wallpaper_assets_load(path,item->id,&w->config.reference,&r.assets,r.error,sizeof(r.error));
 }
 return r;
}
static void drain(int fd){unsigned char b[64];while(read(fd,b,sizeof(b))>0){} }
static void *run(void *user){
 ag_home_work_worker *w=user;
 for(;;){
  if(pthread_mutex_lock(&w->mutex))break;
  bool work=w->busy&&!w->ready;ag_home_work_request q=w->request;
  bool stop=cancelled(w);if(pthread_mutex_unlock(&w->mutex))break;
  if(stop)break;
  if(work){
   /* Submission wake is consumed before a fetch uses the pipe for stop. */
   drain(w->wake[0]);ag_home_work_result r=execute(w,&q);
   if(pthread_mutex_lock(&w->mutex)){ag_home_work_result_release(&r);break;}
   w->result=r;w->ready=true;if(pthread_mutex_unlock(&w->mutex))break;continue;
  }
  struct pollfd p={.fd=w->wake[0],.events=POLLIN};int n=poll(&p,1,-1);
  if(n<0){if(errno==EINTR)continue;break;}if(p.revents&(POLLERR|POLLHUP|POLLNVAL))break;if(p.revents&POLLIN)drain(w->wake[0]);
 }
 atomic_store_explicit(&w->exited,true,memory_order_release);return NULL;
}
static bool config_valid(const ag_home_work_config *c){
 if(!c||c->pack_directory[0]!='/'||!memchr(c->pack_directory,0,sizeof(c->pack_directory))||
    !ag_home_wallpaper_catalog_valid(&c->choices)||!ag_home_wallpaper_profile(&c->reference)||
    !ag_home_modal_font_valid(c->font)||c->source_port<1024||c->source_port>65535||
    !c->source_timeout_ms||c->source_timeout_ms>2000)return false;
 struct stat st;return !fstat(c->private_data_fd,&st)&&S_ISDIR(st.st_mode)&&st.st_uid==geteuid()&&!(st.st_mode&0077);
}
ag_home_work_worker *ag_home_work_worker_create(const ag_home_work_config *c){
 if(!config_valid(c))return NULL;
 ag_home_work_worker *w=calloc(1,sizeof(*w));if(!w)return NULL;w->config=*c;w->data_fd=-1;w->wake[0]=w->wake[1]=-1;
 atomic_init(&w->stop,false);atomic_init(&w->exited,false);if(!atomic_is_lock_free(&w->stop)||!atomic_is_lock_free(&w->exited))goto failed;
 w->data_fd=fcntl(c->private_data_fd,F_DUPFD_CLOEXEC,3);if(w->data_fd<0||pipe(w->wake))goto failed;
 for(unsigned i=0;i<2;i++){int flags=fcntl(w->wake[i],F_GETFL);if(flags<0||fcntl(w->wake[i],F_SETFL,flags|O_NONBLOCK)||fcntl(w->wake[i],F_SETFD,FD_CLOEXEC))goto failed;}
 if(pthread_mutex_init(&w->mutex,NULL))goto failed;
 if(pthread_create(&w->thread,NULL,run,w)){pthread_mutex_destroy(&w->mutex);goto failed;}return w;
failed:if(w->data_fd>=0)close(w->data_fd);for(unsigned i=0;i<2;i++)if(w->wake[i]>=0)close(w->wake[i]);free(w);return NULL;
}
bool ag_home_work_worker_submit(ag_home_work_worker *w,const ag_home_work_request *q){
 if(!w||!request_valid(w,q)||cancelled(w)||atomic_load_explicit(&w->exited,memory_order_acquire)||pthread_mutex_trylock(&w->mutex))return false;
 bool accepted=!w->busy&&!w->ready&&!cancelled(w)&&q->token>w->last_token;
 if(accepted){w->busy=true;w->request=*q;w->last_token=q->token;}
 if(pthread_mutex_unlock(&w->mutex))return false;
 /* Ownership is accepted even if notification fails. Stop/exited monitoring
  * and management teardown retain the mailbox; caller must never resubmit. */
 if(accepted&&!notify(w))atomic_store_explicit(&w->stop,true,memory_order_release);return accepted;
}
bool ag_home_work_worker_take(ag_home_work_worker *w,ag_home_work_result *out){
 if(!w||!out||pthread_mutex_trylock(&w->mutex))return false;
 bool ready=w->ready;if(ready){*out=w->result;memset(&w->result,0,sizeof(w->result));w->ready=w->busy=false;}
 (void)pthread_mutex_unlock(&w->mutex);return ready;
}
bool ag_home_work_worker_stop(ag_home_work_worker *w){if(!w)return false;atomic_store_explicit(&w->stop,true,memory_order_release);return notify(w);}
bool ag_home_work_worker_exited(const ag_home_work_worker *w){return w&&atomic_load_explicit(&w->exited,memory_order_acquire);}
bool ag_home_work_worker_destroy(ag_home_work_worker *w){
 if(!w)return false;if(!w->joined){if(!ag_home_work_worker_stop(w)||pthread_join(w->thread,NULL))return false;w->joined=true;}
 ag_home_work_result_release(&w->result);if(pthread_mutex_destroy(&w->mutex))return false;free((void *)w->background.rgba);
 close(w->data_fd);close(w->wake[0]);close(w->wake[1]);free(w);return true;
}
