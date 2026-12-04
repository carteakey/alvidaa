#!/usr/bin/env python3
"""Offline fixed-contract/native-renderer settings checks; never loads vendor code."""
import os
import shlex
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent


class NativeSettingsWorkflows(unittest.TestCase):
    def run_command(self, arguments):
        subprocess.run([str(arg) for arg in arguments], check=True, timeout=60)

    def test_controller_contracts_and_async_boundaries(self):
        with tempfile.TemporaryDirectory(prefix='.settings-controller-', dir=ROOT) as output:
            binary = Path(output) / 'controller'
            self.run_command(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror',
                              ROOT / 'settings_tests/controller.cpp', '-o', binary])
            self.run_command([binary])

    def test_extended_settings_workflows(self):
        with tempfile.TemporaryDirectory(prefix='.settings-extended-', dir=ROOT) as output:
            binary = Path(output) / 'extended'
            self.run_command(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror',
                              ROOT / 'settings_tests/extended.cpp', '-o', binary])
            self.run_command([binary])

    def test_native_raster_dialogs_and_existing_home_smoke(self):
        assets_path = os.environ.get('ALVIDAA_SETTINGS_TEST_ASSETS')
        if not assets_path:
            self.skipTest('set ALVIDAA_SETTINGS_TEST_ASSETS to read-only host native assets')
        assets = Path(assets_path)
        if not assets.is_dir():
            self.skipTest('host native assets required; set ALVIDAA_SETTINGS_TEST_ASSETS')
        flags = shlex.split(subprocess.check_output(
            ['pkg-config', '--cflags', '--libs', 'freetype2', 'harfbuzz'], text=True))
        with tempfile.TemporaryDirectory(prefix='.settings-raster-', dir=ROOT) as output:
            output = Path(output)
            raster = output / 'raster.o'
            gl_raster = output / 'gl_raster.o'
            self.run_command(['gcc', '-std=c11', '-D_GNU_SOURCE', '-DFMTV_HOST_PBUFFER', '-O1', '-c',
                              ROOT / 'fmtv/raster.c', '-o', raster, *flags])
            self.run_command(['gcc', '-std=c11', '-D_GNU_SOURCE', '-DFMTV_HOST_PBUFFER', '-O1', '-c',
                              ROOT / 'fmtv/gl_raster.c', '-o', gl_raster])
            for name, source in [('settings', 'settings_tests/raster_smoke.cpp'),
                                 ('home', 'alvidaa/smoke.cpp'),
                                 ('app-groups', 'alvidaa/app_groups_tests.cpp')]:
                binary = output / name
                state = output / (name + '-state')
                state.mkdir(mode=0o700)
                self.run_command(['g++', '-std=c++11', '-DFMTV_HOST_PBUFFER', '-Wall', '-Wextra', '-Werror', '-O1',
                                  '-I', ROOT / 'emulator/include',
                                  ROOT / source, ROOT / 'alvidaa/shell.cpp',
                                  ROOT / 'alvidaa/c_api.cpp', ROOT / 'alvidaa/presentation.cpp', raster, gl_raster,
                                  '-o', binary, *(['-Wl,--wrap=write,--wrap=fsync,--wrap=renameat']
                                                 if name == 'app-groups' else []), *flags, '-lz', '-lm', '-ldl', '-lpthread'])
                self.run_command([binary, assets, state])


if __name__ == '__main__':
    unittest.main()
