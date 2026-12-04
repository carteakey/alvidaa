#ifndef AG_HOME_MODAL_PAINT_H
#define AG_HOME_MODAL_PAINT_H
#include "source-picker.h"
/* Immutable build-time font coverage. Alpha cells, top row first. Unicode
 * scalars outside this atlas use U+FFFD; original catalog text is retained.
 * This small bitmap path does not perform complex-script shaping or bidi. */
typedef struct {
 unsigned width,height,cell_width,cell_height,columns,count;
 const uint32_t *codepoints;
 const float *advances;
 const unsigned char *alpha;
} ag_home_modal_font;
typedef struct {
 ag_home_source_view sources;
 bool recovery;
 bool source_refresh_failed;
 unsigned notice; /* 1 unsaved,2 unsynced,3 unavailable,4 failed,5 uncertain,6 busy. */
 ag_home_source_feedback recovery_feedback;
} ag_home_modal_content;
/* Worker-only CPU rendering into caller-owned1280x720 RGB8. Background must
 * be a validated, opaque RGB8 image; no decoding, I/O, GPU or native calls.
 * Failures leave pixels untouched. Content excludes hover so ordinary arrows
 * need neither CPU repaint nor texture upload. Output uses existing slot12. */
bool ag_home_modal_font_valid(const ag_home_modal_font *font);
bool ag_home_modal_content_equal(const ag_home_modal_content *a,const ag_home_modal_content *b);
bool ag_home_modal_paint(const ag_home_modal_content *content,const ag_home_modal_font *font,
 const ag_home_texture *background,unsigned char *rgb,size_t bytes);
/* Appends owned modal quads to a complete Home frame atomically. Slot12 must
 * already contain exactly this content. Selection/confirmation hover is GPU
 * scale/tint only. Retains the64-quad/32MiB/16-texture renderer contracts. */
bool ag_home_modal_quads(const ag_home_modal_content *content,bool watch_selected,
 unsigned texture_index,ag_home_quad *quads,size_t capacity,size_t *count);
#endif
