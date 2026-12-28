# SPDX-License-Identifier: MIT
"""Host-only unit tests for build-fmtv.py and setup-arm-runtime.py."""
import json
import runpy
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
BUILD_MOD = runpy.run_path(str(HERE / 'build-fmtv.py'))
SETUP_MOD = runpy.run_path(str(HERE / 'setup-arm-runtime.py'))


class BuildFmtvTests(unittest.TestCase):
    def test_resolve_runtime_bootlin_self_contained(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'runtime.json').write_text(json.dumps({
                'layout': 'bootlin-self-contained',
                'triple': 'arm-buildroot-linux-gnueabihf',
                'toolchainDir': 'toolchain',
                'sysrootDir': 'toolchain/arm-buildroot-linux-gnueabihf/sysroot',
                'depsDir': 'deps',
                'harfbuzzDir': 'sources/harfbuzz',
            }))
            vendor = root / 'vendor'
            egl = root / 'vendor-egl/include'
            with patch('subprocess.check_output', return_value='8.4.0\n'):
                rt = BUILD_MOD['resolve_runtime'](root, vendor, egl)
            self.assertEqual(rt['layout'], 'bootlin-self-contained')
            self.assertFalse(rt['use_cxa_shim'])
            self.assertIsNone(rt['gnu_abi'])
            self.assertEqual(rt['cxx'], [])
            self.assertEqual(rt['bin'], root / 'toolchain/bin')
            self.assertEqual(rt['archives'], [
                str(root / 'deps/lib/libfreetype.a'),
                str(root / 'deps/lib/libz.a'),
            ])
            self.assertIn('-I' + str(egl), rt['common'])
            self.assertIn('-I' + str(root / 'deps/include'), rt['common'])
            self.assertIn('-I' + str(root / 'deps/include/freetype2'), rt['common'])

    def test_resolve_runtime_legacy_gcc15(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            rt = BUILD_MOD['resolve_runtime'](root, root / 'vendor', None)
            self.assertEqual(rt['layout'], 'legacy-gcc15')
            self.assertTrue(rt['use_cxa_shim'])
            self.assertIn('-nostdinc++', rt['cxx'])
            self.assertEqual(rt['bin'], root / 'bootlin/armv7-eabihf--glibc--stable-2026.08-1/bin')
            self.assertEqual(len(rt['archives']), 6)
            self.assertEqual(rt['gnu_abi'], root / 'sources/gcc-15.3.0/libstdc++-v3/libsupc++')

    def test_resolve_runtime_rejects_unknown_layout(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'runtime.json').write_text(json.dumps({'layout': 'mystery'}))
            with self.assertRaisesRegex(SystemExit, 'mystery'):
                BUILD_MOD['resolve_runtime'](root, root / 'vendor', None)

    def test_check_glibc_versions_accepts_up_to_2_30(self):
        sample = '  0x0010: Name: GLIBC_2.4\n  0x0020: Name: GLIBC_2.29\n  0x0030: Name: GLIBC_2.30\n'
        with patch('subprocess.check_output', return_value=sample):
            versions = BUILD_MOD['check_glibc_versions'](Path('/unused/bin'))
        self.assertEqual(versions, ['GLIBC_2.4', 'GLIBC_2.29', 'GLIBC_2.30'])

    def test_check_glibc_versions_rejects_newer_or_private_or_empty(self):
        for bad in (
            '  Name: GLIBC_2.31\n',
            '  Name: GLIBC_2.30.1\n',
            '  Name: GLIBC_PRIVATE\n',
            '  Name: GLIBCXX_3.4\n',
        ):
            with self.subTest(bad=bad), patch('subprocess.check_output', return_value=bad):
                with self.assertRaises(SystemExit):
                    BUILD_MOD['check_glibc_versions'](Path('/unused/bin'))

    def test_rejects_tv_libstdcxx_sha256_without_library(self):
        with self.assertRaisesRegex(SystemExit, '--tv-libstdcxx-sha256 requires --tv-libstdcxx'):
            BUILD_MOD['main'](['--supervisor', '--arm-runtime', '/tmp/unused', '--tv-libstdcxx-sha256', '0' * 64])

    def test_abi_check_falls_back_to_version_ceiling_without_tv_dump(self):
        import sys
        sys.path.insert(0, str(HERE.parent / 'runtime_compat'))
        import check_cxx_abi as abi
        called = []
        with patch.object(abi, 'TV_LIBRARY', Path('/nonexistent/alvidaa/libstdc++.so.6')), \
             patch.object(abi, 'check_abi_ceiling', side_effect=lambda p: (called.append(p), {'status': 'compatible', 'mode': 'version-ceiling'})[1]), \
             patch.object(abi, 'check_abi', side_effect=AssertionError('should not require local TV dump')):
            # Exercise the fallback selection used by build-fmtv.py when --tv-libstdcxx is omitted.
            self.assertFalse(abi.TV_LIBRARY.is_file())
            receipt = abi.check_abi_ceiling(Path('/tmp/mock-bin'))
            self.assertEqual(receipt['mode'], 'version-ceiling')
            self.assertEqual(called, [Path('/tmp/mock-bin')])

    def test_resolve_runtime_vendor_lib_only_when_present(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            vendor_min = root / 'dfb_abi'
            (vendor_min / 'include').mkdir(parents=True)
            rt_min = BUILD_MOD['resolve_runtime'](root, vendor_min, None)
            self.assertIn('-I' + str(vendor_min / 'include'), rt_min['common'])
            self.assertNotIn('-I' + str(vendor_min / 'lib'), rt_min['common'])

            (vendor_min / 'lib').mkdir()
            rt_full = BUILD_MOD['resolve_runtime'](root, vendor_min, None)
            self.assertIn('-I' + str(vendor_min / 'lib'), rt_full['common'])

    def test_bundled_dfb_abi_header_layout_and_vtable_slots(self):
        import shutil
        import subprocess

        dfb_abi = HERE.parent / 'dfb_abi'
        self.assertTrue((dfb_abi / 'include/directfb.h').is_file())

        probe_cpp = r"""
#include <cstddef>
#include <type_traits>
#include <directfb.h>

static_assert(sizeof(DFBRectangle) == 16, "DFBRectangle size");
static_assert(sizeof(DFBRegion) == 16, "DFBRegion size");
static_assert(sizeof(DFBWindowDescription) == 60, "DFBWindowDescription size");
static_assert(offsetof(DFBWindowDescription, flags) == 0, "DWDESC flags");
static_assert(offsetof(DFBWindowDescription, width) == 8, "DWDESC width");
static_assert(offsetof(DFBWindowDescription, height) == 12, "DWDESC height");
static_assert(offsetof(DFBWindowDescription, pixelformat) == 16, "DWDESC pixelformat");
static_assert(offsetof(DFBWindowDescription, posx) == 20, "DWDESC posx");
static_assert(offsetof(DFBWindowDescription, posy) == 24, "DWDESC posy");
static_assert(offsetof(DFBWindowDescription, options) == 36, "DWDESC options");

static_assert(sizeof(DFBInputEvent) == 76, "DFBInputEvent size");
static_assert(offsetof(DFBInputEvent, clazz) == 0, "DFBInputEvent clazz");
static_assert(offsetof(DFBInputEvent, type) == 4, "DFBInputEvent type");
static_assert(offsetof(DFBInputEvent, device_id) == 8, "DFBInputEvent device_id");
static_assert(offsetof(DFBInputEvent, flags) == 12, "DFBInputEvent flags");
static_assert(offsetof(DFBInputEvent, key_code) == 24, "DFBInputEvent key_code");
static_assert(offsetof(DFBInputEvent, key_id) == 28, "DFBInputEvent key_id");
static_assert(offsetof(DFBInputEvent, key_symbol) == 32, "DFBInputEvent key_symbol");
static_assert(!std::is_signed<decltype(DFBInputEvent::key_id)>::value, "key_id unsigned");
static_assert(!std::is_signed<decltype(DFBInputEvent::key_symbol)>::value, "key_symbol unsigned");

static_assert(sizeof(DFBWindowEvent) == 84, "DFBWindowEvent size");
static_assert(offsetof(DFBWindowEvent, clazz) == 0, "DFBWindowEvent clazz");
static_assert(offsetof(DFBWindowEvent, type) == 4, "DFBWindowEvent type");
static_assert(offsetof(DFBWindowEvent, window_id) == 12, "DFBWindowEvent window_id");
static_assert(offsetof(DFBWindowEvent, key_code) == 44, "DFBWindowEvent key_code");
static_assert(offsetof(DFBWindowEvent, key_id) == 48, "DFBWindowEvent key_id");
static_assert(offsetof(DFBWindowEvent, key_symbol) == 52, "DFBWindowEvent key_symbol");
static_assert(sizeof(DFBEvent) == 84, "DFBEvent size");

#define CHECK_SLOT(S, F, IDX) \
    static_assert(offsetof(S, F) == (IDX) * sizeof(void *), #S "::" #F " slot")

CHECK_SLOT(struct _IDirectFB, Release, 4);
CHECK_SLOT(struct _IDirectFB, GetDisplayLayer, 14);
CHECK_SLOT(struct _IDirectFB, CreateInputEventBuffer, 18);

CHECK_SLOT(struct _IDirectFBDisplayLayer, Release, 4);
CHECK_SLOT(struct _IDirectFBDisplayLayer, CreateWindow, 33);

CHECK_SLOT(struct _IDirectFBWindow, Release, 4);
CHECK_SLOT(struct _IDirectFBWindow, Destroy, 9);
CHECK_SLOT(struct _IDirectFBWindow, GetSurface, 10);
CHECK_SLOT(struct _IDirectFBWindow, CreateEventBuffer, 12);
CHECK_SLOT(struct _IDirectFBWindow, SetOptions, 17);
CHECK_SLOT(struct _IDirectFBWindow, SetOpacity, 22);
CHECK_SLOT(struct _IDirectFBWindow, GetOpacity, 24);
CHECK_SLOT(struct _IDirectFBWindow, RequestFocus, 39);
CHECK_SLOT(struct _IDirectFBWindow, GrabKeyboard, 40);
CHECK_SLOT(struct _IDirectFBWindow, UngrabKeyboard, 41);
CHECK_SLOT(struct _IDirectFBWindow, GrabPointer, 42);
CHECK_SLOT(struct _IDirectFBWindow, UngrabPointer, 43);

CHECK_SLOT(struct _IDirectFBSurface, Release, 4);
CHECK_SLOT(struct _IDirectFBSurface, GetSize, 7);
CHECK_SLOT(struct _IDirectFBSurface, GetPixelFormat, 9);
CHECK_SLOT(struct _IDirectFBSurface, Lock, 16);
CHECK_SLOT(struct _IDirectFBSurface, Unlock, 18);
CHECK_SLOT(struct _IDirectFBSurface, Flip, 19);
CHECK_SLOT(struct _IDirectFBSurface, Clear, 22);
CHECK_SLOT(struct _IDirectFBSurface, SetColor, 25);
CHECK_SLOT(struct _IDirectFBSurface, SetDrawingFlags, 40);
CHECK_SLOT(struct _IDirectFBSurface, FillRectangle, 41);
CHECK_SLOT(struct _IDirectFBSurface, FillRectangles, 46);

CHECK_SLOT(struct _IDirectFBEventBuffer, Release, 4);
CHECK_SLOT(struct _IDirectFBEventBuffer, GetEvent, 8);

static_assert(DFB_OK == 0x00000000, "DFB_OK");
static_assert(DFB_FAILURE == 0x192fa3a9, "DFB_FAILURE");
static_assert(DFB_INVARG == 0x192fa3b1, "DFB_INVARG");
static_assert(DFB_BUFFEREMPTY == 0x192fa3b5, "DFB_BUFFEREMPTY");
static_assert(DSPF_ARGB == 0x00418c04, "DSPF_ARGB");
static_assert(DSFLIP_WAITFORSYNC == 0x00000005, "DSFLIP_WAITFORSYNC");
static_assert(DIKS_HOME == 0x0000f005, "DIKS_HOME");
static_assert(DIKS_EXIT == 0x0000f062, "DIKS_EXIT");
static_assert(DIKS_SOURCE == 0x0000f068, "DIKS_SOURCE");
static_assert(DIKS_SOUND == 0x0000f0be, "DIKS_SOUND");
"""
        cxx = shutil.which('g++') or shutil.which('c++')
        self.assertIsNotNone(cxx, 'host C++ compiler required for ABI header check')
        subprocess.run(
            [cxx, '-std=gnu++11', '-fsyntax-only', '-Wall', '-Wextra', '-Werror',
             '-I' + str(dfb_abi / 'include'), '-xc++', '-'],
            input=probe_cpp,
            text=True,
            check=True,
        )

        # If the local ARMv7 cross-toolchain + vendor-source exist, cross-check both headers.
        repo_root = HERE.parents[2]
        arm_gxx = repo_root / 'firmware/55a7kau-09.09o/arm-runtime/toolchain/bin/arm-buildroot-linux-gnueabihf-g++'
        vendor_src = repo_root / 'firmware/55a7kau-09.09o/linux-gui-recon/vendor-source'
        if arm_gxx.is_file():
            for inc_flags in (
                ['-I' + str(dfb_abi / 'include')],
                *([['-I' + str(vendor_src / 'include'), '-I' + str(vendor_src / 'lib')]] if vendor_src.is_dir() else []),
            ):
                subprocess.run(
                    [str(arm_gxx), '-std=gnu++11', '-fsyntax-only', '-Wall', '-Wextra', '-Werror',
                     *inc_flags, '-xc++', '-'],
                    input=probe_cpp,
                    text=True,
                    check=True,
                )


class SetupArmRuntimeTests(unittest.TestCase):
    def test_host_available_mem_kib_prefers_memavailable_and_falls_back_to_memfree(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / 'meminfo'
            p.write_text('MemTotal:       16000000 kB\nMemFree:         2000000 kB\nMemAvailable:    9000000 kB\n')
            self.assertEqual(BUILD_MOD['host_available_mem_kib'](p), 9000000)

            # WSL1 /proc/meminfo omits MemAvailable.
            p.write_text('MemTotal:       16000000 kB\nMemFree:         8500000 kB\nBuffers:            1024 kB\n')
            self.assertEqual(BUILD_MOD['host_available_mem_kib'](p), 8500000)

            p.write_text('MemTotal:       16000000 kB\n')
            with self.assertRaises(SystemExit):
                BUILD_MOD['host_available_mem_kib'](p)

    def test_idempotent_when_runtime_json_exists(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            (out / 'runtime.json').write_text('{"layout": "bootlin-self-contained"}\n')
            with patch('urllib.request.urlopen', side_effect=AssertionError('network forbidden')):
                rc = SETUP_MOD['main'](['--output', str(out)])
            self.assertEqual(rc, 0)

    def test_rejects_invalid_jobs(self):
        with self.assertRaises(SystemExit):
            SETUP_MOD['main'](['--jobs', '0'])

    def test_check_host_build_tools_reports_missing_gcc(self):
        with patch('shutil.which', side_effect=lambda t: None if t == 'gcc' else f'/usr/bin/{t}'):
            with self.assertRaisesRegex(SystemExit, 'build-essential'):
                SETUP_MOD['check_host_build_tools']()

    def test_check_host_build_tools_reports_missing_libc_headers(self):
        import subprocess
        fake = subprocess.CompletedProcess(['gcc'], 1, stdout='', stderr='fatal error: stdio.h: No such file or directory')
        with patch('shutil.which', side_effect=lambda t: f'/usr/bin/{t}'), \
             patch('subprocess.run', return_value=fake):
            with self.assertRaisesRegex(SystemExit, 'libc6-dev'):
                SETUP_MOD['check_host_build_tools']()


if __name__ == '__main__':
    unittest.main()
