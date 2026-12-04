/* Host-only ANGLE pbuffer preview/replay. No TV libraries, network, physical
 * input, native binding or Wayland. Replay scope assertions are mocked only. */
#define _DARWIN_C_SOURCE
#define EGL_EGL_PROTOTYPES 0
#define GL_GLES_PROTOTYPES 0
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include "renderer.h"
#include "catalog.h"
#include "input.h"
#include "replay-script.h"
#include "csp-key-message.h"
#include "preferences-store.h"
#include "load-assets.h"
#include "wallpaper-picker.h"
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

#define PREVIEW_WIDTH 1920
#define PREVIEW_HEIGHT 1080
#define EGL_PLATFORM_ANGLE_ANGLE 0x3202
#define EGL_PLATFORM_ANGLE_TYPE_ANGLE 0x3203
#define EGL_PLATFORM_ANGLE_TYPE_METAL_ANGLE 0x3489
typedef EGLDisplay (*platform_display_ext)(EGLenum, void *, const EGLint *);

struct host {
    void *egl_lib, *gl_lib;
    PFNEGLGETPROCADDRESSPROC get_proc;
    PFNEGLINITIALIZEPROC initialize;
    PFNEGLBINDAPIPROC bind_api;
    PFNEGLCHOOSECONFIGPROC choose_config;
    PFNEGLCREATECONTEXTPROC create_context;
    PFNEGLCREATEPBUFFERSURFACEPROC create_surface;
    PFNEGLMAKECURRENTPROC make_current;
    PFNEGLDESTROYSURFACEPROC destroy_surface;
    PFNEGLDESTROYCONTEXTPROC destroy_context;
    PFNEGLTERMINATEPROC terminate;
    PFNEGLGETERRORPROC error;
    PFNGLREADPIXELSPROC read_pixels;
    PFNGLGETERRORPROC gl_error;
    PFNGLGETSTRINGPROC gl_string;
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
};
static struct host host;

static void close_host(void) {
    if (host.make_current && host.display)
        host.make_current(host.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (host.destroy_surface && host.surface) host.destroy_surface(host.display, host.surface);
    if (host.destroy_context && host.context) host.destroy_context(host.display, host.context);
    if (host.terminate && host.display) host.terminate(host.display);
    if (host.gl_lib) dlclose(host.gl_lib);
    if (host.egl_lib) dlclose(host.egl_lib);
}

static _Noreturn void fatal(const char *message) {
    fprintf(stderr, "native-home preview: %s\n", message);
    exit(1);
}

static void *resolve_gl(const char *name, void *user) {
    struct host *h = user;
    void *address = dlsym(h->gl_lib, name);
    if (!address && h->get_proc) {
        __eglMustCastToProperFunctionPointerType function = h->get_proc(name);
        _Static_assert(sizeof(address) == sizeof(function), "Function pointer size");
        memcpy(&address, &function, sizeof(address));
    }
    return address;
}

/* Measure the owned replay renderer only, after the independent GPU fixtures.
 * These wrappers forward genuine host GLES calls; no vendor code is loaded. */
struct preparation_counts {
    uint64_t texture_uploads, shader_compiles, program_links, buffer_uploads;
    uint64_t texture_bytes;
};
static struct preparation_counts preparation;
static PFNGLTEXIMAGE2DPROC measured_tex_image;
static PFNGLCOMPILESHADERPROC measured_compile_shader;
static PFNGLLINKPROGRAMPROC measured_link_program;
static PFNGLBUFFERDATAPROC measured_buffer_data;
static void GL_APIENTRY count_tex_image(GLenum target, GLint level, GLint internal,
        GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type,
        const void *pixels) {
    preparation.texture_uploads++;
    if (width > 0 && height > 0 && (format == GL_RGBA||format==GL_RGB) && type == GL_UNSIGNED_BYTE)
        preparation.texture_bytes += (uint64_t)width * (uint64_t)height * (format==GL_RGB?3u:4u);
    measured_tex_image(target,level,internal,width,height,border,format,type,pixels);
}
static void GL_APIENTRY count_compile_shader(GLuint shader) {
    preparation.shader_compiles++; measured_compile_shader(shader);
}
static void GL_APIENTRY count_link_program(GLuint program) {
    preparation.program_links++; measured_link_program(program);
}
static void GL_APIENTRY count_buffer_data(GLenum target, GLsizeiptr bytes,
        const void *data, GLenum usage) {
    preparation.buffer_uploads++; measured_buffer_data(target,bytes,data,usage);
}
static void *resolve_measured_gl(const char *name, void *user) {
    void *address=resolve_gl(name,user);
    if(!address)return NULL;
#define MEASURE(type, field, symbol, wrapper) do { \
    if(!strcmp(name,symbol)) { \
        type function=wrapper; \
        _Static_assert(sizeof(function)==sizeof(address),"Host function pointer size"); \
        memcpy(&field,&address,sizeof(address)); \
        memcpy(&address,&function,sizeof(address)); \
        return address; \
    } \
} while(0)
    MEASURE(PFNGLTEXIMAGE2DPROC,measured_tex_image,"glTexImage2D",count_tex_image);
    MEASURE(PFNGLCOMPILESHADERPROC,measured_compile_shader,"glCompileShader",count_compile_shader);
    MEASURE(PFNGLLINKPROGRAMPROC,measured_link_program,"glLinkProgram",count_link_program);
    MEASURE(PFNGLBUFFERDATAPROC,measured_buffer_data,"glBufferData",count_buffer_data);
#undef MEASURE
    return address;
}
static void check_warm_counts(const struct preparation_counts *initial) {
    if(preparation.texture_uploads!=initial->texture_uploads ||
       preparation.shader_compiles!=initial->shader_compiles ||
       preparation.program_links!=initial->program_links ||
       preparation.buffer_uploads!=initial->buffer_uploads ||
       preparation.texture_bytes!=initial->texture_bytes)
        fatal("Native replay performed graphics preparation during the warm path");
}

static bool host_library(const char *directory, const char *name, char result[PATH_MAX]) {
    char combined[PATH_MAX];
    int length = snprintf(combined, sizeof(combined), "%s/%s", directory, name);
    if (length <= 0 || (size_t)length >= sizeof(combined) || !realpath(combined, result)) return false;
    size_t prefix = strlen(directory);
    if (strncmp(result, directory, prefix) || result[prefix] != '/') return false;
    int fd = open(result, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct stat st;
    uint32_t magic = 0;
    bool ok = fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
        read(fd, &magic, sizeof(magic)) == sizeof(magic) &&
        (magic == 0xfeedfacf || magic == 0xcffaedfe || magic == 0xcafebabe || magic == 0xbebafeca ||
         magic == 0xcafebabf || magic == 0xbfbafeca);
    if (fd >= 0) close(fd);
    return ok;
}

static void open_host(const char *angle_directory) {
    char directory[PATH_MAX], egl_path[PATH_MAX], gl_path[PATH_MAX];
    if (!realpath(angle_directory, directory) || strncmp(directory, "/Applications/", 14) ||
            !host_library(directory, "libEGL.dylib", egl_path) ||
            !host_library(directory, "libGLESv2.dylib", gl_path))
        fatal("ANGLE must be an explicit installed Mac application library pair under /Applications");
    atexit(close_host);
    host.egl_lib = dlopen(egl_path, RTLD_NOW | RTLD_LOCAL);
    if (!host.egl_lib) fatal(dlerror());
    host.gl_lib = dlopen(gl_path, RTLD_NOW | RTLD_LOCAL);
    if (!host.gl_lib) fatal(dlerror());
#define EGL_LOAD(member, name) do { \
        void *address = dlsym(host.egl_lib, name); \
        _Static_assert(sizeof(host.member) == sizeof(address), "Function pointer size"); \
        memcpy(&host.member, &address, sizeof(address)); \
        if (!host.member) fatal("Missing host ANGLE function " name); \
    } while (0)
    EGL_LOAD(get_proc, "eglGetProcAddress"); EGL_LOAD(initialize, "eglInitialize");
    EGL_LOAD(bind_api, "eglBindAPI"); EGL_LOAD(choose_config, "eglChooseConfig");
    EGL_LOAD(create_context, "eglCreateContext"); EGL_LOAD(create_surface, "eglCreatePbufferSurface");
    EGL_LOAD(make_current, "eglMakeCurrent"); EGL_LOAD(destroy_surface, "eglDestroySurface");
    EGL_LOAD(destroy_context, "eglDestroyContext"); EGL_LOAD(terminate, "eglTerminate");
    EGL_LOAD(error, "eglGetError");
#undef EGL_LOAD
    platform_display_ext platform;
    __eglMustCastToProperFunctionPointerType address = host.get_proc("eglGetPlatformDisplayEXT");
    memcpy(&platform, &address, sizeof(platform));
    if (!platform) fatal("Host ANGLE explicit platform entry is unavailable");
    const EGLint attributes[] = {EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_METAL_ANGLE, EGL_NONE};
    host.display = platform(EGL_PLATFORM_ANGLE_ANGLE, NULL, attributes);
    EGLint major = 0, minor = 0;
    if (host.display == EGL_NO_DISPLAY || !host.initialize(host.display, &major, &minor))
        fatal("Host ANGLE Metal initialization failed");
    if (!host.bind_api(EGL_OPENGL_ES_API)) fatal("Host GLES API unavailable");
    const EGLint config_attributes[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE};
    EGLConfig config;
    EGLint count = 0;
    if (!host.choose_config(host.display, config_attributes, &config, 1, &count) || count != 1)
        fatal("Host ANGLE pbuffer config unavailable");
    const EGLint context_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    host.context = host.create_context(host.display, config, EGL_NO_CONTEXT, context_attributes);
    const EGLint surface_attributes[] = {EGL_WIDTH, PREVIEW_WIDTH, EGL_HEIGHT, PREVIEW_HEIGHT, EGL_NONE};
    host.surface = host.create_surface(host.display, config, surface_attributes);
    if (host.context == EGL_NO_CONTEXT || host.surface == EGL_NO_SURFACE ||
            !host.make_current(host.display, host.surface, host.surface, host.context))
        fatal("Host ANGLE context/pbuffer creation failed");
#define GL_LOAD(member, name) do { \
        void *function = resolve_gl(name, &host); \
        memcpy(&host.member, &function, sizeof(function)); \
        if (!host.member) fatal("Missing host GLES function " name); \
    } while (0)
    GL_LOAD(read_pixels, "glReadPixels"); GL_LOAD(gl_error, "glGetError"); GL_LOAD(gl_string, "glGetString");
#undef GL_LOAD
    printf("Host ANGLE: %s; EGL%d.%d; GL%s; renderer%s\n", directory, major, minor,
        host.gl_string(GL_VERSION), host.gl_string(GL_RENDERER));
}

static bool basename_allowed(const char *name) {
    size_t length = strlen(name);
    if (!length || length > 127 || strstr(name, "..") || !strcmp(name, ".")) return false;
    for (size_t i = 0; i < length; i++)
        if (!((name[i] >= 'a' && name[i] <= 'z') || (name[i] >= 'A' && name[i] <= 'Z') ||
              (name[i] >= '0' && name[i] <= '9') || name[i] == '_' || name[i] == '-' || name[i] == '.'))
            return false;
    return true;
}

static int open_asset(int directory, const char *name, size_t exact, bool scene) {
    if (!basename_allowed(name)) fatal("Asset/scene name must be a bounded ASCII basename without traversal");
    int fd = openat(directory, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
            (scene ? st.st_size > 256 * 1024 : (uint64_t)st.st_size != exact))
        fatal("Asset is missing, not regular, or has an invalid size");
    return fd;
}

static void read_exact(int fd, unsigned char *data, size_t length) {
    size_t received = 0;
    while (received < length) {
        ssize_t n = read(fd, data + received, length - received);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) fatal("Incomplete raw RGBA asset");
        received += (size_t)n;
    }
    unsigned char extra;
    if (read(fd, &extra, 1) != 0) fatal("Raw RGBA asset has trailing bytes");
}

static bool tail_allowed(const char *line, int consumed) {
    if (consumed <= 0) return false;
    for (const char *p = line + consumed; *p; p++) {
        if (*p == '#') return true;
        if (!isspace((unsigned char)*p)) return false;
    }
    return true;
}

struct scene {
    ag_home_texture textures[AG_HOME_MAX_TEXTURES];
    ag_home_quad quads[AG_HOME_MAX_QUADS];
    size_t texture_count, quad_count, bytes;
};

enum runtime_event_kind { EVENT_KEY, EVENT_FRAME, EVENT_CLOCK };
struct runtime_event {
    uint64_t ms;
    enum runtime_event_kind kind;
    ag_home_scene_key key;
    char frame[128];
    int hour, minute;
};
struct runtime_script { struct runtime_event events[256]; size_t count, frames; };

static uint64_t milliseconds(const char *value) {
    if(!*value || strlen(value)>5)fatal("Runtime time must be decimal milliseconds in0..60000");
    for(const char *p=value;*p;p++)if(*p<'0'||*p>'9')fatal("Invalid runtime timestamp");
    unsigned long n=strtoul(value,NULL,10);if(n>60000)fatal("Runtime duration exceeds60seconds");return n;
}
static bool clock_value(const char *value,int *hour,int *minute) {
    if(strlen(value)!=5||value[2]!=':'||value[0]<'0'||value[0]>'9'||value[1]<'0'||value[1]>'9'||
        value[3]<'0'||value[3]>'9'||value[4]<'0'||value[4]>'9')return false;
    *hour=(value[0]-'0')*10+value[1]-'0';*minute=(value[3]-'0')*10+value[4]-'0';return *hour<24&&*minute<60;
}
static void read_catalog(struct scene *scene,ag_home_catalog *catalog,const char *asset_directory,const char *name) {
    int directory=open(asset_directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC);if(directory<0)fatal("Cannot open runtime asset directory");
    int fd=open_asset(directory,name,0,true);struct stat st;if(fstat(fd,&st)||st.st_size<=0||st.st_size>AG_HOME_CATALOG_BYTES)fatal("Invalid runtime catalog size");
    char *data=malloc((size_t)st.st_size);if(!data)fatal("Catalog allocation failed");read_exact(fd,(unsigned char *)data,(size_t)st.st_size);close(fd);
    char error[512];if(!ag_home_catalog_parse(data,(size_t)st.st_size,catalog,error,sizeof(error)))fatal(error);free(data);
    scene->texture_count=catalog->texture_count;scene->bytes=catalog->texture_bytes;
    for(size_t i=0;i<scene->texture_count;i++) {
        const ag_home_catalog_texture *meta=&catalog->textures[i];ag_home_texture *t=&scene->textures[i];
        t->width=meta->width;t->height=meta->height;t->format=meta->format;
        t->bytes=(size_t)t->width*t->height*ag_home_pixel_bytes(t->format);
        unsigned char *pixels=malloc(t->bytes);if(!pixels)fatal("Runtime texture allocation failed");t->rgba=pixels;
        fd=open_asset(directory,meta->name,t->bytes,false);read_exact(fd,pixels,t->bytes);close(fd);
    }
    close(directory);
}
static void read_script(struct runtime_script *script,const char *asset_directory,const char *name,uint64_t final_ms) {
    if(!name)return;
    int directory=open(asset_directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC);if(directory<0)fatal("Cannot open script directory");
    FILE *file=fdopen(open_asset(directory,name,0,true),"r");if(!file)fatal("Cannot read runtime script");
    size_t inspected=0;int character;
    while((character=fgetc(file))!=EOF) {
        if(++inspected>65536||character>126||(character<32&&character!='\n'&&character!='\r'&&character!='\t'))fatal("Runtime script size/ASCII boundary rejected");
    }
    if(ferror(file))fatal("Runtime script read failed");rewind(file);
    char line[512];size_t lines=0;uint64_t previous=0;
    const char *keys[]={"LEFT","RIGHT","UP","DOWN","OK","BACK","HOME"};
    while(fgets(line,sizeof(line),file)) {
        if(++lines>512||(!strchr(line,'\n')&&!feof(file)))fatal("Runtime script line limit");
        char *hash=strchr(line,'#');if(hash)*hash=0;char *p=line;while(isspace((unsigned char)*p))p++;if(!*p)continue;
        char stamp[32],command[32],argument[128];int consumed=0;
        if(script->count==256||sscanf(p,"%31s %31s %n",stamp,command,&consumed)!=2)fatal("Invalid runtime event");
        struct runtime_event event={.ms=milliseconds(stamp)};
        if(event.ms<previous||event.ms>final_ms)fatal("Runtime events must be ordered and precede final frame");
        previous=event.ms;bool found=false;
        for(size_t k=0;k<sizeof(keys)/sizeof(*keys);k++)if(!strcmp(command,keys[k])) {
            if(!tail_allowed(p,consumed))fatal("Trailing key arguments");event.kind=EVENT_KEY;event.key=(ag_home_scene_key)k;found=true;break;
        }
        if(!found) {
            if(sscanf(p+consumed,"%127s %n",argument,&consumed)!=1)fatal("Runtime event requires one argument");
            // Re-tokenize for strict trailing validation, independent of sscanf offsets.
            char a[32],b[32],c[128],extra[2];if(sscanf(p,"%31s %31s %127s %1s",a,b,c,extra)!=3)fatal("Unexpected runtime event arguments");
            if(!strcmp(command,"FRAME")) {
                size_t length=strlen(argument);
                if(!basename_allowed(argument)||strncmp(argument,"frame-",6)||length<12||strcmp(argument+length-5,".rgba")||script->frames==16)fatal("Frame name/count rejected");
                for(size_t i=0;i<script->count;i++)if(script->events[i].kind==EVENT_FRAME&&!strcmp(script->events[i].frame,argument))fatal("Duplicate frame output");
                event.kind=EVENT_FRAME;strcpy(event.frame,argument);script->frames++;
            }else if(!strcmp(command,"CLOCK")) {
                event.kind=EVENT_CLOCK;if(!clock_value(argument,&event.hour,&event.minute))fatal("Invalid script clock");
            }else fatal("Unknown runtime command");
        }
        script->events[script->count++]=event;
    }
    if(ferror(file))fatal("Runtime script read failed");fclose(file);close(directory);
}

static void read_native_script(ag_home_replay_script *script,const char *assets,
        const char *name,uint64_t final_ms) {
    int directory=open(assets,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(directory<0)fatal("Cannot open native replay asset directory");
    int fd=open_asset(directory,name,0,true);struct stat st;
    if(fstat(fd,&st)||st.st_size<0||(uint64_t)st.st_size>AG_HOME_REPLAY_MAX_BYTES)
        fatal("Native replay script size rejected");
    size_t bytes=(size_t)st.st_size;char *data=malloc(bytes?bytes:1);
    if(!data)fatal("Native replay script allocation failed");
    read_exact(fd,(unsigned char *)data,bytes);close(fd);close(directory);
    char error[512];bool accepted=ag_home_replay_parse(data,bytes,final_ms,script,error,sizeof(error));
    free(data);if(!accepted)fatal(error);
}

static void read_scene(struct scene *scene, const char *asset_directory, const char *scene_name) {
    int directory = open(asset_directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0) fatal("Cannot open supplied asset directory");
    int fd = open_asset(directory, scene_name, 0, true);
    FILE *file = fdopen(fd, "r");
    if (!file) fatal("Cannot read scene");
    char line[1024];
    size_t lines = 0;
    while (fgets(line, sizeof(line), file)) {
        if (++lines > 1024 || (!strchr(line, '\n') && !feof(file))) fatal("Scene line/count limit exceeded");
        char *p = line;
        while (isspace((unsigned char)*p)) p++;
        if (!*p || *p == '#') continue;
        int consumed = 0;
        if (!strncmp(p, "texture ", 8)) {
            char name[128]; unsigned width, height;
            if (scene->texture_count == AG_HOME_MAX_TEXTURES || scene->quad_count ||
                    sscanf(p, "texture %127s %u %u %n", name, &width, &height, &consumed) != 3 ||
                    !tail_allowed(p, consumed) || !width || !height ||
                    width > AG_HOME_MAX_TEXTURE_DIMENSION || height > AG_HOME_MAX_TEXTURE_DIMENSION)
                fatal("Invalid texture declaration");
            size_t bytes = (size_t)width * height * 4;
            if (bytes > AG_HOME_MAX_TEXTURE_BYTES - scene->bytes) fatal("Scene texture budget exceeds32MiB");
            ag_home_texture *t = &scene->textures[scene->texture_count++];
            t->width = width; t->height = height; t->bytes = bytes;
            unsigned char *pixels = malloc(bytes);
            if (!pixels) fatal("Asset allocation failed");
            t->rgba = pixels;
            fd = open_asset(directory, name, bytes, false);
            read_exact(fd, pixels, bytes); close(fd);
            scene->bytes += bytes;
        } else if (!strncmp(p, "quad ", 5)) {
            if (scene->quad_count == AG_HOME_MAX_QUADS) fatal("Scene quad count exceeds64");
            ag_home_quad *q = &scene->quads[scene->quad_count++];
            if (sscanf(p, "quad %f %f %f %f %f %f %f %f %f %f %d %f %f %f %f %n",
                    &q->x, &q->y, &q->w, &q->h, &q->radius, &q->opacity,
                    &q->color[0], &q->color[1], &q->color[2], &q->color[3], &q->texture_index,
                    &q->uv[0], &q->uv[1], &q->uv[2], &q->uv[3], &consumed) != 15 || !tail_allowed(p, consumed))
                fatal("Invalid quad declaration");
        } else fatal("Unknown scene declaration");
    }
    if (ferror(file) || !scene->quad_count) fatal("Scene read failed or scene has no quads");
    fclose(file); close(directory);
}

static void check_pixel(int x, int y, const unsigned char expected[4], const char *name) {
    unsigned char actual[4] = {0};
    host.read_pixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, actual);
    for (size_t i = 0; i < 4; i++) {
        if (abs((int)actual[i] - expected[i]) > 3) {
            fprintf(stderr, "Fixture%s failed: got[%u,%u,%u,%u], expected[%u,%u,%u,%u]\n", name,
                actual[0], actual[1], actual[2], actual[3], expected[0], expected[1], expected[2], expected[3]);
            fatal("GPU pixel fixture mismatch");
        }
    }
    if (host.gl_error() != GL_NO_ERROR) fatal("GPU pixel fixture generated a GL error");
}

static void fixtures(void) {
    static const unsigned char rgba[] = {255,0,0,128, 0,255,0,255, 0,0,255,255, 255,255,255,255};
    const ag_home_texture texture = {2, 2, rgba, sizeof(rgba),AG_HOME_PIXEL_RGBA8};
    char error[1400];
    ag_home_renderer *r = ag_home_renderer_prepare(resolve_gl, &host, &texture, 1, error, sizeof(error));
    if (!r) fatal(error);
    ag_home_quad q = {0,0,1280,720,0,1,{1,1,1,1},0,{0,0,1,1}};
    if (!ag_home_renderer_draw(r, PREVIEW_WIDTH, PREVIEW_HEIGHT, &q, 1, error, sizeof(error))) fatal(error);
    const unsigned char red[] = {128,0,0,255}, green[] = {0,255,0,255};
    const unsigned char blue[] = {0,0,255,255}, white[] = {255,255,255,255};
    check_pixel(480,810,red,"top-left red/alpha"); check_pixel(1440,810,green,"top-right green");
    check_pixel(480,270,blue,"bottom-left blue"); check_pixel(1440,270,white,"bottom-right white");
    q = (ag_home_quad){100,100,200,200,80,.5f,{1,0,0,1},-1,{0,0,0,0}};
    if (!ag_home_renderer_draw(r, PREVIEW_WIDTH, PREVIEW_HEIGHT, &q, 1, error, sizeof(error))) fatal(error);
    const unsigned char black[] = {0,0,0,255};
    check_pixel(300,780,red,"solid opacity"); check_pixel(153,927,black,"rounded corner");
    q.w = -1;
    if (ag_home_renderer_draw(r, PREVIEW_WIDTH, PREVIEW_HEIGHT, &q, 1, error, sizeof(error)))
        fatal("Invalid geometry was accepted");
    ag_home_renderer_destroy(r);
    static const unsigned char atlas[]={255,0,0,255,255,0,0,255,0,255,0,255,0,255,0,255,
        255,0,0,255,255,0,0,255,0,255,0,255,0,255,0,255};
    const ag_home_texture atlas_texture={4,2,atlas,sizeof(atlas),AG_HOME_PIXEL_RGBA8};
    r=ag_home_renderer_prepare(resolve_gl,&host,&atlas_texture,1,error,sizeof(error));if(!r)fatal(error);
    q=(ag_home_quad){100,100,200,200,0,1,{1,1,1,1},0,{0,0,.5f,1}};
    if(!ag_home_renderer_draw(r,PREVIEW_WIDTH,PREVIEW_HEIGHT,&q,1,error,sizeof(error)))fatal(error);
    const unsigned char atlas_red[]={255,0,0,255},atlas_green[]={0,255,0,255},atlas_mid[]={128,128,0,255};
    check_pixel(448,780,atlas_red,"red atlas right edge");
    q.uv[0]=.5f;if(!ag_home_renderer_draw(r,PREVIEW_WIDTH,PREVIEW_HEIGHT,&q,1,error,sizeof(error)))fatal(error);
    check_pixel(151,780,atlas_green,"green atlas left edge");
    q.uv[2]=0;if(!ag_home_renderer_draw(r,PREVIEW_WIDTH,PREVIEW_HEIGHT,&q,1,error,sizeof(error)))fatal(error);
    check_pixel(300,780,atlas_mid,"zero-width UV midpoint");
    q.uv[0]=.25f;q.uv[2]=.125f;if(!ag_home_renderer_draw(r,PREVIEW_WIDTH,PREVIEW_HEIGHT,&q,1,error,sizeof(error)))fatal(error);
    check_pixel(300,780,atlas_red,"sub-texel UV midpoint");ag_home_renderer_destroy(r);
    puts("GPU fixtures passed: orientation, alpha/opacity, rounded clipping, invalid-frame rejection, atlas subrect isolation.");
}

static void write_all(int fd, const unsigned char *data, size_t bytes) {
    size_t written = 0;
    while (written < bytes) {
        ssize_t n = write(fd, data + written, bytes - written);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) fatal("Preview write failed");
        written += (size_t)n;
    }
}

static void render_frame(ag_home_renderer *renderer,const ag_home_quad *quads,size_t count,const char *output,unsigned char *pixels) {
    char error[1400];if(!ag_home_renderer_draw(renderer,PREVIEW_WIDTH,PREVIEW_HEIGHT,quads,count,error,sizeof(error)))fatal(error);
    host.read_pixels(0,0,PREVIEW_WIDTH,PREVIEW_HEIGHT,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    if(host.gl_error()!=GL_NO_ERROR)fatal("Preview readback failed");
    int fd=open(output,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);if(fd<0)fatal("Cannot open preview output");
    size_t stride=PREVIEW_WIDTH*4;
    for(size_t row=0;row<PREVIEW_HEIGHT;row++)write_all(fd,pixels+(PREVIEW_HEIGHT-1-row)*stride,stride);
    if(close(fd))fatal("Preview close failed");
}
static void runtime_clock(bool override,int fixed_hour,int fixed_minute,int *hour,int *minute) {
    if(override){*hour=fixed_hour;*minute=fixed_minute;return;}
    time_t clock=time(NULL);struct tm local;if(clock==(time_t)-1||!localtime_r(&clock,&local))fatal("Local clock unavailable");*hour=local.tm_hour;*minute=local.tm_min;
}
static void run_runtime(ag_home_renderer *renderer,struct scene *scene,const ag_home_catalog *catalog,
        const struct runtime_script *script,const char *assets,const char *output,uint64_t final_ms,const char *clock) {
    ag_home_scene state;if(!ag_home_scene_init(&state,catalog->assets.revision,0))fatal("Scene initialization failed");
    bool override=clock&&strcmp(clock,"live");int hour=0,minute=0;
    if(override&&!clock_value(clock,&hour,&minute))fatal("Clock must be live orHH:MM");
    size_t bytes=(size_t)PREVIEW_WIDTH*PREVIEW_HEIGHT*4;unsigned char *pixels=malloc(bytes);if(!pixels)fatal("Readback allocation failed");
    size_t rendered=0;
    for(size_t i=0;i<script->count;i++) {
        const struct runtime_event *event=&script->events[i];
        if(event->kind==EVENT_KEY) {
            ag_home_scene_intent intent;if(!ag_home_scene_input(&state,event->key,event->ms,&intent))fatal("Scene key rejected");
            printf("Runtime key at%llums: area%d index%u intent%d/%u (observation only; no action executed).\n",(unsigned long long)event->ms,state.area,state.index,intent.kind,intent.index);
        }else if(event->kind==EVENT_CLOCK){hour=event->hour;minute=event->minute;override=true;}
        else {
            for(size_t t=0;t<catalog->texture_count;t++)if(!strcmp(catalog->textures[t].name,event->frame))fatal("Frame output collides with asset");
            int h,m;runtime_clock(override,hour,minute,&h,&m);
            if(!ag_home_scene_build(&state,&catalog->assets,h,m,event->ms,scene->quads,AG_HOME_MAX_QUADS,&scene->quad_count))fatal("Runtime frame rejected");
            char path[PATH_MAX];int n=snprintf(path,sizeof(path),"%s/%s",assets,event->frame);if(n<0||(size_t)n>=sizeof(path))fatal("Frame path too long");
            render_frame(renderer,scene->quads,scene->quad_count,path,pixels);rendered++;
            float scroll,frost;if(!ag_home_scene_sample(&state,event->ms,&scroll,&frost))fatal("Runtime sample rejected");
            printf("Runtime frame at%llums: scroll%.3f frost%.3f quads%zu output%s\n",(unsigned long long)event->ms,scroll,frost,scene->quad_count,event->frame);
        }
    }
    int h,m;runtime_clock(override,hour,minute,&h,&m);
    if(!ag_home_scene_build(&state,&catalog->assets,h,m,final_ms,scene->quads,AG_HOME_MAX_QUADS,&scene->quad_count))fatal("Final runtime frame rejected");
    render_frame(renderer,scene->quads,scene->quad_count,output,pixels);free(pixels);
    printf("Runtime complete: revision%llu, %zu prepared textures/%zu bytes, %zu frames with one renderer/context; clock%02d:%02d.\n",(unsigned long long)catalog->assets.revision,scene->texture_count,scene->bytes,rendered+1,h,m);
}

struct native_runtime {
    ag_home_scene scene;
    ag_home_input input;
    int hour,minute;
    size_t rendered,skipped,activations,holds;
    size_t dock_commits,preference_save_attempts;
    bool dock_editor;
    ag_home_preferences preferences;
    const char *preference_state;
};
struct native_result {
    const char *status;
    ag_home_input_effect effect;
    bool frame;
    size_t quads;
    float scroll,frost;
};
static const char *input_status(ag_home_input_status status) {
    switch(status) {
    case AG_HOME_INPUT_UPDATED:return "updated";
    case AG_HOME_INPUT_IGNORED:return "ignored";
    case AG_HOME_INPUT_INACTIVE:return "inactive";
    default:fatal("Native replay input/state rejected");
    }
}
static const char *intent_name(ag_home_intent_kind kind) {
    switch(kind) {
    case AG_HOME_INTENT_NONE:return "none";
    case AG_HOME_INTENT_FAVORITE:return "favorite";
    case AG_HOME_INTENT_APP:return "app";
    case AG_HOME_INTENT_SETTINGS:return "settings";
    case AG_HOME_INTENT_WALLPAPERS:return "wallpapers";
    case AG_HOME_INTENT_SOURCES:return "sources";
    case AG_HOME_INTENT_DOCK_ORDER:return "dock-order";
    default:fatal("Invalid replay intent");
    }
}
static const char *event_name(ag_home_replay_event_kind kind) {
    switch(kind) {
    case AG_HOME_REPLAY_SCOPE:return "scope";
    case AG_HOME_REPLAY_NATIVE:return "native";
    case AG_HOME_REPLAY_TICK:return "tick";
    case AG_HOME_REPLAY_FRAME:return "frame";
    case AG_HOME_REPLAY_CLOCK:return "clock";
    default:fatal("Invalid replay event");
    }
}
static const char *area_name(ag_home_area area) {
    switch(area) {
    case AG_HOME_AREA_TOP:return "top";
    case AG_HOME_AREA_DOCK:return "dock";
    case AG_HOME_AREA_GRID:return "grid";
    default:fatal("Invalid replay area");
    }
}
static void native_init(struct native_runtime *runtime,const ag_home_catalog *catalog,
        const char *clock,bool dock_editor,const ag_home_preferences *preferences,
        const char *preference_state) {
    memset(runtime,0,sizeof(*runtime));
    if(!clock||!clock_value(clock,&runtime->hour,&runtime->minute))
        fatal("Native replay requires a fixed --clock HH:MM");
    if(!ag_home_scene_init(&runtime->scene,catalog->assets.revision,0)||
       !ag_home_input_init(&runtime->input,0))fatal("Native replay initialization rejected");
    if(!ag_home_preferences_valid(preferences)||
       !ag_home_scene_set_order(&runtime->scene,preferences->favorite_order,0))
        fatal("Native replay preferences rejected");
    runtime->preferences=*preferences;runtime->dock_editor=dock_editor;
    runtime->preference_state=preference_state;
}
static void put_word(uint8_t *out,uint32_t value) {
    for(unsigned i=0;i<4;i++)out[i]=(uint8_t)(value>>(8*i));
}
static uint32_t get_word(const uint8_t *in) {
    return (uint32_t)in[0]|(uint32_t)in[1]<<8|(uint32_t)in[2]<<16|(uint32_t)in[3]<<24;
}
static ag_home_input_status native_fields(struct native_runtime *runtime,
        const ag_home_replay_event *event,ag_home_input_effect *effect) {
    /* Build a MOCK decoded view, copy it, then discard the borrowed storage.
     * Its name/metadata are fixture data, never sender/focus authentication. */
    const char name[]="arcglass.offline.replay";
    uint8_t raw[AG_CSP_KEY_BYTES]={0};uint32_t transport[7]={0};
    put_word(raw+4,event->type);put_word(raw+0xc,event->flags);
    put_word(raw+0x18,UINT32_MAX);put_word(raw+0x20,event->symbol);
    ag_csp_register_name own;ag_csp_owned_key copied;
    if(!ag_csp_register_name_copy(&own,name,sizeof(name)-1))fatal("Mock name copy rejected");
    ag_csp_key_view view={.metadata={0,0x1ccd7774,0x28671258,1},
        .transport_words=transport,.transport_word_count=7,
        .name_bytes=name,.name_length=sizeof(name)-1,.key_bytes=raw,.key_length=sizeof(raw)};
    if(!ag_csp_key_copy(&copied,&own,&view))fatal("Mock key copy rejected");
    memset(raw,0,sizeof(raw));memset(transport,0,sizeof(transport));
    return ag_home_input_native(&runtime->input,&runtime->scene,event->epoch,
        get_word(copied.key.bytes+0x20),get_word(copied.key.bytes+4),
        get_word(copied.key.bytes+0xc),event->ms,effect);
}
/* This single pure transition path is shared by preflight and GPU replay.
 * Visible FRAMEs are scheduler ticks; hidden FRAMEs do no build/draw/readback.
 * Mock scope rejection is an observed no-op, so stale deactivations are testable.
 */
static struct native_result native_step(struct native_runtime *runtime,
        const ag_home_catalog *catalog,const ag_home_replay_event *event,
        ag_home_quad quads[AG_HOME_MAX_QUADS]) {
    struct native_result result={0};
    switch(event->kind) {
    case AG_HOME_REPLAY_SCOPE:
        result.status=ag_home_input_scope(&runtime->input,event->epoch,event->active,event->ms)?"accepted":"rejected";
        if(runtime->dock_editor&&!strcmp(result.status,"accepted")&&
           !ag_home_scene_reorder_cancel(&runtime->scene,event->ms))
            fatal("Native dock scope cancellation rejected");
        break;
    case AG_HOME_REPLAY_NATIVE:
        result.status=input_status(native_fields(runtime,event,&result.effect));break;
    case AG_HOME_REPLAY_TICK:
        result.status=input_status(ag_home_input_tick(&runtime->input,&runtime->scene,
            event->epoch,event->ms,&result.effect));break;
    case AG_HOME_REPLAY_CLOCK:
        runtime->hour=event->hour;runtime->minute=event->minute;result.status="clock";break;
    case AG_HOME_REPLAY_FRAME:
        if(!runtime->input.active) {result.status="inactive";runtime->skipped++;break;}
        (void)input_status(ag_home_input_tick(&runtime->input,&runtime->scene,
            runtime->input.epoch,event->ms,&result.effect));
        result.frame=true;result.status="frame";break;
    default:fatal("Native replay event kind rejected");
    }
    if(runtime->dock_editor&&result.effect.hold_favorite&&
       !ag_home_scene_reorder_begin(&runtime->scene,event->ms))
        fatal("Native dock hold could not begin editing");
    if(result.effect.activation.kind==AG_HOME_INTENT_DOCK_ORDER) {
        /* Capture the committed snapshot now; a later draft must never become
         * the payload of this save request. Preserve the saved wallpaper ID. */
        memcpy(runtime->preferences.favorite_order,runtime->scene.favorite_order,AG_HOME_FAVORITES);
        runtime->dock_commits++;
    }else if(result.effect.activation.kind!=AG_HOME_INTENT_NONE)runtime->activations++;
    if(result.effect.hold_favorite)runtime->holds++;
    if(result.frame) {
        if(!ag_home_scene_build(&runtime->scene,&catalog->assets,runtime->hour,runtime->minute,
            event->ms,quads,AG_HOME_MAX_QUADS,&result.quads)||
           !ag_home_scene_sample(&runtime->scene,event->ms,&result.scroll,&result.frost))
            fatal("Native replay frame/state rejected");
        runtime->rendered++;
    }
    return result;
}
static ag_home_replay_event final_native_frame(uint64_t final_ms) {
    ag_home_replay_event event={.kind=AG_HOME_REPLAY_FRAME,.ms=final_ms};
    strcpy(event.frame,"final.rgba");return event;
}
static void native_preflight(const ag_home_catalog *catalog,const ag_home_replay_script *script,
        uint64_t final_ms,const char *clock,bool dock_editor,
        const ag_home_preferences *preferences,const char *preference_state) {
    struct native_runtime runtime;native_init(&runtime,catalog,clock,dock_editor,preferences,preference_state);
    ag_home_quad quads[AG_HOME_MAX_QUADS];
    for(size_t i=0;i<script->count;i++)(void)native_step(&runtime,catalog,&script->events[i],quads);
    if(!runtime.input.active)fatal("Native replay must end in an active MOCK_SCOPE");
    ag_home_replay_event final=final_native_frame(final_ms);
    (void)native_step(&runtime,catalog,&final,quads);
}
static void native_capture(ag_home_renderer *renderer,int directory,const char *name,
        const ag_home_quad *quads,size_t count,unsigned char *pixels) {
    char error[1400];
    if(!ag_home_renderer_draw(renderer,PREVIEW_WIDTH,PREVIEW_HEIGHT,quads,count,error,sizeof(error)))fatal(error);
    host.read_pixels(0,0,PREVIEW_WIDTH,PREVIEW_HEIGHT,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    if(host.gl_error()!=GL_NO_ERROR)fatal("Native replay readback failed");
    int fd=openat(directory,name,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0)fatal("Cannot create exclusive native replay frame");
    size_t stride=PREVIEW_WIDTH*4;
    for(size_t row=0;row<PREVIEW_HEIGHT;row++)write_all(fd,pixels+(PREVIEW_HEIGHT-1-row)*stride,stride);
    if(close(fd))fatal("Native replay frame close failed");
}
static void native_record(FILE *file,const struct native_runtime *runtime,
        const ag_home_replay_event *event,const struct native_result *result) {
    if(fprintf(file,"{\"replay\":\"native-offline-v1\",\"kind\":\"%s\",\"atMs\":%llu,"
        "\"eventEpoch\":\"%llu\",\"scopeEpoch\":\"%llu\",\"active\":%s,\"status\":\"%s\","
        "\"area\":\"%s\",\"index\":%u,\"activation\":\"%s\",\"activationIndex\":%u,"
        "\"holdFavorite\":%s,\"favoriteIndex\":%u,\"frameRendered\":%s,\"hour\":%d,\"minute\":%d",
        event_name(event->kind),(unsigned long long)event->ms,(unsigned long long)event->epoch,
        (unsigned long long)runtime->input.epoch,runtime->input.active?"true":"false",result->status,
        area_name(runtime->scene.area),runtime->scene.index,intent_name(result->effect.activation.kind),
        result->effect.activation.index,result->effect.hold_favorite?"true":"false",
        result->effect.favorite_index,result->frame?"true":"false",runtime->hour,runtime->minute)<0)fatal("Replay transcript write failed");
    if(fprintf(file,",\"favoriteOrder\":[%u,%u,%u,%u,%u,%u],\"reordering\":%s,"
        "\"dockRevision\":\"%llu\",\"dockCommits\":%zu,\"preferenceSaveAttempts\":%zu,\"preferenceState\":\"%s\",\"savedWallpaperId\":\"%s\"",
        runtime->scene.favorite_order[0],runtime->scene.favorite_order[1],runtime->scene.favorite_order[2],
        runtime->scene.favorite_order[3],runtime->scene.favorite_order[4],runtime->scene.favorite_order[5],
        runtime->scene.reordering?"true":"false",(unsigned long long)runtime->scene.dock_revision,
        runtime->dock_commits,runtime->preference_save_attempts,runtime->preference_state,runtime->preferences.wallpaper_id)<0)
        fatal("Replay dock transcript write failed");
    if(event->kind==AG_HOME_REPLAY_NATIVE && fprintf(file,
        ",\"symbol\":%u,\"type\":%u,\"flags\":%u,\"correlation\":4294967295",
        event->symbol,event->type,event->flags)<0)fatal("Replay key transcript failed");
    if(event->kind==AG_HOME_REPLAY_SCOPE && fprintf(file,",\"requestedActive\":%s",
        event->active?"true":"false")<0)fatal("Replay scope transcript failed");
    if(event->kind==AG_HOME_REPLAY_FRAME && fprintf(file,
        ",\"output\":\"%s\",\"scroll\":%.6f,\"frost\":%.6f,\"quadCount\":%zu",
        event->frame,result->scroll,result->frost,result->quads)<0)fatal("Replay frame transcript failed");
    if(fputs("}\n",file)==EOF)fatal("Replay transcript completion failed");
}
static void run_native_replay(ag_home_renderer *renderer,const ag_home_catalog *catalog,
        const ag_home_replay_script *script,const char *replay_dir,uint64_t final_ms,
        const char *clock,bool dock_editor,const ag_home_preferences *preferences,
        int preference_directory,const char *preference_state) {
    /* Never touch existing files or use the asset directory as an output root.
     * An exclusively created directory and openat(O_EXCL) also reject aliases. */
    if(mkdir(replay_dir,0700))fatal("Native replay requires a NEW output directory");
    int directory=open(replay_dir,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(directory<0)fatal("Cannot open native replay output directory");
    int trace_fd=openat(directory,"transcript.jsonl",O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(trace_fd<0)fatal("Cannot create replay transcript");
    FILE *trace=fdopen(trace_fd,"w");if(!trace)fatal("Cannot open replay transcript stream");
    struct native_runtime runtime;native_init(&runtime,catalog,clock,dock_editor,preferences,preference_state);
    if(fprintf(trace,"{\"replay\":\"native-offline-v1\",\"kind\":\"begin\",\"mocked\":true,"
        "\"catalogRevision\":\"%llu\",\"textures\":%zu,\"textureBytes\":%zu,\"hour\":%d,\"minute\":%d,"
        "\"dockEditor\":%s,\"favoriteOrder\":[%u,%u,%u,%u,%u,%u],\"savedWallpaperId\":\"%s\",\"preferenceState\":\"%s\"}\n",
        (unsigned long long)catalog->assets.revision,catalog->texture_count,catalog->texture_bytes,runtime.hour,runtime.minute,
        dock_editor?"true":"false",preferences->favorite_order[0],preferences->favorite_order[1],preferences->favorite_order[2],
        preferences->favorite_order[3],preferences->favorite_order[4],preferences->favorite_order[5],
        preferences->wallpaper_id,preference_state)<0)
        fatal("Replay header write failed");
    struct preparation_counts initial=preparation;
    if(initial.texture_uploads!=catalog->texture_count || initial.texture_bytes!=catalog->texture_bytes ||
       initial.shader_compiles!=2 || initial.program_links!=1 || initial.buffer_uploads!=1)
        fatal("Native replay graphics preparation count rejected");
    size_t bytes=(size_t)PREVIEW_WIDTH*PREVIEW_HEIGHT*4;
    unsigned char *pixels=malloc(bytes);if(!pixels)fatal("Native replay readback allocation failed");
    ag_home_quad quads[AG_HOME_MAX_QUADS];
    for(size_t i=0;i<=script->count;i++) {
        ag_home_replay_event final=final_native_frame(final_ms);
        const ag_home_replay_event *event=i<script->count?&script->events[i]:&final;
        struct native_result result=native_step(&runtime,catalog,event,quads);
        if(result.effect.activation.kind==AG_HOME_INTENT_DOCK_ORDER) {
            if(preference_directory<0)runtime.preference_state="memory-only";
            else {
                char error[512];
                runtime.preference_save_attempts++;
                ag_home_preferences_save_status saved=ag_home_preferences_save(preference_directory,
                    &runtime.preferences,error,sizeof(error));
                runtime.preference_state=saved==AG_HOME_PREFERENCES_SAVED?"saved":
                    saved==AG_HOME_PREFERENCES_PUBLISHED_UNSYNCED?"published-unsynced":"unsaved";
                if(saved!=AG_HOME_PREFERENCES_SAVED)fprintf(stderr,"Native dock preferences: %s\n",error);
            }
        }
        if(result.frame)native_capture(renderer,directory,event->frame,quads,result.quads,pixels);
        check_warm_counts(&initial);native_record(trace,&runtime,event,&result);
    }
    free(pixels);
    if(fprintf(trace,"{\"replay\":\"native-offline-v1\",\"kind\":\"complete\",\"mocked\":true,"
        "\"contextGeneration\":1,\"rendererGeneration\":1,\"renderedFrames\":%zu,\"skippedFrames\":%zu,"
        "\"activations\":%zu,\"holds\":%zu,\"textureUploads\":%llu,\"shaderCompiles\":%llu,"
        "\"programLinks\":%llu,\"bufferUploads\":%llu,\"textureBytesUploaded\":%llu,"
        "\"warmResourceChanges\":0,\"physicalPresentationMeasured\":false,\"dockCommits\":%zu,\"preferenceSaveAttempts\":%zu,\"preferenceState\":\"%s\"}\n",
        runtime.rendered,runtime.skipped,runtime.activations,runtime.holds,
        (unsigned long long)preparation.texture_uploads,(unsigned long long)preparation.shader_compiles,
        (unsigned long long)preparation.program_links,(unsigned long long)preparation.buffer_uploads,
        (unsigned long long)preparation.texture_bytes,runtime.dock_commits,runtime.preference_save_attempts,runtime.preference_state)<0)fatal("Replay footer write failed");
    if(fclose(trace)||close(directory))fatal("Native replay output close failed");
    printf("Native OFFLINE replay complete: %zu rendered/%zu hidden frames, %zu activation intents, %zu holds; one retained renderer/context, no warm uploads. Output: %s\n",
        runtime.rendered,runtime.skipped,runtime.activations,runtime.holds,replay_dir);
}

static void check_preference_output_namespace(int preferences,const char *output) {
    if(preferences<0)return;
    char parent[PATH_MAX];int n=snprintf(parent,sizeof(parent),"%s",output);
    if(n<0||(size_t)n>=sizeof(parent))fatal("Replay output path too long");
    while(n>1&&parent[n-1]=='/')parent[--n]=0;
    char *last=strrchr(parent,'/');const char *name=last?last+1:parent;
    const char *reserved[]={"preferences.txt","preferences.lock","preferences.pending"};
    bool collision=false;
    for(size_t i=0;i<3;i++) {
        const char *a=name,*b=reserved[i];
        while(*a&&*b&&tolower((unsigned char)*a)==*b){a++;b++;}
        if(!*a&&!*b)collision=true;
    }
    if(!collision)return;
    const char *directory=".";
    if(last) {if(last==parent)directory="/";else {*last=0;directory=parent;}}
    int fd=open(directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NONBLOCK);
    struct stat source,target;
    if(fd<0||fstat(fd,&target)||fstat(preferences,&source))fatal("Cannot check preferences output namespace");
    close(fd);
    if(source.st_dev==target.st_dev&&source.st_ino==target.st_ino)
        fatal("Replay output collides with the preferences namespace");
}

#include "preview-native-wallpapers.h"

int main(int argc, char **argv) {
    const char *angle = NULL, *assets = NULL, *scene_name = "scene.txt", *output = NULL;
    const char *catalog_name=NULL,*script_name=NULL,*clock=NULL;uint64_t final_ms=1000;bool at_set=false,scene_set=false;
    const char *native_script=NULL,*replay_dir=NULL;
    const char *preferences_dir=NULL,*wallpapers_dir=NULL,*script_directory=NULL;bool dock_editor=false;
    bool self_test = false,validate_native=false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--self-test")) { self_test = true; continue; }
        if (!strcmp(argv[i], "--validate-native-script")) {validate_native=true;continue;}
        if (!strcmp(argv[i], "--dock-editor")) {dock_editor=true;continue;}
        if (i + 1 >= argc) fatal("Option requires a value");
        const char *value = argv[++i];
        if (!strcmp(argv[i-1], "--angle-dir")) angle = value;
        else if (!strcmp(argv[i-1], "--assets")) assets = value;
        else if (!strcmp(argv[i-1], "--scene")) {scene_name = value;scene_set=true;}
        else if (!strcmp(argv[i-1], "--output")) output = value;
        else if (!strcmp(argv[i-1], "--catalog")) catalog_name=value;
        else if (!strcmp(argv[i-1], "--script")) script_name=value;
        else if (!strcmp(argv[i-1], "--native-script")) native_script=value;
        else if (!strcmp(argv[i-1], "--replay-dir")) replay_dir=value;
        else if (!strcmp(argv[i-1], "--preferences-dir")) preferences_dir=value;
        else if (!strcmp(argv[i-1], "--wallpapers-dir")) wallpapers_dir=value;
        else if (!strcmp(argv[i-1], "--script-dir")) script_directory=value;
        else if (!strcmp(argv[i-1], "--clock")) clock=value;
        else if (!strcmp(argv[i-1], "--at-ms")) {final_ms=milliseconds(value);at_set=true;}
        else fatal("Unknown preview option");
    }
    if(native_script) {
        if(!assets||!catalog_name||script_name||scene_set||output||
           !clock||!strcmp(clock,"live")||(!validate_native&&(!angle||!replay_dir))||
           (validate_native&&(replay_dir||self_test)))
            fatal("Native replay requires assets/catalog, fixed clock, exclusive --native-script, and --replay-dir (or --validate-native-script)");
        if(preferences_dir&&!dock_editor&&!wallpapers_dir)fatal("Preferences directory requires --dock-editor or --wallpapers-dir");
    }else if(replay_dir||validate_native||dock_editor||preferences_dir||wallpapers_dir||script_directory)fatal("Native replay option requires --native-script");
    else if (!angle || (!self_test && (!assets || !output)) || ((assets == NULL) != (output == NULL)))
        fatal("Usage: preview-native-home --angle-dir <installed Mac ANGLE directory> [--self-test] [--assets <dir> --scene scene.txt --output <raw-RGBA-path>]");
    struct scene scene = {0};
    ag_home_catalog catalog={0};struct runtime_script script={0};ag_home_replay_script replay={0};
    ag_home_wallpaper_catalog choices={0};char wallpaper_root[PATH_MAX]={0};unsigned initial_wallpaper=0;
    ag_home_preferences preferences;if(!ag_home_preferences_defaults(&preferences))fatal("Preferences defaults rejected");
    int preference_directory=-1;const char *preference_state="memory-only";
    if(preferences_dir) {
        preference_directory=open(preferences_dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if(preference_directory<0)fatal("Cannot open private preferences directory");
        char error[512];ag_home_preferences_load_status loaded=ag_home_preferences_load(preference_directory,
            &preferences,error,sizeof(error));
        if(loaded==AG_HOME_PREFERENCES_LOAD_ERROR)fatal(error);
        preference_state=loaded==AG_HOME_PREFERENCES_LOADED?"loaded":"defaulted";
    }
    if((catalog_name&&scene_set)||(!catalog_name&&(script_name||clock||at_set)))fatal("Catalog runtime options cannot mix with static scene mode");
    if(catalog_name&&!assets)fatal("Runtime catalog requires assets/output");
    if(clock&&strcmp(clock,"live")){int h,m;if(!clock_value(clock,&h,&m))fatal("Invalid preview clock");}
    if(wallpapers_dir) {
        if(strcmp(catalog_name,"catalog.txt")||!realpath(wallpapers_dir,wallpaper_root))
            fatal("Wallpaper pack requires a local root and fixed catalog.txt");
        read_wallpaper_catalog(wallpaper_root,&choices);
        initial_wallpaper=load_wallpaper_initial(&scene,&catalog,&choices,wallpaper_root,preferences.wallpaper_id);
    }
    if(assets){if(catalog_name){
        if(!wallpapers_dir)read_catalog(&scene,&catalog,assets,catalog_name);
        if(native_script) {
            read_native_script(&replay,script_directory?script_directory:assets,native_script,final_ms);
            if(wallpapers_dir)run_wallpaper_replay(NULL,&catalog,&choices,wallpaper_root,initial_wallpaper,
                &replay,NULL,final_ms,clock,dock_editor,&preferences,preference_directory,preference_state,true);
            else native_preflight(&catalog,&replay,final_ms,clock,dock_editor,&preferences,preference_state);
        }else read_script(&script,assets,script_name,final_ms);
    }else read_scene(&scene,assets,scene_name);}
    if(validate_native) {
        for(size_t i=0;i<scene.texture_count;i++)free((void *)scene.textures[i].rgba);
        if(preference_directory>=0)close(preference_directory);
        printf("Native OFFLINE replay preflight passed: %zu events, %zu frame requests; no GPU or TV access.\n",replay.count,replay.frames);
        return 0;
    }
    if(native_script) {
        check_preference_output_namespace(preference_directory,replay_dir);
        struct stat existing;
        if(!lstat(replay_dir,&existing)||errno!=ENOENT)
            fatal("Native replay requires a NEW output directory");
    }
    open_host(angle);
    fixtures();
    if (!assets) return 0;
    char error[1400];
    ag_home_renderer *r = ag_home_renderer_prepare(native_script?resolve_measured_gl:resolve_gl, &host, scene.textures,
        scene.texture_count, error, sizeof(error));
    if (!r) fatal(error);
    for (size_t i = 0; i < scene.texture_count; i++) { free((void *)scene.textures[i].rgba); scene.textures[i].rgba = NULL; }
    if(wallpapers_dir) {
        run_wallpaper_replay(r,&catalog,&choices,wallpaper_root,initial_wallpaper,&replay,replay_dir,final_ms,
            clock,dock_editor,&preferences,preference_directory,preference_state,false);
        ag_home_renderer_destroy(r);if(preference_directory>=0)close(preference_directory);return 0;
    }
    if(native_script){run_native_replay(r,&catalog,&replay,replay_dir,final_ms,clock,dock_editor,&preferences,
        preference_directory,preference_state);ag_home_renderer_destroy(r);if(preference_directory>=0)close(preference_directory);return 0;}
    if(catalog_name){run_runtime(r,&scene,&catalog,&script,assets,output,final_ms,clock);ag_home_renderer_destroy(r);return 0;}
    if (!ag_home_renderer_draw(r, PREVIEW_WIDTH, PREVIEW_HEIGHT, scene.quads,
            scene.quad_count, error, sizeof(error))) fatal(error);
    size_t stride = PREVIEW_WIDTH * 4, bytes = stride * PREVIEW_HEIGHT;
    unsigned char *pixels = malloc(bytes);
    if (!pixels) fatal("Preview readback allocation failed");
    host.read_pixels(0, 0, PREVIEW_WIDTH, PREVIEW_HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    if (host.gl_error() != GL_NO_ERROR) fatal("Preview readback failed");
    int fd = open(output, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) fatal("Cannot open preview output");
    /* GL readback starts at bottom; exported raw RGBA starts at the top. */
    for (size_t row = 0; row < PREVIEW_HEIGHT; row++)
        write_all(fd, pixels + (PREVIEW_HEIGHT - 1 - row) * stride, stride);
    if (close(fd)) fatal("Preview output close failed");
    free(pixels);
    ag_home_renderer_destroy(r);
    printf("Preview rendered: %ux%u, %zu textures, %zu quads, %zu texture bytes; output%s (top-row-first RGBA).\n",
        PREVIEW_WIDTH, PREVIEW_HEIGHT, scene.texture_count, scene.quad_count, scene.bytes, output);
    return 0;
}
