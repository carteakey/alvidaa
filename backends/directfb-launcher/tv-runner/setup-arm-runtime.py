#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Download and build the self-contained Bootlin 2020.02-2 ARMv7 runtime."""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TRIPLE = 'arm-buildroot-linux-gnueabihf'
CFLAGS = '-O2 -fPIE -ffunction-sections -fdata-sections'

TARBALLS = {
    'bootlin': {
        'url': 'https://toolchains.bootlin.com/downloads/releases/toolchains/armv7-eabihf/tarballs/armv7-eabihf--glibc--stable-2020.02-2.tar.bz2',
        'sha256': '72993db0eb4b1d0f9896200eb6645e02affe039009d41749418082004a554fbc',
        'filename': 'armv7-eabihf--glibc--stable-2020.02-2.tar.bz2',
    },
    'zlib': {
        'url': 'https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.xz',
        'sha256': '38ef96b8dfe510d42707d9c781877914792541133e1870841463bfa73f883e32',
        'filename': 'zlib-1.3.1.tar.xz',
    },
    'freetype': {
        'url': 'https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz',
        'sha256': '0550350666d427c74daeb85d5ac7bb353acba5f76956395995311a9c6f063289',
        'filename': 'freetype-2.13.3.tar.xz',
    },
    'harfbuzz': {
        'url': 'https://github.com/harfbuzz/harfbuzz/releases/download/10.4.0/harfbuzz-10.4.0.tar.xz',
        'sha256': '480b6d25014169300669aa1fc39fb356c142d5028324ea52b3a27648b9beaad8',
        'filename': 'harfbuzz-10.4.0.tar.xz',
    },
    'boost': {
        'url': 'https://archives.boost.io/release/1.68.0/source/boost_1_68_0.tar.bz2',
        'sha256': '7f6130bc3cf65f56a618888ce9d5ea704fa10b462be126ad053e80e553d6d8b7',
        'filename': 'boost_1_68_0.tar.bz2',
    },
}


def file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open('rb') as handle:
        while chunk := handle.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def download_verified(name: str, spec: dict, downloads_dir: Path) -> Path:
    dest = downloads_dir / spec['filename']
    expected = spec['sha256']
    if dest.is_file():
        actual = file_sha256(dest)
        if actual == expected:
            print(f'Using cached {spec["filename"]} ({actual[:12]}...)')
            return dest
        dest.unlink()
    part = dest.with_suffix(dest.suffix + '.part')
    part.unlink(missing_ok=True)
    print(f'Downloading {name}: {spec["url"]}')
    req = urllib.request.Request(spec['url'], headers={'User-Agent': 'alvidaa-setup-arm-runtime/1.0'})
    digest = hashlib.sha256()
    try:
        with urllib.request.urlopen(req, timeout=180) as resp, part.open('wb') as out:
            while chunk := resp.read(1024 * 1024):
                digest.update(chunk)
                out.write(chunk)
    except Exception:
        part.unlink(missing_ok=True)
        raise
    actual = digest.hexdigest()
    if actual != expected:
        part.unlink(missing_ok=True)
        raise SystemExit(f'SHA-256 mismatch for {spec["filename"]}: got {actual}, expected {expected}')
    part.replace(dest)
    return dest


def run(cmd: list[str], cwd: Path | None = None, env: dict[str, str] | None = None) -> None:
    subprocess.run(cmd, cwd=str(cwd) if cwd else None, env=env, check=True)


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '--output',
        type=Path,
        default=ROOT / 'firmware/55a7kau-09.09o/arm-runtime',
        help='Target directory for the self-contained ARMv7 runtime (default: firmware/55a7kau-09.09o/arm-runtime)',
    )
    parser.add_argument(
        '--jobs',
        type=int,
        default=os.cpu_count() or 4,
        help='Parallel make jobs (default: CPU count or 4)',
    )
    parser.add_argument(
        '--keep-downloads',
        action='store_true',
        help='Retain downloaded tarballs after installation',
    )
    parser.add_argument(
        '--force',
        action='store_true',
        help='Rebuild the runtime even if runtime.json already exists',
    )
    return parser.parse_args(argv)


def check_host_build_tools() -> None:
    missing = [tool for tool in ('tar', 'bzip2', 'xz', 'make', 'gcc') if shutil.which(tool) is None]
    if missing:
        raise SystemExit(
            'Missing required host build tools: ' + ', '.join(missing) + '. '
            'Install them first (Debian/Ubuntu/WSL: sudo apt-get install -y build-essential tar bzip2 xz-utils; '
            'Arch: sudo pacman -S base-devel tar bzip2 xz).'
        )
    probe = subprocess.run(
        ['gcc', '-x', 'c', '-fsyntax-only', '-'],
        input='#include <stdio.h>\nint main(void) { return 0; }\n',
        text=True,
        capture_output=True,
    )
    if probe.returncode != 0:
        raise SystemExit(
            'Host C compiler cannot compile against standard C headers (libc6-dev missing). '
            'Install build-essential / libc6-dev (Debian/Ubuntu/WSL: sudo apt-get install -y build-essential).\n'
            + probe.stderr.strip()
        )


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    if args.jobs < 1:
        raise SystemExit('--jobs must be >= 1')
    output = args.output.resolve()
    runtime_json = output / 'runtime.json'
    if runtime_json.exists() and not args.force:
        print(f'ARMv7 runtime already ready at {output} ({runtime_json})')
        return 0

    check_host_build_tools()

    downloads_dir = output / '_downloads'
    build_dir = output / '_build'
    toolchain_dir = output / 'toolchain'
    deps_dir = output / 'deps'
    sources_dir = output / 'sources'
    hb_dir = sources_dir / 'harfbuzz'

    if args.force:
        runtime_json.unlink(missing_ok=True)
        for path in (toolchain_dir, deps_dir, sources_dir, build_dir):
            if path.exists():
                shutil.rmtree(path)

    output.mkdir(parents=True, exist_ok=True)
    downloads_dir.mkdir(parents=True, exist_ok=True)
    shutil.rmtree(build_dir, ignore_errors=True)
    build_dir.mkdir(parents=True, exist_ok=True)

    archives = {name: download_verified(name, spec, downloads_dir) for name, spec in TARBALLS.items()}

    # 1. Extract and relocate Bootlin 2020.02-2 ARMv7 SDK.
    shutil.rmtree(toolchain_dir, ignore_errors=True)
    toolchain_dir.mkdir(parents=True, exist_ok=True)
    run(['tar', '-xjf', str(archives['bootlin']), '-C', str(toolchain_dir), '--strip-components=1'])
    relocate = toolchain_dir / 'relocate-sdk.sh'
    if not relocate.is_file():
        raise SystemExit(f'Missing relocate-sdk.sh in {toolchain_dir}')
    run([str(relocate)], cwd=toolchain_dir)

    bin_dir = toolchain_dir / 'bin'
    gcc = bin_dir / f'{TRIPLE}-gcc'
    ar = bin_dir / f'{TRIPLE}-ar'
    ranlib = bin_dir / f'{TRIPLE}-ranlib'
    if not gcc.is_file():
        raise SystemExit(f'Missing cross-compiler {gcc}')

    base_env = os.environ.copy()
    base_env['PATH'] = f'{bin_dir}:{base_env.get("PATH", "")}'
    base_env['PKG_CONFIG_PATH'] = ''
    base_env['PKG_CONFIG_LIBDIR'] = str(deps_dir / 'lib/pkgconfig')

    # 2. Cross-compile static libz.a.
    shutil.rmtree(deps_dir, ignore_errors=True)
    deps_dir.mkdir(parents=True, exist_ok=True)
    run(['tar', '-xJf', str(archives['zlib']), '-C', str(build_dir)])
    zlib_src = build_dir / 'zlib-1.3.1'
    zlib_env = {
        **base_env,
        'CC': str(gcc),
        'AR': str(ar),
        'RANLIB': str(ranlib),
        'CFLAGS': CFLAGS,
    }
    run(['./configure', '--static', f'--prefix={deps_dir}'], cwd=zlib_src, env=zlib_env)
    run(['make', f'-j{args.jobs}'], cwd=zlib_src, env=zlib_env)
    run(['make', 'install'], cwd=zlib_src, env=zlib_env)
    for required in (deps_dir / 'lib/libz.a', deps_dir / 'include/zlib.h', deps_dir / 'include/zconf.h'):
        if not required.is_file():
            raise SystemExit(f'zlib install incomplete, missing {required}')

    # 3. Cross-compile static libfreetype.a against static libz.a.
    run(['tar', '-xJf', str(archives['freetype']), '-C', str(build_dir)])
    ft_src = build_dir / 'freetype-2.13.3'
    run(
        [
            './configure',
            f'--host={TRIPLE}',
            f'--prefix={deps_dir}',
            '--enable-static',
            '--disable-shared',
            '--with-zlib=yes',
            '--with-png=no',
            '--with-bzip2=no',
            '--with-brotli=no',
            '--with-harfbuzz=no',
            f'ZLIB_CFLAGS=-I{deps_dir / "include"}',
            f'ZLIB_LIBS=-L{deps_dir / "lib"} -lz',
            f'CFLAGS={CFLAGS}',
        ],
        cwd=ft_src,
        env=base_env,
    )
    run(['make', f'-j{args.jobs}'], cwd=ft_src, env=base_env)
    run(['make', 'install'], cwd=ft_src, env=base_env)
    for required in (deps_dir / 'lib/libfreetype.a', deps_dir / 'include/freetype2/ft2build.h'):
        if not required.is_file():
            raise SystemExit(f'FreeType install incomplete, missing {required}')

    # 4. Extract HarfBuzz 10.4.0 src/ for unity compilation in build-fmtv.py.
    shutil.rmtree(hb_dir, ignore_errors=True)
    hb_dir.mkdir(parents=True, exist_ok=True)
    run(['tar', '-xJf', str(archives['harfbuzz']), '-C', str(hb_dir), '--strip-components=1', 'harfbuzz-10.4.0/src'])
    for required in (hb_dir / 'src/harfbuzz.cc', hb_dir / 'src/hb-ft.h'):
        if not required.is_file():
            raise SystemExit(f'HarfBuzz extraction incomplete, missing {required}')

    # 5. Extract Boost 1.68.0 header-only tree matching TV libapp-manager-client.so ABI.
    boost_include_parent = deps_dir / 'include'
    boost_include_parent.mkdir(parents=True, exist_ok=True)
    run(['tar', '-xjf', str(archives['boost']), '-C', str(boost_include_parent), '--strip-components=1', 'boost_1_68_0/boost'])
    if not (boost_include_parent / 'boost/shared_ptr.hpp').is_file():
        raise SystemExit('Boost extraction incomplete, missing boost/shared_ptr.hpp')

    gcc_version = subprocess.check_output([str(gcc), '-dumpfullversion', '-dumpversion'], text=True).strip()

    # 6. Clean scratch and record runtime.json atomically.
    shutil.rmtree(build_dir, ignore_errors=True)
    if not args.keep_downloads:
        shutil.rmtree(downloads_dir, ignore_errors=True)

    metadata = {
        'layout': 'bootlin-self-contained',
        'triple': TRIPLE,
        'toolchainDir': 'toolchain',
        'sysrootDir': f'toolchain/{TRIPLE}/sysroot',
        'depsDir': 'deps',
        'harfbuzzDir': 'sources/harfbuzz',
        'staticLibraries': ['libfreetype.a', 'libz.a'],
        'tarballs': {name: {'url': spec['url'], 'sha256': spec['sha256']} for name, spec in TARBALLS.items()},
        'gccVersion': gcc_version,
    }
    tmp_json = output / 'runtime.json.tmp'
    tmp_json.write_text(json.dumps(metadata, indent=2) + '\n')
    tmp_json.replace(runtime_json)
    print(f'ARMv7 runtime ready at {output} (GCC {gcc_version})')
    return 0


if __name__ == '__main__':
    sys.exit(main())
