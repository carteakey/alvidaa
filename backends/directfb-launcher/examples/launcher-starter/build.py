#!/usr/bin/env python3
"""Build and stage the reference directfb/sdl2 executable launcher starter.

Supports both host Linux builds (--cxx c++) for offline testing and ARMv7
cross-builds (--arm-runtime firmware/arm-runtime) for rooted VIDAA TVs.
Computes the executable SHA-256 and writes a pinned launcher.json manifest.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[3]
DEFAULT_OUT = REPO_ROOT / "firmware" / "directfb-launcher" / "launchers" / "launcher-starter"


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def resolve_arm_cxx(arm_runtime: Path) -> str:
    candidates = [
        arm_runtime / "toolchain" / "bin" / "arm-buildroot-linux-gnueabihf-g++",
        arm_runtime / "bin" / "arm-buildroot-linux-gnueabihf-g++",
    ]
    for cand in candidates:
        if cand.is_file():
            return str(cand)
    which = shutil.which("arm-linux-gnueabihf-g++")
    if which:
        return which
    raise FileNotFoundError(
        f"No ARMv7 C++ cross-compiler found under {arm_runtime} or PATH"
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build launcher-starter executable launcher")
    parser.add_argument("--cxx", help="Explicit C++ compiler (e.g. c++ for host build)")
    parser.add_argument("--arm-runtime", type=Path, help="Bootlin ARMv7 runtime directory")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUT, help="Staged launcher package directory")
    parser.add_argument("--renderer", choices=("directfb", "sdl2"), default="directfb")
    args = parser.parse_args(argv)

    if args.cxx:
        cxx = args.cxx
    elif args.arm_runtime:
        cxx = resolve_arm_cxx(args.arm_runtime)
    else:
        cxx = os.environ.get("CXX", "c++")

    out_dir: Path = args.output
    bin_dir = out_dir / "bin"
    bin_dir.mkdir(parents=True, exist_ok=True)
    out_bin = bin_dir / "launcher-starter"

    cmd = [
        cxx,
        "-std=c++11",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        str(HERE / "main.cpp"),
        "-o",
        str(out_bin),
    ]
    subprocess.run(cmd, check=True)
    out_bin.chmod(0o755)

    manifest = json.loads((HERE / "launcher.json").read_text(encoding="utf-8"))
    manifest["renderer"] = args.renderer
    manifest["sha256"] = sha256_file(out_bin)
    (out_dir / "launcher.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")

    print(f"Staged launcher-starter -> {out_dir}")
    print(f"  exec: {out_bin}")
    print(f"  sha256: {manifest['sha256']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
