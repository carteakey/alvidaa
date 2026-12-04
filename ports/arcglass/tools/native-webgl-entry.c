/* Experimental browser host for the unchanged production C/GLES scene.
 * All GLES calls are typed WebAssembly imports; the host owns the context.
 * No platform/app API, network, file, native window or process operation.
 */
#define GL_GLES_PROTOTYPES 0
#include <GLES2/gl2.h>
#include "catalog.h"
#include "scene.h"
#include "renderer.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "native-webgl-procs.h"
#define WEB(name) __attribute__((export_name(name)))

static ag_home_catalog catalog;
static ag_home_scene scene;
static ag_home_texture textures[AG_HOME_MAX_TEXTURES];
static ag_home_renderer *renderer;
static char error_text[1400];
static unsigned loaded,prepared,frames,keys,intent_kind,intent_index;
static int fail(const char *text){snprintf(error_text,sizeof(error_text),"%s",text);return 0;}
static void *resolve_gl(const char *name,void *user){
    (void)user;
    for(size_t i=0;i<sizeof(web_procs)/sizeof(web_procs[0]);i++)
        if(!strcmp(web_procs[i].name,name))return web_procs[i].address;
    return NULL;
}
WEB("alloc") void *web_alloc(unsigned bytes){return bytes&&bytes<=AG_HOME_MAX_TEXTURE_BYTES?malloc(bytes):NULL;}
WEB("release") void web_release(void *memory){free(memory);}
WEB("error") const char *web_error(void){return error_text;}
WEB("catalog_load") int web_catalog(const char *data,unsigned bytes){
    if(loaded||prepared||!bytes||bytes>AG_HOME_CATALOG_BYTES)return fail("Catalog state/bound rejected");
    if(!ag_home_catalog_parse(data,bytes,&catalog,error_text,sizeof(error_text)))return 0;
    return (int)catalog.texture_count;
}
WEB("texture_name") const char *web_texture_name(unsigned index){return index<catalog.texture_count?catalog.textures[index].name:NULL;}
WEB("texture_bytes") unsigned web_texture_bytes(unsigned index){
    if(index>=catalog.texture_count)return 0;
    ag_home_catalog_texture *t=&catalog.textures[index];
    return (unsigned)((size_t)t->width*t->height*ag_home_pixel_bytes(t->format));
}
WEB("texture_put") int web_texture_put(unsigned index,void *data,unsigned bytes){
    if(prepared||index!=loaded||!data||bytes!=web_texture_bytes(index))return fail("Texture sequence/bound rejected");
    ag_home_catalog_texture *t=&catalog.textures[index];
    textures[index]=(ag_home_texture){.width=t->width,.height=t->height,.rgba=data,.bytes=bytes,.format=t->format};
    loaded++;return 1;
}
WEB("prepare") int web_prepare(void){
    if(prepared||!loaded||loaded!=catalog.texture_count)return fail("Renderer preparation state rejected");
    renderer=ag_home_renderer_prepare(resolve_gl,NULL,textures,loaded,error_text,sizeof(error_text));
    if(!renderer)return 0;
    for(unsigned i=0;i<loaded;i++){free((void *)textures[i].rgba);textures[i].rgba=NULL;}
    if(!ag_home_scene_init(&scene,catalog.assets.revision,0))return fail("Scene initialization rejected");
    prepared=1;return 1;
}
/* performance.now() supplies fractional milliseconds. The scene uses uint64_t
 * milliseconds. Limit the JS boundary to its largest exactly representable
 * integer instead of expiring a healthy scene after 24.9 days. */
static int time_valid(double at) {
    return isfinite(at) && at >= 0 && at <= 9007199254740991.0;
}
WEB("key") int web_key(unsigned key,double at){
    ag_home_scene_intent intent;
    if(!renderer||key>AG_HOME_KEY_HOME||!time_valid(at)||
       !ag_home_scene_input(&scene,(ag_home_scene_key)key,(uint64_t)at,&intent))return fail("Scene input rejected");
    keys++;intent_kind=intent.kind;intent_index=intent.index;return 1;
}
WEB("edit") int web_edit(double at){
    if(!renderer||!time_valid(at)||!ag_home_scene_reorder_begin(&scene,(uint64_t)at))return fail("Dock edit rejected");
    keys++;return 1;
}
WEB("draw") int web_draw(unsigned width,unsigned height,int hour,int minute,double at){
    ag_home_quad quads[AG_HOME_MAX_QUADS];size_t count=0;
    if(!renderer||!time_valid(at)||width<1||height<1||width>4096||height>4096||
       !ag_home_scene_build(&scene,&catalog.assets,hour,minute,(uint64_t)at,quads,AG_HOME_MAX_QUADS,&count))return fail("Scene frame rejected");
    if(!ag_home_renderer_draw(renderer,width,height,quads,count,error_text,sizeof(error_text)))return 0;
    frames++;return 1;
}
WEB("shutdown") int web_shutdown(void){
    if(renderer){ag_home_renderer_destroy(renderer);renderer=NULL;}
    for(unsigned i=0;i<loaded;i++){free((void *)textures[i].rgba);textures[i].rgba=NULL;}
    return 1;
}
WEB("metric") unsigned web_metric(unsigned field){
    switch(field){case 0:return prepared;case 1:return frames;case 2:return keys;
    case 3:return scene.area;case 4:return scene.index;case 5:return scene.reordering;
    case 6:return intent_kind;case 7:return intent_index;
    case 9:return renderer!=NULL;
    case 8:{unsigned packed=0;for(unsigned i=0;i<AG_HOME_FAVORITES;i++)packed|=(unsigned)scene.favorite_order[i]<<(i*3);return packed;}
    default:return 0;}
}
