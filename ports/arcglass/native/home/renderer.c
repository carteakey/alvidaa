#define GL_GLES_PROTOTYPES 0
#include <GLES2/gl2.h>
#include "renderer.h"
#include "native-home-shaders.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AG_GL_FUNCTIONS(X) \
 X(PFNGLGETERRORPROC, GetError) \
 X(PFNGLGETINTEGERVPROC, GetIntegerv) \
 X(PFNGLCREATESHADERPROC, CreateShader) \
 X(PFNGLSHADERSOURCEPROC, ShaderSource) \
 X(PFNGLCOMPILESHADERPROC, CompileShader) \
 X(PFNGLGETSHADERIVPROC, GetShaderiv) \
 X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog) \
 X(PFNGLDELETESHADERPROC, DeleteShader) \
 X(PFNGLCREATEPROGRAMPROC, CreateProgram) \
 X(PFNGLATTACHSHADERPROC, AttachShader) \
 X(PFNGLBINDATTRIBLOCATIONPROC, BindAttribLocation) \
 X(PFNGLLINKPROGRAMPROC, LinkProgram) \
 X(PFNGLGETPROGRAMIVPROC, GetProgramiv) \
 X(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog) \
 X(PFNGLDELETEPROGRAMPROC, DeleteProgram) \
 X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) \
 X(PFNGLGENBUFFERSPROC, GenBuffers) \
 X(PFNGLBINDBUFFERPROC, BindBuffer) \
 X(PFNGLBUFFERDATAPROC, BufferData) \
 X(PFNGLDELETEBUFFERSPROC, DeleteBuffers) \
 X(PFNGLGENTEXTURESPROC, GenTextures) \
 X(PFNGLBINDTEXTUREPROC, BindTexture) \
 X(PFNGLTEXPARAMETERIPROC, TexParameteri) \
 X(PFNGLPIXELSTOREIPROC, PixelStorei) \
 X(PFNGLTEXIMAGE2DPROC, TexImage2D) \
 X(PFNGLDELETETEXTURESPROC, DeleteTextures) \
 X(PFNGLVIEWPORTPROC, Viewport) \
 X(PFNGLDISABLEPROC, Disable) \
 X(PFNGLENABLEPROC, Enable) \
 X(PFNGLBLENDFUNCPROC, BlendFunc) \
 X(PFNGLCLEARCOLORPROC, ClearColor) \
 X(PFNGLCLEARPROC, Clear) \
 X(PFNGLUSEPROGRAMPROC, UseProgram) \
 X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer) \
 X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) \
 X(PFNGLACTIVETEXTUREPROC, ActiveTexture) \
 X(PFNGLUNIFORM1IPROC, Uniform1i) \
 X(PFNGLUNIFORM1FPROC, Uniform1f) \
 X(PFNGLUNIFORM2FPROC, Uniform2f) \
 X(PFNGLUNIFORM4FPROC, Uniform4f) \
 X(PFNGLDRAWARRAYSPROC, DrawArrays)

struct ag_home_renderer {
#define AG_MEMBER(type, name) type name;
    AG_GL_FUNCTIONS(AG_MEMBER)
#undef AG_MEMBER
    GLuint program, buffer, textures[AG_HOME_MAX_TEXTURES];
    uint32_t texture_width[AG_HOME_MAX_TEXTURES], texture_height[AG_HOME_MAX_TEXTURES];
    ag_home_pixel_format texture_format[AG_HOME_MAX_TEXTURES];
    size_t texture_bytes[AG_HOME_MAX_TEXTURES], texture_count, total_texture_bytes;
    GLint max_texture_dimension;
    bool context_lost;
    GLint rect, uv, uv_clamp, size, radius, opacity, color, textured, sampler;
};

#define AG_HOME_GL_CONTEXT_LOST ((GLenum)0x0507)

static bool fail(char *error, size_t capacity, const char *format, ...) {
    if (error && capacity) {
        va_list args;
        va_start(args, format);
        vsnprintf(error, capacity, format, args);
        va_end(args);
    }
    return false;
}

static bool texture_valid(const ag_home_texture *texture) {
    size_t stride=texture?ag_home_pixel_bytes(texture->format):0;
    return stride && texture->width && texture->height && texture->rgba &&
        texture->width<=AG_HOME_MAX_TEXTURE_DIMENSION &&
        texture->height<=AG_HOME_MAX_TEXTURE_DIMENSION &&
        texture->bytes==(size_t)texture->width*texture->height*stride;
}

static GLuint shader(ag_home_renderer *r, GLenum type, const char *source,
        char *error, size_t capacity) {
    GLuint object = r->CreateShader(type);
    if (!object) { fail(error, capacity, "glCreateShader failed"); return 0; }
    r->ShaderSource(object, 1, &source, NULL);
    r->CompileShader(object);
    GLint compiled = GL_FALSE;
    r->GetShaderiv(object, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char log[1024] = {0};
        r->GetShaderInfoLog(object, sizeof(log) - 1, NULL, log);
        fail(error, capacity, "GLES2 shader compile failed: %s", log);
        r->DeleteShader(object);
        return 0;
    }
    return object;
}

void ag_home_renderer_destroy(ag_home_renderer *r) {
    if (!r) return;
    if (r->DeleteTextures && r->texture_count)
        r->DeleteTextures((GLsizei)r->texture_count, r->textures);
    if (r->DeleteBuffers && r->buffer) r->DeleteBuffers(1, &r->buffer);
    if (r->DeleteProgram && r->program) r->DeleteProgram(r->program);
    free(r);
}

ag_home_renderer *ag_home_renderer_prepare(ag_home_get_proc resolver, void *user,
        const ag_home_texture *textures, size_t count,
        char *error, size_t capacity) {
    if (error && capacity) error[0] = 0;
    if (!resolver || count > AG_HOME_MAX_TEXTURES || (count && !textures)) {
        fail(error, capacity, "Invalid renderer preparation arguments");
        return NULL;
    }
    size_t total = 0;
    for (size_t i = 0; i < count; i++) {
        const ag_home_texture *t = &textures[i];
        if (!texture_valid(t) ||
                t->bytes > AG_HOME_MAX_TEXTURE_BYTES - total) {
            fail(error, capacity, "Invalid texture or32MiB texture budget exceeded");
            return NULL;
        }
        total += t->bytes;
    }
    ag_home_renderer *r = calloc(1, sizeof(*r));
    if (!r) { fail(error, capacity, "Renderer allocation failed"); return NULL; }
#define AG_LOAD(type, name) do { \
        void *address = resolver("gl" #name, user); \
        _Static_assert(sizeof(r->name) == sizeof(address), "Function pointer size"); \
        memcpy(&r->name, &address, sizeof(address)); \
        if (!r->name) { fail(error, capacity, "Missing GLES2 function gl" #name); goto bad; } \
    } while (0);
    AG_GL_FUNCTIONS(AG_LOAD)
#undef AG_LOAD
    /* Reject inherited errors rather than concealing an invalid caller context. */
    if (r->GetError() != GL_NO_ERROR) {
        fail(error, capacity, "Caller context has a pending GL error"); goto bad;
    }
    GLint limit = 0;
    r->GetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
    if(limit<=0){fail(error,capacity,"GLES texture limit is unavailable");goto bad;}
    r->max_texture_dimension=limit;
    for (size_t i = 0; i < count; i++) {
        if ((GLint)textures[i].width > limit || (GLint)textures[i].height > limit) {
            fail(error, capacity, "Texture exceeds context texture size limit"); goto bad;
        }
    }
    GLuint vertex = shader(r, GL_VERTEX_SHADER, ag_home_quad_vertex_source, error, capacity);
    if (!vertex) goto bad;
    GLuint fragment = shader(r, GL_FRAGMENT_SHADER, ag_home_quad_fragment_source, error, capacity);
    if (!fragment) { r->DeleteShader(vertex); goto bad; }
    r->program = r->CreateProgram();
    if (r->program) {
        r->AttachShader(r->program, vertex);
        r->AttachShader(r->program, fragment);
        r->BindAttribLocation(r->program, 0, "a_unit");
        r->LinkProgram(r->program);
    }
    r->DeleteShader(vertex);
    r->DeleteShader(fragment);
    GLint linked = GL_FALSE;
    if (r->program) r->GetProgramiv(r->program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[1024] = {0};
        if (r->program) r->GetProgramInfoLog(r->program, sizeof(log) - 1, NULL, log);
        fail(error, capacity, "GLES2 program link failed: %s", log); goto bad;
    }
#define AG_UNIFORM(member, name) do { \
        r->member = r->GetUniformLocation(r->program, name); \
        if (r->member < 0) { fail(error, capacity, "Missing shader uniform " name); goto bad; } \
    } while (0)
    AG_UNIFORM(rect, "u_rect"); AG_UNIFORM(uv, "u_uv");
    AG_UNIFORM(uv_clamp, "u_uv_clamp");
    AG_UNIFORM(size, "u_size"); AG_UNIFORM(radius, "u_radius");
    AG_UNIFORM(opacity, "u_opacity"); AG_UNIFORM(color, "u_color");
    AG_UNIFORM(textured, "u_textured"); AG_UNIFORM(sampler, "u_texture");
#undef AG_UNIFORM
    static const GLfloat vertices[] = {0,0, 1,0, 0,1, 0,1, 1,0, 1,1};
    r->GenBuffers(1, &r->buffer);
    r->BindBuffer(GL_ARRAY_BUFFER, r->buffer);
    r->BufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    r->texture_count = count;
    r->total_texture_bytes=total;
    r->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (count) r->GenTextures((GLsizei)count, r->textures);
    for (size_t i = 0; i < count; i++) {
        r->texture_width[i] = textures[i].width;
        r->texture_height[i] = textures[i].height;
        r->texture_format[i]=textures[i].format;
        r->texture_bytes[i]=textures[i].bytes;
        const unsigned char *pixels=textures[i].rgba;
        unsigned char *premultiplied=NULL;
        if(textures[i].format==AG_HOME_PIXEL_RGBA8) {
            premultiplied=malloc(textures[i].bytes);
            if(!premultiplied){fail(error,capacity,"Texture conversion allocation failed");goto bad;}
            for (size_t p = 0; p < textures[i].bytes; p += 4) {
                unsigned alpha = textures[i].rgba[p + 3];
                for (size_t channel = 0; channel < 3; channel++)
                    premultiplied[p + channel] = (unsigned char)((textures[i].rgba[p + channel] * alpha + 127) / 255);
                premultiplied[p + 3] = (unsigned char)alpha;
            }
            pixels=premultiplied;
        }
        r->BindTexture(GL_TEXTURE_2D, r->textures[i]);
        r->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        r->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        r->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        r->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        GLenum format=textures[i].format==AG_HOME_PIXEL_RGB8?GL_RGB:GL_RGBA;
        r->TexImage2D(GL_TEXTURE_2D, 0, (GLint)format, (GLsizei)textures[i].width,
                (GLsizei)textures[i].height, 0, format, GL_UNSIGNED_BYTE, pixels);
        free(premultiplied);
    }
    if (!r->buffer || r->GetError() != GL_NO_ERROR) {
        fail(error, capacity, "GLES2 object preparation/upload failed"); goto bad;
    }
    return r;
bad:
    ag_home_renderer_destroy(r);
    return NULL;
}

static bool replacement_failed(ag_home_renderer *r,const GLuint *pending,size_t count,
        GLenum gl_error,char *error,size_t capacity) {
    GLuint owned[AG_HOME_MAX_TEXTURES];GLsizei present=0;
    for(size_t i=0;i<count;i++)if(pending[i])owned[present++]=pending[i];
    if(present)r->DeleteTextures(present,owned);
    GLenum cleanup_error=present?r->GetError():GL_NO_ERROR;
    if(gl_error==AG_HOME_GL_CONTEXT_LOST||cleanup_error==AG_HOME_GL_CONTEXT_LOST)
        r->context_lost=true;
    if(r->context_lost)return fail(error,capacity,"GLES context lost during replacement; reprepare required");
    return fail(error,capacity,"Texture replacement staging failed (GL0x%x); active slots retained",(unsigned)gl_error);
}

bool ag_home_renderer_replace(ag_home_renderer *r,
        const ag_home_texture_replacement *items,size_t count,char *error,size_t capacity) {
    if(error&&capacity)error[0]=0;
    if(!r||!items||!count||count>AG_HOME_MAX_TEXTURES||
       r->texture_count>AG_HOME_MAX_TEXTURES-count||
       r->total_texture_bytes>AG_HOME_MAX_TEXTURE_BYTES)
        return fail(error,capacity,"Invalid replacement or active/pending texture count");
    if(r->context_lost)return fail(error,capacity,"Renderer context unavailable; reprepare required");
    bool seen[AG_HOME_MAX_TEXTURES]={0};size_t pending_bytes=0,retired_bytes=0;
    for(size_t i=0;i<count;i++) {
        unsigned slot=items[i].index;const ag_home_texture *texture=&items[i].texture;
        if(slot>=r->texture_count||seen[slot]||!texture_valid(texture)||
           texture->format!=AG_HOME_PIXEL_RGB8||
           texture->width>(uint32_t)r->max_texture_dimension||
           texture->height>(uint32_t)r->max_texture_dimension||
           texture->bytes>AG_HOME_MAX_TEXTURE_BYTES-pending_bytes)
            return fail(error,capacity,"Invalid or duplicate RGB8 replacement slot/payload");
        seen[slot]=true;pending_bytes+=texture->bytes;retired_bytes+=r->texture_bytes[slot];
    }
    if(pending_bytes>AG_HOME_MAX_TEXTURE_BYTES-r->total_texture_bytes)
        return fail(error,capacity,"Active and pending textures exceed32MiB upload-data budget");
    GLenum before=r->GetError();
    if(before!=GL_NO_ERROR) {
        if(before==AG_HOME_GL_CONTEXT_LOST)r->context_lost=true;
        return fail(error,capacity,r->context_lost?"GLES context lost; reprepare required":
            "Caller context has a pending GL error; replacement not started");
    }
    GLuint pending[AG_HOME_MAX_TEXTURES]={0},retired[AG_HOME_MAX_TEXTURES]={0};
    r->GenTextures((GLsizei)count,pending);
    GLenum generated=r->GetError();
    if(generated!=GL_NO_ERROR)return replacement_failed(r,pending,count,generated,error,capacity);
    for(size_t i=0;i<count;i++)if(!pending[i])
        return replacement_failed(r,pending,count,GL_NO_ERROR,error,capacity);
    r->PixelStorei(GL_UNPACK_ALIGNMENT,1);
    for(size_t i=0;i<count;i++) {
        const ag_home_texture *texture=&items[i].texture;
        r->BindTexture(GL_TEXTURE_2D,pending[i]);
        r->TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        r->TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        r->TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        r->TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        r->TexImage2D(GL_TEXTURE_2D,0,GL_RGB,(GLsizei)texture->width,(GLsizei)texture->height,
            0,GL_RGB,GL_UNSIGNED_BYTE,texture->rgba);
        GLenum uploaded=r->GetError();
        if(uploaded!=GL_NO_ERROR)return replacement_failed(r,pending,count,uploaded,error,capacity);
    }
    /* One owner thread; the following publication has no fallible operation.
     * Do not free source pixels, allocate, compile, draw or change a scene here. */
    for(size_t i=0;i<count;i++) {
        unsigned slot=items[i].index;const ag_home_texture *texture=&items[i].texture;
        retired[i]=r->textures[slot];r->textures[slot]=pending[i];
        r->texture_width[slot]=texture->width;r->texture_height[slot]=texture->height;
        r->texture_format[slot]=texture->format;r->texture_bytes[slot]=texture->bytes;
    }
    r->total_texture_bytes=r->total_texture_bytes-retired_bytes+pending_bytes;
    r->DeleteTextures((GLsizei)count,retired);
    return true;
}

bool ag_home_renderer_draw(ag_home_renderer *r, unsigned width, unsigned height,
        const ag_home_quad *quads, size_t count, char *error, size_t capacity) {
    if (error && capacity) error[0] = 0;
    if(r&&r->context_lost)return fail(error,capacity,"Renderer context unavailable; reprepare required");
    if (!r || !width || !height || width > 4096 || height > 4096 ||
            count > AG_HOME_MAX_QUADS || (count && !quads))
        return fail(error, capacity, "Invalid output size or display list");
    /* Validate everything before issuing GL commands; malformed frames draw nothing. */
    for (size_t i = 0; i < count; i++) {
        const ag_home_quad *q = &quads[i];
        const float geometry[] = {q->x, q->y, q->w, q->h, q->radius, q->opacity};
        for (size_t j = 0; j < sizeof(geometry) / sizeof(*geometry); j++)
            if (!isfinite(geometry[j])) return fail(error, capacity, "Nonfinite quad geometry");
        if (fabsf(q->x) > 16384 || fabsf(q->y) > 16384 || q->w <= 0 || q->h <= 0 ||
                q->w > 4096 || q->h > 4096 || q->radius < 0 ||
                q->radius > fminf(q->w, q->h) * 0.5f || q->opacity < 0 || q->opacity > 1 ||
                q->texture_index < -1 || q->texture_index >= (int)r->texture_count)
            return fail(error, capacity, "Quad exceeds geometry/texture bounds");
        for (size_t j = 0; j < 4; j++)
            if (!isfinite(q->color[j]) || q->color[j] < 0 || q->color[j] > 1 ||
                    !isfinite(q->uv[j]) || q->uv[j] < 0 || q->uv[j] > 1)
                return fail(error, capacity, "Quad color/UV outside0..1");
        if (q->uv[0] + q->uv[2] > 1.00001f || q->uv[1] + q->uv[3] > 1.00001f)
            return fail(error, capacity, "Quad UV rectangle outside texture");
    }
    r->Viewport(0, 0, (GLsizei)width, (GLsizei)height);
    r->Disable(GL_DEPTH_TEST); r->Disable(GL_CULL_FACE);
    r->Disable(GL_SCISSOR_TEST); r->Disable(GL_STENCIL_TEST);
    r->Enable(GL_BLEND); r->BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    r->ClearColor(0, 0, 0, 1); r->Clear(GL_COLOR_BUFFER_BIT);
    r->UseProgram(r->program);
    r->BindBuffer(GL_ARRAY_BUFFER, r->buffer);
    r->VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
    r->EnableVertexAttribArray(0);
    r->ActiveTexture(GL_TEXTURE0); r->Uniform1i(r->sampler, 0);
    for (size_t i = 0; i < count; i++) {
        const ag_home_quad *q = &quads[i];
        if (q->opacity == 0 || q->color[3] == 0) continue;
        r->Uniform4f(r->rect, q->x, q->y, q->w, q->h);
        r->Uniform4f(r->uv, q->uv[0], q->uv[1], q->uv[2], q->uv[3]);
        if (q->texture_index >= 0) {
            size_t index = (size_t)q->texture_index;
            float texel_x = 1.0f / r->texture_width[index], texel_y = 1.0f / r->texture_height[index];
            float min_x = q->uv[0] + texel_x * .5f, max_x = q->uv[0] + q->uv[2] - texel_x * .5f;
            float min_y = q->uv[1] + texel_y * .5f, max_y = q->uv[1] + q->uv[3] - texel_y * .5f;
            if (q->uv[2] <= texel_x) min_x = max_x = q->uv[0] + q->uv[2] * .5f;
            if (q->uv[3] <= texel_y) min_y = max_y = q->uv[1] + q->uv[3] * .5f;
            /* UV rectangles denote pixel edges. Clamp extrapolated edge-AA
             * samples to the subrectangle's texel centers, not the atlas edge.
             * Sub-texel/zero extents collapse safely to their midpoint. */
            r->Uniform4f(r->uv_clamp, min_x, min_y, max_x, max_y);
        } else r->Uniform4f(r->uv_clamp, 0, 0, 1, 1);
        r->Uniform2f(r->size, q->w, q->h);
        r->Uniform1f(r->radius, q->radius); r->Uniform1f(r->opacity, q->opacity);
        r->Uniform4f(r->color, q->color[0], q->color[1], q->color[2], q->color[3]);
        r->Uniform1f(r->textured, q->texture_index >= 0 ? 1.0f : 0.0f);
        r->BindTexture(GL_TEXTURE_2D, q->texture_index >= 0 ? r->textures[q->texture_index] : 0);
        r->DrawArrays(GL_TRIANGLES, 0, 6);
    }
    return true;
}
