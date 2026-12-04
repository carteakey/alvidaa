#ifndef ARCGLASS_HOME_LOAD_ASSETS_H
#define ARCGLASS_HOME_LOAD_ASSETS_H

#include "catalog.h"

typedef struct {
    ag_home_catalog catalog;
    ag_home_texture textures[AG_HOME_MAX_TEXTURES];
    size_t texture_count, bytes;
} ag_home_loaded_assets;

/* Load only fixed catalog.txt and its bounded direct-basename raw RGBA files.
 * No codecs, GPU, vendor modules, or network. The caller establishes trust,
 * hashes and ownership of the bundle; this function checks file type, bounds
 * and read consistency, and accepts no symlink as the final directory/file.
 * Failure frees partial allocations and leaves out unchanged. Callers release
 * a prior successful load before reusing out; an uninitialized output is fine.
 * CPU buffers may be released immediately after renderer_prepare has copied them. */
bool ag_home_assets_load(const char *absolute_directory, ag_home_loaded_assets *out,
                        char *error, size_t error_size);
/* Explicit lossless RGB wallpaper profile: twelve catalogue textures, with the
 * first three opaque RGB backgrounds and nine shared, unchanged RGBA assets.
 * Format/geometry admission is not proof of driver physical allocation sizes. */
bool ag_home_wallpaper_profile(const ag_home_catalog *catalog);
/* Full initial twelve-texture profile with the same exact wallpaper identity
 * admission. Used before any renderer exists, including preference restoration. */
bool ag_home_wallpaper_bundle_load(const char *absolute_directory,
    const char *expected_id, ag_home_loaded_assets *out, char *error, size_t error_size);
/* Loads ONLY the three background files after exact wallpaper.id and catalogue
 * compatibility checks against a parsed, immutable profile reference. Candidate
 * static files are never consumed or replaced: existing artwork stays active.
 * out.texture_count==3; out.catalog still describes the full twelve-slot scene.
 * The expected ID is a bounded identifier, never used to form a pathname.
 * Failure frees partial allocations and leaves out unchanged. */
bool ag_home_wallpaper_assets_load(const char *absolute_directory,
    const char *expected_id, const ag_home_catalog *reference,
    ag_home_loaded_assets *out, char *error, size_t error_size);
/* A single prepared1280x720 RGB gallery page. The caller frees out->rgba after
 * successful GPU upload. Exact-size, regular-file and read-stability checks
 * apply; failure leaves out unchanged. No codecs or implicit image resizing. */
bool ag_home_wallpaper_page_load(const char *absolute_directory,
    const char *page_basename, ag_home_texture *out, char *error, size_t error_size);
/* Valid only for a zeroed structure or one returned by successful load.
 * Safe to repeat: releases owned CPU buffers and zeroes the entire structure. */
void ag_home_assets_release(ag_home_loaded_assets *loaded);

#endif
