#!/usr/bin/env python3
"""Generate a clean, zero-vendor-binary synthetic VIDAA TV rootfs fixture.

Allows running Tier 1-3 Virtual TV Lab workflows and CI regression tests without
pulling any proprietary binaries from a physical TV.
"""

from __future__ import annotations

import argparse
import datetime as _dt
import json
import os
import shutil
import stat
import sys
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from tv_profiles import (  # noqa: E402
    REPO_ROOT,
    list_profile_ids,
    load_profile,
    missing_recommended_applets,
    validate_profile,
)


def _write_text(path: Path, text: str, mode: int = 0o644) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    os.chmod(path, mode)


def _build_mock_busybox_script(applets: list[str], model_id: str) -> str:
    sorted_applets = sorted(set(applets))
    applet_lines = "\n".join(sorted_applets)
    return f"""#!/usr/bin/env bash
# Clean synthetic busybox wrapper for Virtual TV Lab profile: {model_id}
# Enforces the profile's exact applet inventory so missing TV applets (e.g. cmp/nc/id)
# fail deterministically with exit 127 just like on the real TV.
set -uo pipefail

read -r -d '' APPLETS <<'__APPLETS__' || true
{applet_lines}
__APPLETS__

invoked="$(basename "$0")"
if [ "$invoked" = "busybox" ]; then
  if [ "$#" -eq 0 ]; then
    printf 'BusyBox synthetic ({model_id}) multi-call wrapper\\n'
    exit 0
  fi
  if [ "$1" = "--list" ]; then
    printf '%s\\n' "$APPLETS"
    exit 0
  fi
  applet="$1"
  shift
else
  applet="$invoked"
fi

if ! printf '%s\\n' "$APPLETS" | grep -qx "$applet"; then
  printf '%s: applet not found (synthetic {model_id})\\n' "$applet" >&2
  exit 127
fi

if [ "$applet" = "uname" ]; then
  case "${{1:-}}" in
    -m) printf '%s\\n' "${{TV_VM_ARCH:-armv7l}}" ; exit 0 ;;
    -r) printf '%s\\n' "${{TV_VM_KERNEL:-4.19.79}}" ; exit 0 ;;
  esac
fi

host_bin="$(PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin" command -v "$applet" 2>/dev/null || true)"
if [ -n "$host_bin" ] && [ "$host_bin" != "$0" ]; then
  exec "$host_bin" "$@"
fi
printf '%s: synthetic applet stub invoked\\n' "$applet"
exit 0
"""


def _build_apm_ini(profile: dict[str, Any]) -> str:
    sections = profile.get("apm", {}).get("iniSections") or []
    lines = [
        f"# Synthetic APM configuration for {profile['id']} ({profile['firmware']})",
        f"# Region: {profile['region']} | SoC: {profile['soc']}",
        "",
    ]
    for sec in sections:
        lines.append(f"[{sec['name']}]")
        for k, v in sec.items():
            if k == "name":
                continue
            val = "true" if v is True else ("false" if v is False else str(v))
            lines.append(f"{k} = {val}")
        lines.append("")
    return "\n".join(lines)


def generate_synthetic_rootfs(
    profile_name_or_path: str | Path,
    out_dir: str | Path,
    *,
    force: bool = False,
) -> dict[str, Any]:
    profile = load_profile(profile_name_or_path)
    out = Path(out_dir).resolve()
    if str(out) in ("/", "/tmp", "/home", str(REPO_ROOT)):
        raise ValueError(f"Refusing to write synthetic rootfs directly into {out}")

    if out.exists():
        if not force:
            raise FileExistsError(f"Destination already exists: {out} (pass --force to replace)")
        shutil.rmtree(out)

    # Standard VIDAA directory layout across MTK9602 / MTK9655 / 55M650ME
    dirs = [
        "bin",
        "sbin",
        "lib",
        "usr/bin",
        "usr/lib",
        "usr/local/bin",
        "usr/local/lib",
        "usr/local/etc/apm",
        "basic/lib",
        "mslib",
        "etc/rc.d",
        "var/local/etc",
        "var/local/alvidaa",
        "dev/shm",
        "opt/hisenseUI/bin",
        "opt/webengine/configs",
        "APPS/channelA/operation-ui/apps/launcher/js",
        "APPS/channelA/hisenseUI/static/js",
        "APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services",
        "APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js",
        "APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/app-service/js",
        "APPS/websdk",
        "APPS/hisenseUI_applications/UI/launcher",
        "APPS/hisenseUI_shared_data/appconfig",
        "APPS/phoenix_common/configs",
        "OAD",
        "tmp",
        "proc",
        "sys",
    ]
    for d in dirs:
        (out / d).mkdir(parents=True, exist_ok=True)

    # /etc/rc.d/rc.local and /var/local/otaTest.sh (matching real TVs)
    if profile["transport"].get("hasRcLocalHook", True):
        _write_text(
            out / "etc/rc.d/rc.local",
            "#!/bin/sh\n"
            "# Synthetic VIDAA rc.local boot hook chain\n"
            "if [ -x /var/local/otaTest.sh ]; then\n"
            "  /bin/sh /var/local/otaTest.sh &\n"
            "fi\n"
            "exit 0\n",
            0o755,
        )
        _write_text(
            out / "var/local/otaTest.sh",
            "#!/bin/sh\n"
            "# Synthetic boot hook placeholder\n"
            "echo \"synthetic-hook: alive\" >/dev/null\n",
            0o755,
        )
    else:
        _write_text(
            out / "etc/rc.d/rc.local",
            "#!/bin/sh\n# No otaTest.sh hook on this firmware family\nexit 0\n",
            0o755,
        )

    # /var/local/etc/resolv.conf with profile-accurate mode (e.g. 0640 on 55M650ME)
    resolv_mode = int(profile["security"].get("resolvConfMode", "0644"), 8)
    _write_text(
        out / "var/local/etc/resolv.conf",
        "# Synthetic TV DHCP resolver config\nnameserver 192.168.0.1\n",
        resolv_mode,
    )

    # /etc/os-release and /etc/model.json
    _write_text(
        out / "etc/os-release",
        f'NAME="VIDAA Synthetic"\n'
        f'ID=vidaa-synthetic\n'
        f'VERSION_ID="{profile["firmware"]}"\n'
        f'ALVIDAA_MODEL="{profile["id"]}"\n'
        f'ALVIDAA_SOC="{profile["soc"]}"\n',
        0o644,
    )

    # Synthetic operation-ui launcher bundle at the profile's canonical path
    launcher_rel = profile["uiStack"]["launcherBundlePath"].lstrip("/")
    _write_text(
        out / launcher_rel,
        f"// Synthetic operation-ui launcher bundle ({profile['id']} / {profile['firmware']})\n"
        f"window.__ALVIDAA_SYNTHETIC_LAUNCHER__ = {{\n"
        f"  model: {json.dumps(profile['id'])},\n"
        f"  firmware: {json.dumps(profile['firmware'])},\n"
        f"  listMethod: {json.dumps(profile['appService']['listMethod'])},\n"
        f"  startMethod: {json.dumps(profile['appService']['startMethod'])}\n"
        f"}};\n",
        0o644,
    )

    # Also create symlink /APPS/pkgs/tv.vidaa.app.operationui/current -> ./CHA
    current_link = out / "APPS/pkgs/tv.vidaa.app.operationui/current"
    if not current_link.exists() and not current_link.is_symlink():
        current_link.symlink_to("./CHA")

    # Synthetic jsservice serviceList.json
    _write_text(
        out / "APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/serviceList.json",
        json.dumps(
            {
                "services": [
                    {"name": "fetcher", "autoStart": True},
                    {"name": "system", "autoStart": True},
                ]
            },
            indent=2,
        )
        + "\n",
        0o644,
    )

    # Synthetic WebSDK Appinfo.json & catalog
    _write_text(
        out / "APPS/websdk/Appinfo.json",
        json.dumps(
            {
                "AppInfo": [
                    {
                        "Id": app["appId"],
                        "AppName": app["name"],
                        "Title": app["name"],
                        "URL": app["url"],
                        "StartCommand": app["url"],
                        "Type": app["type"],
                    }
                    for app in profile["appService"].get("apps", [])
                ]
            },
            indent=2,
        )
        + "\n",
        0o644,
    )
    _write_text(
        out / "APPS/hisenseUI_applications/UI/launcher/AllAppsData",
        json.dumps({"apps": profile["appService"].get("apps", [])}, indent=2) + "\n",
        0o644,
    )
    _write_text(
        out / "APPS/hisenseUI_shared_data/appconfig/appconfig_index.json",
        json.dumps({"schema": 1, "apps": []}, indent=2) + "\n",
        0o644,
    )
    _write_text(
        out / "APPS/pkgs/appinfo.json",
        json.dumps({"packages": []}, indent=2) + "\n",
        0o644,
    )

    # APM ini
    hotkey_rel = profile["uiStack"]["hotkeyConfigPath"].lstrip("/")
    _write_text(out / hotkey_rel, _build_apm_ini(profile), 0o644)

    # Stock UI shell stub (clean text script, zero binaries)
    proc_name = profile["uiStack"]["procName"]
    _write_text(
        out / f"opt/hisenseUI/bin/{proc_name}",
        f"#!/bin/sh\n# Synthetic {proc_name} stub (not a vendor binary)\nexit 0\n",
        0o755,
    )
    _write_text(
        out / "opt/hisenseUI/startgui.sh",
        f"#!/bin/sh\n# Synthetic startgui.sh for {profile['id']}\nexec /opt/hisenseUI/bin/{proc_name} \"$@\"\n",
        0o755,
    )
    _write_text(
        out / "usr/local/bin/secure_exec",
        "#!/bin/sh\n# Synthetic secure_exec stub\nexec \"$@\"\n",
        0o755,
    )

    # Synthetic ABI metadata (text markers used by run-rootfs.sh doctor)
    _write_text(
        out / "lib/libstdc++.abi.txt",
        f"{profile['abi']['libstdcxxCeiling']}\n{profile['abi']['glibcCeiling']}\n",
        0o644,
    )

    # Mock busybox enforcing exact applet list
    applets = sorted(set(profile["busybox"]["applets"]))
    bb_rel = profile["busybox"].get("path", "/bin/busybox").lstrip("/")
    bb_path = out / bb_rel
    _write_text(bb_path, _build_mock_busybox_script(applets, profile["id"]), 0o755)
    # Also symlink /bin/busybox if busybox lives in /usr/local/bin/busybox
    if bb_rel != "bin/busybox":
        (out / "bin/busybox").symlink_to("/" + bb_rel)

    # Create applet symlinks in /bin for available applets ONLY
    for applet in applets:
        link = out / "bin" / applet
        if not link.exists() and not link.is_symlink():
            link.symlink_to("busybox")

    missing = missing_recommended_applets(applets)
    manifest: dict[str, Any] = {
        "schema": 1,
        "source": "synthetic",
        "generatedAt": _dt.datetime.now(_dt.timezone.utc).isoformat().replace("+00:00", "Z"),
        "model": profile["id"],
        "modelName": profile["modelName"],
        "firmware": profile["firmware"],
        "soc": profile["soc"],
        "arch": profile["arch"],
        "kernelVersion": profile["kernelVersion"],
        "kernelClass": profile["kernelClass"],
        "osVersion": profile["osVersion"],
        "brand": profile["brand"],
        "region": profile["region"],
        "uiStack": profile["uiStack"],
        "selinuxMode": profile["security"]["selinuxMode"],
        "resolvConfMode": profile["security"].get("resolvConfMode", "0644"),
        "transport": profile["transport"]["type"],
        "libstdcxxAbiCeiling": profile["abi"]["libstdcxxCeiling"],
        "glibcCeiling": profile["abi"]["glibcCeiling"],
        "busyboxPath": profile["busybox"].get("path", "/bin/busybox"),
        "busyboxApplets": applets,
        "missingRecommendedApplets": missing,
        "quirks": profile.get("quirks", []),
        "readOnly": True,
    }
    _write_text(out / "manifest.json", json.dumps(manifest, indent=2) + "\n", 0o644)
    return manifest


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Generate a clean zero-vendor-binary synthetic VIDAA TV rootfs fixture."
    )
    parser.add_argument(
        "--profile",
        default="50A51HUV",
        help=f"Model profile id or JSON path (built-in: {', '.join(list_profile_ids())})",
    )
    parser.add_argument(
        "--out",
        default=None,
        help="Destination directory (default: firmware/tv-rootfs/synthetic-<model>)",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="Overwrite destination directory if it already exists",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Print the generated manifest JSON to stdout",
    )
    args = parser.parse_args(argv)

    profile = load_profile(args.profile)
    dest = Path(args.out) if args.out else (REPO_ROOT / "firmware" / "tv-rootfs" / f"synthetic-{profile['id']}")
    manifest = generate_synthetic_rootfs(args.profile, dest, force=args.force)

    if args.json:
        print(json.dumps(manifest, indent=2))
    else:
        print(f"Generated synthetic rootfs for {manifest['model']} ({manifest['firmware']}) at {dest}")
        print(f"  SoC/Arch:  {manifest['soc']} / {manifest['arch']} (SELinux: {manifest['selinuxMode']})")
        print(f"  ABI:       {manifest['libstdcxxAbiCeiling']} / {manifest['glibcCeiling']}")
        print(f"  BusyBox:   {len(manifest['busyboxApplets'])} applets (missing recommended: {', '.join(manifest['missingRecommendedApplets']) or 'none'})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
