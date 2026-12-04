#ifndef ARCGLASS_HOME_RENDERER_H
#define ARCGLASS_HOME_RENDERER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AG_HOME_MAX_TEXTURES 16
#define AG_HOME_MAX_QUADS 64
#define AG_HOME_MAX_TEXTURE_DIMENSION 4096
#define AG_HOME_MAX_TEXTURE_BYTES ((size_t)32 * 1024 * 1024)
#define AG_HOME_LOGICAL_WIDTH 1280
#define AG_HOME_LOGICAL_HEIGHT 720

typedef struct ag_home_renderer ag_home_renderer;
typedef void *(*ag_home_get_proc)(const char *name, void *user);

typedef enum {
    AG_HOME_PIXEL_RGBA8 = 0,
    AG_HOME_PIXEL_RGB8 = 1
} ag_home_pixel_format;

static inline size_t ag_home_pixel_bytes(ag_home_pixel_format format) {
    return format == AG_HOME_PIXEL_RGBA8 ? 4u : format == AG_HOME_PIXEL_RGB8 ? 3u : 0u;
}

/* First row at the top; bytes == width*height*pixel_bytes(format). RGBA8 is
 * straight alpha and is premultiplied once on prepare. RGB8 retains all8-bit
 * color values and samples with opaque alpha; no conversion buffer is needed.
 * The zero format preserves legacy RGBA8 designated initializers. The field
 * name rgba is retained as the borrowed byte pointer for either explicit format.
 * Callers retain/free source pixels after prepare/replace returns. */
typedef struct {
    uint32_t width, height;
    const unsigned char *rgba;
    size_t bytes;
    ag_home_pixel_format format;
} ag_home_texture;

typedef struct {
    unsigned index;
    ag_home_texture texture;
} ag_home_texture_replacement;

/* Coordinates/radius are logical pixels. UVs use a top-left origin. Texture -1
 * draws a solid color. Color and opacity are straight alpha and each apply once. */
typedef struct {
    float x, y, w, h, radius, opacity;
    float color[4];
    int texture_index;
    float uv[4];
} ag_home_quad;

/* Caller owns a current, dedicated GLES2 context on this thread. This module
 * never creates EGL/Wayland resources or handles input, files or the network.
 * Prepare compiles shaders/allocates/uploads. Draw allocates/uploads nothing.
 * It sets the GL state it needs; it does not restore a previous user's state.
 * Destroy requires the same current context. Context loss requires re-prepare. */
ag_home_renderer *ag_home_renderer_prepare(ag_home_get_proc resolver, void *user,
        const ag_home_texture *textures, size_t texture_count,
        char *error, size_t error_size);
bool ag_home_renderer_draw(ag_home_renderer *renderer,
        unsigned output_width, unsigned output_height,
        const ag_home_quad *quads, size_t quad_count,
        char *error, size_t error_size);
/* Transactionally replace existing texture slots with opaque RGB8 payloads.
 * Replacement accepts only RGB8 and performs no CPU allocation; static RGBA8
 * textures remain supported by prepare. All items, byte budgets
 * and slot uniqueness are validated before GL. Combined old active + pending
 * upload bytes must fit32MiB; active + pending handles must fit16. Pending
 * textures are prepared without modifying current slots/program/buffer. After
 * successful staging every slot changes together, then old handles are retired.
 * Ordinary precommit failure deletes only pending objects and retains active
 * slots. GL context loss cannot preserve a usable GPU image; any observed loss
 * rejects later draws and requires a fresh context/prepare. There is no surface,
 * scene, preference, context ownership, I/O or provider operation here.
 */
bool ag_home_renderer_replace(ag_home_renderer *renderer,
        const ag_home_texture_replacement *items, size_t count,
        char *error, size_t error_size);
void ag_home_renderer_destroy(ag_home_renderer *renderer);

#endif
