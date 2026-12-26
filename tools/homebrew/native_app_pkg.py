#!/usr/bin/env python3
"""Shared native-app (app.json schema 1) validation, packaging, and icon helpers.

Used by both backends/directfb-launcher/tv-runner/install-standalone.py (Lane 4
launcher lifecycle + local dev sideloading) and tools/homebrew/homebrew.py
(catalog, remote download, SHA-256 verification, and receipts) so there is only
one implementation of the on-TV native app contract.
"""

from __future__ import annotations

import contextlib
import hashlib
import io
import json
import os
import posixpath
import re
import shutil
import struct
import subprocess
import tarfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
DEFAULT_FMTV_IMAGE_DIR = REPO_ROOT / "backends" / "directfb-launcher" / "fmtv" / "image"

# Single canonical writable layout across all VIDAA TVs (MTK9602/9603/9618/9655,
# Novatek). /APPS is writable ext4 without noexec and allowed under enforcing
# SELinux, unlike /var/local which is noexec/denied on newer builds.
CANONICAL_BASE_DIR = "/APPS/alvidaa"
CANONICAL_DIRECTFB_DIR = "/APPS/alvidaa/directfb"
CANONICAL_APPS_DIR = "/APPS/alvidaa/apps"
CANONICAL_APP_DATA_DIR = "/APPS/alvidaa/app-data"
CANONICAL_LAUNCHERS_DIR = "/APPS/alvidaa/launchers"
CANONICAL_HOMEBREW_DIR = "/APPS/alvidaa/homebrew"

VALID_LAUNCHER_RENDERERS = frozenset({"directfb", "sdl2", "fmtv-pipe"})
MAX_LAUNCHER_PROTOCOL = 1

NATIVE_APP_ID_RE = re.compile(r"^[a-z0-9][a-z0-9_-]{0,47}$")
NATIVE_APP_ENV_KEY_RE = re.compile(r"^[A-Z_][A-Z0-9_]{0,63}$")
DISALLOWED_NATIVE_ENV_KEYS = frozenset({
    "PATH", "HOME", "PWD", "DB_HOME", "IFS", "ENV", "BASH_ENV", "SHELL", "TMPDIR",
    "GCONV_PATH", "HOSTALIASES", "LOCPATH", "MALLOC_TRACE", "NLSPATH", "RESOLV_HOST_CONF",
})
SKIP_PACKAGE_NAMES = frozenset({".git", ".svn", ".hg", ".DS_Store", "__MACOSX"})

MAX_NATIVE_APP_FILES = 2048
MAX_NATIVE_APP_BYTES = 128 * 1024 * 1024
MAX_NATIVE_ICON_SRC_BYTES = 4 * 1024 * 1024
MAX_NATIVE_ICON_OUT_BYTES = 512 * 1024
NATIVE_ICON_MAX_DIM = 160


def default_apps_dir(install_dir: str, profile: dict | None = None) -> str:
    if isinstance(profile, dict) and isinstance(profile.get("appsDir"), str) and profile["appsDir"]:
        return profile["appsDir"]
    parent = posixpath.dirname(install_dir.rstrip("/"))
    return posixpath.join(parent, "apps")


def default_app_data_dir(apps_dir: str) -> str:
    parent = posixpath.dirname(apps_dir.rstrip("/"))
    return posixpath.join(parent, "app-data")


def default_launchers_dir(install_dir: str, profile: dict | None = None) -> str:
    if isinstance(profile, dict) and isinstance(profile.get("launchersDir"), str) and profile["launchersDir"]:
        return profile["launchersDir"]
    parent = posixpath.dirname(install_dir.rstrip("/"))
    return posixpath.join(parent, "launchers")


def _should_skip_pkg_name(name: str) -> bool:
    return name in SKIP_PACKAGE_NAMES or name.startswith("._")


def is_valid_fra_icon(raw: bytes) -> bool:
    if len(raw) < 12 or len(raw) > MAX_NATIVE_ICON_OUT_BYTES:
        return False
    magic = raw[:4]
    if magic not in (b"FRA1", b"FRA2"):
        return False
    w = int.from_bytes(raw[4:8], "little")
    h = int.from_bytes(raw[8:12], "little")
    if w < 1 or w > 512 or h < 1 or h > 512:
        return False
    expected = w * h * 4
    if magic == b"FRA1":
        return len(raw) == 12 + expected
    if len(raw) <= 12:
        return False
    try:
        return len(zlib.decompress(raw[12:], 15, expected + 1)) == expected
    except zlib.error:
        return False


def encode_fra_from_rgba(rgba: bytes, width: int, height: int) -> bytes:
    bgra = bytearray(len(rgba))
    bgra[0::4] = rgba[2::4]
    bgra[1::4] = rgba[1::4]
    bgra[2::4] = rgba[0::4]
    bgra[3::4] = rgba[3::4]
    hdr_dims = width.to_bytes(4, "little") + height.to_bytes(4, "little")
    comp = zlib.compress(bytes(bgra), level=9)
    if len(comp) < len(bgra):
        return b"FRA2" + hdr_dims + comp
    return b"FRA1" + hdr_dims + bytes(bgra)


def _paeth_predictor(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def _decode_png_rgba_stdlib(raw: bytes) -> tuple[bytes, int, int] | None:
    """Decode standard 8-bit non-interlaced PNG (gray/RGB/GA/RGBA) with stdlib only."""
    if len(raw) < 33 or raw[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    pos = 8
    width = height = bit_depth = color_type = interlace = 0
    idat_parts: list[bytes] = []
    got_ihdr = False
    while pos + 12 <= len(raw):
        chunk_len = struct.unpack(">I", raw[pos:pos + 4])[0]
        chunk_type = raw[pos + 4:pos + 8]
        data_start = pos + 8
        data_end = data_start + chunk_len
        if data_end + 4 > len(raw):
            return None
        chunk_data = raw[data_start:data_end]
        pos = data_end + 4
        if chunk_type == b"IHDR":
            if chunk_len != 13:
                return None
            width, height, bit_depth, color_type, comp, filt, interlace = struct.unpack(">IIBBBBB", chunk_data)
            if comp != 0 or filt != 0 or bit_depth != 8 or interlace != 0:
                return None
            if color_type not in (0, 2, 4, 6):
                return None
            got_ihdr = True
        elif chunk_type == b"IDAT":
            idat_parts.append(chunk_data)
        elif chunk_type == b"IEND":
            break
    if not got_ihdr or not idat_parts or width < 1 or height < 1 or width > 4096 or height > 4096:
        return None

    channels = {0: 1, 2: 3, 4: 2, 6: 4}[color_type]
    stride = width * channels
    expected_raw = (stride + 1) * height
    try:
        inflated = zlib.decompress(b"".join(idat_parts), 15, expected_raw + 1)
    except zlib.error:
        return None
    if len(inflated) != expected_raw:
        return None

    # Unfilter scanlines.
    prev = bytearray(stride)
    pixels = bytearray(stride * height)
    src_off = 0
    for y in range(height):
        ftype = inflated[src_off]
        src_off += 1
        row = bytearray(inflated[src_off:src_off + stride])
        src_off += stride
        if ftype == 0:
            pass
        elif ftype == 1:
            for i in range(channels, stride):
                row[i] = (row[i] + row[i - channels]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                a = row[i - channels] if i >= channels else 0
                row[i] = (row[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                a = row[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                row[i] = (row[i] + _paeth_predictor(a, b, c)) & 0xFF
        else:
            return None
        pixels[y * stride:(y + 1) * stride] = row
        prev = row

    if color_type == 6:
        return bytes(pixels), width, height
    rgba = bytearray(width * height * 4)
    if color_type == 2:
        for i in range(width * height):
            s = i * 3
            d = i * 4
            rgba[d:d + 3] = pixels[s:s + 3]
            rgba[d + 3] = 255
    elif color_type == 0:
        for i in range(width * height):
            v = pixels[i]
            d = i * 4
            rgba[d] = rgba[d + 1] = rgba[d + 2] = v
            rgba[d + 3] = 255
    elif color_type == 4:
        for i in range(width * height):
            v = pixels[i * 2]
            a = pixels[i * 2 + 1]
            d = i * 4
            rgba[d] = rgba[d + 1] = rgba[d + 2] = v
            rgba[d + 3] = a
    return bytes(rgba), width, height


def _resize_rgba_bilinear(rgba: bytes, w: int, h: int, tw: int, th: int) -> bytes:
    """Aspect-preserving RGBA downscale with zero external dependencies."""
    if w == tw and h == th:
        return rgba
    out = bytearray(tw * th * 4)
    sx_ratio = w / float(tw)
    sy_ratio = h / float(th)
    for ty in range(th):
        fy = (ty + 0.5) * sy_ratio - 0.5
        y0 = max(0, min(h - 1, int(fy)))
        y1 = min(h - 1, y0 + 1)
        wy = max(0.0, min(1.0, fy - y0))
        row0 = y0 * w * 4
        row1 = y1 * w * 4
        dst_row = ty * tw * 4
        for tx in range(tw):
            fx = (tx + 0.5) * sx_ratio - 0.5
            x0 = max(0, min(w - 1, int(fx)))
            x1 = min(w - 1, x0 + 1)
            wx = max(0.0, min(1.0, fx - x0))
            i00 = row0 + x0 * 4
            i10 = row0 + x1 * 4
            i01 = row1 + x0 * 4
            i11 = row1 + x1 * 4
            d = dst_row + tx * 4
            w00 = (1.0 - wx) * (1.0 - wy)
            w10 = wx * (1.0 - wy)
            w01 = (1.0 - wx) * wy
            w11 = wx * wy
            for c in range(4):
                val = (
                    rgba[i00 + c] * w00
                    + rgba[i10 + c] * w10
                    + rgba[i01 + c] * w01
                    + rgba[i11 + c] * w11
                )
                out[d + c] = max(0, min(255, int(val + 0.5)))
    return bytes(out)


def convert_native_icon_to_fra(
    src: Path,
    dest: Path,
    max_dim: int = NATIVE_ICON_MAX_DIM,
    *,
    fmtv_image_dir: Path | None = None,
) -> None:
    src_img = src
    tmp_png: Path | None = None
    try:
        if src.suffix.lower() == ".svg":
            rsvg = shutil.which("rsvg-convert")
            if not rsvg:
                raise ValueError(
                    f"SVG icon {src.name!r} requires rsvg-convert on PATH "
                    "(or provide a PNG/JPEG/FRA1/FRA2 icon)"
                )
            tmp_png = dest.with_suffix(".svg.png")
            res = subprocess.run(
                [rsvg, "-w", str(max_dim), "-h", str(max_dim), "--keep-aspect-ratio", "-o", str(tmp_png), str(src)],
                capture_output=True,
                text=True,
                check=False,
            )
            if res.returncode != 0 or not tmp_png.is_file():
                detail = (res.stderr or res.stdout or "").strip()
                raise ValueError(f"Failed to rasterize SVG icon {src.name!r}: {detail or res.returncode}")
            src_img = tmp_png

        converted = False
        try:
            from PIL import Image  # type: ignore[import-not-found]
        except ImportError:
            Image = None  # type: ignore[assignment]

        if Image is not None:
            with Image.open(src_img) as im:
                if im.width < 1 or im.height < 1 or im.width > 4096 or im.height > 4096:
                    raise ValueError(f"Icon dimensions out of bounds: {im.width}x{im.height}")
                if im.width > max_dim or im.height > max_dim:
                    if im.width * max_dim > im.height * max_dim:
                        tw = max_dim
                        th = max(1, im.height * max_dim // im.width)
                    else:
                        th = max_dim
                        tw = max(1, im.width * max_dim // im.height)
                    resample = getattr(getattr(Image, "Resampling", Image), "LANCZOS", 1)
                    im = im.convert("RGBA").resize((tw, th), resample)
                else:
                    im = im.convert("RGBA")
                fra = encode_fra_from_rgba(im.tobytes(), im.width, im.height)
                dest.write_bytes(fra)
                converted = True

        if not converted:
            # Zero-dependency fallback for standard 8-bit non-interlaced PNGs
            # so Windows/minimal Python hosts need neither Pillow nor Go.
            raw_img = src_img.read_bytes()
            decoded = _decode_png_rgba_stdlib(raw_img)
            if decoded is not None:
                rgba, w, h = decoded
                if w > max_dim or h > max_dim:
                    if w * max_dim > h * max_dim:
                        tw = max_dim
                        th = max(1, h * max_dim // w)
                    else:
                        th = max_dim
                        tw = max(1, w * max_dim // h)
                    rgba = _resize_rgba_bilinear(rgba, w, h, tw, th)
                    w, h = tw, th
                dest.write_bytes(encode_fra_from_rgba(rgba, w, h))
                converted = True

        if not converted:
            img_tool_dir = fmtv_image_dir if fmtv_image_dir is not None else DEFAULT_FMTV_IMAGE_DIR
            go_bin = shutil.which("go")
            if go_bin and (img_tool_dir / "main.go").is_file():
                res = subprocess.run(
                    [go_bin, "run", ".", "--compress", str(src_img.resolve()), str(dest.resolve()),
                     str(max_dim), str(max_dim)],
                    cwd=str(img_tool_dir),
                    capture_output=True,
                    text=True,
                    check=False,
                )
                if res.returncode != 0 or not dest.is_file():
                    detail = (res.stderr or res.stdout or "").strip()
                    raise ValueError(f"Failed to convert icon {src.name!r}: {detail or res.returncode}")
                converted = True

        if not converted:
            raise ValueError(
                f"Cannot convert icon {src.name!r}: provide a standard 8-bit PNG or FRA1/FRA2 .rgba icon, "
                "or install Pillow (pip install Pillow) or Go"
            )
        out_raw = dest.read_bytes()
        if not is_valid_fra_icon(out_raw):
            raise ValueError(f"Converted icon {src.name!r} failed FRA1/FRA2 validation (size={len(out_raw)})")
    finally:
        if tmp_png is not None:
            with contextlib.suppress(OSError):
                tmp_png.unlink()


def is_safe_native_rel_path(rel: str, max_len: int = 160) -> bool:
    if not isinstance(rel, str) or not rel or len(rel) > max_len or rel.startswith("/"):
        return False
    if any(ord(c) < 0x20 or ord(c) > 0x7E or c == "\\" for c in rel):
        return False
    parts = rel.split("/")
    return all(bool(seg) and seg not in (".", "..") for seg in parts)


def check_native_exec_header(exec_path: Path, allow_any_arch: bool = False) -> str:
    raw = exec_path.read_bytes()[:20]
    if raw.startswith(b"\x7fELF"):
        if len(raw) < 20:
            raise ValueError(f"Truncated ELF executable: {exec_path}")
        ei_class = raw[4]
        ei_data = raw[5]
        e_machine = int.from_bytes(raw[18:20], "little" if ei_data == 1 else "big")
        if not allow_any_arch and not (ei_class == 1 and ei_data == 1 and e_machine == 40):
            raise ValueError(
                f"Executable {exec_path.name!r} is not 32-bit little-endian ARM ELF "
                f"(class={ei_class}, data={ei_data}, machine={e_machine}); pass --allow-any-arch to override"
            )
        return "elf-armv7" if (ei_class == 1 and ei_data == 1 and e_machine == 40) else f"elf-machine-{e_machine}"
    if raw.startswith(b"#!"):
        return "script"
    raise ValueError(f"Executable {exec_path.name!r} is neither an ELF binary nor a #! script")


def _normalize_tar_member_name(raw_name: str) -> str:
    # Strip only explicit leading "./" prefixes, preserving dot-prefixed entries
    # like "./.config/gzdoom/gzdoom.ini" -> ".config/gzdoom/gzdoom.ini".
    name = raw_name
    while name.startswith("./"):
        name = name[2:]
    return name.rstrip("/")


def extract_native_app_package(source: Path, dest_dir: Path) -> Path:
    if source.is_dir():
        return source
    if not source.is_file():
        raise ValueError(f"Native app source not found: {source}")
    total_bytes = 0
    file_count = 0
    dest_resolved = dest_dir.resolve()
    with tarfile.open(source, mode="r:*") as tf:
        for member in tf.getmembers():
            name = _normalize_tar_member_name(member.name)
            if not name or name == ".":
                continue
            if name.startswith("/") or "\\" in name:
                raise ValueError(f"Unsafe archive member path: {member.name!r}")
            parts = name.split("/")
            if any(not seg or seg in (".", "..") for seg in parts):
                raise ValueError(f"Unsafe archive member path: {member.name!r}")
            if any(_should_skip_pkg_name(seg) for seg in parts):
                continue
            if member.issym() or member.islnk() or member.isdev() or member.isfifo():
                raise ValueError(f"Disallowed archive member type (symlink/device/fifo): {member.name!r}")
            target = (dest_dir / name).resolve()
            if dest_resolved not in target.parents and target != dest_resolved:
                raise ValueError(f"Archive member escapes staging dir: {member.name!r}")
            if member.isdir():
                target.mkdir(parents=True, exist_ok=True)
            elif member.isfile():
                file_count += 1
                total_bytes += member.size
                if file_count > MAX_NATIVE_APP_FILES or total_bytes > MAX_NATIVE_APP_BYTES:
                    raise ValueError("Native app archive exceeds file count or size limit")
                target.parent.mkdir(parents=True, exist_ok=True)
                src_f = tf.extractfile(member)
                if src_f is None:
                    raise ValueError(f"Cannot read archive member: {member.name!r}")
                data = src_f.read()
                target.write_bytes(data)
                os.chmod(target, 0o755 if (member.mode & 0o111) else 0o644)
            else:
                raise ValueError(f"Unsupported archive member: {member.name!r}")
    if (dest_dir / "app.json").is_file():
        return dest_dir
    top_dirs = [p for p in dest_dir.iterdir() if p.is_dir() and not _should_skip_pkg_name(p.name)]
    if len(top_dirs) == 1 and (top_dirs[0] / "app.json").is_file():
        return top_dirs[0]
    raise ValueError(f"No app.json found in {source}")


def _looks_executable(path: Path) -> bool:
    with path.open("rb") as f:
        head = f.read(4)
    return head == b"\x7fELF" or head[:2] == b"#!"


def validate_native_app_dir(
    pkg_dir: Path,
    *,
    allow_any_arch: bool = False,
    work_dir: Path | None = None,
    fmtv_image_dir: Path | None = None,
) -> tuple[dict, list[dict]]:
    manifest_path = pkg_dir / "app.json"
    if not manifest_path.is_file() or manifest_path.is_symlink():
        raise ValueError(f"Missing regular app.json in {pkg_dir}")
    raw_bytes = manifest_path.read_bytes()
    if len(raw_bytes) > 65536:
        raise ValueError("app.json exceeds 64 KiB limit")
    try:
        doc = json.loads(raw_bytes.decode("utf-8"))
    except Exception as exc:
        raise ValueError(f"Invalid UTF-8/JSON in app.json: {exc}") from exc
    if not isinstance(doc, dict):
        raise ValueError("app.json root must be a JSON object")
    if doc.get("schema") != 1:
        raise ValueError('app.json requires "schema": 1')

    app_id = doc.get("id")
    if not isinstance(app_id, str) or not NATIVE_APP_ID_RE.fullmatch(app_id):
        raise ValueError(f"Invalid app.json id {app_id!r} (expected ^[a-z0-9][a-z0-9_-]{{0,47}}$)")
    name = doc.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 120 or any(ord(c) < 0x20 for c in name):
        raise ValueError(f"Invalid app.json name {name!r}")
    exec_rel = doc.get("exec")
    if not is_safe_native_rel_path(exec_rel):
        raise ValueError(f"Invalid app.json exec {exec_rel!r}")

    pkg_root = pkg_dir.resolve()
    exec_path = pkg_dir / exec_rel
    if exec_path.is_symlink() or not exec_path.is_file():
        raise ValueError(f"app.json exec does not exist as a regular file: {exec_rel!r}")
    if pkg_root not in exec_path.resolve().parents:
        raise ValueError(f"app.json exec escapes package directory: {exec_rel!r}")
    exec_type = check_native_exec_header(exec_path, allow_any_arch=allow_any_arch)
    exec_sha256 = hashlib.sha256(exec_path.read_bytes()).hexdigest()

    args = doc.get("args", [])
    if not isinstance(args, list) or len(args) > 32 or not all(
        isinstance(a, str) and len(a) <= 256 and "\x00" not in a for a in args
    ):
        raise ValueError("app.json args must be a list of up to 32 strings")

    lib_paths = doc.get("libraryPaths", [])
    if not isinstance(lib_paths, list) or len(lib_paths) > 8:
        raise ValueError("app.json libraryPaths must be a list of up to 8 relative paths")
    for lp in lib_paths:
        if lp != "." and not is_safe_native_rel_path(lp):
            raise ValueError(f"Invalid libraryPaths entry: {lp!r}")
        lp_dir = pkg_dir if lp == "." else (pkg_dir / lp)
        if lp_dir.is_symlink() or not lp_dir.is_dir():
            raise ValueError(f"libraryPaths directory missing or symlink: {lp!r}")
        lp_resolved = lp_dir.resolve()
        if lp_resolved != pkg_root and pkg_root not in lp_resolved.parents:
            raise ValueError(f"libraryPaths entry escapes package directory: {lp!r}")

    env = doc.get("env", {})
    if not isinstance(env, dict) or len(env) > 32:
        raise ValueError("app.json env must be an object of up to 32 string entries")
    for k, v in env.items():
        if (
            not isinstance(k, str)
            or not isinstance(v, str)
            or not NATIVE_APP_ENV_KEY_RE.fullmatch(k)
            or k.startswith("LD_")
            or k.startswith("ALVIDAA_")
            or k in DISALLOWED_NATIVE_ENV_KEYS
            or len(v) > 192
            or any(ord(c) < 0x20 or ord(c) > 0x7E for c in v)
        ):
            raise ValueError(f"Disallowed or invalid env entry: {k!r}")

    run_as = doc.get("runAs", "ui")
    if run_as not in ("ui", "root"):
        raise ValueError(f'app.json runAs must be "ui" or "root", got {run_as!r}')
    home_key = doc.get("homeKey", "sigterm")
    if home_key not in ("sigterm", "ignore"):
        raise ValueError(f'app.json homeKey must be "sigterm" or "ignore", got {home_key!r}')
    icon_rel = doc.get("icon")
    icon_staged = False
    converted_icon_path: Path | None = None
    if icon_rel is not None:
        if not is_safe_native_rel_path(icon_rel):
            raise ValueError(f"Invalid app.json icon path: {icon_rel!r}")
        icon_path = pkg_dir / icon_rel
        if icon_path.is_symlink() or not icon_path.is_file():
            raise ValueError(f"app.json icon does not exist as a regular file: {icon_rel!r}")
        if pkg_root not in icon_path.resolve().parents:
            raise ValueError(f"app.json icon escapes package directory: {icon_rel!r}")
        if icon_path.lstat().st_size > MAX_NATIVE_ICON_SRC_BYTES:
            raise ValueError(f"app.json icon exceeds 4 MiB limit: {icon_rel!r}")
        icon_raw = icon_path.read_bytes()
        if is_valid_fra_icon(icon_raw):
            icon_staged = True
        elif work_dir is not None:
            work_dir.mkdir(parents=True, exist_ok=True)
            converted_icon_path = work_dir / "icon.rgba"
            convert_native_icon_to_fra(icon_path, converted_icon_path, fmtv_image_dir=fmtv_image_dir)
            icon_staged = True
    else:
        default_icon = pkg_dir / "icon.rgba"
        if default_icon.is_file() and not default_icon.is_symlink():
            if is_valid_fra_icon(default_icon.read_bytes()):
                icon_staged = True

    exec_norm = posixpath.normpath(exec_rel)
    files: list[dict] = []
    total_bytes = 0
    for root_str, dirnames, filenames in os.walk(pkg_dir, followlinks=False):
        root_p = Path(root_str)
        # Preserve hidden config dirs (e.g. .config/gzdoom/); only drop VCS/OS metadata.
        dirnames[:] = sorted(d for d in dirnames if not _should_skip_pkg_name(d))
        for d in dirnames:
            if (root_p / d).is_symlink():
                raise ValueError(f"Symlink directory disallowed in native app package: {d!r}")
        for fn in sorted(filenames):
            if _should_skip_pkg_name(fn):
                continue
            fp = root_p / fn
            if fp.is_symlink() or not fp.is_file():
                raise ValueError(f"Non-regular file or symlink disallowed in package: {fp}")
            rel = fp.relative_to(pkg_dir).as_posix()
            if not is_safe_native_rel_path(rel, max_len=240):
                raise ValueError(f"Unsafe relative file path in package: {rel!r}")
            if converted_icon_path is not None and rel == "icon.rgba":
                continue
            st = fp.lstat()
            total_bytes += st.st_size
            if len(files) >= MAX_NATIVE_APP_FILES or total_bytes > MAX_NATIVE_APP_BYTES:
                raise ValueError("Native app package exceeds file count or size limit")
            # Windows keeps no execute bit, so also go by content: an `exec` start script may run another program.
            is_exec = (rel == exec_norm) or bool(st.st_mode & 0o111) or _looks_executable(fp)
            files.append({
                "rel": rel,
                "src": fp,
                "mode": 0o755 if is_exec else 0o644,
                "size": st.st_size,
            })

    if converted_icon_path is not None:
        ist = converted_icon_path.lstat()
        total_bytes += ist.st_size
        if len(files) >= MAX_NATIVE_APP_FILES or total_bytes > MAX_NATIVE_APP_BYTES:
            raise ValueError("Native app package exceeds file count or size limit")
        files.append({
            "rel": "icon.rgba",
            "src": converted_icon_path,
            "mode": 0o644,
            "size": ist.st_size,
        })

    summary = {
        "id": app_id,
        "tileId": f"native_{app_id}",
        "name": name,
        "exec": exec_norm,
        "execType": exec_type,
        "execSha256": exec_sha256,
        "runAs": run_as,
        "homeKey": home_key,
        "libraryPaths": lib_paths,
        "iconStaged": icon_staged,
        "fileCount": len(files),
        "totalBytes": total_bytes,
    }
    return summary, files


def parse_app_manifest_bytes(raw: bytes, expected_id: str | None = None) -> dict:
    doc = json.loads(raw.decode("utf-8"))
    if not isinstance(doc, dict) or doc.get("schema") != 1:
        raise ValueError("unsupported app.json schema")
    if expected_id is not None and doc.get("id") != expected_id:
        raise ValueError("app.json id mismatch")
    return doc


def parse_launcher_manifest_bytes(raw: bytes, expected_id: str | None = None) -> dict:
    doc = json.loads(raw.decode("utf-8"))
    if not isinstance(doc, dict):
        raise ValueError("launcher.json must be a JSON object")
    if "schema" in doc and doc.get("schema") != 1:
        raise ValueError("unsupported launcher.json schema")
    lid = doc.get("id")
    if not isinstance(lid, str) or not NATIVE_APP_ID_RE.fullmatch(lid) or lid in ("default", "builtin"):
        raise ValueError(f"invalid launcher id: {lid!r}")
    if expected_id is not None and lid != expected_id:
        raise ValueError("launcher.json id mismatch")
    renderer = doc.get("renderer")
    if renderer not in VALID_LAUNCHER_RENDERERS:
        raise ValueError(f"invalid launcher renderer: {renderer!r}")
    min_proto = doc.get("minProtocol")
    if not isinstance(min_proto, int) or isinstance(min_proto, bool) or min_proto < 1 or min_proto > MAX_LAUNCHER_PROTOCOL:
        raise ValueError(f"invalid launcher minProtocol: {min_proto!r}")
    return doc


def validate_launcher_dir(
    pkg_dir: Path,
    *,
    allow_any_arch: bool = False,
) -> tuple[dict, list[dict]]:
    """Validate an executable launcher package directory (launcher.json) and list its files."""
    if not pkg_dir.is_dir():
        raise ValueError(f"Launcher package directory not found: {pkg_dir}")
    manifest_path = pkg_dir / "launcher.json"
    if manifest_path.is_symlink() or not manifest_path.is_file():
        raise ValueError(f"Missing regular launcher.json in {pkg_dir}")
    raw = manifest_path.read_bytes()
    if len(raw) > 65536:
        raise ValueError("launcher.json exceeds 64 KiB limit")
    doc = parse_launcher_manifest_bytes(raw)

    lid = doc["id"]
    name = doc.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 64 or any(ord(c) < 0x20 or ord(c) == 0x7F for c in name):
        raise ValueError(f"Invalid launcher.json name: {name!r}")

    desc = doc.get("description", "")
    if not isinstance(desc, str) or len(desc) > 256 or any(ord(c) < 0x20 or ord(c) == 0x7F for c in desc):
        raise ValueError("Invalid launcher.json description")

    exec_rel = doc.get("exec")
    if not is_safe_native_rel_path(exec_rel):
        raise ValueError(f"Invalid launcher.json exec path: {exec_rel!r}")
    exec_path = pkg_dir / exec_rel
    if exec_path.is_symlink() or not exec_path.is_file():
        raise ValueError(f"launcher.json exec is missing or not a regular file: {exec_rel!r}")
    pkg_root = pkg_dir.resolve()
    if pkg_root not in exec_path.resolve().parents:
        raise ValueError(f"launcher.json exec escapes package directory: {exec_rel!r}")

    exec_type = check_native_exec_header(exec_path, allow_any_arch=allow_any_arch)
    exec_sha256 = hashlib.sha256(exec_path.read_bytes()).hexdigest()
    pinned_sha = doc.get("sha256")
    if pinned_sha is not None:
        if not isinstance(pinned_sha, str) or not re.fullmatch(r"[0-9a-f]{64}", pinned_sha):
            raise ValueError(f"Invalid launcher.json sha256: {pinned_sha!r}")
        if pinned_sha != exec_sha256:
            raise ValueError(f"launcher.json sha256 mismatch: expected {pinned_sha}, got {exec_sha256}")

    args = doc.get("args", [])
    if not isinstance(args, list) or len(args) > 32 or any(
        not isinstance(a, str) or len(a) > 256 or any(ord(c) < 0x20 or ord(c) == 0x7F for c in a)
        for a in args
    ):
        raise ValueError("launcher.json args must be up to 32 bounded printable strings")

    exec_norm = posixpath.normpath(exec_rel)
    files: list[dict] = []
    total_bytes = 0
    for root_str, dirnames, filenames in os.walk(pkg_dir, followlinks=False):
        root_p = Path(root_str)
        dirnames[:] = sorted(d for d in dirnames if not _should_skip_pkg_name(d))
        for d in dirnames:
            if (root_p / d).is_symlink():
                raise ValueError(f"Symlink directory disallowed in launcher package: {d!r}")
        for fn in sorted(filenames):
            if _should_skip_pkg_name(fn):
                continue
            fp = root_p / fn
            if fp.is_symlink() or not fp.is_file():
                raise ValueError(f"Non-regular file or symlink disallowed in launcher package: {fp}")
            rel = fp.relative_to(pkg_dir).as_posix()
            if not is_safe_native_rel_path(rel, max_len=240):
                raise ValueError(f"Unsafe relative file path in launcher package: {rel!r}")
            st = fp.lstat()
            total_bytes += st.st_size
            if len(files) >= MAX_NATIVE_APP_FILES or total_bytes > MAX_NATIVE_APP_BYTES:
                raise ValueError("Launcher package exceeds file count or size limit")
            is_exec = (rel == exec_norm) or bool(st.st_mode & 0o111) or _looks_executable(fp)
            files.append({
                "rel": rel,
                "src": fp,
                "mode": 0o755 if is_exec else 0o644,
                "size": st.st_size,
            })

    summary = {
        "id": lid,
        "name": name,
        "description": desc,
        "renderer": doc["renderer"],
        "minProtocol": doc["minProtocol"],
        "exec": exec_norm,
        "execType": exec_type,
        "execSha256": exec_sha256,
        "fileCount": len(files),
        "totalBytes": total_bytes,
    }
    return summary, files


def build_app_tree_tar_bytes(files: list[dict], *, guard=None, tv_app_dir: str | None = None) -> bytes:
    """Pack validated native-app files into a root-owned POSIX tar stream."""
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as tf:
        for item in files:
            rel = item["rel"]
            if guard is not None and tv_app_dir is not None:
                guard.assert_allowed(f"{tv_app_dir}/{rel}")
            data = Path(item["src"]).read_bytes()
            ti = tarfile.TarInfo(name=rel)
            ti.size = len(data)
            ti.mode = int(item["mode"])
            ti.uid = 0
            ti.gid = 0
            ti.uname = "root"
            ti.gname = "root"
            tf.addfile(ti, io.BytesIO(data))
    return buf.getvalue()
