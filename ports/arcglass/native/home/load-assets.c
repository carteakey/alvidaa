#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include "load-assets.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool reject(char *error, size_t size, const char *reason) {
    if (error && size) snprintf(error,size,"Home assets: %s",reason);
    return false;
}
void ag_home_assets_release(ag_home_loaded_assets *loaded) {
    if (!loaded) return;
    for (size_t i=0;i<loaded->texture_count && i<AG_HOME_MAX_TEXTURES;i++)
        free((void *)loaded->textures[i].rgba);
    memset(loaded,0,sizeof(*loaded));
}
static bool timestamp_equal(const struct stat *a,const struct stat *b) {
#ifdef __APPLE__
    return a->st_mtimespec.tv_sec==b->st_mtimespec.tv_sec && a->st_mtimespec.tv_nsec==b->st_mtimespec.tv_nsec &&
           a->st_ctimespec.tv_sec==b->st_ctimespec.tv_sec && a->st_ctimespec.tv_nsec==b->st_ctimespec.tv_nsec;
#else
    return a->st_mtim.tv_sec==b->st_mtim.tv_sec && a->st_mtim.tv_nsec==b->st_mtim.tv_nsec &&
           a->st_ctim.tv_sec==b->st_ctim.tv_sec && a->st_ctim.tv_nsec==b->st_ctim.tv_nsec;
#endif
}
static bool snapshot_equal(const struct stat *a,const struct stat *b) {
    return S_ISREG(a->st_mode) && S_ISREG(b->st_mode) && a->st_dev==b->st_dev &&
        a->st_ino==b->st_ino && a->st_size==b->st_size && timestamp_equal(a,b);
}
static bool read_exact(int fd,unsigned char *data,size_t length) {
    size_t done=0;unsigned interruptions=0;
    while(done<length) {
        ssize_t count=read(fd,data+done,length-done);
        if(count<0 && errno==EINTR && ++interruptions<=64)continue;
        if(count<=0)return false;
        done+=(size_t)count;
    }
    unsigned char extra;
    for(;;) {
        ssize_t count=read(fd,&extra,1);
        if(count<0 && errno==EINTR && ++interruptions<=64)continue;
        return count==0;
    }
}
static bool stable_after(int directory,const char *name,int fd,const struct stat *before) {
    struct stat after,path;
    return !fstat(fd,&after) && !fstatat(directory,name,&path,AT_SYMLINK_NOFOLLOW) &&
        snapshot_equal(before,&after) && snapshot_equal(before,&path);
}
static int regular_file(int directory,const char *name,size_t exact,bool catalog,struct stat *snapshot) {
    /* O_NONBLOCK prevents a replaced FIFO from blocking before fstat rejects it. */
    int fd=openat(directory,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return -1;
    if(fstat(fd,snapshot) || !S_ISREG(snapshot->st_mode) || snapshot->st_size<0 ||
        (catalog ? (!snapshot->st_size || (uint64_t)snapshot->st_size>AG_HOME_CATALOG_BYTES) :
                   (uint64_t)snapshot->st_size!=exact)) {
        close(fd);return -1;
    }
    return fd;
}
static bool uv_equal(ag_home_sprite sprite,int index,float x,float y,float w,float h) {
    float values[]={x,y,w,h};
    if(sprite.texture_index!=index)return false;
    for(unsigned i=0;i<4;i++) {
        float difference=sprite.uv[i]-values[i];if(difference<0)difference=-difference;
        if(!(difference<=.000001f))return false;
    }
    return true;
}
bool ag_home_wallpaper_profile(const ag_home_catalog *catalog) {
    if(!catalog||catalog->texture_count!=12||catalog->assets.texture_count!=12||
       !catalog->assets.revision||catalog->texture_bytes>AG_HOME_MAX_TEXTURE_BYTES)return false;
    const char *names[]={"wallpaper.rgb","deck-blur.rgb","grid-combined.rgb"};
    const uint32_t width[]={1920,960,964},height[]={1080,540,728};
    for(unsigned i=0;i<3;i++)if(strncmp(catalog->textures[i].name,names[i],sizeof(catalog->textures[i].name))||
        catalog->textures[i].width!=width[i]||catalog->textures[i].height!=height[i]||
        catalog->textures[i].format!=AG_HOME_PIXEL_RGB8)return false;
    for(unsigned i=3;i<12;i++)if(catalog->textures[i].format!=AG_HOME_PIXEL_RGBA8)return false;
    return uv_equal(catalog->assets.wallpaper,0,0,0,1,1)&&
        uv_equal(catalog->assets.deck_blur,1,0,0,1,1)&&
        uv_equal(catalog->assets.grid_deck_blur,2,2.0f/964,2.0f/728,960.0f/964,540.0f/728)&&
        uv_equal(catalog->assets.grid_frost,2,2.0f/964,546.0f/728,320.0f/964,180.0f/728);
}
static bool compatible(const ag_home_catalog *reference,const ag_home_catalog *candidate) {
    if(!ag_home_wallpaper_profile(reference)||!ag_home_wallpaper_profile(candidate)||
       reference->texture_bytes!=candidate->texture_bytes)return false;
    for(unsigned i=0;i<12;i++) {
        const ag_home_catalog_texture *a=&reference->textures[i],*b=&candidate->textures[i];
        if(memcmp(a->name,b->name,sizeof(a->name))||a->width!=b->width||a->height!=b->height||a->format!=b->format)return false;
    }
    ag_home_scene_assets expected=reference->assets;expected.revision=candidate->assets.revision;
    return !memcmp(&expected,&candidate->assets,sizeof(expected));
}
static bool identifier(const char *id) {
    if(!id)return false;
    size_t n=strnlen(id,64);if(!n||n>=64)return false;
    for(size_t i=0;i<n;i++)if(!((id[i]>='a'&&id[i]<='z')||
        (id[i]>='0'&&id[i]<='9')||id[i]=='_'||id[i]=='-'))return false;
    return true;
}
static bool assets_load(const char *absolute_directory,ag_home_loaded_assets *out,
        const char *expected_id,const ag_home_catalog *reference,bool background_only,char *error,size_t error_size) {
    if(error&&error_size)error[0]=0;
    if(!absolute_directory || absolute_directory[0]!='/' || !out)
        return reject(error,error_size,"absolute directory and output are required");
    char directory_name[PATH_MAX];size_t length=strnlen(absolute_directory,sizeof(directory_name));
    if(length>=sizeof(directory_name))return reject(error,error_size,"directory path is too long");
    memcpy(directory_name,absolute_directory,length+1);
    while(length>1 && directory_name[length-1]=='/')directory_name[--length]=0;
    const char *last=strrchr(directory_name,'/');last=last?last+1:directory_name;
    if(!strcmp(last,".")||!strcmp(last,".."))return reject(error,error_size,"directory must not end in a dot component");
    int directory=open(directory_name,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(directory<0)return reject(error,error_size,"cannot open asset directory");
    ag_home_loaded_assets candidate={0};struct stat snapshot;
    int fd=regular_file(directory,"catalog.txt",0,true,&snapshot);
    if(fd<0){close(directory);return reject(error,error_size,"catalog must be a bounded regular file");}
    size_t catalog_bytes=(size_t)snapshot.st_size;
    unsigned char *metadata=malloc(catalog_bytes);
    if(!metadata){close(fd);close(directory);return reject(error,error_size,"catalog allocation failed");}
    bool read_ok=read_exact(fd,metadata,catalog_bytes) && stable_after(directory,"catalog.txt",fd,&snapshot);
    close(fd);
    if(!read_ok) {
        free(metadata);close(directory);return reject(error,error_size,"catalog changed or was incomplete");
    }
    bool parsed=ag_home_catalog_parse((const char *)metadata,catalog_bytes,&candidate.catalog,error,error_size);
    free(metadata);
    if(!parsed){close(directory);return false;}
    if(expected_id) {
        if(!identifier(expected_id)||!ag_home_wallpaper_profile(&candidate.catalog)||
           (reference&&!compatible(reference,&candidate.catalog))) {
            reject(error,error_size,"incompatible wallpaper-only profile");goto failed;
        }
        fd=regular_file(directory,"wallpaper.id",0,true,&snapshot);
        if(fd<0){reject(error,error_size,"missing wallpaper identity");goto failed;}
        char identity[64];size_t wanted=strlen(expected_id);
        bool identity_ok=snapshot.st_size==(off_t)(wanted+1)&&snapshot.st_size<=(off_t)sizeof(identity)&&
            read_exact(fd,(unsigned char *)identity,(size_t)snapshot.st_size)&&
            stable_after(directory,"wallpaper.id",fd,&snapshot)&&
            !memcmp(identity,expected_id,wanted)&&identity[wanted]=='\n';
        close(fd);
        if(!identity_ok){reject(error,error_size,"wallpaper identity mismatch");goto failed;}
    }
    size_t count=background_only?3:candidate.catalog.texture_count;
    for(size_t i=0;i<count;i++) {
        const ag_home_catalog_texture *entry=&candidate.catalog.textures[i];
        size_t bytes=(size_t)entry->width*entry->height*ag_home_pixel_bytes(entry->format);
        if(bytes>AG_HOME_MAX_TEXTURE_BYTES-candidate.bytes) {
            reject(error,error_size,"texture byte budget exceeded");goto failed;
        }
        fd=regular_file(directory,entry->name,bytes,false,&snapshot);
        if(fd<0){reject(error,error_size,"texture must be a regular file of exact pixel length");goto failed;}
        unsigned char *pixels=malloc(bytes);
        if(!pixels){close(fd);reject(error,error_size,"texture allocation failed");goto failed;}
        candidate.textures[i]=(ag_home_texture){.width=entry->width,.height=entry->height,.rgba=pixels,.bytes=bytes,.format=entry->format};
        candidate.texture_count=i+1;candidate.bytes+=bytes;
        read_ok=read_exact(fd,pixels,bytes) && stable_after(directory,entry->name,fd,&snapshot);
        close(fd);
        if(!read_ok){reject(error,error_size,"texture changed or was incomplete");goto failed;}
    }
    close(directory);*out=candidate;return true;
failed:
    close(directory);ag_home_assets_release(&candidate);return false;
}
bool ag_home_assets_load(const char *directory,ag_home_loaded_assets *out,char *error,size_t size) {
    return assets_load(directory,out,NULL,NULL,false,error,size);
}
bool ag_home_wallpaper_assets_load(const char *directory,const char *id,const ag_home_catalog *reference,
        ag_home_loaded_assets *out,char *error,size_t size) {
    if(!identifier(id)||!ag_home_wallpaper_profile(reference))
        return reject(error,size,"valid wallpaper identity/profile required");
    return assets_load(directory,out,id,reference,true,error,size);
}
bool ag_home_wallpaper_bundle_load(const char *directory,const char *id,ag_home_loaded_assets *out,
        char *error,size_t size) {
    if(!identifier(id))return reject(error,size,"valid wallpaper identity required");
    return assets_load(directory,out,id,NULL,false,error,size);
}
bool ag_home_wallpaper_page_load(const char *path,const char *name,ag_home_texture *out,
        char *error,size_t size) {
    if(error&&size)error[0]=0;
    if(!path||path[0]!='/'||!name||!out)return reject(error,size,"absolute page directory and output required");
    size_t n=strnlen(name,128),length=strnlen(path,PATH_MAX);
    if(!n||n>=128||length>=PATH_MAX||strstr(name,".."))return reject(error,size,"page path is invalid");
    for(size_t i=0;i<n;i++)if(!((name[i]>='a'&&name[i]<='z')||(name[i]>='A'&&name[i]<='Z')||
        (name[i]>='0'&&name[i]<='9')||name[i]=='_'||name[i]=='-'||name[i]=='.'))
        return reject(error,size,"page name must be a basename");
    char directory_name[PATH_MAX];memcpy(directory_name,path,length+1);
    while(length>1&&directory_name[length-1]=='/')directory_name[--length]=0;
    const char *last=strrchr(directory_name,'/');last=last?last+1:directory_name;
    if(!strcmp(last,".")||!strcmp(last,".."))return reject(error,size,"page directory must not end in a dot component");
    int directory=open(directory_name,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(directory<0)return reject(error,size,"cannot open page directory");
    const size_t bytes=(size_t)1280*720*3;struct stat snapshot;
    int fd=regular_file(directory,name,bytes,false,&snapshot);
    if(fd<0){close(directory);return reject(error,size,"page must have exact prepared RGB size");}
    unsigned char *pixels=malloc(bytes);
    if(!pixels){close(fd);close(directory);return reject(error,size,"page allocation failed");}
    bool ok=read_exact(fd,pixels,bytes)&&stable_after(directory,name,fd,&snapshot);
    int closed=close(fd);close(directory);
    if(!ok||closed){free(pixels);return reject(error,size,"page changed or read failed");}
    *out=(ag_home_texture){.width=1280,.height=720,.rgba=pixels,.bytes=bytes,.format=AG_HOME_PIXEL_RGB8};
    return true;
}
