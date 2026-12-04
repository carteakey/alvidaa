/* Host replay integration, included after preview-native-home's shared helpers.
 * Portable picker/assets/renderer components compile separately for ARM. This
 * harness never supplies TV focus, keys, settings or application control. */
#ifndef ARCGLASS_PREVIEW_NATIVE_WALLPAPERS_H
#define ARCGLASS_PREVIEW_NATIVE_WALLPAPERS_H

struct wallpaper_runtime {
    struct native_runtime home;
    ag_home_catalog catalog,reference;
    const ag_home_wallpaper_catalog *choices;
    ag_home_wallpaper_picker picker;
    ag_home_renderer *renderer;
    const char *pack;
    int preference_directory,gallery_page;
    size_t live_bytes,peak_bytes,page_bytes;
    size_t changes,failures,opens,page_uploads;
    bool dry;
    const char *operation,*apply_result;
    ag_home_wallpaper_effect effect;
};

static unsigned wallpaper_find(const ag_home_wallpaper_catalog *choices,const char *id) {
    for(unsigned i=0;i<choices->count;i++)if(!strcmp(choices->items[i].id,id))return i;
    return UINT_MAX;
}
static void wallpaper_path(const char *pack,const ag_home_wallpaper_catalog *choices,
        unsigned index,char result[PATH_MAX]) {
    if(index>=choices->count)fatal("Wallpaper index outside catalogue");
    int n=snprintf(result,PATH_MAX,"%s/%s",pack,choices->items[index].bundle);
    if(n<0||n>=PATH_MAX)fatal("Wallpaper bundle path too long");
}
static void read_wallpaper_catalog(const char *pack,ag_home_wallpaper_catalog *out) {
    int directory=open(pack,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if(directory<0)fatal("Cannot open wallpaper pack");
    int fd=open_asset(directory,"wallpapers.txt",0,true);struct stat st;
    if(fstat(fd,&st)||st.st_size<=0||st.st_size>AG_HOME_WALLPAPER_CATALOG_BYTES)
        fatal("Wallpaper catalogue extent rejected");
    char data[AG_HOME_WALLPAPER_CATALOG_BYTES];read_exact(fd,(unsigned char *)data,(size_t)st.st_size);
    close(fd);close(directory);char error[512];
    if(!ag_home_wallpaper_catalog_parse(data,(size_t)st.st_size,out,error,sizeof(error)))fatal(error);
}
static unsigned load_wallpaper_initial(struct scene *scene,ag_home_catalog *catalog,
        const ag_home_wallpaper_catalog *choices,const char *pack,const char *saved) {
    unsigned wanted=wallpaper_find(choices,saved);if(wanted==UINT_MAX)wanted=0;
    ag_home_loaded_assets loaded={0};char path[PATH_MAX],error[512];
    bool accepted=false;
    for(unsigned attempt=0;attempt<2;attempt++) {
        wallpaper_path(pack,choices,wanted,path);
        if(ag_home_wallpaper_bundle_load(path,choices->items[wanted].id,&loaded,error,sizeof(error))) {
            accepted=true;break;
        }
        if(!wanted)break;
        fprintf(stderr,"Stored wallpaper unavailable; using the pack default without changing preferences.\n");wanted=0;
    }
    if(!accepted)fatal("No valid initial RGB wallpaper bundle");
    *catalog=loaded.catalog;scene->texture_count=loaded.texture_count;scene->bytes=loaded.bytes;
    memcpy(scene->textures,loaded.textures,loaded.texture_count*sizeof(*scene->textures));
    /* A stable extra slot avoids changing scene texture identities while pages
     * are replaced. Clear it before staging backgrounds to keep both limits. */
    unsigned char *black=calloc(3,1);if(!black)fatal("Gallery placeholder allocation failed");
    scene->textures[scene->texture_count++]=(ag_home_texture){.width=1,.height=1,
        .rgba=black,.bytes=3,.format=AG_HOME_PIXEL_RGB8};scene->bytes+=3;
    return wanted;
}
static void wallpaper_init(struct wallpaper_runtime *w,ag_home_renderer *renderer,
        const ag_home_catalog *catalog,const ag_home_wallpaper_catalog *choices,
        const char *pack,unsigned current,bool dock_editor,const ag_home_preferences *preferences,
        int preference_directory,const char *preference_state,const char *clock,bool dry) {
    memset(w,0,sizeof(*w));w->catalog=w->reference=*catalog;
    w->catalog.assets.texture_count=13;w->choices=choices;w->renderer=renderer;w->pack=pack;
    w->preference_directory=preference_directory;w->gallery_page=-1;w->page_bytes=3;
    w->live_bytes=w->peak_bytes=catalog->texture_bytes+3;w->dry=dry;
    native_init(&w->home,&w->catalog,clock,dock_editor,preferences,preference_state);
    if(!ag_home_wallpaper_picker_init(&w->picker,(unsigned)choices->count,current,0))
        fatal("Wallpaper picker initialization rejected");
}
static bool wallpaper_replace(struct wallpaper_runtime *w,
        const ag_home_texture_replacement *items,size_t count,size_t retired,char error[512]) {
    size_t bytes=0;for(size_t i=0;i<count;i++)bytes+=items[i].texture.bytes;
    if(count>3||w->live_bytes>AG_HOME_MAX_TEXTURE_BYTES||
       bytes>AG_HOME_MAX_TEXTURE_BYTES-w->live_bytes) {
        snprintf(error,512,"Wallpaper replacement exceeds joint upload-data budget");return false;
    }
    size_t peak=w->live_bytes+bytes;if(peak>w->peak_bytes)w->peak_bytes=peak;
    if(!w->dry&&!ag_home_renderer_replace(w->renderer,items,count,error,512))return false;
    w->live_bytes=w->live_bytes-retired+bytes;return true;
}
static bool wallpaper_page(struct wallpaper_runtime *w,unsigned page) {
    if(w->gallery_page==(int)page)return true;
    if(page>=w->choices->page_count)return false;
    ag_home_texture texture;char error[512];
    if(!ag_home_wallpaper_page_load(w->pack,w->choices->pages[page],&texture,error,sizeof(error))) {
        fprintf(stderr,"Wallpaper gallery: %s\n",error);return false;
    }
    ag_home_texture_replacement item={.index=12,.texture=texture};
    bool done=wallpaper_replace(w,&item,1,w->page_bytes,error);free((void *)texture.rgba);
    if(!done){fprintf(stderr,"Wallpaper gallery: %s\n",error);return false;}
    w->gallery_page=(int)page;w->page_bytes=texture.bytes;w->page_uploads++;return true;
}
static bool wallpaper_clear_page(struct wallpaper_runtime *w) {
    if(w->gallery_page<0)return true;
    const unsigned char black[3]={0};char error[512];
    ag_home_texture_replacement item={.index=12,.texture={.width=1,.height=1,.rgba=black,.bytes=3,.format=AG_HOME_PIXEL_RGB8}};
    if(!wallpaper_replace(w,&item,1,w->page_bytes,error)) {
        fprintf(stderr,"Wallpaper gallery retirement: %s\n",error);return false;
    }
    w->gallery_page=-1;w->page_bytes=3;return true;
}
static void wallpaper_save(struct wallpaper_runtime *w) {
    if(w->dry)return;
    if(w->preference_directory<0){w->home.preference_state="memory-only";return;}
    char error[512];w->home.preference_save_attempts++;
    ag_home_preferences_save_status status=ag_home_preferences_save(w->preference_directory,
        &w->home.preferences,error,sizeof(error));
    w->home.preference_state=status==AG_HOME_PREFERENCES_SAVED?"saved":
        status==AG_HOME_PREFERENCES_PUBLISHED_UNSYNCED?"published-unsynced":"unsaved";
    if(status!=AG_HOME_PREFERENCES_SAVED)fprintf(stderr,"Wallpaper preferences: %s\n",error);
}
static void wallpaper_apply(struct wallpaper_runtime *w,const ag_home_replay_event *event) {
    const ag_home_wallpaper_effect request=w->effect;const char *id=w->choices->items[request.index].id;
    if(!ag_home_wallpaper_picker_request_current(&w->picker,event->epoch,request.generation,request.index,event->ms)) {
        w->apply_result="stale";return;
    }
    if(request.index==w->picker.current) {
        if(!ag_home_wallpaper_picker_finish(&w->picker,event->epoch,request.generation,request.index,true,event->ms))
            fatal("Same-wallpaper acknowledgment rejected");
        if(strcmp(w->home.preferences.wallpaper_id,id)||!strcmp(w->home.preference_state,"unsaved")||
           !strcmp(w->home.preference_state,"published-unsynced")) {
            strcpy(w->home.preferences.wallpaper_id,id);wallpaper_save(w);
        }
        w->apply_result="unchanged";return;
    }
    char path[PATH_MAX],error[512];wallpaper_path(w->pack,w->choices,request.index,path);
    ag_home_loaded_assets candidate={0};
    if(!ag_home_wallpaper_assets_load(path,id,&w->reference,&candidate,error,sizeof(error))) {
        fprintf(stderr,"Wallpaper candidate: %s\n",error);w->operation="failed-assets";goto failed;
    }
    ag_home_catalog next_catalog=candidate.catalog;next_catalog.assets.texture_count=13;
    ag_home_scene next_scene=w->home.scene;ag_home_wallpaper_picker next_picker=w->picker;
    ag_home_quad check[AG_HOME_MAX_QUADS];size_t count=0;
    if(!ag_home_scene_rebind(&next_scene,next_catalog.assets.revision,event->ms)||
       !ag_home_scene_build(&next_scene,&next_catalog.assets,w->home.hour,w->home.minute,event->ms,
            check,AG_HOME_MAX_QUADS,&count)||
       !ag_home_wallpaper_picker_finish(&next_picker,event->epoch,request.generation,request.index,true,event->ms))
        fatal("Prepared wallpaper scene transaction rejected");
    /* Nothing below may publish an old request after asynchronous preparation.
     * This harness runs on one thread; a future worker must perform this same
     * check on the owner thread immediately before the GPU transaction. */
    if(!ag_home_wallpaper_picker_request_current(&w->picker,event->epoch,request.generation,request.index,event->ms)) {
        ag_home_assets_release(&candidate);w->apply_result="stale";return;
    }
    if(!wallpaper_clear_page(w)){w->operation="failed-gallery-retirement";goto failed;}
    ag_home_texture_replacement items[3];
    for(unsigned i=0;i<3;i++)items[i]=(ag_home_texture_replacement){.index=i,.texture=candidate.textures[i]};
    if(!wallpaper_replace(w,items,3,candidate.bytes,error)) {
        fprintf(stderr,"Wallpaper GPU candidate: %s\n",error);w->operation="failed-upload";goto failed;
    }
    /* GPU slots, catalogue, scene and selection publish together between draws.
     * No fallible validation or I/O occurs until the transaction is complete. */
    w->catalog=next_catalog;w->home.scene=next_scene;w->picker=next_picker;
    strcpy(w->home.preferences.wallpaper_id,id);w->changes++;
    ag_home_assets_release(&candidate);wallpaper_save(w);w->operation="switch";w->apply_result="applied";return;
failed:
    ag_home_assets_release(&candidate);w->failures++;w->apply_result="failed";
    if(!ag_home_wallpaper_picker_finish(&w->picker,event->epoch,request.generation,request.index,false,event->ms))
        fatal("Failed wallpaper acknowledgment rejected");
    if(!wallpaper_page(w,w->picker.selected/9))
        (void)ag_home_wallpaper_picker_close(&w->picker,event->epoch,event->ms);
}
static void wallpaper_overlay(struct wallpaper_runtime *w,ag_home_quad quads[AG_HOME_MAX_QUADS],size_t *count) {
    if(!w->picker.is_open)return;
    if(w->gallery_page!=(int)(w->picker.selected/9))fatal("Picker page and GPU page disagree");
    if(*count+4>AG_HOME_MAX_QUADS)fatal("Wallpaper gallery exceeds quad budget");
    quads[(*count)++]=(ag_home_quad){.x=0,.y=0,.w=1280,.h=720,.opacity=1,
        .color={.88f,.88f,.88f,1},.texture_index=12,.uv={0,0,1,1}};
    unsigned slot=w->picker.selected%9;float x=64+(slot%3)*400,y=96+(slot/3)*200;
    quads[(*count)++]=(ag_home_quad){.x=x-7.04f,.y=y-3.6f,.w=352*1.04f,.h=180*1.04f,.radius=14,
        .opacity=1,.color={1,1,1,1},.texture_index=12,.uv={x/1280,y/720,352.0f/1280,180.0f/720}};
    if(w->picker.current/9==w->picker.selected/9) {
        unsigned current=w->picker.current%9;
        quads[(*count)++]=(ag_home_quad){.x=64+(current%3)*400+326,.y=96+(current/3)*200+12,
            .w=10,.h=10,.radius=5,.opacity=1,.color={1,1,1,1},.texture_index=-1,.uv={0,0,1,1}};
    }
    /* Error text is baked into the right footer. Cover it during normal use. */
    if(!w->picker.last_error)quads[(*count)++]=(ag_home_quad){.x=648,.y=680,.w=624,.h=40,
        .opacity=1,.color={16.0f*.88f/255,23.0f*.88f/255,36.0f*.88f/255,1},.texture_index=-1,.uv={0,0,1,1}};
}
static struct native_result wallpaper_step(struct wallpaper_runtime *w,
        const ag_home_replay_event *event,ag_home_quad quads[AG_HOME_MAX_QUADS]) {
    w->operation="none";w->apply_result="none";memset(&w->effect,0,sizeof(w->effect));
    struct native_result result={0};
    if(event->kind==AG_HOME_REPLAY_NATIVE&&w->picker.is_open) {
        ag_home_wallpaper_status status=ag_home_wallpaper_picker_native(&w->picker,event->epoch,
            event->symbol,event->type,event->flags,event->ms,&w->effect);
        if(status==AG_HOME_WALLPAPER_INVALID)fatal("Wallpaper native input rejected");
        result.status=status==AG_HOME_WALLPAPER_INACTIVE?"inactive":
            status==AG_HOME_WALLPAPER_UPDATED?"updated":"ignored";
        if(w->effect.apply)wallpaper_apply(w,event);
        else if(w->picker.is_open&&!wallpaper_page(w,w->picker.selected/9)) {
            (void)ag_home_wallpaper_picker_close(&w->picker,event->epoch,event->ms);w->operation="failed-page";
        }
    }else if(event->kind==AG_HOME_REPLAY_TICK&&w->picker.is_open) {
        result.status=w->picker.active&&event->epoch==w->picker.epoch?"ignored":"inactive";
    }else {
        result=native_step(&w->home,&w->catalog,event,quads);
        if(event->kind==AG_HOME_REPLAY_SCOPE&&!strcmp(result.status,"accepted")) {
            if(!ag_home_wallpaper_picker_scope(&w->picker,event->epoch,event->active,event->ms))
                fatal("Wallpaper/home scopes diverged");
        }
        if(result.effect.activation.kind==AG_HOME_INTENT_WALLPAPERS) {
            if(!ag_home_wallpaper_picker_open(&w->picker,event->epoch,event->ms))fatal("Wallpaper open rejected");
            if(!wallpaper_page(w,w->picker.selected/9)) {
                (void)ag_home_wallpaper_picker_close(&w->picker,event->epoch,event->ms);w->operation="failed-page";
            }else {w->opens++;w->operation="open";}
        }else if(result.effect.activation.kind==AG_HOME_INTENT_DOCK_ORDER)wallpaper_save(w);
    }
    if(result.frame)wallpaper_overlay(w,quads,&result.quads);
    return result;
}
static void wallpaper_record(FILE *trace,const struct wallpaper_runtime *w,
        const ag_home_replay_event *event,const struct native_result *result) {
    const ag_home_wallpaper_picker *p=&w->picker;const struct native_runtime *h=&w->home;
    if(fprintf(trace,"{\"replay\":\"wallpaper-offline-v1\",\"kind\":\"%s\",\"atMs\":%llu,"
        "\"eventEpoch\":\"%llu\",\"scopeEpoch\":\"%llu\",\"active\":%s,\"status\":\"%s\","
        "\"homeArea\":\"%s\",\"homeIndex\":%u,\"homeIntent\":\"%s\",\"homeIntentIndex\":%u,"
        "\"favoriteOrder\":[%u,%u,%u,%u,%u,%u],\"currentIndex\":%u,\"selectedIndex\":%u,\"page\":%u,"
        "\"open\":%s,\"lastError\":%s,\"requestGeneration\":\"%llu\",\"pending\":%s,\"pendingGeneration\":\"%llu\","
        "\"applyRequested\":%s,\"applyIndex\":%u,\"applyResult\":\"%s\",\"operation\":\"%s\","
        "\"activeId\":\"%s\",\"savedId\":\"%s\",\"catalogRevision\":\"%llu\",\"preferenceState\":\"%s\","
        "\"preferenceSaveAttempts\":%zu,\"wallpaperChanges\":%zu,\"failedApplies\":%zu,\"pageUploads\":%zu,"
        "\"textureUploads\":%llu,\"textureBytesUploaded\":%llu,\"liveTextureBytes\":%zu,\"peakTextureBytes\":%zu,"
        "\"frameRendered\":%s,\"hour\":%d,\"minute\":%d",
        event_name(event->kind),(unsigned long long)event->ms,(unsigned long long)event->epoch,
        (unsigned long long)h->input.epoch,h->input.active?"true":"false",result->status,
        area_name(h->scene.area),h->scene.index,intent_name(result->effect.activation.kind),result->effect.activation.index,
        h->scene.favorite_order[0],h->scene.favorite_order[1],h->scene.favorite_order[2],
        h->scene.favorite_order[3],h->scene.favorite_order[4],h->scene.favorite_order[5],p->current,p->selected,p->selected/9,
        p->is_open?"true":"false",p->last_error?"true":"false",(unsigned long long)p->generation,
        p->pending?"true":"false",(unsigned long long)p->pending_generation,w->effect.apply?"true":"false",
        w->effect.index,w->apply_result,w->operation,w->choices->items[p->current].id,h->preferences.wallpaper_id,
        (unsigned long long)w->catalog.assets.revision,h->preference_state,h->preference_save_attempts,
        w->changes,w->failures,w->page_uploads,(unsigned long long)preparation.texture_uploads,
        (unsigned long long)preparation.texture_bytes,w->live_bytes,w->peak_bytes,result->frame?"true":"false",
        h->hour,h->minute)<0)fatal("Wallpaper event transcript failed");
    if(event->kind==AG_HOME_REPLAY_NATIVE&&fprintf(trace,",\"symbol\":%u,\"type\":%u,\"flags\":%u,\"correlation\":4294967295",
        event->symbol,event->type,event->flags)<0)fatal("Wallpaper key transcript failed");
    if(event->kind==AG_HOME_REPLAY_SCOPE&&fprintf(trace,",\"requestedActive\":%s",event->active?"true":"false")<0)
        fatal("Wallpaper scope transcript failed");
    if(event->kind==AG_HOME_REPLAY_FRAME&&fprintf(trace,",\"output\":\"%s\",\"quadCount\":%zu,\"scroll\":%.6f,\"frost\":%.6f",
        event->frame,result->quads,result->scroll,result->frost)<0)fatal("Wallpaper frame transcript failed");
    if(fputs("}\n",trace)==EOF)fatal("Wallpaper transcript write failed");
}
static void run_wallpaper_replay(ag_home_renderer *renderer,const ag_home_catalog *catalog,
        const ag_home_wallpaper_catalog *choices,const char *pack,unsigned current,
        const ag_home_replay_script *script,const char *replay_dir,uint64_t final_ms,const char *clock,
        bool dock_editor,const ag_home_preferences *preferences,int preference_directory,
        const char *preference_state,bool dry) {
    struct wallpaper_runtime w;wallpaper_init(&w,renderer,catalog,choices,pack,current,
        dock_editor,preferences,preference_directory,preference_state,clock,dry);
    int directory=-1;FILE *trace=NULL;unsigned char *pixels=NULL;
    if(!dry) {
        if(mkdir(replay_dir,0700))fatal("Wallpaper replay requires a NEW output directory");
        directory=open(replay_dir,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        if(directory<0)fatal("Cannot open wallpaper replay directory");
        int fd=openat(directory,"transcript.jsonl",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
        if(fd<0||!(trace=fdopen(fd,"w")))fatal("Cannot create wallpaper transcript");
        pixels=malloc((size_t)PREVIEW_WIDTH*PREVIEW_HEIGHT*4);if(!pixels)fatal("Wallpaper readback allocation failed");
        if(fprintf(trace,"{\"replay\":\"wallpaper-offline-v1\",\"kind\":\"begin\",\"mocked\":true,"
            "\"items\":%zu,\"pages\":%zu,\"activeId\":\"%s\",\"savedId\":\"%s\",\"catalogRevision\":\"%llu\","
            "\"textureCount\":13,\"initialTextureBytes\":%zu,\"preferenceState\":\"%s\",\"hour\":%d,\"minute\":%d,"
            "\"favoriteOrder\":[%u,%u,%u,%u,%u,%u]}\n",choices->count,choices->page_count,choices->items[current].id,
            preferences->wallpaper_id,(unsigned long long)catalog->assets.revision,w.live_bytes,preference_state,
            w.home.hour,w.home.minute,preferences->favorite_order[0],preferences->favorite_order[1],preferences->favorite_order[2],
            preferences->favorite_order[3],preferences->favorite_order[4],preferences->favorite_order[5])<0)
            fatal("Wallpaper transcript begin failed");
    }
    ag_home_quad quads[AG_HOME_MAX_QUADS];
    for(size_t i=0;i<=script->count;i++) {
        ag_home_replay_event final=final_native_frame(final_ms);
        const ag_home_replay_event *event=i<script->count?&script->events[i]:&final;
        struct preparation_counts warm=preparation;
        struct native_result result=wallpaper_step(&w,event,quads);
        if(result.frame&&!dry)native_capture(renderer,directory,event->frame,quads,result.quads,pixels);
        if(!dry) {
            if(event->kind==AG_HOME_REPLAY_FRAME)check_warm_counts(&warm);
            wallpaper_record(trace,&w,event,&result);
        }
    }
    if(!w.home.input.active||w.picker.is_open)fatal("Wallpaper replay must finish at active Home");
    if(dry){puts("Wallpaper OFFLINE preflight passed; no GPU, preference writes or TV access.");return;}
    free(pixels);
    if(fprintf(trace,"{\"replay\":\"wallpaper-offline-v1\",\"kind\":\"complete\",\"mocked\":true,"
        "\"contextGeneration\":1,\"rendererGeneration\":1,\"items\":%zu,\"pages\":%zu,"
        "\"wallpaperChanges\":%zu,\"failedApplies\":%zu,\"preferenceSaveAttempts\":%zu,\"pageUploads\":%zu,"
        "\"liveTextureBytes\":%zu,\"peakTextureBytes\":%zu,\"textureUploads\":%llu,\"textureBytesUploaded\":%llu,"
        "\"shaderCompiles\":%llu,\"programLinks\":%llu,\"bufferUploads\":%llu,\"renderedFrames\":%zu,\"skippedFrames\":%zu,"
        "\"physicalPresentationMeasured\":false,\"activeId\":\"%s\",\"savedId\":\"%s\",\"catalogRevision\":\"%llu\","
        "\"favoriteOrder\":[%u,%u,%u,%u,%u,%u]}\n",choices->count,choices->page_count,w.changes,w.failures,
        w.home.preference_save_attempts,w.page_uploads,w.live_bytes,w.peak_bytes,(unsigned long long)preparation.texture_uploads,
        (unsigned long long)preparation.texture_bytes,(unsigned long long)preparation.shader_compiles,
        (unsigned long long)preparation.program_links,(unsigned long long)preparation.buffer_uploads,w.home.rendered,w.home.skipped,
        choices->items[w.picker.current].id,w.home.preferences.wallpaper_id,(unsigned long long)w.catalog.assets.revision,
        w.home.scene.favorite_order[0],w.home.scene.favorite_order[1],w.home.scene.favorite_order[2],
        w.home.scene.favorite_order[3],w.home.scene.favorite_order[4],w.home.scene.favorite_order[5])<0||fclose(trace)||close(directory))
        fatal("Wallpaper transcript completion failed");
    printf("Wallpaper OFFLINE replay complete: %zu frames, %zu hidden skips, %zu changes, %zu failed candidates, one renderer/context.\n",
        w.home.rendered,w.home.skipped,w.changes,w.failures);
}
#endif
