#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host GLES3 pbuffer test and benchmark suite for fmtv/gl_raster.c + fmtv/raster.c."""

import argparse
import json
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent

TEST_HARNESS_CPP = r'''
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <zlib.h>

#include "alvidaa/shell.hpp"

extern "C" {
#include "fmtv/raster.h"
#include "fmtv/gl_raster.h"

struct fmtv_raster_stats {
    size_t shape_bytes;
    unsigned shape_entries;
    int last_changed;
};
void fmtv_raster_test_stats(const struct fmtv_raster *r, struct fmtv_raster_stats *out);
}

static constexpr size_t FRAME_W = 1920;
static constexpr size_t FRAME_H = 1080;
static constexpr size_t PIXEL_COUNT = FRAME_W * FRAME_H;
static constexpr size_t FRAME_BYTES = PIXEL_COUNT * sizeof(uint32_t);

struct SceneBuilder {
    std::vector<unsigned char> buf;
    uint32_t count = 0;

    SceneBuilder() {
        buf.resize(16, 0);
        memcpy(buf.data(), "FMTV2", 5);
    }

    void push_u32(uint32_t v) {
        buf.push_back(static_cast<unsigned char>(v & 255u));
        buf.push_back(static_cast<unsigned char>((v >> 8) & 255u));
        buf.push_back(static_cast<unsigned char>((v >> 16) & 255u));
        buf.push_back(static_cast<unsigned char>((v >> 24) & 255u));
    }

    void add(uint32_t op, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
             uint32_t color, uint32_t style, const void *payload, uint32_t n) {
        push_u32(op);
        push_u32(x);
        push_u32(y);
        push_u32(w);
        push_u32(h);
        push_u32(color);
        push_u32(style);
        push_u32(n);
        if (n) {
            const unsigned char *p = static_cast<const unsigned char *>(payload);
            buf.insert(buf.end(), p, p + n);
        }
        count++;
    }

    void rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t c, uint32_t r = 0) {
        add(1, x, y, w, h, c, r, nullptr, 0);
    }

    void grad(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
              uint32_t top, uint32_t bot, uint32_t r = 0) {
        unsigned char p[4] = {
            static_cast<unsigned char>(bot & 255u),
            static_cast<unsigned char>((bot >> 8) & 255u),
            static_cast<unsigned char>((bot >> 16) & 255u),
            static_cast<unsigned char>((bot >> 24) & 255u),
        };
        add(8, x, y, w, h, top, r, p, 4);
    }

    void text(uint32_t op, const std::string &s, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
              uint32_t c, uint32_t size, uint32_t weight = 400) {
        add(op, x, y, w, h, c, (size & 65535u) | (weight << 16), s.data(), static_cast<uint32_t>(s.size()));
    }

    void lang(const std::string &l) {
        add(4, 0, 0, 1, 1, 0, 0, l.data(), static_cast<uint32_t>(l.size()));
    }

    void image(const std::string &key, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
               uint32_t tint = 0, uint32_t style = 0) {
        add(3, x, y, w, h, tint, style, key.data(), static_cast<uint32_t>(key.size()));
    }

    void anim_photo(const std::string &key, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t fade, uint32_t zoom, uint32_t pan) {
        uint32_t style = 256u | ((zoom & 255u) << 16) | ((pan & 255u) << 24);
        add(5, x, y, w, h, fade, style, key.data(), static_cast<uint32_t>(key.size()));
    }

    void finish(uint32_t rev) {
        for (int i = 0; i < 4; i++) {
            buf[8 + i] = static_cast<unsigned char>((count >> (8 * i)) & 255u);
            buf[12 + i] = static_cast<unsigned char>((rev >> (8 * i)) & 255u);
        }
    }
};

static void write_raw_file(int dirfd, const char *name, const unsigned char *data, size_t size) {
    int fd = openat(dirfd, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    assert(fd >= 0);
    size_t written = 0;
    while (written < size) {
        ssize_t r = write(fd, data + written, size - written);
        assert(r > 0);
        written += static_cast<size_t>(r);
    }
    close(fd);
}

static void write_fra1_solid(int dirfd, const char *name, uint32_t w, uint32_t h, uint32_t argb) {
    std::vector<unsigned char> data(12 + static_cast<size_t>(w) * h * 4);
    memcpy(data.data(), "FRA1", 4);
    for (int i = 0; i < 4; i++) {
        data[4 + i] = static_cast<unsigned char>((w >> (8 * i)) & 255u);
        data[8 + i] = static_cast<unsigned char>((h >> (8 * i)) & 255u);
    }
    unsigned char *px = data.data() + 12;
    for (size_t i = 0; i < static_cast<size_t>(w) * h; i++) {
        px[i * 4 + 0] = static_cast<unsigned char>(argb & 255u);
        px[i * 4 + 1] = static_cast<unsigned char>((argb >> 8) & 255u);
        px[i * 4 + 2] = static_cast<unsigned char>((argb >> 16) & 255u);
        px[i * 4 + 3] = static_cast<unsigned char>((argb >> 24) & 255u);
    }
    write_raw_file(dirfd, name, data.data(), data.size());
}

static void write_fra2_solid(int dirfd, const char *name, uint32_t w, uint32_t h, uint32_t argb,
                             uint32_t header_w = 0, uint32_t header_h = 0) {
    size_t raw_len = static_cast<size_t>(w) * h * 4;
    std::vector<unsigned char> raw(raw_len);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; i++) {
        raw[i * 4 + 0] = static_cast<unsigned char>(argb & 255u);
        raw[i * 4 + 1] = static_cast<unsigned char>((argb >> 8) & 255u);
        raw[i * 4 + 2] = static_cast<unsigned char>((argb >> 16) & 255u);
        raw[i * 4 + 3] = static_cast<unsigned char>((argb >> 24) & 255u);
    }
    uLongf cmp_cap = compressBound(static_cast<uLong>(raw_len));
    std::vector<unsigned char> data(12 + cmp_cap);
    uLongf cmp_len = cmp_cap;
    assert(compress2(data.data() + 12, &cmp_len, raw.data(), static_cast<uLong>(raw_len), Z_BEST_COMPRESSION) == Z_OK);
    data.resize(12 + cmp_len);
    uint32_t hw = header_w ? header_w : w;
    uint32_t hh = header_h ? header_h : h;
    memcpy(data.data(), "FRA2", 4);
    for (int i = 0; i < 4; i++) {
        data[4 + i] = static_cast<unsigned char>((hw >> (8 * i)) & 255u);
        data[8 + i] = static_cast<unsigned char>((hh >> (8 * i)) & 255u);
    }
    write_raw_file(dirfd, name, data.data(), data.size());
}

static void write_fra1_pattern(int dirfd, const char *name, uint32_t w, uint32_t h, uint32_t seed) {
    std::vector<unsigned char> data(12 + static_cast<size_t>(w) * h * 4);
    memcpy(data.data(), "FRA1", 4);
    for (int i = 0; i < 4; i++) {
        data[4 + i] = static_cast<unsigned char>((w >> (8 * i)) & 255u);
        data[8 + i] = static_cast<unsigned char>((h >> (8 * i)) & 255u);
    }
    unsigned char *px = data.data() + 12;
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            uint8_t r = static_cast<uint8_t>((x * 7 + seed * 31) & 255u);
            uint8_t g = static_cast<uint8_t>((y * 11 + seed * 53) & 255u);
            uint8_t b = static_cast<uint8_t>(((x ^ y) * 5 + seed * 17) & 255u);
            uint8_t a = (x < 4 || y < 4 || x >= w - 4 || y >= h - 4) ? 0u : ((x + y + seed) % 5 == 0 ? 180u : 255u);
            px[idx + 0] = b;
            px[idx + 1] = g;
            px[idx + 2] = r;
            px[idx + 3] = a;
        }
    }
    int fd = openat(dirfd, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    assert(fd >= 0);
    size_t written = 0;
    while (written < data.size()) {
        ssize_t r = write(fd, data.data() + written, data.size() - written);
        assert(r > 0);
        written += static_cast<size_t>(r);
    }
    close(fd);
}

static inline uint32_t px_at(const uint32_t *fb, int x, int y) {
    return fb[static_cast<size_t>(y) * FRAME_W + static_cast<size_t>(x)];
}

static int ch_diff(uint32_t a, uint32_t b) {
    int m = 0;
    for (int s = 0; s < 32; s += 8) {
        int d = abs(static_cast<int>((a >> s) & 255u) - static_cast<int>((b >> s) & 255u));
        if (d > m) m = d;
    }
    return m;
}

static std::string read_file(const char *path) {
    std::ifstream f(path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

/* ---- 1. Rendering correctness: 9-slice rounded AA, gradients, blend-off, atlas padding, text ---- */
static void run_rendering_tests(const char *assets_path, const char *img_path) {
    int assets_fd = open(assets_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int img_fd = open(img_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets_fd >= 0 && img_fd >= 0);

    // Adjacent contrasting solid icons to verify 1-pixel duplicated clamp border prevents atlas bleed.
    write_fra1_solid(img_fd, "photo_red.rgba", 64, 64, 0xffff0000u);
    write_fra1_solid(img_fd, "photo_green.rgba", 64, 64, 0xff00ff00u);
    write_fra1_solid(img_fd, "photo_blue.rgba", 64, 64, 0xff0000ffu);
    write_fra2_solid(img_fd, "photo_fra2.rgba", 64, 64, 0xff33aaeeu);
    write_fra2_solid(img_fd, "photo_fra2_mismatch.rgba", 32, 32, 0xffffffffu, 64, 64);
    write_fra2_solid(img_fd, "photo_fra2_oversize.rgba", 16, 16, 0xffffffffu, 1921, 16);
    {
        const unsigned char corrupt[] = {'F','R','A','2', 16,0,0,0, 16,0,0,0, 0xde,0xad,0xbe,0xef};
        write_raw_file(img_fd, "photo_fra2_corrupt.rgba", corrupt, sizeof(corrupt));
    }
    write_fra1_pattern(img_fd, "photo_alpha.rgba", 160, 120, 7);
    write_fra1_solid(img_fd, "photo_kb.rgba", 320, 180, 0xff2266aau);

    struct fmtv_raster *r = fmtv_raster_open_fd(assets_fd);
    assert(r);
    assert(fmtv_raster_images(r, img_fd) == 0);
    fmtv_raster_attach_pbuffer(r);

    // 1a. Solid opaque rect (blend=0), semi-transparent overlay (blend=1), vertical gradient,
    //     and 9-slice smooth AA rounded rect + clamped radius.
    {
        SceneBuilder b;
        b.rect(0, 0, 1920, 1080, 0xff102030u, 0);
        // Semi-transparent white over 0xff102030 at alpha 128 (~50%)
        b.rect(100, 100, 200, 100, 0x80ffffffu, 0);
        // Opaque gradient top red -> bottom blue
        b.grad(400, 100, 200, 200, 0xffff0000u, 0xff0000ffu, 0);
        // 9-slice rounded rect r=32 with bright white over dark bg
        b.rect(700, 100, 300, 200, 0xffffffffu, 32);
        // Clamped radius pill (w=60, h=40, r=50 -> clamped to 20)
        b.grad(1100, 100, 60, 40, 0xff00ff88u, 0xff0088ffu, 50);
        b.finish(1);
        assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);

        const uint32_t *fb = fmtv_raster_host_pixels(r);
        assert(fb != nullptr);
        // Background exact
        assert(px_at(fb, 10, 10) == 0xff102030u);
        // Alpha-blended white over 0xff102030 -> R ~ (255*128 + 16*127)/255 = 136
        uint32_t blended = px_at(fb, 150, 150);
        assert(ch_diff(blended, 0xff889098u) <= 2);
        // Gradient top, mid, bottom
        assert(ch_diff(px_at(fb, 500, 100), 0xffff0000u) <= 3);
        assert(ch_diff(px_at(fb, 500, 200), 0xff800080u) <= 4);
        assert(ch_diff(px_at(fb, 500, 299), 0xff0000ffu) <= 3);
        // 9-slice rounded rect: outside corner (700,100) untouched dark bg
        assert(px_at(fb, 700, 100) == 0xff102030u);
        assert(px_at(fb, 999, 100) == 0xff102030u);
        assert(px_at(fb, 700, 299) == 0xff102030u);
        assert(px_at(fb, 999, 299) == 0xff102030u);
        // Interior of rounded rect is pure white
        assert(px_at(fb, 850, 200) == 0xffffffffu);
        assert(px_at(fb, 732, 101) == 0xffffffffu);
        assert(px_at(fb, 701, 132) == 0xffffffffu);
        // Smooth AA along top-left arc: find at least one anti-aliased intermediate pixel in the 32x32 corner
        int aa_pixels = 0;
        for (int dy = 0; dy < 32; dy++) {
            for (int dx = 0; dx < 32; dx++) {
                uint32_t c = px_at(fb, 700 + dx, 100 + dy);
                if (c != 0xff102030u && c != 0xffffffffu) aa_pixels++;
            }
        }
        assert(aa_pixels >= 10);
        // Clamped pill center is green/blue gradient, corner is background
        assert(px_at(fb, 1100, 100) == 0xff102030u);
        assert(ch_diff(px_at(fb, 1130, 120), 0xff00c4c4u) <= 8);
    }

    // 1b. Image atlas 1-px duplicated clamp border (zero neighbor bleed under bilinear scaling),
    //     tinted image, rounded image (lazy PROG_IMAGE_ROUNDED), and Ken Burns op==5.
    {
        SceneBuilder b;
        b.rect(0, 0, 1920, 1080, 0xff000000u, 0);
        // Scale 64x64 solid red/green/blue icons up to 160x160; if atlas lacked clamp border,
        // bilinear filtering at borders would bleed adjacent red/green/blue or transparent black.
        b.image("photo_red", 50, 50, 160, 160, 0, 0);
        b.image("photo_green", 250, 50, 160, 160, 0, 0);
        b.image("photo_blue", 450, 50, 160, 160, 0, 0);
        // Tinted image: photo_red alpha=255 tinted to yellow (0xffffff00)
        b.image("photo_red", 650, 50, 100, 100, 0xffffff00u, 0);
        // Rounded image (r=24, cover=256)
        b.image("photo_green", 800, 50, 160, 160, 0, 256u | 24u);
        // Ken Burns op==5 with 50% fade
        b.anim_photo("photo_kb", 1000, 50, 320, 180, 128, 20, 50);
        // Alpha pattern contain
        b.image("photo_alpha", 50, 300, 320, 120, 0, 0);
        // Valid FRA2 compressed asset
        b.image("photo_fra2", 450, 300, 120, 120, 0, 0);
        b.finish(2);
        assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);

        const uint32_t *fb = fmtv_raster_host_pixels(r);
        // Check EVERY pixel including the outermost 1px edge of scaled photo_red/green/blue: zero bleed!
        for (int y = 50; y < 210; y++) {
            for (int x = 50; x < 210; x++) assert(px_at(fb, x, y) == 0xffff0000u);
            for (int x = 250; x < 410; x++) assert(px_at(fb, x, y) == 0xff00ff00u);
            for (int x = 450; x < 610; x++) assert(px_at(fb, x, y) == 0xff0000ffu);
        }
        // Tinted solid image -> pure yellow
        assert(px_at(fb, 700, 100) == 0xffffff00u);
        // Rounded green image -> corner is black, center is green, arc has AA pixels
        assert(px_at(fb, 800, 50) == 0xff000000u);
        assert(px_at(fb, 880, 130) == 0xff00ff00u);
        // Ken Burns 50% fade of 0xff2266aa over black -> ~0xff113355
        assert(ch_diff(px_at(fb, 1160, 140), 0xff113355u) <= 2);
        // Contain letterboxing of 160x120 inside 320x120 -> centered at x=[130..290], left bar stays black
        assert(px_at(fb, 60, 360) == 0xff000000u);
        assert(px_at(fb, 210, 360) != 0xff000000u);
        // Valid FRA2 renders exact straight-alpha pixels.
        assert(px_at(fb, 510, 360) == 0xff33aaeeu);
    }

    // 1b2. Malformed FRA2 files (decompressed size mismatch, oversized header, corrupt zlib) must
    //      be rejected cleanly without crashing, leaking, or poisoning subsequent draws.
    {
        const char *bad_names[] = {"photo_fra2_mismatch", "photo_fra2_oversize", "photo_fra2_corrupt"};
        for (uint32_t i = 0; i < 3; i++) {
            SceneBuilder b;
            b.rect(0, 0, 1920, 1080, 0xff000000u, 0);
            b.image(bad_names[i], 50, 50, 120, 120, 0, 0);
            b.finish(100 + i);
            assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) != 0);
        }
    }

    // 1c. Text rendering: left, center, right alignment, clipping, variable weight, missingGlyphs.
    {
        SceneBuilder b;
        b.rect(0, 0, 1920, 1080, 0xff000000u, 0);
        b.lang("en");
        b.text(2, "Left", 100, 100, 600, 80, 0xffffffffu, 48, 400);
        b.text(6, "Center", 100, 220, 600, 80, 0xff00ff00u, 48, 700);
        b.text(7, "Right", 100, 340, 600, 80, 0xffff4444u, 48, 500);
        // Clipped text in a narrow 40px box must not bleed past x=140
        b.text(2, "WWWWWWWWWWWW", 100, 460, 40, 60, 0xffffffffu, 48, 700);
        // Unmapped private-use codepoint U+E001 counts toward missingGlyphs
        b.text(2, "OK\xee\x80\x81", 100, 560, 400, 60, 0xffffffffu, 36, 400);
        b.finish(3);
        assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);
        assert(fmtv_raster_missing(r) >= 1);

        const uint32_t *fb = fmtv_raster_host_pixels(r);
        auto count_lit = [&](int x0, int y0, int x1, int y1) {
            int lit = 0;
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++)
                    if ((px_at(fb, x, y) & 0xffffffu) != 0) lit++;
            return lit;
        };
        // Left text sits near left side of [100..700]
        assert(count_lit(100, 100, 300, 180) > 200);
        assert(count_lit(500, 100, 700, 180) == 0);
        // Center text sits in middle of [100..700]
        assert(count_lit(250, 220, 550, 300) > 200);
        assert(count_lit(100, 220, 200, 300) == 0);
        // Right text sits near right side of [100..700]
        assert(count_lit(500, 340, 700, 420) > 200);
        assert(count_lit(100, 340, 300, 420) == 0);
        // Clipped text strictly contained inside x=[100..140]
        assert(count_lit(100, 460, 140, 520) > 50);
        assert(count_lit(141, 460, 600, 520) == 0);
    }

    // 1d. Validation rejects bad scenes without corrupting revision or state.
    {
        unsigned rev_before = fmtv_raster_revision(r);
        unsigned char bad_magic[16] = {'B','A','D','!',0};
        assert(fmtv_raster_draw(r, bad_magic, sizeof bad_magic) != 0);
        assert(fmtv_raster_revision(r) == rev_before);

        SceneBuilder bad;
        bad.rect(1900, 0, 100, 10, 0xffffffffu, 0); // out of bounds
        bad.finish(99);
        assert(fmtv_raster_draw(r, bad.buf.data(), bad.buf.size()) != 0);
        assert(fmtv_raster_revision(r) == rev_before);
    }

    fmtv_raster_close(r);
    close(img_fd);
    close(assets_fd);
    std::printf("rendering passed\n");
}

/* ---- 2. Real 28-app alvidaa/shell.cpp tour ---- */
static void run_shell_tour(const char *assets_path, const char *state_path, const char *catalog_path) {
    int assets_fd = open(assets_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int state_fd = open(state_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets_fd >= 0 && state_fd >= 0);

    std::string catalog = read_file(catalog_path);
    assert(!catalog.empty());

    alvidaa::Hooks hooks;
    alvidaa::Shell ui(assets_fd, state_fd, hooks);
    close(assets_fd);
    close(state_fd);

    uint64_t now = 10000;
    const int64_t wall = 1800000000000LL;
    ui.resume(now, wall);
    assert(ui.catalog(catalog));

    auto step_render = [&]() {
        assert(ui.render(nullptr));
        assert(ui.hostPixels() != nullptr);
    };
    auto press = [&](alvidaa::Key k) {
        now += 20;
        ui.key(k, true, now);
        ui.key(k, false, now + 5);
        now += 350;
        ui.tick(now, wall + static_cast<int64_t>(now));
        step_render();
    };

    step_render();
    std::vector<uint32_t> dock_frame(ui.hostPixels(), ui.hostPixels() + PIXEL_COUNT);

    // Dock navigation + art crossfade
    press(alvidaa::Right);
    press(alvidaa::Right);
    press(alvidaa::Left);
    assert(memcmp(dock_frame.data(), ui.hostPixels(), FRAME_BYTES) != 0);

    // Shortcuts + pan
    press(alvidaa::Down);
    press(alvidaa::Right);
    press(alvidaa::Left);

    // Apps 28-app grid + scrolling
    press(alvidaa::Select);
    std::vector<uint32_t> apps_frame(ui.hostPixels(), ui.hostPixels() + PIXEL_COUNT);
    assert(memcmp(dock_frame.data(), apps_frame.data(), FRAME_BYTES) != 0);
    for (int i = 0; i < 4; i++) press(alvidaa::Right);
    press(alvidaa::Down);
    press(alvidaa::Down);
    press(alvidaa::Up);
    press(alvidaa::Back);

    // Home Settings + Keyboard
    press(alvidaa::Right);
    press(alvidaa::Right);
    press(alvidaa::Select);
    press(alvidaa::Down);
    press(alvidaa::Down);
    press(alvidaa::Select);
    press(alvidaa::Select);
    press(alvidaa::Select);
    press(alvidaa::Back);

    // Suspend / resume
    assert(ui.suspend());
    assert(!ui.render(nullptr));
    ui.resume(now, wall);
    step_render();
    assert(ui.suspend());

    std::printf("shell_tour passed\n");
}

/* ---- 3. Photo invalidation, deletion, directory swap ---- */
static void run_invalidation_tests(const char *assets_path, const char *dir1_path, const char *dir2_path) {
    int assets_fd = open(assets_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int dir1_fd = open(dir1_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int dir2_fd = open(dir2_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets_fd >= 0 && dir1_fd >= 0 && dir2_fd >= 0);

    write_fra1_solid(dir1_fd, "photo_a.rgba", 100, 100, 0xffff0000u);
    write_fra1_solid(dir2_fd, "photo_a.rgba", 100, 100, 0xff00ff00u);

    struct fmtv_raster *r = fmtv_raster_open_fd(assets_fd);
    assert(r);
    assert(fmtv_raster_images(r, dir1_fd) == 0);
    fmtv_raster_attach_pbuffer(r);

    SceneBuilder b;
    b.rect(0, 0, 1920, 1080, 0xff101827u, 0);
    b.image("photo_a", 100, 100, 100, 100, 0, 0);
    b.finish(1);
    assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);
    assert(px_at(fmtv_raster_host_pixels(r), 150, 150) == 0xffff0000u);

    // Overwrite photo_a.rgba with different content and size -> must invalidate & reload blue
    write_fra1_solid(dir1_fd, "photo_a.rgba", 120, 120, 0xff0000ffu);
    b.finish(2);
    assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);
    assert(px_at(fmtv_raster_host_pixels(r), 150, 150) == 0xff0000ffu);

    // Delete photo_a.rgba -> must evict & show background
    assert(unlinkat(dir1_fd, "photo_a.rgba", 0) == 0);
    b.finish(3);
    assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);
    assert(px_at(fmtv_raster_host_pixels(r), 150, 150) == 0xff101827u);

    // Swap directory to dir2 -> must show green
    assert(fmtv_raster_images(r, dir2_fd) == 0);
    b.finish(4);
    assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);
    assert(px_at(fmtv_raster_host_pixels(r), 150, 150) == 0xff00ff00u);

    fmtv_raster_close(r);
    close(dir2_fd);
    close(dir1_fd);
    close(assets_fd);
    std::printf("invalidation_tests passed\n");
}

/* ---- 4. Texture cache caps, RGBA atlas overflow, and glyph atlas reset ---- */
static void run_caps_tests(const char *assets_path, const char *img_path) {
    int assets_fd = open(assets_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int img_fd = open(img_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets_fd >= 0 && img_fd >= 0);

    // Create 12 large 1024x1024 photos (4 MiB each -> 48 MiB total, exceeding 32 MiB cap)
    for (int i = 0; i < 12; i++) {
        char name[64];
        std::snprintf(name, sizeof name, "photo_big_%d.rgba", i);
        uint32_t col = 0xff000000u | (static_cast<uint32_t>((i * 23) & 255) << 16) |
                       (static_cast<uint32_t>((i * 59) & 255) << 8) |
                       static_cast<uint32_t>((i * 97) & 255);
        write_fra1_solid(img_fd, name, 1024, 1024, col);
    }

    struct fmtv_raster *r = fmtv_raster_open_fd(assets_fd);
    assert(r);
    assert(fmtv_raster_images(r, img_fd) == 0);
    fmtv_raster_attach_pbuffer(r);

    for (int i = 0; i < 12; i++) {
        char key[64];
        std::snprintf(key, sizeof key, "photo_big_%d", i);
        SceneBuilder b;
        b.rect(0, 0, 1920, 1080, 0xff000000u, 0);
        b.image(key, 0, 0, 512, 512, 0, 0);
        b.finish(static_cast<uint32_t>(i + 1));
        assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);
        struct fmtv_gl_stats st;
        fmtv_raster_gl_test_stats(r, &st);
        assert(st.tex_bytes <= 32u * 1024u * 1024u);
        assert(st.tex_entries <= 64u);
    }

    // Flood glyph atlas with many sizes so it resets cleanly
    const char *alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    for (uint32_t sz = 36; sz <= 200; sz += 8) {
        SceneBuilder b;
        b.rect(0, 0, 1920, 1080, 0xff000000u, 0);
        b.text(2, alphabet, 0, 0, 1920, 260, 0xffffffffu, sz, 700);
        b.finish(100u + sz);
        assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);
    }
    struct fmtv_gl_stats gst;
    fmtv_raster_gl_test_stats(r, &gst);
    assert(gst.atlas_gen >= 1);

    // Draw clean text after atlas reset and verify visible pixels
    {
        SceneBuilder b;
        b.rect(0, 0, 1920, 1080, 0xff000000u, 0);
        b.text(2, "RESET OK", 100, 100, 800, 100, 0xffffffffu, 64, 700);
        b.finish(999);
        assert(fmtv_raster_draw(r, b.buf.data(), b.buf.size()) == 0);
        const uint32_t *fb = fmtv_raster_host_pixels(r);
        int lit = 0;
        for (int y = 100; y < 200; y++)
            for (int x = 100; x < 700; x++)
                if (px_at(fb, x, y) == 0xffffffffu) lit++;
        assert(lit > 500);
    }

    fmtv_raster_close(r);
    close(img_fd);
    close(assets_fd);
    std::printf("gpu_caps_and_atlas passed\n");
}

/* ---- 5. Window lifecycle, no-change skip, detach/reattach, and program binary reuse ---- */
static void run_window_tests(const char *assets_path, const char *img_path,
                             const char *state_path, const char *catalog_path) {
    int assets_fd = open(assets_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int img_fd = open(img_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int state_fd = open(state_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets_fd >= 0 && img_fd >= 0 && state_fd >= 0);

    struct fmtv_raster *r = fmtv_raster_open_fd(assets_fd);
    assert(r);
    assert(fmtv_raster_images(r, img_fd) == 0);
    fmtv_raster_attach_pbuffer(r);

    SceneBuilder s1;
    s1.rect(0, 0, 1920, 1080, 0xff101827u, 0);
    s1.rect(100, 100, 400, 200, 0xff223344u, 24);
    s1.text(2, "Window Test", 140, 150, 320, 60, 0xffffffffu, 36, 600);
    s1.finish(1);
    assert(fmtv_raster_draw(r, s1.buf.data(), s1.buf.size()) == 0);

    struct fmtv_gl_stats gst;
    struct fmtv_raster_stats rst;
    fmtv_raster_gl_test_stats(r, &gst);
    fmtv_raster_test_stats(r, &rst);
    assert(gst.active == 1 && gst.window == 1 && gst.swaps == 1 && gst.frames_gpu == 1);
    assert(rst.last_changed == 1);

    // Revision-only change -> skipped completely, zero extra swaps
    s1.finish(2);
    assert(fmtv_raster_draw(r, s1.buf.data(), s1.buf.size()) == 0);
    fmtv_raster_gl_test_stats(r, &gst);
    fmtv_raster_test_stats(r, &rst);
    assert(gst.swaps == 1 && gst.frames_gpu == 1);
    assert(rst.last_changed == 0);
    assert(fmtv_raster_revision(r) == 2);

    // Detach, reattach -> forces redraw even for same scene
    fmtv_raster_detach_window(r);
    fmtv_raster_gl_test_stats(r, &gst);
    assert(gst.window == 0 && gst.active == 1);

    fmtv_raster_attach_pbuffer(r);
    s1.finish(3);
    assert(fmtv_raster_draw(r, s1.buf.data(), s1.buf.size()) == 0);
    fmtv_raster_gl_test_stats(r, &gst);
    assert(gst.window == 1 && gst.swaps == 2);

    fmtv_raster_close(r);

    // Shell suspend/resume cycles verify program-binary reuse across fresh contexts
    std::string catalog = read_file(catalog_path);
    alvidaa::Hooks hooks;
    alvidaa::Shell ui(assets_fd, state_fd, hooks);
    uint64_t now = 1000;
    const int64_t wall = 1800000000000LL;
    ui.resume(now, wall);
    assert(ui.catalog(catalog));
    assert(ui.render(nullptr));
    assert(ui.suspend());

    struct fmtv_gl_counts c_before, c_after;
    fmtv_gl_test_counts(&c_before);
    ui.resume(now + 100, wall + 100);
    assert(ui.render(nullptr));
    fmtv_gl_test_counts(&c_after);
    assert(ui.suspend());

    // Either program binaries were reused (Mesa / Mali with GL_NUM_PROGRAM_BINARY_FORMATS > 0)
    // or shaders recompiled cleanly.
    assert((c_after.program_binaries - c_before.program_binaries) > 0 ||
           (c_after.shader_compiles - c_before.shader_compiles) > 0);

    close(state_fd);
    close(img_fd);
    close(assets_fd);
    std::printf("window passed\n");
}

/* ---- 6. GPU failure paths fail cleanly with zero fallback ---- */
static void run_gpu_fail(const char *assets_path, const char *where_str) {
    int assets_fd = open(assets_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets_fd >= 0);
    struct fmtv_raster *r = fmtv_raster_open_fd(assets_fd);
    assert(r);

    SceneBuilder s1;
    s1.rect(0, 0, 1920, 1080, 0xff102030u, 0);
    s1.finish(1);

    if (strcmp(where_str, "no-window") == 0) {
        // No window attached -> fails immediately with step=no-window
        assert(fmtv_raster_draw(r, s1.buf.data(), s1.buf.size()) != 0);
        struct fmtv_gl_stats gst;
        fmtv_raster_gl_test_stats(r, &gst);
        assert(gst.active == 0);
        // Subsequent draws also fail (sticky failure)
        s1.finish(2);
        assert(fmtv_raster_draw(r, s1.buf.data(), s1.buf.size()) != 0);
    } else if (strcmp(where_str, "start") == 0) {
        fmtv_raster_attach_pbuffer(r);
        fmtv_raster_gl_test_fail(r, 1);
        assert(fmtv_raster_draw(r, s1.buf.data(), s1.buf.size()) != 0);
        struct fmtv_gl_stats gst;
        fmtv_raster_gl_test_stats(r, &gst);
        assert(gst.active == 0);
        s1.finish(2);
        assert(fmtv_raster_draw(r, s1.buf.data(), s1.buf.size()) != 0);
    } else if (strcmp(where_str, "frame") == 0) {
        fmtv_raster_attach_pbuffer(r);
        assert(fmtv_raster_draw(r, s1.buf.data(), s1.buf.size()) == 0);
        std::vector<uint32_t> prev(fmtv_raster_host_pixels(r), fmtv_raster_host_pixels(r) + PIXEL_COUNT);
        fmtv_raster_gl_test_fail(r, 2);
        SceneBuilder s2;
        s2.rect(0, 0, 1920, 1080, 0xffaa0000u, 0);
        s2.finish(2);
        assert(fmtv_raster_draw(r, s2.buf.data(), s2.buf.size()) != 0);
        struct fmtv_gl_stats gst;
        fmtv_raster_gl_test_stats(r, &gst);
        assert(gst.active == 0);
        // Capture buffer untouched by failed frame
        assert(memcmp(fmtv_raster_host_pixels(r), prev.data(), FRAME_BYTES) == 0);
        // Subsequent draws stay failed
        s2.finish(3);
        assert(fmtv_raster_draw(r, s2.buf.data(), s2.buf.size()) != 0);
    } else {
        assert(false);
    }

    fmtv_raster_close(r);
    close(assets_fd);
    std::printf("gpu_fail %s passed\n", where_str);
}

/* ---- 7. Dual instances + lifecycle stress ---- */
static void run_lifecycle_tests(const char *assets_path, const char *img_path,
                                const char *state_path, const char *catalog_path) {
    int assets_fd = open(assets_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int img_fd = open(img_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int state_fd = open(state_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets_fd >= 0 && img_fd >= 0 && state_fd >= 0);

    // Two concurrent raster instances must not clobber each other
    struct fmtv_raster *r1 = fmtv_raster_open_fd(assets_fd);
    struct fmtv_raster *r2 = fmtv_raster_open_fd(assets_fd);
    assert(r1 && r2);
    fmtv_raster_attach_pbuffer(r1);
    fmtv_raster_attach_pbuffer(r2);

    SceneBuilder a, b;
    a.rect(0, 0, 1920, 1080, 0xff112233u, 0);
    a.finish(1);
    b.rect(0, 0, 1920, 1080, 0xff445566u, 0);
    b.finish(1);
    assert(fmtv_raster_draw(r1, a.buf.data(), a.buf.size()) == 0);
    assert(fmtv_raster_draw(r2, b.buf.data(), b.buf.size()) == 0);
    assert(px_at(fmtv_raster_host_pixels(r1), 10, 10) == 0xff112233u);
    assert(px_at(fmtv_raster_host_pixels(r2), 10, 10) == 0xff445566u);

    fmtv_raster_close(r1);
    b.finish(2);
    b.rect(100, 100, 50, 50, 0xffff0000u, 8);
    b.finish(2);
    assert(fmtv_raster_draw(r2, b.buf.data(), b.buf.size()) == 0);
    assert(px_at(fmtv_raster_host_pixels(r2), 125, 125) == 0xffff0000u);
    fmtv_raster_close(r2);

    // 4 suspend/resume cycles on Shell
    std::string catalog = read_file(catalog_path);
    alvidaa::Hooks hooks;
    alvidaa::Shell ui(assets_fd, state_fd, hooks);
    uint64_t now = 1000;
    const int64_t wall = 1800000000000LL;
    for (int cycle = 0; cycle < 4; cycle++) {
        ui.resume(now, wall);
        if (cycle == 0) assert(ui.catalog(catalog));
        assert(ui.render(nullptr));
        now += 50;
        ui.key(alvidaa::Right, true, now);
        ui.key(alvidaa::Right, false, now + 5);
        now += 400;
        ui.tick(now, wall + static_cast<int64_t>(now));
        assert(ui.render(nullptr));
        assert(ui.suspend());
    }

    close(state_fd);
    close(img_fd);
    close(assets_fd);
    std::printf("lifecycle_and_failure passed\n");
}

template <typename Fn>
static std::pair<struct fmtv_gl_counts, struct fmtv_gl_counts> measure_counts(const char *label, Fn fn) {
    struct fmtv_gl_counts before, after;
    fmtv_gl_test_counts(&before);
    fn();
    fmtv_gl_test_counts(&after);
    std::printf("%-12s draws=%u states=%u clears=%u tex_up=%u tex_alloc=%u buf_up=%u shaders=%u bins=%u readbacks=%u\n",
                label,
                after.draw_calls - before.draw_calls,
                after.state_calls - before.state_calls,
                after.clears - before.clears,
                after.tex_uploads - before.tex_uploads,
                after.tex_allocs - before.tex_allocs,
                after.buffer_uploads - before.buffer_uploads,
                after.shader_compiles - before.shader_compiles,
                after.program_binaries - before.program_binaries,
                after.readbacks - before.readbacks);
    return std::pair<struct fmtv_gl_counts, struct fmtv_gl_counts>(before, after);
}

/* ---- 8. CPU-side GL counts on Apps grid ---- */
static void run_counts_tests(const char *assets_path, const char *state_path, const char *catalog_path) {
    int assets_fd = open(assets_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int state_fd = open(state_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets_fd >= 0 && state_fd >= 0);

    std::string catalog = read_file(catalog_path);
    alvidaa::Hooks hooks;
    alvidaa::Shell ui(assets_fd, state_fd, hooks);
    uint64_t now = 10000;
    const int64_t wall = 1800000000000LL;
    ui.resume(now, wall);
    assert(ui.catalog(catalog));

    auto press = [&](alvidaa::Key k) {
        now += 20;
        ui.key(k, true, now);
        ui.key(k, false, now + 5);
        now += 350;
        ui.tick(now, wall + static_cast<int64_t>(now));
    };

    press(alvidaa::Down);
    press(alvidaa::Select); // Apps grid

    auto r1 = measure_counts("first-draw", [&]() { assert(ui.render(nullptr)); });
    assert(r1.second.readbacks - r1.first.readbacks == 0);
    /* Cold first draw uploads the static IBO once in init_gl() plus the frame VBO. */
    assert(r1.second.buffer_uploads - r1.first.buffer_uploads == 2);

    auto r2 = measure_counts("focus-move", [&]() {
        press(alvidaa::Right);
        assert(ui.render(nullptr));
    });
    assert(r2.second.tex_uploads - r2.first.tex_uploads == 0);
    assert(r2.second.buffer_uploads - r2.first.buffer_uploads == 1);

    auto r3 = measure_counts("no-change", [&]() { assert(ui.render(nullptr)); });
    assert(r3.second.draw_calls - r3.first.draw_calls == 0);

    assert(ui.suspend());
    ui.resume(now + 100, wall + 100);
    auto r4 = measure_counts("reopen-first", [&]() { assert(ui.render(nullptr)); });
    assert(r4.second.draw_calls - r4.first.draw_calls > 0);
    assert(ui.suspend());

    close(state_fd);
    close(assets_fd);
    std::printf("counts passed\n");
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *mode = argv[1];
    if (strcmp(mode, "rendering") == 0) {
        assert(argc == 4);
        run_rendering_tests(argv[2], argv[3]);
    } else if (strcmp(mode, "shell_tour") == 0) {
        assert(argc == 5);
        run_shell_tour(argv[2], argv[3], argv[4]);
    } else if (strcmp(mode, "invalidation") == 0) {
        assert(argc == 5);
        run_invalidation_tests(argv[2], argv[3], argv[4]);
    } else if (strcmp(mode, "caps") == 0) {
        assert(argc == 4);
        run_caps_tests(argv[2], argv[3]);
    } else if (strcmp(mode, "window") == 0) {
        assert(argc == 6);
        run_window_tests(argv[2], argv[3], argv[4], argv[5]);
    } else if (strcmp(mode, "gpu_fail") == 0) {
        assert(argc == 4);
        run_gpu_fail(argv[2], argv[3]);
    } else if (strcmp(mode, "lifecycle") == 0) {
        assert(argc == 6);
        run_lifecycle_tests(argv[2], argv[3], argv[4], argv[5]);
    } else if (strcmp(mode, "counts") == 0) {
        assert(argc == 5);
        run_counts_tests(argv[2], argv[3], argv[4]);
    } else {
        return 2;
    }
    return 0;
}
'''

BENCH_CPP = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "alvidaa/shell.hpp"

extern "C" {
#include "fmtv/raster.h"
#include "fmtv/gl_raster.h"
}

static uint64_t now_us() {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1000000ULL + static_cast<uint64_t>(t.tv_nsec) / 1000ULL;
}

static void write_fra1_1080p(int dirfd, const char *name) {
    const uint32_t w = 1920, h = 1080;
    std::vector<unsigned char> data(12 + static_cast<size_t>(w) * h * 4);
    memcpy(data.data(), "FRA1", 4);
    for (int i = 0; i < 4; i++) {
        data[4 + i] = static_cast<unsigned char>((w >> (8 * i)) & 255u);
        data[8 + i] = static_cast<unsigned char>((h >> (8 * i)) & 255u);
    }
    unsigned char *px = data.data() + 12;
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            px[idx + 0] = static_cast<unsigned char>((x + y) & 255u);
            px[idx + 1] = static_cast<unsigned char>((y * 2) & 255u);
            px[idx + 2] = static_cast<unsigned char>((x * 2) & 255u);
            px[idx + 3] = 255u;
        }
    }
    int fd = openat(dirfd, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    assert(fd >= 0);
    size_t off = 0;
    while (off < data.size()) {
        ssize_t n = write(fd, data.data() + off, data.size() - off);
        assert(n > 0);
        off += static_cast<size_t>(n);
    }
    close(fd);
}

static double bench_kenburns(int assets_fd, int img_fd) {
    write_fra1_1080p(img_fd, "photo_kb_full.rgba");
    struct fmtv_raster *r = fmtv_raster_open_fd(assets_fd);
    assert(r);
    assert(fmtv_raster_images(r, img_fd) == 0);
    fmtv_raster_attach_pbuffer(r);

    auto build_frame = [&](uint32_t rev, uint32_t pan) {
        const char *key = "photo_kb_full";
        uint32_t n = static_cast<uint32_t>(strlen(key));
        std::vector<unsigned char> buf(16 + 32 + n, 0);
        memcpy(buf.data(), "FMTV2", 5);
        uint32_t hdr[2] = {1u, rev};
        memcpy(buf.data() + 8, hdr, 8);
        uint32_t style = 256u | (20u << 16) | ((pan & 255u) << 24);
        uint32_t rec[8] = {5u, 0u, 0u, 1920u, 1080u, 255u, style, n};
        memcpy(buf.data() + 16, rec, 32);
        memcpy(buf.data() + 48, key, n);
        return buf;
    };

    auto f0 = build_frame(1, 0);
    assert(fmtv_raster_draw(r, f0.data(), f0.size()) == 0);

    const int iters = 20;
    uint64_t t0 = now_us();
    for (int i = 0; i < iters; i++) {
        auto f = build_frame(static_cast<uint32_t>(i + 2), static_cast<uint32_t>((i * 5) % 100));
        assert(fmtv_raster_draw(r, f.data(), f.size()) == 0);
    }
    uint64_t dt = now_us() - t0;
    fmtv_raster_close(r);
    return static_cast<double>(dt) / (iters * 1000.0);
}

int main(int argc, char **argv) {
    assert(argc == 5);
    int assets = open(argv[1], O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int images = open(argv[2], O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int state = open(argv[3], O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(assets >= 0 && images >= 0 && state >= 0);

    std::ifstream cf(argv[4]);
    std::ostringstream ss;
    ss << cf.rdbuf();
    std::string catalog = ss.str();

    double dock_cold_ms = 0, dock_warm_ms = 0;
    double shortcuts_cold_ms = 0, shortcuts_warm_ms = 0;
    double apps_cold_ms = 0, apps_warm_ms = 0, apps_scroll_ms = 0;

    {
        alvidaa::Hooks hooks;
        alvidaa::Shell ui(assets, state, hooks);
        uint64_t now = 10000;
        const int64_t wall = 1800000000000LL;
        auto press = [&](alvidaa::Key k) {
            now += 20;
            ui.key(k, true, now);
            ui.key(k, false, now + 5);
            now += 350;
            ui.tick(now, wall + static_cast<int64_t>(now));
        };

        ui.resume(now, wall);
        assert(ui.catalog(catalog));
        assert(ui.render(nullptr));
        dock_cold_ms = static_cast<double>(ui.lastRenderMicros()) / 1000.0;
        press(alvidaa::Right);
        assert(ui.render(nullptr));
        double dock_warm_total = 0.0;
        const int dock_iters = 20;
        for (int i = 0; i < dock_iters; i++) {
            press((i % 2 == 0) ? alvidaa::Right : alvidaa::Left);
            assert(ui.render(nullptr));
            dock_warm_total += static_cast<double>(ui.lastRenderMicros()) / 1000.0;
        }
        dock_warm_ms = dock_warm_total / dock_iters;

        assert(ui.suspend());
        ui.resume(now, wall);
        press(alvidaa::Down);
        assert(ui.render(nullptr));
        shortcuts_cold_ms = static_cast<double>(ui.lastRenderMicros()) / 1000.0;
        press(alvidaa::Right);
        assert(ui.render(nullptr));
        double sc_warm_total = 0.0;
        const int sc_iters = 20;
        for (int i = 0; i < sc_iters; i++) {
            press((i % 6 < 3) ? alvidaa::Right : alvidaa::Left);
            assert(ui.render(nullptr));
            sc_warm_total += static_cast<double>(ui.lastRenderMicros()) / 1000.0;
        }
        shortcuts_warm_ms = sc_warm_total / sc_iters;

        assert(ui.suspend());
        ui.resume(now, wall);
        press(alvidaa::Down);
        press(alvidaa::Select);
        assert(ui.render(nullptr));
        apps_cold_ms = static_cast<double>(ui.lastRenderMicros()) / 1000.0;
        press(alvidaa::Right);
        assert(ui.render(nullptr));
        double apps_warm_total = 0.0;
        const int apps_iters = 20;
        for (int i = 0; i < apps_iters; i++) {
            press((i % 2 == 0) ? alvidaa::Right : alvidaa::Left);
            assert(ui.render(nullptr));
            apps_warm_total += static_cast<double>(ui.lastRenderMicros()) / 1000.0;
        }
        apps_warm_ms = apps_warm_total / apps_iters;

        press(alvidaa::Down);
        assert(ui.render(nullptr));
        press(alvidaa::Down);
        assert(ui.render(nullptr));
        double scroll_total = 0.0;
        const int scroll_iters = 10;
        for (int i = 0; i < scroll_iters; i++) {
            press((i % 2 == 0) ? alvidaa::Down : alvidaa::Up);
            assert(ui.render(nullptr));
            scroll_total += static_cast<double>(ui.lastRenderMicros()) / 1000.0;
        }
        apps_scroll_ms = scroll_total / scroll_iters;
        assert(ui.suspend());
    }

    double kenburns_warm_ms = bench_kenburns(assets, images);

    close(assets);
    close(images);
    close(state);

    std::printf("{\"dock_cold_ms\":%.3f,\"dock_warm_ms\":%.3f,"
                "\"shortcuts_cold_ms\":%.3f,\"shortcuts_warm_ms\":%.3f,"
                "\"apps_cold_ms\":%.3f,\"apps_warm_ms\":%.3f,"
                "\"apps_scroll_ms\":%.3f,\"kenburns_warm_ms\":%.3f}\n",
                dock_cold_ms, dock_warm_ms,
                shortcuts_cold_ms, shortcuts_warm_ms,
                apps_cold_ms, apps_warm_ms,
                apps_scroll_ms, kenburns_warm_ms);
    return 0;
}
'''


def pkg_config_flags():
    cflags = shlex.split(subprocess.check_output(
        ['pkg-config', '--cflags', 'freetype2', 'harfbuzz'], text=True))
    libs = shlex.split(subprocess.check_output(
        ['pkg-config', '--libs', 'freetype2', 'harfbuzz'], text=True))
    return cflags, libs


def write_fra1_file(path: Path, width: int, height: int, seed: int):
    buf = bytearray(12 + width * height * 4)
    buf[0:4] = b'FRA1'
    struct.pack_into('<II', buf, 4, width, height)
    off = 12
    for y in range(height):
        for x in range(width):
            r = (x * 5 + seed * 41) & 0xff
            g = (y * 9 + seed * 67) & 0xff
            b = ((x + y) * 3 + seed * 29) & 0xff
            a = 0 if (x < 8 or y < 8 or x >= width - 8 or y >= height - 8) else 255
            struct.pack_into('<I', buf, off, (a << 24) | (r << 16) | (g << 8) | b)
            off += 4
    path.write_bytes(buf)
    path.chmod(0o600)


def generate_test_assets_and_catalog(root: Path):
    assets_dir = root / 'assets'
    subprocess.run(
        ['node', '-e',
         f'require({json.dumps(str(HERE / "alvidaa/assets.cjs"))}).prepareAssets({json.dumps(str(assets_dir))});'],
        check=True, timeout=120, capture_output=True, text=True,
    )
    for i in range(9):
        write_fra1_file(assets_dir / f'icon_extra_{i}.rgba', 256, 256, i + 10)

    builtin_icons = [
        ('netflix', 'Netflix', 'icon_netflix'),
        ('youtube', 'YouTube', 'icon_youtube'),
        ('prime', 'Prime Video', 'icon_prime'),
        ('spotify', 'Spotify', 'icon_spotify'),
        ('max', 'Max', 'icon_max'),
        ('steam', 'Steam Link', 'icon_steam'),
        ('deezer', 'Deezer', 'icon_deezer'),
        ('fox', 'Fox Sports', 'icon_fox'),
        ('googleplay', 'Google Play', 'icon_googleplay'),
        ('jellyfin', 'Jellyfin', 'icon_jellyfin'),
        ('redbull', 'Red Bull TV', 'icon_redbull'),
        ('ted', 'TED', 'icon_ted'),
        ('youtubekids', 'YouTube Kids', 'icon_youtubekids'),
    ]
    apps = []
    for app_id, name, icon_key in builtin_icons:
        apps.append({'id': app_id, 'name': name, 'iconKey': icon_key, 'launchable': True})
    for i in range(9):
        apps.append({'id': f'extra_{i}', 'name': f'Channel {i + 1}', 'iconKey': f'icon_extra_{i}', 'launchable': True})
    brand_apps = [
        ('disney', 'Disney+'),
        ('42', 'Plex'),
        ('hulu', 'Hulu'),
        ('appletv', 'Apple TV'),
        ('browser', 'Browser'),
        ('livetv', 'Live TV'),
    ]
    for app_id, name in brand_apps:
        apps.append({'id': app_id, 'name': name, 'launchable': app_id in ('42', 'browser')})
    assert len(apps) == 28

    inputs = [
        {'id': 'hdmi1', 'name': 'HDMI 1', 'deviceName': 'PlayStation 5', 'connected': True, 'iconKey': 'art_gamepad-2'},
        {'id': 'hdmi2', 'name': 'HDMI 2', 'deviceName': 'Apple TV 4K', 'connected': True, 'iconKey': 'art_cast'},
        {'id': 'hdmi3', 'name': 'HDMI 3', 'deviceName': 'Workstation PC', 'connected': False, 'iconKey': 'art_cpu'},
        {'id': 'hdmi4', 'name': 'HDMI 4', 'deviceName': 'Blu-ray Player', 'connected': False, 'iconKey': 'art_disc'},
        {'id': 'usb1', 'name': 'USB 1', 'deviceName': 'Media Stick', 'connected': True, 'iconKey': 'art_usb'},
        {'id': 'mon1', 'name': 'DisplayPort', 'deviceName': 'Studio Monitor', 'connected': False, 'iconKey': 'art_monitor'},
        {'id': 'tv1', 'name': 'Antenna TV', 'deviceName': 'Broadcast Tuner', 'connected': True, 'iconKey': 'art_tv'},
        {'id': 'aux1', 'name': 'AV Input', 'deviceName': 'Composite Box', 'connected': False},
    ]
    catalog = {'apps': apps, 'inputs': inputs}
    catalog_path = root / 'catalog.json'
    catalog_path.write_text(json.dumps(catalog), encoding='utf-8')
    return assets_dir, catalog_path


def compile_gl_test_binary(build_dir: Path, opt_flag: str = '-O2', extra_flags=None):
    cflags, libs = pkg_config_flags()
    extra = list(extra_flags or [])
    includes = ['-I' + str(HERE / 'emulator/include'), '-I' + str(HERE)]
    objs = []

    raster_obj = build_dir / 'raster.o'
    subprocess.run(
        ['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L', opt_flag, '-Wall', '-Wextra', '-Werror',
         '-DFMTV_RASTER_TEST', *extra, '-I' + str(HERE / 'fmtv'), *cflags,
         '-c', str(HERE / 'fmtv/raster.c'), '-o', str(raster_obj)],
        check=True, timeout=60,
    )
    objs.append(str(raster_obj))

    gl_obj = build_dir / 'gl_raster.o'
    subprocess.run(
        ['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L', opt_flag, '-Wall', '-Wextra', '-Werror',
         '-DFMTV_RASTER_TEST', *extra, '-I' + str(HERE / 'fmtv'),
         '-c', str(HERE / 'fmtv/gl_raster.c'), '-o', str(gl_obj)],
        check=True, timeout=60,
    )
    objs.append(str(gl_obj))

    shell_obj = build_dir / 'shell.o'
    subprocess.run(
        ['c++', '-std=c++11', '-D_POSIX_C_SOURCE=200809L', opt_flag, '-Wall', '-Wextra', '-Werror',
         '-DFMTV_RASTER_TEST', *extra, *includes, *cflags, '-c', str(HERE / 'alvidaa/shell.cpp'), '-o', str(shell_obj)],
        check=True, timeout=60,
    )
    objs.append(str(shell_obj))

    harness_cpp = build_dir / 'harness.cpp'
    harness_cpp.write_text(TEST_HARNESS_CPP, encoding='utf-8')
    binary = build_dir / 'fmtv-gl-raster-tests'
    subprocess.run(
        ['c++', '-std=c++11', '-D_POSIX_C_SOURCE=200809L', opt_flag, '-Wall', '-Wextra', '-Werror',
         '-DFMTV_RASTER_TEST', *extra, *includes, str(harness_cpp), *objs,
         *libs, '-lz', '-ldl', '-lm', '-lpthread', '-o', str(binary)],
        check=True, timeout=60,
    )
    return binary


class FmtvGlRasterTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='fmtv-gl-raster-suite-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.root = Path(cls.tmp.name)
        cls.build_dir = cls.root / 'build'
        cls.build_dir.mkdir(mode=0o700)
        cls.assets_dir, cls.catalog_path = generate_test_assets_and_catalog(cls.root)
        cls.binary = compile_gl_test_binary(cls.build_dir, opt_flag='-O2')

    def _run_case(self, *args, env=None, timeout=180):
        run_env = os.environ.copy()
        if env:
            run_env.update(env)
        res = subprocess.run([str(self.binary), *args], capture_output=True, text=True,
                             timeout=timeout, env=run_env)
        self.assertEqual(res.returncode, 0, f'stdout:\n{res.stdout}\nstderr:\n{res.stderr}')
        self.last_stderr = res.stderr
        return res.stdout

    def assert_collector_limits(self, lines):
        # takeover.cjs keeps frames<=320, gpu_ms<=240, other lines<=200.
        for line in lines:
            limit = 320 if ' frames=' in line else (240 if line.startswith('fmtv-raster: gpu_ms ') else 200)
            self.assertLessEqual(len(line), limit, line)

    def test_window_presentation_no_change_skip_and_detach(self):
        img_dir = self.root / 'images-window'
        state = self.root / 'state-window'
        img_dir.mkdir(mode=0o700, exist_ok=True)
        state.mkdir(mode=0o700, exist_ok=True)
        out = self._run_case('window', str(self.assets_dir), str(img_dir), str(state), str(self.catalog_path))
        self.assertIn('window passed', out)
        lines = [line for line in self.last_stderr.splitlines() if line.startswith('fmtv-raster:')]
        self.assertTrue(any(re.fullmatch(r'fmtv-raster: gpu=active gl=\d+\.\d+ platform=0x[0-9a-f]+ present=window', line)
                            for line in lines), lines)
        self.assertEqual(sum(1 for line in lines if line.startswith('fmtv-raster: window config=')), 1, lines)
        self.assertTrue(any('swap=' in line and line.endswith(' redraw=full') for line in lines), lines)
        self.assertTrue(any(re.fullmatch(r'fmtv-raster: frames=\d+ gpu_frames=\d+ first_ms=[\d.]+ avg_ms=[\d.]+ max_ms=[\d.]+', line)
                            for line in lines), lines)
        self.assertTrue(any(re.fullmatch(r'fmtv-raster: gpu_ms start=[\d.]+ upload=[\d.]+ upload_first=[\d.]+ decode=[\d.]+ '
                                         r'record_avg=[\d.]+ submit_avg=[\d.]+ swap_avg=[\d.]+ swap_max=[\d.]+ draws_avg=[\d.]+ '
                                         r'finish=0 interval=-1 cfg=-?\d+--?\d+', line)
                            for line in lines), lines)
        self.assertFalse(any('gpu=failed' in line or 'renderer=cpu' in line for line in lines), lines)
        self.assert_collector_limits(lines)

    def test_gpu_failures_fail_the_draw_with_no_fallback(self):
        expected = {'start': 'step=egl-window-surface-test', 'frame': 'step=frame-test', 'no-window': 'step=no-window'}
        for where, step in expected.items():
            with self.subTest(where=where):
                out = self._run_case('gpu_fail', str(self.assets_dir), where)
                self.assertIn(f'gpu_fail {where} passed', out)
                lines = [line for line in self.last_stderr.splitlines() if line.startswith('fmtv-raster:')]
                failed = [line for line in lines if 'gpu=failed' in line]
                self.assertEqual(len(failed), 1, lines)
                self.assertRegex(failed[0], rf'^fmtv-raster: gpu=failed {re.escape(step)} err=0x[0-9a-f]+ renderer=none$')
                self.assertEqual(any('gpu=active' in line for line in lines), where == 'frame', lines)
                self.assert_collector_limits(lines)

    def test_apps_grid_cpu_side_counts(self):
        state = self.root / 'state-counts'
        state.mkdir(mode=0o700, exist_ok=True)
        out = self._run_case('counts', str(self.assets_dir), str(state), str(self.catalog_path),
                             env={'FMTV_TEST_NO_CAPTURE': '1'})
        self.assertIn('counts passed', out)
        for label in ('first-draw', 'focus-move', 'no-change', 'reopen-first'):
            self.assertRegex(out, rf'(?m)^{label} +draws=\d+ ')
        if os.environ.get('FMTV_PRINT_COUNTS'):
            print(out)

    def test_no_egl_gles_dt_needed(self):
        if not shutil.which('readelf'):
            self.skipTest('readelf not available')
        out = subprocess.check_output(['readelf', '-d', str(self.binary)], text=True)
        self.assertNotIn('libEGL', out)
        self.assertNotIn('libGLESv2', out)

    def test_rendering_9slice_aa_atlas_padding_and_text(self):
        img_dir = self.root / 'images-render'
        img_dir.mkdir(mode=0o700, exist_ok=True)
        out = self._run_case('rendering', str(self.assets_dir), str(img_dir))
        self.assertIn('rendering passed', out)

    def test_real_shell_28app_tour(self):
        state = self.root / 'state-shell'
        state.mkdir(mode=0o700, exist_ok=True)
        out = self._run_case('shell_tour', str(self.assets_dir), str(state), str(self.catalog_path), timeout=300)
        self.assertIn('shell_tour passed', out)

    def test_photo_invalidation_and_dir_swap(self):
        dir1 = self.root / 'images-inv1'
        dir2 = self.root / 'images-inv2'
        dir1.mkdir(mode=0o700, exist_ok=True)
        dir2.mkdir(mode=0o700, exist_ok=True)
        out = self._run_case('invalidation', str(self.assets_dir), str(dir1), str(dir2))
        self.assertIn('invalidation_tests passed', out)

    def test_gpu_cache_caps_and_glyph_atlas_reset(self):
        img_dir = self.root / 'images-caps'
        img_dir.mkdir(mode=0o700, exist_ok=True)
        out = self._run_case('caps', str(self.assets_dir), str(img_dir))
        self.assertIn('gpu_caps_and_atlas passed', out)

    def test_lifecycle_and_dual_instance(self):
        img_dir = self.root / 'images-life'
        state = self.root / 'state-life'
        img_dir.mkdir(mode=0o700, exist_ok=True)
        state.mkdir(mode=0o700, exist_ok=True)
        out = self._run_case('lifecycle', str(self.assets_dir), str(img_dir),
                             str(state), str(self.catalog_path))
        self.assertIn('lifecycle_and_failure passed', out)

    def test_asan_ubsan_live_egl(self):
        asan_dir = self.root / 'build-asan'
        asan_dir.mkdir(mode=0o700, exist_ok=True)
        probe = asan_dir / 'probe.c'
        probe.write_text('#include <stdlib.h>\nint main(void){void *p=malloc(8);free(p);return 0;}\n', encoding='utf-8')
        try:
            subprocess.run(['cc', '-fsanitize=address,undefined', str(probe), '-o', str(asan_dir / 'probe')],
                           check=True, capture_output=True, timeout=30)
            probe_run = subprocess.run([str(asan_dir / 'probe')], capture_output=True, timeout=15)
            if probe_run.returncode != 0:
                self.skipTest('ASan/UBSan runtime not supported on this host')
        except subprocess.CalledProcessError:
            self.skipTest('Compiler rejected -fsanitize=address,undefined')

        asan_bin = compile_gl_test_binary(
            asan_dir, opt_flag='-O1',
            extra_flags=['-fsanitize=address,undefined', '-fno-omit-frame-pointer'],
        )

        img_life = self.root / 'images-asan-life'
        state_life = self.root / 'state-asan-life'
        img_caps = self.root / 'images-asan-caps'
        img_render = self.root / 'images-asan-render'
        for d in (img_life, state_life, img_caps, img_render):
            d.mkdir(mode=0o700, exist_ok=True)

        env_asan = os.environ.copy()
        env_asan['ASAN_OPTIONS'] = 'detect_leaks=0'

        for args, expected_out in [
            (['rendering', str(self.assets_dir), str(img_render)], 'rendering passed'),
            (['lifecycle', str(self.assets_dir), str(img_life), str(state_life), str(self.catalog_path)], 'lifecycle_and_failure passed'),
            (['caps', str(self.assets_dir), str(img_caps)], 'gpu_caps_and_atlas passed'),
        ]:
            res = subprocess.run([str(asan_bin), *args], capture_output=True, text=True, timeout=180, env=env_asan)
            self.assertEqual(res.returncode, 0, f'stdout:\n{res.stdout}\nstderr:\n{res.stderr}')
            self.assertIn(expected_out, res.stdout)


def compile_bench_binary(build_dir: Path):
    cflags, libs = pkg_config_flags()
    includes = ['-I' + str(HERE / 'emulator/include'), '-I' + str(HERE)]
    raster_obj = build_dir / 'bench_raster.o'
    gl_obj = build_dir / 'bench_gl_raster.o'
    shell_obj = build_dir / 'bench_shell.o'
    bench_cpp = build_dir / 'bench.cpp'
    bench_cpp.write_text(BENCH_CPP, encoding='utf-8')

    subprocess.run(
        ['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-O2', '-Wall', '-Wextra', '-Werror',
         '-DFMTV_RASTER_TEST', '-I' + str(HERE / 'fmtv'), *cflags,
         '-c', str(HERE / 'fmtv/raster.c'), '-o', str(raster_obj)],
        check=True, timeout=60,
    )
    subprocess.run(
        ['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-O2', '-Wall', '-Wextra', '-Werror',
         '-DFMTV_RASTER_TEST', '-I' + str(HERE / 'fmtv'),
         '-c', str(HERE / 'fmtv/gl_raster.c'), '-o', str(gl_obj)],
        check=True, timeout=60,
    )
    subprocess.run(
        ['c++', '-std=c++11', '-D_POSIX_C_SOURCE=200809L', '-O2', '-Wall', '-Wextra', '-Werror',
         '-DFMTV_RASTER_TEST', *includes, *cflags, '-c', str(HERE / 'alvidaa/shell.cpp'), '-o', str(shell_obj)],
        check=True, timeout=60,
    )
    binary = build_dir / 'fmtv-gl-bench'
    subprocess.run(
        ['c++', '-std=c++11', '-D_POSIX_C_SOURCE=200809L', '-O2', '-Wall', '-Wextra', '-Werror',
         '-DFMTV_RASTER_TEST', *includes, str(bench_cpp), str(shell_obj), str(raster_obj), str(gl_obj),
         *libs, '-lz', '-ldl', '-lm', '-lpthread', '-o', str(binary)],
        check=True, timeout=60,
    )
    return binary


def run_benchmark():
    with tempfile.TemporaryDirectory(prefix='fmtv-gl-raster-bench-') as tmp:
        root = Path(tmp)
        build_dir = root / 'build'
        build_dir.mkdir(mode=0o700)
        assets_dir, catalog_path = generate_test_assets_and_catalog(root)
        binary = compile_bench_binary(build_dir)

        img_dir = root / 'images-gpu'
        state_dir = root / 'state-gpu'
        img_dir.mkdir(mode=0o700)
        state_dir.mkdir(mode=0o700)
        env = os.environ.copy()
        env['FMTV_TEST_NO_CAPTURE'] = '1'
        out = subprocess.check_output(
            [str(binary), str(assets_dir), str(img_dir), str(state_dir), str(catalog_path)],
            text=True, timeout=180, env=env,
        )
        gpu = json.loads(out.strip().splitlines()[-1])

        rows = [
            ('Dock (cold)', 'dock_cold_ms'),
            ('Dock (warm nav avg)', 'dock_warm_ms'),
            ('Shortcuts (cold)', 'shortcuts_cold_ms'),
            ('Shortcuts (warm nav avg)', 'shortcuts_warm_ms'),
            ('Apps grid 28-app (cold)', 'apps_cold_ms'),
            ('Apps grid 28-app (warm nav avg)', 'apps_warm_ms'),
            ('Apps grid 28-app (full-screen scroll)', 'apps_scroll_ms'),
            ('Ken Burns op==5 (1920x1080 warm avg)', 'kenburns_warm_ms'),
        ]
        print('GLES3 GPU renderer -O2 host pbuffer benchmark:')
        print(f"{'Scenario':<42} {'GPU time':>12}")
        print('-' * 56)
        for label, key in rows:
            print(f"{label:<42} {gpu[key]:>9.3f} ms")


def main():
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument('--bench', action='store_true')
    args, remaining = parser.parse_known_args()
    if args.bench:
        run_benchmark()
        return
    sys.argv = [sys.argv[0], *remaining]
    unittest.main()


if __name__ == '__main__':
    main()
