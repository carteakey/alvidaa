/* SPDX-License-Identifier: MIT */
#ifndef FMTV_GL_RASTER_H
#define FMTV_GL_RASTER_H

#include <stddef.h>
#include <stdint.h>

struct fmtv_gl;
struct fmtv_raster;

struct fmtv_gl_photo_sig {
 uint64_t images_gen;
 int valid;
 uint64_t dev;
 uint64_t ino;
 int64_t size;
 int64_t mtime_sec;
 long mtime_nsec;
 int64_t ctime_sec;
 long ctime_nsec;
};

struct fmtv_gl_shaped_glyph {
 uint8_t font;
 uint32_t glyph_id;
 int32_t rel_pen;
 int32_t rel_baseline;
 int32_t x_off;
 int32_t y_off;
};

/* Cumulative CLOCK_MONOTONIC nanoseconds. start: context, shaders and window surface.
 * upload: glTexSubImage2D calls only; decode: the image and glyph callbacks plus premultiplying.
 * submit: vertex upload and draw calls at the end of each frame; swap: eglSwapBuffers.
 * finish_ns is the glFinish wait before the swap, non-zero only with ALVIDAA_GPU_FINISH=1.
 * interval: -1 not requested, -2 requested but refused, else the value set. */
struct fmtv_gl_timing {
 uint64_t start_ns, upload_ns, upload_first_ns, decode_ns, finish_ns, submit_ns, swap_ns, swap_max_ns;
 unsigned draw_calls; /* cumulative over presented frames */
 int finish, interval, min_swap, max_swap;
};

/* What the attached EGL window surface reported. */
struct fmtv_gl_window_info {
 int config_id, red, green, blue, alpha, surface_type;
 int swap_behavior;  /* EGL_SWAP_BEHAVIOR value */
 int buffer_age_ext; /* EGL_EXT_buffer_age advertised (unused: every frame is a full redraw) */
};

/* Image callback: returns an owning buffer in *buffer_out (caller frees it) and *pixels_out
 * pointing at sw*sh straight-alpha BGRA pixels inside that buffer (decoded from FRA1 or FRA2),
 * which the backend may modify in place. Returns 1 loaded, 0 missing, -1 invalid. */
typedef int (*fmtv_gl_load_fra1_fn)(void *ctx, const char *name, int is_photo,
                                    const struct fmtv_gl_photo_sig *psig,
                                    uint32_t *sw_out, uint32_t *sh_out,
                                    void **buffer_out, unsigned char **pixels_out);

/* Glyph callback: *alpha_out points at width x rows coverage bytes with row stride *pitch_out,
 * owned by the callback and valid until its next call. */
typedef int (*fmtv_gl_render_glyph_fn)(void *ctx, uint8_t font, uint32_t size,
                                       uint32_t weight, uint32_t glyph_id,
                                       int16_t *left_out, int16_t *top_out,
                                       uint16_t *width_out, uint16_t *rows_out,
                                       const uint8_t **alpha_out, int *pitch_out);

struct fmtv_gl *fmtv_gl_create(void *cb_ctx, unsigned axes_mask,
                               fmtv_gl_load_fra1_fn load_fra1,
                               fmtv_gl_render_glyph_fn render_glyph);
void fmtv_gl_destroy(struct fmtv_gl *g);
/* Returns 1 when the context is live; always fills the last step entered (the failing one on
 * failure) and the EGL or GL error code recorded with it (0 when none). */
int fmtv_gl_info(const struct fmtv_gl *g, int *major, int *minor, unsigned *platform,
                 const char **step, unsigned *err);

/* native_window is the vendor EGLNativeWindowType (IDirectFBSurface *). attach creates the
 * context on first use and the EGL window surface, and makes them current; detach unbinds and
 * destroys the surface and must run before the caller releases that DirectFB surface.
 * Every draw entry point returns 0, -1 for invalid content (frame dropped, backend fine) or
 * -2 when the backend is unusable (destroy it). */
int fmtv_gl_attach_window(struct fmtv_gl *g, void *native_window);
int fmtv_gl_detach_window(struct fmtv_gl *g);
void fmtv_gl_get_timing(const struct fmtv_gl *g, struct fmtv_gl_timing *out);
int fmtv_gl_window_info(const struct fmtv_gl *g, struct fmtv_gl_window_info *out);

void fmtv_gl_evict_all_photos(struct fmtv_gl *g);
void fmtv_gl_evict_photo(struct fmtv_gl *g, const char *name);

/* One frame: begin clears the window's back buffer, the draw calls record quads, end uploads
 * them, issues the batched draws and swaps. Every frame is a full redraw. */
int fmtv_gl_begin_frame(struct fmtv_gl *g);
int fmtv_gl_draw_rect(struct fmtv_gl *g, int x, int y, int w, int h,
                      uint32_t top, int radius, uint32_t bottom);
int fmtv_gl_draw_text(struct fmtv_gl *g,
                      const struct fmtv_gl_shaped_glyph *glyphs, uint32_t count, int extent,
                      int x, int y, int w, int h, uint32_t color,
                      unsigned size, unsigned weight,
                      int aligned, int right_align);
int fmtv_gl_draw_image(struct fmtv_gl *g, const char *name, int is_photo,
                       const struct fmtv_gl_photo_sig *psig,
                       int x, int y, int w, int h,
                       uint32_t tint, unsigned style, int animated);
int fmtv_gl_end_frame(struct fmtv_gl *g);

#if defined(FMTV_HOST_PBUFFER) || defined(FMTV_RASTER_TEST)
/* Host-only pbuffer surface sentinel (never compiled into the TV binary). */
void *fmtv_gl_pbuffer_window(void);
/* Host-only read-back: when set, each frame is read from the pbuffer back buffer into out
 * (top-down premultiplied ARGB) just before the swap. */
void fmtv_gl_set_capture(struct fmtv_gl *g, uint32_t *out);
#endif

#ifdef FMTV_RASTER_TEST
struct fmtv_gl_stats {
 int active;
 int window;
 unsigned frames_gpu;
 unsigned swaps;
 size_t tex_bytes;
 unsigned tex_entries;
 unsigned glyph_entries;
 unsigned atlas_gen;
 unsigned image_atlas_gen;
 unsigned last_draw_calls;
};
/* Process-wide cumulative CPU-side counts (exact on any driver). */
struct fmtv_gl_counts {
 unsigned draw_calls, state_calls, clears, tex_uploads, tex_allocs, buffer_uploads, shader_compiles, program_binaries, readbacks;
 uint64_t tex_upload_bytes, buffer_upload_bytes, readback_bytes, prep_ns;
};
void fmtv_gl_test_counts(struct fmtv_gl_counts *out);
void fmtv_gl_get_stats(const struct fmtv_gl *g, struct fmtv_gl_stats *out);
/* where: 1 = fail attach right after the surface exists (start-up), 2 = fail the next frame right
 * before the swap (mid-frame). */
void fmtv_gl_test_fail(struct fmtv_gl *g, int where);
void fmtv_raster_gl_test_stats(const struct fmtv_raster *r, struct fmtv_gl_stats *out);
void fmtv_raster_gl_test_fail(struct fmtv_raster *r, int where);
#endif

#endif
