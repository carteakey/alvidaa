#ifndef ARCGLASS_HOME_CATALOG_H
#define ARCGLASS_HOME_CATALOG_H
#include "scene.h"

#define AG_HOME_CATALOG_BYTES 65536
typedef struct {
    char name[128];
    uint32_t width, height;
    ag_home_pixel_format format; /* Zero retains legacy RGBA8 metadata. */
} ag_home_catalog_texture;
typedef struct {
    ag_home_scene_assets assets;
    ag_home_catalog_texture textures[AG_HOME_MAX_TEXTURES];
    size_t texture_count, texture_bytes;
} ag_home_catalog;

/* Parse bounded ASCII metadata only. No files, image decoding or platform calls.
 * All bindings are mandatory and unique; textures must precede bindings.
 * Failure leaves the caller's output unchanged. */
bool ag_home_catalog_parse(const char *data, size_t bytes, ag_home_catalog *out,
                          char *error, size_t error_size);
#endif
