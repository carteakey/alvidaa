"""Host tests for physical-input no-signal debounce, drift, and GPU overlay rendering."""
import json
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent

TRACKER_TEST = r'''
#include "native_source_signal.hpp"
#include <cassert>

int main() {
    native_source::SignalTracker s;
    assert(!s.active && !s.shown && !s.due_for_poll(1000));

    s.activate("HDMI3");
    assert(s.active && s.input == "HDMI3" && s.due_for_poll(1000));

    // Transient read failure fails closed: never shows no-signal.
    assert(!s.observe(1000, false, false, "HDMI3"));
    assert(!s.shown && s.no_signal_since_ms == 0);
    assert(!s.due_for_poll(1499));
    assert(s.due_for_poll(1500));

    // Signal present keeps card hidden.
    assert(!s.observe(1500, true, true, "HDMI3"));
    assert(!s.shown && s.has_signal);

    // Signal drops at t=2000: debounced for 2000 ms (not shown before t=4000).
    assert(!s.observe(2000, true, false, "HDMI3"));
    assert(!s.shown && !s.has_signal && s.no_signal_since_ms == 2000);
    assert(!s.tick(3999));
    assert(!s.shown);

    // At t=4000 (2000 ms elapsed): card appears at drift step 0.
    assert(s.tick(4000));
    assert(s.shown && s.drift_step == 0);

    // Label update while shown marks dirty.
    assert(s.observe(4500, true, false, "Console"));
    assert(s.label == "Console" && s.shown);

    // Burn-in drift advances every 5000 ms.
    assert(!s.tick(8999));
    assert(s.drift_step == 0);
    assert(s.tick(9000));
    assert(s.drift_step == 1);
    assert(s.tick(14000));
    assert(s.drift_step == 2);

    // Transient RPC error while shown does not flicker or hide.
    assert(!s.observe(14500, false, true, "Console"));
    assert(s.shown);

    // Signal returns: immediately hides and resets drift.
    assert(s.observe(15000, true, true, "Console"));
    assert(!s.shown && s.has_signal && s.drift_step == 0 && s.no_signal_since_ms == 0);

    // Re-activating a different input resets cleanly.
    s.observe(16000, true, false, "Console");
    s.tick(18000);
    assert(s.shown);
    s.activate("HDMI1");
    assert(!s.shown && s.input == "HDMI1" && s.has_signal);
    return 0;
}
'''

RENDER_TEST = r'''
#include "alvidaa/shell.hpp"
#include <cassert>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

static uint64_t hash_pixels(const uint32_t* px, size_t count) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < count; i += 17) {
        h ^= px[i];
        h *= 1099511628211ULL;
    }
    return h;
}

int main(int argc, char** argv) {
    assert(argc == 3);
    int a = open(argv[1], O_RDONLY | O_DIRECTORY);
    int s = open(argv[2], O_RDONLY | O_DIRECTORY);
    assert(a >= 0 && s >= 0);

    alvidaa::Shell shell(a, s);
    shell.resume(1000, 1700000000000LL);
    assert(shell.catalog("{\"apps\":[],\"inputs\":[{\"id\":\"HDMI3\",\"name\":\"HDMI3\",\"connected\":false}]}"));
    assert(shell.render(nullptr));
    assert(shell.missingGlyphs() == 0);
    const uint64_t home_hash = hash_pixels(shell.hostPixels(), 1920 * 1080);

    // Enter no-signal overlay at drift step 0.
    shell.setNoSignal(true, "HDMI3", "HDMI3", 0);
    assert(shell.tick(2000, 1700000001000LL));
    assert(shell.render(nullptr));
    assert(shell.missingGlyphs() == 0);
    const uint64_t step0_hash = hash_pixels(shell.hostPixels(), 1920 * 1080);
    assert(step0_hash != home_hash);

    // Advance drift step 0 -> 1: pixels must move.
    shell.setNoSignal(true, "HDMI3", "HDMI3", 1);
    assert(shell.tick(7000, 1700000006000LL));
    assert(shell.render(nullptr));
    assert(shell.missingGlyphs() == 0);
    const uint64_t step1_hash = hash_pixels(shell.hostPixels(), 1920 * 1080);
    assert(step1_hash != step0_hash && step1_hash != home_hash);

    // Exit no-signal overlay: restores launcher pixels cleanly.
    shell.setNoSignal(false, "", "", 0);
    assert(shell.tick(8000, 1700000007000LL));
    assert(shell.render(nullptr));
    assert(shell.missingGlyphs() == 0);
    const uint64_t restored_hash = hash_pixels(shell.hostPixels(), 1920 * 1080);
    assert(restored_hash == home_hash);

    assert(shell.suspend());
    close(a);
    close(s);
    return 0;
}
'''


class NativeSourceSignalTests(unittest.TestCase):
    def test_signal_tracker_state_machine(self):
        with tempfile.TemporaryDirectory(prefix='source-signal-test-') as tmp:
            root = Path(tmp)
            src = root / 'tracker.cpp'
            bin_path = root / 'tracker'
            src.write_text(TRACKER_TEST)
            subprocess.run(
                ['c++', '-std=c++11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-I' + str(HERE), str(src), '-o', str(bin_path)],
                check=True, timeout=60,
            )
            subprocess.run([str(bin_path)], check=True, timeout=15)

    def test_no_signal_gpu_render_and_drift(self):
        with tempfile.TemporaryDirectory(prefix='source-signal-render-') as tmp:
            root = Path(tmp)
            assets = root / 'assets'
            state = root / 'state'
            assets.mkdir(mode=0o700)
            state.mkdir(mode=0o700)
            assets.chmod(0o700)
            state.chmod(0o700)
            subprocess.run(
                ['node', '-e',
                 f'require({json.dumps(str(HERE / "alvidaa/assets.cjs"))}).prepareAssets({json.dumps(str(assets))});'],
                check=True, timeout=60,
            )
            (state / 'catalog.json').write_text(json.dumps({'apps': [], 'inputs': [{'id': 'HDMI3', 'name': 'HDMI3', 'connected': False}]}))

            flags = subprocess.check_output(['pkg-config', '--cflags', 'freetype2', 'harfbuzz'], text=True).split()
            libs = subprocess.check_output(['pkg-config', '--libs', 'freetype2', 'harfbuzz'], text=True).split()
            gl_libs = subprocess.check_output(['pkg-config', '--libs', 'egl', 'glesv2'], text=True).split()
            includes = ['-I' + str(HERE / 'emulator/include'), '-I' + str(HERE), '-I' + str(HERE / 'fmtv')]
            defines = ['-D_POSIX_C_SOURCE=200809L', '-DFMTV_HOST_PBUFFER', '-DFMTV_RASTER_TEST', '-DALVIDAA_FMTV_GL']
            objects = []
            for name in ['fmtv/raster.c', 'fmtv/gl_raster.c', 'alvidaa/shell.cpp']:
                cpp = name.endswith('.cpp')
                obj = root / (Path(name).name + '.o')
                subprocess.run(
                    ['c++' if cpp else 'cc', '-std=c++11' if cpp else '-std=c11',
                     *defines, '-O1', '-Wall', '-Wextra', '-Werror',
                     *includes, *flags, '-c', str(HERE / name), '-o', str(obj)],
                    check=True, timeout=60,
                )
                objects.append(str(obj))
            src = root / 'render_test.cpp'
            bin_path = root / 'render_test'
            src.write_text(RENDER_TEST)
            subprocess.run(
                ['c++', '-std=c++11', *defines, '-O1', '-Wall', '-Wextra', '-Werror',
                 *includes, *flags, str(src), *objects, *libs, *gl_libs, '-lz', '-ldl', '-lm', '-lpthread', '-o', str(bin_path)],
                check=True, timeout=60,
            )
            subprocess.run([str(bin_path), str(assets), str(state)], check=True, timeout=30)


if __name__ == '__main__':
    unittest.main()
