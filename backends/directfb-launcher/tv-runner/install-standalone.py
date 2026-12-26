#!/usr/bin/env python3
"""Safe, reversible boot-time installer/uninstaller for the standalone DirectFB launcher.

Strictly enforces tools/launcher-host/never-touch.json on every target TV path.
Supports offline staging and integration testing via --local-root <dir> (zero SSH)
and dry-run planning by default; live TV changes require --host ... --execute.
"""

import argparse
import base64
import contextlib
import fnmatch
import gzip
import hashlib
import hmac
import io
import json
import os
import posixpath
import re
import secrets
import shlex
import shutil
import socket
import stat
import subprocess
import sys
import tarfile
import tempfile
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.homebrew import native_app_pkg  # noqa: E402

NEVER_TOUCH_PATH = ROOT / 'tools/launcher-host/never-touch.json'
MODELS_JSON_PATH = HERE.parent / 'models.json'
BOOT_SCRIPT_SRC = HERE / 'alvidaa-directfb-boot.sh'
HOOK_FRAGMENT_SRC = HERE / 'alvidaa-directfb-hook.sh'

DEFAULT_MODEL_PROFILE = 'mtk9602-hisenseui'
DEFAULT_INSTALL_DIR = native_app_pkg.CANONICAL_DIRECTFB_DIR
# Default before /APPS/alvidaa became the one layout for every TV.
LEGACY_INSTALL_DIR = '/var/local/alvidaa/directfb'
# Siblings of the install directory that app installs and the supervisor create entries in.
SHARED_DIR_NAMES = ('apps', 'app-data', 'homebrew')
# Free space a migration must leave on the target filesystem (the launcher's own /APPS floor).
MIGRATION_FREE_RESERVE_KIB = 65 * 1024
DEFAULT_UI_DIR = ROOT / 'firmware/directfb-launcher/alvidaa-candidate'
LEGACY_UI_DIR = ROOT / 'firmware/directfb-launcher/alvidaa-gpu-armv7'
DEFAULT_SUPERVISOR_DIR = ROOT / 'firmware/directfb-launcher/alvidaa-supervisor-candidate'
LEGACY_SUPERVISOR_DIR = ROOT / 'firmware/directfb-launcher/alvidaa-supervisor-armv7'
HOOK_BEGIN = '# BEGIN ALVIDAA_DIRECTFB_LAUNCHER_V1'
HOOK_END = '# END ALVIDAA_DIRECTFB_LAUNCHER_V1'
IPK_ANCHOR = b'echo "--- native Home: no extra launcher server ---"\n  '
FAST_POSTINST_MARKER = '# ALVIDAA_FAST_POSTINST_V1'
BOOT_CURTAIN_BEGIN = '/* BEGIN ALVIDAA_BOOT_CURTAIN_V1 */'
BOOT_CURTAIN_END = '/* END ALVIDAA_BOOT_CURTAIN_V1 */'
PHOENIX_EARLY_ARM_BEGIN = '/* BEGIN ALVIDAA_PHOENIX_EARLY_ARM_V1 */'
PHOENIX_EARLY_ARM_END = '/* END ALVIDAA_PHOENIX_EARLY_ARM_V1 */'
RE_SSHD_FAST_MARKER = '/* ALVIDAA_RE_SSHD_FAST_V1 */'
DEFAULT_CURTAIN_SEC = 35
DEFAULT_DROPBEAR_DIR = '/APPS/.re_sshd'
DEFAULT_SU_BIN = 'vidaa-su'
DEFAULT_SU_SHELL_PORT = 2323
DEFAULT_SU_CMD_PORT = 2324
DEFAULT_SU_WAKE_PORT = 2325
SU_SHELL_CHUNK_BYTES = 24000
SU_CONNECT_TIMEOUT_S = 5
LAUNCHER_APP_JS_CANDIDATES = (
    '/APPS/channelA/operation-ui/apps/launcher/js/app.js',
    '/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js/app.js',
)
RE_SSHD_SERVICE_LIST = '/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/serviceList.json'
RE_SSHD_INDEX_JS = '/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/re_sshd/index.js'
PHOENIX_SERVER_JS = '/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/phoenix.server.js'
BOOT_ANIMATION_BIN = '/usr/local/bin/boot_animation'
BOOT_ANIMATION_MAXTIME_CONF = '/var/local/debug_animation_maxtime.conf'
COBALT_CACHE_DIRS = (
    '/var/local/hisenseUI/cobalt_home/.cache/cobalt/compiled_js',
    '/var/local/hisenseUI/cobalt_home/.cache/cobalt/uncompiled_js',
)

BASELINE_LD_LIBRARY_DIRS = (
    '/lib',
    '/usr/local/lib',
    '/basic/lib',
    '/vendor/lib/directfb',
    '/mslib',
    '/vendor/lib',
)
DEFAULT_SYSTEMUI_LD_LIBRARY_PATH = (
    '/usr/local/lib:/opt/hisenseUI/lib:/basic/lib:/mnt/vendor/linux_rootfs/tvs_rootfs/usr/lib:'
    '/opt/mmlib:/lib:/basic:/vendor/lib:/3rd/playreadypk:/vendor/lib/appipc:/vendor/lib/utopia:'
    '/vendor/lib/utopia/mi_ipc_client:/vendor/lib/directfb:/3rd/widevine_eme:/mslib:/mslib/utopia:'
    '/std_lib/lib:/tvservice/conflictlib:/system/lib:/opt/libs:/opt/cobalt/lib'
)
DEFAULT_SYSTEMUI_EXTRA_ENV = [
    'UI_IGNORE_DFB_WAIT=true',
    'KMQR2_UDPHOST=127.0.0.1:12321',
]
DEFAULT_APP_PATHS = {
    'catalogPath': '/APPS/hisenseUI_applications/UI/launcher/AllAppsData',
    'configIndexPath': '/APPS/hisenseUI_shared_data/appconfig/appconfig_index.json',
    'packagesPath': '/APPS/pkgs/appinfo.json',
    'webengineConfigDir': '/opt/webengine/configs',
    'shadowDir1': '/APPS/hisenseUI_shared_data/appconfig',
    'shadowDir2': '/APPS/phoenix_common/configs',
    'adsCachePath': '/APPS/hisenseUI_applications/UI/vidaaAdsClientID',
    'channelARoot': '/APPS/channelA',
}
SAFE_STARTGUI_ENV_KEYS = ('UI_IGNORE_DFB_WAIT', 'KMQR2_UDPHOST')


def default_candidate_dir(preferred: Path, fallback: Path) -> Path:
    if (preferred / 'build.json').is_file():
        return preferred
    if (fallback / 'build.json').is_file():
        return fallback
    return preferred


def load_model_profile(models_path: Path, profile_id: str | None) -> dict:
    if not models_path.is_file():
        raise SystemExit(f'Model registry not found: {models_path}')
    raw = json.loads(models_path.read_text(encoding='utf-8'))
    if raw.get('schema') != 1 or not isinstance(raw.get('profiles'), list):
        raise SystemExit(f'Unsupported model registry schema in {models_path}')
    wanted = profile_id or raw.get('defaultProfile') or DEFAULT_MODEL_PROFILE
    for entry in raw['profiles']:
        if isinstance(entry, dict) and entry.get('id') == wanted:
            if not isinstance(entry.get('installDir'), str) or not entry['installDir'].startswith('/'):
                raise SystemExit(f'Model profile {wanted!r} has invalid installDir')
            return entry
    available = [str(e['id']) for e in raw['profiles'] if isinstance(e, dict) and e.get('id')]
    raise SystemExit(f'Unknown model profile {wanted!r}; available: {", ".join(available)}')


def detect_model_profile(models_path: Path, backend) -> str:
    """Pick the one registry profile whose stock UI binary, and pinned firmware where the
    profile has pins, are on this TV. No match or several: refuse and let the owner choose."""
    raw = json.loads(models_path.read_text(encoding='utf-8'))
    matches, notes = [], []
    for entry in raw.get('profiles', []):
        exes = entry.get('stockUiExes') or []
        if not exes or not backend.exists(exes[0]):
            continue
        if entry.get('pinSecureExec'):
            path, pin = entry.get('secureExecPath'), entry.get('secureExecSha256')
            if not path or not backend.exists(path) or sha256_bytes(backend.read_bytes(path)) != pin:
                notes.append(f'{entry["id"]}: stock UI present but pinned firmware differs')
                continue
        matches.append(entry['id'])
    if len(matches) == 1:
        return matches[0]
    detail = ('; '.join(notes) or 'no known stock UI found') if not matches else 'candidates: ' + ', '.join(matches)
    raise SystemExit(f'Cannot detect the model profile ({detail}). Choose one with --model-profile.')


def _is_safe_abs_path(path: str, max_len: int = 256) -> bool:
    if not path or len(path) > max_len or not path.startswith('/'):
        return False
    if '\\' in path or any(ord(c) < 0x20 or ord(c) > 0x7E for c in path):
        return False
    return '/../' not in path and not path.endswith('/..')


def parse_startgui_env(raw: bytes) -> tuple[str, list[str]]:
    """Extract safe LD_LIBRARY_PATH and allowlisted runtime env vars from stock startgui.sh."""
    if b'Reversible alvidaa supervisor override' in raw:
        return '', []
    text = re.sub(r'\\\r?\n[ \t]*', '', raw.decode('utf-8', errors='replace'))
    ld_dirs: list[str] = []
    seen_ld: set[str] = set()
    env_map: dict[str, str] = {}
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith('#'):
            continue
        m_ld = re.match(r'^(?:export\s+)?LD_LIBRARY_PATH\s*=\s*(.+)$', stripped)
        if m_ld:
            val = m_ld.group(1).strip()
            if '#' in val and not (val.startswith('"') or val.startswith("'")):
                val = val.split('#', 1)[0].strip()
            if len(val) >= 2 and val[0] == val[-1] and val[0] in ('"', "'"):
                val = val[1:-1]
            for part in val.split(':'):
                part = part.strip()
                if not part or '$' in part or any(ch in part for ch in (' ', '\t', '"', "'", ';', '\\')):
                    continue
                if len(part) > 1:
                    part = part.rstrip('/') or '/'
                if _is_safe_abs_path(part, 256) and part not in seen_ld:
                    seen_ld.add(part)
                    ld_dirs.append(part)
            continue
        m_env = re.match(r'^(?:export\s+)?([A-Z0-9_]+)\s*=\s*(.+)$', stripped)
        if m_env and m_env.group(1) in SAFE_STARTGUI_ENV_KEYS:
            key = m_env.group(1)
            val = m_env.group(2).strip()
            if '#' in val and not (val.startswith('"') or val.startswith("'")):
                val = val.split('#', 1)[0].strip()
            if len(val) >= 2 and val[0] == val[-1] and val[0] in ('"', "'"):
                val = val[1:-1]
            if val and len(val) <= 192 and '$' not in val and all(0x20 <= ord(c) <= 0x7E for c in val):
                env_map[key] = val

    ld_str = ''
    if ld_dirs:
        merged = list(ld_dirs)
        for base in BASELINE_LD_LIBRARY_DIRS:
            if base not in seen_ld:
                merged.append(base)
                seen_ld.add(base)
        kept: list[str] = []
        total_len = 0
        for part in merged[:32]:
            extra = len(part) + (1 if kept else 0)
            if total_len + extra > 2048:
                break
            kept.append(part)
            total_len += extra
        ld_str = ':'.join(kept)
    extra_env = [f'{k}={env_map[k]}' for k in SAFE_STARTGUI_ENV_KEYS if k in env_map]
    return ld_str, extra_env


def _parse_uid_gid(owner: str | None) -> tuple[int, int] | None:
    if not owner or not re.fullmatch(r'\d+:\d+', owner):
        return None
    u, g = owner.split(':', 1)
    return int(u), int(g)


def probe_tv_profile(backend) -> dict:
    """Auto-probe a VIDAA TV over the backend to synthesize a working profile with zero models.json dependency."""
    stock_candidates = (
        '/opt/hisenseUI/bin/hisenseUI',
        '/opt/hisenseUI/bin/SystemUI',
        '/mnt/tvroot/opt/hisenseUI/bin/SystemUI',
    )
    found_ui = [p for p in stock_candidates if backend.exists(p)]
    if not found_ui:
        raise SystemExit(
            'Cannot auto-probe TV: no stock hisenseUI or SystemUI binary found under /opt/hisenseUI/bin/. '
            'Pass --model-profile <id> to override.'
        )

    is_sysui = any('SystemUI' in p for p in found_ui)
    proc_name = 'SystemUI' if is_sysui else 'hisenseUI'
    profile_id = 'auto-systemui' if is_sysui else 'auto-hisenseui'

    lower_candidates = ('/usr/local/bin/systemserver', '/usr/local/bin/tvmain', '/basic/app_man')
    lower_exes = [p for p in lower_candidates if backend.exists(p)]
    if not lower_exes:
        raise SystemExit(
            'Cannot auto-probe TV: none of systemserver, tvmain, or app_man found. '
            'Pass --model-profile <id> to override.'
        )

    selinux_enforcing = False
    if backend.exists('/sys/fs/selinux/enforce'):
        with contextlib.suppress(Exception):
            selinux_enforcing = backend.read_bytes('/sys/fs/selinux/enforce').strip() == b'1'

    if backend.exists('/APPS'):
        install_dir = native_app_pkg.CANONICAL_DIRECTFB_DIR
    else:
        install_dir = '/var/local/alvidaa/directfb'
    runtime_dir = f'{install_dir}/runtime' if selinux_enforcing else ''

    ui_owner = _parse_uid_gid(backend.stat_owner(found_ui[0]))
    ui_uid = ui_owner[0] if ui_owner and ui_owner[0] > 0 else 311
    we_owner = _parse_uid_gid(backend.stat_owner('/opt/webengine/configs'))
    webengine_uid = we_owner[0] if we_owner and we_owner[0] > 0 else 313
    ads_owner = _parse_uid_gid(backend.stat_owner('/APPS/hisenseUI_applications/UI/vidaaAdsClientID'))
    ads_uid, ads_gid = ads_owner if ads_owner and ads_owner[0] > 0 else (ui_uid, ui_uid)

    find_hk = getattr(backend, 'find_hotkey_config', None)
    hotkey_path = (find_hk() if callable(find_hk) else None) or 'auto'

    ld_library_path, extra_env = '', []
    if backend.exists('/opt/hisenseUI/startgui.sh'):
        with contextlib.suppress(Exception):
            ld_library_path, extra_env = parse_startgui_env(backend.read_bytes('/opt/hisenseUI/startgui.sh'))

    if is_sysui:
        if not ld_library_path or not extra_env:
            prev_profile = f'{install_dir}/model-profile.json'
            if backend.exists(prev_profile):
                with contextlib.suppress(Exception):
                    prev = json.loads(backend.read_bytes(prev_profile).decode('utf-8'))
                    if not ld_library_path and isinstance(prev.get('ldLibraryPath'), str):
                        ld_library_path = prev['ldLibraryPath']
                    if not extra_env and isinstance(prev.get('extraEnv'), list):
                        extra_env = [str(e) for e in prev['extraEnv'] if isinstance(e, str)]
        if not ld_library_path:
            ld_library_path = DEFAULT_SYSTEMUI_LD_LIBRARY_PATH
        seen_env = {e.split('=', 1)[0] for e in extra_env if '=' in e}
        for default_entry in DEFAULT_SYSTEMUI_EXTRA_ENV:
            key = default_entry.split('=', 1)[0]
            if key not in seen_env:
                extra_env.append(default_entry)
                seen_env.add(key)

    profile = {
        'id': profile_id,
        'status': 'auto-probed',
        'description': f'Auto-probed {proc_name} TV (SELinux={"enforcing" if selinux_enforcing else "permissive/off"})',
        'soc': 'auto',
        'installDir': install_dir,
        'ipcQueue': 'auto',
        'modelRpc': 'auto',
        'procName': proc_name,
        'startguiPath': '/opt/hisenseUI/startgui.sh',
        'stockUiExes': found_ui,
        'lowerExes': lower_exes,
        'uiUid': ui_uid,
        'webengineConfigUid': webengine_uid,
        'adsUid': ads_uid,
        'adsGid': ads_gid,
        'secureExecPath': '/usr/local/bin/secure_exec',
        'secureExecArg': 'hisenseUI',
        'secureExecSha256': '',
        'pinSecureExec': False,
        'skipFirmwarePins': True,
        'plexProfileSha256': '',
        'browserFirmwarePins': [],
        'hotkeyConfigPath': hotkey_path,
        'restoreStrategy': 'reboot' if is_sysui else 'in-place',
        'apmArrowKeys': is_sysui,
        'residentIdleStatus': (
            ['browser:background', 'AirPlayBridge:paused']
            if is_sysui else
            ['browser:background', 'AirPlayBridge:background']
        ),
        'sideLoadedTiles': 'local' if is_sysui else 'off',
        'appPaths': dict(DEFAULT_APP_PATHS),
    }
    if runtime_dir:
        profile['runtimeDir'] = runtime_dir
    if ld_library_path:
        profile['ldLibraryPath'] = ld_library_path
    if extra_env:
        profile['extraEnv'] = extra_env
    return profile


def render_hook_fragment(install_dir: str) -> bytes:
    # The path is pasted unquoted into a root boot script.
    if not re.fullmatch(r'/[A-Za-z0-9._/-]+', install_dir):
        raise SystemExit(f'Install directory {install_dir!r} has characters that are unsafe in the boot hook')
    raw = HOOK_FRAGMENT_SRC.read_text(encoding='utf-8')
    rendered = raw.replace(DEFAULT_INSTALL_DIR, install_dir).encode('utf-8')
    subprocess.run(['sh', '-n'], input=rendered, check=True, capture_output=True)
    return rendered


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


class NeverTouchError(RuntimeError):
    """Raised whenever a target path violates tools/launcher-host/never-touch.json."""


class NeverTouchGuard:
    """Python implementation of tools/launcher-host/never-touch.cjs with built-in selfTest."""

    def __init__(self, spec_path: Path = NEVER_TOUCH_PATH) -> None:
        spec = json.loads(spec_path.read_text(encoding='utf-8'))
        if spec.get('schema') != 1 or not isinstance(spec.get('rules'), list):
            raise NeverTouchError(f'Unsupported never-touch schema in {spec_path}')
        self.rules = spec['rules']
        self._run_self_test(spec.get('selfTest', {}))

    @staticmethod
    def normalize_tv_path(path: str) -> str:
        if not isinstance(path, str) or not path.startswith('/'):
            raise NeverTouchError(f'Target TV path must be absolute: {path!r}')
        if '\x00' in path or '\n' in path or '\r' in path:
            raise NeverTouchError(f'Invalid control character in TV path: {path!r}')
        norm = posixpath.normpath(path)
        if not norm.startswith('/'):
            raise NeverTouchError(f'Normalized path escaped root: {path!r}')
        return norm

    def check(self, path: str) -> dict | None:
        norm = self.normalize_tv_path(path)
        for rule in self.rules:
            rtype = rule['type']
            match = rule['match']
            if rtype == 'exact':
                if norm == match:
                    return rule
            elif rtype == 'prefix':
                prefix = match.rstrip('/')
                if norm == prefix or norm.startswith(prefix + '/'):
                    return rule
            elif rtype == 'glob':
                if fnmatch.fnmatchcase(norm, match):
                    return rule
            else:
                raise NeverTouchError(f'Unknown never-touch rule type: {rtype!r}')
        return None

    def assert_allowed(self, path: str) -> str:
        norm = self.normalize_tv_path(path)
        hit = self.check(norm)
        if hit is not None:
            raise NeverTouchError(
                f"REFUSED by never-touch rule '{hit['id']}' for path '{norm}': {hit['reason']}"
            )
        return norm

    def _run_self_test(self, self_test: dict) -> None:
        refused = self_test.get('refused', {})
        allowed = self_test.get('allowed', [])
        rule_ids = {r['id'] for r in self.rules}
        if set(refused.keys()) != rule_ids:
            raise NeverTouchError('never-touch selfTest refused keys do not match rule IDs')
        for rid, paths in refused.items():
            if not paths:
                raise NeverTouchError(f'never-touch selfTest rule {rid} has no test paths')
            for p in paths:
                hit = self.check(p)
                if hit is None or hit['id'] != rid:
                    raise NeverTouchError(f'never-touch selfTest failed for {rid} on {p!r} (got {hit})')
        for p in allowed:
            hit = self.check(p)
            if hit is not None:
                raise NeverTouchError(f'never-touch selfTest falsely refused allowed path {p!r}: {hit["id"]}')


def verify_build_candidate(build_dir: Path, expected_binary: str, expected_role: str | None = None) -> dict:
    manifest_path = build_dir / 'build.json'
    binary_path = build_dir / expected_binary
    if not manifest_path.is_file():
        raise SystemExit(f'Missing build receipt: {manifest_path}')
    if not binary_path.is_file():
        raise SystemExit(f'Missing compiled binary: {binary_path}')
    manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    if manifest.get('cxxAbi', {}).get('status') != 'compatible':
        raise SystemExit(f'Candidate {build_dir} does not have a compatible cxxAbi receipt')
    if expected_role is not None and manifest.get('role') != expected_role:
        raise SystemExit(f'Candidate {build_dir} has role {manifest.get("role")!r}, expected {expected_role!r}')
    actual_sha = sha256_file(binary_path)
    if manifest.get('sha256') != actual_sha:
        raise SystemExit(f'SHA-256 mismatch for {binary_path}: manifest={manifest.get("sha256")} actual={actual_sha}')
    glibc_versions = manifest.get('glibcVersions', [])
    for token in glibc_versions:
        if not token.startswith('GLIBC_'):
            raise SystemExit(f'Invalid GLIBC version token in {manifest_path}: {token!r}')
        parts = tuple(int(p) for p in token[6:].split('.'))
        if parts > (2, 30):
            raise SystemExit(f'Candidate {binary_path} requires {token} > GLIBC_2.30')
    return {
        'binary': binary_path,
        'bytes': binary_path.stat().st_size,
        'sha256': actual_sha,
        'manifest': manifest,
    }


def collect_assets(assets_dir: Path) -> list[dict]:
    if not assets_dir.is_dir():
        raise SystemExit(
            f'Assets directory not found: {assets_dir}\n'
            f'Generate it with: python3 backends/directfb-launcher/tv-runner/prepare-assets.py '
            f'--output {assets_dir} --no-cjk'
        )
    entries = []
    for p in sorted(assets_dir.rglob('*')):
        if p.is_symlink():
            raise SystemExit(f'Symlink refused in assets tree: {p}')
        if p.is_file():
            rel = p.relative_to(assets_dir).as_posix()
            # Host-side build converter emitted by fmtv/assets.cjs; unused on TV by Group 3 standalone UI.
            if rel == 'image-asset':
                continue
            entries.append({
                'rel': rel,
                'src': p,
                'bytes': p.stat().st_size,
                'sha256': sha256_file(p),
            })
    if not entries:
        raise SystemExit(
            f'Assets directory is empty: {assets_dir}\n'
            f'Generate it with: python3 backends/directfb-launcher/tv-runner/prepare-assets.py '
            f'--output {assets_dir} --no-cjk'
        )
    return entries


BUNDLE_MAX_FILES = 512
BUNDLE_MAX_BYTES = 128 * 1024 * 1024
DEFAULT_BUNDLE_PATH = ROOT / 'firmware/directfb-launcher/alvidaa-directfb-armv7.tar.gz'


def package_bundle(ui_dir: Path, supervisor_dir: Path, assets_dir: Path, output_path: Path) -> dict:
    """Package verified ARMv7 UI, supervisor, and compressed assets into a portable .tar.gz bundle."""
    ui = verify_build_candidate(ui_dir, 'native-replacement-fmtv')
    sup = verify_build_candidate(supervisor_dir, 'alvidaa-supervisor', expected_role='alvidaa-supervisor')
    assets = collect_assets(assets_dir)

    members: list[tuple[str, bytes, int]] = [
        ('ui/native-replacement-fmtv', ui['binary'].read_bytes(), 0o755),
        ('ui/build.json', (ui_dir / 'build.json').read_bytes(), 0o644),
        ('supervisor/alvidaa-supervisor', sup['binary'].read_bytes(), 0o755),
        ('supervisor/build.json', (supervisor_dir / 'build.json').read_bytes(), 0o644),
    ]
    for a in assets:
        data = Path(a['src']).read_bytes()
        if sha256_bytes(data) != a['sha256']:
            raise RuntimeError(f'Asset changed during packaging: {a["src"]}')
        members.append((f'assets/{a["rel"]}', data, 0o644))

    bundle_manifest = {
        'schema': 1,
        'createdAtUtc': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
        'uiSha256': ui['sha256'],
        'supervisorSha256': sup['sha256'],
        'assetCount': len(assets),
        'files': [
            {'path': rel, 'bytes': len(data), 'sha256': sha256_bytes(data)}
            for rel, data, _ in members
        ],
    }
    manifest_bytes = (json.dumps(bundle_manifest, indent=2) + '\n').encode('utf-8')
    all_members = [('bundle.json', manifest_bytes, 0o644)] + members

    raw_tar = io.BytesIO()
    with tarfile.open(fileobj=raw_tar, mode='w') as tf:
        for rel, data, mode in all_members:
            ti = tarfile.TarInfo(name=rel)
            ti.size = len(data)
            ti.mode = mode
            ti.uid = 0
            ti.gid = 0
            ti.uname = 'root'
            ti.gname = 'root'
            ti.mtime = 0
            tf.addfile(ti, io.BytesIO(data))

    gz_bytes = gzip.compress(raw_tar.getvalue(), mtime=0)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=output_path.parent, delete=False) as f:
        try:
            f.write(gz_bytes)
            f.flush()
            os.fchmod(f.fileno(), 0o644)
            os.replace(f.name, output_path)
        finally:
            Path(f.name).unlink(missing_ok=True)

    return {
        'action': 'package',
        'ok': True,
        'bundle': str(output_path),
        'bundleBytes': len(gz_bytes),
        'bundleSha256': sha256_bytes(gz_bytes),
        'uiSha256': ui['sha256'],
        'supervisorSha256': sup['sha256'],
        'assetCount': len(assets),
        'fileCount': len(members),
    }


def extract_bundle(bundle_path: Path, dest_dir: Path) -> tuple[Path, Path, Path]:
    """Safely extract and SHA-256-verify a portable Lane 4 .tar.gz bundle."""
    if not bundle_path.is_file():
        raise SystemExit(f'Bundle not found: {bundle_path}')
    dest_resolved = dest_dir.resolve()
    extracted: dict[str, bytes] = {}
    total_bytes = 0
    with tarfile.open(bundle_path, mode='r:gz') as tf:
        members = tf.getmembers()
        if len(members) > BUNDLE_MAX_FILES:
            raise SystemExit(f'Bundle has too many entries ({len(members)} > {BUNDLE_MAX_FILES})')
        for info in members:
            if not info.isfile():
                raise SystemExit(f'Refusing non-regular entry in bundle: {info.name!r}')
            rel = info.name.lstrip('./') if info.name.startswith('./') else info.name
            if not rel or rel.startswith('/') or '..' in Path(rel).parts or '\x00' in rel:
                raise SystemExit(f'Refusing unsafe path in bundle: {info.name!r}')
            top = Path(rel).parts[0]
            if rel != 'bundle.json' and top not in ('ui', 'supervisor', 'assets'):
                raise SystemExit(f'Refusing unexpected entry in bundle: {rel!r}')
            total_bytes += info.size
            if total_bytes > BUNDLE_MAX_BYTES:
                raise SystemExit('Bundle exceeds maximum allowed extracted size')
            handle = tf.extractfile(info)
            if handle is None:
                raise SystemExit(f'Cannot read bundle entry: {rel!r}')
            data = handle.read(info.size + 1)
            if len(data) != info.size:
                raise SystemExit(f'Truncated bundle entry: {rel!r}')
            out = (dest_resolved / rel).resolve()
            if dest_resolved not in out.parents:
                raise SystemExit(f'Bundle entry escaped extraction directory: {rel!r}')
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(data)
            if rel in ('ui/native-replacement-fmtv', 'supervisor/alvidaa-supervisor'):
                out.chmod(0o755)
            extracted[rel] = data

    if 'bundle.json' not in extracted:
        raise SystemExit(f'Bundle missing bundle.json manifest: {bundle_path}')
    manifest = json.loads(extracted['bundle.json'].decode('utf-8'))
    if manifest.get('schema') != 1 or not isinstance(manifest.get('files'), list):
        raise SystemExit(f'Unsupported bundle manifest schema in {bundle_path}')
    expected_paths = set()
    for entry in manifest['files']:
        rel = entry.get('path')
        if not isinstance(rel, str) or rel not in extracted:
            raise SystemExit(f'Bundle missing listed file: {rel!r}')
        if sha256_bytes(extracted[rel]) != entry.get('sha256'):
            raise SystemExit(f'Bundle SHA-256 mismatch for {rel!r}')
        expected_paths.add(rel)
    unexpected = set(extracted.keys()) - expected_paths - {'bundle.json'}
    if unexpected:
        raise SystemExit(f'Bundle contains unlisted files: {sorted(unexpected)}')

    return dest_resolved / 'ui', dest_resolved / 'supervisor', dest_resolved / 'assets'


def detect_boot_hook(backend) -> tuple[str | None, str | None]:
    """Auto-detect an unhooked persistent boot entry on the TV (IPK first, then known shell hook)."""
    ipk_candidate = '/APPS/installer.ipk'
    if backend.exists(ipk_candidate):
        with contextlib.suppress(Exception):
            raw = backend.read_bytes(ipk_candidate)
            for name, _, body in _ar_members(raw):
                if name == 'control.tar.gz':
                    with tarfile.open(fileobj=io.BytesIO(body), mode='r:gz') as tf:
                        for info in tf.getmembers():
                            if info.isfile() and info.name.lstrip('./') == 'postinst':
                                h = tf.extractfile(info)
                                content = h.read() if h is not None else b''
                                if content.count(IPK_ANCHOR) == 1 and HOOK_BEGIN.encode('utf-8') not in content:
                                    return None, ipk_candidate
    for shell_candidate in ('/var/local/alvidaa/boot-hook.sh', '/var/local/boot-hook.sh'):
        if backend.exists(shell_candidate):
            with contextlib.suppress(Exception):
                raw = backend.read_bytes(shell_candidate)
                if HOOK_BEGIN.encode('utf-8') not in raw:
                    return shell_candidate, None
    return None, None


# --- Reversible shell hook & IPK postinst patching ---

def patch_shell_hook(original: bytes, fragment: bytes, remove: bool = False) -> bytes:
    block = fragment if fragment.endswith(b'\n') else fragment + b'\n'
    begin_b = HOOK_BEGIN.encode('utf-8')
    end_b = HOOK_END.encode('utf-8')
    if remove:
        if begin_b not in original or end_b not in original:
            raise ValueError('DirectFB launcher hook block not present')
        start = original.index(begin_b)
        end = original.index(end_b) + len(end_b)
        if end < len(original) and original[end:end + 1] == b'\n':
            end += 1
        updated = original[:start] + original[end:]
    else:
        if begin_b in original or end_b in original:
            raise ValueError('DirectFB launcher hook block already present')
        sep = b'' if (not original or original.endswith(b'\n')) else b'\n'
        updated = original + sep + block
    subprocess.run(['sh', '-n'], input=updated, check=True, capture_output=True)
    return updated


def _ar_members(data: bytes) -> list[tuple[str, bytes, bytes]]:
    if not data.startswith(b'!<arch>\n'):
        raise ValueError('Not an ar/IPK archive')
    offset = 8
    result = []
    while offset < len(data):
        header = data[offset:offset + 60]
        if len(header) != 60 or header[-2:] != b'`\n':
            raise ValueError('Malformed ar header')
        size = int(header[48:58])
        body = data[offset + 60:offset + 60 + size]
        if len(body) != size:
            raise ValueError('Truncated ar member')
        result.append((header[:16].decode('ascii').strip().rstrip('/'), header, body))
        offset += 60 + size + (size % 2)
    return result


def _extract_marked_block(text: str, begin: str, end: str) -> str | None:
    i = text.find(begin)
    if i < 0:
        return None
    j = text.find(end, i)
    if j < 0:
        return None
    return text[i:j + len(end)]


def _extract_alv_block_lines(text: str) -> list[str]:
    lines = text.splitlines()
    start = next((i for i, line in enumerate(lines) if 'iptables -N ALV_BLOCK' in line), None)
    if start is None:
        return []
    out: list[str] = []
    for line in lines[start:]:
        s = line.strip()
        if not s:
            continue
        if s.startswith('#'):
            if 'ALVIDAA_' in s or 'BEGIN ' in s:
                break
            continue
        if 'ALV_BLOCK' in line or (out and (
            s.startswith('for IP in') or s.startswith('iptables -A ALV_BLOCK')
            or s.startswith('done') or re.match(r'^[\d.\s\\]+;?\s*do$', s)
            or re.match(r'^[\d.\s\\]+;?\s*$', s)
        )):
            out.append(line)
            if 'iptables -C OUTPUT -j ALV_BLOCK' in line:
                break
        elif out:
            break
    return out


def _extract_extra_marked_blocks(text: str, skip_begin: str) -> list[str]:
    blocks: list[str] = []
    pos = 0
    while True:
        m = re.search(r'(?m)^[ \t]*# BEGIN ([A-Z0-9_]+)[ \t]*$', text[pos:])
        if not m:
            break
        tag = m.group(1)
        begin_line = f'# BEGIN {tag}'
        end_line = f'# END {tag}'
        abs_start = pos + m.start()
        end_idx = text.find(end_line, abs_start)
        if end_idx < 0:
            pos = abs_start + len(m.group(0))
            continue
        abs_end = end_idx + len(end_line)
        if begin_line != skip_begin:
            blocks.append(text[abs_start:abs_end])
        pos = abs_end
    return blocks


def _reindent_block(block: str, target_indent: str = '  ') -> str:
    lines = block.splitlines()
    non_empty = [line for line in lines if line.strip()]
    min_indent = min((len(line) - len(line.lstrip(' \t')) for line in non_empty), default=0)
    return '\n'.join(
        (target_indent + line[min_indent:]) if line.strip() else ''
        for line in lines
    )


def optimize_re_sshd_postinst(raw_postinst: bytes) -> bytes:
    """Optimize a re_sshd Dropbear IPK postinst so Dropbear + boot.sh start immediately.

    Leaves non-re_sshd or already-optimized scripts unchanged.
    """
    text = raw_postinst.decode('utf-8', 'surrogateescape')
    if FAST_POSTINST_MARKER in text:
        return raw_postinst
    if 'D=/APPS/.re_sshd' not in text or 'dropbear-root' not in text:
        return raw_postinst
    hook_block = _extract_marked_block(text, HOOK_BEGIN, HOOK_END)
    if hook_block is None:
        return raw_postinst
    port_m = re.search(r'-p\s+(\d+)', text)
    port = port_m.group(1) if port_m else '8008'
    alv_lines = _extract_alv_block_lines(text)
    extra_blocks = _extract_extra_marked_blocks(text, HOOK_BEGIN)
    indented_hook = _reindent_block(hook_block, '  ')
    alv_section = ''
    if alv_lines:
        alv_section = '\n' + _reindent_block('\n'.join(alv_lines), '  ') + '\n'
    extra_section = ''
    if extra_blocks:
        extra_section = '\n' + '\n'.join(_reindent_block(b, '  ') for b in extra_blocks) + '\n'
    fast = f'''#!/bin/sh
{FAST_POSTINST_MARKER}
D=/APPS/.re_sshd
SRC=/APPS/pkgs/APPS/.re_sshd
mkdir -p "$D" 2>/dev/null
{{
  echo "INSTALLER-FAST $(cat /proc/uptime 2>/dev/null)"
  mkdir -p "$D/root_home/.ssh" "$D/home/.ssh" 2>&1
  [ -f "$SRC/dropbear-root" ] && mv -f "$SRC/dropbear-root" "$D/dropbear-root"
  [ -f "$SRC/dropbearkey" ] && mv -f "$SRC/dropbearkey" "$D/dropbearkey"
  [ -f "$SRC/authorized_keys" ] && cp -f "$SRC/authorized_keys" "$D/root_home/.ssh/authorized_keys"
  [ -f "$D/root_home/.ssh/authorized_keys" ] && cp -f "$D/root_home/.ssh/authorized_keys" "$D/home/.ssh/authorized_keys" 2>/dev/null
  chmod 666 /dev/ptmx /dev/pts/ptmx 2>/dev/null

  # 1. Start Dropbear SSH recovery immediately (no unconditional sleeps on cold boot).
  if [ -f "$D/dropbear.pid" ]; then
      OLDPID=$(cat "$D/dropbear.pid" 2>/dev/null)
      [ -n "$OLDPID" ] && [ -d "/proc/$OLDPID" ] && kill "$OLDPID" 2>/dev/null
  fi
  rm -f "$D/dropbear.pid"
  cd "$D" || exit 0
  if [ ! -f "$D/hostkey_ed25519" ] && [ -x "$D/dropbearkey" ]; then
      "$D/dropbearkey" -t ed25519 -f "$D/hostkey_ed25519" >/dev/null 2>&1
  fi
  ./dropbear-root -s -r "$D/hostkey_ed25519" -p {port} -P "$D/dropbear.pid" </dev/null >/dev/null 2>&1 || \\
      ./dropbear-root -r "$D/hostkey_ed25519" -p {port} -P "$D/dropbear.pid" </dev/null >/dev/null 2>&1
  chmod 644 "$D/dropbear.pid" 2>/dev/null

  # 2. Open SSH port immediately (deduped).
  while iptables -L FIREWALL_IN_EULAON -n 2>/dev/null | grep -q "dpt:{port}"; do
      N=$(iptables -L FIREWALL_IN_EULAON -n --line-numbers 2>/dev/null | grep "dpt:{port}" | head -1 | awk '{{print $1}}')
      [ -n "$N" ] || break
      iptables -D FIREWALL_IN_EULAON "$N" 2>/dev/null || break
  done
  iptables -I FIREWALL_IN_EULAON 1 -p tcp --dport {port} -j ACCEPT 2>&1

  # 3. Launch DirectFB native launcher before telemetry iptables loop.
  echo "--- native Home: no extra launcher server ---"
{indented_hook}

  # 4. Housekeeping & telemetry block (after launcher is already racing).
  printf '/bin/sh\\n' > /APPS/shell
  [ -x /bin/bash ] && printf '/bin/bash\\n' >> /APPS/shell
  chmod 644 /APPS/shell
  chown -R 0:0 "$D/root_home" 2>/dev/null
  chmod 700 "$D/root_home" "$D/root_home/.ssh" 2>/dev/null
  chmod 600 "$D/root_home/.ssh/authorized_keys" "$D/hostkey_ed25519" 2>/dev/null
{alv_section}{extra_section}  echo "INSTALLER-DONE $(cat /proc/uptime 2>/dev/null) pid=$(cat "$D/dropbear.pid" 2>/dev/null)"
}} > "$D/installer_log.txt" 2>&1
chmod 644 "$D/installer_log.txt" 2>/dev/null
exit 0
'''
    return fast.encode('utf-8')


def patch_ipk_postinst(ipk_data: bytes, fragment: bytes, remove: bool = False, *,
                       optimize_fast_boot: bool = True, slim_data: bool = False) -> bytes:
    """Insert or remove the delimited DirectFB launcher boot fragment in an IPK postinst.

    When installing into a re_sshd Dropbear IPK, optimizes postinst by default so Dropbear
    and boot.sh launch before the ALV_BLOCK iptables loop, and optionally slims pre-installed
    Dropbear binaries out of data.tar.gz.
    """
    entries = _ar_members(ipk_data)
    if [name for name, _, _ in entries].count('control.tar.gz') != 1:
        raise ValueError('Expected exactly one control.tar.gz member in IPK')
    installed_block = IPK_ANCHOR + fragment + b'  '

    output = bytearray(b'!<arch>\n')
    patched = False
    optimized = False
    slimmed = False
    for name, header, body in entries:
        if name == 'control.tar.gz':
            out_buf = io.BytesIO()
            with tarfile.open(fileobj=io.BytesIO(body), mode='r:gz') as src, \
                 tarfile.open(fileobj=out_buf, mode='w') as dest:
                for info in src.getmembers():
                    handle = src.extractfile(info) if info.isfile() else None
                    content = handle.read() if handle is not None else None
                    if info.name.lstrip('./') == 'postinst':
                        if patched or content is None:
                            raise ValueError('Unexpected duplicate or empty postinst')
                        if remove:
                            if content.count(installed_block) != 1:
                                raise ValueError('Expected exactly one owned DirectFB hook fragment in postinst')
                            content = content.replace(installed_block, IPK_ANCHOR, 1)
                        else:
                            if content.count(IPK_ANCHOR) != 1 or HOOK_BEGIN.encode('utf-8') in content:
                                raise ValueError('Unknown or already modified IPK postinst')
                            content = content.replace(IPK_ANCHOR, installed_block, 1)
                            if optimize_fast_boot:
                                opt = optimize_re_sshd_postinst(content)
                                if opt != content:
                                    content = opt
                                    optimized = True
                        subprocess.run(['sh', '-n'], input=content, check=True, capture_output=True)
                        info.size = len(content)
                        patched = True
                    dest.addfile(info, io.BytesIO(content) if content is not None else None)
            body = gzip.compress(out_buf.getvalue(), mtime=0)
            header = header[:48] + str(len(body)).encode('ascii').ljust(10) + header[58:]
        elif not remove and slim_data and optimized and name == 'data.tar.gz':
            out_buf = io.BytesIO()
            kept_any = False
            dropped_any = False
            with tarfile.open(fileobj=io.BytesIO(body), mode='r:gz') as src, \
                 tarfile.open(fileobj=out_buf, mode='w') as dest:
                for info in src.getmembers():
                    base = posixpath.basename(info.name)
                    if base in ('dropbear-root', 'dropbearkey'):
                        dropped_any = True
                        continue
                    handle = src.extractfile(info) if info.isfile() else None
                    content = handle.read() if handle is not None else None
                    dest.addfile(info, io.BytesIO(content) if content is not None else None)
                    kept_any = True
            if dropped_any and kept_any:
                body = gzip.compress(out_buf.getvalue(), mtime=0)
                header = header[:48] + str(len(body)).encode('ascii').ljust(10) + header[58:]
                slimmed = True
        output.extend(header + body + (b'\n' if len(body) % 2 else b''))
    if not patched:
        raise ValueError('Missing postinst in IPK')
    result = bytes(output)
    if not slimmed:
        orig_other = {n: b for n, _, b in entries if n != 'control.tar.gz'}
        new_other = {n: b for n, _, b in _ar_members(result) if n != 'control.tar.gz'}
        if orig_other != new_other:
            raise AssertionError('Non-control IPK payload changed unexpectedly')
    return result


# --- Default fast-boot & boot-curtain transforms (applied & reverted automatically) ---

def transform_service_list(raw: bytes) -> bytes | None:
    """Move the re_sshd entry in Phoenix serviceList.json to index 0."""
    entries = json.loads(raw.decode('utf-8'))
    if not isinstance(entries, list):
        return None
    idx = next((i for i, e in enumerate(entries) if isinstance(e, dict) and e.get('id') == 're_sshd'), None)
    if idx is None or idx == 0:
        return None
    reordered = [entries[idx]] + entries[:idx] + entries[idx + 1:]
    return (json.dumps(reordered, indent=4) + '\n').encode('utf-8')


def _find_balanced_block(text: str, start_brace: int) -> int:
    depth = 0
    in_str: str | None = None
    escaped = False
    for i in range(start_brace, len(text)):
        ch = text[i]
        if in_str is not None:
            if escaped:
                escaped = False
            elif ch == '\\':
                escaped = True
            elif ch == in_str:
                in_str = None
            continue
        if ch in ('"', "'", '`'):
            in_str = ch
        elif ch == '{':
            depth += 1
        elif ch == '}':
            depth -= 1
            if depth == 0:
                return i
    return -1


def transform_re_sshd_index(raw: bytes) -> bytes | None:
    """Speed up re_sshd/index.js: non-blocking super.start(), await early-arm, try 81:53 first."""
    text = raw.decode('utf-8')
    if RE_SSHD_FAST_MARKER in text:
        return None
    m_arm = re.search(r'async\s+function\s+arm\s*\(\)\s*\{', text)
    m_start = re.search(r'^([ \t]*async\s+start\s*\(\)\s*\{\r?\n(?:[ \t]*log\([^\n]*\);\r?\n)?)', text, re.MULTILINE)
    if not m_arm or not m_start:
        return None

    arm_end = _find_balanced_block(text, m_arm.end() - 1)
    if arm_end < 0:
        return None

    fast_arm = (
        f'{RE_SSHD_FAST_MARKER}\n'
        'function sendInstallFast(payload, timeoutMs) {\n'
        '    return new Promise((resolve) => {\n'
        '        let done = false;\n'
        '        let chunks = [];\n'
        '        let timer = null;\n'
        '        const c = net.createConnection(SOCKET, () => {\n'
        '            const b = Buffer.from(payload, "utf8");\n'
        '            const h = Buffer.alloc(4); h.writeUInt32LE(b.length, 0);\n'
        '            c.write(Buffer.concat([h, b]));\n'
        '        });\n'
        '        function finish(val) {\n'
        '            if (done) return;\n'
        '            done = true;\n'
        '            if (timer) { clearInterval(timer); timer = null; }\n'
        '            try { c.destroy(); } catch (e) {}\n'
        '            resolve(val);\n'
        '        }\n'
        '        timer = setInterval(() => { if (dropbearRunning()) finish("ARMED"); }, 200);\n'
        '        if (timer.unref) timer.unref();\n'
        '        c.setTimeout(timeoutMs || 10000);\n'
        '        c.on("data", d => chunks.push(d));\n'
        '        c.on("end", () => finish(Buffer.concat(chunks).toString("utf8").slice(0, 120)));\n'
        '        c.on("timeout", () => finish("TIMEOUT"));\n'
        '        c.on("error", e => finish("ERR " + e.message));\n'
        '    });\n'
        '}\n'
        '\n'
        'async function arm() {\n'
        '    if (globalThis.__alvidaaArmPromise) {\n'
        '        try { await globalThis.__alvidaaArmPromise; } catch (e) {}\n'
        '    }\n'
        '    for (let i = 1; i <= 36; i++) {\n'
        '        if (dropbearRunning()) {\n'
        '            log("dropbear already running");\n'
        '            return;\n'
        '        }\n'
        '        const rFast = await sendInstallFast(PAYLOADS[1], 10000);\n'
        '        if (dropbearRunning()) {\n'
        '            log("attempt " + i + " fast-install=[" + rFast + "] ARMED");\n'
        '            return;\n'
        '        }\n'
        '        const r1 = await sendOne(PAYLOADS[0]);\n'
        '        const r2 = await sendInstallFast(PAYLOADS[1], 10000);\n'
        '        log("attempt " + i + " uninstall=[" + r1 + "] install=[" + r2 + "]");\n'
        '        if (dropbearRunning()) {\n'
        '            log("ARMED: dropbear up");\n'
        '            return;\n'
        '        }\n'
        '        await new Promise(r => setTimeout(r, 5000));\n'
        '    }\n'
        '    log("GAVE UP after 36 attempts");\n'
        '}'
    )
    updated = text[:m_arm.start()] + fast_arm + text[arm_end + 1:]

    if 'super.start()' not in updated:
        m_start2 = re.search(r'^([ \t]*async\s+start\s*\(\)\s*\{\r?\n(?:[ \t]*log\([^\n]*\);\r?\n)?)', updated, re.MULTILINE)
        if m_start2:
            insert = '        try { super.start(); } catch (e) { log("super.start err: " + e); }\n'
            updated = updated[:m_start2.end()] + insert + updated[m_start2.end():]
    return updated.encode('utf-8')


def transform_phoenix_early_arm(raw: bytes, ipk_path: str = '/APPS/installer.ipk', port: int = 8008) -> bytes | None:
    """Inject a parallel worker_threads single-shot 81:53 early-arm into phoenix.server.js.

    Spawns a detached Worker immediately at module top so 81:53 connects to superwatch_socket
    in parallel while the main thread completes phoenix.server.js synchronous require()s.
    Falls back to an inline event-loop task if worker_threads is unavailable.
    """
    text = raw.decode('utf-8')
    if PHOENIX_EARLY_ARM_BEGIN in text and PHOENIX_EARLY_ARM_END in text:
        return None
    if not _is_safe_abs_path(ipk_path) or any(c in ipk_path for c in ';\\\'"\n\r'):
        raise ValueError(f'Unsafe IPK path for early-arm: {ipk_path!r}')
    port_hex = f'{port:04X}'
    worker_body = f'''"use strict";
const net = require("net");
const fs = require("fs");
let parentPort = null;
try {{ parentPort = require("worker_threads").parentPort; }} catch (e) {{}}
const SOCKET = "/var/run/superwatch_socket";
const UNINSTALL_MSG = "80:54:80;re.installer";
const INSTALL_MSG = "81:53:81;{ipk_path};re.installer;";
function up() {{
  try {{ return fs.readFileSync("/proc/uptime", "utf8").trim().split(/\\s+/)[0]; }} catch (e) {{ return "?"; }}
}}
function logBoot(msg) {{
  try {{ fs.appendFileSync("/tmp/re_sshd_boot.log", new Date().toISOString() + " " + msg + " up=" + up() + "\\n"); }} catch (e) {{}}
}}
function dropbearRunning() {{
  try {{
    const lines = fs.readFileSync("/proc/net/tcp", "utf8").split("\\n");
    for (let i = 0; i < lines.length; i++) {{
      const f = lines[i].trim().split(/\\s+/);
      if (f.length >= 10 && f[1] && f[1].split(":")[1] === "{port_hex}" && f[3] === "0A") return true;
    }}
  }} catch (e) {{}}
  return false;
}}
function sendSw(payload, timeoutMs, stopWhenListening) {{
  return new Promise((resolve) => {{
    let done = false;
    let chunks = [];
    let poll = null;
    const c = net.createConnection(SOCKET, () => {{
      const b = Buffer.from(payload, "utf8");
      const h = Buffer.alloc(4);
      h.writeUInt32LE(b.length, 0);
      c.write(Buffer.concat([h, b]));
    }});
    function finish(val) {{
      if (done) return;
      done = true;
      if (poll) {{ clearInterval(poll); poll = null; }}
      try {{ c.destroy(); }} catch (e) {{}}
      resolve(val);
    }}
    if (stopWhenListening) {{
      poll = setInterval(() => {{ if (dropbearRunning()) finish("ARMED"); }}, 200);
      if (poll.unref) poll.unref();
    }}
    c.setTimeout(timeoutMs);
    c.on("data", d => chunks.push(d));
    c.on("end", () => finish(Buffer.concat(chunks).toString("utf8").slice(0, 120)));
    c.on("timeout", () => finish("TIMEOUT"));
    c.on("error", e => finish("ERR " + e.message));
  }});
}}
(async () => {{
  if (dropbearRunning()) return "ALREADY";
  logBoot("phoenix early-arm worker 81:53");
  const r1 = await sendSw(INSTALL_MSG, 10000, true);
  if (dropbearRunning()) {{
    logBoot("phoenix early-arm ok=" + r1);
    return "ARMED";
  }}
  logBoot("phoenix early-arm fallback 80:54+81:53 r1=" + r1);
  const ru = await sendSw(UNINSTALL_MSG, 10000, false);
  const r2 = await sendSw(INSTALL_MSG, 10000, true);
  logBoot("phoenix early-arm fallback done ru=" + ru + " r2=" + r2);
  return dropbearRunning() ? "ARMED" : "DEFER";
}})().then(res => {{
  if (parentPort) parentPort.postMessage(res);
}}).catch(e => {{
  logBoot("phoenix early-arm err=" + e);
  if (parentPort) parentPort.postMessage("ERR");
}});
'''
    worker_literal = json.dumps(worker_body)
    snippet = f'''{PHOENIX_EARLY_ARM_BEGIN}
;(function alvidaaEarlyArm() {{
  try {{
    const fs = require("fs");
    function up() {{
      try {{ return fs.readFileSync("/proc/uptime", "utf8").trim().split(/\\s+/)[0]; }} catch (e) {{ return "?"; }}
    }}
    function logBoot(msg) {{
      try {{ fs.appendFileSync("/tmp/re_sshd_boot.log", new Date().toISOString() + " " + msg + " up=" + up() + "\\n"); }} catch (e) {{}}
    }}
    function dropbearRunning() {{
      try {{
        const lines = fs.readFileSync("/proc/net/tcp", "utf8").split("\\n");
        for (let i = 0; i < lines.length; i++) {{
          const f = lines[i].trim().split(/\\s+/);
          if (f.length >= 10 && f[1] && f[1].split(":")[1] === "{port_hex}" && f[3] === "0A") return true;
        }}
      }} catch (e) {{}}
      return false;
    }}
    if (dropbearRunning()) return;
    logBoot("phoenix early-arm spawn");
    const workerCode = {worker_literal};
    try {{
      const {{ Worker }} = require("worker_threads");
      const w = new Worker(workerCode, {{ eval: true }});
      if (w.unref) w.unref();
      globalThis.__alvidaaArmPromise = new Promise((resolve) => {{
        let settled = false;
        const done = (v) => {{ if (!settled) {{ settled = true; resolve(v); }} }};
        w.on("message", done);
        w.on("error", () => done("ERR"));
        w.on("exit", () => done("EXIT"));
      }});
      return;
    }} catch (we) {{
      logBoot("phoenix early-arm worker unavailable: " + we);
    }}
    globalThis.__alvidaaArmPromise = new Promise((resolve) => {{
      setImmediate(() => {{
        try {{ (new Function("require", workerCode))(require); }} catch (e) {{}}
        resolve("INLINE");
      }});
    }});
  }} catch (e) {{}}
}})();
{PHOENIX_EARLY_ARM_END}
'''
    m_strict = re.match(r'^(\s*[\'"]use strict[\'"];?\s*\r?\n)', text)
    if m_strict:
        updated = text[:m_strict.end()] + snippet + text[m_strict.end():]
    else:
        updated = snippet + text
    return updated.encode('utf-8')


def render_boot_curtain_snippet(curtain_sec: int = DEFAULT_CURTAIN_SEC) -> str:
    if curtain_sec < 5 or curtain_sec > 120:
        raise ValueError('curtain_sec must be between 5 and 120')
    return f'''{BOOT_CURTAIN_BEGIN}
;(function (root) {{
  "use strict";
  var original = root._V_M_ && root._V_M_.launcher;
  if (typeof original !== "function") return;
  var wrapped = null;
  var STYLE_ID = "alvidaa-boot-splash-css";
  var SPLASH_CSS =
    "@keyframes alvidaa-splash-in {{ from {{ opacity: 0; transform: translateY(10px) scale(0.985); }} to {{ opacity: 1; transform: translateY(0) scale(1); }} }} " +
    "@keyframes alvidaa-splash-breathe {{ 0%, 100% {{ opacity: 0.78; }} 50% {{ opacity: 1; }} }} " +
    "@keyframes alvidaa-splash-bar {{ 0% {{ transform: translateX(-96px); }} 100% {{ transform: translateX(228px); }} }}";
  function mountStyle() {{
    try {{
      var doc = root.document;
      if (!doc || doc.getElementById(STYLE_ID)) return;
      var el = doc.createElement("style");
      el.id = STYLE_ID;
      el.type = "text/css";
      el.appendChild(doc.createTextNode(SPLASH_CSS));
      (doc.head || doc.documentElement || doc.body).appendChild(el);
    }} catch (e) {{}}
  }}
  function unmountStyle() {{
    try {{
      var doc = root.document;
      var el = doc && doc.getElementById(STYLE_ID);
      if (el && el.parentNode) el.parentNode.removeChild(el);
    }} catch (e) {{}}
  }}
  function getUptime() {{
    try {{
      var u = Number(root._V_SDK_.biz.system.getLinuxUpTime());
      if (u > 0) return u;
    }} catch (e) {{}}
    return -1;
  }}
  root._V_M_.launcher = function () {{
    if (wrapped) return wrapped;
    var stock = original();
    var route = stock && stock.route && stock.route.filter(function (r) {{ return r.path === "/Launcher"; }})[0];
    if (!route) {{ wrapped = stock; return stock; }}
    var stockFactory = route.component;
    route.component = function () {{
      var u = getUptime();
      if (u >= {curtain_sec}) return stockFactory();
      var delayMs = u >= 0 ? Math.max(2000, Math.round(({curtain_sec} - u) * 1000)) : 20000;
      return Promise.resolve({{
        name: "Launcher",
        data: function () {{ return {{ stockComp: null }}; }},
        mounted: function () {{
          var vm = this;
          mountStyle();
          this._alvidaaTimer = setTimeout(function () {{
            Promise.resolve(stockFactory()).then(function (m) {{
              unmountStyle();
              vm.stockComp = (m && m.default) ? m.default : m;
            }});
          }}, delayMs);
        }},
        beforeDestroy: function () {{
          if (this._alvidaaTimer) {{ clearTimeout(this._alvidaaTimer); this._alvidaaTimer = null; }}
          unmountStyle();
        }},
        render: function (h) {{
          if (this.stockComp) return h(this.stockComp);
          return h("div", {{
            style: {{
              position: "fixed", left: "0", top: "0",
              width: "1920px", height: "1080px",
              backgroundColor: "#000000", zIndex: "99999",
              display: "flex", flexDirection: "column",
              alignItems: "center", justifyContent: "center"
            }}
          }}, [
            h("div", {{
              style: {{
                display: "flex", flexDirection: "column",
                alignItems: "center", justifyContent: "center",
                animation: "alvidaa-splash-in 0.55s ease-out forwards"
              }}
            }}, [
              h("div", {{
                style: {{
                  color: "#f4f6fa",
                  fontFamily: "sans-serif",
                  fontSize: "92px",
                  fontWeight: "300",
                  letterSpacing: "14px",
                  paddingLeft: "14px",
                  animation: "alvidaa-splash-breathe 2.8s ease-in-out infinite"
                }}
              }}, "alvidaa"),
              h("div", {{
                style: {{
                  marginTop: "34px",
                  width: "220px",
                  height: "4px",
                  borderRadius: "2px",
                  backgroundColor: "rgba(255,255,255,0.12)",
                  overflow: "hidden"
                }}
              }}, [
                h("div", {{
                  style: {{
                    width: "88px",
                    height: "4px",
                    borderRadius: "2px",
                    backgroundImage: "linear-gradient(90deg, #3b82f6, #60a5fa, #93c5fd)",
                    boxShadow: "0 0 12px rgba(96,165,250,0.45)",
                    animation: "alvidaa-splash-bar 1.45s ease-in-out infinite"
                  }}
                }})
              ])
            ])
          ]);
        }}
      }});
    }};
    wrapped = stock;
    return stock;
  }};
}}(self));
{BOOT_CURTAIN_END}
'''


def transform_launcher_boot_curtain(raw: bytes, curtain_sec: int = DEFAULT_CURTAIN_SEC) -> bytes | None:
    """Wrap stock hisenseUI /Launcher route with an animated alvidaa boot splash while uptime < curtain_sec."""
    text = raw.decode('utf-8')
    snippet = render_boot_curtain_snippet(curtain_sec).strip()
    if BOOT_CURTAIN_BEGIN in text and BOOT_CURTAIN_END in text:
        i = text.index(BOOT_CURTAIN_BEGIN)
        j = text.index(BOOT_CURTAIN_END, i) + len(BOOT_CURTAIN_END)
        if text[i:j] == snippet:
            return None
        return (text[:i] + snippet + text[j:]).encode('utf-8')
    if 'var original = root._V_M_ && root._V_M_.launcher;' in text:
        return None
    return (text.rstrip('\n') + '\n' + snippet + '\n').encode('utf-8')


# --- Target filesystem backends (offline local-root vs SSH) ---

def rollback_components(guard, paths: list[str]) -> list[str]:
    components = {'/'}
    for path in paths:
        if path.startswith('//') or guard.assert_allowed(path) != path:
            raise RuntimeError('Noncanonical rollback path; manual recovery required')
        while path != '/':
            components.add(path)
            path = posixpath.dirname(path)
    return sorted(components, key=lambda p: (p.count('/'), p))


class LocalRootBackend:
    """Maps TV absolute paths under a local root directory for offline staging & tests."""

    def __init__(self, local_root: Path, guard: NeverTouchGuard) -> None:
        self.root = local_root.resolve()
        self.guard = guard

    def _host_path(self, tv_path: str, for_write: bool) -> Path:
        norm = self.guard.assert_allowed(tv_path) if for_write else self.guard.normalize_tv_path(tv_path)
        rel = norm.lstrip('/')
        resolved = (self.root / rel).resolve()
        if resolved != self.root and self.root not in resolved.parents:
            raise NeverTouchError(f'Path escaped local_root: {tv_path!r}')
        return resolved

    def check_rollback_paths(self, paths: list[str], *, sticky_leaf: str = '', vendor_file: str = '',
                             vendor_tree_file: str = '') -> None:
        for path in rollback_components(self.guard, paths):
            try:
                st = (self.root / path.lstrip('/')).lstat()
            except FileNotFoundError:
                continue
            if path == vendor_file and stat.S_ISREG(st.st_mode) and st.st_nlink == 1:
                continue
            if vendor_tree_file:
                if path == vendor_tree_file and stat.S_ISREG(st.st_mode) and st.st_nlink == 1:
                    continue
                if (vendor_tree_file.startswith(path.rstrip('/') + '/')
                        and stat.S_ISDIR(st.st_mode) and not (st.st_mode & 0o002)):
                    continue
            if (not (stat.S_ISDIR(st.st_mode) or stat.S_ISREG(st.st_mode) and st.st_nlink == 1)
                    or st.st_uid != os.geteuid() or (st.st_mode & 0o022 and not (
                        path == sticky_leaf and stat.S_ISDIR(st.st_mode) and st.st_mode & stat.S_ISVTX))):
                raise RuntimeError(f'Untrusted rollback path {path}; manual recovery required')

    def dir_immutable(self, path: str, *, supervisor_path: str | None = None) -> bool | None:
        _ = (path, supervisor_path)
        return None  # Offline staging has no vendor mount root to protect against.

    def set_dir_immutable(self, path: str, on: bool, *, supervisor_path: str | None = None) -> bool:
        _ = (path, on, supervisor_path)
        return False

    def create_stage(self, path: str, *, trial: bool = False) -> str:
        parent, leaf = posixpath.split(self.guard.assert_allowed(path))
        self.check_rollback_paths([parent], sticky_leaf=parent if trial else '')
        stage = self._host_path(parent, for_write=True) / leaf
        stage.mkdir(mode=0o700, parents=True, exist_ok=False)
        st = stage.lstat()
        return f'{st.st_dev}:{st.st_ino}'

    def is_real_dir(self, path: str) -> bool:
        return stat.S_ISDIR((self.root / path.lstrip('/')).lstat().st_mode)

    def read_prefs(self, path: str) -> bytes | None:
        # State belongs to the UI; its file names are not privileged references.
        try:
            with os.fdopen(os.open(self.root / path.lstrip('/'), os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), 'rb') as f:
                st = os.fstat(f.fileno())
                if not stat.S_ISREG(st.st_mode) or st.st_nlink != 1 or st.st_uid != os.geteuid():
                    raise RuntimeError('Untrusted preferences file; manual recovery required')
                if st.st_size > 1048576:
                    raise RuntimeError('Oversized preferences; manual recovery required')
                data = f.read(1048577)
                if len(data) != st.st_size:
                    raise RuntimeError('Preferences changed; manual recovery required')
                return data
        except FileNotFoundError:
            return None
        except OSError as exc:
            raise RuntimeError('Cannot safely read preferences; manual recovery required') from exc

    def exists(self, tv_path: str) -> bool:
        return self._host_path(tv_path, for_write=False).exists()

    def read_bytes(self, tv_path: str) -> bytes:
        return self._host_path(tv_path, for_write=False).read_bytes()

    def mkdir(self, tv_path: str, mode: int, owner: str | None = None) -> None:
        hp = self._host_path(tv_path, for_write=True)
        hp.mkdir(parents=True, exist_ok=True)
        os.chmod(hp, mode)
        _ = owner  # Non-root host tests do not chown.

    def stat_owner(self, tv_path: str) -> str | None:
        return None  # Offline staging cannot chown.

    def stat_mode(self, tv_path: str) -> int | None:
        hp = self._host_path(tv_path, for_write=False)
        if not hp.exists():
            return None
        return stat.S_IMODE(hp.stat().st_mode)

    def find_hotkey_config(self, apm_dir: str = '/usr/local/etc/apm') -> str | None:
        hp = self._host_path(apm_dir, for_write=False)
        if not hp.is_dir():
            return None
        base = apm_dir.rstrip('/')
        if (hp / 'application-config.ini').is_file():
            return f'{base}/application-config.ini'
        matches = sorted(
            p.name for p in hp.iterdir()
            if p.is_file() and re.fullmatch(r'application-config-[A-Za-z0-9._-]+\.ini', p.name)
        )
        return f'{base}/{matches[0]}' if matches else None

    def write_bytes(self, tv_path: str, data: bytes, mode: int, owner: str | None = None) -> None:
        hp = self._host_path(tv_path, for_write=True)
        hp.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=hp.parent, delete=False) as f:
            try:
                f.write(data)
                f.flush()
                os.fchmod(f.fileno(), mode)
                os.replace(f.name, hp)
            finally:
                Path(f.name).unlink(missing_ok=True)

    def sync(self) -> None:
        os.sync()

    def remove_file(self, tv_path: str) -> None:
        hp = self._host_path(tv_path, for_write=True)
        if hp.is_file() or hp.is_symlink():
            hp.unlink()

    def remove_tree(self, tv_path: str, *, expected_identity: str | None = None) -> None:
        hp = self._host_path(tv_path, for_write=True)
        if expected_identity is not None:
            st = (self.root / tv_path.lstrip('/')).lstat()
            if not stat.S_ISDIR(st.st_mode) or f'{st.st_dev}:{st.st_ino}' != expected_identity:
                raise RuntimeError('Trial directory identity changed; files retained')
        if hp.exists():
            shutil.rmtree(hp)

    def remove_empty_dirs(self, paths: list[str]) -> None:
        for path in paths:
            with contextlib.suppress(OSError):
                self._host_path(path, for_write=True).rmdir()

    def clear_dir_contents(self, tv_dir: str) -> None:
        hp = self._host_path(tv_dir, for_write=True)
        if not hp.is_dir():
            return
        for child in hp.iterdir():
            if child.is_dir() and not child.is_symlink():
                shutil.rmtree(child)
            else:
                child.unlink(missing_ok=True)

    def copy_tree(self, src: str, dst: str) -> None:
        shutil.copytree(self._host_path(src, for_write=False), self._host_path(dst, for_write=True), symlinks=True)

    def free_kib(self, path: str) -> int | None:
        return shutil.disk_usage(self._host_path(path, for_write=False)).free // 1024

    def tree_kib(self, path: str) -> int | None:
        root = self._host_path(path, for_write=False)
        return sum(f.lstat().st_size for f in root.rglob('*')) // 1024 + 1

    def run_supervisor_cmd(self, supervisor_tv_path: str, args: list[str]) -> dict:
        _ = (supervisor_tv_path, args)
        return {'skipped': True, 'reason': 'offline local-root backend'}

    def write_assets_tree(self, tv_assets_dir: str, assets: list[dict]) -> None:
        self.mkdir(tv_assets_dir, 0o755, '0:0')
        for a in assets:
            tv_path = f'{tv_assets_dir}/{a["rel"]}'
            self.write_bytes(tv_path, Path(a['src']).read_bytes(), 0o644)

    def list_subdirs(self, tv_dir: str) -> list[str]:
        hp = self._host_path(tv_dir, for_write=False)
        if not hp.is_dir() or hp.is_symlink():
            return []
        return sorted(
            p.name for p in hp.iterdir()
            if not p.name.startswith('.') and not p.is_symlink() and p.is_dir()
        )

    def write_app_tree(self, tv_app_dir: str, files: list[dict]) -> None:
        norm = self.guard.assert_allowed(tv_app_dir)
        parent = posixpath.dirname(norm)
        self.mkdir(parent, 0o755, '0:0')
        stage_tv = f'{parent}/.alvidaa-app-{secrets.token_hex(8)}'
        stage_hp = self._host_path(stage_tv, for_write=True)
        target_hp = self._host_path(norm, for_write=True)
        stage_hp.mkdir(mode=0o755, parents=True, exist_ok=False)
        try:
            for item in files:
                rel = item['rel']
                self.guard.assert_allowed(f'{norm}/{rel}')
                dst = stage_hp / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                os.chmod(dst.parent, 0o755)
                data = Path(item['src']).read_bytes()
                dst.write_bytes(data)
                os.chmod(dst, int(item['mode']))
            backup_hp = self._host_path(f'{parent}/.alvidaa-app-old-{secrets.token_hex(8)}', for_write=True)
            had_old = target_hp.exists()
            if had_old:
                os.replace(target_hp, backup_hp)
            try:
                os.replace(stage_hp, target_hp)
            except Exception:
                if had_old and backup_hp.exists() and not target_hp.exists():
                    os.replace(backup_hp, target_hp)
                raise
            if had_old and backup_hp.exists():
                shutil.rmtree(backup_hp)
        finally:
            if stage_hp.exists():
                shutil.rmtree(stage_hp)

    def run_ephemeral_trial(self, trial_dir: str, duration_s: int, first_frame_timeout_ms: int,
                            allow_reboot: bool = False) -> dict:
        _ = (trial_dir, duration_s, first_frame_timeout_ms)
        return {'skipped': True, 'reason': 'offline local-root backend'}


BUSYBOX = '/usr/local/bin/busybox'


def remote_applet(name: str) -> str:
    return (f'tv_{name}() {{ if command -v {name} >/dev/null; then {name} "$@"; '
            f'else {shlex.quote(BUSYBOX)} {name} "$@"; fi; }}; ')


def private_staging_dir(parent: str) -> str:
    path = posixpath.join(parent, '.alvidaa-' + secrets.token_hex(16))
    # Arm cleanup only after exclusive creation; never touch a colliding name.
    return (remote_applet('rmdir') + f'd={shlex.quote(path)}; umask 077; mkdir "$d" || exit 1; '
            "trap 'rc=$?; rm -f \"$d/file\" && tv_rmdir \"$d\" || exit 1; exit \"$rc\"' 0; "
            "trap 'exit 1' HUP INT TERM; ")


class SshBackend:
    """Executes checked commands on a live TV over key-only SSH (only with --execute)."""

    def __init__(self, host: str, port: int, key: Path, known_hosts: Path, guard: NeverTouchGuard) -> None:
        self.guard = guard
        self.path_warnings: set[str] = set()
        self.ssh_base = [
            'ssh',
            '-i', str(key),
            '-p', str(port),
            '-o', 'BatchMode=yes',
            '-o', 'IdentitiesOnly=yes',
            '-o', 'StrictHostKeyChecking=yes',
            '-o', f'UserKnownHostsFile={known_hosts}',
            '-o', 'ConnectTimeout=10',
            f'root@{host}',
        ]

    def _run(self, cmd: str, stdin_bytes: bytes | None = None, check: bool = True,
             timeout: int = 60) -> subprocess.CompletedProcess:
        return subprocess.run(
            self.ssh_base + [cmd],
            input=stdin_bytes,
            capture_output=True,
            check=check,
            timeout=timeout,
        )

    def check_rollback_paths(self, paths: list[str], *, sticky_leaf: str = '', vendor_file: str = '',
                             vendor_tree_file: str = '') -> None:
        # Check parents first. No less-privileged process can replace the next component.
        # vendor_file: the boot hook target. On P1015 it is the root-SSH package, owned by the
        # vendor's app user by design; require only a plain single-link file there, and warn.
        # vendor_tree_file: a vendor app/service JS/JSON file under /APPS (e.g. operation-ui or
        # phoenix) whose ancestor dirs are vendor-owned; forbid symlinks, hardlinks, and
        # world-writable ancestor dirs while allowing vendor UID ownership.
        names = ' '.join(shlex.quote(p) for p in rollback_components(self.guard, paths))
        vtf_check = ''
        if vendor_tree_file:
            vtf_q = shlex.quote(vendor_tree_file)
            vtf_check = (
                f'[ "$p" = {vtf_q} ] && [ -f "$p" ] && [ "$3" = 1 ] && continue; '
                f'case {vtf_q} in "$p"/*) [ -d "$p" ] && [ $((0$2 & 02)) = 0 ] && continue;; esac; '
            )
        # An ancestor can share the immutable root mount without being root-owned.
        # Require one unambiguous local ro:ro root mount; reject stacked roots.
        cmd = (remote_applet('stat') + 'ro_root() { count=0; while read -r id parent dev root point flags rest; do '
               '[ "$point" = / ] || continue; root_id=$id; count=$((count+1)); set -- $rest; '
               'while [ "$#" -gt 3 ] && [ "$1" != - ]; do shift; done; '
               '[ "$#" = 4 ] && [ "$1" = - ] && { [ "$2" = squashfs ] || [ "$2" = ext4 ] || [ "$2" = erofs ]; } || return 1; '
               'case ",$flags," in *,rw,*) return 1;; *,ro,*) :;; *) return 1;; esac; '
               'case ",$4," in *,rw,*) return 1;; *,ro,*) :;; *) return 1;; esac; '
               'done < /proc/self/mountinfo && [ "$count" = 1 ]; }; '
               # Owner decision (finding 151): the vendor's data partitions (/var/local, /APPS) are
               # world-writable at their mount root. Tolerate exactly that directory, with a warning;
               # everything below it must still be root-owned and not writable by others.
               'mount_root() { (exec 9<"$1" || exit 1; mid=; while read -r key value; do '
               '[ "$key" != mnt_id: ] || mid=$value; done < /proc/self/fdinfo/9; [ -n "$mid" ] || exit 1; '
               'while read -r id parent dev root point rest; do [ "$id" = "$mid" ] || continue; '
               '[ "$root" = / ] && [ "$point" = "$1" ]; exit $?; done < /proc/self/mountinfo; exit 1); }; '
               'set -f; for p in ' + names + '; do [ ! -L "$p" ] || exit 1; [ -e "$p" ] || continue; '
               'attrs=$(tv_stat -c "%u %a %h" "$p") || exit 1; set -- $attrs; [ "$#" = 3 ] || exit 1; '
               'if [ -d "$p" ] && ro_root; then (exec 9<"$p" || exit 1; '
               'while read -r key value; do [ "$key" != mnt_id: ] || { [ "$value" = "$root_id" ]; exit $?; }; '
               'done < /proc/self/fdinfo/9; exit 1) && continue; fi; '
               '{ [ "$1" = 0 ] && { [ $((0$2 & 022)) = 0 ] || '
               f'{{ [ "$p" = {shlex.quote(sticky_leaf)} ] && [ -d "$p" ] && [ $((0$2 & 01000)) != 0 ]; }}; }} && '
               '{ [ -d "$p" ] || { [ -f "$p" ] && [ "$3" = 1 ]; }; }; } && continue; '
               '[ "$p" != / ] && [ -d "$p" ] && mount_root "$p" && { echo "WARN $p"; continue; }; '
               f'[ "$p" = {shlex.quote(vendor_file)} ] && [ -f "$p" ] && [ "$3" = 1 ] && {{ echo "HOOK $p"; continue; }}; '
               + vtf_check +
               'exit 1; done')
        r = self._run(cmd, check=False)
        if r.returncode != 0:
            raise RuntimeError('Untrusted rollback path; keep files and recover manually')
        lines = r.stdout.decode('utf-8', 'replace').splitlines()
        vars(self).setdefault('path_warnings', set()).update(line[5:] for line in lines if line.startswith('WARN '))
        vars(self).setdefault('hook_warnings', set()).update(line[5:] for line in lines if line.startswith('HOOK '))

    def dir_immutable(self, path: str, *, supervisor_path: str | None = None) -> bool | None:
        norm = self.guard.normalize_tv_path(path)
        p = shlex.quote(norm)
        r = self._run(remote_applet('lsattr') + f'[ -d {p} ] && [ ! -L {p} ] || exit 3; flags=$(tv_lsattr -d {p}) || exit 3; '
                      'set -- $flags; case "$1" in *i*) echo yes;; *) echo no;; esac', check=False)
        if r.returncode == 0:
            parsed = {'yes': True, 'no': False}.get(r.stdout.decode('ascii', 'replace').strip())
            if parsed is not None:
                return parsed
        if supervisor_path and self.exists(supervisor_path):
            res = self.run_supervisor_cmd(supervisor_path, ['--dir-immutable', norm])
            data = res.get('json')
            if res.get('rc') == 0 and isinstance(data, dict) and data.get('supported') is True and isinstance(data.get('immutable'), bool):
                return data['immutable']
        return None

    def set_dir_immutable(self, path: str, on: bool, *, supervisor_path: str | None = None) -> bool:
        norm = self.guard.assert_allowed(path)
        p = shlex.quote(norm)
        r = self._run(remote_applet('chattr') + f'[ -d {p} ] && [ ! -L {p} ] && tv_chattr {"+i" if on else "-i"} {p}', check=False)
        if r.returncode == 0 and self.dir_immutable(norm, supervisor_path=supervisor_path) is on:
            return True
        if supervisor_path and self.exists(supervisor_path):
            res = self.run_supervisor_cmd(supervisor_path, ['--dir-immutable', norm, '--set', 'on' if on else 'off'])
            data = res.get('json')
            if res.get('rc') == 0 and isinstance(data, dict) and data.get('supported') is True:
                return data.get('immutable') is on
        return False

    def create_stage(self, path: str, *, trial: bool = False) -> str:
        p = self.guard.assert_allowed(path)
        parent = posixpath.dirname(p)
        self.check_rollback_paths([parent], sticky_leaf=parent if trial else '')
        q = shlex.quote(p)
        self._run(f'umask 022; mkdir -p {shlex.quote(parent)}')
        # A parent we just created inside a writable mount root could have been planted in the gap:
        # verify what is really there before putting anything in it.
        self.check_rollback_paths([parent], sticky_leaf=parent if trial else '')
        result = self._run(remote_applet('stat') + f'umask 077 && mkdir {q} && tv_stat -c "%d:%i" {q}')
        return result.stdout.decode('ascii').strip()

    def is_real_dir(self, path: str) -> bool:
        p = shlex.quote(self.guard.normalize_tv_path(path))
        return self._run(f'test ! -L {p} && test -d {p}', check=False).returncode == 0

    def read_prefs(self, path: str) -> bytes | None:
        state = posixpath.dirname(self.guard.normalize_tv_path(path))
        install = posixpath.dirname(state)
        args = [f'{install}/bin/alvidaa-supervisor', '--read-prefs', '--state', state] + _profile_args(install, self)
        r = self._run(shlex.join(args), check=False)
        if r.returncode == 3:
            return None
        if r.returncode != 0:
            raise RuntimeError('Cannot safely read preferences; files retained for manual recovery')
        return r.stdout

    def exists(self, tv_path: str) -> bool:
        norm = self.guard.normalize_tv_path(tv_path)
        r = self._run(f'test -e {shlex.quote(norm)}', check=False)
        if r.returncode not in (0, 1):
            raise RuntimeError(f'Cannot check existence of {norm}')
        return r.returncode == 0

    def read_bytes(self, tv_path: str) -> bytes:
        norm = self.guard.normalize_tv_path(tv_path)
        return self._run(f'cat {shlex.quote(norm)}').stdout

    def mkdir(self, tv_path: str, mode: int, owner: str | None = None) -> None:
        norm = self.guard.assert_allowed(tv_path)
        cmd = f'umask 022; mkdir -p {shlex.quote(norm)} && chmod {oct(mode)[2:]} {shlex.quote(norm)}'
        if owner:
            cmd += f' && chown {shlex.quote(owner)} {shlex.quote(norm)}'
        self._run(cmd)

    def stat_owner(self, tv_path: str) -> str | None:
        p = shlex.quote(self.guard.normalize_tv_path(tv_path))
        out = self._run(remote_applet('stat') + f'tv_stat -c "%u:%g" {p}', check=False).stdout.decode('ascii', 'replace').strip()
        return out if re.fullmatch(r'\d+:\d+', out) else None

    def stat_mode(self, tv_path: str) -> int | None:
        p = shlex.quote(self.guard.normalize_tv_path(tv_path))
        out = self._run(remote_applet('stat') + f'tv_stat -c "%a" {p}', check=False).stdout.decode('ascii', 'replace').strip()
        return int(out, 8) if re.fullmatch(r'[0-7]{3,4}', out) else None

    def find_hotkey_config(self, apm_dir: str = '/usr/local/etc/apm') -> str | None:
        norm = self.guard.normalize_tv_path(apm_dir).rstrip('/')
        q = shlex.quote(norm)
        cmd = (f'if [ -f {q}/application-config.ini ]; then echo {q}/application-config.ini; '
               f'else for f in {q}/application-config-*.ini; do [ -f "$f" ] && echo "$f" && break; done; fi')
        r = self._run(cmd, check=False)
        if r.returncode != 0:
            return None
        out = r.stdout.decode('utf-8', 'replace').strip()
        if out and out.startswith(norm + '/') and re.fullmatch(
            r'application-config(?:-[A-Za-z0-9._-]+)?\.ini', posixpath.basename(out)
        ):
            return out
        return None

    def write_bytes(self, tv_path: str, data: bytes, mode: int, owner: str | None = None) -> None:
        norm = self.guard.assert_allowed(tv_path)
        parent = posixpath.dirname(norm)
        self.guard.assert_allowed(parent)
        if owner is not None and not re.fullmatch(r'\d+:\d+', owner):
            raise RuntimeError(f'Invalid owner {owner!r}')
        chown = f'chown {owner} "$d/file" && ' if owner else ''
        cmd = (f'mkdir -p {shlex.quote(parent)} || exit 1; ' + private_staging_dir(parent) +
               remote_applet('stat') + f'cat > "$d/file" && [ "$(tv_stat -c %s "$d/file")" = {len(data)} ] && '
               f'chmod {mode:o} "$d/file" && {chown}[ ! -d {shlex.quote(norm)} ] && '
               f'mv -f "$d/file" {shlex.quote(norm)}')
        self._run(cmd, stdin_bytes=data)

    def write_assets_tree(self, tv_assets_dir: str, assets: list[dict]) -> None:
        norm = self.guard.assert_allowed(tv_assets_dir)
        buf = io.BytesIO()
        with tarfile.open(fileobj=buf, mode='w') as tf:
            for a in assets:
                self.guard.assert_allowed(f'{norm}/{a["rel"]}')
                data = Path(a['src']).read_bytes()
                if sha256_bytes(data) != a['sha256']:
                    raise RuntimeError(f'Asset changed during staging: {a["src"]}')
                ti = tarfile.TarInfo(name=a['rel'])
                ti.size = len(data)
                ti.mode = 0o644
                ti.uid = 0
                ti.gid = 0
                ti.uname = 'root'
                ti.gname = 'root'
                tf.addfile(ti, io.BytesIO(data))
        q = shlex.quote(norm)
        cmd = f'mkdir -p {q} && tar -C {q} -xf - && chown -R 0:0 {q} && chmod 755 {q}'
        self._run(cmd, stdin_bytes=buf.getvalue(), timeout=120)

    def list_subdirs(self, tv_dir: str) -> list[str]:
        norm = self.guard.normalize_tv_path(tv_dir).rstrip('/')
        q = shlex.quote(norm)
        cmd = (
            f'if [ -d {q} ] && [ ! -L {q} ]; then '
            f'for d in {q}/*; do '
            '[ -d "$d" ] && [ ! -L "$d" ] && printf "%s\\n" "${d##*/}"; '
            'done; fi'
        )
        r = self._run(cmd, check=False)
        if r.returncode != 0:
            return []
        names = [line.strip() for line in r.stdout.decode('utf-8', 'replace').splitlines() if line.strip()]
        return sorted(n for n in names if not n.startswith('.'))

    def write_app_tree(self, tv_app_dir: str, files: list[dict]) -> None:
        norm = self.guard.assert_allowed(tv_app_dir)
        parent = posixpath.dirname(norm)
        self.guard.assert_allowed(parent)
        tar_bytes = native_app_pkg.build_app_tree_tar_bytes(files, guard=self.guard, tv_app_dir=norm)
        token = secrets.token_hex(8)
        stage = f'{parent}/.alvidaa-app-{token}'
        backup = f'{parent}/.alvidaa-app-old-{token}'
        q_parent = shlex.quote(parent)
        q_stage = shlex.quote(stage)
        q_backup = shlex.quote(backup)
        q_dst = shlex.quote(norm)
        cmd = remote_applet('tar') + (
            f'set -e; umask 022; '
            f'parent={q_parent}; stage={q_stage}; backup={q_backup}; dst={q_dst}; '
            f'mkdir -p "$parent" && mkdir "$stage"; '
            f'trap \'rm -rf "$stage"\' EXIT; '
            f'tv_tar -C "$stage" -xf - && chown -R 0:0 "$stage" && chmod 755 "$stage"; '
            f'had_old=0; if [ -e "$dst" ]; then mv "$dst" "$backup"; had_old=1; fi; '
            f'if mv "$stage" "$dst"; then '
            f'  trap - EXIT; [ "$had_old" = 1 ] && rm -rf "$backup" || true; '
            f'else '
            f'  [ "$had_old" = 1 ] && [ ! -e "$dst" ] && mv "$backup" "$dst" || true; exit 1; '
            f'fi'
        )
        self._run(cmd, stdin_bytes=tar_bytes, timeout=180)

    def sync(self) -> None:
        self._run(remote_applet('sync') + 'tv_sync')

    def remove_file(self, tv_path: str) -> None:
        norm = self.guard.assert_allowed(tv_path)
        self._run(f'rm -f {shlex.quote(norm)}')

    def remove_tree(self, tv_path: str, *, expected_identity: str | None = None) -> None:
        norm = self.guard.assert_allowed(tv_path)
        if norm in ('/', '/var', '/var/local', '/var/local/alvidaa', '/APPS', '/APPS/alvidaa', '/dev', '/dev/shm'):  # noqa: S108
            raise NeverTouchError(f'Refusing broad recursive delete of {norm}')
        q = shlex.quote(norm)
        verify = '' if expected_identity is None else (
            remote_applet('stat') + f'[ ! -L {q} ] && [ -d {q} ] && '
            f'id=$(tv_stat -c "%d:%i" {q}) && [ "$id" = {shlex.quote(expected_identity)} ] || exit 1; ')
        self._run(verify + f'rm -rf {q}')

    def remove_empty_dirs(self, paths: list[str]) -> None:
        dirs = ' '.join(shlex.quote(self.guard.assert_allowed(path)) for path in paths)
        self._run(remote_applet('rmdir') + f'for d in {dirs}; do '
                  '[ -d "$d" ] && [ ! -L "$d" ] && tv_rmdir "$d" 2>/dev/null; done; true', check=False)

    def clear_dir_contents(self, tv_dir: str) -> None:
        norm = self.guard.assert_allowed(tv_dir)
        if norm in ('/', '/var', '/var/local', '/APPS', '/dev', '/dev/shm'):  # noqa: S108
            raise NeverTouchError(f'Refusing broad directory clear of {norm}')
        q = shlex.quote(norm)
        self._run(f'[ -d {q} ] && [ ! -L {q} ] && rm -rf {q}/* 2>/dev/null; true', check=False)

    def _first_kib(self, applet: str, args: str, path: str, column: int) -> int | None:
        r = self._run(remote_applet(applet) + f'tv_{applet} {args} {shlex.quote(self.guard.normalize_tv_path(path))}',
                      check=False)
        lines = r.stdout.decode('ascii', 'replace').strip().splitlines()
        fields = lines[-1].split() if r.returncode == 0 and lines else []
        return int(fields[column]) if len(fields) > column and fields[column].isdigit() else None

    def free_kib(self, path: str) -> int | None:
        return self._first_kib('df', '-k', path, 3)

    def tree_kib(self, path: str) -> int | None:
        return self._first_kib('du', '-sk', path, 0)

    def copy_tree(self, src: str, dst: str) -> None:
        """Copy one directory to a new place (possibly another filesystem); never onto an existing entry."""
        norm = self.guard.assert_allowed(dst)
        stage = f'{posixpath.dirname(norm)}/.alvidaa-move-{secrets.token_hex(8)}'
        self._run(
            remote_applet('tar') +
            f'set -e; umask 022; src={shlex.quote(self.guard.normalize_tv_path(src))}; '
            f'dst={shlex.quote(norm)}; stage={shlex.quote(stage)}; '
            '[ -d "$src" ] && [ ! -L "$src" ] && [ ! -e "$dst" ] && [ ! -L "$dst" ] || exit 1; mkdir "$stage"; '
            'trap \'rm -rf "$stage" "$stage.failed"\' EXIT; '
            # sh has no pipefail: a failed read leaves a marker, so a short copy is never moved into place.
            '(cd "$src" && tv_tar -cf - . || : > "$stage.failed") | tv_tar -C "$stage" -xf -; '
            '[ ! -e "$stage.failed" ] || exit 1; '
            'chown -R 0:0 "$stage"; chmod 755 "$stage"; mv "$stage" "$dst"; trap - EXIT',
            timeout=180)

    def run_supervisor_cmd(self, supervisor_tv_path: str, args: list[str]) -> dict:
        norm = self.guard.normalize_tv_path(supervisor_tv_path)
        quoted = ' '.join(shlex.quote(a) for a in [norm] + args)
        r = self._run(quoted, check=False)
        out = r.stdout.decode('utf-8', errors='replace').strip()
        try:
            return {'rc': r.returncode, 'json': json.loads(out.splitlines()[-1]) if out else None}
        except json.JSONDecodeError:
            return {'rc': r.returncode, 'stdout': out, 'stderr': r.stderr.decode('utf-8', errors='replace')}

    def run_ephemeral_trial(self, trial_dir: str, duration_s: int, first_frame_timeout_ms: int,
                            allow_reboot: bool = False) -> dict:
        norm = self.guard.assert_allowed(trial_dir)
        q = shlex.quote(norm)
        script = (
            f'set -u; ROOT={q}; '
            '"$ROOT/bin/alvidaa-supervisor" --run '
            '--profile "$ROOT/model-profile.json" '
            '--ui "$ROOT/bin/alvidaa-ui" '
            '--assets "$ROOT/assets" '
            '--state "$ROOT/state" '
            '--boot-state "$ROOT/boot-state" '
            '--stop-file "$ROOT/stop" '
            '--pid-file "$ROOT/runtime/supervisor.pid" '
            f'--first-frame-timeout-ms {int(first_frame_timeout_ms)} '
            f'--trial-seconds {int(duration_s)} --trial-wrapper-pid "$$" '
            f'{"--allow-reboot " if allow_reboot else ""}'
            '>"$ROOT/run.log" 2>&1 & '
            'SUP_PID=$!; '
            'wait "$SUP_PID"; SUP_RC=$?; '
            'echo "__ALVIDAA_RC__=$SUP_RC"; '
            'echo "__ALVIDAA_STATUS__"; '
            '"$ROOT/bin/alvidaa-supervisor" --status --profile "$ROOT/model-profile.json" '
            '--ui "$ROOT/bin/alvidaa-ui" --boot-state "$ROOT/boot-state" --pid-file "$ROOT/runtime/supervisor.pid" || exit 1; '
            'echo "__ALVIDAA_LOG__"; '
            'cat "$ROOT/run.log"'
        )
        r = self._run(script, check=False, timeout=max(90, int(duration_s) + 60))
        raw = r.stdout.decode('utf-8', errors='replace')
        if allow_reboot and r.returncode == 255:
            # Reboot-restore cuts SSH before the post-trial tail runs; leave the stage for inspection.
            return {
                'supervisorRc': None,
                'sshDisconnected': True,
                'sshRc': r.returncode,
                'firstFrame': False,
                'events': [],
                'rawLogLines': [],
                'postRestoreStatus': None,
                'stderr': r.stderr.decode('utf-8', errors='replace').strip(),
            }
        r.check_returncode()  # SSH loss is not a supervisor exit receipt.
        sup_rc = None
        status_json = None
        events = []
        raw_log_lines = []
        section = 'pre'
        for line in raw.splitlines():
            if line.startswith('__ALVIDAA_RC__='):
                with contextlib.suppress(ValueError):
                    sup_rc = int(line.split('=', 1)[1].strip())
                continue
            if line == '__ALVIDAA_STATUS__':
                section = 'status'
                continue
            if line == '__ALVIDAA_LOG__':
                section = 'log'
                continue
            if section == 'status' and line.strip():
                with contextlib.suppress(json.JSONDecodeError):
                    status_json = json.loads(line.strip())
            elif section == 'log' and line.strip():
                raw_log_lines.append(line.strip())
                with contextlib.suppress(json.JSONDecodeError):
                    events.append(json.loads(line.strip()))
        first_frame = any(ev.get('stage') == 'first-frame' for ev in events if isinstance(ev, dict))
        return {
            'supervisorRc': sup_rc,
            'firstFrame': first_frame,
            'events': events,
            'rawLogLines': raw_log_lines if not events else [],
            'postRestoreStatus': status_json,
            'stderr': r.stderr.decode('utf-8', errors='replace').strip(),
        }


_SU_NO_FALLBACK_MARKERS = (
    'refused the token',
    'no token file',
    'cannot use the token file',
    'refusing to read',
    'refusing to write',
    'never-touch',
    'not a regular file',
    'over the ',
    'cannot read',
    'cannot send',
    'the command lane closed',
    'bad reply',
    'bad exit status',
    'bad length',
    'push failed',
)

_SU_PRE_SEND_MARKERS = (
    'cannot connect to ',
    'no address for ',
    'the lane stayed asleep after the wake knock',
    'wake knock failed:',
    'the lane did not ask for a token',
)


def _is_su_transport_error(stderr_text: str) -> bool:
    return stderr_text.lstrip().startswith('vidaa-su:')


def _is_pre_send_cmd_failure(stderr_text: str) -> bool:
    """True only when vidaa-su failed strictly before transmitting the request."""
    if not _is_su_transport_error(stderr_text):
        return False
    low = stderr_text.lower()
    if any(m in low for m in _SU_NO_FALLBACK_MARKERS):
        return False
    return any(m in low for m in _SU_PRE_SEND_MARKERS)


def _sent_failure(detail: str) -> RuntimeError:
    if 'after the request was sent' in detail:
        return RuntimeError(detail)
    return RuntimeError(
        f'the command lane failed after the request was sent ({detail}) '
        '- the TV may have acted on it already, so it is not repeated here'
    )


def _read_su_token(token_file: Path | None) -> bytes:
    path = token_file or (Path.home() / '.config' / 'vidaa-su' / 'token')
    try:
        text = path.read_text(encoding='utf-8').strip()
    except OSError as exc:
        raise RuntimeError(
            f'no token for the root lane ({path}): put one at ~/.config/vidaa-su/token'
        ) from exc
    if not re.fullmatch(r'[0-9a-fA-F]+', text) or len(text) < 32:
        raise RuntimeError(f'invalid token format in {path}')
    return bytes.fromhex(text)


def _su_auth_answer(key: bytes, challenge: str, context: str = 'vidaa-su-v1') -> str:
    return hmac.new(key, f'{context} {challenge}'.encode('utf-8'), hashlib.sha256).hexdigest()


def _su_wake_knock(host: str, wake_port: int, key: bytes) -> bool:
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    except OSError:
        return False
    try:
        sock.settimeout(5.0)
        sock.sendto(b'WAKE-REQ\n', (host, wake_port))
        data, _ = sock.recvfrom(1024)
        text = data.decode('utf-8', 'replace').strip()
        if not text.startswith('WAKE-NONCE '):
            return False
        nonce = text[len('WAKE-NONCE '):].strip()
        mac = _su_auth_answer(key, nonce, context='vidaa-su-wake')
        sock.sendto(f'WAKE {nonce} {mac}\n'.encode('utf-8'), (host, wake_port))
        reply, _ = sock.recvfrom(1024)
        return reply.decode('utf-8', 'replace').strip().startswith('WAKE-OK')
    except OSError:
        return False
    finally:
        with contextlib.suppress(OSError):
            sock.close()


def _su_authenticate_stream(sock: socket.socket, key: bytes) -> bytes:
    """Complete CHALLENGE/AUTH/AUTHOK handshake matching root-channel.cjs and vidaa-su."""
    buf = b''
    stage = 0
    sock.settimeout(15.0)
    while True:
        if b'\n' in buf:
            line_bytes, buf = buf.split(b'\n', 1)
            line = line_bytes.decode('utf-8', 'replace').strip()
            if stage == 0:
                if not line.startswith('CHALLENGE '):
                    raise RuntimeError(f'the lane did not ask for a token: {line}')
                nonce = line[len('CHALLENGE '):].strip()
                answer = _su_auth_answer(key, nonce)
                sock.sendall(f'AUTH {answer}\n'.encode('utf-8'))
                stage = 1
                continue
            if line != 'AUTHOK':
                raise RuntimeError(f'the lane refused the token: {line}')
            return buf
        chunk = sock.recv(4096)
        if not chunk:
            raise RuntimeError('the lane closed during the token handshake')
        buf += chunk


def _su_frame_command(command: str, tok: str, stdin_path: str | None = None) -> str:
    """Frame command for the interactive shell lane with two-half markers (matches root-channel.cjs)."""
    out_file = f'/tmp/alvidaa-rc-{tok}'  # noqa: S108
    status_file = f'{out_file}-s'
    begin = f"printf '%s%s\\n' '===BEGIN' '{tok}==='"
    status_mark = f"printf '%s%s\\n' '===STATUS' '{tok}==='"
    end = f"printf '%s%s\\n' '===END' '{tok}==='"
    encoded = base64.b64encode(command.encode('utf-8')).decode('ascii')
    run = f"eval \"$(printf '%s' '{encoded}' | base64 -d)\""
    body = f'{{ base64 -d < {stdin_path} | {{ {run} ; }} ; }}' if stdin_path else f'{{ {run} ; }}'
    cleanup = f'rm -f {out_file} {status_file}' + (f' {stdin_path}' if stdin_path else '')
    return (
        f'{body} > {out_file} 2>&1 ; echo $? > {status_file}'
        f' ; {begin} ; cat {out_file}'
        f' ; {status_mark} ; cat {status_file}'
        f' ; {end} ; {cleanup}'
    )


def _su_parse_framed(buffer: str, begin: str, status_mark: str, end: str) -> tuple[int, str]:
    idx_begin = buffer.find(begin)
    idx_status = buffer.find(status_mark)
    idx_end = buffer.find(end)
    output = ''
    if idx_begin >= 0:
        stop = idx_status if idx_status > idx_begin else idx_end
        output = buffer[idx_begin + len(begin):stop]
        if output.startswith('\r\n'):
            output = output[2:]
        elif output.startswith('\n') or output.startswith('\r'):
            output = output[1:]
    status = 0
    if idx_status >= 0:
        rest = buffer[idx_status + len(status_mark):idx_end]
        m = re.search(r'\d+', rest)
        if m:
            status = int(m.group(0))
    return status, output


class VidaaSuBackend(SshBackend):
    """Executes checked commands on an SSH-free rooted TV over vidaa-su (only with --execute).

    Prefers the adb-shaped command lane (vidaa-su --host <host> --cmd-port <port>).
    Falls back to the interactive shell lane (TCP --su-shell-port) ONLY when the command
    lane failed strictly before transmitting the request — never executing a command twice.
    """

    def __init__(
        self,
        host: str,
        guard: NeverTouchGuard,
        *,
        su_bin: str = DEFAULT_SU_BIN,
        cmd_port: int = DEFAULT_SU_CMD_PORT,
        shell_port: int = DEFAULT_SU_SHELL_PORT,
        wake_port: int = DEFAULT_SU_WAKE_PORT,
        token_file: Path | None = None,
    ) -> None:
        self.host = host
        self.guard = guard
        self.su_bin = su_bin
        self.cmd_port = int(cmd_port)
        self.shell_port = int(shell_port)
        self.wake_port = int(wake_port)
        self.token_file = token_file
        self.path_warnings: set[str] = set()
        self.hook_warnings: set[str] = set()

    def transport_info(self) -> dict:
        return {
            'transport': 'su',
            'host': self.host,
            'suBin': self.su_bin,
            'cmdPort': self.cmd_port,
            'shellPort': self.shell_port,
        }

    def _su_cmd_base(self) -> list[str]:
        cmd = [self.su_bin, '--host', self.host, '--cmd-port', str(self.cmd_port)]
        if self.token_file is not None:
            cmd.extend(['--token-file', str(self.token_file)])
        return cmd

    def _run_su_cli(self, sub_args: list[str], *, timeout: int = 60) -> subprocess.CompletedProcess:
        argv = self._su_cmd_base() + sub_args
        return subprocess.run(argv, capture_output=True, timeout=timeout)

    def _shell_run_once(self, command: str, timeout: int, stdin_path: str | None = None) -> tuple[int, str, bool]:
        """Returns (rc, output, asleep_flag)."""
        key = _read_su_token(self.token_file)
        tok = secrets.token_hex(6)
        begin = f'===BEGIN{tok}==='
        status_mark = f'===STATUS{tok}==='
        end = f'===END{tok}==='
        try:
            sock = socket.create_connection((self.host, self.shell_port), timeout=SU_CONNECT_TIMEOUT_S)
        except OSError as exc:
            raise ConnectionRefusedError(
                f'the shell lane did not answer on {self.host}:{self.shell_port}: {exc}'
            ) from exc
        try:
            leftover = _su_authenticate_stream(sock, key)
            sock.settimeout(float(timeout))
            sock.sendall((_su_frame_command(command, tok, stdin_path=stdin_path) + '\n').encode('utf-8'))
            buf = leftover.decode('utf-8', 'replace')
            while end not in buf:
                chunk = sock.recv(8192)
                if not chunk:
                    if begin in buf:
                        idx_b = buf.find(begin)
                        idx_s = buf.find(status_mark)
                        stop = idx_s if idx_s > idx_b else len(buf)
                        out = buf[idx_b + len(begin):stop]
                        if out.startswith('\r\n'):
                            out = out[2:]
                        elif out.startswith('\n') or out.startswith('\r'):
                            out = out[1:]
                        return 0, out, False
                    raise RuntimeError('root channel closed before the command finished')
                buf += chunk.decode('utf-8', 'replace')
            rc, out = _su_parse_framed(buf, begin, status_mark, end)
            return rc, out, False
        finally:
            with contextlib.suppress(OSError):
                sock.close()

    def _shell_run(self, command: str, timeout: int = 120, stdin_path: str | None = None) -> tuple[int, str]:
        last_exc: Exception | None = None
        for attempt in range(5):
            try:
                rc, out, _ = self._shell_run_once(command, timeout=timeout, stdin_path=stdin_path)
                return rc, out
            except ConnectionRefusedError as exc:
                last_exc = exc
                if attempt == 4:
                    break
                key = _read_su_token(self.token_file)
                _su_wake_knock(self.host, self.wake_port, key)
                time.sleep(1.5)
        assert last_exc is not None
        raise last_exc

    def _shell_upload_b64_to(self, remote_b64: str, data: bytes, timeout: int = 120) -> None:
        encoded = base64.b64encode(data).decode('ascii')
        rc, out = self._shell_run(f'rm -f {shlex.quote(remote_b64)} && : > {shlex.quote(remote_b64)}', timeout=timeout)
        if rc != 0:
            raise RuntimeError(f'shell upload init failed (status {rc}): {out}')
        for i in range(0, len(encoded), SU_SHELL_CHUNK_BYTES):
            piece = encoded[i:i + SU_SHELL_CHUNK_BYTES]
            rc, out = self._shell_run(
                f"printf '%s' '{piece}' >> {shlex.quote(remote_b64)}",
                timeout=timeout,
            )
            if rc != 0:
                raise RuntimeError(f'shell upload chunk failed (status {rc}): {out}')

    def _shell_write_file(self, norm: str, data: bytes, mode: int, owner: str | None = None,
                          timeout: int = 120) -> None:
        norm = self.guard.assert_allowed(norm)
        parent = posixpath.dirname(norm)
        self.guard.assert_allowed(parent)
        tok = secrets.token_hex(6)
        temp_base = f'/tmp/alvidaa-upload-{tok}'  # noqa: S108
        temp_b64 = f'{temp_base}.b64'
        self._shell_upload_b64_to(temp_b64, data, timeout=timeout)
        chown = f'chown {owner} {shlex.quote(temp_base)} && ' if owner else ''
        commit = (
            remote_applet('stat')
            + f'mkdir -p {shlex.quote(parent)}'
            + f' && base64 -d {shlex.quote(temp_b64)} > {shlex.quote(temp_base)}'
            + f' && rm -f {shlex.quote(temp_b64)}'
            + f' && [ "$(tv_stat -c %s {shlex.quote(temp_base)})" = {len(data)} ]'
            + f' && chmod {mode:o} {shlex.quote(temp_base)}'
            + f' && {chown}[ ! -d {shlex.quote(norm)} ]'
            + f' && mv -f {shlex.quote(temp_base)} {shlex.quote(norm)}'
        )
        rc, out = self._shell_run(commit, timeout=timeout)
        if rc != 0:
            raise RuntimeError(f'shell upload commit failed (status {rc}): {out}')

    def _run(self, cmd: str, stdin_bytes: bytes | None = None, check: bool = True,
             timeout: int = 60) -> subprocess.CompletedProcess:
        tmp_stdin: Path | None = None
        try:
            if stdin_bytes is not None:
                fd, tmp_name = tempfile.mkstemp(prefix='alvidaa-su-in-')
                tmp_stdin = Path(tmp_name)
                with os.fdopen(fd, 'wb') as f:
                    f.write(stdin_bytes)
                sub_args = ['execin', str(tmp_stdin), cmd]
            else:
                sub_args = ['exec', cmd]
            argv = self._su_cmd_base() + sub_args
            try:
                proc = self._run_su_cli(sub_args, timeout=timeout)
            except OSError:
                # vidaa-su binary could not be executed: nothing left this host.
                stdin_path = None
                if stdin_bytes is not None:
                    stdin_path = f'/tmp/alvidaa-in-{secrets.token_hex(6)}.b64'  # noqa: S108
                    self._shell_upload_b64_to(stdin_path, stdin_bytes, timeout=max(timeout, 60))
                rc, out_text = self._shell_run(cmd, timeout=timeout, stdin_path=stdin_path)
                proc = subprocess.CompletedProcess(
                    ['vidaa-su-shell', self.host, cmd], rc, out_text.encode('utf-8'), b''
                )
            except subprocess.TimeoutExpired as exc:
                raise _sent_failure(f'timed out after {timeout}s') from exc
            else:
                stderr_text = proc.stderr.decode('utf-8', 'replace')
                if proc.returncode != 0 and _is_pre_send_cmd_failure(stderr_text):
                    # Command lane failed strictly before sending: shell lane takes over.
                    stdin_path = None
                    if stdin_bytes is not None:
                        stdin_path = f'/tmp/alvidaa-in-{secrets.token_hex(6)}.b64'  # noqa: S108
                        self._shell_upload_b64_to(stdin_path, stdin_bytes, timeout=max(timeout, 60))
                    rc, out_text = self._shell_run(cmd, timeout=timeout, stdin_path=stdin_path)
                    proc = subprocess.CompletedProcess(
                        ['vidaa-su-shell', self.host, cmd], rc, out_text.encode('utf-8'), b''
                    )
                elif proc.returncode != 0 and _is_su_transport_error(stderr_text):
                    # Post-send failure (or auth/refusal): NEVER fall back to shell lane.
                    raise _sent_failure(stderr_text.strip().splitlines()[-1])
        finally:
            if tmp_stdin is not None:
                tmp_stdin.unlink(missing_ok=True)
        if check and proc.returncode != 0:
            raise subprocess.CalledProcessError(proc.returncode, argv, output=proc.stdout, stderr=proc.stderr)
        return proc

    def status(self, timeout: int = 30) -> str:
        argv = self._su_cmd_base() + ['status']
        try:
            proc = self._run_su_cli(['status'], timeout=timeout)
        except subprocess.TimeoutExpired as exc:
            raise _sent_failure(f'status timed out after {timeout}s') from exc
        if proc.returncode != 0:
            err = proc.stderr.decode('utf-8', 'replace').strip()
            raise RuntimeError(err or f'vidaa-su status failed with exit code {proc.returncode}')
        return proc.stdout.decode('utf-8', 'replace')

    def read_bytes(self, tv_path: str) -> bytes:
        norm = self.guard.normalize_tv_path(tv_path)
        with tempfile.TemporaryDirectory(prefix='alvidaa-su-pull-') as td:
            local_dst = Path(td) / 'pulled'
            sub_args = ['pull', norm, str(local_dst)]
            try:
                proc = self._run_su_cli(sub_args, timeout=120)
            except OSError:
                return self._shell_read_bytes(norm)
            except subprocess.TimeoutExpired as exc:
                raise _sent_failure(f'PULL {norm} timed out') from exc
            stderr_text = proc.stderr.decode('utf-8', 'replace')
            if proc.returncode == 0:
                if not local_dst.is_file():
                    raise RuntimeError(f'vidaa-su pull succeeded but did not write {local_dst}')
                return local_dst.read_bytes()
            if _is_pre_send_cmd_failure(stderr_text):
                return self._shell_read_bytes(norm)
            # Post-send failure (including daemon never-touch refusal): NEVER bypass via shell lane.
            detail = stderr_text.strip().splitlines()[-1] if stderr_text.strip() else f'exit {proc.returncode}'
            raise _sent_failure(detail)

    def _shell_read_bytes(self, norm: str) -> bytes:
        norm = self.guard.normalize_tv_path(norm)
        rc, out = self._shell_run(
            remote_applet('base64') + f'tv_base64 < {shlex.quote(norm)}',
            timeout=120,
        )
        if rc != 0:
            raise RuntimeError(f'cannot read {norm} over the root channel (status {rc})')
        return base64.b64decode(''.join(out.split()))

    def read_prefs(self, path: str) -> bytes | None:
        state = posixpath.dirname(self.guard.normalize_tv_path(path))
        install = posixpath.dirname(state)
        args = [f'{install}/bin/alvidaa-supervisor', '--read-prefs', '--state', state] + _profile_args(install, self)
        tok = secrets.token_hex(6)
        tmp_out = f'/tmp/.alvidaa-rp-{tok}'  # noqa: S108
        cmd = (
            remote_applet('base64')
            + f'{shlex.join(args)} > {shlex.quote(tmp_out)} 2>/dev/null; rc=$?; '
            + f'if [ "$rc" = 0 ]; then tv_base64 < {shlex.quote(tmp_out)}; fi; '
            + f'rm -f {shlex.quote(tmp_out)}; exit "$rc"'
        )
        r = self._run(cmd, check=False)
        if r.returncode == 3:
            return None
        if r.returncode != 0:
            raise RuntimeError('Cannot safely read preferences; files retained for manual recovery')
        return base64.b64decode(''.join(r.stdout.decode('ascii', 'replace').split()))

    def write_bytes(self, tv_path: str, data: bytes, mode: int, owner: str | None = None) -> None:
        norm = self.guard.assert_allowed(tv_path)
        parent = posixpath.dirname(norm)
        self.guard.assert_allowed(parent)
        if owner is not None and not re.fullmatch(r'\d+:\d+', owner):
            raise RuntimeError(f'Invalid owner {owner!r}')
        if owner is not None:
            # Delegate ownership-changing writes to SshBackend's atomic private-staging-dir path
            # (uses execin on command lane; shell lane fallback only on pre-send failure).
            super().write_bytes(norm, data, mode, owner=owner)
            return
        self._run(f'mkdir -p {shlex.quote(parent)}', check=True)
        with tempfile.TemporaryDirectory(prefix='alvidaa-su-push-') as td:
            local_src = Path(td) / 'payload'
            local_src.write_bytes(data)
            sub_args = ['push', str(local_src), norm, f'mode={mode:o}']
            try:
                proc = self._run_su_cli(sub_args, timeout=180)
            except OSError:
                self._shell_write_file(norm, data, mode, owner=None, timeout=180)
                return
            except subprocess.TimeoutExpired as exc:
                raise _sent_failure(f'PUSH {norm} timed out') from exc
            if proc.returncode == 0:
                return
            stderr_text = proc.stderr.decode('utf-8', 'replace')
            if _is_pre_send_cmd_failure(stderr_text):
                self._shell_write_file(norm, data, mode, owner=None, timeout=180)
                return
            # Post-send failure (including daemon refusal): NEVER push a second time.
            detail = stderr_text.strip().splitlines()[-1] if stderr_text.strip() else f'exit {proc.returncode}'
            raise _sent_failure(detail)

    def run_supervisor_cmd(self, supervisor_tv_path: str, args: list[str]) -> dict:
        norm = self.guard.normalize_tv_path(supervisor_tv_path)
        tok = secrets.token_hex(6)
        err_file = f'/tmp/.alvidaa-sup-{tok}.err'  # noqa: S108
        marker = f'__ALVIDAA_ERR_{tok}__'
        quoted = shlex.join([norm] + args)
        cmd = (
            f'{quoted} 2>{shlex.quote(err_file)}; rc=$?; '
            f'if [ -s {shlex.quote(err_file)} ]; then printf "\\n%s\\n" {shlex.quote(marker)}; cat {shlex.quote(err_file)}; fi; '
            f'rm -f {shlex.quote(err_file)}; exit "$rc"'
        )
        r = self._run(cmd, check=False)
        raw = r.stdout.decode('utf-8', errors='replace')
        if marker in raw:
            out_part, err_part = raw.split(marker, 1)
            out = out_part.strip()
            err = err_part.strip()
        else:
            out = raw.strip()
            err = r.stderr.decode('utf-8', errors='replace').strip()
        try:
            return {'rc': r.returncode, 'json': json.loads(out.splitlines()[-1]) if out else None}
        except json.JSONDecodeError:
            return {'rc': r.returncode, 'stdout': out, 'stderr': err}

    def run_ephemeral_trial(self, trial_dir: str, duration_s: int, first_frame_timeout_ms: int,
                            allow_reboot: bool = False) -> dict:
        try:
            return super().run_ephemeral_trial(
                trial_dir, duration_s, first_frame_timeout_ms, allow_reboot=allow_reboot
            )
        except RuntimeError as exc:
            if allow_reboot and 'after the request was sent' in str(exc):
                return {
                    'supervisorRc': None,
                    'suDisconnected': True,
                    'firstFrame': False,
                    'events': [],
                    'rawLogLines': [],
                    'postRestoreStatus': None,
                    'stderr': str(exc),
                }
            raise


# --- Core operations ---

def build_install_plan(install_dir: str, ui_dir: Path, supervisor_dir: Path, assets_dir: Path,
                       hook_script: str | None, ipk_path: str | None, guard: NeverTouchGuard,
                       model_profile: dict | None = None) -> dict:
    install_dir = guard.assert_allowed(install_dir)
    if hook_script and ipk_path:
        raise SystemExit('Specify at most one of --hook-script or --ipk-path')
    if hook_script:
        hook_script = guard.assert_allowed(hook_script)
    if ipk_path:
        ipk_path = guard.assert_allowed(ipk_path)

    ui = verify_build_candidate(ui_dir, 'native-replacement-fmtv')
    sup = verify_build_candidate(supervisor_dir, 'alvidaa-supervisor', expected_role='alvidaa-supervisor')
    assets = collect_assets(assets_dir)
    boot_bytes = BOOT_SCRIPT_SRC.read_bytes()
    subprocess.run(['sh', '-n'], input=boot_bytes, check=True, capture_output=True)

    planned_files = [
        {'tvPath': guard.assert_allowed(f'{install_dir}/bin/alvidaa-ui'), 'src': ui['binary'], 'mode': 0o755, 'bytes': ui['bytes'], 'sha256': ui['sha256']},
        {'tvPath': guard.assert_allowed(f'{install_dir}/bin/alvidaa-supervisor'), 'src': sup['binary'], 'mode': 0o755, 'bytes': sup['bytes'], 'sha256': sup['sha256']},
        {'tvPath': guard.assert_allowed(f'{install_dir}/boot.sh'), 'src': BOOT_SCRIPT_SRC, 'mode': 0o755, 'bytes': len(boot_bytes), 'sha256': sha256_bytes(boot_bytes)},
    ]

    profile_meta = None
    ui_uid = 311
    if model_profile is not None:
        staged_profile = dict(model_profile)
        staged_profile['installDir'] = install_dir
        if staged_profile.get('runtimeDir'):
            if install_dir != model_profile.get('installDir'):
                staged_profile['runtimeDir'] = f'{install_dir}/runtime'
            staged_profile['runtimeDir'] = guard.assert_allowed(staged_profile['runtimeDir'])
        profile_bytes = (json.dumps(staged_profile, indent=2) + '\n').encode('utf-8')
        planned_files.append({
            'tvPath': guard.assert_allowed(f'{install_dir}/model-profile.json'),
            'data': profile_bytes,
            'mode': 0o644,
            'bytes': len(profile_bytes),
            'sha256': sha256_bytes(profile_bytes),
        })
        ui_uid = int(staged_profile.get('uiUid', 311))
        profile_meta = {
            'id': staged_profile.get('id'),
            'status': staged_profile.get('status'),
            'soc': staged_profile.get('soc'),
            'ipcQueue': staged_profile.get('ipcQueue'),
            'modelRpc': staged_profile.get('modelRpc'),
        }
        if staged_profile.get('runtimeDir'):
            profile_meta['runtimeDir'] = staged_profile['runtimeDir']

    for a in assets:
        planned_files.append({
            'tvPath': guard.assert_allowed(f'{install_dir}/assets/{a["rel"]}'),
            'src': a['src'],
            'mode': 0o644,
            'bytes': a['bytes'],
            'sha256': a['sha256'],
        })

    planned_dirs = [
        {'tvPath': guard.assert_allowed(install_dir), 'mode': 0o755, 'owner': '0:0'},
        {'tvPath': guard.assert_allowed(f'{install_dir}/bin'), 'mode': 0o755, 'owner': '0:0'},
        {'tvPath': guard.assert_allowed(f'{install_dir}/assets'), 'mode': 0o755, 'owner': '0:0'},
        {'tvPath': guard.assert_allowed(f'{install_dir}/state'), 'mode': 0o700, 'owner': f'{ui_uid}:{ui_uid}'},
        {'tvPath': guard.assert_allowed(f'{install_dir}/runtime'), 'mode': 0o711, 'owner': '0:0'},
        {'tvPath': guard.assert_allowed(f'{install_dir}/backup'), 'mode': 0o700, 'owner': '0:0'},
    ]
    # Pre-check flag and manifest paths too.
    for extra in ('enabled', 'disabled', 'manifest.json', 'backup/hook.orig'):
        guard.assert_allowed(f'{install_dir}/{extra}')

    total_bytes = sum(f['bytes'] for f in planned_files)
    return {
        'schema': 1,
        'installDir': install_dir,
        'modelProfile': profile_meta,
        'neverTouchVerified': True,
        'totalBytes': total_bytes,
        'hookType': 'shell' if hook_script else ('ipk' if ipk_path else 'none'),
        'hookTarget': hook_script or ipk_path,
        'dirs': planned_dirs,
        'files': planned_files,
        'uiSha256': ui['sha256'],
        'supervisorSha256': sup['sha256'],
        'rollback': {
            'disable': f'install-standalone.py disable --install-dir {shlex.quote(install_dir)}',
            'uninstall': f'install-standalone.py uninstall --install-dir {install_dir}',
        },
    }


def protected_anchor(install_dir: str, backend) -> str | None:
    """The entry another user could rename: the one directly inside a tolerated writable mount root."""
    for root in sorted(getattr(backend, 'path_warnings', ())):
        if install_dir.startswith(root + '/'):
            anchor = root + '/' + install_dir[len(root) + 1:].split('/')[0]
            # Immutable on the install dir itself would block our own enable/disable/manifest writes.
            return anchor if anchor != install_dir else None
    return None


def _prepare_boot_tweaks(install_dir: str, backend, *, hook_type: str, hook_target: str | None,
                         curtain_sec: int = DEFAULT_CURTAIN_SEC) -> tuple[list[dict], list[tuple[dict, bytes]]]:
    """Auto-detect and back up default fast-boot + boot-curtain + boot-animation tweaks for any root method."""
    # (tweak_id, target, patched_bytes_or_None, clear_cobalt_cache, allow_create)
    candidates: list[tuple[str, str, bytes | None, bool, bool]] = []

    for launcher_js in LAUNCHER_APP_JS_CANDIDATES:
        if backend.exists(launcher_js):
            raw = backend.read_bytes(launcher_js)
            patched = transform_launcher_boot_curtain(raw, curtain_sec=curtain_sec)
            candidates.append(('launcher-boot-curtain', launcher_js, patched, True, False))
            break

    if backend.exists(BOOT_ANIMATION_BIN):
        desired_maxtime = b'0\n'
        if backend.exists(BOOT_ANIMATION_MAXTIME_CONF):
            raw = backend.read_bytes(BOOT_ANIMATION_MAXTIME_CONF)
            candidates.append((
                'boot-animation-maxtime',
                BOOT_ANIMATION_MAXTIME_CONF,
                None if raw == desired_maxtime else desired_maxtime,
                False,
                False,
            ))
        else:
            candidates.append((
                'boot-animation-maxtime',
                BOOT_ANIMATION_MAXTIME_CONF,
                desired_maxtime,
                False,
                True,
            ))

    if backend.exists(RE_SSHD_SERVICE_LIST):
        raw = backend.read_bytes(RE_SSHD_SERVICE_LIST)
        candidates.append(('re-sshd-service-list', RE_SSHD_SERVICE_LIST, transform_service_list(raw), False, False))

    re_sshd_present = backend.exists(RE_SSHD_INDEX_JS)
    if re_sshd_present:
        raw = backend.read_bytes(RE_SSHD_INDEX_JS)
        candidates.append(('re-sshd-index', RE_SSHD_INDEX_JS, transform_re_sshd_index(raw), False, False))

    ipk_for_early_arm = hook_target if (hook_type == 'ipk' and hook_target) else '/APPS/installer.ipk'
    if re_sshd_present and backend.exists(PHOENIX_SERVER_JS) and backend.exists(ipk_for_early_arm):
        raw = backend.read_bytes(PHOENIX_SERVER_JS)
        candidates.append((
            'phoenix-early-arm',
            PHOENIX_SERVER_JS,
            transform_phoenix_early_arm(raw, ipk_path=ipk_for_early_arm),
            False,
            False,
        ))

    records: list[dict] = []
    pending_writes: list[tuple[dict, bytes]] = []
    for tweak_id, target, patched, clear_cache, allow_create in candidates:
        if patched is None:
            continue
        backend.guard.assert_allowed(target)
        backend.check_rollback_paths([target], vendor_tree_file=target)
        if allow_create and not backend.exists(target):
            rec = {
                'id': tweak_id,
                'target': target,
                'owner': '0:0',
                'mode': 0o644,
                'created': True,
                'backupPath': None,
                'originalSha256': None,
                'patchedSha256': sha256_bytes(patched),
                'clearCobaltCache': clear_cache,
            }
        else:
            orig_bytes = backend.read_bytes(target)
            backup_path = f'{install_dir}/backup/tweak-{tweak_id}.orig'
            if not backend.exists(backup_path):
                backend.write_bytes(backup_path, orig_bytes, 0o600)
            if backend.read_bytes(backup_path) != orig_bytes:
                raise RuntimeError(f'Boot tweak backup verification failed for {tweak_id}; target unchanged')
            rec = {
                'id': tweak_id,
                'target': target,
                'owner': backend.stat_owner(target),
                'mode': backend.stat_mode(target) or 0o644,
                'backupPath': backup_path,
                'originalSha256': sha256_bytes(orig_bytes),
                'patchedSha256': sha256_bytes(patched),
                'clearCobaltCache': clear_cache,
            }
        records.append(rec)
        pending_writes.append((rec, patched))
    return records, pending_writes


def do_install(plan: dict, backend, enable: bool, *, curtain_sec: int = DEFAULT_CURTAIN_SEC) -> dict:
    install_dir = plan['installDir']
    sup_path = f'{install_dir}/bin/alvidaa-supervisor'
    if plan['hookTarget']:
        backend.check_rollback_paths([plan['hookTarget']], vendor_file=plan['hookTarget'])
    backend.check_rollback_paths([posixpath.dirname(install_dir)])
    anchor = protected_anchor(install_dir, backend)
    was_immutable = backend.dir_immutable(anchor, supervisor_path=sup_path) if anchor else None
    if was_immutable and not backend.set_dir_immutable(anchor, False, supervisor_path=sup_path):
        raise RuntimeError(f'Cannot clear the immutable flag on {anchor}; nothing installed')
    try:
        res = _install_files(plan, backend, enable, anchor, bool(was_immutable), curtain_sec=curtain_sec)
        # Created now, while the folder is unlocked: once it is immutable nothing can add them.
        for name in SHARED_DIR_NAMES:
            backend.mkdir(f'{posixpath.dirname(install_dir)}/{name}', 0o755, '0:0')
    except BaseException:
        if was_immutable:
            backend.set_dir_immutable(anchor, True, supervisor_path=sup_path)
        raise
    if anchor:
        # The immutable flag stops any user renaming or replacing the folder; cleared again by uninstall.
        res['folderProtection'] = {
            'path': anchor,
            'immutable': backend.set_dir_immutable(anchor, True, supervisor_path=sup_path),
        }
    return res


def _install_files(plan: dict, backend, enable: bool, anchor: str | None, was_immutable: bool, *,
                   curtain_sec: int = DEFAULT_CURTAIN_SEC) -> dict:
    install_dir = plan['installDir']
    backend.create_stage(install_dir)  # Never reuse or chmod an existing tree.
    for d in plan['dirs']:
        backend.mkdir(d['tvPath'], d['mode'], d['owner'])
    for f in plan['files']:
        if 'data' in f:
            data = f['data']
        else:
            data = Path(f['src']).read_bytes()
        if sha256_bytes(data) != f['sha256']:
            raise RuntimeError(f'Source file changed during install: {f.get("src", f["tvPath"])}')
        backend.write_bytes(f['tvPath'], data, f['mode'])

    hook_record = None
    patched = None
    target = plan['hookTarget']
    if plan['hookType'] != 'none' and target:
        if not backend.exists(target):
            raise RuntimeError(f'Boot hook target does not exist: {target}')
        orig_bytes = backend.read_bytes(target)
        backup_path = f'{install_dir}/backup/hook.orig'
        if not backend.exists(backup_path):
            backend.write_bytes(backup_path, orig_bytes, 0o600)
        if backend.read_bytes(backup_path) != orig_bytes:
            raise RuntimeError('Hook backup verification failed; hook unchanged')
        fragment = render_hook_fragment(install_dir)
        if plan['hookType'] == 'shell':
            patched = patch_shell_hook(orig_bytes, fragment, remove=False)
        else:
            slim_ipk = (
                backend.exists(f'{DEFAULT_DROPBEAR_DIR}/dropbear-root')
                and backend.exists(f'{DEFAULT_DROPBEAR_DIR}/hostkey_ed25519')
            )
            patched = patch_ipk_postinst(orig_bytes, fragment, remove=False, optimize_fast_boot=True, slim_data=slim_ipk)
        hook_identity = json.dumps([plan['hookType'], target]).encode()
        hook_path = f'{install_dir}/backup/hook-target.json'
        backend.write_bytes(hook_path, hook_identity, 0o600)
        if backend.read_bytes(hook_path) != hook_identity:
            raise RuntimeError('Hook identity verification failed; hook unchanged')
        hook_record = {
            'type': plan['hookType'],
            'target': target,
            'owner': backend.stat_owner(target),
            'backupPath': backup_path,
            'originalSha256': sha256_bytes(orig_bytes),
            'patchedSha256': sha256_bytes(patched),
        }

    tweak_records, pending_tweaks = _prepare_boot_tweaks(
        install_dir, backend, hook_type=plan['hookType'], hook_target=target, curtain_sec=curtain_sec,
    )

    manifest = {
        'schema': 1,
        'installedAtUtc': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
        'installDir': install_dir,
        'modelProfile': plan.get('modelProfile'),
        'files': [{'tvPath': f['tvPath'], 'bytes': f['bytes'], 'sha256': f['sha256']} for f in plan['files']],
        'hook': hook_record,
        'bootTweaks': tweak_records,
        'protectedDir': {'path': anchor, 'wasImmutable': was_immutable} if anchor else None,
    }
    manifest_path = f'{install_dir}/manifest.json'
    manifest_bytes = (json.dumps(manifest, indent=2) + '\n').encode('utf-8')
    backend.write_bytes(manifest_path, manifest_bytes, 0o644)
    if hook_record and patched is not None:
        if (backend.read_bytes(manifest_path) != manifest_bytes
                or sha256_bytes(backend.read_bytes(target)) != hook_record['originalSha256']):
            raise RuntimeError('Rollback manifest or hook changed; hook not replaced')
        backend.sync()
        backend.write_bytes(target, patched, 0o755 if plan['hookType'] == 'shell' else 0o644, owner=hook_record['owner'])
        # This file is what brings root access back at boot: flush it and read it back.
        backend.sync()
        if sha256_bytes(backend.read_bytes(target)) != hook_record['patchedSha256']:
            raise RuntimeError('Patched hook target failed verification; run uninstall before any reboot')
    clear_cobalt = False
    for rec, tweak_bytes in pending_tweaks:
        t_target = rec['target']
        if rec.get('created'):
            if backend.exists(t_target):
                raise RuntimeError(f'Boot tweak target appeared during install: {t_target}')
        else:
            if sha256_bytes(backend.read_bytes(t_target)) != rec['originalSha256']:
                raise RuntimeError(f'Boot tweak target changed during install: {t_target}')
        backend.write_bytes(t_target, tweak_bytes, rec['mode'], owner=rec.get('owner'))
        backend.sync()
        if sha256_bytes(backend.read_bytes(t_target)) != rec['patchedSha256']:
            raise RuntimeError(f'Patched boot tweak failed verification: {t_target}')
        clear_cobalt = clear_cobalt or bool(rec.get('clearCobaltCache'))
    if clear_cobalt:
        for cache_dir in COBALT_CACHE_DIRS:
            backend.clear_dir_contents(cache_dir)
        backend.sync()
    if enable:
        backend.remove_file(f'{install_dir}/disabled')
        backend.write_bytes(f'{install_dir}/enabled', b'enabled\n', 0o644)
    else:
        backend.remove_file(f'{install_dir}/enabled')
    return {'action': 'install', 'ok': True, 'enabled': enable, 'manifest': manifest}


def do_upgrade(install_dir: str, ui_dir: Path, supervisor_dir: Path, assets_dir: Path,
               profile: dict, backend, guard: NeverTouchGuard, keep_profile: bool = False) -> dict:
    """Atomically upgrade binaries, boot.sh, assets, and profile while preserving prefs, hook, and flags."""
    install_dir = guard.assert_allowed(install_dir)
    manifest_path = f'{install_dir}/manifest.json'
    sup_path = f'{install_dir}/bin/alvidaa-supervisor'
    backend.check_rollback_paths([f'{install_dir}/{name}' for name in (
        'manifest.json', 'model-profile.json', 'bin/alvidaa-supervisor', 'bin/alvidaa-ui',
        'boot.sh', 'runtime/uninstalling', 'enabled', 'disabled')])
    if not backend.exists(manifest_path):
        raise RuntimeError(f'Not installed at {install_dir}; run install first')
    if backend.exists(f'{install_dir}/runtime/uninstalling'):
        raise RuntimeError('Uninstall incomplete; finish uninstall before upgrading')

    old_manifest = json.loads(backend.read_bytes(manifest_path).decode('utf-8'))
    if old_manifest.get('installDir') != install_dir:
        raise RuntimeError('Install directory identity mismatch; refusing upgrade')

    effective_profile = profile
    profile_tv_path = f'{install_dir}/model-profile.json'
    if keep_profile and backend.exists(profile_tv_path):
        effective_profile = json.loads(backend.read_bytes(profile_tv_path).decode('utf-8'))

    plan = build_install_plan(
        install_dir, ui_dir, supervisor_dir, assets_dir,
        None, None, guard, model_profile=effective_profile,
    )
    assets = collect_assets(assets_dir)

    anchor = protected_anchor(install_dir, backend)
    was_immutable = backend.dir_immutable(anchor, supervisor_path=sup_path) if anchor else None
    if was_immutable and not backend.set_dir_immutable(anchor, False, supervisor_path=sup_path):
        raise RuntimeError(f'Cannot clear the immutable flag on {anchor}; nothing upgraded')

    assets_prefix = f'{install_dir}/assets/'
    pruned_assets: list[str] = []
    try:
        backend.mkdir(f'{install_dir}/bin', 0o755, '0:0')
        core_files = [f for f in plan['files'] if not f['tvPath'].startswith(assets_prefix)]
        for f in core_files:
            data = f['data'] if 'data' in f else Path(f['src']).read_bytes()
            if sha256_bytes(data) != f['sha256']:
                raise RuntimeError(f'Source file changed during upgrade: {f.get("src", f["tvPath"])}')
            backend.write_bytes(f['tvPath'], data, f['mode'])

        backend.write_assets_tree(f'{install_dir}/assets', assets)

        old_assets = {
            e['tvPath'] for e in old_manifest.get('files', [])
            if isinstance(e, dict) and isinstance(e.get('tvPath'), str) and e['tvPath'].startswith(assets_prefix)
        }
        new_assets = {f['tvPath'] for f in plan['files'] if f['tvPath'].startswith(assets_prefix)}
        for stale in sorted(old_assets - new_assets):
            backend.remove_file(stale)
            pruned_assets.append(stale)

        for f in core_files:
            if sha256_bytes(backend.read_bytes(f['tvPath'])) != f['sha256']:
                raise RuntimeError(f'Upgraded file failed SHA-256 verification: {f["tvPath"]}')

        manifest = {
            'schema': 1,
            'installedAtUtc': old_manifest.get('installedAtUtc') or time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
            'upgradedAtUtc': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
            'installDir': install_dir,
            'modelProfile': plan.get('modelProfile'),
            'files': [{'tvPath': f['tvPath'], 'bytes': f['bytes'], 'sha256': f['sha256']} for f in plan['files']],
            'hook': old_manifest.get('hook'),
            'bootTweaks': old_manifest.get('bootTweaks') or [],
            'protectedDir': old_manifest.get('protectedDir') or (
                {'path': anchor, 'wasImmutable': bool(was_immutable)} if anchor else None
            ),
        }
        manifest_bytes = (json.dumps(manifest, indent=2) + '\n').encode('utf-8')
        backend.write_bytes(manifest_path, manifest_bytes, 0o644)
        backend.sync()
    except BaseException:
        if was_immutable:
            backend.set_dir_immutable(anchor, True, supervisor_path=sup_path)
        raise

    sup_status = backend.run_supervisor_cmd(
        sup_path,
        ['--status', '--boot-state', f'{install_dir}/runtime', '--stop-file', f'{install_dir}/disabled',
         '--pid-file', f'{install_dir}/runtime/supervisor.pid'] + _profile_args(install_dir, backend),
    )
    sup_running = (sup_status.get('json') or {}).get('supervisorRunning') is True
    res = {
        'action': 'upgrade',
        'ok': True,
        'enabled': backend.exists(f'{install_dir}/enabled'),
        'keptProfile': keep_profile,
        'prunedAssets': pruned_assets,
        'supervisorRunning': sup_running,
        'restartRequired': sup_running,
        'manifest': manifest,
    }
    if anchor:
        res['folderProtection'] = {
            'path': anchor,
            'immutable': backend.set_dir_immutable(anchor, True, supervisor_path=sup_path),
        }
    return res


def _profile_args(install_dir: str, backend) -> list[str]:
    profile_path = f'{install_dir}/model-profile.json'
    if backend.exists(profile_path):
        return ['--profile', profile_path]
    return []


def require_reboot_consent(install_dir: str, backend, profile: dict, allow_reboot: bool, action: str) -> None:
    """restoreStrategy "reboot" (the CLI profile or the one installed on the TV): --restore may reboot."""
    if allow_reboot:
        return
    installed = f'{install_dir}/model-profile.json'
    reboot = restore_strategy(profile) == 'reboot' or (
        backend.exists(installed) and restore_strategy(json.loads(backend.read_bytes(installed))) == 'reboot')
    if reboot:
        raise SystemExit(f'The model profile restores stock by rebooting the TV (restoreStrategy "reboot"): '
                         f'`{action}` requires --allow-reboot (uninstall defers to a manual power cycle).')


def do_disable(install_dir: str, backend, profile: dict | None = None, allow_reboot: bool = False) -> dict:
    backend.check_rollback_paths([f'{install_dir}/{name}' for name in (
        'model-profile.json', 'bin/alvidaa-supervisor', 'runtime/supervisor.pid', 'enabled', 'disabled')])
    require_reboot_consent(install_dir, backend, profile or {}, allow_reboot, 'disable')
    backend.remove_file(f'{install_dir}/enabled')
    backend.write_bytes(f'{install_dir}/disabled', b'disabled\n', 0o644)
    restore = _run_restore(install_dir, backend, wait_stop=restore_strategy(profile or {}) != 'reboot')
    if restore.get('rc', 0) != 0:
        raise RuntimeError('Launcher disabled but rollback not confirmed; keep files and power-cycle manually')
    return {'action': 'disable', 'ok': True, 'restore': restore}


def _run_restore(install_dir: str, backend, *, defer_reboot: bool = False, wait_stop: bool = False) -> dict:
    # The running supervisor restores stock itself once it sees the stop file. --restore
    # kills a supervisor that is still alive, which hands the job to the watchdog: stock
    # returns, but with a fallback marker and a failed result (finding 151). Let it finish.
    deadline = time.monotonic() + 45
    while wait_stop and time.monotonic() < deadline:
        status = backend.run_supervisor_cmd(
            f'{install_dir}/bin/alvidaa-supervisor',
            ['--status', '--boot-state', f'{install_dir}/runtime', '--stop-file', f'{install_dir}/disabled',
             '--pid-file', f'{install_dir}/runtime/supervisor.pid'] + _profile_args(install_dir, backend))
        if (status.get('json') or {}).get('supervisorRunning') is not True:
            break
        time.sleep(1)
    return backend.run_supervisor_cmd(
        f'{install_dir}/bin/alvidaa-supervisor',
        ['--restore', '--boot-state', f'{install_dir}/runtime', '--pid-file', f'{install_dir}/runtime/supervisor.pid']
        + (['--defer-reboot', '--ui', f'{install_dir}/bin/alvidaa-ui'] if defer_reboot else []) + _profile_args(install_dir, backend),
    )


def do_enable(install_dir: str, backend, clear_fallback: bool) -> dict:
    backend.check_rollback_paths([f'{install_dir}/{name}' for name in (
        'enabled', 'disabled', 'manifest.json', 'runtime/uninstalling', 'runtime/fallback.json', 'runtime/reboot-restore.json')])
    if not backend.exists(f'{install_dir}/manifest.json'):
        raise RuntimeError(f'Not installed at {install_dir}')
    if backend.exists(f'{install_dir}/runtime/uninstalling'):
        raise RuntimeError('Uninstall incomplete; keep disabled and retry uninstall')
    backend.remove_file(f'{install_dir}/disabled')
    if clear_fallback:
        backend.remove_file(f'{install_dir}/runtime/fallback.json')
        # restoreStrategy "reboot": also lift the stock-only cooldown after a failure reboot.
        backend.remove_file(f'{install_dir}/runtime/reboot-restore.json')
    backend.write_bytes(f'{install_dir}/enabled', b'enabled\n', 0o644)
    return {'action': 'enable', 'ok': True, 'clearedFallback': clear_fallback}


def do_uninstall(install_dir: str, backend, keep_prefs: bool, profile: dict | None = None,
                 allow_reboot: bool = False, hook_script: str | None = None, ipk_path: str | None = None) -> dict:
    if hook_script and ipk_path:
        raise RuntimeError('Ambiguous hook target; manual recovery required')
    backup_path = f'{install_dir}/backup/hook.orig'
    hook_target_path = f'{install_dir}/backup/hook-target.json'
    backend.check_rollback_paths([f'{install_dir}/{name}' for name in (
        'manifest.json', 'model-profile.json', 'bin/alvidaa-supervisor', 'bin/alvidaa-ui', 'runtime/uninstalling',
        'runtime/supervisor.pid', 'enabled', 'disabled')] + [backup_path, hook_target_path])
    require_reboot_consent(install_dir, backend, profile or {}, allow_reboot, 'uninstall')
    # Restore and verify the hook while all backups are still present.
    manifest_path = f'{install_dir}/manifest.json'
    hook_restored = False
    prefs_backup = None

    if backend.exists(manifest_path):
        manifest = json.loads(backend.read_bytes(manifest_path).decode('utf-8'))
        if manifest.get('installDir') != install_dir:
            raise RuntimeError('Install directory identity mismatch; files retained for manual recovery')
        hook = manifest.get('hook')
        if not hook and (backend.exists(backup_path) or backend.exists(hook_target_path) or hook_script or ipk_path):
            raise RuntimeError('Hook identity missing from manifest; manual recovery required')
        if hook:
            expected = (['shell', hook_script] if hook_script else ['ipk', ipk_path])
            if not hook_script and not ipk_path and backend.exists(hook_target_path):
                expected = json.loads(backend.read_bytes(hook_target_path))
            if [hook['type'], hook['target']] != expected or hook['backupPath'] != backup_path:
                raise RuntimeError('Unverified hook target/backup; confirm original --hook-script or --ipk-path for manual recovery')
            backend.check_rollback_paths([hook['target']], vendor_file=hook['target'])
    else:
        raise RuntimeError('Cannot verify hook without manifest; files retained for manual recovery')
    prefs_destination = posixpath.normpath(f'{install_dir}/../directfb-prefs.backup.json')
    if keep_prefs:
        backend.check_rollback_paths([prefs_destination])
    orig_bytes = b''
    if hook:
        # Check before changing anything, so a mismatch leaves the install exactly as it was.
        orig_bytes = backend.read_bytes(backup_path)
        if sha256_bytes(orig_bytes) != hook['originalSha256']:
            raise RuntimeError('Hook backup SHA-256 mismatch; refusing unsafe uninstall')
        if sha256_bytes(backend.read_bytes(hook['target'])) not in (hook['originalSha256'], hook['patchedSha256']):
            raise RuntimeError('Hook target changed by something else; nothing was modified. '
                               'Restore that change first, then retry uninstall')
    tweak_restores: list[tuple[dict, bytes | None]] = []
    for tweak in (manifest.get('bootTweaks') or []):
        t_target = tweak['target']
        backend.check_rollback_paths([t_target], vendor_tree_file=t_target)
        if tweak.get('created'):
            if backend.exists(t_target) and sha256_bytes(backend.read_bytes(t_target)) != tweak['patchedSha256']:
                raise RuntimeError(f'Boot tweak target {t_target} changed by something else; nothing was modified. '
                                   'Restore that change first, then retry uninstall')
            tweak_restores.append((tweak, None))
            continue
        t_bak = tweak['backupPath']
        backend.check_rollback_paths([t_bak])
        t_orig = backend.read_bytes(t_bak)
        if sha256_bytes(t_orig) != tweak['originalSha256']:
            raise RuntimeError(f'Boot tweak backup SHA-256 mismatch for {tweak["id"]}; refusing unsafe uninstall')
        if sha256_bytes(backend.read_bytes(t_target)) not in (tweak['originalSha256'], tweak['patchedSha256']):
            raise RuntimeError(f'Boot tweak target {t_target} changed by something else; nothing was modified. '
                               'Restore that change first, then retry uninstall')
        tweak_restores.append((tweak, t_orig))
    backend.write_bytes(f'{install_dir}/runtime/uninstalling', b'uninstalling\n', 0o600)
    backend.remove_file(f'{install_dir}/enabled')
    backend.write_bytes(f'{install_dir}/disabled', b'disabled\n', 0o644)
    if hook:
        target = hook['target']
        mode = 0o755 if hook['type'] == 'shell' else 0o644
        backend.write_bytes(target, orig_bytes, mode, owner=hook.get('owner'))
        backend.sync()
        verify_sha = sha256_bytes(backend.read_bytes(target))
        if verify_sha != hook['originalSha256']:
            raise RuntimeError('Restored hook target SHA-256 verification failed')
        hook_restored = True
    restored_tweaks: list[str] = []
    clear_cobalt = False
    for tweak, t_orig in tweak_restores:
        t_target = tweak['target']
        if tweak.get('created'):
            backend.remove_file(t_target)
            backend.sync()
            if backend.exists(t_target):
                raise RuntimeError(f'Created boot tweak removal failed: {t_target}')
        else:
            assert t_orig is not None
            backend.write_bytes(t_target, t_orig, int(tweak.get('mode') or 0o644), owner=tweak.get('owner'))
            backend.sync()
            if sha256_bytes(backend.read_bytes(t_target)) != tweak['originalSha256']:
                raise RuntimeError(f'Restored boot tweak SHA-256 verification failed: {t_target}')
        restored_tweaks.append(tweak['id'])
        clear_cobalt = clear_cobalt or bool(tweak.get('clearCobaltCache'))
    if clear_cobalt:
        for cache_dir in COBALT_CACHE_DIRS:
            backend.clear_dir_contents(cache_dir)
        backend.sync()

    restore = _run_restore(install_dir, backend, defer_reboot=True,
                           wait_stop=restore_strategy(profile or {}) != 'reboot')
    result = (restore.get('json') or {}).get('result', {})
    offline = isinstance(backend, LocalRootBackend) and restore.get('skipped') is True
    if not offline and (restore.get('rc') != 0 or result.get('ok') is not True or result.get('overrideRemoved') is not True):
        raise RuntimeError('Rollback not verified; disabled files retained. Power-cycle manually and retry uninstall.')
    anchor = protected_anchor(install_dir, backend)
    sup_path = f'{install_dir}/bin/alvidaa-supervisor'
    if (anchor and backend.dir_immutable(anchor, supervisor_path=sup_path)
            and not backend.set_dir_immutable(anchor, False, supervisor_path=sup_path)):
        raise RuntimeError(f'Cannot clear the immutable flag on {anchor}; disabled files retained')
    prefs_path = f'{install_dir}/state/alvidaa-prefs.json'
    if keep_prefs:
        # The state directory itself cannot be replaced by the UI (root owns its parent).
        state_path = f'{install_dir}/state'
        if not backend.is_real_dir(state_path):
            raise RuntimeError('Untrusted state directory; files retained for manual recovery')
        prefs = backend.read_prefs(prefs_path)
        if prefs is not None:
            prefs_backup = prefs_destination
            backend.write_bytes(prefs_backup, prefs, 0o600)

    backend.remove_tree(install_dir)
    # Installed apps and their data stay; only empty leftovers go.
    backend.remove_empty_dirs([f'{posixpath.dirname(install_dir)}/{name}' for name in SHARED_DIR_NAMES])
    protected = manifest.get('protectedDir') or {}
    if anchor and protected.get('path') == anchor and protected.get('wasImmutable'):
        backend.set_dir_immutable(anchor, True)  # It was immutable before we installed: put that back.
    return {
        'action': 'uninstall',
        'ok': True,
        'restore': restore,
        'hookRestored': hook_restored,
        'bootTweaksRestored': restored_tweaks,
        'prefsBackup': prefs_backup,
        'manualPowerCycleRequired': result.get('rebootRequired') is True,
    }


def legacy_install_present(install_dir: str, backend) -> bool:
    """An install at the old default location, with nothing at the new default yet."""
    return (install_dir == DEFAULT_INSTALL_DIR
            and backend.exists(f'{LEGACY_INSTALL_DIR}/manifest.json')
            and not backend.exists(f'{install_dir}/manifest.json'))


def free_kib_at(path: str, backend) -> int | None:
    """Free space on the filesystem that will hold `path` (which may not exist yet)."""
    while path not in ('', '/'):
        if backend.exists(path):
            return backend.free_kib(path)
        path = posixpath.dirname(path)
    return None


def require_migration_space(plan: dict, backend) -> None:
    """Checked before the old install is touched: a move that cannot fit must change nothing."""
    free = free_kib_at(plan['installDir'], backend)
    need = plan['totalBytes'] // 1024 + 1
    if free is None or free - need < MIGRATION_FREE_RESERVE_KIB:
        shown = 'unknown' if free is None else f'{free // 1024} MiB'
        raise SystemExit(
            f'Not moving the install to {plan["installDir"]}: it needs {need // 1024 + 1} MiB and must leave '
            f'{MIGRATION_FREE_RESERVE_KIB // 1024} MiB free, but only {shown} is free there. '
            f'The existing install at {LEGACY_INSTALL_DIR} is unchanged and every other command keeps using it.')


def adopt_legacy_leftovers(install_dir: str, backend, profile: dict) -> dict:
    """Bring saved preferences and sideloaded apps over from the old default location.

    Safe to repeat: an install that failed after the old one was removed picks them up on the next run.
    """
    legacy_base = posixpath.dirname(LEGACY_INSTALL_DIR)
    out: dict = {'prefsRestored': False, 'appsMoved': [], 'appsLeft': []}
    backup = f'{legacy_base}/directfb-prefs.backup.json'
    prefs_path = f'{install_dir}/state/alvidaa-prefs.json'
    if backend.exists(backup) and not backend.exists(prefs_path):
        ui_uid = int(profile.get('uiUid', 311))
        data = backend.read_bytes(backup)
        backend.write_bytes(prefs_path, data, 0o600, owner=f'{ui_uid}:{ui_uid}')
        if backend.read_bytes(prefs_path) != data:
            raise RuntimeError(f'Preferences copy failed verification; backup kept at {backup}')
        with contextlib.suppress(Exception):
            backend.remove_file(backup)
        out['prefsRestored'] = True
    old_apps = f'{legacy_base}/apps'
    new_apps = default_apps_dir(install_dir, profile)
    if new_apps != old_apps:
        for name in backend.list_subdirs(old_apps):
            src, dst = f'{old_apps}/{name}', f'{new_apps}/{name}'
            if not NATIVE_APP_ID_RE.match(name) or not backend.exists(f'{src}/app.json') or backend.exists(dst):
                continue
            free, need = free_kib_at(new_apps, backend), backend.tree_kib(src)
            if free is None or need is None or free - need < MIGRATION_FREE_RESERVE_KIB:
                # Never fill the new filesystem: the app stays where it was and is reported.
                out['appsLeft'].append(name)
                continue
            backend.copy_tree(src, dst)
            backend.remove_tree(src)
            out['appsMoved'].append(name)
        backend.remove_empty_dirs([f'{legacy_base}/{name}' for name in SHARED_DIR_NAMES])
    return out


def do_status(install_dir: str, backend) -> dict:
    manifest_path = f'{install_dir}/manifest.json'
    sup_path = f'{install_dir}/bin/alvidaa-supervisor'
    backend.check_rollback_paths([manifest_path, sup_path, f'{install_dir}/model-profile.json'])
    installed = backend.exists(manifest_path)
    out = {
        'action': 'status',
        'installDir': install_dir,
        'installed': installed,
        'enabled': backend.exists(f'{install_dir}/enabled'),
        'disabled': backend.exists(f'{install_dir}/disabled'),
        'fallbackMarkerPresent': backend.exists(f'{install_dir}/runtime/fallback.json'),
        'rebootMarkerPresent': backend.exists(f'{install_dir}/runtime/reboot-restore.json'),
        'filesIntact': False,
        'hookIntact': None,
    }
    anchor = protected_anchor(install_dir, backend)
    if anchor:
        out['folderProtection'] = {'path': anchor, 'immutable': backend.dir_immutable(anchor, supervisor_path=sup_path)}
    if installed:
        manifest = json.loads(backend.read_bytes(manifest_path).decode('utf-8'))
        if manifest.get('modelProfile'):
            out['modelProfile'] = manifest['modelProfile']
        mismatches = []
        for entry in manifest.get('files', []):
            p = entry['tvPath']
            if not backend.exists(p) or sha256_bytes(backend.read_bytes(p)) != entry['sha256']:
                mismatches.append(p)
        out['filesIntact'] = len(mismatches) == 0
        if mismatches:
            out['mismatchedFiles'] = mismatches
        hook = manifest.get('hook')
        if hook:
            t = hook['target']
            out['hookTarget'] = t
            out['hookIntact'] = backend.exists(t) and sha256_bytes(backend.read_bytes(t)) == hook['patchedSha256']
        tweaks = manifest.get('bootTweaks') or []
        if tweaks:
            out['bootTweaks'] = [t['id'] for t in tweaks]
            out['bootTweaksIntact'] = all(
                backend.exists(t['target']) and sha256_bytes(backend.read_bytes(t['target'])) == t['patchedSha256']
                for t in tweaks
            )
        out['supervisor'] = backend.run_supervisor_cmd(
            f'{install_dir}/bin/alvidaa-supervisor',
            ['--status', '--boot-state', f'{install_dir}/runtime', '--stop-file', f'{install_dir}/disabled',
             '--pid-file', f'{install_dir}/runtime/supervisor.pid'] + _profile_args(install_dir, backend),
        )
    return out


def restore_strategy(profile: dict) -> str:
    return 'reboot' if profile.get('restoreStrategy') == 'reboot' else 'in-place'


def default_trial_dir(profile: dict) -> str:
    rt = profile.get('runtimeDir')
    if isinstance(rt, str) and rt.startswith('/') and rt != '/dev/shm':  # noqa: S108
        return posixpath.normpath(f'{rt}/alvidaa-trial')
    return '/dev/shm/alvidaa-trial'  # noqa: S108


def do_doctor(install_dir: str, ui_dir: Path, supervisor_dir: Path, assets_dir: Path,
              profile: dict, guard: NeverTouchGuard,
              transport_info: dict | None = None, backend=None) -> dict:
    checks = []
    ok = True

    def record(name: str, passed: bool, detail: dict | str) -> None:
        nonlocal ok
        if not passed:
            ok = False
        checks.append({'check': name, 'ok': passed, 'detail': detail})

    # 0. Transport metadata (and live vidaa-su status probe when executing over su).
    if transport_info is not None:
        t_detail = dict(transport_info)
        t_ok = True
        if backend is not None and isinstance(backend, VidaaSuBackend):
            try:
                t_detail['status'] = backend.status().strip()
            except Exception as exc:
                t_ok = False
                t_detail['error'] = str(exc)
        record('transport', t_ok, t_detail)

    # 1. Never-touch guard (already self-tested in NeverTouchGuard.__init__).
    try:
        norm_install = guard.assert_allowed(install_dir)
        norm_trial = guard.assert_allowed(default_trial_dir(profile))
        record('neverTouch', True, {'installDir': norm_install, 'defaultTrialDir': norm_trial})
    except NeverTouchError as e:
        record('neverTouch', False, str(e))

    # 2. Model profile summary.
    record('modelProfile', True, {
        'id': profile.get('id'),
        'status': profile.get('status'),
        'soc': profile.get('soc'),
        'ipcQueue': profile.get('ipcQueue'),
        'modelRpc': profile.get('modelRpc'),
        'installDir': install_dir,
        'runtimeDir': profile.get('runtimeDir', '/dev/shm'),  # noqa: S108
        'hotkeyConfigPath': profile.get('hotkeyConfigPath'),
        'restoreStrategy': restore_strategy(profile),
        'sideLoadedTiles': profile.get('sideLoadedTiles', 'off'),
    })

    # 3. UI build candidate.
    ui_bytes = 0
    try:
        ui = verify_build_candidate(ui_dir, 'native-replacement-fmtv')
        ui_bytes = ui['bytes']
        record('uiBuild', True, {
            'binary': str(ui['binary']),
            'bytes': ui['bytes'],
            'sha256': ui['sha256'],
            'cxxAbi': ui['manifest'].get('cxxAbi', {}).get('status'),
            'glibcVersions': ui['manifest'].get('glibcVersions', []),
        })
    except SystemExit as e:
        record('uiBuild', False, str(e))

    # 4. Supervisor build candidate.
    sup_bytes = 0
    try:
        sup = verify_build_candidate(supervisor_dir, 'alvidaa-supervisor', expected_role='alvidaa-supervisor')
        sup_bytes = sup['bytes']
        record('supervisorBuild', True, {
            'binary': str(sup['binary']),
            'bytes': sup['bytes'],
            'sha256': sup['sha256'],
            'cxxAbi': sup['manifest'].get('cxxAbi', {}).get('status'),
            'glibcVersions': sup['manifest'].get('glibcVersions', []),
        })
    except SystemExit as e:
        record('supervisorBuild', False, str(e))

    # 5. Assets bundle completeness + CJK footprint breakdown.
    assets_bytes = 0
    try:
        assets = collect_assets(assets_dir)
        rels = {a['rel'] for a in assets}
        required = {'fonts.list', 'Inter.ttf', 'wallpaper.rgba'}
        missing = sorted(required - rels)
        assets_bytes = sum(a['bytes'] for a in assets)
        cjk_bytes = sum(a['bytes'] for a in assets if a['rel'] == 'NotoSansCJKsc-Regular.otf')
        record('assets', len(missing) == 0, {
            'dir': str(assets_dir),
            'fileCount': len(assets),
            'totalBytes': assets_bytes,
            'hasCjkFont': cjk_bytes > 0,
            'cjkBytes': cjk_bytes,
            'missingRequired': missing,
        })
    except SystemExit as e:
        record('assets', False, str(e))

    # 6. Boot script POSIX syntax check.
    try:
        boot_bytes = BOOT_SCRIPT_SRC.read_bytes()
        subprocess.run(['sh', '-n'], input=boot_bytes, check=True, capture_output=True)
        record('bootScript', True, {'path': str(BOOT_SCRIPT_SRC), 'bytes': len(boot_bytes)})
    except Exception as e:
        record('bootScript', False, str(e))

    total_bytes = ui_bytes + sup_bytes + assets_bytes
    recommended_free = total_bytes + 32 * 1024 * 1024
    res = {
        'action': 'doctor',
        'ok': ok,
        'footprint': {
            'totalBytes': total_bytes,
            'totalMiB': round(total_bytes / (1024 * 1024), 2),
            'recommendedFreeBytes': recommended_free,
            'recommendedFreeMiB': round(recommended_free / (1024 * 1024), 2),
        },
        'checks': checks,
    }
    if transport_info is not None and transport_info.get('transport'):
        res['transport'] = transport_info['transport']
    return res


def do_trial(trial_dir: str, ui_dir: Path, supervisor_dir: Path, assets_dir: Path,
             profile: dict, backend, guard: NeverTouchGuard,
             duration_s: int, first_frame_timeout_ms: int, keep_trial_dir: bool,
             allow_reboot: bool = False, replace_stage: bool = False,
             apps_dir: str | None = None) -> dict:
    trial_dir = guard.assert_allowed(trial_dir)
    reboot = restore_strategy(profile) == 'reboot'
    if reboot and not allow_reboot:
        raise SystemExit(f'Model profile {profile.get("id")!r} restores stock by rebooting the TV '
                         '(restoreStrategy "reboot"): the trial ends in a reboot. Re-run with --allow-reboot.')
    # The reboot cuts the SSH session: keep the stage so run.log and diag-*.json can be read afterwards.
    keep_trial_dir = keep_trial_dir or reboot
    ui = verify_build_candidate(ui_dir, 'native-replacement-fmtv')
    sup = verify_build_candidate(supervisor_dir, 'alvidaa-supervisor', expected_role='alvidaa-supervisor')
    assets = collect_assets(assets_dir)

    ui_uid = int(profile.get('uiUid', 311))
    effective_apps_dir = guard.assert_allowed(
        apps_dir or default_apps_dir(profile.get('installDir') or DEFAULT_INSTALL_DIR, profile)
    )
    staged_profile = dict(profile)
    staged_profile['installDir'] = trial_dir
    staged_profile['appsDir'] = effective_apps_dir
    if staged_profile.get('runtimeDir') and staged_profile['runtimeDir'] != '/dev/shm':  # noqa: S108
        staged_profile['runtimeDir'] = guard.assert_allowed(f'{trial_dir}/runtime')
    profile_bytes = (json.dumps(staged_profile, indent=2) + '\n').encode('utf-8')

    # Pre-check every ephemeral target path against never-touch.json before writing.
    dirs = [
        (trial_dir, 0o755, '0:0'),
        (f'{trial_dir}/bin', 0o755, '0:0'),
        (f'{trial_dir}/assets', 0o755, '0:0'),
        (f'{trial_dir}/state', 0o700, f'{ui_uid}:{ui_uid}'),
        (f'{trial_dir}/boot-state', 0o700, '0:0'),
        (f'{trial_dir}/runtime', 0o711, '0:0'),
    ]
    for p, _, _ in dirs:
        guard.assert_allowed(p)
    for rel in ('bin/alvidaa-ui', 'bin/alvidaa-supervisor', 'model-profile.json', 'stop', 'run.log'):
        guard.assert_allowed(f'{trial_dir}/{rel}')

    if replace_stage and backend.exists(trial_dir):
        backend.check_rollback_paths([trial_dir], sticky_leaf=posixpath.dirname(trial_dir))
        if not backend.is_real_dir(trial_dir):
            raise RuntimeError(f'Trial stage path is not a directory: {trial_dir}')
        if backend.exists(f'{trial_dir}/manifest.json'):
            raise SystemExit(f'Refusing --replace-stage on {trial_dir}: contains manifest.json (looks like an install directory)')
        backend.remove_tree(trial_dir)

    stage_exists_msg = f'Trial stage already exists at {trial_dir}; inspect/remove it or re-run with --replace-stage'
    try:
        identity = backend.create_stage(trial_dir, trial=True)
    except FileExistsError as exc:
        raise FileExistsError(stage_exists_msg) from exc
    except subprocess.CalledProcessError as exc:
        stderr = exc.stderr.decode('utf-8', errors='replace') if isinstance(exc.stderr, bytes) else (exc.stderr or '')
        if 'File exists' in stderr or backend.exists(trial_dir):
            raise FileExistsError(stage_exists_msg) from exc
        raise
    if not isinstance(identity, str) or not re.fullmatch(r'[0-9]+:[0-9]+', identity):
        raise RuntimeError('No trial directory identity; files retained')
    for p, mode, owner in dirs:
        backend.mkdir(p, mode, owner)
    backend.write_bytes(f'{trial_dir}/bin/alvidaa-supervisor', Path(sup['binary']).read_bytes(), 0o755)
    backend.write_bytes(f'{trial_dir}/bin/alvidaa-ui', Path(ui['binary']).read_bytes(), 0o755)
    backend.write_bytes(f'{trial_dir}/model-profile.json', profile_bytes, 0o644)
    backend.write_assets_tree(f'{trial_dir}/assets', assets)

    run_res = backend.run_ephemeral_trial(trial_dir, duration_s, first_frame_timeout_ms, allow_reboot=reboot)
    post = run_res.get('postRestoreStatus') or {}
    events = run_res.get('events') or []
    last = events[-1] if isinstance(events, list) and events and isinstance(events[-1], dict) else {}
    recovery = last.get('recovery') or {}
    ok = (not run_res.get('skipped') and type(run_res.get('supervisorRc')) is int and run_res['supervisorRc'] == 0
          and run_res.get('firstFrame') is True and isinstance(post, dict) and isinstance(recovery, dict)
          and last.get('stage') == 'supervisor-exit' and last.get('failure') is False
          and recovery.get('ok') is True and recovery.get('overrideRemoved') is True
          and recovery.get('sameBoot') is True and recovery.get('lowerUnchanged') is True
          and post.get('stage') == 'status' and post.get('stockRunning') is True
          and type(post.get('stockCount')) is int and post['stockCount'] == 1
          and type(post.get('stockPid')) is int and post['stockPid'] > 0
          and type(recovery.get('stockPid')) is int and post['stockPid'] == recovery['stockPid']
          and post.get('bootStateIdle') is True and isinstance(last.get('bootId'), str) and bool(last['bootId'])
          and last['bootId'] == post.get('bootId')
          and post.get('overrideMounted') is False and post.get('supervisorRunning') is False
          and post.get('replacementRunning') is False)
    cleaned_up = ok and not keep_trial_dir
    if cleaned_up:
        backend.check_rollback_paths([trial_dir], sticky_leaf=posixpath.dirname(trial_dir))
        backend.remove_tree(trial_dir, expected_identity=identity)
    return {
        'action': 'trial',
        'ok': True if run_res.get('skipped') else (None if reboot else ok),
        'trialDir': trial_dir,
        'cleanedUp': cleaned_up,
        'rebootExpected': reboot,
        'modelProfile': {
            'id': staged_profile.get('id'),
            'soc': staged_profile.get('soc'),
            'runtimeDir': staged_profile.get('runtimeDir', '/dev/shm'),  # noqa: S108
            'appsDir': effective_apps_dir,
        },
        'uiSha256': ui['sha256'],
        'supervisorSha256': sup['sha256'],
        'assetCount': len(assets),
        'run': run_res,
    }


NATIVE_APP_ID_RE = native_app_pkg.NATIVE_APP_ID_RE
NATIVE_APP_ENV_KEY_RE = native_app_pkg.NATIVE_APP_ENV_KEY_RE
DISALLOWED_NATIVE_ENV_KEYS = native_app_pkg.DISALLOWED_NATIVE_ENV_KEYS
MAX_NATIVE_APP_FILES = native_app_pkg.MAX_NATIVE_APP_FILES
MAX_NATIVE_APP_BYTES = native_app_pkg.MAX_NATIVE_APP_BYTES
MAX_NATIVE_ICON_SRC_BYTES = native_app_pkg.MAX_NATIVE_ICON_SRC_BYTES
MAX_NATIVE_ICON_OUT_BYTES = native_app_pkg.MAX_NATIVE_ICON_OUT_BYTES
NATIVE_ICON_MAX_DIM = native_app_pkg.NATIVE_ICON_MAX_DIM

_is_valid_fra_icon = native_app_pkg.is_valid_fra_icon
_encode_fra_from_rgba = native_app_pkg.encode_fra_from_rgba
_convert_native_icon_to_fra = native_app_pkg.convert_native_icon_to_fra
_is_safe_native_rel_path = native_app_pkg.is_safe_native_rel_path
_check_native_exec_header = native_app_pkg.check_native_exec_header
default_apps_dir = native_app_pkg.default_apps_dir
default_app_data_dir = native_app_pkg.default_app_data_dir


def extract_native_app_package(source: Path, dest_dir: Path) -> Path:
    try:
        return native_app_pkg.extract_native_app_package(source, dest_dir)
    except ValueError as exc:
        raise SystemExit(str(exc)) from exc


def validate_native_app_dir(pkg_dir: Path, *, allow_any_arch: bool = False,
                            work_dir: Path | None = None) -> tuple[dict, list[dict]]:
    return native_app_pkg.validate_native_app_dir(
        pkg_dir,
        allow_any_arch=allow_any_arch,
        work_dir=work_dir,
        fmtv_image_dir=HERE.parent / 'fmtv/image',
    )


def do_install_app(source: Path, apps_dir: str, install_dir: str, backend,
                   guard: NeverTouchGuard, *, allow_any_arch: bool = False,
                   ui_uid: int = 311, ui_gid: int | None = None,
                   app_data_dir: str | None = None) -> dict:
    apps_dir = guard.assert_allowed(apps_dir)
    data_root = guard.assert_allowed(app_data_dir or default_app_data_dir(apps_dir))
    data_gid = ui_uid if ui_gid is None else ui_gid
    with tempfile.TemporaryDirectory(prefix='alvidaa-app-pkg-') as tmp:
        tmp_path = Path(tmp)
        extract_dir = tmp_path / 'pkg'
        extract_dir.mkdir()
        icon_work = tmp_path / 'icon'
        pkg_dir = extract_native_app_package(source, extract_dir)
        try:
            summary, files = validate_native_app_dir(
                pkg_dir, allow_any_arch=allow_any_arch, work_dir=icon_work
            )
        except ValueError as exc:
            raise SystemExit(f'Invalid native app package: {exc}') from exc

        app_dir = guard.assert_allowed(posixpath.join(apps_dir, summary['id']))
        per_app_data = guard.assert_allowed(posixpath.join(data_root, summary['id']))
        sup_path = f'{install_dir}/bin/alvidaa-supervisor'
        need_mkdir_apps = not backend.exists(apps_dir)
        need_mkdir_data = not backend.exists(data_root)
        anchors_to_unlock: list[str] = []
        for needed, target_dir in ((need_mkdir_apps, apps_dir), (need_mkdir_data, data_root)):
            if needed:
                anc = posixpath.dirname(target_dir.rstrip('/'))
                if anc and anc != '/' and anc not in anchors_to_unlock:
                    anchors_to_unlock.append(anc)
        unlocked: list[str] = []
        try:
            for anc in anchors_to_unlock:
                if backend.dir_immutable(anc, supervisor_path=sup_path):
                    if not backend.set_dir_immutable(anc, False, supervisor_path=sup_path):
                        raise RuntimeError(f'Cannot clear immutable flag on {anc} to create native app dirs')
                    unlocked.append(anc)
            if need_mkdir_apps:
                backend.check_rollback_paths([posixpath.dirname(apps_dir.rstrip('/'))])
                backend.mkdir(apps_dir, 0o755, '0:0')
            if need_mkdir_data:
                backend.check_rollback_paths([posixpath.dirname(data_root.rstrip('/'))])
                backend.mkdir(data_root, 0o755, '0:0')
        finally:
            for anc in reversed(unlocked):
                backend.set_dir_immutable(anc, True, supervisor_path=sup_path)

        backend.check_rollback_paths([apps_dir, data_root])
        backend.write_app_tree(app_dir, files)
        # Ensure persistent writable HOME/data directory exists without wiping
        # existing saves/configs on upgrade.
        data_owner = f'{ui_uid}:{data_gid}' if summary['runAs'] == 'ui' else '0:0'
        backend.mkdir(per_app_data, 0o700, data_owner)
        backend.sync()
    return {
        'ok': True,
        'action': 'install-app',
        'installed': True,
        'appsDir': apps_dir,
        'appDir': app_dir,
        'appDataDir': per_app_data,
        **summary,
    }


def do_list_apps(apps_dir: str, backend, guard: NeverTouchGuard) -> dict:
    norm = guard.normalize_tv_path(apps_dir)
    apps = []
    for app_id in backend.list_subdirs(norm):
        app_dir = posixpath.join(norm, app_id)
        manifest_tv = posixpath.join(app_dir, 'app.json')
        entry: dict = {'id': app_id, 'tileId': f'native_{app_id}', 'appDir': app_dir}
        if not NATIVE_APP_ID_RE.fullmatch(app_id):
            entry.update({'valid': False, 'error': 'invalid app directory id'})
            apps.append(entry)
            continue
        if not backend.exists(manifest_tv):
            entry.update({'valid': False, 'error': 'missing app.json'})
            apps.append(entry)
            continue
        try:
            doc = native_app_pkg.parse_app_manifest_bytes(backend.read_bytes(manifest_tv), expected_id=app_id)
            entry.update({
                'valid': True,
                'name': doc.get('name', app_id),
                'exec': doc.get('exec', ''),
                'runAs': doc.get('runAs', 'ui'),
                'homeKey': doc.get('homeKey', 'sigterm'),
            })
        except Exception as exc:
            entry.update({'valid': False, 'error': str(exc)})
        apps.append(entry)
    return {
        'ok': True,
        'action': 'list-apps',
        'appsDir': norm,
        'apps': apps,
        'count': len(apps),
    }


def do_remove_app(app_id: str, apps_dir: str, backend, guard: NeverTouchGuard, *,
                  purge_data: bool = False, app_data_dir: str | None = None) -> dict:
    if not isinstance(app_id, str) or not NATIVE_APP_ID_RE.fullmatch(app_id):
        raise SystemExit(f'Invalid native app id: {app_id!r}')
    apps_dir = guard.assert_allowed(apps_dir)
    app_dir = guard.assert_allowed(posixpath.join(apps_dir, app_id))
    data_root = guard.assert_allowed(app_data_dir or default_app_data_dir(apps_dir))
    per_app_data = guard.assert_allowed(posixpath.join(data_root, app_id))
    app_present = backend.exists(app_dir)
    data_present = purge_data and backend.exists(per_app_data)
    if not app_present and not data_present:
        raise SystemExit(f'Native app not installed: {app_dir}')
    # Everything is checked before anything is removed.
    if app_present:
        if not backend.is_real_dir(app_dir) or not backend.exists(posixpath.join(app_dir, 'app.json')):
            raise SystemExit(f'Refusing to remove {app_dir}: not a real native app directory containing app.json')
        backend.check_rollback_paths([app_dir])
    if data_present:
        # The data folder belongs to the app's own user by design, so trust comes from its
        # root-owned parent: only root can put an entry there, and it must be a real directory.
        backend.check_rollback_paths([data_root])
        if not backend.is_real_dir(per_app_data):
            raise SystemExit(f'Refusing to purge {per_app_data}: not a real directory')
    if app_present:
        backend.remove_tree(app_dir)
    if data_present:
        backend.remove_tree(per_app_data)
    data_purged = bool(data_present)
    backend.sync()
    return {
        'ok': True,
        'action': 'remove-app',
        'removed': bool(app_present),
        'id': app_id,
        'tileId': f'native_{app_id}',
        'appsDir': apps_dir,
        'appDir': app_dir,
        'appDataDir': per_app_data,
        'dataPurged': data_purged,
    }


def make_backend(args, guard: NeverTouchGuard):
    if args.local_root:
        return LocalRootBackend(args.local_root, guard)
    if args.host:
        if not args.execute:
            raise SystemExit('Live TV operations require --execute (use `plan`, `doctor`, or `--local-root` for offline dry-run)')
        if getattr(args, 'transport', 'ssh') == 'su':
            return VidaaSuBackend(
                args.host,
                guard,
                su_bin=getattr(args, 'su_bin', DEFAULT_SU_BIN),
                cmd_port=getattr(args, 'su_cmd_port', DEFAULT_SU_CMD_PORT),
                shell_port=getattr(args, 'su_shell_port', DEFAULT_SU_SHELL_PORT),
            )
        if not args.key or not args.known_hosts:
            raise SystemExit('Live TV operations require --key and --known-hosts')
        return SshBackend(args.host, args.port, args.key, args.known_hosts, guard)
    raise SystemExit('Specify either --local-root <dir> (offline) or --host <ip> --key <k> --known-hosts <kh> --execute (or --transport su)')


def note_path_warnings(res: dict, backend) -> None:
    paths = sorted(getattr(backend, 'path_warnings', ()))
    if paths:
        res['pathWarnings'] = [f'{p} is a vendor data mount root writable by other users; '
                               'only the root-owned entries below it are protected' for p in paths]
    hooks = sorted(getattr(backend, 'hook_warnings', ()))
    if hooks:
        res.setdefault('pathWarnings', []).extend(
            f'{p} (the boot hook) is not root-owned: whoever owns it can already run code as root at boot' for p in hooks)


def main(argv: list[str] | None = None) -> int:
    guard = NeverTouchGuard()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        'action',
        choices=[
            'package', 'plan', 'doctor', 'trial', 'install', 'upgrade',
            'disable', 'enable', 'uninstall', 'status',
            'install-app', 'list-apps', 'remove-app',
        ],
    )
    parser.add_argument('target', nargs='?', default=None,
                        help='App directory/.tar.gz for `install-app`, or app id for `remove-app`')
    parser.add_argument('--model-profile', default='auto',
                        help='Optional model profile ID from models.json. Default "auto": auto-probes the TV '
                             'directly on live --host --execute runs (no models.json entry required), otherwise '
                             'uses the registry default for offline plan/doctor/local-root')
    parser.add_argument('--models-json', type=Path, default=MODELS_JSON_PATH,
                        help='Path to models.json registry (only needed when passing an explicit --model-profile)')
    parser.add_argument('--install-dir', default=None,
                        help='Persistent install directory on TV (defaults to probed or profile installDir)')
    parser.add_argument('--apps-dir', default=None,
                        help='Sideloaded native apps directory on TV (defaults to <parent-of-installDir>/apps)')
    parser.add_argument('--allow-any-arch', action='store_true',
                        help='Allow non-ARMv7 ELF binaries in `install-app` (for offline host tests)')
    parser.add_argument('--purge-data', action='store_true',
                        help='Also remove persistent <base>/app-data/<id> saves/configs during `remove-app`')
    parser.add_argument('--trial-dir', default=None,
                        help='Ephemeral staging directory for `trial` (defaults to /dev/shm/alvidaa-trial or <runtimeDir>/alvidaa-trial)')
    parser.add_argument('--trial-seconds', type=int, default=15,
                        help='Bounded duration in seconds before the supervisor starts restoring stock (default: 15)')
    parser.add_argument('--first-frame-timeout-ms', type=int, default=20000,
                        help='Startup first-frame deadline in ms for `trial` (default: 20000)')
    parser.add_argument('--keep-trial-dir', action='store_true',
                        help='Keep the ephemeral trial directory after `trial` completes (for debugging)')
    parser.add_argument('--replace-stage', action='store_true',
                        help='Remove an existing trusted trial stage directory before `trial` (useful after a kept reboot trial)')
    parser.add_argument('--allow-reboot', action='store_true',
                        help='Allow `trial`, `disable` and `uninstall` on a restoreStrategy "reboot" profile: '
                             'uninstall defers to a manual power cycle; trial/disable may reboot (trial exit code 3: inconclusive until the kept '
                             'stage is read after the reboot)')
    parser.add_argument('--bundle', type=Path, default=None,
                        help='Portable ARMv7 release bundle (.tar.gz) created by `package` '
                             '(replaces --ui-dir, --supervisor-dir, and --assets-dir)')
    parser.add_argument('--output', type=Path, default=DEFAULT_BUNDLE_PATH,
                        help='Output .tar.gz path for `package` (default: firmware/directfb-launcher/alvidaa-directfb-armv7.tar.gz)')
    parser.add_argument('--ui-dir', type=Path, default=None,
                        help='Build directory containing native-replacement-fmtv + build.json '
                             '(defaults to firmware/directfb-launcher/alvidaa-candidate or alvidaa-gpu-armv7)')
    parser.add_argument('--supervisor-dir', type=Path, default=None,
                        help='Build directory containing alvidaa-supervisor + build.json '
                             '(defaults to firmware/directfb-launcher/alvidaa-supervisor-candidate or alvidaa-supervisor-armv7)')
    parser.add_argument('--assets-dir', type=Path, default=ROOT / 'firmware/directfb-launcher/assets',
                        help='Static assets directory (generate via tv-runner/prepare-assets.py)')
    parser.add_argument('--hook-script', default=None, help='Optional shell boot script on TV to hook reversibly')
    parser.add_argument('--ipk-path', default=None,
                        help='Optional boot IPK archive on TV (e.g. /APPS/installer.ipk, or "auto" to auto-detect) to hook reversibly')
    parser.add_argument('--auto-hook', action='store_true',
                        help='On install, auto-detect an unhooked persistent boot entry (/APPS/installer.ipk or known shell hook)')
    parser.add_argument('--curtain-sec', type=int, default=DEFAULT_CURTAIN_SEC,
                        help=f'Stock hisenseUI black boot curtain duration in uptime seconds (default: {DEFAULT_CURTAIN_SEC})')
    parser.add_argument('--keep-profile', action='store_true',
                        help='On upgrade, preserve the existing on-TV model-profile.json instead of overwriting it')
    parser.add_argument('--no-enable', action='store_true', help='Stage install without creating enabled flag')
    parser.add_argument('--clear-fallback', action='store_true',
                        help='Clear the per-boot fallback marker and the reboot-restore cooldown marker on enable')
    parser.add_argument('--keep-prefs', action='store_true', help='Backup alvidaa-prefs.json before uninstall')
    parser.add_argument('--local-root', type=Path, default=None, help='Offline local root directory representing TV /')
    parser.add_argument('--transport', choices=['ssh', 'su'], default='ssh',
                        help='Live TV transport backend: ssh (default) or su (vidaa-su for TVs without Dropbear)')
    parser.add_argument('--su-bin', default=os.environ.get('VIDAA_SU_BIN') or DEFAULT_SU_BIN,
                        help='Path to vidaa-su client binary for --transport su (default: $VIDAA_SU_BIN or vidaa-su)')
    parser.add_argument('--su-cmd-port', type=int, default=DEFAULT_SU_CMD_PORT,
                        help=f'vidaa-su command lane TCP port (default: {DEFAULT_SU_CMD_PORT})')
    parser.add_argument('--su-shell-port', type=int, default=DEFAULT_SU_SHELL_PORT,
                        help=f'vidaa-su shell lane TCP port for pre-send fallback (default: {DEFAULT_SU_SHELL_PORT})')
    parser.add_argument('--host', default=None, help='TV LAN IP for live SSH or vidaa-su deployment')
    parser.add_argument('--port', type=int, default=8008, help='TV SSH port (default 8008)')
    parser.add_argument('--key', type=Path, default=None, help='SSH private key path')
    parser.add_argument('--known-hosts', type=Path, default=None, help='SSH known_hosts path')
    parser.add_argument('--execute', action='store_true', help='Required to execute live SSH or vidaa-su changes on a TV')
    args = parser.parse_args(argv)

    with contextlib.ExitStack() as stack:
        if args.bundle is not None:
            if args.action == 'package':
                raise SystemExit('Do not pass --bundle to `package`')
            bundle_tmp = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix='alvidaa-bundle-')))
            args.ui_dir, args.supervisor_dir, args.assets_dir = extract_bundle(args.bundle, bundle_tmp)
        else:
            if args.ui_dir is None:
                args.ui_dir = default_candidate_dir(DEFAULT_UI_DIR, LEGACY_UI_DIR)
            if args.supervisor_dir is None:
                args.supervisor_dir = default_candidate_dir(DEFAULT_SUPERVISOR_DIR, LEGACY_SUPERVISOR_DIR)

        if args.action == 'package':
            res = package_bundle(args.ui_dir, args.supervisor_dir, args.assets_dir, args.output)
            print(json.dumps(res, indent=2))
            return 0

        live = bool(args.host and args.execute and args.local_root is None)
        backend = make_backend(args, guard) if live else None
        if args.model_profile == 'auto':
            if backend is not None:
                profile = probe_tv_profile(backend)
                print(
                    f'Auto-probed TV config: {profile["id"]} '
                    f'(proc={profile["procName"]}, installDir={profile["installDir"]}, '
                    f'restore={profile["restoreStrategy"]}, hotkeys={profile["hotkeyConfigPath"]})',
                    file=sys.stderr,
                )
            else:
                profile = load_model_profile(args.models_json, None)
        else:
            profile = load_model_profile(args.models_json, args.model_profile)
        install_dir = guard.assert_allowed(args.install_dir or profile['installDir'])

        if args.action == 'doctor':
            if backend is not None and isinstance(backend, VidaaSuBackend):
                transport_info = backend.transport_info()
            elif args.transport == 'su':
                transport_info = {
                    'transport': 'su',
                    'host': args.host,
                    'suBin': args.su_bin,
                    'cmdPort': args.su_cmd_port,
                    'shellPort': args.su_shell_port,
                }
            else:
                transport_info = {
                    'transport': 'ssh',
                    'host': args.host,
                    'port': args.port,
                }
            res = do_doctor(
                install_dir, args.ui_dir, args.supervisor_dir, args.assets_dir, profile, guard,
                transport_info=transport_info, backend=backend,
            )
            print(json.dumps(res, indent=2))
            return 0 if res['ok'] else 1

        if args.action == 'plan':
            plan_ipk = None if args.ipk_path == 'auto' else args.ipk_path
            plan = build_install_plan(install_dir, args.ui_dir, args.supervisor_dir, args.assets_dir,
                                      args.hook_script, plan_ipk, guard, model_profile=profile)
            printable = {k: v for k, v in plan.items() if k != 'files'}
            printable['files'] = [
                {k: str(v) if isinstance(v, Path) else v for k, v in f.items() if k != 'data'}
                for f in plan['files']
            ]
            print(json.dumps(printable, indent=2))
            return 0

        backend = backend or make_backend(args, guard)
        migrating = args.install_dir is None and legacy_install_present(install_dir, backend)
        if migrating and args.action != 'install':
            install_dir = LEGACY_INSTALL_DIR
            print(f'Using the existing install at {LEGACY_INSTALL_DIR}. '
                  f'Run `install` to move it to {DEFAULT_INSTALL_DIR}.', file=sys.stderr)
        if args.action == 'trial':
            trial_dir = args.trial_dir or default_trial_dir(profile)
            apps_dir = args.apps_dir or default_apps_dir(install_dir, profile)
            try:
                res = do_trial(
                    trial_dir, args.ui_dir, args.supervisor_dir, args.assets_dir,
                    profile, backend, guard,
                    duration_s=max(3, args.trial_seconds),
                    first_frame_timeout_ms=max(1000, args.first_frame_timeout_ms),
                    keep_trial_dir=args.keep_trial_dir,
                    allow_reboot=args.allow_reboot,
                    replace_stage=args.replace_stage,
                    apps_dir=apps_dir,
                )
            except FileExistsError as exc:
                raise SystemExit(str(exc)) from exc
            note_path_warnings(res, backend)
            print(json.dumps(res, indent=2))
            if res['ok'] is None:
                return 3
            return 0 if res['ok'] else 1
        if args.action == 'install':
            if migrating and not args.hook_script and args.ipk_path in (None, 'auto'):
                # Keep booting the same way: hook the target the old install used.
                old_hook = json.loads(backend.read_bytes(f'{LEGACY_INSTALL_DIR}/manifest.json')).get('hook') or {}
                if old_hook.get('type') in ('shell', 'ipk') and old_hook.get('target'):
                    args.auto_hook = False
                    args.hook_script = old_hook['target'] if old_hook['type'] == 'shell' else None
                    args.ipk_path = old_hook['target'] if old_hook['type'] == 'ipk' else None
            if args.auto_hook or args.ipk_path == 'auto':
                if args.hook_script or (args.ipk_path and args.ipk_path != 'auto'):
                    raise SystemExit('Do not combine --auto-hook with an explicit --hook-script or --ipk-path')
                detected_shell, detected_ipk = detect_boot_hook(backend)
                args.hook_script = detected_shell
                args.ipk_path = detected_ipk
                if detected_ipk or detected_shell:
                    print(f'Auto-detected boot hook: {detected_ipk or detected_shell}', file=sys.stderr)
                else:
                    print('Auto-hook: no unhooked boot entry found on TV; staging without boot hook', file=sys.stderr)
            plan = build_install_plan(install_dir, args.ui_dir, args.supervisor_dir, args.assets_dir,
                                      args.hook_script, args.ipk_path, guard, model_profile=profile)
            if migrating:
                require_migration_space(plan, backend)
                # The plan is already validated, so the old install is only removed once the new one can go on.
                print(f'Moving the existing install from {LEGACY_INSTALL_DIR} to {install_dir}', file=sys.stderr)
                do_uninstall(LEGACY_INSTALL_DIR, backend, keep_prefs=True, profile=profile,
                             allow_reboot=args.allow_reboot)
            res = do_install(plan, backend, enable=not args.no_enable, curtain_sec=args.curtain_sec)
            if args.install_dir is None and install_dir == DEFAULT_INSTALL_DIR:
                adopted = adopt_legacy_leftovers(install_dir, backend, profile)
                if migrating or adopted['prefsRestored'] or adopted['appsMoved'] or adopted['appsLeft']:
                    res['migratedFrom'] = {'installDir': LEGACY_INSTALL_DIR, **adopted}
        elif args.action == 'upgrade':
            res = do_upgrade(
                install_dir, args.ui_dir, args.supervisor_dir, args.assets_dir,
                profile, backend, guard, keep_profile=args.keep_profile,
            )
        elif args.action == 'disable':
            res = do_disable(install_dir, backend, profile, allow_reboot=args.allow_reboot)
        elif args.action == 'enable':
            res = do_enable(install_dir, backend, clear_fallback=args.clear_fallback)
        elif args.action == 'uninstall':
            res = do_uninstall(install_dir, backend, keep_prefs=args.keep_prefs, profile=profile,
                               allow_reboot=args.allow_reboot, hook_script=args.hook_script, ipk_path=args.ipk_path)
        elif args.action == 'status':
            res = do_status(install_dir, backend)
        elif args.action == 'install-app':
            if not args.target:
                raise SystemExit('`install-app` requires a package directory or .tar.gz path')
            apps_dir = args.apps_dir or default_apps_dir(install_dir, profile)
            ui_uid = int(profile.get('uiUid', 311))
            res = do_install_app(
                Path(args.target), apps_dir, install_dir, backend, guard,
                allow_any_arch=args.allow_any_arch,
                ui_uid=ui_uid,
                ui_gid=ui_uid,
            )
        elif args.action == 'list-apps':
            apps_dir = args.apps_dir or default_apps_dir(install_dir, profile)
            res = do_list_apps(apps_dir, backend, guard)
        elif args.action == 'remove-app':
            if not args.target:
                raise SystemExit('`remove-app` requires an app id')
            apps_dir = args.apps_dir or default_apps_dir(install_dir, profile)
            res = do_remove_app(args.target, apps_dir, backend, guard, purge_data=args.purge_data)
        else:
            raise AssertionError('unreachable')

        note_path_warnings(res, backend)
        print(json.dumps(res, indent=2))
        return 0


if __name__ == '__main__':
    sys.exit(main())
