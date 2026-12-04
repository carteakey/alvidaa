#include "wallpaper-picker.h"
#include "native-key-symbols.h"

#include <limits.h>
#include <string.h>

#define PICKER_MARKER UINT64_C(0x41524357504b5231)

static bool reject(char *error,size_t capacity,const char *message) {
    if(error&&capacity) {
        size_t length=strlen(message);
        if(length>=capacity)length=capacity-1;
        memcpy(error,message,length);error[length]=0;
    }
    return false;
}
static size_t bounded_length(const char *text,size_t capacity) {
    size_t length=0;while(length<capacity&&text[length])length++;return length;
}
static bool identifier(const char text[64]) {
    size_t n=bounded_length(text,64);if(!n||n==64)return false;
    for(size_t i=0;i<n;i++)
        if(!((text[i]>='a'&&text[i]<='z')||(text[i]>='0'&&text[i]<='9')||
             text[i]=='_'||text[i]=='-'))return false;
    return true;
}
static bool page_name(const char text[128]) {
    size_t n=bounded_length(text,128);
    if(n<5||n==128||strcmp(text+n-4,".rgb")||strstr(text,".."))return false;
    for(size_t i=0;i<n;i++)
        if(!((text[i]>='a'&&text[i]<='z')||(text[i]>='A'&&text[i]<='Z')||
             (text[i]>='0'&&text[i]<='9')||text[i]=='_'||text[i]=='-'||text[i]=='.'))return false;
    return true;
}
static char lower_ascii(char c) {return c>='A'&&c<='Z'?(char)(c-'A'+'a'):c;}
static bool same_page(const char *a,const char *b) {
    while(*a&&*b)if(lower_ascii(*a++)!=lower_ascii(*b++))return false;
    return *a==*b;
}
bool ag_home_wallpaper_catalog_valid(const ag_home_wallpaper_catalog *c) {
    if(!c||!c->count||c->count>AG_HOME_WALLPAPER_MAX_ITEMS||!c->page_count||
       c->page_count>AG_HOME_WALLPAPER_MAX_PAGES||c->page_count!=(c->count+8)/9)return false;
    for(size_t i=0;i<c->page_count;i++) {
        if(!page_name(c->pages[i]))return false;
        for(size_t j=0;j<i;j++)if(same_page(c->pages[i],c->pages[j]))return false;
    }
    for(size_t i=0;i<c->count;i++) {
        if(!identifier(c->items[i].id)||!identifier(c->items[i].bundle))return false;
        for(size_t j=0;j<i;j++)
            if(!strcmp(c->items[i].id,c->items[j].id)||!strcmp(c->items[i].bundle,c->items[j].bundle))return false;
    }
    return true;
}
static bool space(char c) {return c==' '||c=='\t'||c=='\r';}
bool ag_home_wallpaper_catalog_parse(const char *data,size_t bytes,
    ag_home_wallpaper_catalog *out,char *error,size_t error_size) {
    if(!data||!out||!bytes||bytes>AG_HOME_WALLPAPER_CATALOG_BYTES)
        return reject(error,error_size,"Invalid wallpaper catalogue size");
    for(size_t i=0;i<bytes;i++) {
        unsigned char c=(unsigned char)data[i];
        if(c>126||(c<32&&c!='\n'&&c!='\r'&&c!='\t'))
            return reject(error,error_size,"Wallpaper catalogue requires ASCII");
    }
    ag_home_wallpaper_catalog next={0};bool header=false,items=false;
    size_t position=0,lines=0;
    while(position<bytes) {
        size_t start=position;while(position<bytes&&data[position]!='\n')position++;
        size_t length=position-start;if(position<bytes)position++;
        if(++lines>96||length>=512)return reject(error,error_size,"Wallpaper catalogue line limit");
        char line[512];memcpy(line,data+start,length);line[length]=0;
        char *hash=strchr(line,'#');if(hash)*hash=0;
        char *tokens[3],*p=line;size_t count=0;
        while(*p) {
            while (space(*p)) p++;
            if (!*p) break;
            if(count==3)return reject(error,error_size,"Wallpaper catalogue argument limit");
            tokens[count++]=p;while(*p&&!space(*p))p++;if(*p)*p++=0;
        }
        if(!count)continue;
        if(!strcmp(tokens[0],"arcglass-wallpapers")) {
            if(header||count!=2||strcmp(tokens[1],"1"))
                return reject(error,error_size,"Unsupported/duplicate wallpaper catalogue header");
            header=true;
        }else if(!header)return reject(error,error_size,"Wallpaper catalogue header must be first");
        else if(!strcmp(tokens[0],"page")) {
            if(items||count!=2||next.page_count==AG_HOME_WALLPAPER_MAX_PAGES||strlen(tokens[1])>=128)
                return reject(error,error_size,"Invalid wallpaper page declaration");
            strcpy(next.pages[next.page_count++],tokens[1]);
        }else if(!strcmp(tokens[0],"item")) {
            if(count!=3||next.count==AG_HOME_WALLPAPER_MAX_ITEMS||strlen(tokens[1])>=64||strlen(tokens[2])>=64)
                return reject(error,error_size,"Invalid wallpaper item declaration");
            items=true;
            strcpy(next.items[next.count].id,tokens[1]);strcpy(next.items[next.count].bundle,tokens[2]);next.count++;
        }else return reject(error,error_size,"Unknown wallpaper catalogue record");
    }
    if(!header||!ag_home_wallpaper_catalog_valid(&next))
        return reject(error,error_size,"Incomplete/invalid wallpaper catalogue");
    *out=next;if(error&&error_size)error[0]=0;return true;
}

static void clear_effect(ag_home_wallpaper_effect *effect) {
    if(effect)*effect=(ag_home_wallpaper_effect){0};
}
static void clear_press(ag_home_wallpaper_picker *p) {
    p->ok_pressed=p->ok_consumed=0;p->pressed_index=0;
}
static void clear_pending(ag_home_wallpaper_picker *p) {
    p->pending=0;p->pending_generation=0;p->pending_index=0;
}
static void close_state(ag_home_wallpaper_picker *p) {
    p->is_open=0;p->selected=p->current;p->last_error=0;
    clear_press(p);clear_pending(p);
}
static bool valid(const ag_home_wallpaper_picker *p,uint64_t now) {
    if(!p||p->marker!=PICKER_MARKER||now>INT64_MAX||now<p->last_ms||!p->count||
       p->count>AG_HOME_WALLPAPER_MAX_ITEMS||p->current>=p->count||p->selected>=p->count||
       p->active>1||p->is_open>1||p->pending>1||p->ok_pressed>1||p->ok_consumed>1||p->last_error>1||
       (p->active&&!p->epoch)||(p->is_open&&!p->active))return false;
    if(!p->is_open&&(p->pending||p->ok_pressed||p->last_error||p->selected!=p->current))return false;
    if(p->pending&&(!p->is_open||p->ok_pressed||!p->pending_generation||
       p->pending_generation!=p->generation||p->pending_index!=p->selected))return false;
    if(p->ok_pressed&&(!p->is_open||p->pressed_index>=p->count))return false;
    return true;
}
static bool current_scope(const ag_home_wallpaper_picker *p,uint64_t epoch) {
    return p->active&&p->epoch==epoch;
}
bool ag_home_wallpaper_picker_init(ag_home_wallpaper_picker *p,unsigned count,
    unsigned current,uint64_t now) {
    if(!p||!count||count>AG_HOME_WALLPAPER_MAX_ITEMS||current>=count||now>INT64_MAX)return false;
    ag_home_wallpaper_picker next={0};next.marker=PICKER_MARKER;next.count=count;
    next.current=next.selected=current;next.last_ms=now;*p=next;return true;
}
bool ag_home_wallpaper_picker_scope(ag_home_wallpaper_picker *p,uint64_t epoch,
    bool active,uint64_t now) {
    if(!valid(p,now)||!epoch||epoch<p->epoch||(active&&epoch==p->epoch))return false;
    ag_home_wallpaper_picker next=*p;close_state(&next);
    next.epoch=epoch;next.active=active?1:0;next.last_ms=now;*p=next;return true;
}
bool ag_home_wallpaper_picker_open(ag_home_wallpaper_picker *p,uint64_t epoch,uint64_t now) {
    if(!valid(p,now)||!current_scope(p,epoch)||p->is_open)return false;
    ag_home_wallpaper_picker next=*p;close_state(&next);next.is_open=1;next.last_ms=now;*p=next;return true;
}
bool ag_home_wallpaper_picker_close(ag_home_wallpaper_picker *p,uint64_t epoch,uint64_t now) {
    if(!valid(p,now)||!current_scope(p,epoch))return false;
    ag_home_wallpaper_picker next=*p;close_state(&next);next.last_ms=now;*p=next;return true;
}
static bool word(int64_t value) {return value>=0&&value<=UINT32_MAX;}
static unsigned moved(unsigned selected,unsigned count,ag_native_key_semantic key) {
    unsigned column=selected%3;
    if(key==AG_NATIVE_KEY_LEFT&&column)return selected-1;
    if(key==AG_NATIVE_KEY_RIGHT&&column<2&&selected+1<count)return selected+1;
    if(key==AG_NATIVE_KEY_UP&&selected>=3)return selected-3;
    if(key==AG_NATIVE_KEY_DOWN) {
        unsigned row_start=(selected/3+1)*3;
        if(row_start<count)return selected+3<count?selected+3:count-1;
    }
    return selected;
}
ag_home_wallpaper_status ag_home_wallpaper_picker_native(ag_home_wallpaper_picker *p,
    uint64_t epoch,int64_t symbol,int64_t type,int64_t flags,uint64_t now,
    ag_home_wallpaper_effect *effect) {
    clear_effect(effect);
    if(!effect||!valid(p,now))return AG_HOME_WALLPAPER_INVALID;
    if(!current_scope(p,epoch)||!p->is_open)return AG_HOME_WALLPAPER_INACTIVE;
    if(!word(symbol)||!word(type)||!word(flags))return AG_HOME_WALLPAPER_INVALID;
    ag_native_key_semantic key=ag_native_key_symbol_decode(symbol);
    ag_native_key_phase phase=ag_native_key_phase_decode(type,flags);
    ag_home_wallpaper_picker next=*p;bool changed=false;
    if(key!=AG_NATIVE_KEY_OK&&(phase==AG_NATIVE_PHASE_DOWN||phase==AG_NATIVE_PHASE_REPEAT)) {
        changed=next.pending||(next.ok_pressed&&!next.ok_consumed);
        clear_pending(&next);if(next.ok_pressed)next.ok_consumed=1;
    }
    if(key==AG_NATIVE_KEY_OK) {
        if(phase==AG_NATIVE_PHASE_DOWN&&!next.ok_pressed) {
            if(next.generation==UINT64_MAX)return AG_HOME_WALLPAPER_INVALID;
            clear_pending(&next);next.ok_pressed=1;next.ok_consumed=0;
            next.pressed_index=next.selected;next.last_error=0;changed=true;
        }else if(phase==AG_NATIVE_PHASE_UP&&next.ok_pressed) {
            if(!next.ok_consumed&&next.pressed_index==next.selected) {
                if(next.generation==UINT64_MAX)return AG_HOME_WALLPAPER_INVALID;
                next.generation++;next.pending_generation=next.generation;
                next.pending_index=next.selected;next.pending=1;next.last_error=0;
                effect->apply=true;effect->index=next.selected;effect->generation=next.generation;
            }
            clear_press(&next);changed=true;
        }
    }else if(phase==AG_NATIVE_PHASE_DOWN||phase==AG_NATIVE_PHASE_REPEAT) {
        if(key==AG_NATIVE_KEY_BACK) {
            close_state(&next);effect->closed=true;changed=true;
        }else if(key>=AG_NATIVE_KEY_LEFT&&key<=AG_NATIVE_KEY_DOWN) {
            next.selected=moved(next.selected,next.count,key);next.last_error=0;changed=true;
        }
    }
    next.last_ms=now;*p=next;
    return changed?AG_HOME_WALLPAPER_UPDATED:AG_HOME_WALLPAPER_IGNORED;
}
bool ag_home_wallpaper_picker_request_current(const ag_home_wallpaper_picker *p,
    uint64_t epoch,uint64_t generation,unsigned index,uint64_t now) {
    return valid(p,now)&&current_scope(p,epoch)&&p->is_open&&p->pending&&generation&&
        generation==p->pending_generation&&index==p->pending_index;
}
bool ag_home_wallpaper_picker_finish(ag_home_wallpaper_picker *p,uint64_t epoch,
    uint64_t generation,unsigned index,bool success,uint64_t now) {
    if(!ag_home_wallpaper_picker_request_current(p,epoch,generation,index,now))return false;
    ag_home_wallpaper_picker next=*p;clear_pending(&next);clear_press(&next);
    if(success) {next.current=index;close_state(&next);}
    else next.last_error=1;
    next.last_ms=now;*p=next;return true;
}
