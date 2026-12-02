#!/usr/bin/env python3
"""Host-only Lane 4 parity tests (alvidaa_clock_12h + OLED idle clock drift)."""
import json
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent

HARNESS = r'''
#define FMTV_HOST_PBUFFER
#include "alvidaa/shell.hpp"
#include "alvidaa/vendor/picojson.h"
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

struct TextOp {
    int x, y, w, h;
    unsigned size;
    std::string text;
};

static std::vector<TextOp> g_texts;

static uint32_t u32(const unsigned char* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

extern "C" {
struct fmtv_raster { int dummy; };
fmtv_raster* fmtv_raster_open_fd(int) { return new fmtv_raster{1}; }
int fmtv_raster_images(fmtv_raster*, int) { return 0; }
void fmtv_raster_attach_window(fmtv_raster*, void*) {}
void fmtv_raster_attach_pbuffer(fmtv_raster*) {}
void fmtv_raster_detach_window(fmtv_raster*) {}
void fmtv_raster_close(fmtv_raster* r) { delete r; }
unsigned fmtv_raster_missing(const fmtv_raster*) { return 0; }
const uint32_t* fmtv_raster_host_pixels(const fmtv_raster*) { return nullptr; }
int fmtv_raster_draw(fmtv_raster*, const unsigned char* bytes, size_t size) {
    g_texts.clear();
    assert(size >= 16 && std::memcmp(bytes, "FMTV2", 5) == 0);
    const unsigned count = u32(bytes + 8);
    size_t off = 16;
    for (unsigned i = 0; i < count; ++i) {
        assert(off + 32 <= size);
        unsigned op = u32(bytes + off);
        int x = int(u32(bytes + off + 4));
        int y = int(u32(bytes + off + 8));
        int w = int(u32(bytes + off + 12));
        int h = int(u32(bytes + off + 16));
        unsigned sz = u32(bytes + off + 24);
        unsigned payload = u32(bytes + off + 28);
        off += 32;
        assert(off + payload <= size);
        if (op == 2 || op == 6 || op == 7) {
            TextOp t;
            t.x = x; t.y = y; t.w = w; t.h = h; t.size = sz & 0xffffu;
            t.text.assign(reinterpret_cast<const char*>(bytes + off), payload);
            g_texts.push_back(t);
        }
        off += payload;
    }
    return 0;
}
}

using namespace alvidaa;

static void tap(Shell& ui, Key k, uint64_t& now) {
    now += 10;
    assert(ui.key(k, true, now));
    ui.key(k, false, now + 1);
}

static picojson::value read_prefs(const std::string& dir) {
    std::ifstream f(dir + "/alvidaa-prefs.json");
    picojson::value v;
    assert(picojson::parse(v, f).empty());
    return v;
}

int main(int argc, char** argv) {
    assert(argc == 3);
    setenv("TZ", "UTC", 1);
    tzset();

    const std::string assets_dir = argv[1];
    const std::string state_root = argv[2];

    // 1. Default 24-hour format, SettingsRoot toggle, persistence across restart,
    //    and exact 12h formatting (afternoon + midnight).
    {
        const std::string sdir = state_root + "/clock";
        assert(mkdir(sdir.c_str(), 0700) == 0);
        int afd = open(assets_dir.c_str(), O_RDONLY | O_DIRECTORY);
        int sfd = open(sdir.c_str(), O_RDONLY | O_DIRECTORY);
        assert(afd >= 0 && sfd >= 0);

        std::string spoken;
        Hooks hooks;
        hooks.context = &spoken;
        hooks.announce = [](void* ctx, const std::string& text) {
            *static_cast<std::string*>(ctx) = text;
        };

        // 2026-12-02 13:05:00 UTC
        const int64_t wall_pm = 1796216700000LL;
        // 2026-12-02 00:00:00 UTC
        const int64_t wall_midnight = 1796169600000LL;
        uint64_t now = 1000;

        {
            Shell ui(afd, sfd, hooks);
            ui.resume(now, wall_pm);
            assert(ui.catalog(R"({"apps":[{"id":"42","name":"Plex"}],"inputs":[{"id":"9","name":"HDMI 3","connected":true}]})"));
            assert(ui.render());
            assert(!g_texts.empty() && g_texts[0].text == "13:05");

            // Open Home settings: Down -> Shortcuts, Right x3 -> Home settings, Select.
            tap(ui, Down, now);
            tap(ui, Right, now); tap(ui, Right, now); tap(ui, Right, now);
            tap(ui, Select, now);
            // Rows without only-list: 0=auto, 1=apps, 2=inputs, 3=idle, 4=clock, 5=recent, 6=groups.
            tap(ui, Down, now); tap(ui, Down, now); tap(ui, Down, now); tap(ui, Down, now);
            assert(spoken == "Clock format 24-hour");

            // Toggle with Select -> 12-hour
            tap(ui, Select, now);
            assert(spoken == "Clock format 12-hour");
            assert(read_prefs(sdir).get("alvidaa_clock_12h").get<bool>() == true);

            // Toggle with Right -> 24-hour, then Left -> 12-hour
            tap(ui, Right, now);
            assert(read_prefs(sdir).get("alvidaa_clock_12h").get<bool>() == false);
            tap(ui, Left, now);
            assert(read_prefs(sdir).get("alvidaa_clock_12h").get<bool>() == true);

            // Verify 12-hour rendering on Dock for 13:05 and 00:00.
            tap(ui, Home, now);
            assert(ui.render());
            assert(!g_texts.empty() && g_texts[0].text == "1:05 PM");

            now += 1000;
            ui.tick(now, wall_midnight);
            assert(ui.render());
            assert(!g_texts.empty() && g_texts[0].text == "12:00 AM");
        }

        // Persists across restart.
        {
            Shell ui(afd, sfd, hooks);
            ui.resume(now, wall_pm);
            assert(ui.catalog(R"({"apps":[],"inputs":[]})"));
            assert(ui.render());
            assert(!g_texts.empty() && g_texts[0].text == "1:05 PM");
        }

        close(afd); close(sfd);
    }

    // 2. Non-boolean alvidaa_clock_12h fails validation safely (read-only preserved mode).
    {
        const std::string sdir = state_root + "/invalid-clock";
        assert(mkdir(sdir.c_str(), 0700) == 0);
        std::ofstream(sdir + "/alvidaa-prefs.json") << R"({"alvidaa_clock_12h":"yes"})";
        assert(chmod((sdir + "/alvidaa-prefs.json").c_str(), 0600) == 0);
        int afd = open(assets_dir.c_str(), O_RDONLY | O_DIRECTORY);
        int sfd = open(sdir.c_str(), O_RDONLY | O_DIRECTORY);
        Shell ui(afd, sfd);
        assert(ui.status().find("Preferences could not be read") != std::string::npos);
        close(afd); close(sfd);
    }

    // 3. Burn-in-safe OLED idle clock drifts across 9 distinct bounded positions and resets on wake.
    {
        const std::string sdir = state_root + "/idle-drift";
        assert(mkdir(sdir.c_str(), 0700) == 0);
        std::ofstream(sdir + "/alvidaa-prefs.json") << R"({"alvidaa_idle_minutes":1,"alvidaa_clock_12h":true})";
        assert(chmod((sdir + "/alvidaa-prefs.json").c_str(), 0600) == 0);
        int afd = open(assets_dir.c_str(), O_RDONLY | O_DIRECTORY);
        int sfd = open(sdir.c_str(), O_RDONLY | O_DIRECTORY);

        Shell ui(afd, sfd);
        uint64_t now = 1000;
        int64_t wall = 1796216700000LL; // 13:05:00 UTC
        ui.resume(now, wall);
        assert(ui.catalog(R"({"apps":[],"inputs":[{"id":"9","name":"HDMI 3","connected":true}]})"));
        assert(ui.render());

        // Enter idle after 1 minute.
        now += 60000; wall += 60000;
        assert(ui.tick(now, wall));
        assert(ui.status().find("\"idle\":true") != std::string::npos);
        assert(ui.render());
        assert(g_texts.size() == 2);
        const std::pair<int, int> origin{g_texts[0].x, g_texts[0].y};
        assert(g_texts[0].text == "1:06 PM");

        std::set<std::pair<int, int>> positions;
        positions.insert(origin);
        for (int step = 1; step < 9; ++step) {
            now += 60000; wall += 60000;
            assert(ui.tick(now, wall));
            assert(ui.render());
            assert(g_texts.size() == 2);
            const auto& clk = g_texts[0];
            const auto& dt = g_texts[1];
            assert(clk.x >= 0 && clk.x + clk.w <= 1920);
            assert(clk.y >= 0 && clk.y + clk.h <= 1080);
            assert(dt.x >= 0 && dt.x + dt.w <= 1920);
            assert(dt.y >= 0 && dt.y + dt.h <= 1080);
            positions.insert({clk.x, clk.y});
        }
        assert(positions.size() == 9);

        // Next minute wraps cleanly back to origin.
        now += 60000; wall += 60000;
        assert(ui.tick(now, wall));
        assert(ui.render());
        assert(std::make_pair(g_texts[0].x, g_texts[0].y) == origin);

        // Wake key only wakes (stays on Dock) and resets drift step to origin on next idle.
        now += 60000; wall += 60000;
        assert(ui.tick(now, wall));
        assert(ui.render());
        assert(std::make_pair(g_texts[0].x, g_texts[0].y) != origin);
        tap(ui, Select, now);
        assert(ui.status().find("\"idle\":false") != std::string::npos);
        assert(ui.status().find("\"page\":0") != std::string::npos);

        now += 60000; wall += 60000;
        assert(ui.tick(now, wall));
        assert(ui.render());
        assert(std::make_pair(g_texts[0].x, g_texts[0].y) == origin);

        close(afd); close(sfd);
    }

    std::cout << "parity tests passed\n";
    return 0;
}
'''


class NativeParityTests(unittest.TestCase):
    def test_clock_12h_and_idle_drift(self):
        with tempfile.TemporaryDirectory(prefix='native-parity-') as directory:
            root = Path(directory)
            harness = root / 'parity_tests.cpp'
            harness.write_text(HARNESS, encoding='utf-8')
            binary = root / 'parity_tests'
            subprocess.run(
                [
                    'c++', '-std=c++11', '-O1', '-Wall', '-Wextra', '-Werror',
                    '-D_POSIX_C_SOURCE=200809L',
                    '-I' + str(HERE),
                    str(HERE / 'alvidaa/shell.cpp'),
                    str(harness),
                    '-o', str(binary),
                ],
                check=True,
                timeout=60,
            )
            assets = root / 'assets'
            state = root / 'state'
            assets.mkdir(mode=0o700)
            state.mkdir(mode=0o700)
            result = subprocess.run(
                [str(binary), str(assets), str(state)],
                capture_output=True,
                text=True,
                timeout=15,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('parity tests passed', result.stdout)


if __name__ == '__main__':
    unittest.main()
