"""Build a separate native Free My TV candidate; never replace the accepted binary."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import re
import runpy
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
SOURCE = ROOT / 'backends/directfb-launcher'
COMPAT = SOURCE / 'runtime_compat'


def check_glibc_versions(binary: Path, max_version: tuple[int, ...] = (2, 30)) -> list[str]:
    output = subprocess.check_output(
        ['readelf', '-W', '--version-info', str(binary)],
        text=True,
        env={**os.environ, 'LC_ALL': 'C'},
        stderr=subprocess.PIPE,
    )
    found: set[str] = set()
    bad: list[str] = []
    for token in re.findall(r'\bGLIBC_[A-Za-z0-9_.]+\b', output):
        found.add(token)
        suffix = token[len('GLIBC_'):]
        if not re.fullmatch(r'\d+(?:\.\d+)*', suffix):
            bad.append(token)
            continue
        if tuple(int(part) for part in suffix.split('.')) > max_version:
            bad.append(token)
    if not found:
        raise SystemExit(f'GLIBC version check failed: no GLIBC_* version entries found in {binary}')
    if bad:
        max_label = '.'.join(str(part) for part in max_version)
        raise SystemExit(f'GLIBC version check failed (> GLIBC_{max_label}): {", ".join(sorted(set(bad)))}')
    return sorted(found, key=lambda name: tuple(int(p) for p in name[6:].split('.')))


def resolve_runtime(archive: Path, vendor: Path, vendor_egl: Path | None) -> dict:
    vendor_flags = ['-I' + str(vendor / 'include')]
    if (vendor / 'lib').is_dir():
        vendor_flags.append('-I' + str(vendor / 'lib'))
    egl_flags = ['-I' + str(vendor_egl)] if vendor_egl else []
    runtime_json = archive / 'runtime.json'
    if runtime_json.is_file():
        meta = json.loads(runtime_json.read_text())
        if meta.get('layout') != 'bootlin-self-contained':
            raise SystemExit(f"unknown runtime layout in {runtime_json}: {meta.get('layout')!r}")
        if meta.get('layout') == 'bootlin-self-contained':
            triple = meta.get('triple', 'arm-buildroot-linux-gnueabihf')
            toolchain = archive / meta.get('toolchainDir', 'toolchain')
            bin_dir = toolchain / 'bin'
            sysroot = archive / meta.get('sysrootDir', f'toolchain/{triple}/sysroot')
            deps = archive / meta.get('depsDir', 'deps')
            hb = archive / meta.get('harfbuzzDir', 'sources/harfbuzz')
            gcc_version = subprocess.check_output(
                [str(bin_dir / (triple + '-gcc')), '-dumpfullversion', '-dumpversion'],
                text=True,
            ).strip()
            gcc_major = int(gcc_version.split('.')[0])
            use_cxa_shim = gcc_major >= 15
            common = [
                '--sysroot=' + str(sysroot),
                *vendor_flags,
                *egl_flags,
                '-I' + str(deps / 'include/freetype2'),
                '-I' + str(deps / 'include'),
                '-I' + str(hb / 'src'),
                '-L' + str(deps / 'lib'),
                '-O2',
                '-fPIE',
                '-ffunction-sections',
                '-fdata-sections',
                '-pthread',
            ]
            archives = [str(deps / 'lib' / name) for name in ['libfreetype.a', 'libz.a']]
            return {
                'layout': 'bootlin-self-contained',
                'triple': triple,
                'bin': bin_dir,
                'hb': hb,
                'gnu_abi': None,
                'use_cxa_shim': use_cxa_shim,
                'common': common,
                'cxx': [],
                'archives': archives,
            }

    sysroot = archive / 'sysroot'
    triple = 'arm-buildroot-linux-gnueabihf'
    bin_dir = archive / 'bootlin/armv7-eabihf--glibc--stable-2026.08-1/bin'
    lib_dir = sysroot / 'usr/lib/arm-linux-gnueabihf'
    cxx_include = sysroot / 'usr/include/c++/15.3.0'
    hb = archive / 'sources/qtbase-everywhere-src-6.12.0/src/3rdparty/harfbuzz-ng'
    gnu_abi = archive / 'sources/gcc-15.3.0/libstdc++-v3/libsupc++'
    common = [
        '--sysroot=' + str(sysroot),
        '-isystem', str(sysroot / 'usr/include/arm-linux-gnueabihf'),
        '-B' + str(lib_dir) + '/',
        '-L' + str(lib_dir),
        '-L' + str(sysroot / 'lib/arm-linux-gnueabihf'),
        *vendor_flags,
        *egl_flags,
        '-I' + str(sysroot / 'usr/include/freetype2'),
        '-I' + str(hb / 'src'),
        '-O2',
        '-fPIE',
        '-ffunction-sections',
        '-fdata-sections',
        '-pthread',
    ]
    cxx = [
        '-nostdinc++',
        '-isystem', str(cxx_include),
        '-isystem', str(cxx_include / triple),
        '-isystem', str(cxx_include / 'backward'),
    ]
    archives = [str(lib_dir / n) for n in ['libfreetype.a', 'libpng16.a', 'libz.a', 'libbz2.a', 'libbrotlidec.a', 'libbrotlicommon.a']]
    return {
        'layout': 'legacy-gcc15',
        'triple': triple,
        'bin': bin_dir,
        'hb': hb,
        'gnu_abi': gnu_abi,
        'use_cxa_shim': True,
        'common': common,
        'cxx': cxx,
        'archives': archives,
    }


def check_needed_libraries(binary: Path, allowed: set[str]) -> list[str]:
    output = subprocess.check_output(
        ['readelf', '-W', '-d', str(binary)],
        text=True,
        env={**os.environ, 'LC_ALL': 'C'},
        stderr=subprocess.PIPE,
    )
    needed = re.findall(r'\(NEEDED\)\s+Shared library:\s+\[([^\]]+)\]', output)
    extra = sorted(set(needed) - allowed)
    if extra:
        raise SystemExit(f'Unexpected shared library dependencies in {binary}: {", ".join(extra)}')
    return needed


def host_available_mem_kib(meminfo_path: Path = Path('/proc/meminfo')) -> int:
    mem: dict[str, int] = {}
    for line in meminfo_path.read_text(encoding='utf-8').splitlines():
        if ':' not in line:
            continue
        key, value = line.split(':', 1)
        parts = value.split()
        if parts and parts[0].isdigit():
            mem[key.strip()] = int(parts[0])
    if 'MemAvailable' in mem:
        return mem['MemAvailable']
    if 'MemFree' in mem:
        return mem['MemFree']
    raise SystemExit(f'Cannot determine host free memory from {meminfo_path}')


def main(argv: list[str] | None = None) -> int:
    default_egl = ROOT / 'firmware/55a7kau-09.09o/linux-gui-recon/vendor-egl/include'
    env_egl = os.environ.get('ALVIDAA_VENDOR_EGL_HEADERS', '')
    egl_default = Path(env_egl) if env_egl else (default_egl if default_egl.exists() else None)

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, help='Output directory (default: firmware/directfb-launcher/<name>)')
    parser.add_argument('--native-ui', action='store_true', help='Build the C++ alvidaa UI, without a JavaScript UI worker')
    parser.add_argument('--supervisor', action='store_true', help='Build the standalone C++ root supervisor binary (replaces Node/phoenix)')
    parser.add_argument('--arm-runtime', type=Path, default=Path(os.environ.get('ALVIDAA_ARM_RUNTIME', '')),
                        help='ARMv7 cross-toolchain/sysroot directory (or set ALVIDAA_ARM_RUNTIME)')
    parser.add_argument('--vendor-headers', type=Path,
                        default=Path(os.environ.get('ALVIDAA_VENDOR_HEADERS', str(SOURCE / 'dfb_abi'))),
                        help='DirectFB headers directory (default: bundled clean-room dfb_abi; override via flag or ALVIDAA_VENDOR_HEADERS)')
    parser.add_argument('--vendor-egl-headers', type=Path, default=egl_default,
                        help='Optional vendor EGL/GLES2 headers directory (or set ALVIDAA_VENDOR_EGL_HEADERS)')
    parser.add_argument('--tv-libstdcxx', type=Path,
                        help='Target TV libstdc++.so.6 to verify C++ ABI against (for non-55A7KAU models)')
    parser.add_argument('--tv-libstdcxx-sha256',
                        help='Optional expected SHA-256 hex digest for --tv-libstdcxx')
    parser.add_argument('--min-mem-mib', type=int, default=4096,
                        help='Minimum available host RAM in MiB before compiling (default: 4096)')
    args = parser.parse_args(argv)
    if not str(args.arm_runtime):
        raise SystemExit('Specify --arm-runtime or set ALVIDAA_ARM_RUNTIME to your ARMv7 sysroot/toolchain directory')
    if args.supervisor and args.native_ui:
        raise SystemExit('Specify either --supervisor or --native-ui, not both')
    if args.tv_libstdcxx_sha256 and args.tv_libstdcxx is None:
        raise SystemExit('--tv-libstdcxx-sha256 requires --tv-libstdcxx')

    default_name = 'alvidaa-supervisor-candidate' if args.supervisor else ('alvidaa-candidate' if args.native_ui else 'fmtv-candidate')
    build_dir = (args.output or ROOT / 'firmware/directfb-launcher' / default_name).resolve()
    archive = args.arm_runtime.resolve()
    vendor = args.vendor_headers.resolve()
    vendor_egl = args.vendor_egl_headers.resolve() if args.vendor_egl_headers else None
    rt = resolve_runtime(archive, vendor, vendor_egl)
    abi_mod = runpy.run_path(str(COMPAT / 'check_cxx_abi.py'))
    check_abi = abi_mod['check_abi']
    check_abi_ceiling = abi_mod['check_abi_ceiling']
    default_tv_lib = Path(abi_mod['TV_LIBRARY'])

    def run_check_abi(binary: Path) -> dict:
        if args.tv_libstdcxx is not None:
            return check_abi(binary, library=args.tv_libstdcxx.resolve(), expected_sha256=args.tv_libstdcxx_sha256)
        if default_tv_lib.is_file():
            return check_abi(binary)
        return check_abi_ceiling(binary)

    if shutil.disk_usage(HERE).free < 8 * 1024**3:
        raise SystemExit('Host disk reserve not met')
    if args.min_mem_mib > 0 and host_available_mem_kib() < args.min_mem_mib * 1024:
        raise SystemExit('Host memory reserve not met')

    build_dir.mkdir(parents=True, exist_ok=True)
    (build_dir / 'build.json').unlink(missing_ok=True)  # Never retain a stale success receipt.

    bin_dir = rt['bin']
    triple = rt['triple']
    hb = rt['hb']
    common = rt['common']
    cxx = rt['cxx']
    gnu_abi = rt['gnu_abi']
    use_cxa_shim = rt['use_cxa_shim']
    archives = rt['archives']

    if args.supervisor:
        sup_common = [flag for flag in common if not flag.startswith(('-I', '-L'))]
        units = []
        sup_sources = ['supervisor/supervisor_main.cpp']
        if use_cxa_shim:
            sup_sources.append('runtime_compat/cxa_call_terminate.cpp')
        for name in sup_sources:
            obj = build_dir / (name.replace('/', '-') + '.o')
            command = [str(bin_dir / (triple + '-g++'))] + sup_common + cxx + [
                '-std=gnu++11', '-D_POSIX_C_SOURCE=200809L', '-Wall', '-Wextra', '-Werror',
            ]
            if name == 'runtime_compat/cxa_call_terminate.cpp' and gnu_abi is not None:
                command += ['-I' + str(gnu_abi)]
            subprocess.run(command + ['-c', str(SOURCE / name), '-o', str(obj)], check=True, timeout=60)
            units.append(str(obj))

        binary = build_dir / 'alvidaa-supervisor'
        subprocess.run(
            [str(bin_dir / (triple + '-g++'))] + sup_common + cxx + units +
            ['-Wl,--version-script=' + str(COMPAT / 'local.map'), '-lpthread',
             '-pie', '-Wl,--gc-sections', '-Wl,-z,relro,-z,now',
             '-Wl,--dynamic-linker=/lib/ld-linux-armhf.so.3', '-o', str(binary)],
            check=True,
            timeout=60,
        )

        abi_receipt = run_check_abi(binary)
        glibc_versions = check_glibc_versions(binary)
        needed_libs = check_needed_libraries(
            binary,
            {'libstdc++.so.6', 'libm.so.6', 'libgcc_s.so.1', 'libpthread.so.0', 'libc.so.6', 'ld-linux-armhf.so.3'},
        )
        compat_inputs = [COMPAT / 'cxa_call_terminate.cpp', COMPAT / 'local.map', COMPAT / 'check_cxx_abi.py']
        if use_cxa_shim and gnu_abi is not None:
            compat_inputs.append(gnu_abi / 'unwind-cxx.h')

        manifest = {
            'role': 'alvidaa-supervisor',
            'cxxAbi': abi_receipt,
            'glibcVersions': glibc_versions,
            'neededLibraries': needed_libs,
            'runtimeLayout': rt['layout'],
            'runtimeCompatInputs': {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in compat_inputs},
            'bytes': binary.stat().st_size,
            'sha256': hashlib.sha256(binary.read_bytes()).hexdigest(),
        }
        (build_dir / 'build.json').write_text(json.dumps(manifest, indent=2) + '\n')
        print(json.dumps(manifest))
        return 0

    hb_obj = build_dir / 'harfbuzz.o'
    hb_command = [str(bin_dir / (triple + '-g++'))] + common + cxx + [
        '-std=gnu++17', '-DHAVE_FREETYPE', '-DHAVE_PTHREAD',
        '-fno-exceptions', '-fno-rtti', '-c', str(hb / 'src/harfbuzz.cc'), '-o', str(hb_obj),
    ]
    # Reuse only the exact command + source tree identity, not a timestamp-only cache.
    hb_sources = {str(p.relative_to(hb)): hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted((hb / 'src').rglob('*')) if p.is_file()}
    identity = hashlib.sha256(json.dumps([hb_command, hb_sources], sort_keys=True).encode()).hexdigest()
    receipt = build_dir / 'harfbuzz.identity'
    if not hb_obj.exists() or not receipt.exists() or receipt.read_text() != identity:
        subprocess.run(hb_command, check=True, timeout=300)
        receipt.write_text(identity)

    units = []
    sources = ['model.c', 'draw.c', 'window.c', 'process_gate.c', 'fmtv/raster.c', 'fmtv/gl_raster.c', 'fmtv/present.c', 'native_replacement.cpp']
    if use_cxa_shim:
        sources.append('runtime_compat/cxa_call_terminate.cpp')
    if args.native_ui:
        sources += ['alvidaa/shell.cpp', 'alvidaa/presentation.cpp', 'alvidaa/c_api.cpp']
    for name in sources:
        cpp = name.endswith('.cpp')
        obj = build_dir / (name.replace('/', '-') + '.o')
        command = [str(bin_dir / (triple + ('-g++' if cpp else '-gcc')))] + common + ['-DALVIDAA_FMTV', '-D_POSIX_C_SOURCE=200809L', '-Wall', '-Wextra', '-Werror']
        if args.native_ui:
            command += ['-DALVIDAA_NATIVE_UI']
        command += cxx + ['-std=gnu++11'] if cpp else ['-std=c11']
        if name == 'runtime_compat/cxa_call_terminate.cpp' and gnu_abi is not None:
            command += ['-I' + str(gnu_abi)]
        subprocess.run(command + ['-c', str(SOURCE / name), '-o', str(obj)], check=True, timeout=60)
        units.append(str(obj))

    binary = build_dir / 'native-replacement-fmtv'
    subprocess.run(
        [str(bin_dir / (triple + '-g++'))] + common + cxx + units + [str(hb_obj), '-Wl,--start-group'] + archives +
        ['-Wl,--version-script=' + str(COMPAT / 'local.map'), '-Wl,--end-group', '-lm', '-lpthread', '-ldl',
         '-pie', '-Wl,--gc-sections', '-Wl,-z,relro,-z,now', '-Wl,--dynamic-linker=/lib/ld-linux-armhf.so.3', '-o', str(binary)],
        check=True,
        timeout=60,
    )

    abi_receipt = run_check_abi(binary)  # Mandatory: no success manifest on ABI failure.
    glibc_versions = check_glibc_versions(binary)  # Mandatory: TV targets GLIBC_2.30 max.

    compat_inputs = [COMPAT / 'cxa_call_terminate.cpp', COMPAT / 'local.map', COMPAT / 'check_cxx_abi.py']
    if use_cxa_shim and gnu_abi is not None:
        compat_inputs.append(gnu_abi / 'unwind-cxx.h')

    manifest = {
        'cxxAbi': abi_receipt,
        'glibcVersions': glibc_versions,
        'runtimeLayout': rt['layout'],
        'runtimeCompatInputs': {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in compat_inputs},
        'ui': 'native-alvidaa' if args.native_ui else 'free-my-tv',
        'gpuBackend': 'gles3-window-dlopen',
        'sceneOpcodes': 8,
        'bytes': binary.stat().st_size,
        'sha256': hashlib.sha256(binary.read_bytes()).hexdigest(),
        'harfbuzzSourceIdentity': identity,
        'staticLibraries': {Path(p).name: hashlib.sha256(Path(p).read_bytes()).hexdigest() for p in archives},
    }
    (build_dir / 'build.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(json.dumps(manifest))
    return 0


if __name__ == '__main__':
    sys.exit(main())

