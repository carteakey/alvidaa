#include "scene.h"
#include <limits.h>
#include <math.h>
#include <string.h>

#define SCENE_MARKER UINT64_C(0x41524353434e4531)
_Static_assert(AG_HOME_FAVORITES == AG_HOME_PREFERENCES_FAVORITES,"Stable favourite count");

static bool order_valid(const uint8_t *order) {
    if(!order)return false;
    unsigned seen=0;
    for(unsigned i=0;i<AG_HOME_FAVORITES;i++) {
        if(order[i]>=AG_HOME_FAVORITES || (seen&(1u<<order[i])))return false;
        seen|=1u<<order[i];
    }
    return true;
}

static bool finite_unit(float value) { return isfinite(value) && value >= 0 && value <= 1; }
static bool valid(const ag_home_scene *s, uint64_t now) {
    if (!s || s->marker != SCENE_MARKER || !s->revision || !s->dock_revision ||
            !order_valid(s->favorite_order) || !order_valid(s->reorder_snapshot) ||
            s->reordering>1 || (s->reordering&&(s->area!=AG_HOME_AREA_DOCK||s->dock_revision==UINT64_MAX)) || now > INT64_MAX ||
            now < s->last_ms || s->view_started_ms > s->last_ms || s->last_dock >= AG_HOME_FAVORITES ||
            s->area < AG_HOME_AREA_TOP || s->area > AG_HOME_AREA_GRID ||
            s->index >= (s->area == AG_HOME_AREA_TOP ? 2u : s->area == AG_HOME_AREA_DOCK ? AG_HOME_FAVORITES : AG_HOME_APPS) ||
            !isfinite(s->scroll_from) || s->scroll_from < 0 || s->scroll_from > 400 ||
            (s->scroll_target != 0 && s->scroll_target != 400) ||
            !finite_unit(s->frost_from) || !finite_unit(s->frost_target)) return false;
    for (unsigned i = 0; i < AG_HOME_CARDS; i++)
        if (!finite_unit(s->scale_from[i]) || !finite_unit(s->scale_target[i]) ||
                !finite_unit(s->brightness_from[i]) || !finite_unit(s->brightness_target[i]) ||
                s->card_started_ms[i] > s->last_ms) return false;
    return true;
}
static float polynomial(float t, float first, float second) {
    float inverse = 1 - t;
    return 3 * inverse * inverse * t * first + 3 * inverse * t * t * second + t * t * t;
}
/* CSS cubic-bezier maps elapsed x to y; a fixed bounded bisection avoids
 * unbounded iteration and remains stable at the ease-out curve's zero slope. */
static float curve(float x, float x1, float y1, float x2, float y2) {
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    float low = 0, high = 1;
    for (unsigned i = 0; i < 20; i++) {
        float middle = (low + high) * .5f;
        if (polynomial(middle, x1, x2) < x) low = middle; else high = middle;
    }
    return polynomial((low + high) * .5f, y1, y2);
}
static float elapsed(uint64_t now, uint64_t start, unsigned duration) {
    uint64_t difference = now - start;
    return difference >= duration ? 1 : (float)difference / duration;
}
static float interpolate(float from, float target, float progress) { return from + (target - from) * progress; }
static void values(const ag_home_scene *s, uint64_t now, float *scroll, float *frost) {
    float progress = elapsed(now, s->view_started_ms, 80);
    *scroll = interpolate(s->scroll_from, s->scroll_target, curve(progress, .2f, .8f, .2f, 1));
    *frost = interpolate(s->frost_from, s->frost_target, curve(progress, 0, 0, .58f, 1));
}
static float card_scale(const ag_home_scene *s, unsigned card, uint64_t now) {
    return interpolate(s->scale_from[card], s->scale_target[card],
        curve(elapsed(now, s->card_started_ms[card], 90), 0, 0, .58f, 1));
}
static float card_brightness(const ag_home_scene *s, unsigned card, uint64_t now) {
    return interpolate(s->brightness_from[card], s->brightness_target[card],
        curve(elapsed(now, s->card_started_ms[card], 180), .25f, .1f, .25f, 1));
}
static unsigned selected(const ag_home_scene *s) {
    return s->area == AG_HOME_AREA_DOCK ? s->index :
        s->area == AG_HOME_AREA_GRID ? AG_HOME_FAVORITES + s->index : AG_HOME_CARDS;
}
static void focus(ag_home_scene *s, ag_home_area area, unsigned index, uint64_t now) {
    unsigned target_card = area == AG_HOME_AREA_DOCK ? index :
        area == AG_HOME_AREA_GRID ? AG_HOME_FAVORITES + index : AG_HOME_CARDS;
    for (unsigned i = 0; i < AG_HOME_CARDS; i++) {
        float target = i == target_card ? 1 : 0;
        if (target == s->scale_target[i]) continue;
        s->scale_from[i] = card_scale(s, i, now);
        s->brightness_from[i] = card_brightness(s, i, now);
        s->scale_target[i] = target;
        s->brightness_target[i] = target;
        s->card_started_ms[i] = now;
    }
    float target_scroll = area == AG_HOME_AREA_GRID ? 400 : 0;
    if (s->scroll_target != target_scroll) {
        values(s, now, &s->scroll_from, &s->frost_from);
        s->scroll_target = target_scroll;
        s->frost_target = area == AG_HOME_AREA_GRID ? 1 : 0;
        s->view_started_ms = now;
    }
    s->area = area; s->index = index;
}
bool ag_home_scene_init(ag_home_scene *s, uint64_t revision, uint64_t now) {
    if (!s || !revision || now > INT64_MAX) return false;
    memset(s, 0, sizeof(*s));
    s->marker = SCENE_MARKER; s->revision = revision; s->last_ms = now;
    s->view_started_ms = now; s->area = AG_HOME_AREA_DOCK;
    s->dock_revision=1;
    for(unsigned i=0;i<AG_HOME_FAVORITES;i++)s->favorite_order[i]=s->reorder_snapshot[i]=(uint8_t)i;
    s->scale_from[0] = s->scale_target[0] = 1;
    s->brightness_from[0] = s->brightness_target[0] = 1;
    for (unsigned i = 0; i < AG_HOME_CARDS; i++) s->card_started_ms[i] = now;
    return true;
}
bool ag_home_scene_rebind(ag_home_scene *s, uint64_t revision, uint64_t now) {
    if (!revision || !valid(s, now)) return false;
    ag_home_scene next=*s;
    if(!ag_home_scene_reorder_cancel(&next,now))return false;
    next.revision = revision; next.last_ms = now; *s=next;return true;
}
bool ag_home_scene_set_order(ag_home_scene *s,const uint8_t order[AG_HOME_FAVORITES],uint64_t now) {
    if(!valid(s,now)||s->reordering||!order_valid(order))return false;
    if(memcmp(s->favorite_order,order,AG_HOME_FAVORITES)) {
        if(s->dock_revision==UINT64_MAX)return false;
        memmove(s->favorite_order,order,AG_HOME_FAVORITES);s->dock_revision++;
    }
    memcpy(s->reorder_snapshot,s->favorite_order,AG_HOME_FAVORITES);
    s->last_ms=now;return true;
}
bool ag_home_scene_reorder_begin(ag_home_scene *s,uint64_t now) {
    if(!valid(s,now)||s->reordering||s->area!=AG_HOME_AREA_DOCK||s->dock_revision>=UINT64_MAX-1)return false;
    memcpy(s->reorder_snapshot,s->favorite_order,AG_HOME_FAVORITES);
    s->reordering=1;s->dock_revision++;s->last_ms=now;return true;
}
/* Keep scale/brightness on the same artwork when the grabbed item moves. */
static void remap_dock(ag_home_scene *s,const uint8_t order[AG_HOME_FAVORITES]) {
    ag_home_scene before=*s;
    for(unsigned slot=0;slot<AG_HOME_FAVORITES;slot++) {
        unsigned from=0;while(before.favorite_order[from]!=order[slot])from++;
        s->favorite_order[slot]=order[slot];
        s->scale_from[slot]=before.scale_from[from];s->scale_target[slot]=before.scale_target[from];
        s->brightness_from[slot]=before.brightness_from[from];s->brightness_target[slot]=before.brightness_target[from];
        s->card_started_ms[slot]=before.card_started_ms[from];
    }
}
bool ag_home_scene_reorder_cancel(ag_home_scene *s,uint64_t now) {
    if(!valid(s,now))return false;
    ag_home_scene next=*s;
    if(next.reordering) {
        unsigned selected_id=next.favorite_order[next.index],target=0;
        while(next.reorder_snapshot[target]!=selected_id)target++;
        if(memcmp(next.favorite_order,next.reorder_snapshot,AG_HOME_FAVORITES)) {
            remap_dock(&next,next.reorder_snapshot);
        }
        next.reordering=0;next.dock_revision++;
        focus(&next,AG_HOME_AREA_DOCK,target,now);next.last_dock=target;
    }
    next.last_ms=now;*s=next;return true;
}
bool ag_home_scene_sample(const ag_home_scene *s, uint64_t now, float *scroll, float *frost) {
    if (!scroll || !frost || !valid(s, now)) return false;
    values(s, now, scroll, frost); return true;
}
bool ag_home_scene_input(ag_home_scene *s, ag_home_scene_key key, uint64_t now, ag_home_scene_intent *intent) {
    if (intent) *intent = (ag_home_scene_intent){AG_HOME_INTENT_NONE, 0};
    if (!intent || !valid(s, now) || key < AG_HOME_KEY_LEFT || key > AG_HOME_KEY_HOME) return false;
    ag_home_scene next = *s;
    if(next.reordering) {
        if(key==AG_HOME_KEY_BACK||key==AG_HOME_KEY_HOME) {
            if(!ag_home_scene_reorder_cancel(&next,now))return false;
            if(key==AG_HOME_KEY_HOME)focus(&next,AG_HOME_AREA_DOCK,0,now);
        }else if(key==AG_HOME_KEY_OK) {
            bool changed=memcmp(next.favorite_order,next.reorder_snapshot,AG_HOME_FAVORITES)!=0;
            next.reordering=0;next.dock_revision++;
            memcpy(next.reorder_snapshot,next.favorite_order,AG_HOME_FAVORITES);
            if(changed)intent->kind=AG_HOME_INTENT_DOCK_ORDER;
        }else if((key==AG_HOME_KEY_LEFT&&next.index)||(key==AG_HOME_KEY_RIGHT&&next.index+1<AG_HOME_FAVORITES)) {
            if(next.dock_revision>=UINT64_MAX-1)return false; /* Reserve cancellation's generation. */
            unsigned target=key==AG_HOME_KEY_LEFT?next.index-1:next.index+1;
            uint8_t order[AG_HOME_FAVORITES];memcpy(order,next.favorite_order,sizeof(order));
            uint8_t id=order[next.index];order[next.index]=order[target];order[target]=id;
            remap_dock(&next,order);next.dock_revision++;
            focus(&next,AG_HOME_AREA_DOCK,target,now);next.last_dock=target;
        }
        next.last_ms=now;*s=next;return true;
    }
    if (key == AG_HOME_KEY_BACK || key == AG_HOME_KEY_HOME) focus(&next, AG_HOME_AREA_DOCK, 0, now);
    else if (key == AG_HOME_KEY_OK) {
        intent->index = next.area==AG_HOME_AREA_DOCK?next.favorite_order[next.index]:next.index;
        intent->kind = next.area == AG_HOME_AREA_TOP ? (next.index ? AG_HOME_INTENT_WALLPAPERS : AG_HOME_INTENT_SETTINGS) :
            next.area == AG_HOME_AREA_DOCK ? AG_HOME_INTENT_FAVORITE :
            next.index == 1 ? AG_HOME_INTENT_SOURCES : AG_HOME_INTENT_APP;
    } else if (next.area == AG_HOME_AREA_TOP) {
        if (key == AG_HOME_KEY_LEFT && next.index) focus(&next, AG_HOME_AREA_TOP, next.index - 1, now);
        if (key == AG_HOME_KEY_RIGHT && next.index < 1) focus(&next, AG_HOME_AREA_TOP, next.index + 1, now);
        if (key == AG_HOME_KEY_DOWN) focus(&next, AG_HOME_AREA_DOCK, next.last_dock, now);
    } else if (next.area == AG_HOME_AREA_DOCK) {
        if (key == AG_HOME_KEY_LEFT && next.index) focus(&next, AG_HOME_AREA_DOCK, next.index - 1, now);
        if (key == AG_HOME_KEY_RIGHT && next.index + 1 < AG_HOME_FAVORITES) focus(&next, AG_HOME_AREA_DOCK, next.index + 1, now);
        if (key == AG_HOME_KEY_UP) { next.last_dock = next.index; focus(&next, AG_HOME_AREA_TOP, 0, now); }
        if (key == AG_HOME_KEY_DOWN) focus(&next, AG_HOME_AREA_GRID, next.index, now);
    } else {
        unsigned column = next.index % 6, row = next.index / 6;
        if (key == AG_HOME_KEY_LEFT && column) focus(&next, AG_HOME_AREA_GRID, next.index - 1, now);
        if (key == AG_HOME_KEY_RIGHT && column < 5 && next.index + 1 < AG_HOME_APPS) focus(&next, AG_HOME_AREA_GRID, next.index + 1, now);
        if (key == AG_HOME_KEY_UP) {
            if (row) focus(&next, AG_HOME_AREA_GRID, next.index - 6, now);
            else { next.last_dock = column; focus(&next, AG_HOME_AREA_DOCK, column, now); }
        }
        if (key == AG_HOME_KEY_DOWN && next.index + 6 < AG_HOME_APPS) focus(&next, AG_HOME_AREA_GRID, next.index + 6, now);
    }
    next.last_ms = now; *s = next; return true;
}
static bool sprite_valid(const ag_home_sprite *p, unsigned textures) {
    if (p->texture_index < 0 || (unsigned)p->texture_index >= textures) return false;
    for (unsigned i = 0; i < 4; i++) if (!finite_unit(p->uv[i])) return false;
    return p->uv[2] > 0 && p->uv[3] > 0 && p->uv[0] + p->uv[2] <= 1.00001f && p->uv[1] + p->uv[3] <= 1.00001f;
}
static bool assets_valid(const ag_home_scene_assets *a, uint64_t revision) {
    if (!a || a->revision != revision || !a->texture_count || a->texture_count > AG_HOME_MAX_TEXTURES) return false;
    const ag_home_sprite *sprites[] = {&a->wallpaper,&a->deck_blur,&a->grid_frost,&a->grid_deck_blur,
        &a->glass_tint,&a->shelf_shadow,&a->focus_shadow,&a->topbar,&a->top_focus,&a->title};
    for (unsigned i = 0; i < sizeof(sprites) / sizeof(*sprites); i++) if (!sprite_valid(sprites[i],a->texture_count)) return false;
    for (unsigned i = 0; i < AG_HOME_FAVORITES; i++) if (!sprite_valid(&a->favorites[i],a->texture_count)) return false;
    for (unsigned i = 0; i < AG_HOME_APPS; i++) if (!sprite_valid(&a->apps[i],a->texture_count)) return false;
    for (unsigned i = 0; i < AG_HOME_CLOCK_GLYPHS; i++) {
        const ag_home_glyph *g = &a->glyphs[i];
        if (!sprite_valid(&g->sprite,a->texture_count) || !isfinite(g->width) || g->width <= 0 || g->width > 128 ||
            !isfinite(g->height) || g->height <= 0 || g->height > 128 || !isfinite(g->advance) || g->advance <= 0 || g->advance > 128) return false;
    }
    return true;
}
typedef struct { ag_home_quad quads[AG_HOME_MAX_QUADS]; size_t count; } display_list;
static bool append(display_list *list, ag_home_sprite sprite, float x,float y,float w,float h,float radius,float opacity,float brightness) {
    if (list->count == AG_HOME_MAX_QUADS) return false;
    ag_home_quad *q = &list->quads[list->count++];
    *q=(ag_home_quad){.x=x,.y=y,.w=w,.h=h,.radius=radius,.opacity=opacity,
        .color={brightness,brightness,brightness,1},.texture_index=sprite.texture_index};
    memcpy(q->uv,sprite.uv,sizeof(q->uv)); return true;
}
static ag_home_sprite sample_screen(ag_home_sprite sprite,float x,float y,float w,float h) {
    sprite.uv[0] += sprite.uv[2]*x/1280; sprite.uv[1] += sprite.uv[3]*y/720;
    sprite.uv[2] *= w/1280; sprite.uv[3] *= h/720; return sprite;
}
static bool tile(display_list *list,const ag_home_scene *s,const ag_home_scene_assets *a,unsigned index,uint64_t now,float scroll) {
    bool favorite=index<AG_HOME_FAVORITES;unsigned item=favorite?index:index-AG_HOME_FAVORITES;
    float x=favorite?47+item*203:48+(item%6)*203;
    float y=(favorite?538.5f:726+(item/6)*106)-scroll;
    float scale=1+.07f*card_scale(s,index,now),bright=.9f+.1f*card_brightness(s,index,now);
    return append(list,favorite?a->favorites[s->favorite_order[item]]:a->apps[item],x+(171-171*scale)/2,y+(90-90*scale)/2,
        171*scale,90*scale,16*scale,1,bright);
}
bool ag_home_scene_build(ag_home_scene *s,const ag_home_scene_assets *a,int hour,int minute,uint64_t now,
        ag_home_quad *quads,size_t capacity,size_t *count) {
    if (count) *count=0;
    if (!count || !quads || !valid(s,now) || !assets_valid(a,s->revision) || hour<0 || hour>23 || minute<0 || minute>59) return false;
    float scroll,frost;values(s,now,&scroll,&frost);display_list list={0};
#define ADD(sprite,x,y,w,h,radius,opacity,brightness) do { if(!append(&list,(sprite),(x),(y),(w),(h),(radius),(opacity),(brightness)))return false; } while(0)
    ADD(a->wallpaper,0,0,1280,720,0,1,1);
    ADD(a->grid_frost,0,0,1280,720,0,frost,1);
    ADD(a->shelf_shadow,0,480-scroll,1280,240,0,1,1);
    ADD(sample_screen(a->deck_blur,32,520-scroll,1216,127),32,520-scroll,1216,127,27,1,1);
    ADD(sample_screen(a->grid_deck_blur,32,520-scroll,1216,127),32,520-scroll,1216,127,27,frost,1);
    ADD(a->glass_tint,32,520-scroll,1216,127,27,1,1);
    ADD(a->title,56,688-scroll,300,36,0,1,1);
    unsigned current=selected(s);
    for(unsigned i=0;i<AG_HOME_CARDS;i++) if(i!=current&&!tile(&list,s,a,i,now,scroll))return false;
    if(current<AG_HOME_CARDS) {
        bool favorite=current<AG_HOME_FAVORITES;unsigned item=favorite?current:current-AG_HOME_FAVORITES;
        float center_x=(favorite?47+item*203:48+(item%6)*203)+85.5f;
        float center_y=(favorite?538.5f:726+(item/6)*106)+45-scroll;
        ADD(a->focus_shadow,center_x-512/3.0f,center_y+10-384/3.0f,512/1.5f,384/1.5f,0,1,1);
        if(!tile(&list,s,a,current,now,scroll))return false;
    }
    if(s->reordering) {
        /* Editing-only white dashes. Normal focus keeps its approved scale and
         * shadow; no outline, image upload or extra texture is introduced. */
        ag_home_sprite solid={.texture_index=-1,.uv={0,0,1,1}};
        float scale=1+.07f*card_scale(s,s->index,now),w=171*scale,h=90*scale;
        float x=47+s->index*203+(171-w)/2,y=538.5f-scroll+(90-h)/2;
        for(unsigned i=0;i<6;i++) {
            float dx=18+i*(w-46)/5;
            ADD(solid,x+dx,y-3,10,2,1,1,1);ADD(solid,x+dx,y+h+1,10,2,1,1,1);
        }
        for(unsigned i=0;i<3;i++) {
            float dy=18+i*(h-46)/2;
            ADD(solid,x-3,y+dy,2,10,1,1,1);ADD(solid,x+w+1,y+dy,2,10,1,1,1);
        }
    }
    if(s->area==AG_HOME_AREA_TOP) {
        // Includes one logical pixel of the approved outer focus glow.
        ADD(a->top_focus,42+s->index*44,27,46,36,0,1,1);
    }
    ADD(a->topbar,0,0,1280,70,0,1,1);
    unsigned digits[]={ (unsigned)hour/10,(unsigned)hour%10,10,(unsigned)minute/10,(unsigned)minute%10 };
    float clock_x=1216;
    for(unsigned i=0;i<5;i++)clock_x-=a->glyphs[digits[i]].advance;
    for(unsigned i=0;i<5;i++) {
        const ag_home_glyph *glyph=&a->glyphs[digits[i]];
        ADD(glyph->sprite,clock_x,28.666667f,glyph->width,glyph->height,0,1,1);clock_x+=glyph->advance;
    }
#undef ADD
    if(list.count>capacity)return false;
    memcpy(quads,list.quads,list.count*sizeof(*quads));*count=list.count;s->last_ms=now;return true;
}
