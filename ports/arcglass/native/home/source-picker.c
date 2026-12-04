#include "source-picker.h"
#include "native-key-symbols.h"
#include <limits.h>
#include <string.h>
#define MARKER UINT64_C(0x4147534f55524345)
static bool label(const char *s,size_t cap){
 size_t n=0;while(n<cap&&s[n])n++;if(!n||n==cap)return false;
 for(size_t i=0;i<n;){
  unsigned char lead=(unsigned char)s[i++];uint32_t cp=lead;unsigned more=0;
  if(lead>=0xc2&&lead<=0xdf){cp=lead&31;more=1;}
  else if(lead>=0xe0&&lead<=0xef){cp=lead&15;more=2;}
  else if(lead>=0xf0&&lead<=0xf4){cp=lead&7;more=3;}
  else if(lead>=0x80)return false;
  if(i+more>n)return false;
  for(unsigned j=0;j<more;j++){unsigned char c=(unsigned char)s[i++];if((c&0xc0)!=0x80)return false;cp=cp<<6|(c&63);}
  if((more==1&&cp<0x80)||(more==2&&cp<0x800)||(more==3&&cp<0x10000)||cp>0x10ffff||
     (cp>=0xd800&&cp<=0xdfff)||cp<32||(cp>=127&&cp<=159)||cp==0x2028||cp==0x2029)return false;
 }
 return true;
}
bool ag_home_source_catalog_valid(const ag_home_source_catalog *c){
 if(!c||!c->revision||c->count>AG_HOME_ACTION_MAX_SOURCES)return false;
 for(unsigned i=0;i<c->count;i++){
  const ag_home_source_item *s=&c->items[i];ag_control_request r={.kind=AG_CONTROL_SOURCE,.token=1,.epoch=1,.revision=1};memcpy(r.target,s->id,sizeof(r.target));
  if(!ag_control_request_valid(&r)||!label(s->name,sizeof(s->name))||s->kind<AG_HOME_SOURCE_OTHER||s->kind>AG_HOME_SOURCE_CHANNELS||
     s->enabled>1||s->signal_known>1||s->signal>1||s->active_known>1||s->active>1||(!s->signal_known&&s->signal)||(!s->active_known&&s->active))return false;
  for(unsigned j=0;j<i;j++)if(!strcmp(s->id,c->items[j].id))return false;
 }
 return true;
}
bool ag_home_source_bindings(const ag_home_source_catalog *c,const ag_home_action_catalog *base,ag_home_action_catalog *out){
 if(!out||!ag_home_source_catalog_valid(c)||!ag_home_action_catalog_valid(base)||c->revision<base->revision)return false;
 ag_home_action_catalog next=*base;next.revision=c->revision;next.source_count=0;memset(next.sources,0,sizeof(next.sources));
 for(unsigned i=0;i<c->count;i++)if(c->items[i].enabled){ag_home_action_binding *b=&next.sources[next.source_count++];b->kind=AG_CONTROL_SOURCE;memcpy(b->target,c->items[i].id,sizeof(b->target));}
 if(!ag_home_action_catalog_valid(&next))return false;
 *out=next;
 return true;
}
static void press_clear(ag_home_source_picker *p){p->ok_pressed=p->press_consumed=p->pressed_confirmation=p->pressed_choice=0;p->pressed_index=0;}
static void transient_clear(ag_home_source_picker *p){press_clear(p);p->confirming=p->confirm_choice=p->pending=p->pending_confirmed=0;p->pending_generation=0;p->pending_index=0;p->feedback=AG_HOME_SOURCE_FEEDBACK_NONE;}
static unsigned initial(const ag_home_source_catalog *c){for(unsigned i=0;i<c->count;i++)if(c->items[i].active_known&&c->items[i].active)return i;return 0;}
static bool valid(const ag_home_source_picker *p,uint64_t now){
 if(!p||p->marker!=MARKER||now>INT64_MAX||now<p->last_ms||!ag_home_source_catalog_valid(&p->catalog)||
    (p->catalog.count?p->selected>=p->catalog.count:p->selected!=0)||p->active>1||p->is_open>1||p->ok_pressed>1||p->press_consumed>1||
    p->pressed_confirmation>1||p->pressed_choice>1||p->confirming>1||p->confirm_choice>1||p->pending>1||p->pending_confirmed>1||
    p->feedback<AG_HOME_SOURCE_FEEDBACK_NONE||p->feedback>AG_HOME_SOURCE_FEEDBACK_BUSY||(p->active&&!p->epoch)||(p->is_open&&!p->active))return false;
 if(!p->is_open&&(p->ok_pressed||p->confirming||p->pending))return false;
 if(p->ok_pressed&&(!p->catalog.count||p->pressed_index>=p->catalog.count||p->pending))return false;
 if(p->confirming&&(!p->catalog.count||p->pending))return false;
 if(p->pending&&(!p->catalog.count||p->pending_index!=p->selected||!p->pending_generation||p->pending_generation!=p->generation))return false;
 return true;
}
static bool current(const ag_home_source_picker *p,uint64_t epoch){return p->active&&p->epoch==epoch;}
bool ag_home_source_picker_init(ag_home_source_picker *p,const ag_home_source_catalog *c,uint64_t now){
 if(!p||now>INT64_MAX||!ag_home_source_catalog_valid(c))return false;
 ag_home_source_picker next={.marker=MARKER,.last_ms=now,.catalog=*c,.selected=initial(c)};*p=next;return true;
}
bool ag_home_source_picker_scope(ag_home_source_picker *p,uint64_t epoch,bool active,uint64_t now){
 if(!valid(p,now)||!epoch||epoch<p->epoch||(active&&epoch==p->epoch))return false;
 ag_home_source_picker next=*p;transient_clear(&next);next.is_open=0;next.epoch=epoch;next.active=active?1:0;next.last_ms=now;*p=next;return true;
}
bool ag_home_source_picker_rebind(ag_home_source_picker *p,const ag_home_source_catalog *c,uint64_t now){
 if(!valid(p,now)||!ag_home_source_catalog_valid(c)||c->revision<=p->catalog.revision)return false;
 unsigned selected=initial(c);if(p->catalog.count)for(unsigned i=0;i<c->count;i++)if(!strcmp(c->items[i].id,p->catalog.items[p->selected].id)){selected=i;break;}
 ag_home_source_picker next=*p;transient_clear(&next);next.catalog=*c;next.selected=selected;next.last_ms=now;*p=next;return true;
}
bool ag_home_source_picker_open(ag_home_source_picker *p,uint64_t epoch,uint64_t now){
 if(!valid(p,now)||!current(p,epoch)||p->is_open)return false;
 ag_home_source_picker next=*p;transient_clear(&next);next.selected=initial(&next.catalog);next.is_open=1;next.last_ms=now;*p=next;return true;
}
bool ag_home_source_picker_close(ag_home_source_picker *p,uint64_t epoch,uint64_t now){
 if(!valid(p,now)||!current(p,epoch))return false;
 ag_home_source_picker next=*p;transient_clear(&next);next.is_open=0;next.last_ms=now;*p=next;return true;
}
static bool channels(const ag_home_source_item *i){return i->kind==AG_HOME_SOURCE_CHANNELS||!strcmp(i->id,"TV");}
bool ag_home_source_picker_focus(ag_home_source_picker *p,uint64_t epoch,const char *id,bool confirm,uint64_t now){
 if(!id||!valid(p,now)||!current(p,epoch)||!p->is_open||p->pending)return false;
 for(unsigned i=0;i<p->catalog.count;i++)if(!strcmp(id,p->catalog.items[i].id)){
  if(confirm&&!channels(&p->catalog.items[i]))return false;
  ag_home_source_picker next=*p;transient_clear(&next);next.selected=i;next.confirming=confirm&&next.catalog.items[i].enabled;next.feedback=next.catalog.items[i].enabled?AG_HOME_SOURCE_FEEDBACK_NONE:AG_HOME_SOURCE_FEEDBACK_DISABLED;next.last_ms=now;*p=next;return true;
 }
 return false;
}
static unsigned moved(unsigned i,unsigned count,ag_native_key_semantic key){
 unsigned col=i%3;if(key==AG_NATIVE_KEY_LEFT&&col)return i-1;if(key==AG_NATIVE_KEY_RIGHT&&col<2&&i+1<count)return i+1;
 if(key==AG_NATIVE_KEY_UP&&i>=3)return i-3;
 if(key==AG_NATIVE_KEY_DOWN&&(i/3+1)*3<count)return i+3<count?i+3:count-1;
 return i;
}
static bool choose(ag_home_source_picker *p,bool confirmed,ag_home_source_effect *out){
 const ag_home_source_item *i=&p->catalog.items[p->selected];
 if(!i->enabled){p->feedback=AG_HOME_SOURCE_FEEDBACK_DISABLED;out->unavailable=true;return true;}
 if(channels(i)&&!confirmed){p->confirming=1;p->confirm_choice=0;return true;}
 if(p->generation==UINT64_MAX)return false;
 p->generation++;p->pending=1;p->pending_generation=p->generation;p->pending_index=p->selected;p->pending_confirmed=confirmed?1:0;p->confirming=0;p->confirm_choice=0;p->feedback=AG_HOME_SOURCE_FEEDBACK_NONE;
 out->choose=true;out->request=(ag_home_source_request){.epoch=p->epoch,.revision=p->catalog.revision,.generation=p->generation,.index=p->selected,.channel_confirmed=p->pending_confirmed};
 memcpy(out->request.id,i->id,sizeof(out->request.id));return true;
}
ag_home_source_status ag_home_source_picker_native(ag_home_source_picker *p,uint64_t epoch,int64_t symbol,int64_t type,int64_t flags,uint64_t now,ag_home_source_effect *out){
 if(out)*out=(ag_home_source_effect){0};
 if(!out||!valid(p,now)||symbol<0||symbol>UINT32_MAX||type<0||type>UINT32_MAX||flags<0||flags>UINT32_MAX)return AG_HOME_SOURCE_INVALID;
 if(!current(p,epoch)||!p->is_open)return AG_HOME_SOURCE_INACTIVE;
 ag_native_key_semantic key=ag_native_key_symbol_decode(symbol);ag_native_key_phase phase=ag_native_key_phase_decode(type,flags);
 ag_home_source_picker next=*p;ag_home_source_effect effect={0};bool changed=false;
 if(key!=AG_NATIVE_KEY_OK&&phase!=AG_NATIVE_PHASE_UP&&phase!=AG_NATIVE_PHASE_UNKNOWN&&next.ok_pressed)next.press_consumed=1;
 if(key==AG_NATIVE_KEY_BACK&&(phase==AG_NATIVE_PHASE_DOWN||phase==AG_NATIVE_PHASE_REPEAT)){
  if(next.confirming){transient_clear(&next);}else{transient_clear(&next);next.is_open=0;effect.closed=true;}changed=true;
 }else if(key==AG_NATIVE_KEY_OK&&!next.pending&&next.catalog.count){
  if(phase==AG_NATIVE_PHASE_DOWN&&!next.ok_pressed){next.ok_pressed=1;next.press_consumed=0;next.pressed_index=next.selected;next.pressed_confirmation=next.confirming;next.pressed_choice=next.confirm_choice;changed=true;}
  else if(phase==AG_NATIVE_PHASE_UP&&next.ok_pressed){
   bool apply=!next.press_consumed&&next.pressed_index==next.selected&&next.pressed_confirmation==next.confirming&&(!next.confirming||next.pressed_choice==next.confirm_choice);
   press_clear(&next);
   if(apply){if(next.confirming&&!next.confirm_choice){transient_clear(&next);}else if(!choose(&next,next.confirming!=0,&effect))return AG_HOME_SOURCE_INVALID;changed=true;}
  }
 }else if(!next.pending&&next.catalog.count&&(phase==AG_NATIVE_PHASE_DOWN||phase==AG_NATIVE_PHASE_REPEAT)&&key!=AG_NATIVE_KEY_UNKNOWN){
  if(next.confirming){if(key==AG_NATIVE_KEY_LEFT)next.confirm_choice=0;if(key==AG_NATIVE_KEY_RIGHT)next.confirm_choice=1;}
  else next.selected=moved(next.selected,next.catalog.count,key);
  changed=true;
 }
 next.last_ms=now;*p=next;*out=effect;return changed?AG_HOME_SOURCE_UPDATED:AG_HOME_SOURCE_IGNORED;
}
bool ag_home_source_request_current(const ag_home_source_picker *p,const ag_home_source_request *r,uint64_t now){
 if(!r||!valid(p,now)||!p->active||!p->is_open||!p->pending||r->epoch!=p->epoch||r->revision!=p->catalog.revision||r->generation!=p->pending_generation||r->index!=p->pending_index||r->channel_confirmed!=p->pending_confirmed)return false;
 return !memcmp(r->id,p->catalog.items[p->pending_index].id,sizeof(r->id));
}
bool ag_home_source_picker_finish(ag_home_source_picker *p,const ag_home_source_request *r,ag_home_source_feedback feedback,uint64_t now){
 if(!ag_home_source_request_current(p,r,now)||feedback<AG_HOME_SOURCE_FEEDBACK_DISABLED||feedback>AG_HOME_SOURCE_FEEDBACK_BUSY)return false;
 ag_home_source_picker next=*p;transient_clear(&next);next.feedback=feedback;next.last_ms=now;*p=next;return true;
}
bool ag_home_source_picker_view(const ag_home_source_picker *p,uint64_t now,ag_home_source_view *out){
 if(!out||!valid(p,now))return false;
 ag_home_source_view v={.is_open=p->is_open!=0,.empty=!p->catalog.count,.pending=p->pending!=0,.confirmation=p->confirming!=0,.watch_selected=p->confirm_choice!=0,.feedback=p->feedback};
 if(p->is_open){v.page=p->selected/AG_HOME_SOURCE_PAGE_ITEMS;v.pages=(p->catalog.count+AG_HOME_SOURCE_PAGE_ITEMS-1)/AG_HOME_SOURCE_PAGE_ITEMS;
  for(unsigned i=v.page*AG_HOME_SOURCE_PAGE_ITEMS;i<p->catalog.count&&v.count<AG_HOME_SOURCE_PAGE_ITEMS;i++){
   unsigned slot=v.count;ag_home_source_card *card=&v.cards[v.count++];*card=(ag_home_source_card){.index=i,.item=p->catalog.items[i],.x=72+(slot%3)*384,.y=180+(slot/3)*180,.w=360,.h=156,.target_scale=i==p->selected?1.04f:1,.selected=i==p->selected};
  }
 }
 *out=v;return true;
}
