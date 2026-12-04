#include "catalog.h"
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool reject(char *error, size_t size, const char *reason) {
    if(error&&size)snprintf(error,size,"Home catalog: %s",reason);
    return false;
}
static bool integer(const char *s, uint64_t maximum, uint64_t *out) {
    size_t n=strlen(s);if(!n||n>20)return false;
    for(size_t i=0;i<n;i++)if(s[i]<'0'||s[i]>'9')return false;
    errno=0;char *end;unsigned long long value=strtoull(s,&end,10);
    if(errno||*end||value>maximum)return false;*out=(uint64_t)value;return true;
}
static bool number(const char *s, float *out) {
    if(!*s)return false;errno=0;char *end;float value=strtof(s,&end);
    if(errno||*end||!isfinite(value))return false;*out=value;return true;
}
static bool basename_valid(const char *s) {
    size_t n=strlen(s);if(!n||n>127||strstr(s,"..")||!strcmp(s,"."))return false;
    for(size_t i=0;i<n;i++)if(!((s[i]>='a'&&s[i]<='z')||(s[i]>='A'&&s[i]<='Z')||
        (s[i]>='0'&&s[i]<='9')||s[i]=='_'||s[i]=='-'||s[i]=='.'))return false;
    return true;
}
struct role { const char *name; size_t offset; };
#define ROLE(name) {#name,offsetof(ag_home_scene_assets,name)}
static const struct role roles[]={ROLE(wallpaper),ROLE(deck_blur),ROLE(grid_frost),
    ROLE(grid_deck_blur),ROLE(glass_tint),ROLE(shelf_shadow),ROLE(focus_shadow),ROLE(topbar),ROLE(top_focus),ROLE(title)};
#undef ROLE
static bool sprite(char **tokens, size_t texture_count, ag_home_sprite *out) {
    uint64_t index;if(!integer(tokens[0],AG_HOME_MAX_TEXTURES-1,&index)||index>=texture_count)return false;
    ag_home_sprite value={.texture_index=(int)index};
    for(int i=0;i<4;i++)if(!number(tokens[i+1],&value.uv[i])||value.uv[i]<0||value.uv[i]>1)return false;
    if(value.uv[2]<=0||value.uv[3]<=0||value.uv[0]+value.uv[2]>1.000001f||value.uv[1]+value.uv[3]>1.000001f)return false;
    *out=value;return true;
}
bool ag_home_catalog_parse(const char *data,size_t bytes,ag_home_catalog *out,char *error,size_t error_size) {
    if(error&&error_size)error[0]=0;
    if(!data||!out||!bytes||bytes>AG_HOME_CATALOG_BYTES)return reject(error,error_size,"invalid input size");
    for(size_t i=0;i<bytes;i++)if((unsigned char)data[i]>126||((unsigned char)data[i]<32&&data[i]!='\n'&&data[i]!='\r'&&data[i]!='\t'))
        return reject(error,error_size,"non-ASCII or control character");
    ag_home_catalog candidate={0};bool revision=false,bindings=false;
    bool role_seen[sizeof(roles)/sizeof(roles[0])]={0},favorite_seen[6]={0},app_seen[11]={0},glyph_seen[11]={0};
    size_t position=0,lines=0;
    while(position<bytes) {
        if(++lines>512)return reject(error,error_size,"line count limit");
        size_t end=position;while(end<bytes&&data[end]!='\n')end++;
        if(end-position>=512)return reject(error,error_size,"line length limit");
        char line[512];memcpy(line,data+position,end-position);line[end-position]=0;position=end<bytes?end+1:end;
        char *comment=strchr(line,'#');if(comment)*comment=0;
        char *tokens[12],*p=line;size_t count=0;
        while(*p) {
            while(*p==' '||*p=='\t'||*p=='\r')p++;if(!*p)break;
            if(count==12)return reject(error,error_size,"token limit");tokens[count++]=p;
            while(*p&&*p!=' '&&*p!='\t'&&*p!='\r')p++;if(*p)*p++=0;
        }
        if(!count)continue;
        if(!strcmp(tokens[0],"revision")) {
            uint64_t value;if(count!=2||revision||bindings||candidate.texture_count||!integer(tokens[1],UINT64_MAX,&value)||!value)
                return reject(error,error_size,"invalid or duplicate revision");
            candidate.assets.revision=value;revision=true;
        }else if(!strcmp(tokens[0],"texture")) {
            uint64_t w,h;if((count!=4&&count!=5)||!revision||bindings||candidate.texture_count==AG_HOME_MAX_TEXTURES||!basename_valid(tokens[1])||
                !integer(tokens[2],AG_HOME_MAX_TEXTURE_DIMENSION,&w)||!integer(tokens[3],AG_HOME_MAX_TEXTURE_DIMENSION,&h)||!w||!h)
                return reject(error,error_size,"invalid texture declaration");
            for(size_t i=0;i<candidate.texture_count;i++)if(!strcmp(candidate.textures[i].name,tokens[1]))return reject(error,error_size,"duplicate texture");
            ag_home_pixel_format format=AG_HOME_PIXEL_RGBA8;
            if(count==5) {
                if(!strcmp(tokens[4],"rgb8"))format=AG_HOME_PIXEL_RGB8;
                else if(strcmp(tokens[4],"rgba8"))return reject(error,error_size,"unknown pixel format");
            }
            size_t length=(size_t)w*(size_t)h*ag_home_pixel_bytes(format);if(length>AG_HOME_MAX_TEXTURE_BYTES-candidate.texture_bytes)return reject(error,error_size,"texture budget");
            ag_home_catalog_texture *t=&candidate.textures[candidate.texture_count++];strcpy(t->name,tokens[1]);t->width=(uint32_t)w;t->height=(uint32_t)h;t->format=format;candidate.texture_bytes+=length;
        }else if(!strcmp(tokens[0],"bind")) {
            bindings=true;uint64_t index;if((count!=3&&count!=7)||!integer(tokens[2],AG_HOME_MAX_TEXTURES-1,&index)||index>=candidate.texture_count)return reject(error,error_size,"invalid role texture");
            size_t role=0;while(role<sizeof(roles)/sizeof(*roles)&&strcmp(tokens[1],roles[role].name))role++;
            if(role==sizeof(roles)/sizeof(*roles)||role_seen[role])return reject(error,error_size,"unknown or duplicate role");
            ag_home_sprite *s=(ag_home_sprite *)((unsigned char *)&candidate.assets+roles[role].offset);
            if(count==7) {if(!sprite(tokens+2,candidate.texture_count,s))return reject(error,error_size,"invalid role UV");}
            else *s=(ag_home_sprite){.texture_index=(int)index,.uv={0,0,1,1}};
            role_seen[role]=true;
        }else if(!strcmp(tokens[0],"sprite")) {
            bindings=true;uint64_t index;bool favorite=count>1&&!strcmp(tokens[1],"favorite"),app=count>1&&!strcmp(tokens[1],"app");
            if(count!=8||(!favorite&&!app)||!integer(tokens[2],favorite?5:10,&index))return reject(error,error_size,"invalid sprite declaration");
            bool *seen=favorite?favorite_seen:app_seen;ag_home_sprite *target=favorite?candidate.assets.favorites:candidate.assets.apps;
            if(seen[index]||!sprite(tokens+3,candidate.texture_count,&target[index]))return reject(error,error_size,"invalid or duplicate sprite");seen[index]=true;
        }else if(!strcmp(tokens[0],"glyph")) {
            bindings=true;uint64_t index;if(count!=10||!integer(tokens[1],10,&index)||glyph_seen[index])return reject(error,error_size,"invalid or duplicate glyph");
            ag_home_glyph *g=&candidate.assets.glyphs[index];
            if(!sprite(tokens+2,candidate.texture_count,&g->sprite)||!number(tokens[7],&g->width)||!number(tokens[8],&g->height)||!number(tokens[9],&g->advance)||
                g->width<=0||g->width>64||g->height<=0||g->height>64||g->advance<=0||g->advance>64)
                return reject(error,error_size,"invalid glyph metrics");
            glyph_seen[index]=true;
        }else return reject(error,error_size,"unknown declaration");
    }
    if(!revision||!candidate.texture_count)return reject(error,error_size,"missing revision/textures");
    for(size_t i=0;i<sizeof(role_seen)/sizeof(*role_seen);i++)if(!role_seen[i])return reject(error,error_size,"missing role");
    for(int i=0;i<6;i++)if(!favorite_seen[i])return reject(error,error_size,"missing favorite");
    for(int i=0;i<11;i++)if(!app_seen[i]||!glyph_seen[i])return reject(error,error_size,"missing app/glyph");
    candidate.assets.texture_count=(unsigned)candidate.texture_count;*out=candidate;return true;
}
