#include "runtime.h"

#include <limits.h>
#include <string.h>

#define RUNTIME_MARKER UINT64_C(0x4147484f4d455231)

static bool valid(const ag_home_runtime *r, uint64_t now) {
    return r && r->marker == RUNTIME_MARKER && now <= INT64_MAX &&
        now >= r->last_ms && r->choices && r->busy <= 1 &&
        r->graphics_failed <= 1 && r->loaded_page >= -1 &&
        (r->loaded_page < 0 || (unsigned)r->loaded_page < r->choices->page_count) &&
        ag_home_preference_jobs_state(&r->preferences) != AG_HOME_PREFERENCE_JOB_INVALID;
}
static bool reset_input(ag_home_runtime *r, uint64_t now) {
    uint64_t epoch = r->input.epoch;
    bool active = r->input.active != 0;
    return ag_home_input_init(&r->input, now) &&
        (!epoch || ag_home_input_scope(&r->input, epoch, active, now));
}
static bool advance_view(ag_home_runtime *r) {
    if (r->view_revision == UINT64_MAX) return false;
    r->view_revision++;
    return true;
}
static bool same_sprite(const ag_home_sprite *a, const ag_home_sprite *b) {
    if (a->texture_index != b->texture_index) return false;
    for (unsigned i = 0; i < 4; i++) if (a->uv[i] != b->uv[i]) return false;
    return true;
}
static bool same_layout(const ag_home_scene_assets *a, const ag_home_scene_assets *b) {
    if (!a || !b || a->texture_count != b->texture_count) return false;
    const ag_home_sprite *left[] = {&a->wallpaper,&a->deck_blur,&a->grid_frost,&a->grid_deck_blur,
        &a->glass_tint,&a->shelf_shadow,&a->focus_shadow,&a->topbar,&a->top_focus,&a->title};
    const ag_home_sprite *right[] = {&b->wallpaper,&b->deck_blur,&b->grid_frost,&b->grid_deck_blur,
        &b->glass_tint,&b->shelf_shadow,&b->focus_shadow,&b->topbar,&b->top_focus,&b->title};
    for (unsigned i = 0; i < sizeof(left)/sizeof(*left); i++)
        if (!same_sprite(left[i], right[i])) return false;
    for (unsigned i = 0; i < AG_HOME_FAVORITES; i++)
        if (!same_sprite(&a->favorites[i], &b->favorites[i])) return false;
    for (unsigned i = 0; i < AG_HOME_APPS; i++)
        if (!same_sprite(&a->apps[i], &b->apps[i])) return false;
    for (unsigned i = 0; i < AG_HOME_CLOCK_GLYPHS; i++) {
        const ag_home_glyph *x=&a->glyphs[i], *y=&b->glyphs[i];
        if (!same_sprite(&x->sprite, &y->sprite) || x->width != y->width ||
            x->height != y->height || x->advance != y->advance) return false;
    }
    return true;
}
bool ag_home_runtime_init(ag_home_runtime *r, const ag_home_scene_assets *assets,
    const ag_home_wallpaper_catalog *choices, unsigned current,
    const ag_home_preferences *preferences, uint64_t now) {
    if (!r || !assets || assets->texture_count != 13 ||
        !ag_home_wallpaper_catalog_valid(choices) || current >= choices->count ||
        !ag_home_preferences_valid(preferences) || now > INT64_MAX) return false;
    ag_home_runtime next = {0};
    next.marker=RUNTIME_MARKER; next.last_ms=now; next.view_revision=1;
    next.loaded_page=-1; next.assets=*assets; next.choices=choices;
    if (!ag_home_scene_init(&next.scene,assets->revision,now) ||
        !ag_home_scene_set_order(&next.scene,preferences->favorite_order,now) ||
        !ag_home_input_init(&next.input,now) ||
        !ag_home_wallpaper_picker_init(&next.picker,(unsigned)choices->count,current,now) ||
        !ag_home_preference_jobs_init(&next.preferences,preferences)) return false;
    ag_home_quad check[AG_HOME_MAX_QUADS]; size_t count=0;
    if (!ag_home_scene_build(&next.scene,assets,0,0,now,check,AG_HOME_MAX_QUADS,&count)) return false;
    *r=next; return true;
}
bool ag_home_runtime_scope(ag_home_runtime *r, uint64_t epoch, bool active, uint64_t now) {
    if (!valid(r,now) || (active && r->graphics_failed)) return false;
    ag_home_runtime next=*r;
    if (!ag_home_input_scope(&next.input,epoch,active,now) ||
        !ag_home_wallpaper_picker_scope(&next.picker,epoch,active,now) ||
        !ag_home_scene_reorder_cancel(&next.scene,now) || !advance_view(&next)) return false;
    next.last_ms=now; *r=next; return true;
}
static bool finish_current(ag_home_runtime *r, uint64_t now) {
    unsigned current=r->picker.current;
    ag_home_preferences preferences=r->preferences.desired;
    strcpy(preferences.wallpaper_id,r->choices->items[current].id);
    bool changed=strcmp(preferences.wallpaper_id,r->preferences.desired.wallpaper_id)!=0;
    ag_home_preference_job_state state=ag_home_preference_jobs_state(&r->preferences);
    if (!ag_home_preference_jobs_submit(&r->preferences,&preferences)) return false;
    if (!changed && (state==AG_HOME_PREFERENCE_JOB_UNSAVED ||
        state==AG_HOME_PREFERENCE_JOB_PUBLISHED_UNSYNCED) &&
        !ag_home_preference_jobs_retry(&r->preferences)) return false;
    return ag_home_wallpaper_picker_finish(&r->picker,r->picker.epoch,
        r->picker.pending_generation,current,true,now) && reset_input(r,now);
}
bool ag_home_runtime_interrupt(ag_home_runtime *r,uint64_t now){
    if(!valid(r,now))return false;
    ag_home_runtime next=*r;
    if(!ag_home_scene_reorder_cancel(&next.scene,now)||!reset_input(&next,now)||!advance_view(&next))return false;
    if(next.picker.active&&!ag_home_wallpaper_picker_close(&next.picker,next.picker.epoch,now))return false;
    next.loaded_page=-1;next.last_ms=now;*r=next;return true;
}
static bool home_effect(ag_home_runtime *r, const ag_home_input_effect *input,
    uint64_t now, ag_home_runtime_effect *effect) {
    if (input->hold_favorite && !ag_home_scene_reorder_begin(&r->scene,now)) return false;
    if (input->activation.kind==AG_HOME_INTENT_DOCK_ORDER) {
        ag_home_preferences preferences=r->preferences.desired;
        memcpy(preferences.favorite_order,r->scene.favorite_order,AG_HOME_FAVORITES);
        if (!ag_home_preference_jobs_submit(&r->preferences,&preferences)) return false;
        effect->preferences_changed=true;
    } else if (input->activation.kind==AG_HOME_INTENT_WALLPAPERS) {
        if (!ag_home_wallpaper_picker_open(&r->picker,r->input.epoch,now) ||
            !reset_input(r,now) || !advance_view(r)) return false;
    } else effect->action=input->activation;
    return true;
}
ag_home_input_status ag_home_runtime_native(ag_home_runtime *r, uint64_t epoch,
    int64_t symbol, int64_t type, int64_t flags, uint64_t now,
    ag_home_runtime_effect *effect) {
    if (effect) *effect=(ag_home_runtime_effect){0};
    if (!effect || !valid(r,now)) return AG_HOME_INPUT_INVALID;
    if (r->graphics_failed || !r->input.active || epoch!=r->input.epoch) return AG_HOME_INPUT_INACTIVE;
    ag_home_runtime next=*r; ag_home_runtime_effect result={0};
    ag_home_input_status status;
    if (next.picker.is_open) {
        unsigned page=next.picker.selected/9;
        ag_home_wallpaper_effect change;
        ag_home_wallpaper_status p=ag_home_wallpaper_picker_native(&next.picker,epoch,
            symbol,type,flags,now,&change);
        if (p==AG_HOME_WALLPAPER_INVALID) return AG_HOME_INPUT_INVALID;
        if (p==AG_HOME_WALLPAPER_INACTIVE) return AG_HOME_INPUT_INACTIVE;
        status=p==AG_HOME_WALLPAPER_UPDATED?AG_HOME_INPUT_UPDATED:AG_HOME_INPUT_IGNORED;
        if (page!=next.picker.selected/9 || !next.picker.is_open ||
            /* Updated user input after a failed page load permits retry. */
            (next.failed_page_view==next.view_revision && p==AG_HOME_WALLPAPER_UPDATED))
            if (!advance_view(&next)) return AG_HOME_INPUT_INVALID;
        if (change.apply && change.index==next.picker.current) {
            uint64_t revision=next.preferences.revision;
            if (!finish_current(&next,now)) return AG_HOME_INPUT_INVALID;
            result.preferences_changed=revision!=next.preferences.revision;
        }
        if (!next.picker.is_open && !reset_input(&next,now)) return AG_HOME_INPUT_INVALID;
    } else {
        ag_home_input_effect input;
        status=ag_home_input_native(&next.input,&next.scene,epoch,symbol,type,flags,now,&input);
        if (status==AG_HOME_INPUT_INVALID || status==AG_HOME_INPUT_INACTIVE) return status;
        if (!home_effect(&next,&input,now,&result)) return AG_HOME_INPUT_INVALID;
    }
    next.last_ms=now; *r=next; *effect=result; return status;
}
ag_home_input_status ag_home_runtime_tick(ag_home_runtime *r, uint64_t epoch,
    uint64_t now, ag_home_runtime_effect *effect) {
    if (effect) *effect=(ag_home_runtime_effect){0};
    if (!effect || !valid(r,now)) return AG_HOME_INPUT_INVALID;
    if (r->graphics_failed || !r->input.active || epoch!=r->input.epoch) return AG_HOME_INPUT_INACTIVE;
    ag_home_runtime next=*r; ag_home_runtime_effect result={0};
    ag_home_input_status status=AG_HOME_INPUT_IGNORED;
    if (!next.picker.is_open) {
        ag_home_input_effect input;
        status=ag_home_input_tick(&next.input,&next.scene,epoch,now,&input);
        if (status==AG_HOME_INPUT_INVALID || status==AG_HOME_INPUT_INACTIVE) return status;
        if (!home_effect(&next,&input,now,&result)) return AG_HOME_INPUT_INVALID;
    }
    next.last_ms=now; *r=next; *effect=result; return status;
}
static bool same_work(const ag_home_runtime_work *a, const ag_home_runtime_work *b) {
    return a && b && a->kind==b->kind && a->token==b->token && a->epoch==b->epoch &&
        a->generation==b->generation && a->view_revision==b->view_revision &&
        a->asset_revision==b->asset_revision && a->index==b->index;
}
bool ag_home_runtime_work_current(const ag_home_runtime *r,
    const ag_home_runtime_work *work, uint64_t now) {
    if (!valid(r,now) || r->graphics_failed || !r->busy || !same_work(work,&r->running) ||
        !r->input.active || work->epoch!=r->input.epoch ||
        work->asset_revision!=r->assets.revision) return false;
    if (work->kind==AG_HOME_RUNTIME_WORK_WALLPAPER)
        return ag_home_wallpaper_picker_request_current(&r->picker,work->epoch,
            work->generation,work->index,now);
    return work->kind==AG_HOME_RUNTIME_WORK_PAGE && r->picker.is_open && !r->picker.pending &&
        work->view_revision==r->view_revision && work->index==r->picker.selected/9;
}
bool ag_home_runtime_take_work(ag_home_runtime *r, uint64_t now, ag_home_runtime_work *out) {
    if (!out || !valid(r,now) || r->busy || r->graphics_failed || !r->input.active ||
        !r->picker.is_open || r->work_serial==UINT64_MAX) return false;
    ag_home_runtime_work work={.epoch=r->input.epoch,.view_revision=r->view_revision,
        .asset_revision=r->assets.revision};
    if (r->picker.pending) {
        work.kind=AG_HOME_RUNTIME_WORK_WALLPAPER;
        work.generation=r->picker.pending_generation; work.index=r->picker.pending_index;
    } else if (r->loaded_page!=(int)(r->picker.selected/9) && r->failed_page_view!=r->view_revision) {
        work.kind=AG_HOME_RUNTIME_WORK_PAGE; work.index=r->picker.selected/9;
    } else return false;
    work.token=++r->work_serial; r->running=work; r->busy=1; r->last_ms=now; *out=work; return true;
}
static void failed_background(ag_home_runtime *r, const ag_home_runtime_work *work, uint64_t now) {
    (void)ag_home_wallpaper_picker_finish(&r->picker,work->epoch,work->generation,
        work->index,false,now);
}
ag_home_runtime_completion ag_home_runtime_complete(ag_home_runtime *r,
    const ag_home_runtime_work *work, bool prepared, const ag_home_scene_assets *assets,
    ag_home_runtime_commit commit, void *user, uint64_t now) {
    if (!valid(r,now) || !r->busy || !same_work(work,&r->running))
        return AG_HOME_RUNTIME_COMPLETION_INVALID;
    bool current=ag_home_runtime_work_current(r,work,now);
    ag_home_runtime next=*r; next.busy=0; next.last_ms=now;
    if (!current) { *r=next; return AG_HOME_RUNTIME_COMPLETION_STALE; }
    bool background=work->kind==AG_HOME_RUNTIME_WORK_WALLPAPER;
    bool retired=false;
    if (!prepared || !commit || (!background && assets)) goto rejected;
    if (background) {
        ag_home_quad check[AG_HOME_MAX_QUADS]; size_t count=0;
        if (!same_layout(assets,&r->assets) || !assets->revision ||
            !ag_home_scene_rebind(&next.scene,assets->revision,now) ||
            !ag_home_scene_build(&next.scene,assets,0,0,now,check,AG_HOME_MAX_QUADS,&count) ||
            !ag_home_wallpaper_picker_finish(&next.picker,work->epoch,work->generation,work->index,true,now) ||
            !reset_input(&next,now)) goto rejected;
        ag_home_preferences preferences=next.preferences.desired;
        strcpy(preferences.wallpaper_id,next.choices->items[work->index].id);
        if (!ag_home_preference_jobs_submit(&next.preferences,&preferences)) goto rejected;
        next.assets=*assets; next.loaded_page=-1;
    } else next.loaded_page=(int)work->index;
    ag_home_runtime_commit_status status=commit(user,work);
    if (status==AG_HOME_RUNTIME_COMMIT_APPLIED) {
        *r=next; return AG_HOME_RUNTIME_COMPLETION_APPLIED;
    }
    /* Discard the prepared model after a failed GPU transaction. Retirement is
     * explicit because gallery release may have succeeded before upload failed. */
    next=*r; next.busy=0; next.last_ms=now;
    if (background && status==AG_HOME_RUNTIME_COMMIT_PAGE_RETIRED) retired=true;
    if (status==AG_HOME_RUNTIME_COMMIT_CONTEXT_LOST ||
        (!background && status==AG_HOME_RUNTIME_COMMIT_PAGE_RETIRED) ||
        (status!=AG_HOME_RUNTIME_COMMIT_RETAINED && status!=AG_HOME_RUNTIME_COMMIT_PAGE_RETIRED)) {
        next.graphics_failed=1; *r=next; return AG_HOME_RUNTIME_COMPLETION_CONTEXT_LOST;
    }
rejected:
    /* A prevalidation failure must also discard any partially prepared copies. */
    next=*r; next.busy=0; next.last_ms=now;
    if (retired) next.loaded_page=-1;
    if (background) failed_background(&next,work,now);
    else next.failed_page_view=next.view_revision;
    *r=next; return AG_HOME_RUNTIME_COMPLETION_FAILED;
}
static bool overlay(const ag_home_runtime *r, ag_home_quad *quads, size_t *count) {
    if (*count+4>AG_HOME_MAX_QUADS) return false;
    quads[(*count)++]=(ag_home_quad){.x=0,.y=0,.w=1280,.h=720,.opacity=1,
        .color={.88f,.88f,.88f,1},.texture_index=12,.uv={0,0,1,1}};
    unsigned slot=r->picker.selected%9;
    float x=64+(slot%3)*400, y=96+(slot/3)*200;
    quads[(*count)++]=(ag_home_quad){.x=x-7.04f,.y=y-3.6f,.w=352*1.04f,.h=180*1.04f,
        .radius=14,.opacity=1,.color={1,1,1,1},.texture_index=12,
        .uv={x/1280,y/720,352.0f/1280,180.0f/720}};
    if (r->picker.current/9==r->picker.selected/9) {
        unsigned current=r->picker.current%9;
        quads[(*count)++]=(ag_home_quad){.x=64+(current%3)*400+326,.y=96+(current/3)*200+12,
            .w=10,.h=10,.radius=5,.opacity=1,.color={1,1,1,1},.texture_index=-1,.uv={0,0,1,1}};
    }
    if (!r->picker.last_error)
        quads[(*count)++]=(ag_home_quad){.x=648,.y=680,.w=624,.h=40,.opacity=1,
            .color={16.0f*.88f/255,23.0f*.88f/255,36.0f*.88f/255,1},.texture_index=-1,.uv={0,0,1,1}};
    return true;
}
bool ag_home_runtime_build(ag_home_runtime *r, int hour, int minute, uint64_t now,
    ag_home_quad *quads, size_t capacity, size_t *count, bool *waiting) {
    if (count) *count=0;
    if (waiting) *waiting=false;
    if (!count || !waiting || !quads || !valid(r,now) || !r->input.active || r->graphics_failed) return false;
    ag_home_scene scene=r->scene;
    ag_home_quad output[AG_HOME_MAX_QUADS]; size_t size=0;
    if (!ag_home_scene_build(&scene,&r->assets,hour,minute,now,output,AG_HOME_MAX_QUADS,&size)) return false;
    bool ready=r->loaded_page==(int)(r->picker.selected/9);
    if (r->picker.is_open && ready && !overlay(r,output,&size)) return false;
    if (size>capacity) return false;
    memcpy(quads,output,size*sizeof(*quads)); r->scene=scene; r->last_ms=now;
    *count=size; *waiting=r->picker.is_open&&!ready; return true;
}
