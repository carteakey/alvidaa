#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host-only unit tests for tv-runner/prepare-assets.py."""

import hashlib
import json
import runpy
import shutil
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
SCRIPT = HERE / 'prepare-assets.py'
MOD = runpy.run_path(str(SCRIPT))


def decode_fra(blob: bytes) -> tuple[int, int, bytes]:
    magic = blob[:4]
    if magic not in (b'FRA1', b'FRA2'):
        raise AssertionError(f'unexpected magic {magic!r}')
    w, h = struct.unpack('<II', blob[4:12])
    raw = zlib.decompress(blob[12:]) if magic == b'FRA2' else blob[12:]
    if len(raw) != w * h * 4:
        raise AssertionError(f'pixel buffer mismatch: got {len(raw)}, expected {w * h * 4}')
    return w, h, raw


class PrepareAssetsTests(unittest.TestCase):
    def test_missing_rsvg_convert_raises_actionable_error(self) -> None:
        with patch('shutil.which', return_value=None):
            with self.assertRaisesRegex(SystemExit, 'librsvg2-bin'):
                MOD['check_rsvg_convert']()

    def test_prepare_assets_end_to_end_and_parity_with_assets_cjs(self) -> None:
        if not shutil.which('rsvg-convert'):
            self.skipTest('rsvg-convert not installed')
        if not shutil.which('go'):
            try:
                import PIL.Image  # noqa: F401
            except ImportError:
                self.skipTest('neither go nor Pillow installed')

        with tempfile.TemporaryDirectory(prefix='alvidaa-prep-test-') as td:
            py_dir = Path(td) / 'py-assets'
            proc = subprocess.run(
                ['python3', str(SCRIPT), '--output', str(py_dir)],
                check=True,
                capture_output=True,
                text=True,
            )
            summary = json.loads(proc.stdout)
            self.assertIn(summary['converter'], ('go', 'pillow'))
            self.assertGreater(summary['fileCount'], 50)

            # No host converter ELF left in the TV-ready output directory.
            self.assertFalse((py_dir / 'image-asset').exists())

            manifest = json.loads((py_dir / 'assets.json').read_text(encoding='utf-8'))
            self.assertEqual(manifest['version'], 1)
            for required in (
                'Inter.ttf',
                'fonts.list',
                'wallpaper.rgba',
                'wallpaper_fjord.rgba',
                'wallpaper_waves.rgba',
                'art_tv.rgba',
                'hw_ps5.rgba',
                'LICENSE-alvidaa.txt',
                'LICENSE-device-art.txt',
            ):
                self.assertIn(required, manifest['files'], f'missing {required}')

            for name, entry in manifest['files'].items():
                p = py_dir / name
                self.assertTrue(p.is_file(), f'missing file {name}')
                self.assertEqual(p.stat().st_mode & 0o022, 0, f'file {name} must not be group/other-writable')
                blob = p.read_bytes()
                self.assertEqual(len(blob), entry['bytes'])
                self.assertEqual(hashlib.sha256(blob).hexdigest(), entry['sha256'])
                if name.endswith('.rgba'):
                    w, h, _ = decode_fra(blob)
                    self.assertGreater(w, 0)
                    self.assertGreater(h, 0)

            # If Node.js is available on this host, verify exact decoded-pixel parity with alvidaa/assets.cjs.
            if shutil.which('node') and summary['converter'] == 'go':
                js_dir = Path(td) / 'js-assets'
                subprocess.run(
                    ['node', '-e', f"require({str(HERE.parent / 'alvidaa/assets.cjs')!r}).prepareAssets({str(js_dir)!r})"],
                    check=True,
                )
                js_files = {p.name for p in js_dir.iterdir()} - {'image-asset', 'locales.json', 'assets.json'}
                py_files = {p.name for p in py_dir.iterdir()} - {'assets.json'}
                self.assertEqual(py_files, js_files)
                for name in sorted(py_files):
                    bp = (py_dir / name).read_bytes()
                    bj = (js_dir / name).read_bytes()
                    if bp != bj:
                        self.assertTrue(name.endswith('.rgba'), f'unexpected byte diff in {name}')
                        self.assertEqual(decode_fra(bp), decode_fra(bj), f'pixel diff in {name}')


if __name__ == '__main__':
    unittest.main()
