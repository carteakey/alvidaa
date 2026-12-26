#!/usr/bin/env python3
"""Shared model-profile loader, schema validator, and never-touch.json guard for tools/tv-vm."""

from __future__ import annotations

import fnmatch
import json
import posixpath
import re
from pathlib import Path
from typing import Any

TV_VM_DIR = Path(__file__).resolve().parent
REPO_ROOT = TV_VM_DIR.parents[1]
PROFILES_DIR = TV_VM_DIR / "profiles"
NEVER_TOUCH_PATH = REPO_ROOT / "tools" / "launcher-host" / "never-touch.json"

REQUIRED_TOP_KEYS = (
    "schema",
    "id",
    "retailModel",
    "modelName",
    "brand",
    "region",
    "soc",
    "arch",
    "kernelClass",
    "osVersion",
    "firmware",
    "uiStack",
    "security",
    "transport",
    "abi",
    "busybox",
    "phoenix",
    "ssdp",
    "appService",
    "apm",
    "modelRpc",
)

RECOMMENDED_APPLETS = (
    "cmp",
    "nc",
    "id",
    "mktemp",
    "tar",
    "sha256sum",
    "awk",
    "sed",
    "grep",
    "base64",
)

# Read-only pull paths allowed from a rooted TV for Tier 1 snapshots even though
# never-touch.json guards write lanes against /usr/local. Writes are NEVER allowed.
READONLY_SNAPSHOT_ALLOWLIST = (
    "/lib",
    "/usr/lib",
    "/basic/lib",
    "/mslib",
    "/bin",
    "/sbin",
    "/etc",
    "/APPS/channelA/operation-ui",
    "/APPS/pkgs/tv.vidaa.app.operationui",
    "/APPS/pkgs/tv.vidaa.jsservice.*",
    "/usr/local/etc/apm",
)

# Paths that must NEVER be pulled even read-only (triggers, raw block devices,
# OTA staging, backups, private keys/tokens).
HARD_DENY_PULL_PREFIXES = (
    "/OAD",
    "/var/local/oem",
    "/var/local/root-only",
    "/var/local/roothome",
)
HARD_DENY_PULL_EXACT = (
    "/var/tvservice/reset_working",
    "/APPS/pkgs/NewUpdatedIPK.txt",
    "/var/local/alvidaa/config.json.bak-nativetest",
    "/var/local/alvidaa/config.json.bak-native-home",
)


def list_profile_ids() -> list[str]:
    if not PROFILES_DIR.is_dir():
        return []
    return sorted(p.stem for p in PROFILES_DIR.glob("*.json"))


def resolve_profile_path(name_or_path: str | Path) -> Path:
    candidate = Path(name_or_path)
    if candidate.is_file():
        return candidate
    by_name = PROFILES_DIR / f"{name_or_path}.json"
    if by_name.is_file():
        return by_name
    # Case-insensitive fallback
    lower = str(name_or_path).lower()
    for p in PROFILES_DIR.glob("*.json"):
        if p.stem.lower() == lower or p.name.lower() == lower:
            return p
    avail = ", ".join(list_profile_ids())
    raise FileNotFoundError(f"Unknown TV profile {name_or_path!r}; available: {avail}")


def validate_profile(profile: dict[str, Any]) -> list[str]:
    errors: list[str] = []
    if not isinstance(profile, dict):
        return ["profile must be a JSON object"]
    if profile.get("schema") != 1:
        errors.append(f"schema must be 1, got {profile.get('schema')!r}")
    for key in REQUIRED_TOP_KEYS:
        if key not in profile:
            errors.append(f"missing required key: {key}")

    ui = profile.get("uiStack")
    if isinstance(ui, dict):
        for k in ("procName", "ipcQueue", "modelRpc", "restoreStrategy", "launcherBundlePath", "hotkeyConfigPath"):
            if not isinstance(ui.get(k), str) or not ui[k]:
                errors.append(f"uiStack.{k} must be a non-empty string")
        if ui.get("restoreStrategy") not in ("in-place", "reboot"):
            errors.append(f"uiStack.restoreStrategy invalid: {ui.get('restoreStrategy')!r}")
    else:
        errors.append("uiStack must be an object")

    sec = profile.get("security")
    if isinstance(sec, dict):
        if sec.get("selinuxMode") not in ("permissive", "enforcing", "disabled"):
            errors.append(f"security.selinuxMode invalid: {sec.get('selinuxMode')!r}")
    else:
        errors.append("security must be an object")

    tr = profile.get("transport")
    if isinstance(tr, dict):
        if tr.get("type") not in ("ssh", "su"):
            errors.append(f"transport.type invalid: {tr.get('type')!r}")
    else:
        errors.append("transport must be an object")

    ph = profile.get("phoenix")
    if isinstance(ph, dict):
        if ph.get("fileWriteGate") not in ("open", "gated-503"):
            errors.append(f"phoenix.fileWriteGate invalid: {ph.get('fileWriteGate')!r}")
    else:
        errors.append("phoenix must be an object")

    bb = profile.get("busybox")
    if isinstance(bb, dict):
        if not isinstance(bb.get("applets"), list) or not bb["applets"]:
            errors.append("busybox.applets must be a non-empty list")
    else:
        errors.append("busybox must be an object")

    app_svc = profile.get("appService")
    if isinstance(app_svc, dict):
        for k in ("listMethod", "infoMethod", "removeMethod", "startMethod"):
            if not isinstance(app_svc.get(k), str) or not app_svc[k]:
                errors.append(f"appService.{k} must be a non-empty string")
        if not isinstance(app_svc.get("supportedMethods"), list):
            errors.append("appService.supportedMethods must be a list")
    else:
        errors.append("appService must be an object")

    apm = profile.get("apm")
    if isinstance(apm, dict):
        if not isinstance(apm.get("residentIdleStatus"), list):
            errors.append("apm.residentIdleStatus must be a list")
        init_st = apm.get("initialAppStatus")
        if not isinstance(init_st, dict) or not init_st.get("appId") or not init_st.get("status"):
            errors.append("apm.initialAppStatus must contain appId and status")
    else:
        errors.append("apm must be an object")

    if not isinstance(profile.get("modelRpc"), dict):
        errors.append("modelRpc must be an object")

    return errors


def load_profile(name_or_path: str | Path) -> dict[str, Any]:
    path = resolve_profile_path(name_or_path)
    data = json.loads(path.read_text(encoding="utf-8"))
    errors = validate_profile(data)
    if errors:
        raise ValueError(f"Invalid TV profile {path}: " + "; ".join(errors))
    return data


def normalize_tv_path(raw: str) -> str:
    p = str(raw)
    if not p:
        return p
    if p.startswith("/"):
        p = re.sub(r"^/{2,}", "/", p)
    return posixpath.normpath(p)


def load_never_touch_rules(path: Path = NEVER_TOUCH_PATH) -> list[dict[str, Any]]:
    doc = json.loads(path.read_text(encoding="utf-8"))
    rules = doc.get("rules")
    if not isinstance(rules, list) or not rules:
        raise ValueError(f"Invalid never-touch.json at {path}")
    return rules


def check_never_touch(tv_path: str, rules: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    """Mirror tools/launcher-host/never-touch.cjs check() semantics exactly."""
    if rules is None:
        rules = load_never_touch_rules()
    norm = normalize_tv_path(tv_path)
    for rule in rules:
        rtype = rule.get("type")
        match = rule.get("match", "")
        hit = False
        if rtype == "exact":
            hit = norm == match
        elif rtype == "prefix":
            base = match.rstrip("/")
            hit = norm == base or norm.startswith(base + "/")
        elif rtype == "glob":
            pattern = "^" + "[^/]*".join(re.escape(part) for part in match.split("*")) + "$"
            hit = re.match(pattern, norm) is not None
        if hit:
            return {"ok": False, "rule": rule, "path": norm}
    return {"ok": True, "rule": None, "path": norm}


def check_readonly_pull_path(tv_path: str, rules: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    """Validate a path for read-only snapshot pulling.

    Unconditionally refuses:
    - Relative paths or path traversal escaping root
    - Triggers, /OAD, /var/local/oem, backup files, private keys, and /dev/mmcblk*
    - Any never-touch.json rule UNLESS the path is explicitly in READONLY_SNAPSHOT_ALLOWLIST
      (e.g. /usr/local/etc/apm, which is a read-only config snapshot; writes remain forbidden).
    """
    if rules is None:
        rules = load_never_touch_rules()
    if not tv_path or not tv_path.startswith("/"):
        return {
            "ok": False,
            "path": tv_path,
            "reason": "TV pull path must be absolute",
        }
    norm = normalize_tv_path(tv_path)
    if norm in HARD_DENY_PULL_EXACT:
        return {"ok": False, "path": norm, "reason": f"hard-denied trigger/backup path: {norm}"}
    for prefix in HARD_DENY_PULL_PREFIXES:
        if norm == prefix or norm.startswith(prefix + "/"):
            return {"ok": False, "path": norm, "reason": f"hard-denied sensitive/staging prefix: {prefix}"}
    if fnmatch.fnmatch(norm, "/dev/mmcblk*"):
        return {"ok": False, "path": norm, "reason": "raw eMMC block device access is forbidden"}

    nt = check_never_touch(norm, rules)
    if not nt["ok"]:
        # Only allow read-only pull of explicitly allowlisted config/library paths
        # (such as /usr/local/etc/apm). Never allow writes or other guarded trees.
        for allowed in READONLY_SNAPSHOT_ALLOWLIST:
            if "*" in allowed:
                if fnmatch.fnmatch(norm, allowed):
                    return {"ok": True, "path": norm, "note": "read-only allowlisted snapshot path"}
            elif norm == allowed or norm.startswith(allowed + "/"):
                return {"ok": True, "path": norm, "note": "read-only allowlisted snapshot path"}
        return {
            "ok": False,
            "path": norm,
            "rule": nt["rule"]["id"],
            "reason": f"refused by never-touch.json [{nt['rule']['id']}]: {nt['rule']['reason']}",
        }
    return {"ok": True, "path": norm}


def missing_recommended_applets(applets: list[str]) -> list[str]:
    present = set(applets)
    return [a for a in RECOMMENDED_APPLETS if a not in present]
