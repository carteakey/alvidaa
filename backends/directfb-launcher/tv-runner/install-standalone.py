#!/usr/bin/env python3
"""Safe, reversible boot-time installer/uninstaller for the standalone DirectFB launcher.

Strictly enforces tools/launcher-host/never-touch.json on every target TV path.
Supports offline staging and integration testing via --local-root <dir> (zero SSH)
and dry-run planning by default; live TV changes require --host ... --execute.
"""

from pathlib import Path
import argparse
import fnmatch
import gzip
import hashlib
import io
import json
import os
import posixpath
import secrets
import shlex
import shutil
import stat
import subprocess
import sys
import tarfile
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
NEVER_TOUCH_PATH = ROOT / 'tools/launcher-host/never-touch.json'
MODELS_JSON_PATH = HERE.parent / 'models.json'
BOOT_SCRIPT_SRC = HERE / 'alvidaa-directfb-boot.sh'
HOOK_FRAGMENT_SRC = HERE / 'alvidaa-directfb-hook.sh'

DEFAULT_MODEL_PROFILE = 'mtk9602-hisenseui'
DEFAULT_INSTALL_DIR = '/var/local/alvidaa/directfb'
HOOK_BEGIN = '# BEGIN ALVIDAA_DIRECTFB_LAUNCHER_V1'
HOOK_END = '# END ALVIDAA_DIRECTFB_LAUNCHER_V1'
IPK_ANCHOR = b'echo "--- native Home: no extra launcher server ---"\n  '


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


def render_hook_fragment(install_dir: str) -> bytes:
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


def patch_ipk_postinst(ipk_data: bytes, fragment: bytes, remove: bool = False) -> bytes:
    """Insert or remove only the delimited DirectFB launcher boot fragment in an IPK postinst."""
    entries = _ar_members(ipk_data)
    if [name for name, _, _ in entries].count('control.tar.gz') != 1:
        raise ValueError('Expected exactly one control.tar.gz member in IPK')
    installed_block = IPK_ANCHOR + fragment + b'  '

    output = bytearray(b'!<arch>\n')
    patched = False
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
                        subprocess.run(['sh', '-n'], input=content, check=True, capture_output=True)
                        info.size = len(content)
                        patched = True
                    dest.addfile(info, io.BytesIO(content) if content is not None else None)
            body = gzip.compress(out_buf.getvalue(), mtime=0)
            header = header[:48] + str(len(body)).encode('ascii').ljust(10) + header[58:]
        output.extend(header + body + (b'\n' if len(body) % 2 else b''))
    if not patched:
        raise ValueError('Missing postinst in IPK')
    result = bytes(output)
    orig_other = {n: b for n, _, b in entries if n != 'control.tar.gz'}
    new_other = {n: b for n, _, b in _ar_members(result) if n != 'control.tar.gz'}
    if orig_other != new_other:
        raise AssertionError('Non-control IPK payload changed unexpectedly')
    return result


# --- Target filesystem backends (offline local-root vs SSH) ---

def rollback_components(guard, paths: list[str]) -> list[str]:
    components = set()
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

    def check_rollback_paths(self, paths: list[str]) -> None:
        for path in rollback_components(self.guard, paths):
            try:
                st = (self.root / path.lstrip('/')).lstat()
            except FileNotFoundError:
                continue
            if (not (stat.S_ISDIR(st.st_mode) or stat.S_ISREG(st.st_mode) and st.st_nlink == 1)
                    or st.st_uid != os.geteuid() or st.st_mode & 0o022):
                raise RuntimeError(f'Untrusted rollback path {path}; manual recovery required')

    def is_real_dir(self, path: str) -> bool:
        return stat.S_ISDIR((self.root / path.lstrip('/')).lstat().st_mode)

    def read_prefs(self, path: str) -> bytes | None:
        # State belongs to the UI; its file names are not privileged references.
        try:
            with os.fdopen(os.open(self.root / path.lstrip('/'), os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), 'rb') as f:
                st = os.fstat(f.fileno())
                if not stat.S_ISREG(st.st_mode) or st.st_nlink != 1 or st.st_uid != os.geteuid():
                    raise RuntimeError('Untrusted preferences file; manual recovery required')
                return f.read()
        except FileNotFoundError:
            return None

    def exists(self, tv_path: str) -> bool:
        return self._host_path(tv_path, for_write=False).exists()

    def read_bytes(self, tv_path: str) -> bytes:
        return self._host_path(tv_path, for_write=False).read_bytes()

    def mkdir(self, tv_path: str, mode: int, owner: str | None = None) -> None:
        hp = self._host_path(tv_path, for_write=True)
        hp.mkdir(parents=True, exist_ok=True)
        os.chmod(hp, mode)
        _ = owner  # Non-root host tests do not chown.

    def write_bytes(self, tv_path: str, data: bytes, mode: int) -> None:
        hp = self._host_path(tv_path, for_write=True)
        hp.parent.mkdir(parents=True, exist_ok=True)
        tmp = hp.with_name(hp.name + f'.tmp.{os.getpid()}')
        tmp.write_bytes(data)
        os.chmod(tmp, mode)
        os.replace(tmp, hp)

    def remove_file(self, tv_path: str) -> None:
        hp = self._host_path(tv_path, for_write=True)
        if hp.is_file() or hp.is_symlink():
            hp.unlink()

    def remove_tree(self, tv_path: str) -> None:
        hp = self._host_path(tv_path, for_write=True)
        if hp.exists():
            shutil.rmtree(hp)

    def run_supervisor_cmd(self, supervisor_tv_path: str, args: list[str]) -> dict:
        _ = (supervisor_tv_path, args)
        return {'skipped': True, 'reason': 'offline local-root backend'}

    def write_assets_tree(self, tv_assets_dir: str, assets: list[dict]) -> None:
        self.mkdir(tv_assets_dir, 0o755, '0:0')
        for a in assets:
            tv_path = f'{tv_assets_dir}/{a["rel"]}'
            self.write_bytes(tv_path, Path(a['src']).read_bytes(), 0o644)

    def run_ephemeral_trial(self, trial_dir: str, duration_s: int, first_frame_timeout_ms: int) -> dict:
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

    def check_rollback_paths(self, paths: list[str]) -> None:
        # Check parents first. No less-privileged process can replace the next component.
        names = ' '.join(shlex.quote(p) for p in rollback_components(self.guard, paths))
        cmd = (remote_applet('stat') + 'for p in ' + names + '; do [ ! -L "$p" ] || exit 1; [ -e "$p" ] || continue; '
               'attrs=$(tv_stat -c "%u %a %h" "$p") || exit 1; set -- $attrs; [ "$#" = 3 ] && [ "$1" = 0 ] && '
               '[ $((0$2 & 022)) = 0 ] && { [ -d "$p" ] || { [ -f "$p" ] && [ "$3" = 1 ]; }; } || exit 1; done')
        if self._run(cmd, check=False).returncode != 0:
            raise RuntimeError('Untrusted rollback path; keep files and recover manually')

    def is_real_dir(self, path: str) -> bool:
        p = shlex.quote(self.guard.normalize_tv_path(path))
        return self._run(f'test ! -L {p} && test -d {p}', check=False).returncode == 0

    def read_prefs(self, path: str) -> bytes | None:
        # Pin the UI-controlled name in a root-only directory before inspecting or reading it.
        # Linking physically leaves the original in place and never traverses a final symlink.
        backup = posixpath.join(posixpath.dirname(posixpath.dirname(path)), 'backup')
        cmd = (f'p={shlex.quote(self.guard.normalize_tv_path(path))}; [ ! -L "$p" ] || exit 1; '
               '[ -e "$p" ] || exit 3; ' + private_staging_dir(backup) + remote_applet('stat') +
               'ln -P "$p" "$d/file" && [ ! -L "$d/file" ] && [ -f "$d/file" ] && '
               'owner=$(tv_stat -c %u "$d/file") && parent_owner=$(tv_stat -c %u "${p%/*}") && '
               '[ -n "$owner" ] && [ "$owner" = "$parent_owner" ] && '
               'links=$(tv_stat -c %h "$d/file") && [ "$links" = 2 ] && cat "$d/file" || exit 1')
        r = self._run(cmd, check=False)
        if r.returncode == 3:
            return None
        if r.returncode != 0:
            raise RuntimeError('Cannot safely read preferences; files retained for manual recovery')
        return r.stdout

    def exists(self, tv_path: str) -> bool:
        norm = self.guard.normalize_tv_path(tv_path)
        r = self._run(f'test -e {shlex.quote(norm)}', check=False)
        return r.returncode == 0

    def read_bytes(self, tv_path: str) -> bytes:
        norm = self.guard.normalize_tv_path(tv_path)
        return self._run(f'cat {shlex.quote(norm)}').stdout

    def mkdir(self, tv_path: str, mode: int, owner: str | None = None) -> None:
        norm = self.guard.assert_allowed(tv_path)
        cmd = f'mkdir -p {shlex.quote(norm)} && chmod {oct(mode)[2:]} {shlex.quote(norm)}'
        if owner:
            cmd += f' && chown {shlex.quote(owner)} {shlex.quote(norm)}'
        self._run(cmd)

    def write_bytes(self, tv_path: str, data: bytes, mode: int) -> None:
        norm = self.guard.assert_allowed(tv_path)
        parent = posixpath.dirname(norm)
        self.guard.assert_allowed(parent)
        cmd = (f'mkdir -p {shlex.quote(parent)} || exit 1; ' + private_staging_dir(parent) +
               f'cat > "$d/file" && chmod {mode:o} "$d/file" && [ ! -d {shlex.quote(norm)} ] && '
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

    def remove_file(self, tv_path: str) -> None:
        norm = self.guard.assert_allowed(tv_path)
        self._run(f'rm -f {shlex.quote(norm)}')

    def remove_tree(self, tv_path: str) -> None:
        norm = self.guard.assert_allowed(tv_path)
        if norm in ('/', '/var', '/var/local', '/var/local/alvidaa', '/APPS', '/APPS/alvidaa', '/dev', '/dev/shm'):
            raise NeverTouchError(f'Refusing broad recursive delete of {norm}')
        self._run(f'rm -rf {shlex.quote(norm)}')

    def run_supervisor_cmd(self, supervisor_tv_path: str, args: list[str]) -> dict:
        norm = self.guard.normalize_tv_path(supervisor_tv_path)
        quoted = ' '.join(shlex.quote(a) for a in [norm] + args)
        r = self._run(quoted, check=False)
        out = r.stdout.decode('utf-8', errors='replace').strip()
        try:
            return {'rc': r.returncode, 'json': json.loads(out.splitlines()[-1]) if out else None}
        except json.JSONDecodeError:
            return {'rc': r.returncode, 'stdout': out, 'stderr': r.stderr.decode('utf-8', errors='replace')}

    def run_ephemeral_trial(self, trial_dir: str, duration_s: int, first_frame_timeout_ms: int) -> dict:
        norm = self.guard.assert_allowed(trial_dir)
        q = shlex.quote(norm)
        script = (
            f'set -u; ROOT={q}; '
            'rm -f "$ROOT/stop" "$ROOT/run.log" "$ROOT/runtime/supervisor.pid" "$ROOT/boot-state/fallback.json"; '
            'cleanup() { touch "$ROOT/stop" 2>/dev/null || true; }; trap cleanup EXIT; '
            '"$ROOT/bin/alvidaa-supervisor" --run '
            '--profile "$ROOT/model-profile.json" '
            '--ui "$ROOT/bin/alvidaa-ui" '
            '--assets "$ROOT/assets" '
            '--state "$ROOT/state" '
            '--boot-state "$ROOT/boot-state" '
            '--stop-file "$ROOT/stop" '
            '--pid-file "$ROOT/runtime/supervisor.pid" '
            f'--first-frame-timeout-ms {int(first_frame_timeout_ms)} '
            '>"$ROOT/run.log" 2>&1 & '
            'SUP_PID=$!; '
            f'elapsed=0; limit={int(duration_s)}; '
            'while [ "$elapsed" -lt "$limit" ]; do '
            '  if ! kill -0 "$SUP_PID" 2>/dev/null; then break; fi; '
            '  sleep 1; elapsed=$((elapsed + 1)); '
            'done; '
            'touch "$ROOT/stop"; '
            'wait "$SUP_PID"; SUP_RC=$?; '
            'sleep 2; '
            'echo "__ALVIDAA_RC__=$SUP_RC"; '
            'echo "__ALVIDAA_STATUS__"; '
            '"$ROOT/bin/alvidaa-supervisor" --status --profile "$ROOT/model-profile.json" '
            '--boot-state "$ROOT/boot-state" --pid-file "$ROOT/runtime/supervisor.pid"; '
            'echo "__ALVIDAA_LOG__"; '
            'cat "$ROOT/run.log"'
        )
        r = self._run(script, check=False, timeout=max(90, int(duration_s) + 60))
        raw = r.stdout.decode('utf-8', errors='replace')
        sup_rc = r.returncode
        status_json = None
        events = []
        raw_log_lines = []
        section = 'pre'
        for line in raw.splitlines():
            if line.startswith('__ALVIDAA_RC__='):
                try:
                    sup_rc = int(line.split('=', 1)[1].strip())
                except ValueError:
                    pass
                continue
            if line == '__ALVIDAA_STATUS__':
                section = 'status'
                continue
            if line == '__ALVIDAA_LOG__':
                section = 'log'
                continue
            if section == 'status' and line.strip():
                try:
                    status_json = json.loads(line.strip())
                except json.JSONDecodeError:
                    pass
            elif section == 'log' and line.strip():
                raw_log_lines.append(line.strip())
                try:
                    events.append(json.loads(line.strip()))
                except json.JSONDecodeError:
                    pass
        first_frame = any(ev.get('stage') == 'first-frame' for ev in events if isinstance(ev, dict))
        return {
            'supervisorRc': sup_rc,
            'firstFrame': first_frame,
            'events': events,
            'rawLogLines': raw_log_lines if not events else [],
            'postRestoreStatus': status_json,
            'stderr': r.stderr.decode('utf-8', errors='replace').strip(),
        }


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


def do_install(plan: dict, backend, enable: bool) -> dict:
    install_dir = plan['installDir']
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
    if plan['hookType'] != 'none' and plan['hookTarget']:
        target = plan['hookTarget']
        if not backend.exists(target):
            raise RuntimeError(f'Boot hook target does not exist: {target}')
        orig_bytes = backend.read_bytes(target)
        backup_path = f'{install_dir}/backup/hook.orig'
        if not backend.exists(backup_path):
            backend.write_bytes(backup_path, orig_bytes, 0o600)
            orig_sha = sha256_bytes(orig_bytes)
        else:
            orig_sha = sha256_bytes(backend.read_bytes(backup_path))
        fragment = render_hook_fragment(install_dir)
        if plan['hookType'] == 'shell':
            patched = patch_shell_hook(orig_bytes, fragment, remove=False)
            backend.write_bytes(target, patched, 0o755)
        else:
            patched = patch_ipk_postinst(orig_bytes, fragment, remove=False)
            backend.write_bytes(target, patched, 0o644)
        backend.write_bytes(f'{install_dir}/backup/hook-target.json',
                            json.dumps([plan['hookType'], target]).encode(), 0o600)
        hook_record = {
            'type': plan['hookType'],
            'target': target,
            'backupPath': backup_path,
            'originalSha256': orig_sha,
            'patchedSha256': sha256_bytes(patched),
        }

    manifest = {
        'schema': 1,
        'installedAtUtc': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
        'installDir': install_dir,
        'modelProfile': plan.get('modelProfile'),
        'files': [{'tvPath': f['tvPath'], 'bytes': f['bytes'], 'sha256': f['sha256']} for f in plan['files']],
        'hook': hook_record,
    }
    backend.write_bytes(f'{install_dir}/manifest.json', (json.dumps(manifest, indent=2) + '\n').encode('utf-8'), 0o644)
    if enable:
        backend.remove_file(f'{install_dir}/disabled')
        backend.write_bytes(f'{install_dir}/enabled', b'enabled\n', 0o644)
    else:
        backend.remove_file(f'{install_dir}/enabled')
    return {'action': 'install', 'ok': True, 'enabled': enable, 'manifest': manifest}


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
    restore = _run_restore(install_dir, backend)
    if restore.get('rc', 0) != 0:
        raise RuntimeError('Launcher disabled but rollback not confirmed; keep files and power-cycle manually')
    return {'action': 'disable', 'ok': True, 'restore': restore}


def _run_restore(install_dir: str, backend, *, defer_reboot: bool = False) -> dict:
    return backend.run_supervisor_cmd(
        f'{install_dir}/bin/alvidaa-supervisor',
        ['--restore', '--boot-state', f'{install_dir}/runtime', '--pid-file', f'{install_dir}/runtime/supervisor.pid']
        + (['--defer-reboot', '--ui', f'{install_dir}/bin/alvidaa-ui'] if defer_reboot else []) + _profile_args(install_dir, backend),
    )


def do_enable(install_dir: str, backend, clear_fallback: bool) -> dict:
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
    backend.write_bytes(f'{install_dir}/runtime/uninstalling', b'uninstalling\n', 0o600)
    backend.remove_file(f'{install_dir}/enabled')
    backend.write_bytes(f'{install_dir}/disabled', b'disabled\n', 0o644)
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
            target = hook['target']
            backend.check_rollback_paths([target])
            orig_bytes = backend.read_bytes(backup_path)
            if sha256_bytes(orig_bytes) != hook['originalSha256']:
                raise RuntimeError('Hook backup SHA-256 mismatch; refusing unsafe uninstall')
            if sha256_bytes(backend.read_bytes(target)) not in (hook['originalSha256'], hook['patchedSha256']):
                raise RuntimeError('Hook target changed; disabled files retained for manual recovery')
            mode = 0o755 if hook['type'] == 'shell' else 0o644
            backend.write_bytes(target, orig_bytes, mode)
            verify_sha = sha256_bytes(backend.read_bytes(target))
            if verify_sha != hook['originalSha256']:
                raise RuntimeError('Restored hook target SHA-256 verification failed')
            hook_restored = True

    else:
        raise RuntimeError('Cannot verify hook without manifest; disabled files retained for manual recovery')

    restore = _run_restore(install_dir, backend, defer_reboot=True)
    result = (restore.get('json') or {}).get('result', {})
    offline = isinstance(backend, LocalRootBackend) and restore.get('skipped') is True
    if not offline and (restore.get('rc') != 0 or result.get('ok') is not True or result.get('overrideRemoved') is not True):
        raise RuntimeError('Rollback not verified; disabled files retained. Power-cycle manually and retry uninstall.')
    prefs_path = f'{install_dir}/state/alvidaa-prefs.json'
    if keep_prefs:
        # The state directory itself cannot be replaced by the UI (root owns its parent).
        state_path = f'{install_dir}/state'
        if not backend.is_real_dir(state_path):
            raise RuntimeError('Untrusted state directory; files retained for manual recovery')
        prefs = backend.read_prefs(prefs_path)
        if prefs is not None:
            prefs_backup = posixpath.normpath(f'{install_dir}/../directfb-prefs.backup.json')
            backend.check_rollback_paths([prefs_backup])
            backend.write_bytes(prefs_backup, prefs, 0o600)

    backend.remove_tree(install_dir)
    return {
        'action': 'uninstall',
        'ok': True,
        'restore': restore,
        'hookRestored': hook_restored,
        'prefsBackup': prefs_backup,
        'manualPowerCycleRequired': result.get('rebootRequired') is True,
    }


def do_status(install_dir: str, backend) -> dict:
    manifest_path = f'{install_dir}/manifest.json'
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
    if isinstance(rt, str) and rt.startswith('/') and rt != '/dev/shm':
        return posixpath.normpath(f'{rt}/alvidaa-trial')
    return '/dev/shm/alvidaa-trial'


def do_doctor(install_dir: str, ui_dir: Path, supervisor_dir: Path, assets_dir: Path,
              profile: dict, guard: NeverTouchGuard) -> dict:
    checks = []
    ok = True

    def record(name: str, passed: bool, detail: dict | str) -> None:
        nonlocal ok
        if not passed:
            ok = False
        checks.append({'check': name, 'ok': passed, 'detail': detail})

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
        'runtimeDir': profile.get('runtimeDir', '/dev/shm'),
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
    return {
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


def do_trial(trial_dir: str, ui_dir: Path, supervisor_dir: Path, assets_dir: Path,
             profile: dict, backend, guard: NeverTouchGuard,
             duration_s: int, first_frame_timeout_ms: int, keep_trial_dir: bool,
             allow_reboot: bool = False) -> dict:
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
    staged_profile = dict(profile)
    staged_profile['installDir'] = trial_dir
    if staged_profile.get('runtimeDir') and staged_profile['runtimeDir'] != '/dev/shm':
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

    for p, mode, owner in dirs:
        backend.mkdir(p, mode, owner)
    backend.write_bytes(f'{trial_dir}/bin/alvidaa-supervisor', Path(sup['binary']).read_bytes(), 0o755)
    backend.write_bytes(f'{trial_dir}/bin/alvidaa-ui', Path(ui['binary']).read_bytes(), 0o755)
    backend.write_bytes(f'{trial_dir}/model-profile.json', profile_bytes, 0o644)
    backend.write_assets_tree(f'{trial_dir}/assets', assets)

    try:
        run_res = backend.run_ephemeral_trial(trial_dir, duration_s, first_frame_timeout_ms)
    finally:
        if not keep_trial_dir:
            backend.remove_tree(trial_dir)

    ok = True
    if reboot and not run_res.get('skipped'):
        # Inconclusive by design: the verdict is in the kept stage after the TV is back.
        ok = None
    elif not run_res.get('skipped'):
        post = run_res.get('postRestoreStatus') or {}
        ok = (
            run_res.get('supervisorRc') == 0
            and bool(run_res.get('firstFrame'))
            and bool(post.get('stockRunning'))
            and not bool(post.get('overrideMounted'))
        )
    return {
        'action': 'trial',
        'ok': ok,
        'trialDir': trial_dir,
        'cleanedUp': not keep_trial_dir,
        'rebootExpected': reboot,
        'modelProfile': {
            'id': staged_profile.get('id'),
            'soc': staged_profile.get('soc'),
            'runtimeDir': staged_profile.get('runtimeDir', '/dev/shm'),
        },
        'uiSha256': ui['sha256'],
        'supervisorSha256': sup['sha256'],
        'assetCount': len(assets),
        'run': run_res,
    }


def make_backend(args, guard: NeverTouchGuard):
    if args.local_root:
        return LocalRootBackend(args.local_root, guard)
    if args.host:
        if not args.execute:
            raise SystemExit('Live TV operations require --execute (use `plan`, `doctor`, or `--local-root` for offline dry-run)')
        if not args.key or not args.known_hosts:
            raise SystemExit('Live TV operations require --key and --known-hosts')
        return SshBackend(args.host, args.port, args.key, args.known_hosts, guard)
    raise SystemExit('Specify either --local-root <dir> (offline) or --host <ip> --key <k> --known-hosts <kh> --execute')


def main(argv: list[str] | None = None) -> int:
    guard = NeverTouchGuard()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['plan', 'doctor', 'trial', 'install', 'disable', 'enable', 'uninstall', 'status'])
    parser.add_argument('--model-profile', default=DEFAULT_MODEL_PROFILE,
                        help='Model profile ID from models.json (default: mtk9602-hisenseui)')
    parser.add_argument('--models-json', type=Path, default=MODELS_JSON_PATH,
                        help='Path to models.json registry')
    parser.add_argument('--install-dir', default=None,
                        help='Persistent install directory on TV (defaults to model profile installDir)')
    parser.add_argument('--trial-dir', default=None,
                        help='Ephemeral staging directory for `trial` (defaults to /dev/shm/alvidaa-trial or <runtimeDir>/alvidaa-trial)')
    parser.add_argument('--trial-seconds', type=int, default=15,
                        help='Bounded duration in seconds before `trial` triggers clean stop-file restore (default: 15)')
    parser.add_argument('--first-frame-timeout-ms', type=int, default=20000,
                        help='Startup first-frame deadline in ms for `trial` (default: 20000)')
    parser.add_argument('--keep-trial-dir', action='store_true',
                        help='Keep the ephemeral trial directory after `trial` completes (for debugging)')
    parser.add_argument('--allow-reboot', action='store_true',
                        help='Allow `trial`, `disable` and `uninstall` on a restoreStrategy "reboot" profile: '
                             'uninstall defers to a manual power cycle; trial/disable may reboot (trial exit code 3: inconclusive until the kept '
                             'stage is read after the reboot)')
    parser.add_argument('--ui-dir', type=Path, default=ROOT / 'firmware/directfb-launcher/alvidaa-gpu-armv7',
                        help='Build directory containing native-replacement-fmtv + build.json')
    parser.add_argument('--supervisor-dir', type=Path, default=ROOT / 'firmware/directfb-launcher/alvidaa-supervisor-armv7',
                        help='Build directory containing alvidaa-supervisor + build.json')
    parser.add_argument('--assets-dir', type=Path, default=ROOT / 'firmware/directfb-launcher/assets',
                        help='Static assets directory (generate via tv-runner/prepare-assets.py)')
    parser.add_argument('--hook-script', default=None, help='Optional shell boot script on TV to hook reversibly')
    parser.add_argument('--ipk-path', default=None, help='Optional boot IPK archive on TV (e.g. /APPS/installer.ipk) to hook reversibly')
    parser.add_argument('--no-enable', action='store_true', help='Stage install without creating enabled flag')
    parser.add_argument('--clear-fallback', action='store_true',
                        help='Clear the per-boot fallback marker and the reboot-restore cooldown marker on enable')
    parser.add_argument('--keep-prefs', action='store_true', help='Backup alvidaa-prefs.json before uninstall')
    parser.add_argument('--local-root', type=Path, default=None, help='Offline local root directory representing TV /')
    parser.add_argument('--host', default=None, help='TV LAN IP for live SSH deployment')
    parser.add_argument('--port', type=int, default=8008, help='TV SSH port (default 8008)')
    parser.add_argument('--key', type=Path, default=None, help='SSH private key path')
    parser.add_argument('--known-hosts', type=Path, default=None, help='SSH known_hosts path')
    parser.add_argument('--execute', action='store_true', help='Required to execute live SSH changes on a TV')
    args = parser.parse_args(argv)

    profile = load_model_profile(args.models_json, args.model_profile)
    install_dir = guard.assert_allowed(args.install_dir or profile['installDir'])

    if args.action == 'doctor':
        res = do_doctor(install_dir, args.ui_dir, args.supervisor_dir, args.assets_dir, profile, guard)
        print(json.dumps(res, indent=2))
        return 0 if res['ok'] else 1

    if args.action == 'plan':
        plan = build_install_plan(install_dir, args.ui_dir, args.supervisor_dir, args.assets_dir,
                                  args.hook_script, args.ipk_path, guard, model_profile=profile)
        printable = {k: v for k, v in plan.items() if k != 'files'}
        printable['files'] = [
            {k: str(v) if isinstance(v, Path) else v for k, v in f.items() if k != 'data'}
            for f in plan['files']
        ]
        print(json.dumps(printable, indent=2))
        return 0

    backend = make_backend(args, guard)
    if args.action == 'trial':
        trial_dir = args.trial_dir or default_trial_dir(profile)
        res = do_trial(
            trial_dir, args.ui_dir, args.supervisor_dir, args.assets_dir,
            profile, backend, guard,
            duration_s=max(3, args.trial_seconds),
            first_frame_timeout_ms=max(1000, args.first_frame_timeout_ms),
            keep_trial_dir=args.keep_trial_dir,
            allow_reboot=args.allow_reboot,
        )
        print(json.dumps(res, indent=2))
        if res['ok'] is None:
            return 3
        return 0 if res['ok'] else 1
    if args.action == 'install':
        plan = build_install_plan(install_dir, args.ui_dir, args.supervisor_dir, args.assets_dir,
                                  args.hook_script, args.ipk_path, guard, model_profile=profile)
        res = do_install(plan, backend, enable=not args.no_enable)
    elif args.action == 'disable':
        res = do_disable(install_dir, backend, profile, allow_reboot=args.allow_reboot)
    elif args.action == 'enable':
        res = do_enable(install_dir, backend, clear_fallback=args.clear_fallback)
    elif args.action == 'uninstall':
        res = do_uninstall(install_dir, backend, keep_prefs=args.keep_prefs, profile=profile,
                           allow_reboot=args.allow_reboot, hook_script=args.hook_script, ipk_path=args.ipk_path)
    elif args.action == 'status':
        res = do_status(install_dir, backend)
    else:
        raise AssertionError('unreachable')

    print(json.dumps(res, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
