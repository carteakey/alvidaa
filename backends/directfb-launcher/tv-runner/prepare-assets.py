#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare standalone DirectFB native UI assets without requiring Node.js.

Reproduces backends/directfb-launcher/alvidaa/assets.cjs (and fmtv/assets.cjs)
in pure Python + rsvg-convert + either Go (preferred, exact image-asset parity)
or Pillow (fallback when Go is unavailable). Suitable for Linux and WSL1 hosts
where Linux Node.js binaries fail with Exec format error.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
DIRECTFB_DIR = HERE.parent
ROOT = DIRECTFB_DIR.parents[1]

UPSTREAM_DIR = ROOT / 'tools/launcher-host/third-party/free-my-tv/upstream'
UPSTREAM_REVISION = 'f2d984c51edca1544e39f2d44cdf86b75b0b6703'
ALVIDAA_DIR = DIRECTFB_DIR / 'alvidaa'
ALVIDAA_REF_DIR = ALVIDAA_DIR / 'reference'
LANE3_ART_DIR = ROOT / 'tools/launcher-host/input-art'
IMAGE_GO_SRC = DIRECTFB_DIR / 'fmtv/image/main.go'

NOTO_SEARCH_DIRS = (
    Path('/usr/share/fonts/noto'),
    Path('/usr/share/fonts/truetype/noto'),
    Path('/usr/share/fonts/google-noto'),
    Path('/usr/local/share/fonts'),
)
NOTO_LICENSES = (
    Path('/usr/share/licenses/noto-fonts/LICENSE'),
    Path('/usr/share/doc/fonts-noto-core/copyright'),
    Path('/usr/share/licenses/google-noto-sans-fonts/OFL.txt'),
)
CJK_PINS = (
    ('NotoSansCJKsc-Regular.otf', '2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b'),
    ('OFL-CJK.txt', '6a73f9541c2de74158c0e7cf6b0a58ef774f5a780bf191f2d7ec9cc53efe2bf2'),
)

SAFE_ASSET_RE = re.compile(r'^[\w-]+$')
UPSTREAM_ICON_RE = re.compile(r'^(symbols|icons)/.+\.(png|svg)$')


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def write_file(path: Path, data: bytes, mode: int = 0o644) -> None:
    tmp = path.with_name(f'.{path.name}.tmp.{os.getpid()}')
    tmp.write_bytes(data)
    os.chmod(tmp, mode)
    tmp.replace(path)


def compress_fra1(fra1: bytes) -> bytes:
    """Wrap a FRA1 image in FRA2 when zlib compression saves space."""
    if len(fra1) < 12 or fra1[:4] != b'FRA1':
        raise ValueError('invalid FRA1 payload')
    raw_pixels = fra1[12:]
    compressed = zlib.compress(raw_pixels, 9)
    if len(compressed) >= len(raw_pixels):
        return fra1
    return b'FRA2' + fra1[4:12] + compressed


def render_procedural_wallpaper_fra2() -> bytes:
    """Render the deterministic alvidaa procedural wallpaper (1920x1080) to FRA2.

    Matches backends/directfb-launcher/alvidaa/reference/wallpaper.cjs pixel-for-pixel.
    """
    width = 1920
    height = 1080
    sqrt = math.sqrt
    floor = math.floor

    # Precompute per-x terms for the 3 radial glows and vignette.
    cx1, cy1, inv_r1 = width * 0.5, -height * 0.15, 1.0 / (width * 0.95)
    cx2, cy2, inv_r2 = width * 0.35, -height * 0.05, 1.0 / (width * 0.75)
    cx3, cy3, inv_r3 = float(width), float(height), 1.0 / (width * 0.85)
    half_w = width * 0.5
    half_h = height * 0.5
    inv_hw = 1.0 / half_w
    inv_hh = 1.0 / half_h

    dx1_sq = [((x - cx1) * inv_r1) ** 2 for x in range(width)]
    dx2_sq = [((x - cx2) * inv_r2) ** 2 for x in range(width)]
    dx3_sq = [((x - cx3) * inv_r3) ** 2 for x in range(width)]
    vx_sq = [((x - half_w) * inv_hw) ** 2 for x in range(width)]
    x_noise = [(x * 73856093) & 3 for x in range(width)]

    buf = bytearray(width * height * 4)
    pos = 0
    for y in range(height):
        dy1_sq = ((y - cy1) * inv_r1) ** 2
        dy2_sq = ((y - cy2) * inv_r2) ** 2
        dy3_sq = ((y - cy3) * inv_r3) ** 2
        vy_sq = ((y - half_h) * inv_hh) ** 2
        yn = (y * 19349663) & 3

        for x in range(width):
            r = 7.0
            g = 8.0
            b = 12.0

            d2 = dx1_sq[x] + dy1_sq
            if d2 < 1.0:
                f = (1.0 - sqrt(d2))
                f = f * f * 0.10
                r += 56.0 * f
                g += 189.0 * f
                b += 248.0 * f

            d2 = dx2_sq[x] + dy2_sq
            if d2 < 1.0:
                f = (1.0 - sqrt(d2))
                f = f * f * 0.06
                r += 99.0 * f
                g += 102.0 * f
                b += 241.0 * f

            d2 = dx3_sq[x] + dy3_sq
            if d2 < 1.0:
                f = (1.0 - sqrt(d2))
                f = f * f * 0.12
                r += 99.0 * f
                g += 102.0 * f
                b += 241.0 * f

            vd2 = vx_sq[x] + vy_sq
            vig = 1.0 - 0.35 * (1.0 if vd2 >= 1.0 else sqrt(vd2))
            r *= vig
            g *= vig
            b *= vig

            n = (x_noise[x] ^ yn) - 1.5
            r += n
            g += n
            b += n

            ri = 0 if r < 0.0 else (255 if r > 255.0 else int(floor(r + 0.5)))
            gi = 0 if g < 0.0 else (255 if g > 255.0 else int(floor(g + 0.5)))
            bi = 0 if b < 0.0 else (255 if b > 255.0 else int(floor(b + 0.5)))

            # Little-endian 0xAARRGGBB -> bytes [B, G, R, A]
            buf[pos] = bi
            buf[pos + 1] = gi
            buf[pos + 2] = ri
            buf[pos + 3] = 255
            pos += 4

    fra1 = b'FRA1' + struct.pack('<II', width, height) + bytes(buf)
    return compress_fra1(fra1)


def _command_works(cmd: list[str]) -> bool:
    try:
        r = subprocess.run(cmd, capture_output=True, timeout=15)
        return r.returncode == 0
    except OSError:
        return False


def _pillow_convert(src: Path, dest: Path, max_w: int, max_h: int) -> None:
    from PIL import Image  # type: ignore[import-not-found]

    if max_w < 1 or max_w > 1920 or max_h < 1 or max_h > 1080:
        raise ValueError('invalid output dimensions')
    with Image.open(src) as img:
        orig_w, orig_h = img.size
        if orig_w < 1 or orig_h < 1 or orig_w > 4096 or orig_h > 4096 or orig_w * orig_h > 4 * 1024 * 1024:
            raise ValueError(f'decoded image limit exceeded for {src}')
        out_w, out_h = max_w, max_h
        if out_w * orig_h > out_h * orig_w:
            out_w = max(1, (out_h * orig_w) // orig_h)
        else:
            out_h = max(1, (out_w * orig_h) // orig_w)
        rgba = img.convert('RGBA')
        src_pixels = rgba.load()
        raw = bytearray(out_w * out_h * 4)
        pos = 0
        for y in range(out_h):
            sy = (y * orig_h) // out_h
            for x in range(out_w):
                sx = (x * orig_w) // out_w
                r, g, b, a = src_pixels[sx, sy]
                raw[pos] = b
                raw[pos + 1] = g
                raw[pos + 2] = r
                raw[pos + 3] = a
                pos += 4
    fra1 = b'FRA1' + struct.pack('<II', out_w, out_h) + bytes(raw)
    write_file(dest, compress_fra1(fra1), mode=0o644)


class ImageConverter:
    """Converts PNG/JPEG files to FRA2 .rgba via Go image-asset or Pillow fallback."""

    def __init__(self, preference: str = 'auto') -> None:
        self._tmpdir: tempfile.TemporaryDirectory[str] | None = None
        self._go_bin: Path | None = None
        self.backend = ''

        if preference in ('auto', 'go'):
            if shutil.which('go') and _command_works(['go', 'version']):
                self._tmpdir = tempfile.TemporaryDirectory(prefix='alvidaa-img-')
                bin_path = Path(self._tmpdir.name) / 'image-asset'
                try:
                    subprocess.run(
                        ['go', 'build', '-trimpath', '-o', str(bin_path), str(IMAGE_GO_SRC)],
                        check=True,
                        capture_output=True,
                        timeout=120,
                    )
                    self._go_bin = bin_path
                    self.backend = 'go'
                    return
                except (OSError, subprocess.SubprocessError) as exc:
                    self.close()
                    if preference == 'go':
                        raise SystemExit(
                            f'Requested --converter go, but `go build` failed: {exc}. '
                            'Try --converter pillow (requires python3-pil).'
                        ) from exc
            elif preference == 'go':
                raise SystemExit(
                    'Requested --converter go, but `go` is unavailable or failed to execute. '
                    'Install Go (sudo apt-get install -y golang) or use --converter pillow.'
                )

        if preference in ('auto', 'pillow'):
            try:
                import PIL.Image  # noqa: F401
                self.backend = 'pillow'
                return
            except ImportError:
                pass

        raise SystemExit(
            'No working image converter found (need either `go` or Python `Pillow`). '
            'Install one of them: `sudo apt-get install -y golang` or `sudo apt-get install -y python3-pil`.'
        )

    def convert(self, src: Path, dest: Path, max_w: int, max_h: int) -> None:
        if self._go_bin is not None:
            subprocess.run(
                [str(self._go_bin), '--compress', str(src), str(dest), str(max_w), str(max_h)],
                check=True,
                capture_output=True,
                timeout=30,
            )
            os.chmod(dest, 0o644)
        else:
            _pillow_convert(src, dest, max_w, max_h)

    def close(self) -> None:
        if self._tmpdir is not None:
            self._tmpdir.cleanup()
            self._tmpdir = None


def check_rsvg_convert() -> str:
    rsvg = shutil.which('rsvg-convert')
    if not rsvg or not _command_works([rsvg, '--version']):
        raise SystemExit(
            'Missing or non-executable `rsvg-convert`. '
            'Install it first (Debian/Ubuntu/WSL: sudo apt-get install -y librsvg2-bin; '
            'Arch: sudo pacman -S librsvg).'
        )
    return rsvg


def render_svg_to_png(rsvg: str, svg_bytes: bytes, width: int, height: int, *, fit: bool = False) -> bytes:
    options = ['--keep-aspect-ratio'] if fit else []
    proc = subprocess.run(
        [rsvg, *options, '-w', str(width), '-h', str(height)],
        input=svg_bytes,
        capture_output=True,
        check=True,
        timeout=15,
    )
    return proc.stdout


def prepare_assets(
    output_dir: Path,
    *,
    cjk_dir: Path | None = None,
    no_cjk: bool = False,
    converter_pref: str = 'auto',
) -> dict:
    rsvg = check_rsvg_convert()

    manifest_path = UPSTREAM_DIR / 'MANIFEST.json'
    if not manifest_path.is_file():
        raise SystemExit(f'Cannot read pinned upstream manifest: {manifest_path}')
    upstream_manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    if upstream_manifest.get('revision') != UPSTREAM_REVISION:
        raise SystemExit('Wrong Free My TV source revision in MANIFEST.json')

    pins_path = ALVIDAA_DIR / 'sources.json'
    alvidaa_pins = json.loads(pins_path.read_text(encoding='utf-8'))

    def read_upstream(rel: str) -> bytes:
        data = (UPSTREAM_DIR / rel).read_bytes()
        expected = upstream_manifest['files'].get(rel)
        if sha256_bytes(data) != expected:
            raise SystemExit(f'Upstream source asset pin mismatch: {rel}')
        return data

    output_dir.mkdir(parents=True, exist_ok=True)
    os.chmod(output_dir, 0o755)

    # 1. Fonts & licenses (matching fmtv/assets.cjs).
    write_file(output_dir / 'Inter.ttf', read_upstream('fonts/InterVariable.ttf'))
    write_file(output_dir / 'OFL-Inter.txt', read_upstream('fonts/OFL.txt'))
    fonts = ['Inter.ttf']

    added_noto = False
    for font_name in ('NotoSansDevanagari-Regular.ttf', 'NotoSansThai-Regular.ttf'):
        found = next((d / font_name for d in NOTO_SEARCH_DIRS if (d / font_name).is_file()), None)
        if found is not None:
            write_file(output_dir / font_name, found.read_bytes())
            fonts.append(font_name)
            added_noto = True
    if added_noto:
        lic = next((p for p in NOTO_LICENSES if p.is_file()), None)
        if lic is not None:
            write_file(output_dir / 'OFL-Noto.txt', lic.read_bytes())

    if not no_cjk:
        cjk_env = os.environ.get('FMTV_CJK_FONT_DIR', '')
        cjk_explicit = cjk_dir is not None or bool(cjk_env)
        resolved_cjk = cjk_dir if cjk_dir is not None else (
            Path(cjk_env) if cjk_env else (Path.home() / '.cache/alvidaa/fmtv-fonts')
        )
        if cjk_explicit or all((resolved_cjk / name).is_file() for name, _ in CJK_PINS):
            for name, expected_pin in CJK_PINS:
                data = (resolved_cjk / name).read_bytes()
                if sha256_bytes(data) != expected_pin:
                    raise SystemExit(f'Fallback CJK font pin mismatch: {name}')
                write_file(output_dir / name, data)
            fonts.append('NotoSansCJKsc-Regular.otf')

    write_file(output_dir / 'fonts.list', ('\n'.join(fonts) + '\n').encode('utf-8'))

    converter = ImageConverter(converter_pref)
    try:
        with tempfile.TemporaryDirectory(prefix='alvidaa-svg-') as tmp_svg_dir:
            tmp_png = Path(tmp_svg_dir) / 'input.png'

            # 2. Upstream symbols & icons (256x256 FRA2).
            for rel in sorted(upstream_manifest['files'].keys()):
                if not UPSTREAM_ICON_RE.match(rel):
                    continue
                data = read_upstream(rel)
                stem = Path(rel).stem
                key = ('symbol_' if rel.startswith('symbols/') else 'icon_') + stem
                if not SAFE_ASSET_RE.match(key):
                    raise SystemExit(f'Unsafe asset name: {key}')
                if rel.endswith('.svg'):
                    tmp_png.write_bytes(render_svg_to_png(rsvg, data, 256, 256, fit=True))
                else:
                    tmp_png.write_bytes(data)
                converter.convert(tmp_png, output_dir / f'{key}.rgba', 256, 256)

            # 3. Alvidaa reference SVGs (512x512 FRA2) + pin check.
            for name, expected_pin in alvidaa_pins['referenceFiles'].items():
                data = (ALVIDAA_REF_DIR / name).read_bytes()
                if sha256_bytes(data) != expected_pin:
                    raise SystemExit(f'alvidaa source pin mismatch: {name}')
                if not name.endswith('.svg'):
                    continue
                svg = data.decode('utf-8').replace('currentColor', '#ffffff').encode('utf-8')
                tmp_png.write_bytes(render_svg_to_png(rsvg, svg, 512, 512))
                stem = Path(name).stem
                converter.convert(tmp_png, output_dir / f'art_{stem}.rgba', 512, 512)

        # 4. Procedural wallpaper (1920x1080 FRA2) — pixel-exact match to wallpaper.cjs.
        write_file(output_dir / 'wallpaper.rgba', render_procedural_wallpaper_fra2())

        # 5. Gallery wallpapers (1920x1080 FRA2) and studio hardware PNGs (260x176 FRA2).
        for filename, key in (('wallpaper-fjord.jpg', 'wallpaper_fjord'), ('wallpaper-fjord-day.jpg', 'wallpaper_fjord_day'), ('wallpaper-waves.jpg', 'wallpaper_waves')):
            converter.convert(LANE3_ART_DIR / filename, output_dir / f'{key}.rgba', 1920, 1080)

        png_dir = LANE3_ART_DIR / 'png'
        for png_file in sorted(png_dir.glob('*.png')):
            converter.convert(png_file, output_dir / f'hw_{png_file.stem}.rgba', 260, 176)

        app_icons = json.loads((ALVIDAA_DIR / 'app-icons.json').read_text(encoding='utf-8'))
        for key, filename in app_icons.items():
            converter.convert(ROOT / 'launcher/icons' / filename, output_dir / f'{key}.rgba', 256, 256)

        for name in ('wifi', 'ethernet', 'bluetooth'):
            converter.convert(ALVIDAA_DIR / 'status-icons' / f'{name}.png',
                              output_dir / f'status_{name}.rgba', 256, 256)

        # 6. Licenses.
        write_file(output_dir / 'LICENSE-material-symbols.txt', read_upstream('symbols/LICENSE-material-symbols.txt'))
        write_file(output_dir / 'LICENSE-Free-My-TV.txt', (UPSTREAM_DIR.parent / 'LICENSE').read_bytes())
        write_file(output_dir / 'LICENSE-alvidaa.txt', (ALVIDAA_REF_DIR / 'LICENSE').read_bytes())
        write_file(output_dir / 'LICENSE-device-art.txt', (LANE3_ART_DIR / 'README.md').read_bytes())

        # Public trust roots only, excluding local/private CAs from the host.
        roots = sorted(Path('/usr/share/ca-certificates/mozilla').glob('*.crt'))
        if roots:
            write_file(output_dir / 'weather-ca.pem', b'\n'.join(root.read_bytes() for root in roots))

        # 7. Manifest (assets.json).
        files_meta: dict[str, dict[str, object]] = {}
        total_bytes = 0
        for entry in sorted(output_dir.iterdir(), key=lambda p: p.name):
            if entry.name == 'assets.json' or not entry.is_file():
                continue
            blob = entry.read_bytes()
            total_bytes += len(blob)
            files_meta[entry.name] = {'bytes': len(blob), 'sha256': sha256_bytes(blob)}

        manifest = {
            'version': 1,
            'revision': upstream_manifest['revision'],
            'alvidaaRevision': alvidaa_pins['revision'],
            'files': files_meta,
        }
        write_file(output_dir / 'assets.json', (json.dumps(manifest, indent=2) + '\n').encode('utf-8'))

        return {
            'output': str(output_dir),
            'converter': converter.backend,
            'fileCount': len(files_meta) + 1,
            'totalBytes': total_bytes,
            'alvidaaRevision': alvidaa_pins['revision'],
        }
    finally:
        converter.close()


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '--output',
        type=Path,
        default=ROOT / 'firmware/directfb-launcher/assets',
        help='Output directory for prepared DirectFB assets (default: firmware/directfb-launcher/assets)',
    )
    parser.add_argument(
        '--cjk-dir',
        type=Path,
        default=None,
        help='Optional directory containing pinned NotoSansCJKsc-Regular.otf + OFL-CJK.txt',
    )
    parser.add_argument(
        '--no-cjk',
        action='store_true',
        help='Omit optional 16.4 MiB NotoSansCJKsc-Regular.otf even if cached locally',
    )
    parser.add_argument(
        '--converter',
        choices=('auto', 'go', 'pillow'),
        default='auto',
        help='Image-to-FRA2 converter backend (default: auto = go if runnable, else pillow)',
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    summary = prepare_assets(
        args.output.resolve(),
        cjk_dir=args.cjk_dir.resolve() if args.cjk_dir else None,
        no_cjk=args.no_cjk,
        converter_pref=args.converter,
    )
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
