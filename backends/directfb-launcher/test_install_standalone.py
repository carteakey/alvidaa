#!/usr/bin/env python3
"""Offline tests for install-standalone.py (never-touch.json enforcement, install/disable/enable/uninstall, IPK/shell hook rollback) and alvidaa-directfb-boot.sh."""

import contextlib
import gzip
import hashlib
import importlib.util
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
INSTALLER_PATH = HERE / 'tv-runner/install-standalone.py'
BOOT_SCRIPT = HERE / 'tv-runner/alvidaa-directfb-boot.sh'


def load_installer():
    spec = importlib.util.spec_from_file_location('install_standalone', INSTALLER_PATH)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def make_synthetic_ipk(postinst_bytes: bytes) -> bytes:
    """Build a minimal valid ar/IPK archive with debian-binary, control.tar.gz, and data.tar.gz."""
    def ar_entry(name: str, body: bytes) -> bytes:
        hdr = (
            name.ljust(16)
            + '0'.ljust(12)
            + '0'.ljust(6)
            + '0'.ljust(6)
            + '100644'.ljust(8)
            + str(len(body)).ljust(10)
            + '`\n'
        ).encode('ascii')
        return hdr + body + (b'\n' if len(body) % 2 else b'')

    ctrl_buf = io.BytesIO()
    with tarfile.open(fileobj=ctrl_buf, mode='w') as tf:
        info = tarfile.TarInfo('./postinst')
        info.size = len(postinst_bytes)
        info.mode = 0o755
        tf.addfile(info, io.BytesIO(postinst_bytes))
    ctrl_gz = gzip.compress(ctrl_buf.getvalue(), mtime=0)

    data_buf = io.BytesIO()
    with tarfile.open(fileobj=data_buf, mode='w') as tf:
        payload = b'synthetic-root-payload\n'
        info = tarfile.TarInfo('./README')
        info.size = len(payload)
        tf.addfile(info, io.BytesIO(payload))
    data_gz = gzip.compress(data_buf.getvalue(), mtime=0)

    return b'!<arch>\n' + ar_entry('debian-binary', b'2.0\n') + ar_entry('control.tar.gz', ctrl_gz) + ar_entry('data.tar.gz', data_gz)


def make_candidate_dir(directory: Path, binary_name: str, content: bytes, role: str | None = None) -> None:
    directory.mkdir(parents=True, exist_ok=True)
    bin_path = directory / binary_name
    bin_path.write_bytes(content)
    bin_path.chmod(0o755)
    manifest = {
        'cxxAbi': {'status': 'compatible'},
        'glibcVersions': ['GLIBC_2.4', 'GLIBC_2.28'],
        'bytes': len(content),
        'sha256': hashlib.sha256(content).hexdigest(),
    }
    if role is not None:
        manifest['role'] = role
    (directory / 'build.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')


class InstallStandaloneTests(unittest.TestCase):
    def setUp(self) -> None:
        self.mod = load_installer()
        self.td = tempfile.TemporaryDirectory(prefix='alvidaa-inst-')
        self.root = Path(self.td.name)
        self.ui_dir = self.root / 'ui_build'
        self.sup_dir = self.root / 'sup_build'
        self.assets_dir = self.root / 'assets'
        self.local_tv = self.root / 'tv_root'
        self.local_tv.mkdir()

        make_candidate_dir(self.ui_dir, 'native-replacement-fmtv', b'\x7fELF-mock-ui')
        make_candidate_dir(self.sup_dir, 'alvidaa-supervisor', b'\x7fELF-mock-sup', role='alvidaa-supervisor')
        self.assets_dir.mkdir()
        (self.assets_dir / 'catalog.json').write_text('{"apps":[],"inputs":[]}\n', encoding='utf-8')
        (self.assets_dir / 'font.ttf').write_bytes(b'mock-font-bytes')
        (self.assets_dir / 'image-asset').write_bytes(b'\x7fELF-host-converter')

    def tearDown(self) -> None:
        self.td.cleanup()

    def test_never_touch_guard_refuses_all_forbidden_paths_and_traversals(self) -> None:
        guard = self.mod.NeverTouchGuard()
        forbidden = [
            '/opt/hisenseUI/startgui.sh',
            '/usr/local/scripts/start-hisense.sh',
            '/OAD/pkgs/download/foo.ipk',
            '/APPS/channelA/hisenseUI/index.html',
            '/APPS/pkgs/NewUpdatedIPK.txt',
            '/var/tvservice/reset_working',
            '/var/local/oem/test',
            '/var/local/alvidaa/config.json.bak-nativetest',
            '/var/local/alvidaa/config.json.bak-native-home',
            '/dev/mmcblk0p20',
            '/var/local/alvidaa/../../../opt/hisenseUI/startgui.sh',
            '/var/local/alvidaa/../../../OAD/evil',
        ]
        for p in forbidden:
            with self.assertRaises(self.mod.NeverTouchError, msg=f'should refuse {p}'):
                guard.assert_allowed(p)

        # Allowed standalone paths pass.
        self.assertEqual(guard.assert_allowed('/var/local/alvidaa/directfb'), '/var/local/alvidaa/directfb')
        self.assertEqual(guard.assert_allowed('/var/local/alvidaa/directfb/bin/alvidaa-supervisor'),
                         '/var/local/alvidaa/directfb/bin/alvidaa-supervisor')
        self.assertEqual(guard.assert_allowed('/APPS/installer.ipk'), '/APPS/installer.ipk')

    def test_live_host_requires_execute_flag(self) -> None:
        r = subprocess.run(
            ['python3', str(INSTALLER_PATH), 'install',
             '--ui-dir', str(self.ui_dir),
             '--supervisor-dir', str(self.sup_dir),
             '--assets-dir', str(self.assets_dir),
             '--host', '192.0.2.1'],
            capture_output=True,
            text=True,
        )
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('--execute', r.stderr)

    def test_model_profile_detected_from_tv_or_refused(self) -> None:
        mod = load_installer()
        secure = b'secure-exec-bytes'
        models = self.root / 'models-detect.json'
        models.write_text(json.dumps({'schema': 1, 'profiles': [
            {'id': 'a', 'stockUiExes': ['/opt/ui/A'], 'pinSecureExec': True,
             'secureExecPath': '/bin/secure', 'secureExecSha256': mod.sha256_bytes(secure)},
            {'id': 'b', 'stockUiExes': ['/opt/ui/B'], 'pinSecureExec': False},
            {'id': 'c', 'stockUiExes': ['/opt/ui/B', '/opt/ui/A'], 'pinSecureExec': False},
        ]}), encoding='utf-8')

        class Tv:
            def __init__(self, files):
                self.files = files

            def exists(self, path):
                return path in self.files

            def read_bytes(self, path):
                return self.files[path]

        self.assertEqual(mod.detect_model_profile(models, Tv({'/opt/ui/A': b'', '/bin/secure': secure})), 'a')
        for files, why in (({'/opt/ui/A': b'', '/bin/secure': b'other'}, 'pinned firmware differs'),
                           ({'/opt/ui/B': b''}, 'candidates: b, c'), ({}, 'no known stock UI')):
            with self.subTest(why=why), self.assertRaises(SystemExit) as ctx:
                mod.detect_model_profile(models, Tv(files))
            self.assertIn(why, str(ctx.exception))

    def test_zero_profile_auto_probe_hisenseui_and_systemui_and_defaults(self) -> None:
        mod = load_installer()
        guard = mod.NeverTouchGuard()

        # 1) Unpinned non-EU/AU hisenseUI TV (e.g. US firmware, different secure_exec, SELinux off)
        us_root = self.root / 'tv_us_hisenseui'
        for rel, data in (
            ('opt/hisenseUI/bin/hisenseUI', b'\x7fELF'),
            ('usr/local/bin/systemserver', b'\x7fELF'),
            ('usr/local/bin/tvmain', b'\x7fELF'),
            ('usr/local/etc/apm/application-config-us.ini', b'[Netflix]\nkeycode=100\n'),
            ('sys/fs/selinux/enforce', b'0\n'),
            ('opt/hisenseUI/startgui.sh', b'#!/bin/sh\nexport LD_LIBRARY_PATH=/opt/hisenseUI/lib:$LD_LIBRARY_PATH\n'),
        ):
            p = us_root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
        p_us = mod.probe_tv_profile(mod.LocalRootBackend(us_root, guard))
        self.assertEqual(p_us['id'], 'auto-hisenseui')
        self.assertEqual(p_us['procName'], 'hisenseUI')
        # Without /APPS, falls back to /var/local/alvidaa/directfb; with /APPS present, picks canonical /APPS/alvidaa/directfb.
        self.assertEqual(p_us['installDir'], '/var/local/alvidaa/directfb')
        (us_root / 'APPS').mkdir()
        p_us_apps = mod.probe_tv_profile(mod.LocalRootBackend(us_root, guard))
        self.assertEqual(p_us_apps['installDir'], '/APPS/alvidaa/directfb')
        self.assertEqual(p_us_apps.get('runtimeDir', ''), '')
        self.assertEqual(p_us['ipcQueue'], 'auto')
        self.assertEqual(p_us['modelRpc'], 'auto')
        self.assertFalse(p_us['pinSecureExec'])
        self.assertTrue(p_us['skipFirmwarePins'])
        self.assertEqual(p_us['restoreStrategy'], 'in-place')
        self.assertFalse(p_us['apmArrowKeys'])
        self.assertEqual(p_us['hotkeyConfigPath'], '/usr/local/etc/apm/application-config-us.ini')
        self.assertIn('/opt/hisenseUI/lib', p_us['ldLibraryPath'])
        self.assertIn('/vendor/lib/directfb', p_us['ldLibraryPath'])

        # 2) SELinux-enforcing SystemUI TV with custom startgui.sh env and standard application-config.ini
        sys_root = self.root / 'tv_sysui'
        (sys_root / 'APPS').mkdir(parents=True)
        for rel, data in (
            ('opt/hisenseUI/bin/SystemUI', b'\x7fELF'),
            ('usr/local/bin/systemserver', b'\x7fELF'),
            ('basic/app_man', b'\x7fELF'),
            ('usr/local/etc/apm/application-config.ini', b'[YouTube]\nkeycode=200\n'),
            ('sys/fs/selinux/enforce', b'1\n'),
            ('opt/hisenseUI/startgui.sh', (
                b'#!/bin/sh\n'
                b'export LD_LIBRARY_PATH="/opt/hisenseUI/lib:/opt/mmlib:$LD_LIBRARY_PATH"\n'
                b'export UI_IGNORE_DFB_WAIT=true\n'
                b'export KMQR2_UDPHOST=127.0.0.1:12321\n'
                b'export UNSAFE_IGNORED=foo\n'
            )),
        ):
            p = sys_root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
        p_sys = mod.probe_tv_profile(mod.LocalRootBackend(sys_root, guard))
        self.assertEqual(p_sys['id'], 'auto-systemui')
        self.assertEqual(p_sys['procName'], 'SystemUI')
        self.assertEqual(p_sys['installDir'], '/APPS/alvidaa/directfb')
        self.assertEqual(p_sys['runtimeDir'], '/APPS/alvidaa/directfb/runtime')
        self.assertEqual(p_sys['restoreStrategy'], 'reboot')
        self.assertTrue(p_sys['apmArrowKeys'])
        self.assertEqual(p_sys['sideLoadedTiles'], 'local')
        self.assertEqual(p_sys['hotkeyConfigPath'], '/usr/local/etc/apm/application-config.ini')
        self.assertEqual(p_sys['extraEnv'], ['UI_IGNORE_DFB_WAIT=true', 'KMQR2_UDPHOST=127.0.0.1:12321'])
        self.assertIn('/opt/mmlib', p_sys['ldLibraryPath'])

        # 3) Bind-mounted supervisor override stub in startgui.sh is ignored cleanly.
        (sys_root / 'opt/hisenseUI/startgui.sh').write_bytes(
            b'#!/bin/sh\n# Reversible alvidaa supervisor override\nexit 0\n'
        )
        p_sys_stub = mod.probe_tv_profile(mod.LocalRootBackend(sys_root, guard))
        self.assertEqual(p_sys_stub['ldLibraryPath'], mod.DEFAULT_SYSTEMUI_LD_LIBRARY_PATH)
        self.assertEqual(p_sys_stub['extraEnv'], mod.DEFAULT_SYSTEMUI_EXTRA_ENV)

        # 4) Refuses cleanly when neither stock UI exists.
        empty_root = self.root / 'tv_empty'
        empty_root.mkdir()
        with self.assertRaisesRegex(SystemExit, 'no stock hisenseUI or SystemUI'):
            mod.probe_tv_profile(mod.LocalRootBackend(empty_root, guard))

        # 5) default_candidate_dir prefers build-fmtv.py output and falls back to legacy dir.
        pref = self.root / 'cand_pref'
        leg = self.root / 'cand_leg'
        self.assertEqual(mod.default_candidate_dir(pref, leg), pref)
        leg.mkdir()
        (leg / 'build.json').write_text('{}', encoding='utf-8')
        self.assertEqual(mod.default_candidate_dir(pref, leg), leg)
        pref.mkdir()
        (pref / 'build.json').write_text('{}', encoding='utf-8')
        self.assertEqual(mod.default_candidate_dir(pref, leg), pref)

    def test_auto_probe_multiline_startgui_live_doctor_and_trial_apps_dir(self) -> None:
        mod = load_installer()
        guard = mod.NeverTouchGuard()

        # 1) Multiline backslash-continued LD_LIBRARY_PATH, trailing slashes, and partial extraEnv.
        sys_root = self.root / 'tv_sysui_multiline'
        (sys_root / 'APPS').mkdir(parents=True)
        for rel, data in (
            ('opt/hisenseUI/bin/SystemUI', b'\x7fELF'),
            ('usr/local/bin/systemserver', b'\x7fELF'),
            ('basic/app_man', b'\x7fELF'),
            ('usr/local/etc/apm/application-config.ini', b'[YouTube]\nkeycode=200\n'),
            ('sys/fs/selinux/enforce', b'1\n'),
            ('opt/hisenseUI/startgui.sh', (
                b'#!/bin/sh\n'
                b'export LD_LIBRARY_PATH="/usr/local/lib:\\\n'
                b'  /opt/hisenseUI/lib:/vendor/lib/:/opt/libs:\\\n'
                b'  /opt/cobalt/lib:$LD_LIBRARY_PATH"\n'
                b'export UI_IGNORE_DFB_WAIT=true\n'
            )),
        ):
            p = sys_root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)

        p_sys = mod.probe_tv_profile(mod.LocalRootBackend(sys_root, guard))
        ld_parts = p_sys['ldLibraryPath'].split(':')
        self.assertFalse(any('\\' in d for d in ld_parts), ld_parts)
        self.assertIn('/opt/libs', ld_parts)
        self.assertIn('/opt/cobalt/lib', ld_parts)
        self.assertEqual(ld_parts.count('/vendor/lib'), 1, ld_parts)
        self.assertNotIn('/vendor/lib/', ld_parts)
        self.assertEqual(p_sys['extraEnv'], ['UI_IGNORE_DFB_WAIT=true', 'KMQR2_UDPHOST=127.0.0.1:12321'])

        # 2) Live `doctor` with --host ... --execute probes the TV instead of falling back to mtk9602.
        fake_key = self.root / 'id_ed25519'
        fake_kh = self.root / 'known_hosts'
        fake_key.write_text('key\n', encoding='utf-8')
        fake_kh.write_text('kh\n', encoding='utf-8')
        doc_assets = self.root / 'doc_assets'
        doc_assets.mkdir()
        (doc_assets / 'Inter.ttf').write_bytes(b'ttf')
        (doc_assets / 'fonts.list').write_text('Inter.ttf\n', encoding='utf-8')
        (doc_assets / 'wallpaper.rgba').write_bytes(b'\x00' * 16)
        live_backend = mod.LocalRootBackend(sys_root, guard)
        stdout_buf = io.StringIO()
        stderr_buf = io.StringIO()
        with patch.object(mod, 'make_backend', return_value=live_backend), \
             contextlib.redirect_stdout(stdout_buf), \
             contextlib.redirect_stderr(stderr_buf):
            rc = mod.main([
                'doctor',
                '--host', '192.0.2.10',
                '--key', str(fake_key),
                '--known-hosts', str(fake_kh),
                '--execute',
                '--ui-dir', str(self.ui_dir),
                '--supervisor-dir', str(self.sup_dir),
                '--assets-dir', str(doc_assets),
            ])
        self.assertEqual(rc, 0, stderr_buf.getvalue() + stdout_buf.getvalue())
        doc = json.loads(stdout_buf.getvalue())
        checks = {c['check']: c for c in doc['checks']}
        self.assertEqual(checks['modelProfile']['detail']['id'], 'auto-systemui')
        self.assertEqual(checks['neverTouch']['detail']['installDir'], '/APPS/alvidaa/directfb')
        self.assertEqual(checks['neverTouch']['detail']['defaultTrialDir'], '/APPS/alvidaa/directfb/runtime/alvidaa-trial')

        # 3) `trial` preserves appsDir (/APPS/alvidaa/apps) in staged model-profile.json instead of
        # letting supervisor derive <trial_parent>/apps (/APPS/alvidaa/directfb/runtime/apps).
        trial_res = mod.do_trial(
            '/APPS/alvidaa/directfb/runtime/alvidaa-trial',
            self.ui_dir, self.sup_dir, doc_assets,
            p_sys, live_backend, guard,
            duration_s=10, first_frame_timeout_ms=5000, keep_trial_dir=True,
            allow_reboot=True,
        )
        self.assertEqual(trial_res['modelProfile']['appsDir'], '/APPS/alvidaa/apps')
        staged_prof = json.loads(
            (sys_root / 'APPS/alvidaa/directfb/runtime/alvidaa-trial/model-profile.json').read_text(encoding='utf-8')
        )
        self.assertEqual(staged_prof['installDir'], '/APPS/alvidaa/directfb/runtime/alvidaa-trial')
        self.assertEqual(staged_prof['appsDir'], '/APPS/alvidaa/apps')

    def test_restore_waits_for_supervisor_to_stop_itself(self) -> None:
        mod = load_installer()
        calls = []

        class Backend:
            def read_bytes(self, path):
                raise FileNotFoundError(path)

            def exists(self, path):
                return False

            def run_supervisor_cmd(self, path, args):
                calls.append(args[0])
                running = calls.count('--status') < 3
                return {'rc': 0, 'json': {'supervisorRunning': running}}

        with patch.object(mod.time, 'sleep', lambda s: None):
            mod._run_restore('/var/local/alvidaa/directfb', Backend(), wait_stop=True)
        self.assertEqual(calls, ['--status', '--status', '--status', '--restore'])
        calls.clear()
        mod._run_restore('/var/local/alvidaa/directfb', Backend())
        self.assertEqual(calls, ['--restore'])

    def test_install_status_disable_enable_uninstall_with_shell_hook(self) -> None:
        hook_rel = 'var/local/alvidaa/boot-hook.sh'
        hook_host = self.local_tv / hook_rel
        hook_host.parent.mkdir(parents=True, exist_ok=True)
        orig_hook = b'#!/bin/sh\necho "existing boot hook"\n'
        hook_host.write_bytes(orig_hook)
        hook_host.chmod(0o755)

        common = [
            'python3', str(INSTALLER_PATH),
            '--ui-dir', str(self.ui_dir),
            '--supervisor-dir', str(self.sup_dir),
            '--assets-dir', str(self.assets_dir),
            '--local-root', str(self.local_tv),
        ]

        # 1) Plan (dry run)
        p = subprocess.run(common + ['plan', '--hook-script', '/' + hook_rel], check=True, capture_output=True, text=True)
        plan = json.loads(p.stdout)
        self.assertTrue(plan['neverTouchVerified'])
        self.assertEqual(plan['hookType'], 'shell')
        planned_paths = {f['tvPath'] for f in plan['files']}
        self.assertNotIn('/APPS/alvidaa/directfb/assets/image-asset', planned_paths)
        self.assertIn('/APPS/alvidaa/directfb/assets/font.ttf', planned_paths)

        # 2) Install
        inst = subprocess.run(common + ['install', '--hook-script', '/' + hook_rel], check=True, capture_output=True, text=True)
        inst_res = json.loads(inst.stdout)
        self.assertTrue(inst_res['ok'])
        self.assertTrue(inst_res['enabled'])
        self.assertIn(b'BEGIN ALVIDAA_DIRECTFB_LAUNCHER_V1', hook_host.read_bytes())

        # Save user prefs to verify --keep-prefs on uninstall.
        prefs_file = self.local_tv / 'APPS/alvidaa/directfb/state/alvidaa-prefs.json'
        prefs_file.write_text('{"alvidaa_favorites":["42"]}\n', encoding='utf-8')

        # 3) Status
        st = subprocess.run(common + ['status'], check=True, capture_output=True, text=True)
        st_res = json.loads(st.stdout)
        self.assertTrue(st_res['installed'])
        self.assertTrue(st_res['enabled'])
        self.assertFalse(st_res['disabled'])
        self.assertTrue(st_res['filesIntact'])
        self.assertTrue(st_res['hookIntact'])

        # 4) Disable & Enable (clearing fallback marker)
        fb_file = self.local_tv / 'APPS/alvidaa/directfb/runtime/fallback.json'
        fb_file.write_text('{"bootId":"x"}\n', encoding='utf-8')
        subprocess.run(common + ['disable'], check=True, capture_output=True, text=True)
        self.assertTrue((self.local_tv / 'APPS/alvidaa/directfb/disabled').exists())
        self.assertFalse((self.local_tv / 'APPS/alvidaa/directfb/enabled').exists())

        subprocess.run(common + ['enable', '--clear-fallback'], check=True, capture_output=True, text=True)
        self.assertTrue((self.local_tv / 'APPS/alvidaa/directfb/enabled').exists())
        self.assertFalse((self.local_tv / 'APPS/alvidaa/directfb/disabled').exists())
        self.assertFalse(fb_file.exists())

        # 5) Uninstall with --keep-prefs -> exact byte-for-byte hook restoration!
        un = subprocess.run(common + ['uninstall', '--keep-prefs'], check=True, capture_output=True, text=True)
        un_res = json.loads(un.stdout)
        self.assertTrue(un_res['ok'])
        self.assertTrue(un_res['hookRestored'])
        self.assertEqual(hook_host.read_bytes(), orig_hook)
        self.assertFalse((self.local_tv / 'APPS/alvidaa/directfb').exists())
        prefs_bak = self.local_tv / 'APPS/alvidaa/directfb-prefs.backup.json'
        self.assertTrue(prefs_bak.exists())
        self.assertIn('alvidaa_favorites', prefs_bak.read_text(encoding='utf-8'))

    def test_install_and_exact_rollback_with_ipk_postinst(self) -> None:
        ipk_rel = 'APPS/installer.ipk'
        ipk_host = self.local_tv / ipk_rel
        ipk_host.parent.mkdir(parents=True, exist_ok=True)
        orig_postinst = (
            b'#!/bin/sh\n'
            b'echo "--- step: ssh ---"\n'
            b'echo "--- native Home: no extra launcher server ---"\n'
            b'  echo "--- step: done ---"\n'
        )
        orig_ipk = make_synthetic_ipk(orig_postinst)
        ipk_host.write_bytes(orig_ipk)

        common = [
            'python3', str(INSTALLER_PATH),
            '--ui-dir', str(self.ui_dir),
            '--supervisor-dir', str(self.sup_dir),
            '--assets-dir', str(self.assets_dir),
            '--local-root', str(self.local_tv),
        ]
        subprocess.run(common + ['install', '--ipk-path', '/' + ipk_rel], check=True, capture_output=True, text=True)
        self.assertNotEqual(ipk_host.read_bytes(), orig_ipk)

        # Uninstall restores original IPK byte-for-byte.
        un = subprocess.run(common + ['uninstall'], check=True, capture_output=True, text=True)
        self.assertTrue(json.loads(un.stdout)['hookRestored'])
        self.assertEqual(ipk_host.read_bytes(), orig_ipk)

        # Another tool rewrote the package: uninstall changes nothing and can be retried afterwards.
        subprocess.run(common + ['install', '--ipk-path', '/' + ipk_rel], check=True, capture_output=True, text=True)
        patched = ipk_host.read_bytes()
        ipk_host.write_bytes(patched + b'\n')
        install = self.local_tv / 'APPS/alvidaa/directfb'
        refused = subprocess.run(common + ['uninstall'], capture_output=True, text=True)
        self.assertNotEqual(refused.returncode, 0)
        self.assertIn('nothing was modified', refused.stderr)
        self.assertTrue((install / 'enabled').exists())
        self.assertFalse((install / 'disabled').exists())
        self.assertFalse((install / 'runtime/uninstalling').exists())
        ipk_host.write_bytes(patched)
        subprocess.run(common + ['uninstall'], check=True, capture_output=True, text=True)
        self.assertEqual(ipk_host.read_bytes(), orig_ipk)
        with self.assertRaises(SystemExit):
            self.mod.render_hook_fragment('/var/local/x; reboot')

    def test_boot_script_kill_switch_and_invocation(self) -> None:
        d = self.root / 'boot_test'
        for sub in ('bin', 'assets', 'state', 'runtime'):
            (d / sub).mkdir(parents=True)
        called = d / 'called.txt'
        sup = d / 'bin/alvidaa-supervisor'
        sup.write_text(f'#!/bin/sh\nprintf "%s\\n" "$*" > {called}\n', encoding='utf-8')
        sup.chmod(0o755)
        ui = d / 'bin/alvidaa-ui'
        ui.write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
        ui.chmod(0o755)

        env = {
            **os.environ,
            'ALVIDAA_DIRECTFB_ROOT': str(d),
            'ALVIDAA_BOOT_WAIT_SEC': '2',
            'ALVIDAA_MIN_UPTIME_SEC': '0',
            'ALVIDAA_BOOT_SKIP_BASELINE': '1',
            'ALVIDAA_LOG_FILE': str(d / 'boot.log'),
        }

        # Without enabled flag -> exits 0 silently without calling supervisor.
        subprocess.run(['sh', str(BOOT_SCRIPT)], env=env, check=True)
        self.assertFalse(called.exists())

        # With both enabled and disabled -> disabled wins.
        (d / 'enabled').write_text('enabled\n', encoding='utf-8')
        (d / 'disabled').write_text('disabled\n', encoding='utf-8')
        subprocess.run(['sh', str(BOOT_SCRIPT)], env=env, check=True)
        self.assertFalse(called.exists())

        # A recorded failure does not keep the launcher off (owner decision, finding 151).
        (d / 'disabled').unlink()
        (d / 'runtime/fallback.json').write_text('{"bootId":"older-boot"}\n', encoding='utf-8')

        # With neither flag -> calls supervisor with --run and expected paths.
        subprocess.run(['sh', str(BOOT_SCRIPT)], env=env, check=True)
        self.assertTrue(called.exists())
        args_str = called.read_text(encoding='utf-8')
        self.assertIn('--run', args_str)
        self.assertIn('--stop-file ' + str(d / 'disabled'), args_str)
        self.assertIn('--boot-state ' + str(d / 'runtime'), args_str)
        self.assertNotIn('--profile ', args_str)

        # Staging model-profile.json + running copied boot.sh without ALVIDAA_DIRECTFB_ROOT auto-detects ROOT and passes --profile.
        called.unlink()
        (d / 'model-profile.json').write_text('{"id":"mtk9655-systemui"}\n', encoding='utf-8')
        staged_boot = d / 'boot.sh'
        staged_boot.write_bytes(BOOT_SCRIPT.read_bytes())
        staged_boot.chmod(0o755)
        env_no_root = {k: v for k, v in env.items() if k != 'ALVIDAA_DIRECTFB_ROOT'}
        subprocess.run(['sh', str(staged_boot)], env=env_no_root, check=True)
        self.assertTrue(called.exists())
        args_str2 = called.read_text(encoding='utf-8')
        self.assertIn('--profile ' + str(d / 'model-profile.json'), args_str2)

    def test_boot_script_log_falls_back_to_runtime_dir_when_shm_is_denied(self) -> None:
        # MTK9655: SELinux denies /dev/shm, so the default log path cannot be opened.
        d = self.root / 'boot_log'
        for sub in ('bin', 'assets', 'state', 'runtime'):
            (d / sub).mkdir(parents=True)
        sup = d / 'bin/alvidaa-supervisor'
        sup.write_text('#!/bin/sh\necho supervisor-ran\n', encoding='utf-8')
        sup.chmod(0o755)
        (d / 'bin/alvidaa-ui').write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
        (d / 'bin/alvidaa-ui').chmod(0o755)
        (d / 'enabled').write_text('enabled\n', encoding='utf-8')
        env = {**os.environ, 'ALVIDAA_DIRECTFB_ROOT': str(d), 'ALVIDAA_BOOT_WAIT_SEC': '2',
               'ALVIDAA_MIN_UPTIME_SEC': '0', 'ALVIDAA_BOOT_SKIP_BASELINE': '1',
               'ALVIDAA_LOG_FILE': str(d / 'no-such-dir/boot.log')}
        subprocess.run(['sh', str(BOOT_SCRIPT)], env=env, check=True)
        self.assertEqual((d / 'runtime/supervisor.log').read_text(encoding='utf-8'), 'supervisor-ran\n')

    def test_trial_on_reboot_restore_profile_requires_allow_reboot(self) -> None:
        profile = self.mod.load_model_profile(HERE / 'models.json', 'mtk9655-systemui')
        self.assertEqual(self.mod.restore_strategy(profile), 'reboot')
        self.assertEqual(self.mod.restore_strategy(self.mod.load_model_profile(HERE / 'models.json', 'mtk9602-hisenseui')),
                         'in-place')
        guard = self.mod.NeverTouchGuard()
        backend = self.mod.LocalRootBackend(self.local_tv, guard)
        trial_dir = self.mod.default_trial_dir(profile)
        with self.assertRaises(SystemExit) as ctx:
            self.mod.do_trial(trial_dir, self.ui_dir, self.sup_dir, self.assets_dir, profile, backend, guard,
                              duration_s=3, first_frame_timeout_ms=1000, keep_trial_dir=False)
        self.assertIn('--allow-reboot', str(ctx.exception))
        res = self.mod.do_trial(trial_dir, self.ui_dir, self.sup_dir, self.assets_dir, profile, backend, guard,
                                duration_s=3, first_frame_timeout_ms=1000, keep_trial_dir=False, allow_reboot=True)
        self.assertTrue(res['rebootExpected'])
        self.assertFalse(res['cleanedUp'], 'the stage is kept for reading after the reboot')

        # Re-running without --replace-stage fails cleanly with a clear message (and SystemExit via CLI).
        with self.assertRaisesRegex(FileExistsError, '--replace-stage'):
            self.mod.do_trial(trial_dir, self.ui_dir, self.sup_dir, self.assets_dir, profile, backend, guard,
                              duration_s=3, first_frame_timeout_ms=1000, keep_trial_dir=False, allow_reboot=True)
        with self.assertRaisesRegex(SystemExit, '--replace-stage'):
            self.mod.main([
                'trial', '--local-root', str(self.local_tv), '--model-profile', 'mtk9655-systemui',
                '--ui-dir', str(self.ui_dir), '--supervisor-dir', str(self.sup_dir), '--assets-dir', str(self.assets_dir),
                '--allow-reboot',
            ])

        # --replace-stage refuses install dirs (manifest.json), symlinks, and regular files.
        stage_host = self.local_tv / trial_dir.lstrip('/')
        (stage_host / 'manifest.json').write_text('{}', encoding='utf-8')
        with self.assertRaisesRegex(SystemExit, 'manifest.json'):
            self.mod.do_trial(trial_dir, self.ui_dir, self.sup_dir, self.assets_dir, profile, backend, guard,
                              duration_s=3, first_frame_timeout_ms=1000, keep_trial_dir=False,
                              allow_reboot=True, replace_stage=True)
        (stage_host / 'manifest.json').unlink()

        # Trusted kept stage is cleanly replaced when --replace-stage is passed.
        (stage_host / 'run.log').write_text('old-log\n', encoding='utf-8')
        res2 = self.mod.do_trial(trial_dir, self.ui_dir, self.sup_dir, self.assets_dir, profile, backend, guard,
                                 duration_s=3, first_frame_timeout_ms=1000, keep_trial_dir=False,
                                 allow_reboot=True, replace_stage=True)
        self.assertTrue(res2['rebootExpected'])
        self.assertFalse((stage_host / 'run.log').exists())

        # Symlink target must never be deleted or followed by --replace-stage.
        target = self.local_tv / 'keep-me'
        target.mkdir()
        (target / 'sentinel').write_text('stay', encoding='utf-8')
        backend.remove_tree(trial_dir)
        stage_host.symlink_to(target)
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.mod.do_trial(trial_dir, self.ui_dir, self.sup_dir, self.assets_dir, profile, backend, guard,
                              duration_s=3, first_frame_timeout_ms=1000, keep_trial_dir=False,
                              allow_reboot=True, replace_stage=True)
        self.assertEqual((target / 'sentinel').read_text(encoding='utf-8'), 'stay')

    def test_trial_removes_only_after_positive_restore_and_status(self):
        guard = self.mod.NeverTouchGuard()
        backend = self.mod.LocalRootBackend(self.local_tv, guard)
        profile = self.mod.load_model_profile(HERE / 'models.json', 'mtk9602-hisenseui')
        post = {'stage': 'status', 'bootStateIdle': True, 'bootId': 'B', 'stockRunning': True, 'stockCount': 1,
                'stockPid': 123, 'supervisorRunning': False, 'replacementRunning': False, 'overrideMounted': False}
        recovery = {'ok': True, 'overrideRemoved': True, 'lowerUnchanged': True, 'sameBoot': True, 'stockPid': 123}
        good = {'supervisorRc': 0, 'firstFrame': True, 'postRestoreStatus': post,
                'events': [{'stage': 'supervisor-exit', 'bootId': 'B', 'failure': False, 'recovery': recovery}]}
        def trial(path):
            return self.mod.do_trial(path, self.ui_dir, self.sup_dir, self.assets_dir, profile,
                                     backend, guard, 3, 1000, False)

        for n, changes in enumerate([{'events': []}, {'supervisorRc': None}, {'supervisorRc': 1},
                {'postRestoreStatus': None}, {'postRestoreStatus': {}}, {'postRestoreStatus': 'incomplete'},
                {'supervisorRc': False}, {'postRestoreStatus': dict(post, stockCount=True)},
                {'postRestoreStatus': dict(post, overrideMounted=True)},
                {'postRestoreStatus': dict(post, replacementRunning=True)}, {'postRestoreStatus': dict(post, bootStateIdle=False)},
                {'postRestoreStatus': dict(post, bootId='C')},
                {'postRestoreStatus': dict(post, supervisorRunning=True)},
                {'postRestoreStatus': dict(post, stockPid=456)}, {'skipped': True, 'events': []},
                TimeoutError(), KeyboardInterrupt(), {}]):
            path = f'/scratch/trial-{n}'
            fault = isinstance(changes, BaseException)
            with self.subTest(changes=changes), patch.object(backend, 'remove_tree', wraps=backend.remove_tree) as remove, \
                    patch.object(backend, 'run_ephemeral_trial', side_effect=changes if fault else None,
                                 return_value=None if fault else dict(good, **changes)):
                if fault:
                    with self.assertRaises(type(changes)):
                        trial(path)
                else:
                    self.assertEqual(trial(path)['cleanedUp'], not changes)
                self.assertEqual(remove.called, not changes)
                self.assertEqual(backend.exists(path), bool(changes))

        def replace_stage(path, *_args, **_kwargs):
            stage = self.local_tv / path.lstrip('/')
            stage.rename(stage.with_name('retained-original'))
            stage.mkdir()
            (stage / 'unrelated').write_text('keep')
            return good
        with (patch.object(backend, 'run_ephemeral_trial', side_effect=replace_stage),
              self.assertRaisesRegex(RuntimeError, 'identity changed')):
            self.mod.do_trial('/scratch/swapped', self.ui_dir, self.sup_dir, self.assets_dir, profile,
                              backend, guard, 3, 1000, False)
        self.assertEqual((self.local_tv / 'scratch/swapped/unrelated').read_text(), 'keep')

    def test_interrupted_hook_install_retains_verified_rollback(self):
        guard = self.mod.NeverTouchGuard()
        backend = self.mod.LocalRootBackend(self.local_tv, guard)
        target = '/boot-hook.sh'
        original = b'#!/bin/sh\necho original\n'
        backend.write_bytes(target, original, 0o755)
        for cut in ('backup/hook.orig', 'backup/hook-target.json', 'manifest.json', target):
            root = '/install-' + cut.replace('/', '-')
            plan = self.mod.build_install_plan(root, self.ui_dir, self.sup_dir, self.assets_dir, target, None, guard)
            def interrupted(path, data, mode, owner=None, write=backend.write_bytes, root=root, cut=cut):
                if path == root + '/' + cut:
                    write(path, data[:-1], mode)
                else:
                    write(path, data, mode)
                if path == cut == target:
                    raise InterruptedError('after hook replacement')
            with (self.subTest(cut=cut), patch.object(backend, 'write_bytes', side_effect=interrupted),
                  self.assertRaises((InterruptedError, RuntimeError))):
                self.mod.do_install(plan, backend, False)
            if cut == target:
                self.assertNotEqual(backend.read_bytes(target), original)
                self.assertTrue(self.mod.do_uninstall(root, backend, False)['hookRestored'])
            self.assertEqual(backend.read_bytes(target), original)

    def test_model_profile_mtk9655_install_status_and_rollback(self) -> None:
        hook_rel = 'APPS/boot-hook.sh'
        hook_host = self.local_tv / hook_rel
        hook_host.parent.mkdir(parents=True, exist_ok=True)
        orig_hook = b'#!/bin/sh\necho "mtk9655 hook"\n'
        hook_host.write_bytes(orig_hook)
        hook_host.chmod(0o755)

        common = [
            'python3', str(INSTALLER_PATH),
            '--model-profile', 'mtk9655-systemui',
            '--ui-dir', str(self.ui_dir),
            '--supervisor-dir', str(self.sup_dir),
            '--assets-dir', str(self.assets_dir),
            '--local-root', str(self.local_tv),
        ]

        p = subprocess.run(common + ['plan', '--hook-script', '/' + hook_rel], check=True, capture_output=True, text=True)
        plan = json.loads(p.stdout)
        self.assertEqual(plan['installDir'], '/APPS/alvidaa/directfb')
        self.assertEqual(plan['modelProfile']['id'], 'mtk9655-systemui')
        self.assertEqual(plan['modelProfile']['ipcQueue'], 'kmq')
        self.assertEqual(plan['modelProfile']['modelRpc'], 'kimodelrpc')
        self.assertEqual(plan['modelProfile']['runtimeDir'], '/APPS/alvidaa/directfb/runtime')
        planned_paths = {f['tvPath'] for f in plan['files']}
        self.assertIn('/APPS/alvidaa/directfb/model-profile.json', planned_paths)

        # Overriding --install-dir remaps runtimeDir to keep override staging under the chosen dir.
        p_custom = subprocess.run(
            common + ['plan', '--install-dir', '/APPS/custom-alvidaa'],
            check=True,
            capture_output=True,
            text=True,
        )
        self.assertEqual(json.loads(p_custom.stdout)['modelProfile']['runtimeDir'], '/APPS/custom-alvidaa/runtime')

        inst = subprocess.run(common + ['install', '--hook-script', '/' + hook_rel], check=True, capture_output=True, text=True)
        inst_res = json.loads(inst.stdout)
        self.assertTrue(inst_res['ok'])
        patched_hook = hook_host.read_text(encoding='utf-8')
        self.assertIn('/APPS/alvidaa/directfb/boot.sh', patched_hook)
        self.assertNotIn('/var/local/alvidaa/directfb', patched_hook)

        staged_prof = json.loads((self.local_tv / 'APPS/alvidaa/directfb/model-profile.json').read_text(encoding='utf-8'))
        self.assertEqual(staged_prof['id'], 'mtk9655-systemui')
        self.assertEqual(staged_prof['ipcQueue'], 'kmq')
        self.assertEqual(staged_prof['modelRpc'], 'kimodelrpc')
        self.assertEqual(staged_prof['runtimeDir'], '/APPS/alvidaa/directfb/runtime')

        st = subprocess.run(common + ['status'], check=True, capture_output=True, text=True)
        st_res = json.loads(st.stdout)
        self.assertTrue(st_res['installed'])
        self.assertTrue(st_res['filesIntact'])
        self.assertTrue(st_res['hookIntact'])
        self.assertEqual(st_res['modelProfile']['id'], 'mtk9655-systemui')

        # restoreStrategy "reboot": disable and uninstall may reboot, so they need --allow-reboot.
        for action in ('disable', 'uninstall'):
            refused = subprocess.run(common + [action], capture_output=True, text=True)
            self.assertNotEqual(refused.returncode, 0)
            self.assertIn('--allow-reboot', refused.stderr)
        self.assertTrue((self.local_tv / 'APPS/alvidaa/directfb/enabled').exists(), 'a refusal changes nothing')
        self.assertEqual(hook_host.read_text(encoding='utf-8'), patched_hook)

        un = subprocess.run(common + ['uninstall', '--allow-reboot'], check=True, capture_output=True, text=True)
        self.assertTrue(json.loads(un.stdout)['hookRestored'])
        self.assertEqual(hook_host.read_bytes(), orig_hook)
        self.assertFalse((self.local_tv / 'APPS/alvidaa/directfb').exists())

    def test_uninstall_prefs_snapshot_never_follows_ui_links(self) -> None:
        backend = self.mod.LocalRootBackend(self.local_tv, self.mod.NeverTouchGuard())
        root = self.local_tv
        (root / 'state').mkdir()
        path = root / 'state/alvidaa-prefs.json'
        name = '/state/alvidaa-prefs.json'
        self.assertIsNone(backend.read_prefs(name))
        target = root / 'untouched'
        target.write_bytes(b'original')
        path.symlink_to(target)
        with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
            backend.read_prefs(name)
        path.unlink()
        path.hardlink_to(target)
        with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
            backend.read_prefs(name)
        path.unlink()
        path.write_bytes(b'prefs')
        self.assertEqual(backend.read_prefs(name), b'prefs')
        self.assertEqual(target.read_bytes(), b'original')
        path.write_bytes(b'x' * 1048577)
        with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
            backend.read_prefs(name)

    def test_stage_requires_trusted_parent_and_fresh_leaf(self):
        mod = self.mod
        guard = mod.NeverTouchGuard()
        backend = mod.LocalRootBackend(self.local_tv, guard)
        profile = mod.load_model_profile(HERE / 'models.json', 'mtk9602-hisenseui')
        shared = self.local_tv / 'shared'
        shared.mkdir()
        shared.chmod(0o777)
        plan = mod.build_install_plan('/shared/install', self.ui_dir, self.sup_dir, self.assets_dir,
                                      None, None, guard, model_profile=profile)
        def trial():
            return mod.do_trial('/shared/install', self.ui_dir, self.sup_dir, self.assets_dir, profile,
                                backend, guard, 3, 1000, True)
        for action in (lambda: mod.do_install(plan, backend, False), trial,
                       lambda: mod.do_uninstall('/shared/install', backend, False)):
            with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
                action()
            self.assertEqual(list(shared.iterdir()), [])
        shared.chmod(0o1777)
        (shared / 'install').symlink_to(shared / 'absent')
        with self.assertRaises(FileExistsError):
            trial()
        self.assertFalse((shared / 'absent').exists())
        (shared / 'install').unlink()
        self.assertTrue(trial()['ok'])
        with self.assertRaises(FileExistsError):
            trial()

    def test_uninstall_defers_reboot_and_retains_backup_until_verified(self) -> None:
        mod = self.mod
        guard = mod.NeverTouchGuard()
        hook_host = self.local_tv / 'APPS/boot-hook.sh'
        hook_host.parent.mkdir(parents=True)
        orig_hook = b'#!/bin/sh\necho hook\n'
        hook_host.write_bytes(orig_hook)
        profile = mod.load_model_profile(HERE / 'models.json', 'mtk9655-systemui')
        backend = mod.LocalRootBackend(self.local_tv, guard)
        plan = mod.build_install_plan('/APPS/alvidaa/directfb', self.ui_dir, self.sup_dir, self.assets_dir,
                                      '/APPS/boot-hook.sh', None, guard, model_profile=profile)
        mod.do_install(plan, backend, enable=True)

        install = self.local_tv / 'APPS/alvidaa/directfb'
        events = []

        def restore_cmd(path, args):
            self.assertIn('--defer-reboot', args)
            self.assertTrue((install / 'runtime/uninstalling').is_file())
            events.append(('restore', args[0], hook_host.read_bytes() == orig_hook,
                           (self.local_tv / 'APPS/alvidaa/directfb/disabled').exists()))
            return {'rc': 0, 'json': {'result': {'ok': True, 'overrideRemoved': True, 'rebootRequired': True}}}

        backend.run_supervisor_cmd = restore_cmd
        with self.assertRaises(SystemExit):
            mod.do_disable('/APPS/alvidaa/directfb', backend, profile)
        with self.assertRaises(SystemExit):
            mod.do_uninstall('/APPS/alvidaa/directfb', backend, keep_prefs=False, profile=profile)
        self.assertEqual(events, [])
        def uninstall():
            return mod.do_uninstall('/APPS/alvidaa/directfb', backend, keep_prefs=False,
                                    profile=profile, allow_reboot=True)

        manifest_path = install / 'manifest.json'
        original_manifest = manifest_path.read_bytes()
        backup = install / 'backup/hook.orig'
        patched = hook_host.read_bytes()
        for name, redirected in [('target', '/APPS/other-hook'), ('backupPath', '/APPS/other-backup')]:
            changed = json.loads(original_manifest)
            changed['hook'][name] = redirected
            manifest_path.write_text(json.dumps(changed))
            with self.assertRaisesRegex(RuntimeError, 'Unverified hook target/backup'):
                uninstall()
            self.assertEqual(hook_host.read_bytes(), patched)
        manifest_path.write_bytes(original_manifest)
        hook_host.unlink()
        hook_host.symlink_to(backup)
        with self.assertRaisesRegex(RuntimeError, 'Untrusted rollback path'):
            uninstall()
        self.assertEqual(backup.read_bytes(), orig_hook)
        hook_host.unlink()
        hook_host.write_bytes(b'operator edit')
        with self.assertRaisesRegex(RuntimeError, 'Hook target changed'):
            uninstall()
        self.assertEqual(hook_host.read_bytes(), b'operator edit')
        hook_host.write_bytes(patched)
        backend.run_supervisor_cmd = lambda *_: {'rc': 1}
        with self.assertRaisesRegex(RuntimeError, 'files retained'):
            uninstall()
        self.assertTrue(backup.exists())
        self.assertEqual(hook_host.read_bytes(), orig_hook)
        backend.run_supervisor_cmd = restore_cmd
        res = mod.do_uninstall('/APPS/alvidaa/directfb', backend, keep_prefs=False, profile=profile, allow_reboot=True)
        self.assertTrue(res['hookRestored'])
        self.assertEqual(events, [('restore', '--restore', True, True)])
        self.assertTrue(res['manualPowerCycleRequired'])
        self.assertFalse(install.exists())

        # The owner's in-place profile needs no flag.
        in_place = mod.load_model_profile(HERE / 'models.json', 'mtk9602-hisenseui')
        mod.require_reboot_consent('/var/local/alvidaa/directfb', backend, in_place, False, 'disable')

    def test_verify_build_candidate_rejects_bad_manifest(self) -> None:
        self.assertEqual(
            self.mod.verify_build_candidate(self.sup_dir, 'alvidaa-supervisor', 'alvidaa-supervisor')['binary'],
            self.sup_dir / 'alvidaa-supervisor',
        )
        manifest_path = self.sup_dir / 'build.json'
        good = json.loads(manifest_path.read_text(encoding='utf-8'))
        cases = [
            ('cxxAbi', {**good, 'cxxAbi': {'status': 'incompatible'}}, 'compatible cxxAbi'),
            ('role', {**good, 'role': 'wrong-role'}, 'expected'),
            ('sha256', {**good, 'sha256': '0' * 64}, 'SHA-256 mismatch'),
            ('glibc', {**good, 'glibcVersions': ['GLIBC_2.31']}, 'GLIBC_2.30'),
        ]
        for label, bad_manifest, pattern in cases:
            with self.subTest(case=label):
                manifest_path.write_text(json.dumps(bad_manifest), encoding='utf-8')
                with self.assertRaisesRegex(SystemExit, pattern):
                    self.mod.verify_build_candidate(self.sup_dir, 'alvidaa-supervisor', 'alvidaa-supervisor')

    def test_bundle_package_extract_doctor_and_tamper_rejection(self) -> None:
        # Ensure doctor-required assets are present.
        (self.assets_dir / 'fonts.list').write_text('Inter.ttf\n', encoding='utf-8')
        (self.assets_dir / 'Inter.ttf').write_bytes(b'mock-inter')
        (self.assets_dir / 'wallpaper.rgba').write_bytes(b'FRA2mock')
        bundle = self.root / 'alvidaa-directfb-armv7.tar.gz'

        res = self.mod.package_bundle(self.ui_dir, self.sup_dir, self.assets_dir, bundle)
        self.assertTrue(res['ok'])
        self.assertTrue(bundle.is_file())
        self.assertEqual(res['bundleSha256'], self.mod.sha256_file(bundle))

        # CLI doctor --bundle verifies the packaged bundle end-to-end.
        buf = io.StringIO()
        with patch('sys.stdout', buf):
            rc = self.mod.main(['doctor', '--bundle', str(bundle)])
        self.assertEqual(rc, 0, buf.getvalue())
        doc = json.loads(buf.getvalue())
        self.assertTrue(doc['ok'])
        self.assertTrue(all(c['ok'] for c in doc['checks']))

        # Tampering with a file inside the bundle is rejected by SHA-256 verification.
        tampered = self.root / 'tampered.tar.gz'
        raw = io.BytesIO()
        with tarfile.open(bundle, 'r:gz') as src, tarfile.open(fileobj=raw, mode='w') as dst:
            for info in src.getmembers():
                data = src.extractfile(info).read()
                if info.name == 'ui/native-replacement-fmtv':
                    data = data + b'X'
                    info.size = len(data)
                dst.addfile(info, io.BytesIO(data))
        tampered.write_bytes(gzip.compress(raw.getvalue(), mtime=0))
        with self.assertRaisesRegex(SystemExit, 'SHA-256 mismatch'):
            self.mod.extract_bundle(tampered, self.root / 'out1')

        # Path traversal entries are rejected before writing.
        evil = self.root / 'evil.tar.gz'
        raw = io.BytesIO()
        with tarfile.open(fileobj=raw, mode='w') as dst:
            ti = tarfile.TarInfo('../escape')
            ti.size = 3
            dst.addfile(ti, io.BytesIO(b'bad'))
        evil.write_bytes(gzip.compress(raw.getvalue(), mtime=0))
        with self.assertRaisesRegex(SystemExit, 'unsafe path'):
            self.mod.extract_bundle(evil, self.root / 'out2')

    def test_install_bundle_auto_hook_and_upgrade_in_place(self) -> None:
        (self.assets_dir / 'fonts.list').write_text('Inter.ttf\n', encoding='utf-8')
        (self.assets_dir / 'Inter.ttf').write_bytes(b'mock-inter-v1')
        (self.assets_dir / 'wallpaper.rgba').write_bytes(b'FRA2v1')
        (self.assets_dir / 'stale-old.rgba').write_bytes(b'FRA2stale')
        bundle_v1 = self.root / 'bundle-v1.tar.gz'
        self.mod.package_bundle(self.ui_dir, self.sup_dir, self.assets_dir, bundle_v1)

        # Stage a synthetic /APPS/installer.ipk with IPK_ANCHOR so --auto-hook finds it automatically.
        ipk_postinst = (
            b'#!/bin/sh\nif [ "$1" = "configure" ]; then\n'
            b'  ' + self.mod.IPK_ANCHOR + b'dropbear -p 8008 &\nfi\n'
        )
        ipk_host = self.local_tv / 'APPS/installer.ipk'
        ipk_host.parent.mkdir(parents=True, exist_ok=True)
        ipk_host.write_bytes(make_synthetic_ipk(ipk_postinst))

        out = io.StringIO()
        with patch('sys.stdout', out):
            rc = self.mod.main([
                'install', '--bundle', str(bundle_v1), '--auto-hook',
                '--local-root', str(self.local_tv),
            ])
        self.assertEqual(rc, 0, out.getvalue())
        inst = json.loads(out.getvalue())
        self.assertTrue(inst['ok'])
        self.assertEqual(inst['manifest']['hook']['type'], 'ipk')
        self.assertEqual(inst['manifest']['hook']['target'], '/APPS/installer.ipk')
        orig_hook_record = inst['manifest']['hook']
        orig_installed_at = inst['manifest']['installedAtUtc']

        # Persist user prefs inside state/ to verify upgrade preserves them untouched.
        prefs_file = self.local_tv / 'APPS/alvidaa/directfb/state/alvidaa-prefs.json'
        prefs_file.write_text('{"alvidaa_clock_12h":true}\n', encoding='utf-8')

        # Build v2 bundle with updated binaries and without stale-old.rgba.
        ui_v2 = self.root / 'ui_v2'
        sup_v2 = self.root / 'sup_v2'
        assets_v2 = self.root / 'assets_v2'
        make_candidate_dir(ui_v2, 'native-replacement-fmtv', b'\x7fELF-mock-ui-v2')
        make_candidate_dir(sup_v2, 'alvidaa-supervisor', b'\x7fELF-mock-sup-v2', role='alvidaa-supervisor')
        assets_v2.mkdir()
        (assets_v2 / 'fonts.list').write_text('Inter.ttf\n', encoding='utf-8')
        (assets_v2 / 'Inter.ttf').write_bytes(b'mock-inter-v2')
        (assets_v2 / 'wallpaper.rgba').write_bytes(b'FRA2v2')
        bundle_v2 = self.root / 'bundle-v2.tar.gz'
        self.mod.package_bundle(ui_v2, sup_v2, assets_v2, bundle_v2)

        out2 = io.StringIO()
        with patch('sys.stdout', out2):
            rc2 = self.mod.main([
                'upgrade', '--bundle', str(bundle_v2), '--keep-profile',
                '--local-root', str(self.local_tv),
            ])
        self.assertEqual(rc2, 0, out2.getvalue())
        upg = json.loads(out2.getvalue())
        self.assertTrue(upg['ok'])
        self.assertTrue(upg['enabled'])
        self.assertTrue(upg['keptProfile'])
        self.assertIn('/APPS/alvidaa/directfb/assets/stale-old.rgba', upg['prunedAssets'])
        self.assertEqual(upg['manifest']['hook'], orig_hook_record)
        self.assertEqual(upg['manifest']['installedAtUtc'], orig_installed_at)
        self.assertIn('upgradedAtUtc', upg['manifest'])

        # Verify updated binaries, pruned stale asset, intact prefs, and status check.
        self.assertEqual((self.local_tv / 'APPS/alvidaa/directfb/bin/alvidaa-ui').read_bytes(), b'\x7fELF-mock-ui-v2')
        self.assertEqual((self.local_tv / 'APPS/alvidaa/directfb/bin/alvidaa-supervisor').read_bytes(), b'\x7fELF-mock-sup-v2')
        self.assertFalse((self.local_tv / 'APPS/alvidaa/directfb/assets/stale-old.rgba').exists())
        self.assertEqual(prefs_file.read_text(encoding='utf-8'), '{"alvidaa_clock_12h":true}\n')

        out3 = io.StringIO()
        with patch('sys.stdout', out3):
            rc3 = self.mod.main(['status', '--local-root', str(self.local_tv)])
        self.assertEqual(rc3, 0, out3.getvalue())
        st = json.loads(out3.getvalue())
        self.assertTrue(st['filesIntact'])
        self.assertTrue(st['hookIntact'])
        self.assertTrue(st['enabled'])

    def test_install_migrates_an_existing_install_from_the_old_default_dir(self) -> None:
        bundle = self.root / 'bundle.tar.gz'
        self.mod.package_bundle(self.ui_dir, self.sup_dir, self.assets_dir, bundle)
        ipk_postinst = (
            b'#!/bin/sh\nif [ "$1" = "configure" ]; then\n'
            b'  ' + self.mod.IPK_ANCHOR + b'dropbear -p 8008 &\nfi\n'
        )
        ipk_host = self.local_tv / 'APPS/installer.ipk'
        ipk_host.parent.mkdir(parents=True, exist_ok=True)
        ipk_host.write_bytes(make_synthetic_ipk(ipk_postinst))
        original_ipk = ipk_host.read_bytes()
        legacy = self.mod.LEGACY_INSTALL_DIR

        def run(*argv):
            out = io.StringIO()
            with patch('sys.stdout', out), patch('sys.stderr', io.StringIO()):
                rc = self.mod.main([*argv, '--local-root', str(self.local_tv)])
            self.assertEqual(rc, 0, out.getvalue())
            return json.loads(out.getvalue())

        run('install', '--bundle', str(bundle), '--ipk-path', '/APPS/installer.ipk', '--install-dir', legacy)
        old_root = self.local_tv / 'var/local/alvidaa'
        (old_root / 'directfb/state/alvidaa-prefs.json').write_text('{"alvidaa_clock_12h":true}\n', encoding='utf-8')
        (old_root / 'apps/demo/bin').mkdir(parents=True)
        (old_root / 'apps/demo/app.json').write_text('{"schema":1,"id":"demo"}\n', encoding='utf-8')
        (old_root / 'apps/demo/bin/demo').write_bytes(b'#!/bin/sh\n')

        # Everything except `install` keeps working on the install that is really there.
        st = run('status')
        self.assertEqual(st['installDir'], legacy)
        self.assertTrue(st['filesIntact'])
        self.assertEqual(run('list-apps')['appsDir'], '/var/local/alvidaa/apps')
        self.assertFalse((self.local_tv / 'APPS/alvidaa').exists())

        # Too little room at the new place: refused before anything is touched.
        with patch.object(self.mod.LocalRootBackend, 'free_kib', return_value=self.mod.MIGRATION_FREE_RESERVE_KIB), \
                patch('sys.stdout', io.StringIO()), self.assertRaisesRegex(SystemExit, 'unchanged'):
            self.mod.main(['install', '--bundle', str(bundle), '--local-root', str(self.local_tv)])
        self.assertTrue(run('status')['filesIntact'])
        self.assertFalse((self.local_tv / 'APPS/alvidaa').exists())

        res = run('install', '--bundle', str(bundle))
        self.assertEqual(res['migratedFrom'],
                         {'installDir': legacy, 'prefsRestored': True, 'appsMoved': ['demo'], 'appsLeft': []})
        self.assertEqual(res['manifest']['installDir'], '/APPS/alvidaa/directfb')
        self.assertEqual(res['manifest']['hook']['target'], '/APPS/installer.ipk')
        new_root = self.local_tv / 'APPS/alvidaa'
        self.assertEqual((new_root / 'directfb/state/alvidaa-prefs.json').read_text(encoding='utf-8'),
                         '{"alvidaa_clock_12h":true}\n')
        self.assertEqual((new_root / 'apps/demo/bin/demo').read_bytes(), b'#!/bin/sh\n')
        self.assertTrue((new_root / 'app-data').is_dir() and (new_root / 'homebrew').is_dir())
        for gone in ('directfb', 'apps', 'directfb-prefs.backup.json'):
            self.assertFalse((old_root / gone).exists(), gone)

        st = run('status')
        self.assertEqual(st['installDir'], '/APPS/alvidaa/directfb')
        self.assertTrue(st['filesIntact'] and st['hookIntact'])

        # An app that would eat into the free-space reserve stays where it was.
        (old_root / 'apps/big').mkdir(parents=True)
        (old_root / 'apps/big/app.json').write_text('{"schema":1,"id":"big"}\n', encoding='utf-8')
        backend = self.mod.LocalRootBackend(self.local_tv, self.mod.NeverTouchGuard())
        with patch.object(self.mod.LocalRootBackend, 'free_kib', return_value=self.mod.MIGRATION_FREE_RESERVE_KIB):
            left = self.mod.adopt_legacy_leftovers('/APPS/alvidaa/directfb', backend, {})
        self.assertEqual((left['appsMoved'], left['appsLeft']), ([], ['big']))
        self.assertTrue((old_root / 'apps/big/app.json').is_file())
        self.assertFalse((new_root / 'apps/big').exists())

        # Uninstall puts the hook back and leaves the app, but not the empty shared folders.
        run('uninstall')
        self.assertEqual(ipk_host.read_bytes(), original_ipk)
        self.assertTrue((new_root / 'apps/demo/app.json').is_file())
        self.assertFalse((new_root / 'app-data').exists() or (new_root / 'homebrew').exists())

    def test_install_list_remove_native_app_dir_and_tarball(self) -> None:
        # Minimal valid 32-bit LE ARMv7 ELF header (EI_CLASS=1, EI_DATA=1, e_machine=40=0x28).
        arm_elf = b'\x7fELF\x01\x01\x01' + b'\x00' * 9 + b'\x02\x00\x28\x00' + b'\x00' * 32
        starter_png = Path(__file__).resolve().parent / 'examples/native-app-starter/icon.png'

        # 1) Install from a directory (with dotfile config, PNG icon via stdlib, and skipped .git/.DS_Store).
        app_src = self.root / 'src-demo'
        (app_src / 'bin').mkdir(parents=True)
        (app_src / 'lib').mkdir()
        (app_src / '.config/demo').mkdir(parents=True)
        (app_src / '.git').mkdir()
        (app_src / 'bin/demo').write_bytes(arm_elf)
        (app_src / 'bin/demo').chmod(0o755)
        (app_src / 'lib/libfoo.so').write_bytes(b'so-v1')
        (app_src / '.config/demo/default.ini').write_text('key=val\n', encoding='utf-8')
        (app_src / '.git/HEAD').write_text('ref: refs/heads/main\n', encoding='utf-8')
        (app_src / '.DS_Store').write_bytes(b'junk')
        (app_src / 'icon.png').write_bytes(starter_png.read_bytes())
        (app_src / 'stale.txt').write_text('old\n', encoding='utf-8')
        (app_src / 'app.json').write_text(json.dumps({
            'schema': 1,
            'id': 'demo',
            'name': 'Demo App',
            'exec': 'bin/demo',
            'args': ['--v1'],
            'libraryPaths': ['lib'],
            'env': {'SDL_VIDEODRIVER': 'directfb'},
            'runAs': 'ui',
            'homeKey': 'sigterm',
            'icon': 'icon.png',
        }), encoding='utf-8')

        out = io.StringIO()
        with patch.dict(sys.modules, {'PIL': None, 'PIL.Image': None}), \
             patch.object(self.mod.native_app_pkg.shutil, 'which', return_value=None), \
             patch('sys.stdout', out):
            rc = self.mod.main(['install-app', str(app_src), '--local-root', str(self.local_tv)])
        self.assertEqual(rc, 0, out.getvalue())
        res = json.loads(out.getvalue())
        self.assertTrue(res['ok'])
        self.assertEqual(res['id'], 'demo')
        self.assertEqual(res['tileId'], 'native_demo')
        self.assertEqual(res['appDir'], '/APPS/alvidaa/apps/demo')
        self.assertEqual(res['appDataDir'], '/APPS/alvidaa/app-data/demo')
        self.assertTrue(res['iconStaged'])
        installed_bin = self.local_tv / 'APPS/alvidaa/apps/demo/bin/demo'
        self.assertEqual(installed_bin.read_bytes(), arm_elf)
        self.assertTrue(installed_bin.stat().st_mode & 0o111)
        self.assertTrue(self.mod.native_app_pkg.is_valid_fra_icon((self.local_tv / 'APPS/alvidaa/apps/demo/icon.rgba').read_bytes()))
        self.assertEqual(
            (self.local_tv / 'APPS/alvidaa/apps/demo/.config/demo/default.ini').read_text(encoding='utf-8'),
            'key=val\n',
        )
        self.assertFalse((self.local_tv / 'APPS/alvidaa/apps/demo/.git').exists())
        self.assertFalse((self.local_tv / 'APPS/alvidaa/apps/demo/.DS_Store').exists())
        app_data_dir = self.local_tv / 'APPS/alvidaa/app-data/demo'
        self.assertTrue(app_data_dir.is_dir())
        save_file = app_data_dir / 'save.dat'
        save_file.write_text('slot1=ok\n', encoding='utf-8')

        # 2) list-apps shows demo.
        out_ls = io.StringIO()
        with patch('sys.stdout', out_ls):
            rc_ls = self.mod.main(['list-apps', '--local-root', str(self.local_tv)])
        self.assertEqual(rc_ls, 0, out_ls.getvalue())
        ls_res = json.loads(out_ls.getvalue())
        self.assertEqual(len(ls_res['apps']), 1)
        self.assertEqual(ls_res['apps'][0]['id'], 'demo')
        self.assertEqual(ls_res['apps'][0]['tileId'], 'native_demo')

        # 3) Replace atomically from a wrapped .tar.gz archive (./demo/...) with dotfiles; stale.txt disappears, saves stay.
        pkg_tgz = self.root / 'demo-v2.tar.gz'
        with tarfile.open(pkg_tgz, 'w:gz') as tf:
            for rel, data, mode in (
                ('./demo/app.json', json.dumps({
                    'schema': 1, 'id': 'demo', 'name': 'Demo v2', 'exec': 'run.sh',
                }).encode('utf-8'), 0o644),
                ('./demo/run.sh', b'#!/bin/sh\necho v2\n', 0o755),
                ('./demo/.config/gzdoom/gzdoom.ini', b'[Global]\nvid=1\n', 0o644),
                ('./demo/.DS_Store', b'junk', 0o644),
            ):
                ti = tarfile.TarInfo(rel)
                ti.size = len(data)
                ti.mode = mode
                tf.addfile(ti, io.BytesIO(data))

        out_v2 = io.StringIO()
        with patch('sys.stdout', out_v2):
            rc_v2 = self.mod.main(['install-app', str(pkg_tgz), '--local-root', str(self.local_tv)])
        self.assertEqual(rc_v2, 0, out_v2.getvalue())
        self.assertFalse((self.local_tv / 'APPS/alvidaa/apps/demo/stale.txt').exists())
        self.assertTrue((self.local_tv / 'APPS/alvidaa/apps/demo/run.sh').is_file())
        self.assertEqual(
            (self.local_tv / 'APPS/alvidaa/apps/demo/.config/gzdoom/gzdoom.ini').read_text(encoding='utf-8'),
            '[Global]\nvid=1\n',
        )
        self.assertFalse((self.local_tv / 'APPS/alvidaa/apps/demo/config/gzdoom/gzdoom.ini').exists())
        self.assertFalse((self.local_tv / 'APPS/alvidaa/apps/demo/.DS_Store').exists())
        self.assertEqual(save_file.read_text(encoding='utf-8'), 'slot1=ok\n')
        self.assertEqual(json.loads(out_v2.getvalue())['name'], 'Demo v2')

        # 4) Default remove-app removes bundle but preserves persistent app-data; --purge-data deletes it.
        out_rm = io.StringIO()
        with patch('sys.stdout', out_rm):
            rc_rm = self.mod.main(['remove-app', 'demo', '--local-root', str(self.local_tv)])
        self.assertEqual(rc_rm, 0, out_rm.getvalue())
        self.assertFalse(json.loads(out_rm.getvalue())['dataPurged'])
        self.assertFalse((self.local_tv / 'APPS/alvidaa/apps/demo').exists())
        self.assertTrue(save_file.is_file())

        out_re = io.StringIO()
        with patch('sys.stdout', out_re):
            self.assertEqual(self.mod.main(['install-app', str(pkg_tgz), '--local-root', str(self.local_tv)]), 0)
        # On a TV the data folder belongs to the app's user, so it can never pass the root-owned
        # path check itself: purge must rely on its parent, and still work once the app is gone.
        real_check = self.mod.LocalRootBackend.check_rollback_paths

        def check(backend, paths, **kw):
            if any(p.endswith('/app-data/demo') for p in paths):
                raise RuntimeError('Untrusted rollback path; keep files and recover manually')
            return real_check(backend, paths, **kw)

        out_purge = io.StringIO()
        with patch('sys.stdout', out_purge), patch.object(self.mod.LocalRootBackend, 'check_rollback_paths', check):
            rc_purge = self.mod.main(['remove-app', 'demo', '--purge-data', '--local-root', str(self.local_tv)])
        self.assertEqual(rc_purge, 0, out_purge.getvalue())
        self.assertTrue(json.loads(out_purge.getvalue())['dataPurged'])
        self.assertFalse(app_data_dir.exists())

        app_data_dir.mkdir(parents=True)
        out_late = io.StringIO()
        with patch('sys.stdout', out_late):
            self.assertEqual(self.mod.main(['remove-app', 'demo', '--purge-data', '--local-root', str(self.local_tv)]), 0)
        late = json.loads(out_late.getvalue())
        self.assertEqual((late['removed'], late['dataPurged']), (False, True))
        self.assertFalse(app_data_dir.exists())

        with self.assertRaises(SystemExit):
            self.mod.main(['remove-app', 'demo', '--local-root', str(self.local_tv)])

        bogus = self.local_tv / 'APPS/alvidaa/apps/bogus'
        bogus.mkdir(parents=True)
        (bogus / 'keep.txt').write_text('keep', encoding='utf-8')
        with self.assertRaises(SystemExit):
            self.mod.main(['remove-app', 'bogus', '--local-root', str(self.local_tv)])
        self.assertTrue((bogus / 'keep.txt').exists())

        # 5) Explicit --install-dir override still works for legacy /var/local/alvidaa/directfb layouts.
        out_legacy = io.StringIO()
        with patch('sys.stdout', out_legacy):
            rc_leg = self.mod.main([
                'install-app', str(pkg_tgz),
                '--install-dir', '/var/local/alvidaa/directfb',
                '--local-root', str(self.local_tv),
            ])
        self.assertEqual(rc_leg, 0, out_legacy.getvalue())
        leg = json.loads(out_legacy.getvalue())
        self.assertEqual(leg['appDir'], '/var/local/alvidaa/apps/demo')
        self.assertEqual(leg['appDataDir'], '/var/local/alvidaa/app-data/demo')

    def test_install_app_rejects_bad_manifests_and_arch(self) -> None:
        # x86-64 ELF (EI_CLASS=2, e_machine=62=0x3e) rejected unless --allow-any-arch.
        x64_elf = b'\x7fELF\x02\x01\x01' + b'\x00' * 9 + b'\x02\x00\x3e\x00' + b'\x00' * 32
        x64_dir = self.root / 'x64-app'
        x64_dir.mkdir()
        (x64_dir / 'app').write_bytes(x64_elf)
        (x64_dir / 'app').chmod(0o755)
        (x64_dir / 'app.json').write_text(json.dumps({
            'schema': 1, 'id': 'x64app', 'name': 'X64', 'exec': 'app',
        }), encoding='utf-8')
        with self.assertRaises(SystemExit):
            self.mod.main(['install-app', str(x64_dir), '--local-root', str(self.local_tv)])
        out_ok = io.StringIO()
        with patch('sys.stdout', out_ok):
            self.assertEqual(
                self.mod.main(['install-app', str(x64_dir), '--allow-any-arch', '--local-root', str(self.local_tv)]), 0
            )

        # Disallowed env key (LD_PRELOAD) rejected.
        bad_env = self.root / 'bad-env'
        bad_env.mkdir()
        (bad_env / 'run.sh').write_text('#!/bin/sh\n', encoding='utf-8')
        (bad_env / 'run.sh').chmod(0o755)
        (bad_env / 'app.json').write_text(json.dumps({
            'schema': 1, 'id': 'badenv', 'name': 'Bad', 'exec': 'run.sh',
            'env': {'LD_PRELOAD': '/tmp/x.so'},
        }), encoding='utf-8')
        with self.assertRaises(SystemExit):
            self.mod.main(['install-app', str(bad_env), '--local-root', str(self.local_tv)])

        # Tar archive with path traversal rejected.
        bad_tgz = self.root / 'evil.tar.gz'
        with tarfile.open(bad_tgz, 'w:gz') as tf:
            ti = tarfile.TarInfo('../escape.txt')
            ti.size = 4
            tf.addfile(ti, io.BytesIO(b'evil'))
        with self.assertRaises(SystemExit):
            self.mod.main(['install-app', str(bad_tgz), '--local-root', str(self.local_tv)])

        # Directory containing a symlink rejected.
        sym_dir = self.root / 'sym-app'
        sym_dir.mkdir()
        (sym_dir / 'run.sh').symlink_to('/bin/sh')
        (sym_dir / 'app.json').write_text(json.dumps({
            'schema': 1, 'id': 'symapp', 'name': 'Sym', 'exec': 'run.sh',
        }), encoding='utf-8')
        with self.assertRaises(SystemExit):
            self.mod.main(['install-app', str(sym_dir), '--local-root', str(self.local_tv)])

    def test_default_fast_boot_and_early_arm_ipk_lifecycle(self) -> None:
        # Build a realistic re_sshd IPK (including Dropbear binaries in data.tar.gz) + Phoenix/operation-ui files.
        def ar_entry(name: str, body: bytes) -> bytes:
            hdr = f'{name:<16}{0:<12}{0:<6}{0:<6}{100644:<8}{len(body):<10}`\n'.encode('ascii')
            return hdr + body + (b'\n' if len(body) % 2 else b'')

        orig_postinst = (
            b'#!/bin/sh\n'
            b'D=/APPS/.re_sshd\n'
            b'SRC=/APPS/pkgs/APPS/.re_sshd\n'
            b'mkdir -p "$D" 2>/dev/null\n'
            b'{\n'
            b'  if [ -f "$D/dropbear.pid" ]; then kill "$(cat "$D/dropbear.pid")" 2>/dev/null; sleep 1; fi\n'
            b'  ./dropbear-root -s -r "$D/hostkey_ed25519" -p 8008 -P "$D/dropbear.pid" 2>/dev/null\n'
            b'  sleep 1\n'
            b'  iptables -I FIREWALL_IN_EULAON 1 -p tcp --dport 8008 -j ACCEPT 2>&1\n'
            b'  (exec 3<>/dev/tcp/192.0.2.1/9000) 2>&1 && echo DEVTCP-OK || echo DEVTCP-FAIL:$?\n'
            b'  iptables -N ALV_BLOCK 2>/dev/null\n'
            b'  iptables -F ALV_BLOCK\n'
            b'  # tier-2 endpoints\n'
            b'  for IP in 203.0.113.10 203.0.113.11; do\n'
            b'      iptables -A ALV_BLOCK -d $IP -j REJECT\n'
            b'  done\n'
            b'  iptables -C OUTPUT -j ALV_BLOCK 2>/dev/null || iptables -I OUTPUT 1 -j ALV_BLOCK\n'
            b'  echo "--- native Home: no extra launcher server ---"\n'
            b'  # BEGIN SIBLING_HOOK_V1\n'
            b'  echo "sibling hook"\n'
            b'  # END SIBLING_HOOK_V1\n'
            b'  echo "--- step: phone home ---"\n'
            b'} > "$D/installer_log.txt" 2>&1\n'
            b'exit 0\n'
        )
        ctrl_buf = io.BytesIO()
        with tarfile.open(fileobj=ctrl_buf, mode='w') as tf:
            info = tarfile.TarInfo('./postinst')
            info.size = len(orig_postinst)
            info.mode = 0o755
            tf.addfile(info, io.BytesIO(orig_postinst))
        data_buf = io.BytesIO()
        with tarfile.open(fileobj=data_buf, mode='w') as tf:
            for rel, payload in (
                ('./APPS/.re_sshd/dropbear-root', bytes((i * 73 + 19) & 0xFF for i in range(4096))),
                ('./APPS/.re_sshd/dropbearkey', bytes((i * 131 + 7) & 0xFF for i in range(2048))),
                ('./APPS/.re_sshd/authorized_keys', b'ssh-ed25519 AAAA test\n'),
            ):
                info = tarfile.TarInfo(rel)
                info.size = len(payload)
                info.mode = 0o755
                tf.addfile(info, io.BytesIO(payload))
        orig_ipk = (
            b'!<arch>\n'
            + ar_entry('debian-binary', b'2.0\n')
            + ar_entry('control.tar.gz', gzip.compress(ctrl_buf.getvalue(), mtime=0))
            + ar_entry('data.tar.gz', gzip.compress(data_buf.getvalue(), mtime=0))
        )

        # Stage TV files matching an MTK9602 re_sshd TV.
        (self.local_tv / 'APPS/.re_sshd').mkdir(parents=True, exist_ok=True)
        (self.local_tv / 'APPS/.re_sshd/dropbear-root').write_bytes(b'bin')
        (self.local_tv / 'APPS/.re_sshd/hostkey_ed25519').write_bytes(b'key')
        ipk_host = self.local_tv / 'APPS/installer.ipk'
        ipk_host.write_bytes(orig_ipk)

        sl_host = self.local_tv / 'APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/serviceList.json'
        sl_host.parent.mkdir(parents=True, exist_ok=True)
        orig_sl = (json.dumps([
            {'id': 'ipchandler', 'autoStart': True, 'isKeepAlive': True},
            {'id': 're_sshd', 'autoStart': True, 'isKeepAlive': False},
        ], indent=4) + '\n').encode('utf-8')
        sl_host.write_bytes(orig_sl)

        re_host = self.local_tv / 'APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/re_sshd/index.js'
        re_host.parent.mkdir(parents=True, exist_ok=True)
        orig_re = (
            '"use strict";\n'
            'const net = require("net");\n'
            'const SOCKET = "/var/run/superwatch_socket";\n'
            'const PAYLOADS = ["80:54:80;re.installer", "81:53:81;/APPS/installer.ipk;re.installer;"];\n'
            'function log(m) {}\n'
            'function dropbearRunning() { return false; }\n'
            'function sendOne(p) { return Promise.resolve(""); }\n'
            'async function arm() {\n'
            '    for (let i = 1; i <= 36; i++) {\n'
            '        if (dropbearRunning()) return;\n'
            '        await sendOne(PAYLOADS[0]);\n'
            '        await sendOne(PAYLOADS[1]);\n'
            '    }\n'
            '}\n'
            'class ReSshd {\n'
            '    async start() {\n'
            '        log("re_sshd start pid=" + process.pid);\n'
            '        if (dropbearRunning()) return;\n'
            '        arm();\n'
            '    }\n'
            '}\n'
            'module.exports = ReSshd;\n'
        ).encode('utf-8')
        re_host.write_bytes(orig_re)

        ph_host = self.local_tv / 'APPS/pkgs/tv.vidaa.jsservice.basic/CHA/phoenix.server.js'
        orig_ph = b"'use strict'\nconst ws_port = 9009\n"
        ph_host.write_bytes(orig_ph)

        launcher_host = self.local_tv / 'APPS/channelA/operation-ui/apps/launcher/js/app.js'
        launcher_host.parent.mkdir(parents=True, exist_ok=True)
        orig_launcher = b'self._V_M_.launcher=function(){return {route:[]};};\n'
        launcher_host.write_bytes(orig_launcher)

        cache_file = self.local_tv / 'var/local/hisenseUI/cobalt_home/.cache/cobalt/compiled_js/stale.bin'
        cache_file.parent.mkdir(parents=True, exist_ok=True)
        cache_file.write_bytes(b'cached')

        common = [
            'python3', str(INSTALLER_PATH),
            '--ui-dir', str(self.ui_dir),
            '--supervisor-dir', str(self.sup_dir),
            '--assets-dir', str(self.assets_dir),
            '--local-root', str(self.local_tv),
        ]

        # 1) Default install automatically optimizes IPK + applies all 4 bootTweaks + clears Cobalt cache.
        inst = subprocess.run(common + ['install', '--auto-hook'], check=True, capture_output=True, text=True)
        inst_res = json.loads(inst.stdout)
        self.assertTrue(inst_res['ok'])
        tweak_ids = [t['id'] for t in inst_res['manifest']['bootTweaks']]
        self.assertEqual(
            set(tweak_ids),
            {'launcher-boot-curtain', 're-sshd-service-list', 're-sshd-index', 'phoenix-early-arm'},
        )
        self.assertFalse(cache_file.exists(), 'Cobalt compiled_js cache must be cleared after patching app.js')

        # IPK is slimmed and postinst launches boot.sh before ALV_BLOCK without sleeps or dead /dev/tcp.
        patched_ipk = ipk_host.read_bytes()
        self.assertLess(len(patched_ipk), len(orig_ipk))
        members = {n: b for n, _, b in self.mod._ar_members(patched_ipk)}
        with tarfile.open(fileobj=io.BytesIO(members['data.tar.gz']), mode='r:gz') as dt:
            self.assertEqual([m.name for m in dt.getmembers()], ['./APPS/.re_sshd/authorized_keys'])
        with tarfile.open(fileobj=io.BytesIO(members['control.tar.gz']), mode='r:gz') as ct:
            post = ct.extractfile('./postinst').read().decode('utf-8')
        self.assertIn(self.mod.FAST_POSTINST_MARKER, post)
        self.assertLess(post.index(self.mod.HOOK_BEGIN), post.index('iptables -N ALV_BLOCK'))
        self.assertIn('for IP in 203.0.113.10 203.0.113.11; do', post)
        self.assertIn('iptables -C OUTPUT -j ALV_BLOCK', post)
        self.assertIn('# BEGIN SIBLING_HOOK_V1', post)
        self.assertIn('echo "sibling hook"', post)
        self.assertNotIn('/dev/tcp/', post)
        self.assertNotIn('sleep 1', post)

        # serviceList.json has re_sshd at index 0.
        self.assertEqual(json.loads(sl_host.read_text(encoding='utf-8'))[0]['id'], 're_sshd')

        # re_sshd/index.js & phoenix.server.js implement parallel worker_threads early-arm + fast-first 81:53.
        re_patched = re_host.read_text(encoding='utf-8')
        self.assertIn('super.start();', re_patched)
        self.assertIn('sendInstallFast', re_patched)
        self.assertIn('__alvidaaArmPromise', re_patched)
        ph_patched = ph_host.read_text(encoding='utf-8')
        self.assertIn(self.mod.PHOENIX_EARLY_ARM_BEGIN, ph_patched)
        self.assertIn('81:53:81;/APPS/installer.ipk;re.installer;', ph_patched)
        self.assertIn('require("worker_threads")', ph_patched)
        self.assertIn('new Worker(workerCode', ph_patched)
        launcher_patched = launcher_host.read_text(encoding='utf-8')
        self.assertIn(self.mod.BOOT_CURTAIN_BEGIN, launcher_patched)
        self.assertIn('"alvidaa"', launcher_patched)
        self.assertIn('@keyframes alvidaa-splash-bar', launcher_patched)
        self.assertIn('alvidaa-boot-splash-css', launcher_patched)

        # Verify valid JS syntax with node --check (including the embedded workerCode string).
        if shutil.which('node'):
            for js_path in (re_host, ph_host, launcher_host):
                subprocess.run(['node', '--check', str(js_path)], check=True, capture_output=True)
            import re as _re
            m_worker = _re.search(r'const workerCode = ("(?:[^"\\]|\\.)*");', ph_patched)
            self.assertIsNotNone(m_worker)
            worker_js = self.root / 'worker_check.js'
            worker_js.write_text(json.loads(m_worker.group(1)), encoding='utf-8')
            subprocess.run(['node', '--check', str(worker_js)], check=True, capture_output=True)

        # 2) Status reports bootTweaksIntact=True; upgrade preserves bootTweaks.
        st = json.loads(subprocess.run(common + ['status'], check=True, capture_output=True, text=True).stdout)
        self.assertTrue(st['bootTweaksIntact'])
        up = json.loads(subprocess.run(common + ['upgrade'], check=True, capture_output=True, text=True).stdout)
        self.assertEqual(len(up['manifest']['bootTweaks']), 4)

        # 3) External change to a tweak target refuses uninstall without modifying anything.
        saved_ph = ph_host.read_bytes()
        ph_host.write_bytes(saved_ph + b'// external edit\n')
        refused = subprocess.run(common + ['uninstall'], capture_output=True, text=True)
        self.assertNotEqual(refused.returncode, 0)
        self.assertIn('nothing was modified', refused.stderr)
        self.assertEqual(ipk_host.read_bytes(), patched_ipk)
        ph_host.write_bytes(saved_ph)

        # 4) Uninstall restores IPK + all 4 tweaked files byte-for-byte and clears Cobalt cache again.
        cache_file.write_bytes(b'cached-again')
        un = json.loads(subprocess.run(common + ['uninstall'], check=True, capture_output=True, text=True).stdout)
        self.assertTrue(un['hookRestored'])
        self.assertEqual(set(un['bootTweaksRestored']), set(tweak_ids))
        self.assertEqual(ipk_host.read_bytes(), orig_ipk)
        self.assertEqual(sl_host.read_bytes(), orig_sl)
        self.assertEqual(re_host.read_bytes(), orig_re)
        self.assertEqual(ph_host.read_bytes(), orig_ph)
        self.assertEqual(launcher_host.read_bytes(), orig_launcher)
        self.assertFalse(cache_file.exists())

    def test_default_boot_curtain_applies_for_shell_hook_root_method(self) -> None:
        hook_host = self.local_tv / 'var/local/alvidaa/boot-hook.sh'
        hook_host.parent.mkdir(parents=True, exist_ok=True)
        orig_hook = b'#!/bin/sh\necho custom-root-hook\n'
        hook_host.write_bytes(orig_hook)

        launcher_host = self.local_tv / 'APPS/channelA/operation-ui/apps/launcher/js/app.js'
        launcher_host.parent.mkdir(parents=True, exist_ok=True)
        orig_launcher = b'self._V_M_.launcher=function(){return {route:[]};};\n'
        launcher_host.write_bytes(orig_launcher)

        common = [
            'python3', str(INSTALLER_PATH),
            '--ui-dir', str(self.ui_dir),
            '--supervisor-dir', str(self.sup_dir),
            '--assets-dir', str(self.assets_dir),
            '--local-root', str(self.local_tv),
        ]
        inst = json.loads(subprocess.run(
            common + ['install', '--hook-script', '/var/local/alvidaa/boot-hook.sh', '--curtain-sec', '25'],
            check=True, capture_output=True, text=True,
        ).stdout)
        self.assertEqual([t['id'] for t in inst['manifest']['bootTweaks']], ['launcher-boot-curtain'])
        self.assertIn('if (u >= 25) return stockFactory();', launcher_host.read_text(encoding='utf-8'))

        un = json.loads(subprocess.run(common + ['uninstall'], check=True, capture_output=True, text=True).stdout)
        self.assertEqual(un['bootTweaksRestored'], ['launcher-boot-curtain'])
        self.assertEqual(launcher_host.read_bytes(), orig_launcher)
        self.assertEqual(hook_host.read_bytes(), orig_hook)

    def test_boot_animation_maxtime_create_and_restore_lifecycle(self) -> None:
        boot_anim = self.local_tv / 'usr/local/bin/boot_animation'
        boot_anim.parent.mkdir(parents=True, exist_ok=True)
        boot_anim.write_bytes(b'\x7fELF')
        maxtime_conf = self.local_tv / 'var/local/debug_animation_maxtime.conf'
        maxtime_conf.parent.mkdir(parents=True, exist_ok=True)

        common = [
            'python3', str(INSTALLER_PATH),
            '--ui-dir', str(self.ui_dir),
            '--supervisor-dir', str(self.sup_dir),
            '--assets-dir', str(self.assets_dir),
            '--local-root', str(self.local_tv),
        ]

        # 1) When debug_animation_maxtime.conf does not exist, install creates it with "0\n".
        self.assertFalse(maxtime_conf.exists())
        inst = json.loads(subprocess.run(common + ['install'], check=True, capture_output=True, text=True).stdout)
        tweaks = {t['id']: t for t in inst['manifest']['bootTweaks']}
        self.assertIn('boot-animation-maxtime', tweaks)
        self.assertTrue(tweaks['boot-animation-maxtime']['created'])
        self.assertIsNone(tweaks['boot-animation-maxtime']['backupPath'])
        self.assertEqual(maxtime_conf.read_bytes(), b'0\n')

        st = json.loads(subprocess.run(common + ['status'], check=True, capture_output=True, text=True).stdout)
        self.assertTrue(st['bootTweaksIntact'])
        self.assertIn('boot-animation-maxtime', st['bootTweaks'])

        # External modification to the created file refuses uninstall safely.
        maxtime_conf.write_bytes(b'9999\n')
        refused = subprocess.run(common + ['uninstall'], capture_output=True, text=True)
        self.assertNotEqual(refused.returncode, 0)
        self.assertIn('nothing was modified', refused.stderr)
        self.assertEqual(maxtime_conf.read_bytes(), b'9999\n')
        maxtime_conf.write_bytes(b'0\n')

        # Clean uninstall deletes the created file.
        un = json.loads(subprocess.run(common + ['uninstall'], check=True, capture_output=True, text=True).stdout)
        self.assertIn('boot-animation-maxtime', un['bootTweaksRestored'])
        self.assertFalse(maxtime_conf.exists())

        # 2) When debug_animation_maxtime.conf already existed, install backs it up and uninstall restores it.
        maxtime_conf.write_bytes(b'5000\n')
        inst2 = json.loads(subprocess.run(common + ['install'], check=True, capture_output=True, text=True).stdout)
        tweaks2 = {t['id']: t for t in inst2['manifest']['bootTweaks']}
        self.assertFalse(tweaks2['boot-animation-maxtime'].get('created', False))
        self.assertIsNotNone(tweaks2['boot-animation-maxtime']['backupPath'])
        self.assertEqual(maxtime_conf.read_bytes(), b'0\n')

        un2 = json.loads(subprocess.run(common + ['uninstall'], check=True, capture_output=True, text=True).stdout)
        self.assertIn('boot-animation-maxtime', un2['bootTweaksRestored'])
        self.assertEqual(maxtime_conf.read_bytes(), b'5000\n')


class SshStagingTests(unittest.TestCase):
    """Run the emitted shell locally with only the named TV commands available."""

    def setUp(self):
        self.mod = load_installer()
        td = tempfile.TemporaryDirectory()
        self.addCleanup(td.cleanup)
        self.root = Path(td.name) / "TV's files"
        self.root.mkdir()
        self.tools = Path(td.name) / 'tools'
        self.tools.mkdir()
        for name in ('mkdir', 'chmod', 'cat', 'mv', 'ln', 'rm'):
            (self.tools / name).symlink_to(Path('/usr/bin') / name)
        busybox = patch.object(self.mod, 'BUSYBOX', str(self.tools / 'busybox'))
        busybox.start()
        self.addCleanup(busybox.stop)
        self.script('busybox', 'case "$1" in stat|rmdir) tool=$1; shift; exec /usr/bin/"$tool" "$@";; *) exit 127;; esac')
        self.backend = object.__new__(self.mod.SshBackend)
        self.backend.guard = self.mod.NeverTouchGuard()
        self.backend._run = lambda cmd, stdin_bytes=None, check=True, **kw: subprocess.run(
            ['/bin/sh', '-c', cmd], input=stdin_bytes, check=check,
            env={'PATH': str(self.tools), 'TV_ROOT': str(self.root)}, capture_output=True, **kw)

    def script(self, name, body):
        path = self.tools / name
        path.unlink(missing_ok=True)
        path.write_text('#!/bin/sh\n' + body + '\n')
        path.chmod(0o755)

    def test_folder_protection_anchor_and_immutable_flag(self):
        anchor = self.mod.protected_anchor
        self.backend.path_warnings = {'/var/local'}
        self.assertEqual(anchor('/var/local/alvidaa/directfb', self.backend), '/var/local/alvidaa')
        # Directly in the mount root: protecting it would block our own writes.
        self.assertIsNone(anchor('/var/local/directfb', self.backend))
        self.assertIsNone(anchor('/data/alvidaa/directfb', self.backend))
        self.assertIsNone(anchor('/var/localx/alvidaa/directfb', self.backend))
        # Without lsattr/chattr the protection is unavailable, never an error.
        target = self.root / 'alvidaa'
        target.mkdir()
        self.assertIsNone(self.backend.dir_immutable(str(target)))
        self.assertFalse(self.backend.set_dir_immutable(str(target), True))
        flag = self.root / 'flag'
        self.script('lsattr', '[ "$1" = -d ] || exit 2; [ -e "$TV_ROOT/flag" ] && echo "----i--A------e----- $2" || echo "-------A------e----- $2"')
        self.script('chattr', 'case "$1" in +i) : > "$TV_ROOT/flag";; -i) rm -f "$TV_ROOT/flag";; *) exit 2;; esac')
        self.assertIs(self.backend.dir_immutable(str(target)), False)
        self.assertTrue(self.backend.set_dir_immutable(str(target), True))
        self.assertTrue(flag.exists())
        self.assertIs(self.backend.dir_immutable(str(target)), True)
        self.assertTrue(self.backend.set_dir_immutable(str(target), False))
        self.assertFalse(flag.exists())
        # A symlink is never flagged, and a chattr that silently does nothing is reported as failure.
        link = self.root / 'link'
        link.symlink_to(target)
        self.assertIsNone(self.backend.dir_immutable(str(link)))
        self.assertFalse(self.backend.set_dir_immutable(str(link), True))
        self.script('chattr', 'exit 0')
        self.assertFalse(self.backend.set_dir_immutable(str(target), True))

    def test_write_bytes_private_then_rename(self):
        dest = self.root / 'dest'
        dest.write_bytes(b'old')
        old_inode = dest.stat().st_ino
        self.script('chmod', '[ "$(/usr/bin/stat -c %a "${2%/*}")" = 700 ] && exec /bin/chmod "$@"')
        self.backend.write_bytes(str(dest), b'\x00new', 0o755)
        self.assertEqual(dest.read_bytes(), b'\x00new')
        self.assertNotEqual(dest.stat().st_ino, old_inode)
        self.assertEqual(dest.stat().st_mode & 0o777, 0o755)
        self.assertEqual(list(self.root.iterdir()), [dest])

        for tool in ('mv', 'chmod', 'cat'):
            with self.subTest(tool=tool):
                self.script(tool, 'exit 17')
                with self.assertRaises(subprocess.CalledProcessError):
                    self.backend.write_bytes(str(dest), b'bad', 0o600)
                self.assertEqual(dest.read_bytes(), b'\x00new')
                self.assertEqual(list(self.root.iterdir()), [dest])
                (self.tools / tool).unlink()
                (self.tools / tool).symlink_to(Path('/usr/bin') / tool)

    def test_remote_cleanup_refuses_different_stage_inode(self):
        stage = self.root / 'trial'
        with patch.object(self.backend, 'check_rollback_paths'):
            identity = self.backend.create_stage(str(stage), trial=True)
        stage.rename(self.root / 'original')
        stage.mkdir()
        (stage / 'unrelated').write_text('keep')
        with self.assertRaises(subprocess.CalledProcessError):
            self.backend.remove_tree(str(stage), expected_identity=identity)
        self.assertEqual((stage / 'unrelated').read_text(), 'keep')
        self.backend.remove_tree(str(self.root / 'original'), expected_identity=identity)
        self.assertFalse((self.root / 'original').exists())

    def test_trial_wrapper_forwards_deadline_consent_and_transport_failure(self):
        script = self.root / 'bin/alvidaa-supervisor'
        script.parent.mkdir()
        script.write_text('''#!/bin/sh
if [ "$1" = --run ]; then printf '%s\\n' "$@" > "$TV_ROOT/args"; else echo '{"stage":"status"}'; fi
''')
        script.chmod(0o755)
        for consent in (True, False):
            res = self.backend.run_ephemeral_trial(str(self.root), 3, 1000, allow_reboot=consent)
            self.assertEqual(res['supervisorRc'], 0)
            self.assertEqual(res['postRestoreStatus'], {'stage': 'status'})
            args = (self.root / 'args').read_text().splitlines()
            self.assertEqual(args[args.index('--trial-seconds') + 1], '3')
            self.assertGreater(int(args[args.index('--trial-wrapper-pid') + 1]), 1)
            self.assertEqual('--allow-reboot' in args, consent)
        lost = subprocess.CompletedProcess([], 255, b'__ALVIDAA_RC__=0\n', b'Connection closed by remote host')
        with patch.object(self.backend, '_run', return_value=lost), self.assertRaises(subprocess.CalledProcessError):
            self.backend.run_ephemeral_trial(str(self.root), 3, 1000)
        # Reboot-restore cuts SSH with rc 255: return inconclusive disconnect without faking a receipt.
        with patch.object(self.backend, '_run', return_value=lost):
            reboot_res = self.backend.run_ephemeral_trial(str(self.root), 3, 1000, allow_reboot=True)
        self.assertIsNone(reboot_res['supervisorRc'])
        self.assertTrue(reboot_res['sshDisconnected'])
        self.assertEqual(reboot_res['sshRc'], 255)
        self.assertEqual(reboot_res['stderr'], 'Connection closed by remote host')
        # Non-255 remote errors still raise even when allow_reboot=True.
        remote_err = subprocess.CompletedProcess([], 1, b'', b'status failed')
        with patch.object(self.backend, '_run', return_value=remote_err), self.assertRaises(subprocess.CalledProcessError):
            self.backend.run_ephemeral_trial(str(self.root), 3, 1000, allow_reboot=True)

        # Remote existing trial stage converts SSH mkdir File exists into a clear FileExistsError.
        existing = self.root / 'existing-stage'
        existing.mkdir()
        err = subprocess.CalledProcessError(1, ['ssh'], output=b'', stderr=b"mkdir: can't create directory: File exists\n")
        profile = self.mod.load_model_profile(HERE / 'models.json', 'mtk9655-systemui')
        guard = self.mod.NeverTouchGuard()
        with (patch.object(self.backend, 'create_stage', side_effect=err),
              patch.object(self.mod, 'verify_build_candidate', return_value={'binary': script, 'sha256': '0' * 64}),
              patch.object(self.mod, 'collect_assets', return_value=[]),
              self.assertRaisesRegex(FileExistsError, '--replace-stage')):
            self.mod.do_trial(str(existing), self.root, self.root, self.root, profile, self.backend, guard,
                              duration_s=3, first_frame_timeout_ms=1000, keep_trial_dir=False, allow_reboot=True)

    def test_short_input_cannot_publish_partial_replacement(self):
        dest = self.root / 'dest'
        dest.write_bytes(b'original')
        self.script('cat', 'printf prefix')
        with self.assertRaises(subprocess.CalledProcessError):
            self.backend.write_bytes(str(dest), b'complete replacement', 0o755)
        self.assertEqual(dest.read_bytes(), b'original')
        self.assertEqual(list(self.root.iterdir()), [dest])

    def test_collisions_are_neither_used_nor_cleaned(self):
        backup = self.root / 'backup'
        backup.mkdir()
        state = self.root / 'state'
        state.mkdir()
        prefs = state / 'prefs'
        prefs.write_bytes(b'prefs')
        dest = backup / 'dest'
        dest.write_bytes(b'old')
        collision = backup / '.alvidaa-fixed'
        collision.symlink_to(state, target_is_directory=True)
        sentinel = state / 'file'
        sentinel.write_bytes(b'untouched')
        with patch.object(self.mod.secrets, 'token_hex', return_value='fixed'), self.assertRaises(subprocess.CalledProcessError):
            self.backend.write_bytes(str(dest), b'new', 0o600)
        self.assertEqual(dest.read_bytes(), b'old')
        self.assertEqual(prefs.read_bytes(), b'prefs')
        self.assertTrue(collision.is_symlink())
        self.assertEqual(sentinel.read_bytes(), b'untouched')

    def test_status_and_uninstall_on_applet_only_toolbox(self):
        # Model root ownership and trusted ancestors for this unprivileged host scratch tree.
        self.script('busybox', '''tool=$1; shift
if [ "$tool" = stat ] && [ "$2" = '%u %a %h' ]; then
    case "$3" in
        "$TV_ROOT"|"$TV_ROOT"/*) exec /usr/bin/stat -c '0 %a %h' "$3";;
        *) echo '0 755 2'; exit 0;;
    esac
fi
case "$tool" in stat|rmdir) exec /usr/bin/"$tool" "$@";; *) exit 127;; esac''')
        install = self.root / 'install'
        for name in ('bin', 'backup', 'state', 'runtime'):
            (install / name).mkdir(parents=True)
        supervisor = install / 'bin/alvidaa-supervisor'
        supervisor.write_text('#!/bin/sh\necho \'{"result":{"ok":true,"overrideRemoved":true}}\'\n')
        supervisor.chmod(0o755)
        (install / 'manifest.json').write_text(json.dumps({'installDir': str(install), 'files': [
            {'tvPath': str(supervisor), 'sha256': self.mod.sha256_file(supervisor)}]}))
        (install / 'state/alvidaa-prefs.json').write_bytes(b'prefs')
        status = self.mod.do_status(str(install), self.backend)
        self.assertTrue(status['filesIntact'])
        self.assertEqual(status['supervisor']['rc'], 0)
        # An older/missing snapshot helper must retain the tree; no fallback to cat/ln.
        restore_helper = supervisor.read_text()
        supervisor.write_text(restore_helper.replace('echo ', '[ "$1" != --read-prefs ] || exit 2\necho '))
        with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
            self.mod.do_uninstall(str(install), self.backend, keep_prefs=True)
        self.assertEqual((install / 'state/alvidaa-prefs.json').read_bytes(), b'prefs')
        self.assertTrue((install / 'disabled').is_file())
        supervisor.write_text(restore_helper.replace('echo ', '[ "$1" != --read-prefs ] || { printf prefs; exit; }\necho '))
        un = self.mod.do_uninstall(str(install), self.backend, keep_prefs=True)
        self.assertFalse(install.exists())
        saved = Path(un['prefsBackup'])
        self.assertEqual(saved.read_bytes(), b'prefs')
        self.assertEqual(saved.stat().st_mode & 0o777, 0o600)

    def test_remote_preflight_requires_ro_root_superblock_and_exclusive_sticky_stage(self):
        mountinfo = self.root / 'mountinfo'
        run = self.backend._run
        # Both / and /tmp model components of the immutable root; the stage parent is another mount.
        (self.root / 'fd-root').write_text('mnt_id: 42\n')
        (self.root / 'fd-other').write_text('mnt_id: 99\n')
        def simulated(cmd, **kw):
            cmd = cmd.replace('/proc/self/mountinfo', '"$TV_ROOT/mountinfo"')
            return run(cmd.replace('exec 9<"$p"', 'case "$p" in /|/tmp) f=fd-root;; *) f=fd-other;; esac; exec 9<"$p"')
                       .replace('exec 9<"$1"', 'f=fd-other; exec 9<"$1"')
                       .replace('/proc/self/fdinfo/9', '"$TV_ROOT/$f"'), **kw)
        self.backend._run = simulated
        self.script('stat', '''case "$3" in
/) echo '0 775 2';; /tmp) echo '999 775 2';; "$TV_ROOT") exec /usr/bin/stat -c '0 %a %h' "$3";; *) echo '0 755 2';; esac''')
        self.root.chmod(0o1777)
        parent = str(self.root)
        row = '42 11 8:1 / / ro - squashfs /dev/sda1 '
        erofs_row = '42 11 8:1 / / ro - erofs /dev/block/dm-0 '
        for info in (row + 'rw\n', row + 'ro\n' + row + 'ro\n', erofs_row + 'rw\n'):
            mountinfo.write_text(info)
            with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
                self.backend.check_rollback_paths([parent], sticky_leaf=parent)
        mountinfo.write_text(erofs_row + 'ro\n')
        self.backend.check_rollback_paths([parent], sticky_leaf=parent)
        mountinfo.write_text(row + 'ro\n')
        self.backend.check_rollback_paths([parent], sticky_leaf=parent)
        self.root.chmod(0o777)
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([parent], sticky_leaf=parent)
        # Owner decision: a writable vendor data mount root is tolerated with a warning.
        # A bind of a subdirectory, or a writable directory below the mount root, is not.
        # (mountinfo escapes spaces, so the fixture's mount root is a sibling without any.)
        data = self.root.parent / 'data'
        inner = data / 'inner'
        inner.mkdir(parents=True)
        data.chmod(0o777)
        inner.chmod(0o777)
        self.script('stat', f'''case "$3" in
/) echo '0 775 2';; /tmp) echo '999 775 2';; "$TV_ROOT"|{data}|{data}/*) exec /usr/bin/stat -c '0 %a %h' "$3";; *) echo '0 755 2';; esac''')
        mountinfo.write_text(row + 'ro\n' + f'99 42 8:9 /sub {data} rw - ext4 /dev/sda9 rw\n')
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([str(data)])
        mountinfo.write_text(row + 'ro\n' + f'99 42 8:9 / {data} rw - ext4 /dev/sda9 rw\n')
        self.backend.check_rollback_paths([str(data)])
        self.assertEqual(self.backend.path_warnings, {str(data)})
        res = {}
        self.mod.note_path_warnings(res, self.backend)
        self.assertIn('writable by other users', res['pathWarnings'][0])
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([str(inner)])
        inner.chmod(0o755)
        self.backend.check_rollback_paths([str(inner)])
        # The boot hook target may belong to the vendor's user, but only as a plain single-link file.
        hook = inner / 'installer.ipk'
        hook.write_bytes(b'ipk')
        self.script('stat', f'''case "$3" in
/) echo '0 775 2';; /tmp) echo '999 775 2';; {hook}) exec /usr/bin/stat -c '314 %a %h' "$3";; "$TV_ROOT"|{data}|{data}/*) exec /usr/bin/stat -c '0 %a %h' "$3";; *) echo '0 755 2';; esac''')
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([str(hook)])
        self.backend.check_rollback_paths([str(hook)], vendor_file=str(hook))
        self.assertEqual(self.backend.hook_warnings, {str(hook)})
        os.link(hook, inner / 'second-name')
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([str(hook)], vendor_file=str(hook))
        (inner / 'second-name').unlink()
        hook.unlink()
        hook.symlink_to(inner / 'elsewhere')
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([str(hook)], vendor_file=str(hook))
        mountinfo.write_text(row + 'ro\n')
        self.root.chmod(0o1777)
        stage = self.root / 'stage'
        stage.symlink_to(self.root / 'untouched')
        with self.assertRaises(subprocess.CalledProcessError):
            self.backend.create_stage(str(stage), trial=True)
        self.assertFalse((self.root / 'untouched').exists())

    def test_rollback_stat_with_sparse_toolboxes(self):
        self.root.chmod(0o777)
        for toolbox in ('applets only', 'PATH only'):
            with self.subTest(toolbox=toolbox):
                if toolbox == 'PATH only':
                    Path(self.mod.BUSYBOX).unlink()
                    for name in ('stat', 'rmdir'):
                        (self.tools / name).symlink_to(Path('/usr/bin') / name)
                self.backend.check_rollback_paths(['/usr'])
                with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
                    self.backend.check_rollback_paths([str(self.root)])

        (self.tools / 'stat').unlink()
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths(['/usr'])

    def test_folder_protection_supervisor_ioctl_fallback(self):
        # Neither lsattr nor chattr exists in self.tools; SshBackend falls back to alvidaa-supervisor --dir-immutable.
        target = self.root / 'alvidaa'
        target.mkdir()
        sup = self.root / 'alvidaa-supervisor'
        sup.write_text('''#!/bin/sh
[ "$1" = --dir-immutable ] || exit 2
if [ "$3" = --set ]; then
    case "$4" in
        on) : > "$TV_ROOT/ioctl.flag";;
        off) rm -f "$TV_ROOT/ioctl.flag";;
        *) exit 2;;
    esac
fi
if [ -e "$TV_ROOT/ioctl.flag" ]; then
    echo '{"stage":"dir-immutable","supported":true,"immutable":true}'
else
    echo '{"stage":"dir-immutable","supported":true,"immutable":false}'
fi
''', encoding='utf-8')
        sup.chmod(0o755)
        self.assertIs(self.backend.dir_immutable(str(target), supervisor_path=str(sup)), False)
        self.assertTrue(self.backend.set_dir_immutable(str(target), True, supervisor_path=str(sup)))
        self.assertTrue((self.root / 'ioctl.flag').exists())
        self.assertIs(self.backend.dir_immutable(str(target), supervisor_path=str(sup)), True)
        self.assertTrue(self.backend.set_dir_immutable(str(target), False, supervisor_path=str(sup)))
        self.assertFalse((self.root / 'ioctl.flag').exists())

    def test_ssh_native_app_install_unlocks_and_relocks_immutable_anchor(self):
        # Provide tar + mock chown/sync/lsattr/chattr and verify do_install_app unlocks
        # /alvidaa when creating /alvidaa/apps for the first time, then restores +i.
        (self.tools / 'tar').symlink_to(Path('/usr/bin/tar'))
        (self.tools / 'gzip').symlink_to(Path('/usr/bin/gzip'))
        self.script('chown', 'exit 0')
        self.script('sync', 'exit 0')
        anchor = self.root / 'alvidaa'
        anchor.mkdir()
        install_dir = anchor / 'directfb'
        install_dir.mkdir()
        apps_dir = anchor / 'apps'
        flag = self.root / 'anchor.i'
        flag.write_text('1', encoding='utf-8')
        self.script('lsattr', '[ "$1" = -d ] || exit 2; [ -e "$TV_ROOT/anchor.i" ] && echo "----i--A------e----- $2" || echo "-------A------e----- $2"')
        self.script('chattr', 'case "$1" in +i) : > "$TV_ROOT/anchor.i";; -i) rm -f "$TV_ROOT/anchor.i";; *) exit 2;; esac')

        src = self.root / 'pkg'
        src.mkdir()
        (src / 'run.sh').write_text('#!/bin/sh\necho hi\n', encoding='utf-8')
        (src / 'run.sh').chmod(0o755)
        (src / 'app.json').write_text(json.dumps({
            'schema': 1, 'id': 'hello', 'name': 'Hello', 'exec': 'run.sh',
        }), encoding='utf-8')

        guard = self.mod.NeverTouchGuard()
        with patch.object(self.backend, 'check_rollback_paths'):
            res = self.mod.do_install_app(
                src, str(apps_dir), str(install_dir), self.backend, guard,
            )
        self.assertTrue(res['ok'])
        self.assertEqual(res['tileId'], 'native_hello')
        self.assertTrue(flag.exists(), 'immutable anchor must be re-locked after creating appsDir')
        self.assertTrue((apps_dir / 'hello/app.json').is_file())
        self.assertTrue((apps_dir / 'hello/run.sh').is_file())
        self.assertEqual(self.backend.list_subdirs(str(apps_dir)), ['hello'])

        # Moving an app to another base copies it whole, never onto an existing entry, and
        # empty shared folders can then be dropped without touching ones still in use.
        moved = self.root / 'new/apps/hello'
        moved.parent.mkdir(parents=True)
        self.backend.copy_tree(str(apps_dir / 'hello'), str(moved))
        self.assertEqual((moved / 'run.sh').read_bytes(), (apps_dir / 'hello/run.sh').read_bytes())
        self.assertEqual([p.name for p in moved.parent.iterdir()], ['hello'])
        with self.assertRaises(subprocess.CalledProcessError):
            self.backend.copy_tree(str(apps_dir / 'hello'), str(moved))
        (self.root / 'new/empty').mkdir()
        self.backend.remove_empty_dirs([str(self.root / 'new/empty'), str(moved.parent)])
        self.assertFalse((self.root / 'new/empty').exists())
        self.assertTrue(moved.is_dir())

    def test_native_app_icon_staging_and_validation(self):
        import struct
        import zlib

        def make_png(w: int, h: int) -> bytes:
            def chunk(kind: bytes, payload: bytes) -> bytes:
                crc = zlib.crc32(kind + payload) & 0xFFFFFFFF
                return struct.pack('>I', len(payload)) + kind + payload + struct.pack('>I', crc)
            ihdr = struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)
            raw = b''.join(b'\x00' + (b'\xee\x33\x22\xff' * w) for _ in range(h))
            return (
                b'\x89PNG\r\n\x1a\n'
                + chunk(b'IHDR', ihdr)
                + chunk(b'IDAT', zlib.compress(raw, 6))
                + chunk(b'IEND', b'')
            )

        (self.tools / 'tar').symlink_to(Path('/usr/bin/tar'))
        (self.tools / 'gzip').symlink_to(Path('/usr/bin/gzip'))
        self.script('chown', 'exit 0')
        self.script('sync', 'exit 0')
        anchor = self.root / 'alvidaa'
        anchor.mkdir(exist_ok=True)
        install_dir = anchor / 'directfb'
        install_dir.mkdir(exist_ok=True)
        apps_dir = anchor / 'apps'
        apps_dir.mkdir(exist_ok=True)
        guard = self.mod.NeverTouchGuard()

        # 1) Pre-built FRA1 icon passes through without extra conversion.
        pkg_fra = self.root / 'pkg_fra'
        (pkg_fra / 'assets').mkdir(parents=True)
        (pkg_fra / 'run.sh').write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
        (pkg_fra / 'run.sh').chmod(0o755)
        fra1 = b'FRA1' + (2).to_bytes(4, 'little') + (2).to_bytes(4, 'little') + (b'\x11\x22\x33\xff' * 4)
        (pkg_fra / 'assets/tile.rgba').write_bytes(fra1)
        (pkg_fra / 'app.json').write_text(json.dumps({
            'schema': 1, 'id': 'fraapp', 'name': 'FRA App', 'exec': 'run.sh', 'icon': 'assets/tile.rgba',
        }), encoding='utf-8')
        with patch.object(self.backend, 'check_rollback_paths'):
            res_fra = self.mod.do_install_app(pkg_fra, str(apps_dir), str(install_dir), self.backend, guard)
        self.assertTrue(res_fra['ok'])
        self.assertTrue(res_fra['iconStaged'])
        self.assertEqual((apps_dir / 'fraapp/assets/tile.rgba').read_bytes(), fra1)
        self.assertFalse((apps_dir / 'fraapp/icon.rgba').exists())

        # 2) PNG icon converts on host into valid FRA1/FRA2 staged as icon.rgba.
        pkg_png = self.root / 'pkg_png'
        pkg_png.mkdir()
        (pkg_png / 'run.sh').write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
        (pkg_png / 'run.sh').chmod(0o755)
        (pkg_png / 'doom.png').write_bytes(make_png(16, 16))
        (pkg_png / 'app.json').write_text(json.dumps({
            'schema': 1, 'id': 'pngapp', 'name': 'PNG App', 'exec': 'run.sh', 'icon': 'doom.png',
        }), encoding='utf-8')
        with patch.object(self.backend, 'check_rollback_paths'):
            res_png = self.mod.do_install_app(pkg_png, str(apps_dir), str(install_dir), self.backend, guard)
        self.assertTrue(res_png['ok'])
        self.assertTrue(res_png['iconStaged'])
        staged_rgba = (apps_dir / 'pngapp/icon.rgba').read_bytes()
        self.assertTrue(self.mod._is_valid_fra_icon(staged_rgba))

        # 3) Missing or symlink icon path is rejected cleanly.
        (pkg_png / 'app.json').write_text(json.dumps({
            'schema': 1, 'id': 'pngapp', 'name': 'PNG App', 'exec': 'run.sh', 'icon': 'missing.png',
        }), encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'icon does not exist'):
            self.mod.validate_native_app_dir(pkg_png)
        (pkg_png / 'link.png').symlink_to(pkg_png / 'doom.png')
        (pkg_png / 'app.json').write_text(json.dumps({
            'schema': 1, 'id': 'pngapp', 'name': 'PNG App', 'exec': 'run.sh', 'icon': 'link.png',
        }), encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'icon does not exist'):
            self.mod.validate_native_app_dir(pkg_png)

    def test_vendor_tree_file_rollback_validation(self):
        mountinfo = self.root / 'mountinfo'
        mountinfo.write_text('42 11 8:1 / / ro - squashfs /dev/sda1 ro\n')
        (self.root / 'fd-root').write_text('mnt_id: 42\n')
        (self.root / 'fd-other').write_text('mnt_id: 99\n')
        run = self.backend._run

        def simulated(cmd, **kw):
            cmd = cmd.replace('/proc/self/mountinfo', '"$TV_ROOT/mountinfo"')
            return run(cmd.replace('exec 9<"$p"', 'case "$p" in /|/tmp) f=fd-root;; *) f=fd-other;; esac; exec 9<"$p"')
                       .replace('exec 9<"$1"', 'f=fd-other; exec 9<"$1"')
                       .replace('/proc/self/fdinfo/9', '"$TV_ROOT/$f"'), **kw)

        self.backend._run = simulated
        vendor_dir = self.root / 'vendor' / 'app'
        vendor_dir.mkdir(parents=True)
        vendor_file = vendor_dir / 'app.js'
        vendor_file.write_text('ok\n', encoding='utf-8')
        vendor_dir.chmod(0o775)
        vendor_dir.parent.chmod(0o750)
        vendor_file.chmod(0o664)
        self.script('stat', '''case "$3" in
/) echo '0 755 2';;
/tmp) echo '999 755 2';;
"$TV_ROOT"/vendor*) exec /usr/bin/stat -c '305 %a %h' "$3";;
*) exec /usr/bin/stat -c '0 %a %h' "$3";;
esac''')
        # Vendor-owned non-world-writable ancestors + plain regular file pass vendor_tree_file.
        self.backend.check_rollback_paths([str(vendor_file)], vendor_tree_file=str(vendor_file))
        # Plain vendor_file (root-only ancestors) still rejects vendor-owned intermediate dirs.
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([str(vendor_file)], vendor_file=str(vendor_file))
        # World-writable vendor ancestor is still rejected.
        vendor_dir.chmod(0o777)
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([str(vendor_file)], vendor_tree_file=str(vendor_file))
        vendor_dir.chmod(0o775)
        # Symlink target is rejected.
        sym = vendor_dir / 'link.js'
        sym.symlink_to(vendor_file)
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths([str(sym)], vendor_tree_file=str(sym))


class VidaaSuBackendTests(unittest.TestCase):
    """Tests for VidaaSuBackend (--transport su): command lane, shell-lane fallback, and no double-exec."""

    def setUp(self) -> None:
        self.mod = load_installer()
        self.guard = self.mod.NeverTouchGuard()
        self.td = tempfile.TemporaryDirectory(prefix='alvidaa-su-test-')
        self.root = Path(self.td.name)
        self.tv_root = self.root / 'tv'
        self.tv_root.mkdir()
        self.log_path = self.root / 'calls.jsonl'
        self.shell_log_path = self.root / 'shell_calls.jsonl'
        self.token_hex = 'ab' * 32
        self.token_file = self.root / 'token'
        self.token_file.write_text(self.token_hex + '\n', encoding='utf-8')
        self.token_file.chmod(0o600)

        self.ui_dir = self.root / 'ui_build'
        self.sup_dir = self.root / 'sup_build'
        self.assets_dir = self.root / 'assets'
        make_candidate_dir(self.ui_dir, 'native-replacement-fmtv', b'\x7fELF-mock-ui')
        make_candidate_dir(self.sup_dir, 'alvidaa-supervisor', b'\x7fELF-mock-sup', role='alvidaa-supervisor')
        self.assets_dir.mkdir()
        (self.assets_dir / 'Inter.ttf').write_bytes(b'ttf')
        (self.assets_dir / 'fonts.list').write_text('Inter.ttf\n', encoding='utf-8')
        (self.assets_dir / 'wallpaper.rgba').write_bytes(b'\x00' * 16)

        self.fake_su = self.root / 'fake-vidaa-su'
        self.fake_su.write_text(
            '''#!/usr/bin/env python3
import json, os, shutil, subprocess, sys, time
from pathlib import Path

log_file = Path(os.environ['FAKE_SU_LOG'])
mode = os.environ.get('FAKE_SU_MODE', 'ok')
argv = sys.argv[1:]

def record(entry):
    with log_file.open('a', encoding='utf-8') as f:
        f.write(json.dumps(entry) + '\\n')

host = None
cmd_port = None
token_file = None
i = 0
while i < len(argv):
    if argv[i] == '--host':
        host = argv[i + 1]; i += 2
    elif argv[i] == '--cmd-port':
        cmd_port = int(argv[i + 1]); i += 2
    elif argv[i] == '--token-file':
        token_file = argv[i + 1]; i += 2
    else:
        break
verb = argv[i] if i < len(argv) else ''
rest = argv[i + 1:]

record({'host': host, 'cmdPort': cmd_port, 'tokenFile': token_file, 'verb': verb, 'args': rest, 'mode': mode})

if mode == 'pre_send_fail':
    sys.stderr.write(f'vidaa-su: cannot connect to {host}:{cmd_port}: Connection refused\\n')
    sys.exit(1)
if mode == 'auth_refused':
    sys.stderr.write('vidaa-su: the lane refused the token: ERR no token\\n')
    sys.exit(1)
if mode == 'refused_read' and verb == 'pull':
    sys.stderr.write(f'vidaa-su: refusing to read {rest[0]} (never-touch rule /OAD)\\n')
    sys.exit(1)
if mode == 'timeout':
    time.sleep(5)
    sys.exit(1)

if verb == 'status':
    print('pid: 1234\\nshell lane: awake\\ncommand lane: awake')
    sys.exit(0)
if verb == 'exec':
    cmd = ' '.join(rest)
    if mode == 'post_send_fail':
        marker = os.environ.get('FAKE_SU_RAN_MARKER')
        if marker:
            with open(marker, 'a', encoding='utf-8') as mf:
                mf.write('ran\\n')
        sys.stderr.write('vidaa-su: the command lane closed\\n')
        sys.exit(1)
    r = subprocess.run(['sh', '-c', cmd], capture_output=True)
    # Emulate vidaa-su: merged stdout+stderr with lossy UTF-8 text output.
    merged = (r.stdout + r.stderr).decode('utf-8', 'replace')
    sys.stdout.write(merged)
    sys.exit(r.returncode)
if verb == 'execin':
    data = Path(rest[0]).read_bytes()
    cmd = ' '.join(rest[1:])
    if mode == 'post_send_fail':
        sys.stderr.write('vidaa-su: cannot read: Connection reset by peer\\n')
        sys.exit(1)
    r = subprocess.run(['sh', '-c', cmd], input=data, capture_output=True)
    merged = (r.stdout + r.stderr).decode('utf-8', 'replace')
    sys.stdout.write(merged)
    sys.exit(r.returncode)
if verb == 'pull':
    remote, local = rest[0], rest[1]
    if mode == 'post_send_fail':
        sys.stderr.write('vidaa-su: cannot read: Connection reset by peer\\n')
        sys.exit(1)
    data = Path(remote).read_bytes()
    Path(local).write_bytes(data)
    print(f'{remote} -> {local} ({len(data)} bytes)')
    sys.exit(0)
if verb == 'push':
    local, remote = rest[0], rest[1]
    mode_arg = rest[2] if len(rest) > 2 else None
    if mode == 'post_send_fail':
        sys.stderr.write('vidaa-su: push failed: disk error\\n')
        sys.exit(1)
    data = Path(local).read_bytes()
    dst = Path(remote)
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(data)
    if mode_arg and mode_arg.startswith('mode='):
        os.chmod(dst, int(mode_arg.split('=', 1)[1], 8))
    print(f'{local} -> {remote} (wrote {len(data)} bytes)')
    sys.exit(0)

sys.stderr.write(f'vidaa-su: unknown command: {verb}\\n')
sys.exit(2)
''',
            encoding='utf-8',
        )
        self.fake_su.chmod(0o755)
        self._env_patch = patch.dict(os.environ, {'FAKE_SU_LOG': str(self.log_path), 'FAKE_SU_MODE': 'ok'})
        self._env_patch.start()

    def tearDown(self) -> None:
        self._env_patch.stop()
        self.td.cleanup()

    def _read_calls(self) -> list[dict]:
        if not self.log_path.exists():
            return []
        return [json.loads(line) for line in self.log_path.read_text(encoding='utf-8').splitlines() if line.strip()]

    def _start_shell_server(self):
        """Start a minimal authenticated TCP shell-lane server matching root-channel.cjs."""
        import hashlib
        import hmac
        import socket
        import threading

        key = bytes.fromhex(self.token_hex)
        log_path = self.shell_log_path
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(('127.0.0.1', 0))
        srv.listen(8)
        port = srv.getsockname()[1]
        stop = threading.Event()

        def handle(conn):
            try:
                nonce = 'deadbeef1234'
                conn.sendall(f'CHALLENGE {nonce}\n'.encode('utf-8'))
                buf = b''
                while b'\n' not in buf:
                    chunk = conn.recv(4096)
                    if not chunk:
                        return
                    buf += chunk
                auth_line, buf = buf.split(b'\n', 1)
                expected = hmac.new(key, f'vidaa-su-v1 {nonce}'.encode('utf-8'), hashlib.sha256).hexdigest()
                if auth_line.decode('utf-8').strip() != f'AUTH {expected}':
                    conn.sendall(b'ERR no token\n')
                    return
                conn.sendall(b'AUTHOK\n')
                while b'\n' not in buf:
                    chunk = conn.recv(65536)
                    if not chunk:
                        return
                    buf += chunk
                cmd_line = buf.split(b'\n', 1)[0].decode('utf-8')
                with log_path.open('a', encoding='utf-8') as f:
                    f.write(json.dumps({'line': cmd_line}) + '\n')
                # Echo the line like a real interactive shell (tests two-half marker separation).
                conn.sendall((cmd_line + '\n').encode('utf-8'))
                r = subprocess.run(['sh', '-c', cmd_line], capture_output=True)
                conn.sendall(r.stdout + r.stderr)
            finally:
                conn.close()

        def serve():
            srv.settimeout(0.2)
            while not stop.is_set():
                try:
                    conn, _ = srv.accept()
                except socket.timeout:
                    continue
                except OSError:
                    break
                t = threading.Thread(target=handle, args=(conn,), daemon=True)
                t.start()

        thread = threading.Thread(target=serve, daemon=True)
        thread.start()

        def close():
            stop.set()
            srv.close()
            thread.join(timeout=2)

        return port, close

    def _read_shell_calls(self) -> list[dict]:
        if not self.shell_log_path.exists():
            return []
        return [json.loads(line) for line in self.shell_log_path.read_text(encoding='utf-8').splitlines() if line.strip()]

    def test_vidaa_su_run_read_write_status_and_never_touch(self) -> None:
        backend = self.mod.VidaaSuBackend(
            '127.0.0.1',
            self.guard,
            su_bin=str(self.fake_su),
            cmd_port=2424,
            shell_port=2423,
            token_file=self.token_file,
        )
        self.assertEqual(backend.transport_info(), {
            'transport': 'su',
            'host': '127.0.0.1',
            'suBin': str(self.fake_su),
            'cmdPort': 2424,
            'shellPort': 2423,
        })
        st = backend.status()
        self.assertIn('command lane: awake', st)

        # Binary write via push (owner=None) + binary read via pull.
        blob = bytes(range(256)) + b'\x00\xff\xfe\x80'
        target = self.tv_root / 'sub/bin.dat'
        backend.write_bytes(str(target), blob, 0o751)
        self.assertEqual(target.read_bytes(), blob)
        self.assertEqual(target.stat().st_mode & 0o777, 0o751)
        self.assertEqual(backend.read_bytes(str(target)), blob)
        calls = self._read_calls()
        self.assertTrue(any(c['verb'] == 'push' and c['cmdPort'] == 2424 for c in calls))
        self.assertTrue(any(c['verb'] == 'pull' and c['cmdPort'] == 2424 for c in calls))

        # _run with exec and execin (binary stdin preserved).
        r_echo = backend._run('printf "hello-su\\n"')
        self.assertEqual(r_echo.stdout, b'hello-su\n')
        in_dest = self.tv_root / 'in.bin'
        backend._run(f'cat > {in_dest}', stdin_bytes=b'\x00\x01\x02raw-stdin')
        self.assertEqual(in_dest.read_bytes(), b'\x00\x01\x02raw-stdin')

        # Non-zero exit from a normal command is returned (not treated as transport failure).
        r_miss = backend._run(f'test -e {self.tv_root}/nope', check=False)
        self.assertEqual(r_miss.returncode, 1)

        # run_supervisor_cmd separates stderr warnings from JSON stdout.
        sup = self.tv_root / 'fake-sup'
        sup.write_text('#!/bin/sh\necho \'{"ok":true}\'\necho "noisy-warning" >&2\n', encoding='utf-8')
        sup.chmod(0o755)
        sup_res = backend.run_supervisor_cmd(str(sup), ['--status'])
        self.assertEqual(sup_res['rc'], 0)
        self.assertEqual(sup_res['json'], {'ok': True})

        # read_prefs preserves binary bytes and maps rc=3 to None.
        inst = self.tv_root / 'inst'
        (inst / 'bin').mkdir(parents=True)
        (inst / 'state').mkdir(parents=True)
        fake_rp = inst / 'bin/alvidaa-supervisor'
        fake_rp.write_text(
            '#!/bin/sh\n'
            'if [ -e "' + str(inst / 'state/prefs.bin') + '" ]; then cat "' + str(inst / 'state/prefs.bin') + '"; exit 0; fi\n'
            'exit 3\n',
            encoding='utf-8',
        )
        fake_rp.chmod(0o755)
        self.assertIsNone(backend.read_prefs(str(inst / 'state/prefs.bin')))
        (inst / 'state/prefs.bin').write_bytes(blob)
        self.assertEqual(backend.read_prefs(str(inst / 'state/prefs.bin')), blob)

        # NeverTouchGuard blocks forbidden writes and traversal before invoking vidaa-su.
        before = len(self._read_calls())
        for bad in ('/OAD/evil.ipk', '/opt/hisenseUI/startgui.sh', '/var/local/../../../OAD/x'):
            with self.assertRaises(self.mod.NeverTouchError):
                backend.write_bytes(bad, b'bad', 0o644)
        self.assertEqual(len(self._read_calls()), before)

    def test_pre_send_failure_falls_back_to_shell_lane(self) -> None:
        shell_port, close = self._start_shell_server()
        try:
            backend = self.mod.VidaaSuBackend(
                '127.0.0.1',
                self.guard,
                su_bin=str(self.fake_su),
                cmd_port=2424,
                shell_port=shell_port,
                token_file=self.token_file,
            )
            with patch.dict(os.environ, {'FAKE_SU_MODE': 'pre_send_fail'}):
                # 1) exec fallback (including exact newline handling & echo separation).
                r = backend._run('printf "line1\\nline2\\n"')
                self.assertEqual(r.stdout, b'line1\nline2\n')

                # 2) write_bytes fallback (atomic chunked base64 upload via pre-send fallback).
                dest = self.tv_root / 'fallback/payload.bin'
                payload = bytes(range(256)) * 2
                backend.write_bytes(str(dest), payload, 0o640)
                self.assertEqual(dest.read_bytes(), payload)
                self.assertEqual(dest.stat().st_mode & 0o777, 0o640)

                # 3) read_bytes fallback (base64 round-trip preserves raw bytes).
                self.assertEqual(backend.read_bytes(str(dest)), payload)

                # 4) execin fallback (uploads stdin over shell lane and runs command).
                stdin_dest = self.tv_root / 'fallback/stdin.bin'
                backend._run(f'cat > {stdin_dest}', stdin_bytes=b'\x00\xffstdin-ok')
                self.assertEqual(stdin_dest.read_bytes(), b'\x00\xffstdin-ok')

            self.assertGreaterEqual(len(self._read_shell_calls()), 4)
        finally:
            close()

    def test_post_send_failure_and_refusals_never_run_twice(self) -> None:
        shell_port, close = self._start_shell_server()
        ran_marker = self.root / 'ran.marker'
        try:
            backend = self.mod.VidaaSuBackend(
                '127.0.0.1',
                self.guard,
                su_bin=str(self.fake_su),
                cmd_port=2424,
                shell_port=shell_port,
                token_file=self.token_file,
            )
            # 1) Command lane accepted exec and closed -> must NOT fall back to shell lane!
            with patch.dict(os.environ, {'FAKE_SU_MODE': 'post_send_fail', 'FAKE_SU_RAN_MARKER': str(ran_marker)}):
                with self.assertRaisesRegex(RuntimeError, 'after the request was sent'):
                    backend._run('echo once')
                self.assertEqual(ran_marker.read_text(encoding='utf-8').splitlines(), ['ran'])
                self.assertEqual(self._read_shell_calls(), [])

                # 2) execin post-send drop -> must NOT fall back!
                with self.assertRaisesRegex(RuntimeError, 'after the request was sent'):
                    backend._run('cat > /dev/null', stdin_bytes=b'abc')
                self.assertEqual(self._read_shell_calls(), [])

                # 3) pull post-send drop -> must NOT fall back!
                with self.assertRaisesRegex(RuntimeError, 'after the request was sent'):
                    backend.read_bytes(str(self.tv_root / 'any'))
                self.assertEqual(self._read_shell_calls(), [])

                # 4) push post-send error -> must NOT fall back!
                with patch.object(backend, '_run', return_value=subprocess.CompletedProcess([], 0, b'', b'')), \
                        self.assertRaisesRegex(RuntimeError, 'after the request was sent'):
                    backend.write_bytes(str(self.tv_root / 'once.bin'), b'data', 0o644)
                self.assertEqual(self._read_shell_calls(), [])

            # 5) Timeout -> post-send, must NOT fall back!
            with patch.dict(os.environ, {'FAKE_SU_MODE': 'timeout'}), \
                    self.assertRaisesRegex(RuntimeError, 'after the request was sent'):
                backend._run('echo slow', timeout=1)
            self.assertEqual(self._read_shell_calls(), [])

            # 6) Daemon never-touch refusal on pull -> must NOT bypass via shell lane!
            with patch.dict(os.environ, {'FAKE_SU_MODE': 'refused_read'}), \
                    self.assertRaisesRegex(RuntimeError, 'refusing to read'):
                backend.read_bytes('/OAD/foo')
            self.assertEqual(self._read_shell_calls(), [])

            # 7) Token refusal -> must NOT fall back or knock!
            with patch.dict(os.environ, {'FAKE_SU_MODE': 'auth_refused'}), \
                    self.assertRaisesRegex(RuntimeError, 'refused the token'):
                backend._run('echo hi')
            self.assertEqual(self._read_shell_calls(), [])
        finally:
            close()

    def test_cli_transport_flags_doctor_and_plan_end_to_end(self) -> None:
        # Default --transport ssh still requires --key and --known-hosts.
        r_ssh = subprocess.run(
            ['python3', str(INSTALLER_PATH), 'plan', '--host', '192.0.2.1', '--execute',
             '--ui-dir', str(self.ui_dir), '--supervisor-dir', str(self.sup_dir), '--assets-dir', str(self.assets_dir)],
            capture_output=True, text=True,
        )
        self.assertNotEqual(r_ssh.returncode, 0)
        self.assertIn('--key', r_ssh.stderr)

        # --transport su --host requires --execute just like ssh.
        r_no_exec = subprocess.run(
            ['python3', str(INSTALLER_PATH), 'install', '--transport', 'su', '--host', '127.0.0.1',
             '--ui-dir', str(self.ui_dir), '--supervisor-dir', str(self.sup_dir), '--assets-dir', str(self.assets_dir)],
            capture_output=True, text=True,
        )
        self.assertNotEqual(r_no_exec.returncode, 0)
        self.assertIn('--execute', r_no_exec.stderr)

        # Offline doctor --transport su reports transport metadata cleanly.
        r_doc_off = subprocess.run(
            ['python3', str(INSTALLER_PATH), 'doctor', '--transport', 'su',
             '--su-bin', str(self.fake_su), '--su-cmd-port', '2524', '--su-shell-port', '2523',
             '--ui-dir', str(self.ui_dir), '--supervisor-dir', str(self.sup_dir), '--assets-dir', str(self.assets_dir)],
            check=True, capture_output=True, text=True,
        )
        doc_off = json.loads(r_doc_off.stdout)
        self.assertTrue(doc_off['ok'])
        self.assertEqual(doc_off['transport'], 'su')
        t_check = next(c for c in doc_off['checks'] if c['check'] == 'transport')
        self.assertEqual(t_check['detail']['suBin'], str(self.fake_su))
        self.assertEqual(t_check['detail']['cmdPort'], 2524)
        self.assertEqual(t_check['detail']['shellPort'], 2523)

        # VIDAA_SU_BIN env var is honored when --su-bin is omitted.
        env_su = {**os.environ, 'VIDAA_SU_BIN': str(self.fake_su)}
        r_doc_env = subprocess.run(
            ['python3', str(INSTALLER_PATH), 'doctor', '--transport', 'su',
             '--ui-dir', str(self.ui_dir), '--supervisor-dir', str(self.sup_dir), '--assets-dir', str(self.assets_dir)],
            check=True, capture_output=True, text=True, env=env_su,
        )
        doc_env = json.loads(r_doc_env.stdout)
        t_env = next(c for c in doc_env['checks'] if c['check'] == 'transport')
        self.assertEqual(t_env['detail']['suBin'], str(self.fake_su))

        # Live doctor --transport su --host 127.0.0.1 --execute invokes vidaa-su status & probes cleanly.
        r_doc_live = subprocess.run(
            ['python3', str(INSTALLER_PATH), 'doctor', '--transport', 'su',
             '--model-profile', 'mtk9602-hisenseui',
             '--host', '127.0.0.1', '--execute',
             '--su-bin', str(self.fake_su), '--su-cmd-port', '2624', '--su-shell-port', '2623',
             '--ui-dir', str(self.ui_dir), '--supervisor-dir', str(self.sup_dir), '--assets-dir', str(self.assets_dir)],
            check=True, capture_output=True, text=True,
        )
        doc_live = json.loads(r_doc_live.stdout)
        self.assertTrue(doc_live['ok'])
        self.assertEqual(doc_live['transport'], 'su')
        t_live = next(c for c in doc_live['checks'] if c['check'] == 'transport')
        self.assertIn('command lane: awake', t_live['detail']['status'])
        self.assertTrue(any(c['verb'] == 'status' and c['cmdPort'] == 2624 for c in self._read_calls()))

        # plan --transport su works end-to-end.
        r_plan = subprocess.run(
            ['python3', str(INSTALLER_PATH), 'plan', '--transport', 'su',
             '--su-bin', str(self.fake_su),
             '--ui-dir', str(self.ui_dir), '--supervisor-dir', str(self.sup_dir), '--assets-dir', str(self.assets_dir)],
            check=True, capture_output=True, text=True,
        )
        plan = json.loads(r_plan.stdout)
        self.assertTrue(plan['neverTouchVerified'])


if __name__ == '__main__':
    unittest.main()
