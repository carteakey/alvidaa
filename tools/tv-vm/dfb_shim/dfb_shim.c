/* SPDX-License-Identifier: MIT
 * Tier 2 — Clean-room DirectFB 1.4/1.6/1.7 userspace shim (libdirectfb-1.4.so.0).
 *
 * Reuses backends/directfb-launcher/dfb_abi/include/directfb.h directly.
 * Renders 1920x1080 ARGB32 frames into an in-memory or mmap-backed framebuffer,
 * atomically writes 24-bit BMP snapshots on Flip() to DFB_SHIM_BMP, and reads
 * injected remote/keyboard events from DFB_SHIM_KEY_FILE.
 */
#define _POSIX_C_SOURCE 200809L

#include "directfb.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SHIM_DEFAULT_WIDTH  1920
#define SHIM_DEFAULT_HEIGHT 1080
#define SHIM_KEY_QUEUE_CAP  128

typedef struct {
    IDirectFBEventBuffer api;
    int                  is_input;
    long                 key_offset;
    DFBEvent             queue[SHIM_KEY_QUEUE_CAP];
    unsigned             q_head;
    unsigned             q_count;
} ShimEventBuffer;

typedef struct {
    IDirectFBSurface api;
    int              width;
    int              height;
    u32             *pixels;
    int              mmap_fd;
    size_t           mmap_len;
    u32              color;
    unsigned         frame_count;
    char             bmp_path[512];
} ShimSurface;

typedef struct {
    IDirectFBWindow api;
    ShimSurface    *surface;
    u8              opacity;
    DFBWindowOptions options;
    int             destroyed;
} ShimWindow;

typedef struct {
    IDirectFBDisplayLayer api;
    DFBDisplayLayerID     layer_id;
} ShimLayer;

typedef struct {
    IDirectFB api;
} ShimDFB;

static void put_le32(unsigned char *dst, u32 v) {
    dst[0] = (unsigned char)(v & 0xffu);
    dst[1] = (unsigned char)((v >> 8) & 0xffu);
    dst[2] = (unsigned char)((v >> 16) & 0xffu);
    dst[3] = (unsigned char)((v >> 24) & 0xffu);
}

static int write_bmp_snapshot(const ShimSurface *s) {
    if (!s || !s->pixels || !s->bmp_path[0]) {
        return 0;
    }
    char tmp_path[528];
    if (snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", s->bmp_path, (long)getpid()) >= (int)sizeof(tmp_path)) {
        return -1;
    }
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) {
        return -1;
    }

    u32 row_bytes = (u32)s->width * 3u;
    u32 pad_bytes = (4u - (row_bytes % 4u)) % 4u;
    u32 stride = row_bytes + pad_bytes;
    u32 pixel_bytes = stride * (u32)s->height;
    u32 file_size = 54u + pixel_bytes;

    unsigned char header[54];
    memset(header, 0, sizeof(header));
    header[0] = 'B';
    header[1] = 'M';
    put_le32(header + 2, file_size);
    put_le32(header + 10, 54u);
    put_le32(header + 14, 40u);
    put_le32(header + 18, (u32)s->width);
    put_le32(header + 22, (u32)s->height);
    header[26] = 1;
    header[28] = 24;
    put_le32(header + 34, pixel_bytes);

    int ok = (fwrite(header, 1, sizeof(header), fp) == sizeof(header));
    unsigned char *row = (unsigned char *)calloc(1, stride);
    if (!row) {
        fclose(fp);
        unlink(tmp_path);
        return -1;
    }

    for (int y = s->height - 1; y >= 0 && ok; --y) {
        const u32 *src = s->pixels + (size_t)y * (size_t)s->width;
        for (int x = 0; x < s->width; ++x) {
            u32 argb = src[x];
            row[x * 3 + 0] = (unsigned char)(argb & 0xffu);         /* B */
            row[x * 3 + 1] = (unsigned char)((argb >> 8) & 0xffu);  /* G */
            row[x * 3 + 2] = (unsigned char)((argb >> 16) & 0xffu); /* R */
        }
        if (fwrite(row, 1, stride, fp) != stride) {
            ok = 0;
        }
    }
    free(row);
    if (fclose(fp) != 0) {
        ok = 0;
    }
    if (!ok || rename(tmp_path, s->bmp_path) != 0) {
        unlink(tmp_path);
        return -1;
    }
    return 0;
}

/* ---- Key injection helpers ---- */

static DFBInputDeviceKeySymbol parse_key_symbol(const char *name) {
    if (!name) return (DFBInputDeviceKeySymbol)0;
    if (!strcmp(name, "up")) return DIKS_CURSOR_UP;
    if (!strcmp(name, "down")) return DIKS_CURSOR_DOWN;
    if (!strcmp(name, "left")) return DIKS_CURSOR_LEFT;
    if (!strcmp(name, "right")) return DIKS_CURSOR_RIGHT;
    if (!strcmp(name, "ok") || !strcmp(name, "select")) return DIKS_OK;
    if (!strcmp(name, "enter")) return DIKS_ENTER;
    if (!strcmp(name, "back")) return DIKS_BACK;
    if (!strcmp(name, "escape") || !strcmp(name, "esc")) return DIKS_ESCAPE;
    if (!strcmp(name, "exit")) return DIKS_EXIT;
    if (!strcmp(name, "home")) return DIKS_HOME;
    if (!strcmp(name, "menu")) return DIKS_MENU;
    if (!strcmp(name, "volume_up") || !strcmp(name, "vol_up")) return DIKS_VOLUME_UP;
    if (!strcmp(name, "volume_down") || !strcmp(name, "vol_down")) return DIKS_VOLUME_DOWN;
    if (!strcmp(name, "mute")) return DIKS_MUTE;
    if (!strcmp(name, "source")) return DIKS_SOURCE;
    if (!strcmp(name, "setup")) return DIKS_SETUP;
    return (DFBInputDeviceKeySymbol)0;
}

static void enqueue_event(ShimEventBuffer *eb, const DFBEvent *ev) {
    if (!eb || !ev || eb->q_count >= SHIM_KEY_QUEUE_CAP) {
        return;
    }
    unsigned idx = (eb->q_head + eb->q_count) % SHIM_KEY_QUEUE_CAP;
    eb->queue[idx] = *ev;
    eb->q_count++;
}

static void enqueue_key(ShimEventBuffer *eb, DFBInputDeviceKeySymbol sym, int down) {
    DFBEvent ev;
    memset(&ev, 0, sizeof(ev));
    if (eb->is_input) {
        ev.clazz = DFEC_INPUT;
        ev.input.type = down ? DIET_KEYPRESS : DIET_KEYRELEASE;
        ev.input.flags = (DFBInputEventFlags)(DIEF_KEYSYMBOL | DIEF_KEYCODE);
        ev.input.key_symbol = sym;
        ev.input.key_code = (int)sym;
    } else {
        ev.clazz = DFEC_WINDOW;
        ev.window.type = down ? DWET_KEYDOWN : DWET_KEYUP;
        ev.window.window_id = 1;
        ev.window.key_symbol = sym;
        ev.window.key_code = (int)sym;
    }
    enqueue_event(eb, &ev);
}

static void poll_key_file(ShimEventBuffer *eb) {
    const char *path = getenv("DFB_SHIM_KEY_FILE");
    if (!path || !path[0]) {
        return;
    }
    FILE *fp = fopen(path, "r");
    if (!fp) {
        return;
    }
    if (fseek(fp, eb->key_offset, SEEK_SET) != 0) {
        fclose(fp);
        return;
    }
    char line[128];
    while (fgets(line, sizeof(line), fp) != NULL) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || isspace((unsigned char)line[len - 1]))) {
            line[--len] = '\0';
        }
        if (len == 0 || line[0] == '#') {
            continue;
        }
        if (!strcmp(line, "close") || !strcmp(line, "lostfocus") || !strcmp(line, "destroyed")) {
            DFBEvent ev;
            memset(&ev, 0, sizeof(ev));
            ev.clazz = DFEC_WINDOW;
            ev.window.window_id = 1;
            ev.window.type = !strcmp(line, "close")
                                 ? DWET_CLOSE
                                 : (!strcmp(line, "destroyed") ? DWET_DESTROYED : DWET_LOSTFOCUS);
            enqueue_event(eb, &ev);
            continue;
        }
        char verb[32] = {0};
        char key[64] = {0};
        if (sscanf(line, "%31s %63s", verb, key) == 2) {
            DFBInputDeviceKeySymbol sym = parse_key_symbol(key);
            if (sym) {
                if (!strcmp(verb, "tap")) {
                    enqueue_key(eb, sym, 1);
                    enqueue_key(eb, sym, 0);
                } else if (!strcmp(verb, "press") || !strcmp(verb, "down")) {
                    enqueue_key(eb, sym, 1);
                } else if (!strcmp(verb, "release") || !strcmp(verb, "up")) {
                    enqueue_key(eb, sym, 0);
                }
            }
        } else {
            DFBInputDeviceKeySymbol sym = parse_key_symbol(line);
            if (sym) {
                enqueue_key(eb, sym, 1);
                enqueue_key(eb, sym, 0);
            }
        }
    }
    long pos = ftell(fp);
    if (pos >= 0) {
        eb->key_offset = pos;
    }
    fclose(fp);
}

/* ---- IDirectFBEventBuffer ---- */

static DFBResult eb_release(IDirectFBEventBuffer *thiz) {
    free(thiz);
    return DFB_OK;
}

static DFBResult eb_get_event(IDirectFBEventBuffer *thiz, DFBEvent *event) {
    if (!thiz || !event) return DFB_INVARG;
    ShimEventBuffer *eb = (ShimEventBuffer *)thiz;
    if (eb->q_count == 0) {
        poll_key_file(eb);
    }
    if (eb->q_count == 0) {
        return DFB_BUFFEREMPTY;
    }
    *event = eb->queue[eb->q_head];
    eb->q_head = (eb->q_head + 1u) % SHIM_KEY_QUEUE_CAP;
    eb->q_count--;
    return DFB_OK;
}

/* ---- IDirectFBSurface ---- */

static DFBResult surface_release(IDirectFBSurface *thiz) {
    if (!thiz) return DFB_INVARG;
    ShimSurface *s = (ShimSurface *)thiz;
    if (s->mmap_fd >= 0) {
        if (s->pixels && s->pixels != MAP_FAILED) {
            munmap(s->pixels, s->mmap_len);
        }
        close(s->mmap_fd);
    } else {
        free(s->pixels);
    }
    free(s);
    return DFB_OK;
}

static DFBResult surface_get_size(IDirectFBSurface *thiz, int *ret_width, int *ret_height) {
    if (!thiz || !ret_width || !ret_height) return DFB_INVARG;
    ShimSurface *s = (ShimSurface *)thiz;
    *ret_width = s->width;
    *ret_height = s->height;
    return DFB_OK;
}

static DFBResult surface_get_pixel_format(IDirectFBSurface *thiz, DFBSurfacePixelFormat *ret_format) {
    if (!thiz || !ret_format) return DFB_INVARG;
    *ret_format = DSPF_ARGB;
    return DFB_OK;
}

static DFBResult surface_lock(IDirectFBSurface *thiz, DFBSurfaceLockFlags flags, void **ret_ptr, int *ret_pitch) {
    (void)flags;
    if (!thiz || !ret_ptr || !ret_pitch) return DFB_INVARG;
    ShimSurface *s = (ShimSurface *)thiz;
    *ret_ptr = s->pixels;
    *ret_pitch = s->width * 4;
    return DFB_OK;
}

static DFBResult surface_unlock(IDirectFBSurface *thiz) {
    if (!thiz) return DFB_INVARG;
    return DFB_OK;
}

static DFBResult surface_flip(IDirectFBSurface *thiz, const DFBRegion *region, DFBSurfaceFlipFlags flags) {
    (void)region;
    (void)flags;
    if (!thiz) return DFB_INVARG;
    ShimSurface *s = (ShimSurface *)thiz;
    s->frame_count++;
    if (write_bmp_snapshot(s) != 0) {
        return DFB_FAILURE;
    }
    return DFB_OK;
}

static DFBResult surface_set_color(IDirectFBSurface *thiz, u8 r, u8 g, u8 b, u8 a) {
    if (!thiz) return DFB_INVARG;
    ShimSurface *s = (ShimSurface *)thiz;
    s->color = ((u32)a << 24) | ((u32)r << 16) | ((u32)g << 8) | (u32)b;
    return DFB_OK;
}

static DFBResult surface_clear(IDirectFBSurface *thiz, u8 r, u8 g, u8 b, u8 a) {
    if (!thiz) return DFB_INVARG;
    ShimSurface *s = (ShimSurface *)thiz;
    u32 col = ((u32)a << 24) | ((u32)r << 16) | ((u32)g << 8) | (u32)b;
    s->color = col;
    size_t total = (size_t)s->width * (size_t)s->height;
    for (size_t i = 0; i < total; ++i) {
        s->pixels[i] = col;
    }
    return DFB_OK;
}

static DFBResult surface_set_drawing_flags(IDirectFBSurface *thiz, DFBSurfaceDrawingFlags flags) {
    (void)flags;
    return thiz ? DFB_OK : DFB_INVARG;
}

static DFBResult surface_fill_rect(IDirectFBSurface *thiz, int x, int y, int w, int h) {
    if (!thiz || w <= 0 || h <= 0) return DFB_INVARG;
    ShimSurface *s = (ShimSurface *)thiz;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > s->width ? s->width : x + w;
    int y1 = y + h > s->height ? s->height : y + h;
    for (int row = y0; row < y1; ++row) {
        u32 *dst = s->pixels + (size_t)row * (size_t)s->width;
        for (int col = x0; col < x1; ++col) {
            dst[col] = s->color;
        }
    }
    return DFB_OK;
}

static DFBResult surface_fill_rects(IDirectFBSurface *thiz, const DFBRectangle *rects, unsigned int num) {
    if (!thiz || (!rects && num > 0)) return DFB_INVARG;
    for (unsigned int i = 0; i < num; ++i) {
        DFBResult r = surface_fill_rect(thiz, rects[i].x, rects[i].y, rects[i].w, rects[i].h);
        if (r != DFB_OK) return r;
    }
    return DFB_OK;
}

/* ---- IDirectFBWindow ---- */

static DFBResult win_release(IDirectFBWindow *thiz) {
    free(thiz);
    return DFB_OK;
}

static DFBResult win_destroy(IDirectFBWindow *thiz) {
    if (!thiz) return DFB_INVARG;
    ((ShimWindow *)thiz)->destroyed = 1;
    return DFB_OK;
}

static DFBResult win_get_surface(IDirectFBWindow *thiz, IDirectFBSurface **ret_surface) {
    if (!thiz || !ret_surface) return DFB_INVARG;
    ShimWindow *w = (ShimWindow *)thiz;
    *ret_surface = &w->surface->api;
    return DFB_OK;
}

static DFBResult win_create_event_buffer(IDirectFBWindow *thiz, IDirectFBEventBuffer **ret_buffer) {
    if (!thiz || !ret_buffer) return DFB_INVARG;
    ShimEventBuffer *eb = (ShimEventBuffer *)calloc(1, sizeof(*eb));
    if (!eb) return DFB_FAILURE;
    eb->api.Release = eb_release;
    eb->api.GetEvent = eb_get_event;
    eb->is_input = 0;
    *ret_buffer = &eb->api;
    return DFB_OK;
}

static DFBResult win_set_options(IDirectFBWindow *thiz, DFBWindowOptions options) {
    if (!thiz) return DFB_INVARG;
    ((ShimWindow *)thiz)->options = options;
    return DFB_OK;
}

static DFBResult win_set_opacity(IDirectFBWindow *thiz, u8 opacity) {
    if (!thiz) return DFB_INVARG;
    ((ShimWindow *)thiz)->opacity = opacity;
    return DFB_OK;
}

static DFBResult win_get_opacity(IDirectFBWindow *thiz, u8 *ret_opacity) {
    if (!thiz || !ret_opacity) return DFB_INVARG;
    *ret_opacity = ((ShimWindow *)thiz)->opacity;
    return DFB_OK;
}

static DFBResult win_request_focus(IDirectFBWindow *thiz) {
    return thiz ? DFB_OK : DFB_INVARG;
}

/* ---- IDirectFBDisplayLayer ---- */

static DFBResult layer_release(IDirectFBDisplayLayer *thiz) {
    free(thiz);
    return DFB_OK;
}

static DFBResult layer_create_window(
    IDirectFBDisplayLayer *thiz,
    const DFBWindowDescription *desc,
    IDirectFBWindow **ret_window
) {
    if (!thiz || !desc || !ret_window) return DFB_INVARG;
    int width = (desc->flags & DWDESC_WIDTH) && desc->width > 0 ? desc->width : SHIM_DEFAULT_WIDTH;
    int height = (desc->flags & DWDESC_HEIGHT) && desc->height > 0 ? desc->height : SHIM_DEFAULT_HEIGHT;
    if (width > 3840 || height > 2160) return DFB_INVARG;

    ShimSurface *s = (ShimSurface *)calloc(1, sizeof(*s));
    ShimWindow *w = (ShimWindow *)calloc(1, sizeof(*w));
    if (!s || !w) {
        free(s);
        free(w);
        return DFB_FAILURE;
    }

    s->width = width;
    s->height = height;
    s->mmap_fd = -1;
    s->mmap_len = (size_t)width * (size_t)height * sizeof(u32);

    const char *mmap_path = getenv("DFB_SHIM_MMAP");
    if (mmap_path && mmap_path[0]) {
        int fd = open(mmap_path, O_RDWR | O_CREAT, 0644);
        if (fd >= 0 && ftruncate(fd, (off_t)s->mmap_len) == 0) {
            void *ptr = mmap(NULL, s->mmap_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (ptr != MAP_FAILED) {
                s->pixels = (u32 *)ptr;
                s->mmap_fd = fd;
            } else {
                close(fd);
            }
        } else if (fd >= 0) {
            close(fd);
        }
    }
    if (!s->pixels) {
        s->pixels = (u32 *)calloc((size_t)width * (size_t)height, sizeof(u32));
        if (!s->pixels) {
            free(s);
            free(w);
            return DFB_FAILURE;
        }
    }

    const char *bmp_env = getenv("DFB_SHIM_BMP");
    if (bmp_env && bmp_env[0]) {
        snprintf(s->bmp_path, sizeof(s->bmp_path), "%s", bmp_env);
    } else {
        snprintf(s->bmp_path, sizeof(s->bmp_path), "/tmp/alvidaa-dfb-frame.bmp");
    }

    s->api.Release = surface_release;
    s->api.GetSize = surface_get_size;
    s->api.GetPixelFormat = surface_get_pixel_format;
    s->api.Lock = surface_lock;
    s->api.Unlock = surface_unlock;
    s->api.Flip = surface_flip;
    s->api.Clear = surface_clear;
    s->api.SetColor = surface_set_color;
    s->api.SetDrawingFlags = surface_set_drawing_flags;
    s->api.FillRectangle = surface_fill_rect;
    s->api.FillRectangles = surface_fill_rects;

    w->surface = s;
    w->opacity = 0; /* Stock DirectFB windows start hidden (opacity=0), verified by window.c */
    w->options = (desc->flags & DWDESC_OPTIONS) ? desc->options : DWOP_NONE;
    w->api.Release = win_release;
    w->api.Destroy = win_destroy;
    w->api.GetSurface = win_get_surface;
    w->api.CreateEventBuffer = win_create_event_buffer;
    w->api.SetOptions = win_set_options;
    w->api.SetOpacity = win_set_opacity;
    w->api.GetOpacity = win_get_opacity;
    w->api.RequestFocus = win_request_focus;

    *ret_window = &w->api;
    return DFB_OK;
}

/* ---- IDirectFB ---- */

static DFBResult dfb_release(IDirectFB *thiz) {
    free(thiz);
    return DFB_OK;
}

static DFBResult dfb_get_display_layer(
    IDirectFB *thiz,
    DFBDisplayLayerID layer_id,
    IDirectFBDisplayLayer **ret_interface
) {
    if (!thiz || !ret_interface) return DFB_INVARG;
    ShimLayer *l = (ShimLayer *)calloc(1, sizeof(*l));
    if (!l) return DFB_FAILURE;
    l->layer_id = layer_id;
    l->api.Release = layer_release;
    l->api.CreateWindow = layer_create_window;
    *ret_interface = &l->api;
    return DFB_OK;
}

static DFBResult dfb_create_input_event_buffer(
    IDirectFB *thiz,
    DFBInputDeviceCapabilities caps,
    DFBBoolean global,
    IDirectFBEventBuffer **ret_buffer
) {
    (void)caps;
    (void)global;
    if (!thiz || !ret_buffer) return DFB_INVARG;
    ShimEventBuffer *eb = (ShimEventBuffer *)calloc(1, sizeof(*eb));
    if (!eb) return DFB_FAILURE;
    eb->api.Release = eb_release;
    eb->api.GetEvent = eb_get_event;
    eb->is_input = 1;
    *ret_buffer = &eb->api;
    return DFB_OK;
}

/* ---- Exported DirectFB C entry points ---- */

DFBResult DirectFBInit(int *argc, char ***argv) {
    (void)argc;
    (void)argv;
    return DFB_OK;
}

DFBResult DirectFBSetOption(const char *name, const char *value) {
    (void)name;
    (void)value;
    return DFB_OK;
}

DFBResult DirectFBCreate(IDirectFB **ret_interface) {
    if (!ret_interface) return DFB_INVARG;
    ShimDFB *d = (ShimDFB *)calloc(1, sizeof(*d));
    if (!d) return DFB_FAILURE;
    d->api.Release = dfb_release;
    d->api.GetDisplayLayer = dfb_get_display_layer;
    d->api.CreateInputEventBuffer = dfb_create_input_event_buffer;
    *ret_interface = &d->api;
    return DFB_OK;
}
