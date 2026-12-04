/* Desktop-only resident-controller/GLES integration proof. Reuses the existing
 * ANGLE pbuffer/readback helpers; never loads TV libraries or controls apps.
 * CPU file work is driven explicitly between owner events here. The separate
 * pthread fixture verifies worker handoff; this is not a latency benchmark. */
#define main ag_runtime_unused_preview_main
#include "preview-native-home.c"
#undef main
#include "runtime.h"

struct proof {
    ag_home_runtime runtime;
    ag_home_renderer *renderer;
    ag_home_loaded_assets candidate;
    ag_home_texture page;
    unsigned commits, switches, rendered, hidden;
    uint64_t now, epoch;
    int directory;
    unsigned char *pixels;
};
static void require(bool condition, const char *message) {
    if (!condition) fatal(message);
}
static void proof_key(struct proof *p, unsigned symbol, unsigned type,
    ag_home_runtime_effect *out) {
    ag_home_runtime_effect effect;
    require(ag_home_runtime_native(&p->runtime,p->epoch,symbol,type,0,++p->now,&effect)>=AG_HOME_INPUT_IGNORED,
        "Runtime proof key rejected");
    if (out) *out=effect;
}
static void proof_ok(struct proof *p, ag_home_runtime_effect *out) {
    proof_key(p,0xf00b,1,NULL); proof_key(p,0xf00b,2,out);
}
static void proof_capture(struct proof *p, const char *name) {
    ag_home_quad quads[AG_HOME_MAX_QUADS]; size_t count=0; bool waiting=false;
    p->now+=1000;
    struct preparation_counts warm=preparation;
    require(ag_home_runtime_build(&p->runtime,20,14,p->now,quads,AG_HOME_MAX_QUADS,&count,&waiting) && !waiting,
        "Runtime proof frame unavailable");
    native_capture(p->renderer,p->directory,name,quads,count,p->pixels);
    check_warm_counts(&warm); p->rendered++;
}
static void proof_hide_return(struct proof *p) {
    require(ag_home_runtime_scope(&p->runtime,p->epoch,false,++p->now),"Runtime departure rejected");
    ag_home_quad quads[AG_HOME_MAX_QUADS]; size_t count=99; bool waiting=false;
    require(!ag_home_runtime_build(&p->runtime,20,14,++p->now,quads,AG_HOME_MAX_QUADS,&count,&waiting) && !count,
        "Hidden runtime built a frame");
    p->hidden++;
    require(ag_home_runtime_scope(&p->runtime,++p->epoch,true,++p->now),"Runtime return rejected");
}
static void proof_open(struct proof *p) {
    proof_ok(p,NULL);
    require(p->runtime.picker.is_open,"Runtime picture button did not open gallery");
}
static void proof_select(struct proof *p, unsigned index) {
    while (p->runtime.picker.selected>=3) proof_key(p,0xf002,1,NULL);
    while (p->runtime.picker.selected) proof_key(p,0xf000,1,NULL);
    for (unsigned i=0;i<index/3;i++) proof_key(p,0xf003,1,NULL);
    for (unsigned i=0;i<index%3;i++) proof_key(p,0xf001,1,NULL);
    require(p->runtime.picker.selected==index,"Runtime gallery navigation mismatch");
}
static ag_home_runtime_commit_status proof_commit(void *user, const ag_home_runtime_work *work) {
    struct proof *p=user; char error[512]; p->commits++;
    if (work->kind==AG_HOME_RUNTIME_WORK_PAGE) {
        ag_home_texture_replacement item={.index=12,.texture=p->page};
        require(ag_home_renderer_replace(p->renderer,&item,1,error,sizeof(error)),error);
    } else {
        if (p->runtime.loaded_page>=0) {
            const unsigned char black[3]={0};
            ag_home_texture_replacement stub={.index=12,.texture={.width=1,.height=1,
                .rgba=black,.bytes=3,.format=AG_HOME_PIXEL_RGB8}};
            require(ag_home_renderer_replace(p->renderer,&stub,1,error,sizeof(error)),error);
        }
        ag_home_texture_replacement items[3];
        for (unsigned i=0;i<3;i++) items[i]=(ag_home_texture_replacement){.index=i,.texture=p->candidate.textures[i]};
        require(ag_home_renderer_replace(p->renderer,items,3,error,sizeof(error)),error);
        /* The old model is still public during the callback. */
        require(p->runtime.picker.current!=work->index &&
            p->runtime.assets.revision!=p->candidate.catalog.assets.revision,"Model published before GPU commit");
        p->switches++;
    }
    return AG_HOME_RUNTIME_COMMIT_APPLIED;
}
static void proof_page(struct proof *p, const char *pack, const ag_home_wallpaper_catalog *choices) {
    ag_home_runtime_work work; char error[512];
    require(ag_home_runtime_take_work(&p->runtime,++p->now,&work) && work.kind==AG_HOME_RUNTIME_WORK_PAGE,
        "Runtime page job missing");
    require(ag_home_wallpaper_page_load(pack,choices->pages[work.index],&p->page,error,sizeof(error)),error);
    require(ag_home_runtime_complete(&p->runtime,&work,true,NULL,proof_commit,p,++p->now)==AG_HOME_RUNTIME_COMPLETION_APPLIED,
        "Runtime page commit rejected");
    free((void *)p->page.rgba); p->page=(ag_home_texture){0};
}
static ag_home_runtime_work proof_prepare(struct proof *p, const char *pack,
    const ag_home_wallpaper_catalog *choices, const ag_home_catalog *reference) {
    ag_home_runtime_work work; char path[PATH_MAX],error[512];
    proof_ok(p,NULL);
    require(ag_home_runtime_take_work(&p->runtime,++p->now,&work) && work.kind==AG_HOME_RUNTIME_WORK_WALLPAPER,
        "Runtime wallpaper job missing");
    wallpaper_path(pack,choices,work.index,path);
    require(ag_home_wallpaper_assets_load(path,choices->items[work.index].id,reference,&p->candidate,error,sizeof(error)),error);
    return work;
}
int main(int argc, char **argv) {
    if (argc!=4) fatal("Usage: prove-native-runtime <Mac-ANGLE-dir> <wallpaper-pack> <NEW-output-dir>");
    char pack[PATH_MAX]; require(realpath(argv[2],pack)!=NULL,"Cannot resolve wallpaper pack");
    ag_home_wallpaper_catalog choices; read_wallpaper_catalog(pack,&choices);
    unsigned target=wallpaper_find(&choices,"ocean-sunset");
    require(target!=UINT_MAX && target!=0,"Proof requires Ocean sunset and a different default");
    require(!mkdir(argv[3],0700),"Runtime proof requires a NEW output directory");
    struct proof p={0}; p.directory=open(argv[3],O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    require(p.directory>=0,"Cannot open runtime proof output");
    require(!mkdirat(p.directory,"data",0700),"Cannot create private proof data directory");
    int data=openat(p.directory,"data",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    require(data>=0,"Cannot open private proof data directory");
    ag_home_preferences preferences; require(ag_home_preferences_defaults(&preferences),"Defaults rejected");
    const uint8_t order[6]={0,2,3,1,4,5}; memcpy(preferences.favorite_order,order,6);
    strcpy(preferences.wallpaper_id,choices.items[0].id);
    struct scene source={0}; ag_home_catalog catalog;
    unsigned initial=load_wallpaper_initial(&source,&catalog,&choices,pack,preferences.wallpaper_id);
    require(initial==0,"Unexpected initial wallpaper");
    open_host(argv[1]); char error[512];
    p.renderer=ag_home_renderer_prepare(resolve_measured_gl,&host,source.textures,source.texture_count,error,sizeof(error));
    require(p.renderer!=NULL,error);
    for (size_t i=0;i<source.texture_count;i++) free((void *)source.textures[i].rgba);
    ag_home_scene_assets assets=catalog.assets; assets.texture_count=13;
    require(ag_home_runtime_init(&p.runtime,&assets,&choices,0,&preferences,0),"Runtime initialization rejected");
    p.epoch=1;
    require(ag_home_runtime_scope(&p.runtime,p.epoch,true,++p.now),"Initial runtime scope rejected");
    p.pixels=malloc((size_t)PREVIEW_WIDTH*PREVIEW_HEIGHT*4);
    require(p.pixels!=NULL,"Runtime readback allocation failed");
    proof_capture(&p,"initial.rgba");
    ag_home_runtime_effect effect; proof_ok(&p,&effect);
    require(effect.action.kind==AG_HOME_INTENT_FAVORITE && effect.action.index==order[0] && p.runtime.input.active,
        "Action intent incorrectly changed local visibility");
    for (unsigned i=0;i<1000;i++) proof_hide_return(&p);
    proof_capture(&p,"retained.rgba");
    require(!memcmp(p.runtime.scene.favorite_order,order,6),"Dock order changed across returns");
    proof_key(&p,0xf002,1,NULL); proof_key(&p,0xf001,1,NULL);
    require(p.runtime.scene.area==AG_HOME_AREA_TOP && p.runtime.scene.index==1,"Picture button navigation failed");
    proof_capture(&p,"before-gallery.rgba"); proof_open(&p);
    ag_home_runtime_work stale;
    require(ag_home_runtime_take_work(&p.runtime,++p.now,&stale),"Initial page request missing");
    require(ag_home_wallpaper_page_load(pack,choices.pages[stale.index],&p.page,error,sizeof(error)),error);
    for (unsigned i=0;i<3;i++) proof_key(&p,0xf003,1,NULL);
    for (unsigned i=0;i<3;i++) proof_key(&p,0xf002,1,NULL);
    unsigned commits=p.commits;
    require(ag_home_runtime_complete(&p.runtime,&stale,true,NULL,proof_commit,&p,++p.now)==AG_HOME_RUNTIME_COMPLETION_STALE &&
        p.commits==commits,"Old A-to-B-to-A page uploaded");
    free((void *)p.page.rgba); p.page=(ag_home_texture){0};
    proof_page(&p,pack,&choices); proof_capture(&p,"gallery.rgba");
    proof_select(&p,target);
    stale=proof_prepare(&p,pack,&choices,&catalog);
    proof_hide_return(&p);
    ag_home_scene_assets next=p.candidate.catalog.assets; next.texture_count=13;
    commits=p.commits;
    require(ag_home_runtime_complete(&p.runtime,&stale,true,&next,proof_commit,&p,++p.now)==AG_HOME_RUNTIME_COMPLETION_STALE &&
        p.commits==commits,"Revoked wallpaper uploaded");
    ag_home_assets_release(&p.candidate); proof_capture(&p,"after-cancel.rgba");
    proof_open(&p); proof_select(&p,target);
    ag_home_runtime_work apply=proof_prepare(&p,pack,&choices,&catalog);
    next=p.candidate.catalog.assets; next.texture_count=13;
    require(ag_home_runtime_complete(&p.runtime,&apply,true,&next,proof_commit,&p,++p.now)==AG_HOME_RUNTIME_COMPLETION_APPLIED,
        "Prepared wallpaper publication failed");
    ag_home_assets_release(&p.candidate);
    require(p.runtime.picker.current==target && !p.runtime.picker.is_open && p.switches==1,
        "Published wallpaper model inconsistent");
    ag_home_preference_job job;
    require(ag_home_preference_jobs_take(&p.runtime.preferences,&job),"Preference snapshot missing");
    ag_home_preferences_save_status saved=ag_home_preferences_save(data,&job.preferences,error,sizeof(error));
    require(saved==AG_HOME_PREFERENCES_SAVED &&
        ag_home_preference_jobs_complete(&p.runtime.preferences,job.token,saved),"Preference result rejected");
    ag_home_preferences reloaded;
    require(ag_home_preferences_load(data,&reloaded,error,sizeof(error))==AG_HOME_PREFERENCES_LOADED &&
        !strcmp(reloaded.wallpaper_id,choices.items[target].id) && !memcmp(reloaded.favorite_order,order,6),
        "Actual saved preferences did not reload");
    proof_capture(&p,"applied.rgba");
    struct preparation_counts warm=preparation;
    proof_hide_return(&p); proof_capture(&p,"applied-return.rgba"); check_warm_counts(&warm);
    require(preparation.texture_uploads==18 && preparation.shader_compiles==2 && preparation.program_links==1 &&
        preparation.buffer_uploads==1,"Unexpected graphics preparation during retained runtime");
    int fd=openat(p.directory,"runtime-proof.json",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    require(fd>=0,"Cannot create runtime proof report");
    FILE *report=fdopen(fd,"w"); require(report!=NULL,"Cannot open runtime proof report");
    require(fprintf(report,"{\"allChecksPassed\":true,\"mockedPlatform\":true,\"tvAccess\":false,"
        "\"physicalPresentationMeasured\":false,\"retainedScopeCycles\":1000,\"staleCompletionsWithoutGpu\":2,"
        "\"renderedFrames\":%u,\"hiddenFramesSkipped\":%u,\"gpuCommitCalls\":%u,\"wallpaperChanges\":%u,"
        "\"textureUploads\":%llu,\"shaderCompiles\":%llu,\"programLinks\":%llu,\"bufferUploads\":%llu,"
        "\"contextGeneration\":1,\"rendererGeneration\":1,\"actualPreferenceReload\":true,\"activeId\":\"%s\"}\n",
        p.rendered,p.hidden,p.commits,p.switches,(unsigned long long)preparation.texture_uploads,
        (unsigned long long)preparation.shader_compiles,(unsigned long long)preparation.program_links,
        (unsigned long long)preparation.buffer_uploads,choices.items[target].id)>0 && !fclose(report),"Cannot finish proof report");
    free(p.pixels); close(data); close(p.directory); ag_home_renderer_destroy(p.renderer);
    puts("Resident runtime desktop proof passed:1000 returns, two stale CPU results rejected before GPU, one wallpaper/save.");
    return 0;
}
