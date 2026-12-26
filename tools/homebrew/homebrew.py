#!/usr/bin/env python3
"""VIDAA Homebrew Channel — hash-verified, reversible app/tile/daemon installer.

Strictly enforces tools/launcher-host/never-touch.json on every target path,
takes once-only pristine backups of Appinfo.json before editing, verifies
SHA-256 digests on every binary/daemon artifact, and leaves a clean teardown
script + receipt for every install.

Default mode is dry-run (`plan` or `install` without `--execute`): zero writes.
"""

from __future__ import annotations

import argparse
import fnmatch
import hashlib
import json
import os
import posixpath
import re
import secrets
import shlex
import shutil
import subprocess
import sys
import tempfile
import urllib.request
from datetime import datetime, timezone
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools.homebrew import native_app_pkg  # noqa: E402

CATALOG_PATH = HERE / "catalog.json"
NEVER_TOUCH_PATH = REPO_ROOT / "tools" / "launcher-host" / "never-touch.json"

VALID_CATEGORIES = {"utility", "media", "gaming", "ambilight", "daemon", "launcher"}
VALID_KINDS = {"tile", "binary", "daemon", "native-app", "launcher"}
VALID_EVIDENCE = {"verified", "community-reported", "experimental", "hypothesis", "untested"}
VALID_ARCH = {"any", "armv7", "aarch64"}
ID_RE = re.compile(r"^[a-z0-9][a-z0-9-]{1,47}$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
SAFE_FILENAME_RE = re.compile(r"^[A-Za-z0-9._-]+$")
URL_RE = re.compile(r"^https?://[^\s/$.?#].[^\s]*$")


class SafetyRefusal(RuntimeError):
    """Raised when a path violates never-touch.json or another hard invariant."""


def norm_tv_path(raw_path: str) -> str:
    if not isinstance(raw_path, str) or not raw_path.startswith("/"):
        raise SafetyRefusal(f"TV path must be absolute: {raw_path!r}")
    if "\x00" in raw_path or "\n" in raw_path or "\r" in raw_path:
        raise SafetyRefusal(f"TV path contains control characters: {raw_path!r}")
    return posixpath.normpath(raw_path)


class NeverTouchGuard:
    """Python counterpart to tools/launcher-host/never-touch.cjs."""

    def __init__(self, policy_path: Path = NEVER_TOUCH_PATH):
        data = json.loads(policy_path.read_text(encoding="utf-8"))
        self.rules = data.get("rules", [])
        self._self_test(data.get("selfTest", {}))

    def _matches(self, rule: dict, path: str) -> bool:
        rtype = rule["type"]
        pattern = rule["match"]
        if rtype == "exact":
            return path == pattern
        if rtype == "prefix":
            return path == pattern or path.startswith(pattern.rstrip("/") + "/")
        if rtype == "glob":
            return fnmatch.fnmatch(path, pattern)
        raise SafetyRefusal(f"Unknown never-touch rule type: {rtype!r}")

    def check(self, raw_path: str):
        path = norm_tv_path(raw_path)
        for rule in self.rules:
            if self._matches(rule, path):
                return rule
        return None

    def assert_allowed(self, raw_path: str) -> str:
        path = norm_tv_path(raw_path)
        hit = self.check(path)
        if hit is not None:
            raise SafetyRefusal(
                f"Refusing path {path!r}: matched never-touch rule "
                f"{hit['id']!r} ({hit['reason']})"
            )
        return path

    def _self_test(self, self_test: dict):
        refused = self_test.get("refused", {})
        allowed = self_test.get("allowed", [])
        rule_ids = {r["id"] for r in self.rules}
        for rid, paths in refused.items():
            if rid not in rule_ids:
                raise SafetyRefusal(f"never-touch selfTest references unknown rule {rid!r}")
            for p in paths:
                hit = self.check(p)
                if hit is None or hit["id"] != rid:
                    raise SafetyRefusal(
                        f"never-touch selfTest failed: {p!r} expected {rid!r}, got {hit}"
                    )
        for p in allowed:
            hit = self.check(p)
            if hit is not None:
                raise SafetyRefusal(
                    f"never-touch selfTest failed: allowed path {p!r} matched {hit['id']!r}"
                )


def load_catalog(catalog_path: Path = CATALOG_PATH) -> dict:
    return json.loads(catalog_path.read_text(encoding="utf-8"))


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def validate_catalog(catalog: dict, guard: NeverTouchGuard) -> list[str]:
    errors: list[str] = []
    if catalog.get("schema") != 1:
        errors.append(f"Unsupported catalog schema: {catalog.get('schema')!r}")

    for key in ("default_base_dir", "selinux_base_dir", "appinfo_path"):
        val = catalog.get(key)
        try:
            guard.assert_allowed(val)
        except SafetyRefusal as exc:
            errors.append(f"{key}: {exc}")

    apps_dir = catalog.get("apps_dir", native_app_pkg.CANONICAL_APPS_DIR)
    app_data_dir = catalog.get("app_data_dir", native_app_pkg.CANONICAL_APP_DATA_DIR)
    launchers_dir = catalog.get("launchers_dir", native_app_pkg.CANONICAL_LAUNCHERS_DIR)
    for key, val in (("apps_dir", apps_dir), ("app_data_dir", app_data_dir), ("launchers_dir", launchers_dir)):
        try:
            guard.assert_allowed(val)
        except SafetyRefusal as exc:
            errors.append(f"{key}: {exc}")

    packages = catalog.get("packages")
    if not isinstance(packages, list) or not packages:
        errors.append("packages must be a non-empty list")
        return errors

    seen: set[str] = set()
    for pkg in packages:
        pid = pkg.get("id", "")
        if not isinstance(pid, str) or not ID_RE.match(pid):
            errors.append(f"Invalid package id: {pid!r}")
            continue
        if pid in seen:
            errors.append(f"Duplicate package id: {pid!r}")
        seen.add(pid)

        for field in ("name", "summary", "version", "teardown"):
            if not isinstance(pkg.get(field), str) or not pkg[field].strip():
                errors.append(f"{pid}: missing non-empty {field}")

        if pkg.get("category") not in VALID_CATEGORIES:
            errors.append(f"{pid}: invalid category {pkg.get('category')!r}")
        if pkg.get("kind") not in VALID_KINDS:
            errors.append(f"{pid}: invalid kind {pkg.get('kind')!r}")
        if pkg.get("evidence") not in VALID_EVIDENCE:
            errors.append(f"{pid}: invalid evidence {pkg.get('evidence')!r}")
        if pkg.get("arch") not in VALID_ARCH:
            errors.append(f"{pid}: invalid arch {pkg.get('arch')!r}")
        tested_socs = pkg.get("testedSocs")
        if tested_socs is not None:
            if (
                not isinstance(tested_socs, list)
                or not tested_socs
                or not all(isinstance(s, str) and bool(s.strip()) for s in tested_socs)
            ):
                errors.append(f"{pid}: testedSocs must be a non-empty list of SoC strings")

        kind = pkg.get("kind")
        if kind == "tile":
            url = pkg.get("default_url", "")
            if not isinstance(url, str) or not URL_RE.match(url):
                errors.append(f"{pid}: invalid default_url {url!r}")
        elif kind == "native-app":
            app_id = pkg.get("app_id", pid)
            if not isinstance(app_id, str) or not native_app_pkg.NATIVE_APP_ID_RE.fullmatch(app_id):
                errors.append(f"{pid}: invalid app_id {app_id!r}")
            rel_url = pkg.get("release_url")
            pinned_sha = pkg.get("sha256")
            if rel_url is not None:
                if not isinstance(rel_url, str) or not URL_RE.match(rel_url):
                    errors.append(f"{pid}: invalid release_url {rel_url!r}")
                if not isinstance(pinned_sha, str) or not SHA256_RE.match(pinned_sha.lower()):
                    errors.append(f"{pid}: release_url requires a pinned 64-hex sha256")
            elif pinned_sha is not None and (not isinstance(pinned_sha, str) or not SHA256_RE.match(pinned_sha.lower())):
                errors.append(f"{pid}: invalid sha256 {pinned_sha!r}")
            if isinstance(apps_dir, str) and apps_dir.startswith("/") and isinstance(app_id, str):
                try:
                    guard.assert_allowed(posixpath.join(apps_dir, app_id))
                    guard.assert_allowed(posixpath.join(app_data_dir, app_id))
                except SafetyRefusal as exc:
                    errors.append(f"{pid} (native-app): {exc}")
        elif kind == "launcher":
            launcher_id = pkg.get("launcher_id", pid)
            if (
                not isinstance(launcher_id, str)
                or not native_app_pkg.NATIVE_APP_ID_RE.fullmatch(launcher_id)
                or launcher_id in ("default", "builtin")
            ):
                errors.append(f"{pid}: invalid launcher_id {launcher_id!r}")
            renderer = pkg.get("renderer")
            if renderer not in native_app_pkg.VALID_LAUNCHER_RENDERERS:
                errors.append(f"{pid}: invalid launcher renderer {renderer!r}")
            min_proto = pkg.get("minProtocol", 1)
            if not isinstance(min_proto, int) or isinstance(min_proto, bool) or min_proto < 1:
                errors.append(f"{pid}: invalid minProtocol {min_proto!r}")
            if isinstance(launchers_dir, str) and launchers_dir.startswith("/") and isinstance(launcher_id, str):
                try:
                    guard.assert_allowed(posixpath.join(launchers_dir, launcher_id))
                except SafetyRefusal as exc:
                    errors.append(f"{pid} (launcher): {exc}")
        else:
            bname = pkg.get("binary_name", "")
            if not isinstance(bname, str) or not SAFE_FILENAME_RE.match(bname):
                errors.append(f"{pid}: invalid binary_name {bname!r}")

        for base_key in ("default_base_dir", "selinux_base_dir"):
            base = catalog.get(base_key, "")
            if isinstance(base, str) and base.startswith("/"):
                try:
                    guard.assert_allowed(posixpath.join(base, pid))
                    guard.assert_allowed(posixpath.join(base, "receipts", f"{pid}.json"))
                except SafetyRefusal as exc:
                    errors.append(f"{pid} ({base_key}): {exc}")

    return errors


def find_package(catalog: dict, pkg_id: str) -> dict:
    for pkg in catalog.get("packages", []):
        if pkg.get("id") == pkg_id:
            return pkg
    raise KeyError(f"Unknown homebrew package: {pkg_id!r}")


def resolve_base_dir(catalog: dict, selinux: bool, guard: NeverTouchGuard) -> str:
    base = catalog["selinux_base_dir"] if selinux else catalog["default_base_dir"]
    return guard.assert_allowed(base)


def resolve_apps_dir(catalog: dict, guard: NeverTouchGuard) -> str:
    return guard.assert_allowed(catalog.get("apps_dir") or native_app_pkg.CANONICAL_APPS_DIR)


def resolve_app_data_dir(catalog: dict, guard: NeverTouchGuard) -> str:
    return guard.assert_allowed(catalog.get("app_data_dir") or native_app_pkg.CANONICAL_APP_DATA_DIR)


def resolve_launchers_dir(catalog: dict, guard: NeverTouchGuard) -> str:
    return guard.assert_allowed(catalog.get("launchers_dir") or native_app_pkg.CANONICAL_LAUNCHERS_DIR)


def build_tile_entry(pkg: dict, tile_url: str, icon_url: str) -> dict:
    if not URL_RE.match(tile_url):
        raise ValueError(f"Invalid tile URL: {tile_url!r}")
    if not URL_RE.match(icon_url):
        raise ValueError(f"Invalid icon URL: {icon_url!r}")
    return {
        "Id": pkg["id"],
        "AppName": pkg["name"],
        "Title": pkg["name"],
        "URL": tile_url,
        "StartCommand": tile_url,
        "IconURL": icon_url,
        "Icon_96": icon_url,
        "Image": icon_url,
        "Thumb": icon_url,
        "Type": "Browser",
        "InstallTime": datetime.now(timezone.utc).strftime("%Y-%m-%d"),
        "RunTimes": 0,
        "StoreType": "99",
        "PreInstall": False,
        "ManagedBy": "alvidaa-homebrew",
    }


def derive_icon_url(pkg: dict, tile_url: str) -> str:
    icon_path = pkg.get("icon_path") or "/icon.png"
    if icon_path.startswith(("http://", "https://")):
        return icon_path
    parts = tile_url.split("/", 3)
    origin = f"{parts[0]}//{parts[2]}"
    return origin + (icon_path if icon_path.startswith("/") else "/" + icon_path)


def render_teardown_script(pkg: dict, install_dir: str, receipt_path: str) -> str:
    lines = [
        "#!/bin/sh",
        f"# Reversible teardown for {pkg['id']} (alvidaa homebrew)",
        "set -eu",
    ]
    if pkg["kind"] in ("binary", "daemon"):
        bname = pkg["binary_name"]
        pidfile = posixpath.join(install_dir, f"{bname}.pid")
        lines.append(f'if [ -f {shlex.quote(pidfile)} ]; then')
        lines.append(f'  kill "$(cat {shlex.quote(pidfile)})" 2>/dev/null || true')
        lines.append("fi")
        lines.append(f"rm -rf {shlex.quote(install_dir)}")
    elif pkg["kind"] == "native-app":
        d = shlex.quote(install_dir)
        lines.append(f'if [ -d {d} ] && [ ! -L {d} ] && [ -f {d}/app.json ] && [ ! -L {d}/app.json ]; then')
        lines.append(f"  rm -rf {d}")
        lines.append(f"elif [ -e {d} ] || [ -L {d} ]; then")
        lines.append(f'  echo "refusing to remove {d}: not a native app directory" >&2; exit 1')
        lines.append("fi")
    elif pkg["kind"] == "launcher":
        d = shlex.quote(install_dir)
        lines.append(f'if [ -d {d} ] && [ ! -L {d} ] && [ -f {d}/launcher.json ] && [ ! -L {d}/launcher.json ]; then')
        lines.append(f"  rm -rf {d}")
        lines.append(f"elif [ -e {d} ] || [ -L {d} ]; then")
        lines.append(f'  echo "refusing to remove {d}: not a launcher directory" >&2; exit 1')
        lines.append("fi")
    lines.append(f"rm -f {shlex.quote(receipt_path)}")
    return "\n".join(lines) + "\n"


BUSYBOX_PATHS = ("/usr/local/bin/busybox", "/var/local/tvtools/busybox")
# Never removed recursively, whatever a receipt says.
BROAD_DELETE_REFUSED = frozenset({
    "/", "/APPS", "/var", "/var/local", "/var/local/alvidaa",
    native_app_pkg.CANONICAL_BASE_DIR, native_app_pkg.CANONICAL_DIRECTFB_DIR, native_app_pkg.CANONICAL_APPS_DIR,
    native_app_pkg.CANONICAL_APP_DATA_DIR, native_app_pkg.CANONICAL_LAUNCHERS_DIR, native_app_pkg.CANONICAL_HOMEBREW_DIR,
})


def remote_applet(name: str) -> str:
    """Shell function tv_<name>: the TV's own tool when present, else a BusyBox applet."""
    fallbacks = " ".join(f'elif [ -x {b} ]; then {b} {name} "$@";' for b in BUSYBOX_PATHS)
    return (
        f'tv_{name}() {{ if command -v {name} >/dev/null 2>&1; then {name} "$@"; '
        f"{fallbacks} else return 127; fi; }}; "
    )


def shared_dirs_script(anchor: str, dirs: list[str]) -> str:
    """Create `dirs` directly inside `anchor`, which a Lane 4 install may have made immutable (chattr +i).

    The lock is lifted only when it is really set and is put back before returning.
    """
    base = shlex.quote(anchor)
    quoted = " ".join(shlex.quote(d) for d in dirs)
    return (
        remote_applet("lsattr") + remote_applet("chattr") +
        f"umask 022; base={base}; sup=\"$base/directfb/bin/alvidaa-supervisor\"; "
        f"mk() {{ for d in {quoted}; do "
        '[ -d "$d" ] && [ ! -L "$d" ] && continue; '
        '[ ! -e "$d" ] && [ ! -L "$d" ] && mkdir -p "$d" || return 1; done; }; '
        'locked() { if f=$(tv_lsattr -d "$base" 2>/dev/null); then '
        'case "${f%% *}" in *i*) return 0;; esac; return 1; fi; '
        '[ -x "$sup" ] && "$sup" --dir-immutable "$base" 2>/dev/null | grep -q \'"immutable": *true\'; }; '
        'setlock() { tv_chattr "$1" "$base" 2>/dev/null && return 0; '
        '[ -x "$sup" ] && "$sup" --dir-immutable "$base" --set "$2" >/dev/null 2>&1; }; '
        "mk 2>/dev/null && exit 0; "
        'locked || { echo "cannot create directories in $base" >&2; exit 1; }; '
        'setlock -i off || { echo "cannot unlock $base" >&2; exit 1; }; '
        "mk; rc=$?; "
        'setlock +i on || { echo "could not relock $base" >&2; rc=1; }; '
        "exit $rc"
    )


class LocalTarget:
    """Offline/fake-TV filesystem target mapped under a host root directory."""

    def __init__(self, root: Path, guard: NeverTouchGuard):
        self.root = root.resolve()
        self.guard = guard

    def _map(self, tv_path: str) -> Path:
        clean = self.guard.assert_allowed(tv_path)
        rel = clean.lstrip("/")
        mapped = (self.root / rel).resolve()
        if mapped != self.root and self.root not in mapped.parents:
            raise SafetyRefusal(f"Mapped path escaped local root: {tv_path!r}")
        return mapped

    def exists(self, tv_path: str) -> bool:
        return self._map(tv_path).exists()

    def read_text(self, tv_path: str) -> str:
        return self._map(tv_path).read_text(encoding="utf-8")

    def read_bytes(self, tv_path: str) -> bytes:
        return self._map(tv_path).read_bytes()

    def write_text(self, tv_path: str, content: str, mode: int = 0o644):
        dst = self._map(tv_path)
        dst.parent.mkdir(parents=True, exist_ok=True)
        tmp = dst.with_name(f".{dst.name}.tmp.{os.getpid()}")
        tmp.write_text(content, encoding="utf-8")
        os.chmod(tmp, mode)
        tmp.replace(dst)

    def copy_file(self, local_src: Path, tv_dst: str, mode: int = 0o755):
        dst = self._map(tv_dst)
        dst.parent.mkdir(parents=True, exist_ok=True)
        tmp = dst.with_name(f".{dst.name}.tmp.{os.getpid()}")
        shutil.copyfile(local_src, tmp)
        os.chmod(tmp, mode)
        tmp.replace(dst)

    def ensure_dir(self, tv_path: str, mode: int = 0o755, owner: str | None = None):
        dst = self._map(tv_path)
        dst.mkdir(parents=True, exist_ok=True)
        os.chmod(dst, mode)

    def ensure_shared_dirs(self, dirs: list[str]):
        for d in dirs:
            self._map(d).mkdir(parents=True, exist_ok=True)

    def is_native_app_dir(self, tv_dir: str) -> bool:
        clean = self.guard.assert_allowed(tv_dir)
        host = self.root / clean.lstrip("/")
        manifest = host / "app.json"
        return host.is_dir() and not host.is_symlink() and manifest.is_file() and not manifest.is_symlink()

    def is_launcher_dir(self, tv_dir: str) -> bool:
        clean = self.guard.assert_allowed(tv_dir)
        host = self.root / clean.lstrip("/")
        manifest = host / "launcher.json"
        return host.is_dir() and not host.is_symlink() and manifest.is_file() and not manifest.is_symlink()

    def write_app_tree(self, tv_app_dir: str, files: list[dict]):
        clean_dir = self.guard.assert_allowed(tv_app_dir)
        dst = self._map(clean_dir)
        dst.parent.mkdir(parents=True, exist_ok=True)
        tmp = dst.parent / f".{dst.name}.tmp.{os.getpid()}.{secrets.token_hex(4)}"
        if tmp.exists():
            shutil.rmtree(tmp)
        tmp.mkdir(parents=True, exist_ok=True)
        try:
            for item in files:
                rel = item["rel"]
                self.guard.assert_allowed(posixpath.join(clean_dir, rel))
                out = (tmp / rel).resolve()
                if tmp.resolve() not in out.parents:
                    raise SafetyRefusal(f"Relative path escaped staging dir: {rel!r}")
                out.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(item["src"], out)
                os.chmod(out, int(item["mode"]))
            if dst.exists():
                shutil.rmtree(dst)
            tmp.rename(dst)
        except Exception:
            if tmp.exists():
                shutil.rmtree(tmp)
            raise

    def sha256(self, tv_path: str) -> str:
        return sha256_file(self._map(tv_path))

    def list_dir(self, tv_dir: str) -> list[str]:
        mapped = self._map(tv_dir)
        if not mapped.is_dir():
            return []
        return sorted(p.name for p in mapped.iterdir())

    def remove_file(self, tv_path: str):
        mapped = self._map(tv_path)
        if mapped.exists():
            mapped.unlink()

    def remove_tree(self, tv_dir: str):
        if self.guard.assert_allowed(tv_dir) in BROAD_DELETE_REFUSED:
            raise SafetyRefusal(f"Refusing broad recursive delete of {tv_dir!r}")
        mapped = self._map(tv_dir)
        if mapped.exists():
            shutil.rmtree(mapped)


class SshTarget:
    """Root-SSH target for a live TV (Dropbear PATH-safe, zero shell interpolation)."""

    def __init__(self, host: str, port: int, key: Path, guard: NeverTouchGuard):
        self.host = host
        self.port = port
        self.key = key
        self.guard = guard

    def _ssh_cmd(self, remote_cmd: str) -> list[str]:
        return [
            "ssh",
            "-p",
            str(self.port),
            "-i",
            str(self.key),
            "-o",
            "BatchMode=yes",
            "-o",
            "StrictHostKeyChecking=no",
            "-o",
            "UserKnownHostsFile=/dev/null",
            f"root@{self.host}",
            "PATH=/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin; export PATH; " + remote_cmd,
        ]

    def _run(self, remote_cmd: str, stdin_bytes: bytes | None = None, timeout: int = 30) -> subprocess.CompletedProcess:
        res = subprocess.run(
            self._ssh_cmd(remote_cmd),
            input=stdin_bytes,
            capture_output=True,
            timeout=timeout,
        )
        return res

    def exists(self, tv_path: str) -> bool:
        p = self.guard.assert_allowed(tv_path)
        res = self._run(f"test -e {shlex.quote(p)}")
        return res.returncode == 0

    def read_text(self, tv_path: str) -> str:
        return self.read_bytes(tv_path).decode("utf-8")

    def read_bytes(self, tv_path: str) -> bytes:
        p = self.guard.assert_allowed(tv_path)
        res = self._run(f"cat {shlex.quote(p)}")
        if res.returncode != 0:
            raise FileNotFoundError(f"Remote read failed for {p}: {res.stderr.decode(errors='replace')}")
        return res.stdout

    def write_text(self, tv_path: str, content: str, mode: int = 0o644):
        p = self.guard.assert_allowed(tv_path)
        parent = posixpath.dirname(p)
        tmp = f"{p}.alvidaa.tmp"
        octal = f"{mode:04o}"
        cmd = (
            f"mkdir -p {shlex.quote(parent)} && "
            f"cat > {shlex.quote(tmp)} && "
            f"chmod {octal} {shlex.quote(tmp)} && "
            f"mv {shlex.quote(tmp)} {shlex.quote(p)}"
        )
        res = self._run(cmd, stdin_bytes=content.encode("utf-8"))
        if res.returncode != 0:
            raise RuntimeError(f"Remote write failed for {p}: {res.stderr.decode(errors='replace')}")

    def copy_file(self, local_src: Path, tv_dst: str, mode: int = 0o755):
        p = self.guard.assert_allowed(tv_dst)
        parent = posixpath.dirname(p)
        tmp = f"{p}.alvidaa.tmp"
        octal = f"{mode:04o}"
        cmd = (
            f"mkdir -p {shlex.quote(parent)} && "
            f"cat > {shlex.quote(tmp)} && "
            f"chmod {octal} {shlex.quote(tmp)} && "
            f"mv {shlex.quote(tmp)} {shlex.quote(p)}"
        )
        res = self._run(cmd, stdin_bytes=local_src.read_bytes())
        if res.returncode != 0:
            raise RuntimeError(f"Remote copy failed for {p}: {res.stderr.decode(errors='replace')}")

    def ensure_dir(self, tv_path: str, mode: int = 0o755, owner: str | None = None):
        p = self.guard.assert_allowed(tv_path)
        octal = f"{mode:04o}"
        q = shlex.quote(p)
        # chmod/chown follow links: never apply them to one.
        parts = [f"mkdir -p {q}", f"[ -d {q} ]", f"[ ! -L {q} ]", f"chmod {octal} {q}"]
        if owner is not None:
            if not re.fullmatch(r"\d+:\d+", owner):
                raise ValueError(f"Invalid numeric owner: {owner!r}")
            parts.append(f"chown {owner} {q}")
        res = self._run(" && ".join(parts))
        if res.returncode != 0:
            raise RuntimeError(f"Remote ensure_dir failed for {p}: {res.stderr.decode(errors='replace')}")

    def ensure_shared_dirs(self, dirs: list[str]):
        clean = [self.guard.assert_allowed(d) for d in dirs]
        for anchor in sorted({posixpath.dirname(d) for d in clean}):
            group = [d for d in clean if posixpath.dirname(d) == anchor]
            res = self._run(shared_dirs_script(anchor, group))
            if res.returncode != 0:
                raise RuntimeError(
                    f"Cannot prepare {', '.join(group)}: {res.stderr.decode(errors='replace').strip()}"
                )

    def is_native_app_dir(self, tv_dir: str) -> bool:
        d = shlex.quote(self.guard.assert_allowed(tv_dir))
        res = self._run(f"[ -d {d} ] && [ ! -L {d} ] && [ -f {d}/app.json ] && [ ! -L {d}/app.json ]")
        return res.returncode == 0

    def is_launcher_dir(self, tv_dir: str) -> bool:
        d = shlex.quote(self.guard.assert_allowed(tv_dir))
        res = self._run(f"[ -d {d} ] && [ ! -L {d} ] && [ -f {d}/launcher.json ] && [ ! -L {d}/launcher.json ]")
        return res.returncode == 0

    def write_app_tree(self, tv_app_dir: str, files: list[dict]):
        clean_dir = self.guard.assert_allowed(tv_app_dir)
        parent = posixpath.dirname(clean_dir)
        name = posixpath.basename(clean_dir)
        token = secrets.token_hex(6)
        tmp_dir = self.guard.assert_allowed(posixpath.join(parent, f".{name}.tmp.{token}"))
        old_dir = self.guard.assert_allowed(posixpath.join(parent, f".{name}.old.{token}"))
        tar_bytes = native_app_pkg.build_app_tree_tar_bytes(files, guard=self.guard, tv_app_dir=clean_dir)
        cmd = remote_applet("tar") + (
            f"set -e; "
            f"mkdir -p {shlex.quote(parent)}; "
            # The apps directory and the app entry must be real directories, never links to somewhere else.
            f"[ -d {shlex.quote(parent)} ] && [ ! -L {shlex.quote(parent)} ] || exit 1; "
            f"if [ -L {shlex.quote(clean_dir)} ] || {{ [ -e {shlex.quote(clean_dir)} ] && [ ! -d {shlex.quote(clean_dir)} ]; }}; "
            f"then echo 'target is not a plain directory' >&2; exit 1; fi; "
            f"rm -rf {shlex.quote(tmp_dir)} {shlex.quote(old_dir)}; "
            f"mkdir {shlex.quote(tmp_dir)}; "
            f"tv_tar -xf - -C {shlex.quote(tmp_dir)}; "
            f"chown -R 0:0 {shlex.quote(tmp_dir)} 2>/dev/null || true; "
            f"chmod 0755 {shlex.quote(tmp_dir)}; "
            f"if [ -e {shlex.quote(clean_dir)} ]; then mv {shlex.quote(clean_dir)} {shlex.quote(old_dir)}; fi; "
            f"if mv {shlex.quote(tmp_dir)} {shlex.quote(clean_dir)}; then "
            f"  rm -rf {shlex.quote(old_dir)}; "
            f"else "
            f"  if [ -e {shlex.quote(old_dir)} ]; then mv {shlex.quote(old_dir)} {shlex.quote(clean_dir)}; fi; "
            f"  rm -rf {shlex.quote(tmp_dir)}; "
            f"  exit 1; "
            f"fi"
        )
        res = self._run(cmd, stdin_bytes=tar_bytes, timeout=180)
        if res.returncode != 0:
            raise RuntimeError(f"Remote write_app_tree failed for {clean_dir}: {res.stderr.decode(errors='replace')}")

    def sha256(self, tv_path: str) -> str:
        p = self.guard.assert_allowed(tv_path)
        # Dropbear/BusyBox TVs often lack sha256sum; stream back and hash host-side.
        res = self._run(f"cat {shlex.quote(p)}")
        if res.returncode != 0:
            raise FileNotFoundError(f"Remote hash read failed for {p}")
        return hashlib.sha256(res.stdout).hexdigest()

    def list_dir(self, tv_dir: str) -> list[str]:
        p = self.guard.assert_allowed(tv_dir)
        res = self._run(f"ls -1 {shlex.quote(p)} 2>/dev/null || true")
        return sorted(line.strip() for line in res.stdout.decode("utf-8", errors="replace").splitlines() if line.strip())

    def remove_file(self, tv_path: str):
        p = self.guard.assert_allowed(tv_path)
        self._run(f"rm -f {shlex.quote(p)}")

    def remove_tree(self, tv_dir: str):
        p = self.guard.assert_allowed(tv_dir)
        if p in BROAD_DELETE_REFUSED:
            raise SafetyRefusal(f"Refusing broad recursive delete of {p!r}")
        self._run(f"rm -rf {shlex.quote(p)}")


def _download_verified_artifact(url: str, expected_sha256: str, dest_path: Path) -> str:
    if not URL_RE.match(url):
        raise ValueError(f"Invalid release URL: {url!r}")
    want = expected_sha256.lower()
    if not SHA256_RE.match(want):
        raise ValueError(f"Invalid expected SHA-256 digest: {expected_sha256!r}")
    h = hashlib.sha256()
    total = 0
    dest_path.parent.mkdir(parents=True, exist_ok=True)
    req = urllib.request.Request(url, headers={"User-Agent": "alvidaa-homebrew/1"})
    try:
        with urllib.request.urlopen(req, timeout=60) as resp, dest_path.open("wb") as out:
            while True:
                chunk = resp.read(65536)
                if not chunk:
                    break
                total += len(chunk)
                if total > native_app_pkg.MAX_NATIVE_APP_BYTES:
                    raise SafetyRefusal(f"Downloaded artifact exceeds size limit ({native_app_pkg.MAX_NATIVE_APP_BYTES} bytes)")
                h.update(chunk)
                out.write(chunk)
    except Exception:
        if dest_path.exists():
            dest_path.unlink()
        raise
    got = h.hexdigest()
    if got != want:
        if dest_path.exists():
            dest_path.unlink()
        raise SafetyRefusal(f"SHA-256 mismatch for {url}: expected {want}, got {got}")
    return got


def make_plan(
    catalog: dict,
    pkg: dict,
    guard: NeverTouchGuard,
    selinux: bool = False,
    url: str | None = None,
    artifact: Path | None = None,
    expected_sha256: str | None = None,
) -> dict:
    base_dir = resolve_base_dir(catalog, selinux, guard)
    receipt_path = guard.assert_allowed(posixpath.join(base_dir, "receipts", f"{pkg['id']}.json"))
    plan = {
        "id": pkg["id"],
        "name": pkg["name"],
        "kind": pkg["kind"],
        "evidence": pkg["evidence"],
        "arch": pkg["arch"],
        "version": pkg["version"],
        "base_dir": base_dir,
        "receipt_path": receipt_path,
        "never_touch_checked": True,
        "teardown": pkg["teardown"],
    }

    if pkg["kind"] == "tile":
        appinfo = guard.assert_allowed(catalog["appinfo_path"])
        backup = guard.assert_allowed(appinfo + ".alvidaa-homebrew.pristine.bak")
        tile_url = url or pkg["default_url"]
        if not URL_RE.match(tile_url):
            raise ValueError(f"Invalid tile URL: {tile_url!r}")
        icon_url = derive_icon_url(pkg, tile_url)
        plan.update(
            {
                "appinfo_path": appinfo,
                "backup_path": backup,
                "tile_url": tile_url,
                "icon_url": icon_url,
            }
        )
    elif pkg["kind"] == "native-app":
        apps_dir = resolve_apps_dir(catalog, guard)
        app_data_root = resolve_app_data_dir(catalog, guard)
        app_id = pkg.get("app_id", pkg["id"])
        install_dir = guard.assert_allowed(posixpath.join(apps_dir, app_id))
        app_data_dir = guard.assert_allowed(posixpath.join(app_data_root, app_id))
        teardown_script = guard.assert_allowed(posixpath.join(base_dir, "teardown", f"{pkg['id']}.sh"))
        eff_sha = expected_sha256.lower() if expected_sha256 else (
            pkg["sha256"].lower() if isinstance(pkg.get("sha256"), str) else None
        )
        plan.update(
            {
                "app_id": app_id,
                "apps_dir": apps_dir,
                "install_dir": install_dir,
                "app_data_dir": app_data_dir,
                "teardown_script": teardown_script,
                "release_url": pkg.get("release_url"),
                "artifact": str(artifact) if artifact else None,
                "expected_sha256": eff_sha,
            }
        )
    elif pkg["kind"] == "launcher":
        launchers_dir = resolve_launchers_dir(catalog, guard)
        launcher_id = pkg.get("launcher_id", pkg["id"])
        install_dir = guard.assert_allowed(posixpath.join(launchers_dir, launcher_id))
        teardown_script = guard.assert_allowed(posixpath.join(base_dir, "teardown", f"{pkg['id']}.sh"))
        eff_sha = expected_sha256.lower() if expected_sha256 else (
            pkg["sha256"].lower() if isinstance(pkg.get("sha256"), str) else None
        )
        plan.update(
            {
                "launcher_id": launcher_id,
                "launchers_dir": launchers_dir,
                "install_dir": install_dir,
                "renderer": pkg["renderer"],
                "teardown_script": teardown_script,
                "artifact": str(artifact) if artifact else None,
                "expected_sha256": eff_sha,
            }
        )
    else:
        install_dir = guard.assert_allowed(posixpath.join(base_dir, pkg["id"]))
        binary_dst = guard.assert_allowed(posixpath.join(install_dir, pkg["binary_name"]))
        teardown_script = guard.assert_allowed(posixpath.join(install_dir, "teardown.sh"))
        plan.update(
            {
                "install_dir": install_dir,
                "binary_path": binary_dst,
                "teardown_script": teardown_script,
                "artifact": str(artifact) if artifact else None,
                "expected_sha256": expected_sha256.lower() if expected_sha256 else None,
            }
        )
    return plan


def install_package(
    target,
    catalog: dict,
    pkg: dict,
    guard: NeverTouchGuard,
    selinux: bool = False,
    url: str | None = None,
    artifact: Path | None = None,
    expected_sha256: str | None = None,
    allow_any_arch: bool = False,
    ui_uid: int = 311,
) -> dict:
    plan = make_plan(
        catalog,
        pkg,
        guard,
        selinux=selinux,
        url=url,
        artifact=artifact,
        expected_sha256=expected_sha256,
    )

    now = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    # A Lane 4 install locks the shared base folder; these are created (and the lock restored) up front.
    shared = [plan["base_dir"]]
    if pkg["kind"] == "native-app":
        shared += [plan["apps_dir"], posixpath.dirname(plan["app_data_dir"])]
    elif pkg["kind"] == "launcher":
        shared += [plan["launchers_dir"]]
    target.ensure_shared_dirs(shared)

    if pkg["kind"] == "tile":
        appinfo_path = plan["appinfo_path"]
        backup_path = plan["backup_path"]
        if target.exists(appinfo_path):
            original_raw = target.read_text(appinfo_path)
            registry = json.loads(original_raw)
        else:
            original_raw = json.dumps({"AppInfo": []})
            registry = {"AppInfo": []}

        if not isinstance(registry, dict) or not isinstance(registry.get("AppInfo"), list):
            raise RuntimeError(f"{appinfo_path} does not contain an AppInfo array")

        # Once-only pristine backup — never overwritten.
        if not target.exists(backup_path):
            target.write_text(backup_path, original_raw, mode=0o600)

        entry = build_tile_entry(pkg, plan["tile_url"], plan["icon_url"])
        kept = [a for a in registry["AppInfo"] if not (isinstance(a, dict) and a.get("Id") == pkg["id"])]
        updated = dict(registry)
        updated["AppInfo"] = kept + [entry]
        target.write_text(appinfo_path, json.dumps(updated, indent=2) + "\n", mode=0o644)

        # Verify readback preserves every other entry.
        readback = json.loads(target.read_text(appinfo_path))
        matched = [a for a in readback.get("AppInfo", []) if isinstance(a, dict) and a.get("Id") == pkg["id"]]
        others = [a for a in readback.get("AppInfo", []) if not (isinstance(a, dict) and a.get("Id") == pkg["id"])]
        if len(matched) != 1 or others != kept:
            target.write_text(appinfo_path, original_raw, mode=0o644)
            raise RuntimeError("Appinfo.json readback mismatch; restored previous contents")

        receipt = {
            "schema": 1,
            "id": pkg["id"],
            "name": pkg["name"],
            "kind": "tile",
            "version": pkg["version"],
            "installed_at": now,
            "appinfo_path": appinfo_path,
            "backup_path": backup_path,
            "tile_url": plan["tile_url"],
            "icon_url": plan["icon_url"],
        }
        target.write_text(plan["receipt_path"], json.dumps(receipt, indent=2) + "\n", mode=0o644)
        return {"ok": True, "installed": pkg["id"], "receipt": receipt}

    if pkg["kind"] == "native-app":
        eff_sha = plan.get("expected_sha256")
        archive_sha256: str | None = None
        with tempfile.TemporaryDirectory(prefix="alvidaa-hb-native-") as td:
            td_path = Path(td)
            extract_dir = td_path / "pkg"
            icon_work = td_path / "icon"

            if artifact is not None:
                if artifact.is_dir():
                    pkg_dir = artifact
                elif artifact.is_file():
                    if not eff_sha or not SHA256_RE.match(eff_sha):
                        raise ValueError(
                            f"Package {pkg['id']!r} requires --sha256 <64-hex-digest> to pin the archive before install"
                        )
                    actual = sha256_file(artifact)
                    if actual != eff_sha:
                        raise SafetyRefusal(
                            f"SHA-256 mismatch for {artifact}: expected {eff_sha}, got {actual}"
                        )
                    archive_sha256 = actual
                    pkg_dir = native_app_pkg.extract_native_app_package(artifact, extract_dir)
                else:
                    raise ValueError(f"Native app artifact not found: {artifact}")
            elif pkg.get("release_url"):
                if not eff_sha or not SHA256_RE.match(eff_sha):
                    raise ValueError(f"Package {pkg['id']!r} release_url requires a pinned 64-hex sha256")
                dl_path = td_path / "package.tar.gz"
                archive_sha256 = _download_verified_artifact(pkg["release_url"], eff_sha, dl_path)
                pkg_dir = native_app_pkg.extract_native_app_package(dl_path, extract_dir)
            else:
                raise ValueError(
                    f"Package {pkg['id']!r} (native-app) requires --artifact <dir-or-tar.gz> "
                    f"(or a catalog release_url)"
                )

            summary, files = native_app_pkg.validate_native_app_dir(
                pkg_dir,
                allow_any_arch=allow_any_arch,
                work_dir=icon_work,
            )
            if summary["id"] != plan["app_id"]:
                raise ValueError(
                    f"Package app.json id {summary['id']!r} does not match catalog app_id {plan['app_id']!r}"
                )

            target.write_app_tree(plan["install_dir"], files)
            exec_tv_path = guard.assert_allowed(posixpath.join(plan["install_dir"], summary["exec"]))
            remote_exec_sha = target.sha256(exec_tv_path)
            if remote_exec_sha != summary["execSha256"]:
                target.remove_tree(plan["install_dir"])
                raise RuntimeError(
                    f"Post-copy executable SHA-256 mismatch on target: "
                    f"expected {summary['execSha256']}, got {remote_exec_sha}"
                )

            data_owner = "0:0" if summary["runAs"] == "root" else f"{ui_uid}:{ui_uid}"
            target.ensure_dir(plan["app_data_dir"], mode=0o700, owner=data_owner)

        teardown_body = render_teardown_script(pkg, plan["install_dir"], plan["receipt_path"])
        target.write_text(plan["teardown_script"], teardown_body, mode=0o755)

        receipt = {
            "schema": 1,
            "id": pkg["id"],
            "app_id": summary["id"],
            "tile_id": summary["tileId"],
            "name": summary["name"],
            "kind": "native-app",
            "arch": pkg["arch"],
            "version": pkg["version"],
            "installed_at": now,
            "install_dir": plan["install_dir"],
            "app_data_dir": plan["app_data_dir"],
            "exec_path": exec_tv_path,
            "exec_sha256": summary["execSha256"],
            "archive_sha256": archive_sha256,
            "run_as": summary["runAs"],
            "icon_staged": summary["iconStaged"],
            "file_count": summary["fileCount"],
            "total_bytes": summary["totalBytes"],
            "teardown_script": plan["teardown_script"],
        }
        target.write_text(plan["receipt_path"], json.dumps(receipt, indent=2) + "\n", mode=0o644)
        return {"ok": True, "installed": pkg["id"], "receipt": receipt}

    if pkg["kind"] == "launcher":
        if artifact is None or not artifact.is_dir():
            raise ValueError(
                f"Package {pkg['id']!r} (launcher) requires --artifact <launcher-package-dir>"
            )
        summary, files = native_app_pkg.validate_launcher_dir(
            artifact,
            allow_any_arch=allow_any_arch,
        )
        if summary["id"] != plan["launcher_id"]:
            raise ValueError(
                f"Package launcher.json id {summary['id']!r} does not match catalog launcher_id {plan['launcher_id']!r}"
            )
        target.write_app_tree(plan["install_dir"], files)
        exec_tv_path = guard.assert_allowed(posixpath.join(plan["install_dir"], summary["exec"]))
        remote_exec_sha = target.sha256(exec_tv_path)
        if remote_exec_sha != summary["execSha256"]:
            target.remove_tree(plan["install_dir"])
            raise RuntimeError(
                f"Post-copy launcher executable SHA-256 mismatch: expected {summary['execSha256']}, got {remote_exec_sha}"
            )
        teardown_body = render_teardown_script(pkg, plan["install_dir"], plan["receipt_path"])
        target.write_text(plan["teardown_script"], teardown_body, mode=0o755)
        receipt = {
            "schema": 1,
            "id": pkg["id"],
            "launcher_id": summary["id"],
            "name": summary["name"],
            "kind": "launcher",
            "renderer": summary["renderer"],
            "min_protocol": summary["minProtocol"],
            "arch": pkg["arch"],
            "version": pkg["version"],
            "installed_at": now,
            "install_dir": plan["install_dir"],
            "exec_path": exec_tv_path,
            "exec_sha256": summary["execSha256"],
            "file_count": summary["fileCount"],
            "total_bytes": summary["totalBytes"],
            "teardown_script": plan["teardown_script"],
        }
        target.write_text(plan["receipt_path"], json.dumps(receipt, indent=2) + "\n", mode=0o644)
        return {"ok": True, "installed": pkg["id"], "receipt": receipt}

    # Binary / daemon install requires explicit local artifact + SHA-256 verification.
    if artifact is None or not artifact.is_file():
        raise ValueError(
            f"Package {pkg['id']!r} ({pkg['kind']}) requires --artifact <path-to-built-binary>"
        )
    if not expected_sha256 or not SHA256_RE.match(expected_sha256.lower()):
        raise ValueError(
            f"Package {pkg['id']!r} requires --sha256 <64-hex-digest> to pin the artifact before upload"
        )
    actual_sha256 = sha256_file(artifact)
    if actual_sha256 != expected_sha256.lower():
        raise SafetyRefusal(
            f"SHA-256 mismatch for {artifact}: expected {expected_sha256.lower()}, got {actual_sha256}"
        )

    target.copy_file(artifact, plan["binary_path"], mode=0o755)
    remote_sha = target.sha256(plan["binary_path"])
    if remote_sha != actual_sha256:
        target.remove_tree(plan["install_dir"])
        raise RuntimeError(
            f"Post-copy SHA-256 mismatch on target: expected {actual_sha256}, got {remote_sha}"
        )

    teardown_body = render_teardown_script(pkg, plan["install_dir"], plan["receipt_path"])
    target.write_text(plan["teardown_script"], teardown_body, mode=0o755)

    receipt = {
        "schema": 1,
        "id": pkg["id"],
        "name": pkg["name"],
        "kind": pkg["kind"],
        "arch": pkg["arch"],
        "version": pkg["version"],
        "installed_at": now,
        "install_dir": plan["install_dir"],
        "binary_path": plan["binary_path"],
        "sha256": actual_sha256,
        "teardown_script": plan["teardown_script"],
    }
    target.write_text(plan["receipt_path"], json.dumps(receipt, indent=2) + "\n", mode=0o644)
    return {"ok": True, "installed": pkg["id"], "receipt": receipt}


def uninstall_package(
    target,
    catalog: dict,
    pkg_id: str,
    guard: NeverTouchGuard,
    selinux: bool = False,
    purge_data: bool = False,
) -> dict:
    base_dir = resolve_base_dir(catalog, selinux, guard)
    receipt_path = guard.assert_allowed(posixpath.join(base_dir, "receipts", f"{pkg_id}.json"))
    if not target.exists(receipt_path):
        return {"ok": False, "error": f"{pkg_id!r} is not installed (no receipt at {receipt_path})"}

    receipt = json.loads(target.read_text(receipt_path))
    data_purged = False
    if receipt.get("kind") == "tile":
        appinfo_path = guard.assert_allowed(receipt["appinfo_path"])
        if target.exists(appinfo_path):
            original_raw = target.read_text(appinfo_path)
            registry = json.loads(original_raw)
            kept = [a for a in registry.get("AppInfo", []) if not (isinstance(a, dict) and a.get("Id") == pkg_id)]
            updated = dict(registry)
            updated["AppInfo"] = kept
            target.write_text(appinfo_path, json.dumps(updated, indent=2) + "\n", mode=0o644)
            readback = json.loads(target.read_text(appinfo_path))
            still_there = [a for a in readback.get("AppInfo", []) if isinstance(a, dict) and a.get("Id") == pkg_id]
            if still_there:
                raise RuntimeError(f"Tile {pkg_id!r} still present after uninstall")
    elif receipt.get("kind") == "native-app":
        install_dir = guard.assert_allowed(receipt["install_dir"])
        if target.exists(install_dir):
            if not target.is_native_app_dir(install_dir):
                raise SafetyRefusal(
                    f"{install_dir} is not a native app directory (no app.json, or a link); nothing removed"
                )
            target.remove_tree(install_dir)
        teardown_script = receipt.get("teardown_script")
        if teardown_script:
            target.remove_file(guard.assert_allowed(teardown_script))
        app_data_dir = receipt.get("app_data_dir")
        if purge_data and app_data_dir:
            target.remove_tree(guard.assert_allowed(app_data_dir))
            data_purged = True
    elif receipt.get("kind") == "launcher":
        install_dir = guard.assert_allowed(receipt["install_dir"])
        if target.exists(install_dir):
            if not target.is_launcher_dir(install_dir):
                raise SafetyRefusal(
                    f"{install_dir} is not a launcher directory (no launcher.json, or a link); nothing removed"
                )
            target.remove_tree(install_dir)
        teardown_script = receipt.get("teardown_script")
        if teardown_script:
            target.remove_file(guard.assert_allowed(teardown_script))
    else:
        install_dir = guard.assert_allowed(receipt["install_dir"])
        target.remove_tree(install_dir)

    target.remove_file(receipt_path)
    out = {"ok": True, "uninstalled": pkg_id}
    if receipt.get("kind") == "native-app":
        out["data_purged"] = data_purged
    return out


def check_status(target, catalog: dict, guard: NeverTouchGuard, selinux: bool = False) -> dict:
    base_dir = resolve_base_dir(catalog, selinux, guard)
    receipts_dir = guard.assert_allowed(posixpath.join(base_dir, "receipts"))
    installed = []

    appinfo_entries = None
    appinfo_path = guard.assert_allowed(catalog["appinfo_path"])
    if target.exists(appinfo_path):
        try:
            data = json.loads(target.read_text(appinfo_path))
            appinfo_entries = {
                a.get("Id"): a for a in data.get("AppInfo", []) if isinstance(a, dict) and a.get("Id")
            }
        except (ValueError, OSError):
            appinfo_entries = None

    for name in target.list_dir(receipts_dir):
        if not name.endswith(".json"):
            continue
        rpath = posixpath.join(receipts_dir, name)
        receipt = json.loads(target.read_text(rpath))
        drift = []
        if receipt.get("kind") == "tile":
            entry = (appinfo_entries or {}).get(receipt["id"])
            if entry is None:
                drift.append("missing from Appinfo.json")
            elif entry.get("URL") != receipt.get("tile_url"):
                drift.append("tile URL changed in Appinfo.json")
        elif receipt.get("kind") == "native-app":
            install_dir = receipt.get("install_dir", "")
            manifest_path = posixpath.join(install_dir, "app.json") if install_dir else ""
            if not manifest_path or not target.exists(manifest_path):
                drift.append("app.json missing")
            else:
                try:
                    native_app_pkg.parse_app_manifest_bytes(
                        target.read_bytes(manifest_path),
                        expected_id=receipt.get("app_id"),
                    )
                except (ValueError, OSError):
                    drift.append("app.json invalid")
            epath = receipt.get("exec_path", "")
            if not epath or not target.exists(epath):
                drift.append("executable missing")
            elif target.sha256(epath) != receipt.get("exec_sha256"):
                drift.append("executable sha256 mismatch")
        elif receipt.get("kind") == "launcher":
            install_dir = receipt.get("install_dir", "")
            manifest_path = posixpath.join(install_dir, "launcher.json") if install_dir else ""
            if not manifest_path or not target.exists(manifest_path):
                drift.append("launcher.json missing")
            else:
                try:
                    native_app_pkg.parse_launcher_manifest_bytes(
                        target.read_bytes(manifest_path),
                        expected_id=receipt.get("launcher_id"),
                    )
                except (ValueError, OSError):
                    drift.append("launcher.json invalid")
            epath = receipt.get("exec_path", "")
            if not epath or not target.exists(epath):
                drift.append("executable missing")
            elif target.sha256(epath) != receipt.get("exec_sha256"):
                drift.append("executable sha256 mismatch")
        else:
            bpath = receipt.get("binary_path", "")
            if not bpath or not target.exists(bpath):
                drift.append("binary missing")
            elif target.sha256(bpath) != receipt.get("sha256"):
                drift.append("binary sha256 mismatch")
        installed.append(
            {
                "id": receipt["id"],
                "name": receipt.get("name", receipt["id"]),
                "kind": receipt.get("kind"),
                "version": receipt.get("version"),
                "installed_at": receipt.get("installed_at"),
                "intact": len(drift) == 0,
                "drift": drift,
            }
        )

    return {
        "ok": True,
        "base_dir": base_dir,
        "installed": installed,
    }


def make_target(args, guard: NeverTouchGuard):
    if args.local_root:
        return LocalTarget(Path(args.local_root), guard)
    if not args.host or not args.key:
        raise ValueError("Provide either --local-root <dir> (offline) or --host <ip> --key <key> (TV SSH)")
    return SshTarget(args.host, args.port, Path(args.key), guard)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="VIDAA Homebrew Channel CLI")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_list = sub.add_parser("list", help="List packages in the Homebrew catalog")
    p_list.add_argument("--category", choices=sorted(VALID_CATEGORIES))
    p_list.add_argument("--kind", choices=sorted(VALID_KINDS))
    p_list.add_argument("--json", action="store_true")

    p_info = sub.add_parser("info", help="Show full details for one package")
    p_info.add_argument("id")
    p_info.add_argument("--json", action="store_true")

    sub.add_parser("validate", help="Validate catalog.json and never-touch.json compliance")

    p_plan = sub.add_parser("plan", help="Dry-run install plan (zero writes)")
    p_plan.add_argument("id")
    p_plan.add_argument("--url")
    p_plan.add_argument("--artifact")
    p_plan.add_argument("--sha256")
    p_plan.add_argument("--selinux", action="store_true", help="Compatibility flag (canonical base is already /APPS/alvidaa)")
    p_plan.add_argument("--json", action="store_true")

    p_inst = sub.add_parser("install", help="Install a Homebrew tile, native app, binary, or daemon")
    p_inst.add_argument("id")
    p_inst.add_argument("--url")
    p_inst.add_argument("--artifact")
    p_inst.add_argument("--sha256")
    p_inst.add_argument("--allow-any-arch", action="store_true", help="Allow non-ARM native-app ELFs (host tests)")
    p_inst.add_argument("--selinux", action="store_true", help="Compatibility flag (canonical base is already /APPS/alvidaa)")
    p_inst.add_argument("--execute", action="store_true", help="Actually write changes (default is dry-run)")
    p_inst.add_argument("--local-root", help="Stage into a local directory instead of SSH")
    p_inst.add_argument("--host", help="TV IP address for root SSH")
    p_inst.add_argument("--port", type=int, default=2222)
    p_inst.add_argument("--key", help="SSH private key path")

    p_stat = sub.add_parser("status", help="Inspect installed Homebrew packages and drift")
    p_stat.add_argument("--selinux", action="store_true", help="Compatibility flag (canonical base is already /APPS/alvidaa)")
    p_stat.add_argument("--local-root")
    p_stat.add_argument("--host")
    p_stat.add_argument("--port", type=int, default=2222)
    p_stat.add_argument("--key")
    p_stat.add_argument("--json", action="store_true")

    p_un = sub.add_parser("uninstall", help="Reversibly remove an installed Homebrew package")
    p_un.add_argument("id")
    p_un.add_argument("--selinux", action="store_true", help="Compatibility flag (canonical base is already /APPS/alvidaa)")
    p_un.add_argument("--purge-data", action="store_true", help="Also delete persistent app-data/<id> for native-app packages")
    p_un.add_argument("--execute", action="store_true")
    p_un.add_argument("--local-root")
    p_un.add_argument("--host")
    p_un.add_argument("--port", type=int, default=2222)
    p_un.add_argument("--key")

    args = parser.parse_args(argv)
    guard = NeverTouchGuard()
    catalog = load_catalog()

    if args.cmd == "validate":
        errors = validate_catalog(catalog, guard)
        if errors:
            for err in errors:
                print(f"FAIL {err}", file=sys.stderr)
            return 1
        print(f"OK — {len(catalog['packages'])} packages validated against schema and never-touch.json")
        return 0

    if args.cmd == "list":
        pkgs = catalog["packages"]
        if args.category:
            pkgs = [p for p in pkgs if p["category"] == args.category]
        if args.kind:
            pkgs = [p for p in pkgs if p["kind"] == args.kind]
        if args.json:
            print(json.dumps(pkgs, indent=2))
        else:
            for p in pkgs:
                print(f"{p['id']:20s}  {p['kind']:10s}  {p['category']:9s}  [{p['evidence']}]  {p['name']}")
        return 0

    if args.cmd == "info":
        pkg = find_package(catalog, args.id)
        if args.json:
            print(json.dumps(pkg, indent=2))
        else:
            print(f"{pkg['name']} ({pkg['id']} v{pkg['version']})")
            print(f"  kind: {pkg['kind']}  category: {pkg['category']}  arch: {pkg['arch']}  evidence: {pkg['evidence']}")
            if pkg.get("testedSocs"):
                print(f"  testedSocs: {', '.join(pkg['testedSocs'])}")
            print(f"  summary: {pkg['summary']}")
            print(f"  limitations: {pkg.get('limitations', 'none')}")
            print(f"  teardown: {pkg['teardown']}")
        return 0

    if args.cmd == "plan":
        pkg = find_package(catalog, args.id)
        plan = make_plan(
            catalog,
            pkg,
            guard,
            selinux=args.selinux,
            url=args.url,
            artifact=Path(args.artifact) if args.artifact else None,
            expected_sha256=args.sha256,
        )
        print(json.dumps(plan, indent=2))
        return 0

    if args.cmd == "install":
        pkg = find_package(catalog, args.id)
        artifact = Path(args.artifact) if args.artifact else None
        if not args.execute:
            plan = make_plan(
                catalog,
                pkg,
                guard,
                selinux=args.selinux,
                url=args.url,
                artifact=artifact,
                expected_sha256=args.sha256,
            )
            print(json.dumps({"dry_run": True, "plan": plan}, indent=2))
            return 0
        target = make_target(args, guard)
        res = install_package(
            target,
            catalog,
            pkg,
            guard,
            selinux=args.selinux,
            url=args.url,
            artifact=artifact,
            expected_sha256=args.sha256,
            allow_any_arch=args.allow_any_arch,
        )
        print(json.dumps(res, indent=2))
        return 0

    if args.cmd == "status":
        target = make_target(args, guard)
        res = check_status(target, catalog, guard, selinux=args.selinux)
        print(json.dumps(res, indent=2))
        return 0

    if args.cmd == "uninstall":
        if not args.execute:
            print(json.dumps({"dry_run": True, "action": "uninstall", "id": args.id, "purge_data": args.purge_data}, indent=2))
            return 0
        target = make_target(args, guard)
        res = uninstall_package(
            target,
            catalog,
            args.id,
            guard,
            selinux=args.selinux,
            purge_data=args.purge_data,
        )
        print(json.dumps(res, indent=2))
        return 0 if res.get("ok") else 1

    return 2


if __name__ == "__main__":
    raise SystemExit(main())
