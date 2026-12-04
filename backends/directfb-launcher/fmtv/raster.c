/* SPDX-License-Identifier: MIT
 * GPU-only scene renderer frontend: FreeType + HarfBuzz shaping, FMTV2 scene
 * validation/skipping, and GLES3 direct-to-window submission via gl_raster.c.
 */
#include "raster.h"
#include "gl_raster.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include <hb-ft.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#define WIDTH 1920
#define HEIGHT 1080
#define MAX_FONTS 8

#define MAX_SHAPE_BYTES (2u * 1024u * 1024u)
#define MAX_SHAPE_ENTRIES 512u
#define SHAPE_BUCKETS 1024u

struct photo_sig {
 uint64_t images_gen;
 int valid;
 dev_t dev;
 ino_t ino;
 off_t size;
 time_t mtime_sec;
 long mtime_nsec;
 time_t ctime_sec;
 long ctime_nsec;
};

struct shaped_glyph {
 uint8_t font;
 uint32_t glyph_id;
 int32_t rel_pen;
 int32_t rel_baseline;
 int32_t x_off;
 int32_t y_off;
};

struct shape_entry {
 struct shape_entry *prev, *next, *hnext;
 uint64_t hash;
 uint32_t size, weight;
 char lang[33];
 uint16_t len;
 unsigned char bytes[256];
 int extent;
 unsigned missing;
 uint32_t count;
 size_t byte_size;
 struct shaped_glyph *glyphs;
};

struct scene_cmd {
 uint32_t op, x, y, w, h, c, style, n;
 size_t offset;
 uint64_t hash;
 char lang[33];
 int is_photo;
 struct photo_sig psig;
 unsigned missing;
 int temp_extent;
 uint32_t temp_count;
 struct shaped_glyph *temp_glyphs;
};

struct fmtv_raster {
 int dir, images;
 uint64_t images_gen;
 FT_Library library;
 FT_Face fonts[MAX_FONTS];
 FT_MM_Var *axes[MAX_FONTS];
 hb_font_t *hb_fonts[MAX_FONTS];
 hb_buffer_t *hb_buf;
 unsigned sizes[MAX_FONTS], weights[MAX_FONTS], pixel_sizes[MAX_FONTS];
 unsigned char *font_bytes[MAX_FONTS];
 unsigned count, missing, revision;
 char language[33];

 struct shape_entry *shape_head, *shape_tail, *shape_buckets[SHAPE_BUCKETS];
 size_t shape_bytes;
 unsigned shape_entries;

 int has_prev;
 struct scene_cmd *prev_cmds, *curr_cmds;
 size_t prev_n, prev_cap, curr_cap;
 unsigned char *prev_bytes, *curr_bytes;
 size_t prev_bytes_len, prev_bytes_cap, curr_bytes_cap;

 int last_changed;
 int gpu_state; /* 0 undecided, 1 active, 2 failed: renderer line already printed */
 int drew;      /* set when a frame actually submitted to the GPU */
 unsigned frames;
 uint64_t first_ns, sum_ns, max_ns, scene_sum_ns;

 struct fmtv_gl *gl; /* NULL only after gl_failed */
 int gl_failed;      /* the GPU failed: every later draw fails */
 void *window;       /* the IDirectFBSurface (or host pbuffer sentinel) */

#if defined(FMTV_HOST_PBUFFER) || defined(FMTV_RASTER_TEST)
 uint32_t *host_pixels;
#endif
};

#ifdef FMTV_RASTER_TEST
struct fmtv_raster_stats {
 size_t shape_bytes;
 unsigned shape_entries;
 int last_changed;
};

void fmtv_raster_test_stats(const struct fmtv_raster *r, struct fmtv_raster_stats *out) {
 if (!r || !out) return;
 out->shape_bytes = r->shape_bytes;
 out->shape_entries = r->shape_entries;
 out->last_changed = r->last_changed;
}

void fmtv_raster_gl_test_stats(const struct fmtv_raster *r, struct fmtv_gl_stats *out) {
 if (!out) return;
 memset(out, 0, sizeof *out);
 if (!r) return;
 if (r->gl) fmtv_gl_get_stats(r->gl, out);
}

void fmtv_raster_gl_test_fail(struct fmtv_raster *r, int where) {
 if (r && r->gl) fmtv_gl_test_fail(r->gl, where);
}
#endif

static uint32_t word(const unsigned char *p) {
 return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t fnv1a_init(void) { return 14695981039346656037ULL; }

static uint64_t fnv1a_add(uint64_t h, const void *data, size_t len) {
 const unsigned char *p = (const unsigned char *)data;
 for (size_t i = 0; i < len; i++) {
  h ^= (uint64_t)p[i];
  h *= 1099511628211ULL;
 }
 return h;
}

static uint64_t fnv1a_psig(uint64_t h, const struct photo_sig *s) {
 h = fnv1a_add(h, &s->images_gen, sizeof s->images_gen);
 h = fnv1a_add(h, &s->valid, sizeof s->valid);
 if (s->valid) {
  h = fnv1a_add(h, &s->dev, sizeof s->dev);
  h = fnv1a_add(h, &s->ino, sizeof s->ino);
  h = fnv1a_add(h, &s->size, sizeof s->size);
  h = fnv1a_add(h, &s->mtime_sec, sizeof s->mtime_sec);
  h = fnv1a_add(h, &s->mtime_nsec, sizeof s->mtime_nsec);
  h = fnv1a_add(h, &s->ctime_sec, sizeof s->ctime_sec);
  h = fnv1a_add(h, &s->ctime_nsec, sizeof s->ctime_nsec);
 }
 return h;
}

static int psig_equal(const struct photo_sig *a, const struct photo_sig *b) {
 if (a->images_gen != b->images_gen || a->valid != b->valid) return 0;
 if (!a->valid) return 1;
 return a->dev == b->dev && a->ino == b->ino && a->size == b->size &&
        a->mtime_sec == b->mtime_sec && a->mtime_nsec == b->mtime_nsec &&
        a->ctime_sec == b->ctime_sec && a->ctime_nsec == b->ctime_nsec;
}

static void stat_photo(int images_fd, uint64_t gen, const char *name, struct photo_sig *sig) {
 memset(sig, 0, sizeof *sig);
 sig->images_gen = gen;
 if (images_fd < 0) return;
 struct stat st;
 if (fstatat(images_fd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) return;
 if (!S_ISREG(st.st_mode) || st.st_size <= 0 || (uint64_t)st.st_size > 12 + (size_t)WIDTH * HEIGHT * 4) return;
 sig->valid = 1;
 sig->dev = st.st_dev;
 sig->ino = st.st_ino;
 sig->size = st.st_size;
 sig->mtime_sec = st.st_mtim.tv_sec;
 sig->mtime_nsec = st.st_mtim.tv_nsec;
 sig->ctime_sec = st.st_ctim.tv_sec;
 sig->ctime_nsec = st.st_ctim.tv_nsec;
}

static unsigned char *load(int dir, const char *name, size_t maximum, size_t *length) {
 int fd = openat(dir, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
 if (fd < 0) return NULL;
 struct stat st;
 unsigned char *p = NULL;
 *length = 0;
 if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || (uint64_t)st.st_size > maximum) goto done;
 p = malloc((size_t)st.st_size + 1);
 if (!p) goto done;
 while (*length < (size_t)st.st_size + 1) {
  ssize_t n = read(fd, p + *length, (size_t)st.st_size + 1 - *length);
  if (n < 0 && errno == EINTR) continue;
  if (n < 0) { free(p); p = NULL; goto done; }
  if (!n) break;
  *length += (size_t)n;
 }
 if (*length != (size_t)st.st_size) { free(p); p = NULL; goto done; }
 p[*length] = 0;
done:
 close(fd);
 return p;
}

static int asset_key(const unsigned char *s, size_t n) {
 if (!n || n > 80) return 0;
 for (size_t i = 0; i < n; i++) {
  if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') ||
        (s[i] >= '0' && s[i] <= '9') || s[i] == '-' || s[i] == '_')) return 0;
 }
 return 1;
}

/* ---- Shaping Cache LRU ---- */

#define LRU_TOUCH(head, tail, e) do { \
 if ((e) != (head)) { \
  if ((e)->prev) (e)->prev->next = (e)->next; \
  if ((e)->next) (e)->next->prev = (e)->prev; \
  if ((e) == (tail)) (tail) = (e)->prev; \
  (e)->prev = NULL; \
  (e)->next = (head); \
  if (head) (head)->prev = (e); \
  (head) = (e); \
  if (!(tail)) (tail) = (e); \
 } \
} while (0)

#define LRU_PUSH_HEAD(head, tail, e) do { \
 (e)->prev = NULL; \
 (e)->next = (head); \
 if (head) (head)->prev = (e); \
 (head) = (e); \
 if (!(tail)) (tail) = (e); \
} while (0)

#define LRU_UNLINK(head, tail, e) do { \
 if ((e)->prev) (e)->prev->next = (e)->next; else (head) = (e)->next; \
 if ((e)->next) (e)->next->prev = (e)->prev; else (tail) = (e)->prev; \
} while (0)

static void shape_evict(struct fmtv_raster *r, struct shape_entry *e) {
 LRU_UNLINK(r->shape_head, r->shape_tail, e);
 size_t b = (size_t)(e->hash & (SHAPE_BUCKETS - 1u));
 struct shape_entry **pp = &r->shape_buckets[b];
 while (*pp && *pp != e) pp = &(*pp)->hnext;
 if (*pp) *pp = e->hnext;
 r->shape_bytes -= e->byte_size;
 r->shape_entries--;
 free(e->glyphs);
 free(e);
}

static uint64_t hash_shape_key(uint32_t size, uint32_t weight, const char *lang,
                               uint16_t len, const unsigned char *bytes) {
 uint64_t h = fnv1a_init();
 h = fnv1a_add(h, &size, sizeof size);
 h = fnv1a_add(h, &weight, sizeof weight);
 h = fnv1a_add(h, lang, strlen(lang) + 1);
 h = fnv1a_add(h, &len, sizeof len);
 h = fnv1a_add(h, bytes, len);
 return h;
}

/* ---- Diagnostics (stderr, a few lines per run, never per frame) ---- */

/* Once per process: the raster is reopened on every return to the launcher. */
static int g_window_reported;

static void gpu_report(struct fmtv_raster *r, int ok) {
 if (r->gpu_state == 2 || (ok && r->gpu_state == 1)) return;
 int major = 0, minor = 0;
 unsigned platform = 0, err = 0;
 const char *step = "none";
 fmtv_gl_info(r->gl, &major, &minor, &platform, &step, &err);
 if (ok) {
  fprintf(stderr, "fmtv-raster: gpu=active gl=%d.%d platform=0x%x present=window\n", major, minor, platform);
  r->gpu_state = 1;
 } else {
  fprintf(stderr, "fmtv-raster: gpu=failed step=%s err=0x%x renderer=none\n", step, err);
  r->gpu_state = 2;
 }
}

static void timing_report(const struct fmtv_raster *r) {
 if (!r->frames) return;
 fprintf(stderr, "fmtv-raster: frames=%u gpu_frames=%u first_ms=%.2f avg_ms=%.2f max_ms=%.2f\n",
         r->frames, r->frames, (double)r->first_ns / 1e6,
         (double)r->sum_ns / r->frames / 1e6, (double)r->max_ns / 1e6);
 /* GPU split in ms: start (context, shaders, window surface), upload and decode (callbacks and
  * premultiplying) are cumulative; record (CPU building the frame), submit (vertex upload and
  * draw calls), finish (ALVIDAA_GPU_FINISH glFinish), swap and draws are per frame.
  * interval: -1 unset, -2 refused. */
 struct fmtv_gl_timing t;
 if (r->gl) {
  fmtv_gl_get_timing(r->gl, &t);
  uint64_t own = t.start_ns + t.upload_ns + t.decode_ns + t.submit_ns + t.swap_ns + t.finish_ns;
  double n = r->frames;
  char fin[32] = "";
  if (t.finish) snprintf(fin, sizeof fin, " finish_avg=%.2f", (double)t.finish_ns / n / 1e6);
  fprintf(stderr, "fmtv-raster: gpu_ms start=%.2f upload=%.2f upload_first=%.2f decode=%.2f record_avg=%.2f submit_avg=%.2f%s "
          "swap_avg=%.2f swap_max=%.2f draws_avg=%.1f finish=%d interval=%d cfg=%d-%d\n",
          (double)t.start_ns / 1e6, (double)t.upload_ns / 1e6, (double)t.upload_first_ns / 1e6,
          (double)t.decode_ns / 1e6, (r->scene_sum_ns > own ? (double)(r->scene_sum_ns - own) : 0) / n / 1e6,
          (double)t.submit_ns / n / 1e6, fin, (double)t.swap_ns / n / 1e6,
          (double)t.swap_max_ns / 1e6, (double)t.draw_calls / n, t.finish, t.interval, t.min_swap, t.max_swap);
 }
}

static uint64_t now_ns(void) {
 struct timespec t;
 clock_gettime(CLOCK_MONOTONIC, &t);
 return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

/* ---- Callbacks & Lifecycle ---- */

static int gl_load_fra1_cb(void *ctx, const char *name, int is_photo,
                           const struct fmtv_gl_photo_sig *psig,
                           uint32_t *sw_out, uint32_t *sh_out,
                           void **buffer_out, unsigned char **pixels_out);
static int gl_render_glyph_cb(void *ctx, uint8_t font, uint32_t size,
                              uint32_t weight, uint32_t glyph_id,
                              int16_t *left_out, int16_t *top_out,
                              uint16_t *width_out, uint16_t *rows_out,
                              const uint8_t **alpha_out, int *pitch_out);

struct fmtv_raster *fmtv_raster_open_fd(int assets) {
 struct stat directory;
 if (fstat(assets, &directory) || !S_ISDIR(directory.st_mode) ||
     (directory.st_mode & (S_IWGRP | S_IWOTH)) ||
     (directory.st_uid != 0 && directory.st_uid != getuid())) return NULL;
 struct fmtv_raster *r = calloc(1, sizeof *r);
 if (!r) return NULL;
 r->dir = -1;
 r->images = -1;
 r->dir = fcntl(assets, F_DUPFD_CLOEXEC, 11);
 if (r->dir < 0 || FT_Init_FreeType(&r->library)) goto fail;
 size_t n;
 unsigned char *list = load(r->dir, "fonts.list", 1024, &n);
 if (!list) goto fail;
 char *save = NULL, *line = strtok_r((char *)list, "\n", &save);
 size_t total = 0;
 while (line) {
  size_t len = strlen(line);
  if (r->count == MAX_FONTS || len < 5 || len > 84 ||
      !asset_key((unsigned char *)line, len - 4) ||
      (strcmp(line + len - 4, ".ttf") && strcmp(line + len - 4, ".otf"))) {
   free(list);
   goto fail;
  }
  unsigned char *bytes = load(r->dir, line, 32 * 1024 * 1024, &n);
  total += n;
  if (!bytes || total > 64 * 1024 * 1024) {
   free(bytes);
   free(list);
   goto fail;
  }
  if (FT_New_Memory_Face(r->library, bytes, (FT_Long)n, 0, &r->fonts[r->count])) {
   free(bytes);
   free(list);
   goto fail;
  }
  if (FT_HAS_MULTIPLE_MASTERS(r->fonts[r->count])) {
   FT_MM_Var *axes = NULL;
   if (!FT_Get_MM_Var(r->fonts[r->count], &axes)) {
    if (axes && axes->num_axis <= 16) r->axes[r->count] = axes;
    else if (axes) FT_Done_MM_Var(r->library, axes);
   }
  }
  r->font_bytes[r->count] = bytes;
  r->hb_fonts[r->count] = hb_ft_font_create_referenced(r->fonts[r->count]);
  if (!r->hb_fonts[r->count] || r->hb_fonts[r->count] == hb_font_get_empty()) {
   r->hb_fonts[r->count] = NULL;
   r->count++;
   free(list);
   goto fail;
  }
  r->count++;
  line = strtok_r(NULL, "\n", &save);
 }
 free(list);
 if (!r->count) goto fail;
 r->hb_buf = hb_buffer_create();
 if (!r->hb_buf || !hb_buffer_allocation_successful(r->hb_buf)) goto fail;
 {
  unsigned axes_mask = 0;
  for (unsigned i = 0; i < r->count; i++) {
   if (r->axes[i]) axes_mask |= (1u << i);
  }
  r->gl = fmtv_gl_create(r, axes_mask, gl_load_fra1_cb, gl_render_glyph_cb);
  if (!r->gl) goto fail;
 }
 return r;
fail:
 fmtv_raster_close(r);
 return NULL;
}

struct fmtv_raster *fmtv_raster_open(const char *assets) {
 int fd = open(assets, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
 if (fd < 0) return NULL;
 struct fmtv_raster *r = fmtv_raster_open_fd(fd);
 close(fd);
 return r;
}

int fmtv_raster_images(struct fmtv_raster *r, int directory) {
 struct stat st;
 if (!r || fstat(directory, &st) || !S_ISDIR(st.st_mode) ||
     (st.st_mode & (S_IWGRP | S_IWOTH)) ||
     (st.st_uid != 0 && st.st_uid != getuid())) return -1;
 int fd = fcntl(directory, F_DUPFD_CLOEXEC, 11);
 if (fd < 0) return -1;
 if (r->images >= 0) close(r->images);
 r->images = fd;
 r->images_gen++;
 if (r->gl) fmtv_gl_evict_all_photos(r->gl);
 return 0;
}

void fmtv_raster_close(struct fmtv_raster *r) {
 if (!r) return;
 timing_report(r);
 if (r->gl) {
  fmtv_gl_destroy(r->gl);
  r->gl = NULL;
 }
#if defined(FMTV_HOST_PBUFFER) || defined(FMTV_RASTER_TEST)
 free(r->host_pixels);
 r->host_pixels = NULL;
#endif
 while (r->shape_tail) shape_evict(r, r->shape_tail);
 free(r->prev_cmds);
 free(r->curr_cmds);
 free(r->prev_bytes);
 free(r->curr_bytes);
 if (r->hb_buf) hb_buffer_destroy(r->hb_buf);
 for (unsigned i = 0; i < r->count; i++) {
  if (r->hb_fonts[i]) hb_font_destroy(r->hb_fonts[i]);
  if (r->axes[i]) FT_Done_MM_Var(r->library, r->axes[i]);
  if (r->fonts[i]) FT_Done_Face(r->fonts[i]);
  free(r->font_bytes[i]);
 }
 if (r->library) FT_Done_FreeType(r->library);
 if (r->dir >= 0) close(r->dir);
 if (r->images >= 0) close(r->images);
 free(r);
}

/* The GPU failed: report the step and error, release the window surface and context now (on the
 * drawing thread, before the caller can release the DirectFB surface) and fail every later draw. */
static void gl_fail(struct fmtv_raster *r) {
 gpu_report(r, 0);
 fmtv_gl_destroy(r->gl);
 r->gl = NULL;
 r->gl_failed = 1;
 r->window = NULL;
}

void fmtv_raster_attach_window(struct fmtv_raster *r, void *window) {
 if (!r || !window || window == r->window || !r->gl) return;
 fmtv_raster_detach_window(r);
 if (!r->gl) return;
#if defined(FMTV_HOST_PBUFFER) || defined(FMTV_RASTER_TEST)
 if (window == fmtv_gl_pbuffer_window()) {
  int want_capture = 1;
#ifdef FMTV_RASTER_TEST
  if (getenv("FMTV_TEST_NO_CAPTURE")) want_capture = 0;
#endif
  if (want_capture) {
   if (!r->host_pixels) {
    r->host_pixels = calloc((size_t)WIDTH * HEIGHT, sizeof(uint32_t));
    if (!r->host_pixels) { gl_fail(r); return; }
   }
   fmtv_gl_set_capture(r->gl, r->host_pixels);
  }
 }
#endif
 r->window = window; /* the EGL surface is created by the next draw, on the drawing thread */
 r->has_prev = 0;
}

void fmtv_raster_detach_window(struct fmtv_raster *r) {
 if (!r || !r->window) return;
 r->has_prev = 0; /* the next window starts with nothing on it */
 if (r->gl && fmtv_gl_detach_window(r->gl) < 0) gl_fail(r);
 r->window = NULL;
}

#if defined(FMTV_HOST_PBUFFER) || defined(FMTV_RASTER_TEST)
void fmtv_raster_attach_pbuffer(struct fmtv_raster *r) {
 fmtv_raster_attach_window(r, fmtv_gl_pbuffer_window());
}

const uint32_t *fmtv_raster_host_pixels(const struct fmtv_raster *r) {
 return r ? r->host_pixels : NULL;
}
#endif

unsigned fmtv_raster_missing(const struct fmtv_raster *r) { return r->missing; }
unsigned fmtv_raster_revision(const struct fmtv_raster *r) { return r->revision; }

/* ---- UTF-8, Font State & Shape Cache ---- */

static unsigned utf8(const unsigned char *s, size_t n, size_t *used) {
 if (!n) { *used = 0; return 0; }
 unsigned c = s[0], v;
 size_t k;
 if (c < 128) { *used = 1; return c; }
 if (c >= 194 && c <= 223) { k = 2; v = c & 31; }
 else if (c >= 224 && c <= 239) { k = 3; v = c & 15; }
 else if (c >= 240 && c <= 244) { k = 4; v = c & 7; }
 else { *used = 0; return 0; }
 if (k > n) { *used = 0; return 0; }
 for (size_t i = 1; i < k; i++) {
  if ((s[i] & 192) != 128) { *used = 0; return 0; }
  v = v * 64 + (s[i] & 63);
 }
 if ((k == 3 && v < 2048) || (k == 4 && v < 65536) ||
     (v >= 0xd800 && v <= 0xdfff) || v > 0x10ffff) {
  *used = 0;
  return 0;
 }
 *used = k;
 return v;
}

static unsigned font_for(struct fmtv_raster *r, unsigned code) {
 for (unsigned i = 0; i < r->count; i++) {
  if (FT_Get_Char_Index(r->fonts[i], code)) return i;
 }
 return 0;
}

static int ensure_face_state(struct fmtv_raster *r, unsigned font, unsigned size, unsigned weight) {
 FT_Face face = r->fonts[font];
 int changed = 0;
 if (r->axes[font] && (r->sizes[font] != size || r->weights[font] != weight)) {
  FT_MM_Var *axes = r->axes[font];
  FT_Fixed coords[16];
  for (unsigned i = 0; i < axes->num_axis; i++) {
   FT_Var_Axis *a = &axes->axis[i];
   FT_Fixed value = a->def;
   if (a->tag == FT_MAKE_TAG('w', 'g', 'h', 't')) value = (FT_Fixed)weight * 65536;
   if (a->tag == FT_MAKE_TAG('o', 'p', 's', 'z')) value = (FT_Fixed)size * 65536;
   coords[i] = value < a->minimum ? a->minimum : value > a->maximum ? a->maximum : value;
  }
  if (FT_Set_Var_Design_Coordinates(face, axes->num_axis, coords)) return -1;
  r->sizes[font] = size;
  r->weights[font] = weight;
  changed = 1;
 }
 if (r->pixel_sizes[font] != size) {
  if (FT_Set_Pixel_Sizes(face, 0, size)) return -1;
  r->pixel_sizes[font] = size;
  changed = 1;
 }
 if (changed) hb_ft_font_changed(r->hb_fonts[font]);
 return 0;
}

static int shape_run(struct fmtv_raster *r, const unsigned char *s, size_t n,
                     unsigned size, unsigned weight, const char *lang,
                     struct shaped_glyph **out_glyphs, uint32_t *out_count,
                     int *out_extent, unsigned *out_missing) {
 size_t at = 0;
 int rel_pen = 0, rel_baseline = (int)size;
 unsigned missing = 0;
 uint32_t count = 0, cap = 0;
 struct shaped_glyph *glyphs = NULL;

 while (at < n) {
  size_t step;
  unsigned code = utf8(s + at, n - at, &step);
  if (!step || !code) { free(glyphs); return -1; }
  if (code == '\n') {
   at += step;
   rel_pen = 0;
   rel_baseline += (int)size * 5 / 4;
   continue;
  }
  unsigned font = font_for(r, code);
  size_t end = at + step;
  while (end < n) {
   code = utf8(s + end, n - end, &step);
   if (!step || !code) { free(glyphs); return -1; }
   if (code == '\n' || font_for(r, code) != font) break;
   end += step;
  }
  if (ensure_face_state(r, font, size, weight) < 0) { free(glyphs); return -1; }
  hb_buffer_reset(r->hb_buf);
  hb_buffer_add_utf8(r->hb_buf, (const char *)s + at, (int)(end - at), 0, (int)(end - at));
  if (lang[0]) hb_buffer_set_language(r->hb_buf, hb_language_from_string(lang, -1));
  hb_buffer_guess_segment_properties(r->hb_buf);
  hb_shape(r->hb_fonts[font], r->hb_buf, NULL, 0);
  if (!hb_buffer_allocation_successful(r->hb_buf)) { free(glyphs); return -1; }

  unsigned gcount;
  hb_glyph_info_t *info = hb_buffer_get_glyph_infos(r->hb_buf, &gcount);
  hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(r->hb_buf, NULL);
  if (count + gcount > cap) {
   uint32_t ncap = cap ? cap * 2 : 32;
   while (ncap < count + gcount) ncap *= 2;
   struct shaped_glyph *ng = realloc(glyphs, (size_t)ncap * sizeof *ng);
   if (!ng) { free(glyphs); return -1; }
   glyphs = ng;
   cap = ncap;
  }
  for (unsigned g = 0; g < gcount; g++) {
   if (!info[g].codepoint) missing++;
   glyphs[count++] = (struct shaped_glyph){
    .font = (uint8_t)font,
    .glyph_id = info[g].codepoint,
    .rel_pen = rel_pen,
    .rel_baseline = rel_baseline,
    .x_off = pos[g].x_offset / 64,
    .y_off = pos[g].y_offset / 64,
   };
   rel_pen += pos[g].x_advance / 64;
  }
  at = end;
 }
 *out_glyphs = glyphs;
 *out_count = count;
 *out_extent = rel_pen;
 *out_missing = missing;
 return 0;
}

static const struct shape_entry *get_shape(struct fmtv_raster *r, const unsigned char *s, size_t n,
                                           unsigned size, unsigned weight, const char *lang,
                                           struct shape_entry *fallback_out) {
 if (n <= 256) {
  uint64_t h = hash_shape_key(size, weight, lang, (uint16_t)n, s);
  size_t b = (size_t)(h & (SHAPE_BUCKETS - 1u));
  for (struct shape_entry *e = r->shape_buckets[b]; e; e = e->hnext) {
   if (e->hash == h && e->size == size && e->weight == weight &&
       e->len == (uint16_t)n && strcmp(e->lang, lang) == 0 &&
       (!n || memcmp(e->bytes, s, n) == 0)) {
    LRU_TOUCH(r->shape_head, r->shape_tail, e);
    return e;
   }
  }
 }

 struct shaped_glyph *glyphs = NULL;
 uint32_t count = 0;
 int extent = 0;
 unsigned missing = 0;
 if (shape_run(r, s, n, size, weight, lang, &glyphs, &count, &extent, &missing) < 0) return NULL;

 if (n <= 256) {
  size_t entry_bytes = sizeof(struct shape_entry) + (size_t)count * sizeof(struct shaped_glyph);
  if (entry_bytes <= MAX_SHAPE_BYTES) {
   while ((r->shape_entries >= MAX_SHAPE_ENTRIES || r->shape_bytes + entry_bytes > MAX_SHAPE_BYTES) &&
          r->shape_tail) {
    shape_evict(r, r->shape_tail);
   }
   struct shape_entry *e = calloc(1, sizeof *e);
   if (e) {
    e->hash = hash_shape_key(size, weight, lang, (uint16_t)n, s);
    e->size = size;
    e->weight = weight;
    snprintf(e->lang, sizeof e->lang, "%s", lang);
    e->len = (uint16_t)n;
    if (n) memcpy(e->bytes, s, n);
    e->extent = extent;
    e->missing = missing;
    e->count = count;
    e->byte_size = entry_bytes;
    e->glyphs = glyphs;
    size_t b = (size_t)(e->hash & (SHAPE_BUCKETS - 1u));
    e->hnext = r->shape_buckets[b];
    r->shape_buckets[b] = e;
    LRU_PUSH_HEAD(r->shape_head, r->shape_tail, e);
    r->shape_bytes += entry_bytes;
    r->shape_entries++;
    return e;
   }
  }
 }

 memset(fallback_out, 0, sizeof *fallback_out);
 fallback_out->extent = extent;
 fallback_out->missing = missing;
 fallback_out->count = count;
 fallback_out->glyphs = glyphs;
 return fallback_out;
}

/* ---- Scene Equality & Buffers ---- */

static int cmds_equal(const unsigned char *pb, const struct scene_cmd *a,
                      const unsigned char *cb, const struct scene_cmd *b) {
 if (a->hash != b->hash || a->op != b->op || a->n != b->n) return 0;
 if (memcmp(pb + a->offset, cb + b->offset, (size_t)32 + a->n) != 0) return 0;
 if (a->op == 2 || a->op == 6 || a->op == 7) {
  if (strcmp(a->lang, b->lang) != 0) return 0;
 }
 if (a->is_photo != b->is_photo) return 0;
 if (a->is_photo && !psig_equal(&a->psig, &b->psig)) return 0;
 return 1;
}

static int ensure_draw_buffers(struct fmtv_raster *r, uint32_t count, size_t length) {
 if (length > r->curr_bytes_cap) {
  size_t ncap = r->curr_bytes_cap ? r->curr_bytes_cap : 4096;
  while (ncap < length) ncap *= 2;
  unsigned char *nb = realloc(r->curr_bytes, ncap);
  if (!nb) return -1;
  r->curr_bytes = nb;
  r->curr_bytes_cap = ncap;
 }
 if (count > r->curr_cap) {
  size_t ncap = r->curr_cap ? r->curr_cap : 64;
  while (ncap < count) ncap *= 2;
  struct scene_cmd *nc = realloc(r->curr_cmds, ncap * sizeof *nc);
  if (!nc) return -1;
  r->curr_cmds = nc;
  r->curr_cap = ncap;
 }
 return 0;
}

static void free_temp_shapes(struct scene_cmd *cmds, size_t n) {
 for (size_t i = 0; i < n; i++) {
  free(cmds[i].temp_glyphs);
  cmds[i].temp_glyphs = NULL;
 }
}

/* ---- GL Callbacks & Scene Submission ---- */

/* Loads FRA1 (raw BGRA) or FRA2 (zlib-compressed BGRA) straight-alpha pixels for the GPU LRU. */
static int gl_load_fra1_cb(void *ctx, const char *name, int is_photo,
                           const struct fmtv_gl_photo_sig *psig,
                           uint32_t *sw_out, uint32_t *sh_out,
                           void **buffer_out, unsigned char **pixels_out) {
 struct fmtv_raster *r = (struct fmtv_raster *)ctx;
 *sw_out = 0;
 *sh_out = 0;
 *buffer_out = NULL;
 *pixels_out = NULL;
 if (is_photo && (!psig || !psig->valid)) return 0;

 size_t len;
 unsigned char *bytes = load(is_photo ? r->images : r->dir, name,
                             12u + (size_t)WIDTH * HEIGHT * 4u, &len);
 if (!bytes) return 0;
 if (len < 12) {
  free(bytes);
  return -1;
 }
 int compressed = 0;
 if (!memcmp(bytes, "FRA1", 4)) {
  compressed = 0;
 } else if (!memcmp(bytes, "FRA2", 4)) {
  compressed = 1;
 } else {
  free(bytes);
  return -1;
 }
 uint32_t sw = word(bytes + 4), sh = word(bytes + 8);
 if (!sw || !sh || sw > WIDTH || sh > HEIGHT) {
  free(bytes);
  return -1;
 }
 size_t expected = (size_t)sw * (size_t)sh * 4u;
 if (!compressed) {
  if (len != 12u + expected) {
   free(bytes);
   return -1;
  }
  *sw_out = sw;
  *sh_out = sh;
  *buffer_out = bytes;
  *pixels_out = bytes + 12;
  return 1;
 }
 if (len <= 12u) {
  free(bytes);
  return -1;
 }
 unsigned char *raw = malloc(expected);
 if (!raw) {
  free(bytes);
  return -1;
 }
 uLongf dest_len = (uLongf)expected;
 int zrc = uncompress(raw, &dest_len, bytes + 12, (uLong)(len - 12u));
 free(bytes);
 if (zrc != Z_OK || dest_len != (uLongf)expected) {
  free(raw);
  return -1;
 }
 *sw_out = sw;
 *sh_out = sh;
 *buffer_out = raw;
 *pixels_out = raw;
 return 1;
}

/* Points the GPU at FreeType's bitmap; it copies it before the next glyph is rendered. */
static int gl_render_glyph_cb(void *ctx, uint8_t font, uint32_t size,
                              uint32_t weight, uint32_t glyph_id,
                              int16_t *left_out, int16_t *top_out,
                              uint16_t *width_out, uint16_t *rows_out,
                              const uint8_t **alpha_out, int *pitch_out) {
 struct fmtv_raster *r = (struct fmtv_raster *)ctx;
 *left_out = 0;
 *top_out = 0;
 *width_out = 0;
 *rows_out = 0;
 *alpha_out = NULL;
 *pitch_out = 0;
 if (ensure_face_state(r, font, size, weight) < 0) return -1;
 FT_Face face = r->fonts[font];
 if (FT_Load_Glyph(face, glyph_id, FT_LOAD_DEFAULT) ||
     FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL)) return -1;
 FT_GlyphSlot glyph = face->glyph;
 FT_Bitmap *bitmap = &glyph->bitmap;
 if (bitmap->pixel_mode != FT_PIXEL_MODE_GRAY && bitmap->rows) return -1;
 *left_out = (int16_t)glyph->bitmap_left;
 *top_out = (int16_t)glyph->bitmap_top;
 *width_out = (uint16_t)bitmap->width;
 *rows_out = (uint16_t)bitmap->rows;
 *alpha_out = bitmap->buffer;
 *pitch_out = bitmap->pitch;
 return 0;
}

static void to_gl_psig(const struct photo_sig *src, struct fmtv_gl_photo_sig *dst) {
 memset(dst, 0, sizeof *dst);
 dst->images_gen = src->images_gen;
 dst->valid = src->valid;
 if (src->valid) {
  dst->dev = (uint64_t)src->dev;
  dst->ino = (uint64_t)src->ino;
  dst->size = (int64_t)src->size;
  dst->mtime_sec = (int64_t)src->mtime_sec;
  dst->mtime_nsec = src->mtime_nsec;
  dst->ctime_sec = (int64_t)src->ctime_sec;
  dst->ctime_nsec = src->ctime_nsec;
 }
}

/* One full-scene GPU frame swapped onto the attached window. -1: invalid content, -2: GPU failure. */
static int draw_scene_gl(struct fmtv_raster *r, size_t curr_n) {
 if (r->window) {
  if (fmtv_gl_attach_window(r->gl, r->window) < 0) return -2;
  struct fmtv_gl_window_info wi;
  if (!g_window_reported && fmtv_gl_window_info(r->gl, &wi)) {
   char swap[16];
   if (wi.swap_behavior == 0x3094) snprintf(swap, sizeof swap, "preserved");
   else if (wi.swap_behavior == 0x3095) snprintf(swap, sizeof swap, "destroyed");
   else snprintf(swap, sizeof swap, "0x%x", (unsigned)wi.swap_behavior);
   fprintf(stderr, "fmtv-raster: window config=0x%x rgba=%d/%d/%d/%d surface_type=0x%x swap=%s buffer_age=%s "
           "redraw=full\n", (unsigned)wi.config_id, wi.red, wi.green, wi.blue, wi.alpha,
           (unsigned)wi.surface_type, swap, wi.buffer_age_ext ? "ext" : "none");
   g_window_reported = 1;
  }
 }
 int rc = fmtv_gl_begin_frame(r->gl); /* fails with step=no-window when nothing is attached */
 if (rc < 0) return rc;

 /* Start at the last opaque full-screen rectangle: nothing drawn before it can show. */
 size_t start_idx = 0;
 for (size_t s = 0; s < curr_n; s++) {
  const struct scene_cmd *cmd = &r->curr_cmds[s];
  if (cmd->op != 1 && cmd->op != 8) break;
  if (cmd->x == 0 && cmd->y == 0 && cmd->w == WIDTH && cmd->h == HEIGHT && cmd->style == 0 && (cmd->c >> 24) == 255) {
   uint32_t bottom = (cmd->op == 8) ? word(r->curr_bytes + cmd->offset + 32) : cmd->c;
   if ((bottom >> 24) == 255) start_idx = s;
  }
 }

 for (size_t s = start_idx; s < curr_n; s++) {
  const struct scene_cmd *cmd = &r->curr_cmds[s];
  const unsigned char *payload = r->curr_bytes + cmd->offset + 32;
  if (cmd->op == 1 || cmd->op == 8) {
   uint32_t bottom = (cmd->op == 8) ? word(payload) : cmd->c;
   rc = fmtv_gl_draw_rect(r->gl, (int)cmd->x, (int)cmd->y, (int)cmd->w, (int)cmd->h,
                          cmd->c, (int)cmd->style, bottom);
   if (rc < 0) return rc;
  } else if (cmd->op == 2 || cmd->op == 6 || cmd->op == 7) {
   unsigned weight = (cmd->style >> 16) ? (cmd->style >> 16) : 400;
   unsigned size = cmd->style & 65535;
   struct shape_entry fb_shape;
   fb_shape.glyphs = NULL;
   const struct shaped_glyph *glyphs = cmd->temp_glyphs;
   uint32_t gcount = cmd->temp_count;
   int gextent = cmd->temp_extent;
   if (!glyphs && cmd->n > 0) {
    const struct shape_entry *se = get_shape(r, payload, cmd->n, size, weight, cmd->lang, &fb_shape);
    if (!se) return -1;
    glyphs = se->glyphs;
    gcount = se->count;
    gextent = se->extent;
   }
   if (gcount > 0) {
    struct fmtv_gl_shaped_glyph sbuf[128];
    struct fmtv_gl_shaped_glyph *gbuf = sbuf;
    if (gcount > 128u) {
     gbuf = malloc((size_t)gcount * sizeof *gbuf);
     if (!gbuf) {
      free(fb_shape.glyphs);
      return -1;
     }
    }
    for (uint32_t gi = 0; gi < gcount; gi++) {
     gbuf[gi].font = glyphs[gi].font;
     gbuf[gi].glyph_id = glyphs[gi].glyph_id;
     gbuf[gi].rel_pen = glyphs[gi].rel_pen;
     gbuf[gi].rel_baseline = glyphs[gi].rel_baseline;
     gbuf[gi].x_off = glyphs[gi].x_off;
     gbuf[gi].y_off = glyphs[gi].y_off;
    }
    rc = fmtv_gl_draw_text(r->gl, gbuf, gcount, gextent,
                           (int)cmd->x, (int)cmd->y, (int)cmd->w, (int)cmd->h,
                           cmd->c, size, weight, cmd->op >= 6, cmd->op == 7);
    if (gbuf != sbuf) free(gbuf);
   }
   free(fb_shape.glyphs);
   if (rc < 0) return rc;
  } else if (cmd->op == 3 || cmd->op == 5) {
   if (!asset_key(payload, cmd->n)) return -1;
   char name[90];
   memcpy(name, payload, cmd->n);
   memcpy(name + cmd->n, ".rgba", 6);
   struct fmtv_gl_photo_sig gsig;
   if (cmd->is_photo) to_gl_psig(&cmd->psig, &gsig);
   rc = fmtv_gl_draw_image(r->gl, name, cmd->is_photo,
                           cmd->is_photo ? &gsig : NULL,
                           (int)cmd->x, (int)cmd->y, (int)cmd->w, (int)cmd->h,
                           cmd->c, cmd->style, cmd->op == 5);
   if (rc < 0) return rc;
  }
 }
 return fmtv_gl_end_frame(r->gl);
}

static int raster_draw(struct fmtv_raster *r, const unsigned char *data, size_t length);

/* Timed frames are those submitted to the GPU; unchanged (revision-only) and rejected frames are not counted. */
int fmtv_raster_draw(struct fmtv_raster *r, const unsigned char *data, size_t length) {
 if (!r) return -1;
 r->drew = 0;
 uint64_t t0 = now_ns();
 int rc = raster_draw(r, data, length);
 if (rc == 0 && r->drew) {
  uint64_t dt = now_ns() - t0;
  if (!r->frames) r->first_ns = dt;
  r->frames++;
  r->sum_ns += dt;
  if (dt > r->max_ns) r->max_ns = dt;
  /* The UI may leave via _exit without closing the raster; keep the summary flowing. */
  if (r->frames % 64 == 0) timing_report(r);
 }
 return rc;
}

static int raster_draw(struct fmtv_raster *r, const unsigned char *data, size_t length) {
 if (!r || !data || length < 16 || length > 131072 || memcmp(data, "FMTV2\0\0\0", 8)) return -1;
 uint32_t count = word(data + 8);
 if (count > 512) return -1;

 /* Validate every record before submitting; no partially accepted protocol. */
 size_t at = 16;
 uint64_t work = 0;
 for (uint32_t i = 0; i < count; i++) {
  if (length - at < 32) return -1;
  const unsigned char *p = data + at;
  uint32_t op = word(p), x = word(p + 4), y = word(p + 8), w = word(p + 12), h = word(p + 16),
           style = word(p + 24), n = word(p + 28),
           size = (op == 2 || op == 6 || op == 7) ? style & 65535 : style, weight = style >> 16;
  if (op < 1 || op > 8 || x >= WIDTH || y >= HEIGHT || !w || !h || w > WIDTH - x || h > HEIGHT - y ||
      n > 2048 || n > length - at - 32) return -1;
  if ((op == 1 && (n || size > 100)) ||
      ((op == 2 || op == 6 || op == 7) && (size < 10 || size > 240 || (weight && (weight < 100 || weight > 900)))) ||
      (op == 3 && (!asset_key(p + 32, n) || (size & 255) > 100 || (size >> 8) > 1))) return -1;
  if (op == 5 && (!asset_key(p + 32, n) || n < 7 || memcmp(p + 32, "photo_", 6) ||
                  word(p + 20) > 255 || (style & 65535) != 256 ||
                  ((style >> 16) & 255) > 80 || (style >> 24) > 100)) return -1;
  if (op == 4) {
   if (!n || n > 32) return -1;
   for (uint32_t j = 0; j < n; j++) {
    unsigned char ch = p[32 + j];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
          (ch >= '0' && ch <= '9') || ch == '-')) return -1;
   }
  }
  if (op == 8 && (n != 4 || size > 100)) return -1;
  if ((op == 6 || op == 7) && memchr(p + 32, '\n', n)) return -1;
  if (op == 2 || op == 6 || op == 7) {
   size_t t = 0;
   while (t < n) {
    size_t used;
    unsigned cp = utf8(p + 32 + t, n - t, &used);
    if (!used || !cp) return -1;
    t += used;
   }
  }
  work += (uint64_t)w * h * ((op == 3 || op == 5) ? 4 : 1);
  if (op == 2 || op == 6 || op == 7) work += (uint64_t)n * size * size;
  if (work > 40000000) return -1;
  at += 32 + n;
 }
 if (at != length) return -1;

 if (ensure_draw_buffers(r, count, length) < 0) return -1;
 memcpy(r->curr_bytes, data, length);

 /* Parse draw commands, tracking running language and pre-statting photo_* files. */
 char lang[33];
 memcpy(lang, r->language, sizeof lang);
 size_t curr_n = 0;
 at = 16;
 for (uint32_t i = 0; i < count; i++) {
  const unsigned char *p = r->curr_bytes + at;
  uint32_t op = word(p), n = word(p + 28);
  if (op == 4) {
   memcpy(lang, p + 32, n);
   lang[n] = 0;
   at += 32 + n;
   continue;
  }
  struct scene_cmd *cmd = &r->curr_cmds[curr_n++];
  memset(cmd, 0, sizeof *cmd);
  cmd->op = op;
  cmd->x = word(p + 4);
  cmd->y = word(p + 8);
  cmd->w = word(p + 12);
  cmd->h = word(p + 16);
  cmd->c = word(p + 20);
  cmd->style = word(p + 24);
  cmd->n = n;
  cmd->offset = at;
  uint64_t h = fnv1a_add(fnv1a_init(), p, (size_t)32 + n);
  if (op == 2 || op == 6 || op == 7) {
   memcpy(cmd->lang, lang, sizeof cmd->lang);
   h = fnv1a_add(h, cmd->lang, strlen(cmd->lang) + 1);
  } else if ((op == 3 || op == 5) && n >= 6 && memcmp(p + 32, "photo_", 6) == 0) {
   char name[90];
   memcpy(name, p + 32, n);
   memcpy(name + n, ".rgba", 6);
   cmd->is_photo = 1;
   stat_photo(r->images, r->images_gen, name, &cmd->psig);
   h = fnv1a_psig(h, &cmd->psig);
  }
  cmd->hash = h;
  at += 32 + n;
 }

 /* Exact unchanged-scene skip: avoid redrawing and swapping when nothing changed. */
 int same = r->has_prev && curr_n == r->prev_n;
 for (size_t i = 0; same && i < curr_n; i++) {
  if (!cmds_equal(r->prev_bytes, &r->prev_cmds[i], r->curr_bytes, &r->curr_cmds[i])) same = 0;
 }
 if (same && !r->gl_failed) {
  r->last_changed = 0;
  r->revision = word(data + 12);
  memcpy(r->language, lang, sizeof r->language);
  return 0;
 }

 r->last_changed = 1;

 /* Exact missingGlyphs accounting across ALL text commands in curr_cmds. */
 unsigned total_missing = 0;
 for (size_t i = 0; i < curr_n; i++) {
  struct scene_cmd *cmd = &r->curr_cmds[i];
  if (cmd->op != 2 && cmd->op != 6 && cmd->op != 7) continue;
  unsigned weight = (cmd->style >> 16) ? (cmd->style >> 16) : 400;
  unsigned size = cmd->style & 65535;
  const unsigned char *txt = r->curr_bytes + cmd->offset + 32;
  if (cmd->n <= 256) {
   struct shape_entry fb_shape;
   fb_shape.glyphs = NULL;
   const struct shape_entry *se = get_shape(r, txt, cmd->n, size, weight, cmd->lang, &fb_shape);
   if (!se) { free_temp_shapes(r->curr_cmds, curr_n); return -1; }
   cmd->missing = se->missing;
   if (cmd->op >= 6 && se->extent < 0) {
    free(fb_shape.glyphs);
    free_temp_shapes(r->curr_cmds, curr_n);
    return -1;
   }
   free(fb_shape.glyphs);
  } else {
   if (shape_run(r, txt, cmd->n, size, weight, cmd->lang,
                 &cmd->temp_glyphs, &cmd->temp_count, &cmd->temp_extent, &cmd->missing) < 0) {
    free_temp_shapes(r->curr_cmds, curr_n);
    return -1;
   }
   if (cmd->op >= 6 && cmd->temp_extent < 0) {
    free_temp_shapes(r->curr_cmds, curr_n);
    return -1;
   }
  }
  total_missing += cmd->missing;
 }

 r->has_prev = 0;
 r->drew = 1;

 uint64_t scene_t0 = now_ns();
 int gl_rc = r->gl ? draw_scene_gl(r, curr_n) : -2;
 if (gl_rc == -2 && r->gl) gl_fail(r);
 if (gl_rc < 0) {
  free_temp_shapes(r->curr_cmds, curr_n);
  return -1;
 }
 r->scene_sum_ns += now_ns() - scene_t0;
 gpu_report(r, 1);

 free_temp_shapes(r->curr_cmds, curr_n);
 r->revision = word(data + 12);
 memcpy(r->language, lang, sizeof r->language);
 r->missing = total_missing;

 struct scene_cmd *tmp_c = r->prev_cmds;
 r->prev_cmds = r->curr_cmds;
 r->curr_cmds = tmp_c;
 size_t tmp_cap = r->prev_cap;
 r->prev_cap = r->curr_cap;
 r->curr_cap = tmp_cap;
 r->prev_n = curr_n;

 unsigned char *tmp_b = r->prev_bytes;
 r->prev_bytes = r->curr_bytes;
 r->curr_bytes = tmp_b;
 size_t tmp_bcap = r->prev_bytes_cap;
 r->prev_bytes_cap = r->curr_bytes_cap;
 r->curr_bytes_cap = tmp_bcap;
 r->prev_bytes_len = length;

 r->has_prev = 1;
 return 0;
}
