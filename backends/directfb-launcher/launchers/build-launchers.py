#!/usr/bin/env python3
"""Build and package native C++11 Lane 4 fmtv-pipe executable launchers.

Compiles tvos-exec, deskbox-exec, and fmtv-exec for either:
  - host Linux (--target host) for instant offline/emulator testing, or
  - ARMv7 VIDAA TVs (--target armv7 --arm-runtime firmware/arm-runtime),
    verifying C++ ABI compatibility via runtime_compat/check_cxx_abi.py and
    GLIBC <= 2.30 symbol ceilings.

Compiled binaries are written strictly to --out (default gitignored
firmware/directfb-launcher/launchers/) and never into tracked source trees.
Each staged <out>/<id>/ directory contains bin/<id> and a SHA-256-pinned
launcher.json validated by tools/homebrew/native_app_pkg.py.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
DIRECTFB_DIR = HERE.parent
REPO_ROOT = DIRECTFB_DIR.parents[1]
COMPAT_DIR = DIRECTFB_DIR / "runtime_compat"
DEFAULT_OUT = REPO_ROOT / "firmware" / "directfb-launcher" / "launchers"
DEFAULT_ARM_RUNTIME = REPO_ROOT / "firmware" / "arm-runtime"

if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools.homebrew import native_app_pkg  # noqa: E402

LAUNCHER_IDS = ("tvos-exec", "deskbox-exec", "fmtv-exec")
ALLOWED_ARM_LIBS = {
    "libstdc++.so.6",
    "libm.so.6",
    "libgcc_s.so.1",
    "libpthread.so.0",
    "libc.so.6",
    "ld-linux-armhf.so.3",
}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def check_glibc_versions(binary: Path, max_version: tuple[int, ...] = (2, 30)) -> list[str]:
    output = subprocess.check_output(
        ["readelf", "-W", "--version-info", str(binary)],
        text=True,
        env={**os.environ, "LC_ALL": "C"},
        stderr=subprocess.PIPE,
    )
    found: set[str] = set()
    bad: list[str] = []
    for token in re.findall(r"\bGLIBC_[A-Za-z0-9_.]+\b", output):
        found.add(token)
        suffix = token[len("GLIBC_"):]
        if not re.fullmatch(r"\d+(?:\.\d+)*", suffix):
            bad.append(token)
            continue
        if tuple(int(part) for part in suffix.split(".")) > max_version:
            bad.append(token)
    if not found:
        raise RuntimeError(f"GLIBC version check failed: no GLIBC_* entries in {binary}")
    if bad:
        max_label = ".".join(str(p) for p in max_version)
        raise RuntimeError(
            f"GLIBC version check failed (> GLIBC_{max_label}): {', '.join(sorted(set(bad)))}"
        )
    return sorted(found, key=lambda name: tuple(int(p) for p in name[6:].split(".")))


def check_needed_libraries(binary: Path, allowed: set[str]) -> list[str]:
    output = subprocess.check_output(
        ["readelf", "-W", "-d", str(binary)],
        text=True,
        env={**os.environ, "LC_ALL": "C"},
        stderr=subprocess.PIPE,
    )
    needed = re.findall(r"\(NEEDED\)\s+Shared library:\s+\[([^\]]+)\]", output)
    extra = sorted(set(needed) - allowed)
    if extra:
        raise RuntimeError(
            f"Unexpected shared library dependencies in {binary}: {', '.join(extra)}"
        )
    return needed


def resolve_arm_runtime(arm_runtime: Path) -> dict:
    archive = arm_runtime.resolve()
    runtime_json = archive / "runtime.json"
    if runtime_json.is_file():
        meta = json.loads(runtime_json.read_text(encoding="utf-8"))
        layout = meta.get("layout")
        if layout != "bootlin-self-contained":
            raise RuntimeError(f"Unknown runtime layout in {runtime_json}: {layout!r}")
        triple = meta.get("triple", "arm-buildroot-linux-gnueabihf")
        toolchain = archive / meta.get("toolchainDir", "toolchain")
        bin_dir = toolchain / "bin"
        sysroot = archive / meta.get("sysrootDir", f"toolchain/{triple}/sysroot")
        gxx = bin_dir / f"{triple}-g++"
        if not gxx.is_file():
            raise FileNotFoundError(f"ARMv7 g++ not found at {gxx}")
        gcc_version = subprocess.check_output(
            [str(gxx), "-dumpfullversion", "-dumpversion"],
            text=True,
        ).strip()
        gcc_major = int(gcc_version.split(".")[0])
        return {
            "layout": layout,
            "triple": triple,
            "gxx": str(gxx),
            "gcc_version": gcc_version,
            "use_cxa_shim": gcc_major >= 15,
            "gnu_abi": None,
            "common": [
                f"--sysroot={sysroot}",
                "-O2",
                "-fPIE",
                "-ffunction-sections",
                "-fdata-sections",
                "-Wno-psabi",
            ],
            "cxx": [],
        }

    # Legacy gcc-15 layout fallback (matches tv-runner/build-fmtv.py).
    sysroot = archive / "sysroot"
    triple = "arm-buildroot-linux-gnueabihf"
    bin_dir = archive / "bootlin/armv7-eabihf--glibc--stable-2026.08-1/bin"
    gxx = bin_dir / f"{triple}-g++"
    if not gxx.is_file():
        raise FileNotFoundError(
            f"No ARMv7 toolchain found under {archive} (expected runtime.json or bootlin toolchain)"
        )
    lib_dir = sysroot / "usr/lib/arm-linux-gnueabihf"
    cxx_include = sysroot / "usr/include/c++/15.3.0"
    gnu_abi = archive / "sources/gcc-15.3.0/libstdc++-v3/libsupc++"
    return {
        "layout": "legacy-gcc15",
        "triple": triple,
        "gxx": str(gxx),
        "gcc_version": "15.3.0",
        "use_cxa_shim": True,
        "gnu_abi": gnu_abi,
        "common": [
            f"--sysroot={sysroot}",
            "-isystem", str(sysroot / "usr/include/arm-linux-gnueabihf"),
            f"-B{lib_dir}/",
            f"-L{lib_dir}",
            f"-L{sysroot / 'lib/arm-linux-gnueabihf'}",
            "-O2",
            "-fPIE",
            "-ffunction-sections",
            "-fdata-sections",
        ],
        "cxx": [
            "-nostdinc++",
            "-isystem", str(cxx_include),
            "-isystem", str(cxx_include / triple),
            "-isystem", str(cxx_include / "backward"),
        ],
    }


def resolve_host_cxx(explicit: str | None) -> str:
    if explicit:
        return explicit
    env_cxx = os.environ.get("CXX")
    if env_cxx:
        return env_cxx
    for cand in ("g++", "c++", "clang++"):
        found = shutil.which(cand)
        if found:
            return found
    raise FileNotFoundError("No host C++ compiler found (set --cxx or CXX)")


def build_one(
    launcher_id: str,
    target: str,
    out_root: Path,
    *,
    host_cxx: str | None = None,
    arm_rt: dict | None = None,
    abi_checker=None,
) -> dict:
    src_dir = HERE / launcher_id
    src_cpp = src_dir / "main.cpp"
    src_manifest = src_dir / "launcher.json"
    if not src_cpp.is_file() or not src_manifest.is_file():
        raise FileNotFoundError(f"Incomplete launcher source directory: {src_dir}")

    pkg_dir = out_root / launcher_id
    bin_dir = pkg_dir / "bin"
    bin_dir.mkdir(parents=True, exist_ok=True)
    out_bin = bin_dir / launcher_id

    if target == "host":
        assert host_cxx is not None
        cmd = [
            host_cxx,
            "-std=c++11",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            f"-I{DIRECTFB_DIR}",
            str(src_cpp),
            "-o",
            str(out_bin),
        ]
        subprocess.run(cmd, check=True)
        abi_receipt = None
        glibc_versions = None
        needed_libs = None
    else:
        assert arm_rt is not None
        with tempfile.TemporaryDirectory(prefix=f"build-{launcher_id}-") as tmp_s:
            tmp_dir = Path(tmp_s)
            units: list[str] = []
            main_obj = tmp_dir / f"{launcher_id}.o"
            compile_base = [
                arm_rt["gxx"],
                *arm_rt["common"],
                *arm_rt["cxx"],
                "-std=gnu++11",
                "-D_POSIX_C_SOURCE=200809L",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{DIRECTFB_DIR}",
            ]
            subprocess.run(
                compile_base + ["-c", str(src_cpp), "-o", str(main_obj)],
                check=True,
            )
            units.append(str(main_obj))

            if arm_rt["use_cxa_shim"]:
                shim_obj = tmp_dir / "cxa_call_terminate.o"
                shim_cmd = list(compile_base)
                if arm_rt["gnu_abi"] is not None:
                    shim_cmd.append(f"-I{arm_rt['gnu_abi']}")
                subprocess.run(
                    shim_cmd + ["-c", str(COMPAT_DIR / "cxa_call_terminate.cpp"), "-o", str(shim_obj)],
                    check=True,
                )
                units.append(str(shim_obj))

            link_cmd = [
                arm_rt["gxx"],
                *arm_rt["common"],
                *arm_rt["cxx"],
                *units,
                f"-Wl,--version-script={COMPAT_DIR / 'local.map'}",
                "-pie",
                "-Wl,--gc-sections",
                "-Wl,-z,relro,-z,now",
                "-Wl,--dynamic-linker=/lib/ld-linux-armhf.so.3",
                "-o",
                str(out_bin),
            ]
            subprocess.run(link_cmd, check=True)

        assert abi_checker is not None
        abi_receipt = abi_checker(out_bin)
        glibc_versions = check_glibc_versions(out_bin)
        needed_libs = check_needed_libraries(out_bin, ALLOWED_ARM_LIBS)

    out_bin.chmod(0o755)
    digest = sha256_file(out_bin)

    manifest = json.loads(src_manifest.read_text(encoding="utf-8"))
    manifest["sha256"] = digest
    (pkg_dir / "launcher.json").write_text(
        json.dumps(manifest, indent=2) + "\n",
        encoding="utf-8",
    )

    readme = src_dir / "README.md"
    if readme.is_file():
        shutil.copy2(readme, pkg_dir / "README.md")

    summary, _files = native_app_pkg.validate_launcher_dir(
        pkg_dir,
        allow_any_arch=(target == "host"),
    )

    result = {
        "id": launcher_id,
        "target": target,
        "packageDir": str(pkg_dir),
        "binary": str(out_bin),
        "bytes": out_bin.stat().st_size,
        "sha256": digest,
        "execType": summary["execType"],
        "renderer": summary["renderer"],
        "minProtocol": summary["minProtocol"],
    }
    if abi_receipt is not None:
        result["cxxAbi"] = abi_receipt
        result["glibcVersions"] = glibc_versions
        result["neededLibraries"] = needed_libs
    return result


def parse_only_list(raw: list[str] | None) -> list[str]:
    if not raw:
        return list(LAUNCHER_IDS)
    selected: list[str] = []
    for entry in raw:
        for item in entry.split(","):
            item = item.strip()
            if not item:
                continue
            if item not in LAUNCHER_IDS:
                raise SystemExit(
                    f"Unknown launcher id {item!r} (expected one of: {', '.join(LAUNCHER_IDS)})"
                )
            if item not in selected:
                selected.append(item)
    return selected or list(LAUNCHER_IDS)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--target",
        choices=("host", "armv7"),
        default="host",
        help="Build target: host (native g++) or armv7 (cross-compiled + ABI verified)",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=DEFAULT_OUT,
        help="Output staging root (default: gitignored firmware/directfb-launcher/launchers/)",
    )
    parser.add_argument(
        "--arm-runtime",
        type=Path,
        default=Path(os.environ.get("ALVIDAA_ARM_RUNTIME", str(DEFAULT_ARM_RUNTIME))),
        help="ARMv7 toolchain/sysroot directory (used when --target armv7)",
    )
    parser.add_argument(
        "--tv-libstdcxx",
        type=Path,
        help="Optional target TV libstdc++.so.6 for check_cxx_abi.py",
    )
    parser.add_argument(
        "--tv-libstdcxx-sha256",
        help="Optional expected SHA-256 hex digest for --tv-libstdcxx",
    )
    parser.add_argument(
        "--cxx",
        help="Explicit C++ compiler path for --target host",
    )
    parser.add_argument(
        "--only",
        action="append",
        help="Build only specific launcher(s) (repeatable or comma-separated: tvos-exec,deskbox-exec,fmtv-exec)",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Print machine-readable JSON summary only",
    )
    args = parser.parse_args(argv)

    out_root = args.out.resolve()
    if out_root == HERE or HERE in out_root.parents:
        raise SystemExit(
            f"Refusing to write compiled binaries into tracked source directory {out_root}; "
            "pass --out outside backends/directfb-launcher/launchers/"
        )
    out_root.mkdir(parents=True, exist_ok=True)

    selected = parse_only_list(args.only)

    host_cxx = None
    arm_rt = None
    abi_checker = None
    if args.target == "host":
        host_cxx = resolve_host_cxx(args.cxx)
    else:
        arm_rt = resolve_arm_runtime(args.arm_runtime)
        abi_mod = runpy.run_path(str(COMPAT_DIR / "check_cxx_abi.py"))
        check_abi = abi_mod["check_abi"]
        check_abi_ceiling = abi_mod["check_abi_ceiling"]
        default_tv_lib = Path(abi_mod["TV_LIBRARY"])

        def run_check_abi(binary: Path) -> dict:
            if args.tv_libstdcxx is not None:
                return check_abi(
                    binary,
                    library=args.tv_libstdcxx.resolve(),
                    expected_sha256=args.tv_libstdcxx_sha256,
                )
            if default_tv_lib.is_file():
                return check_abi(binary)
            return check_abi_ceiling(binary)

        abi_checker = run_check_abi

    results = []
    for lid in selected:
        results.append(
            build_one(
                lid,
                args.target,
                out_root,
                host_cxx=host_cxx,
                arm_rt=arm_rt,
                abi_checker=abi_checker,
            )
        )

    if args.json:
        print(json.dumps({"target": args.target, "out": str(out_root), "launchers": results}, indent=2))
    else:
        for r in results:
            extra = ""
            if "cxxAbi" in r:
                extra = f"  abi={r['cxxAbi'].get('status')}  glibc={r['glibcVersions'][-1]}"
            print(
                f"Built {r['id']} ({r['target']}, {r['execType']}, {r['bytes']} bytes) "
                f"-> {r['packageDir']}\n"
                f"  sha256: {r['sha256']}{extra}"
            )
    return 0


if __name__ == "__main__":
    sys.exit(main())
