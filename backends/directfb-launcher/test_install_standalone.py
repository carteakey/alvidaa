#!/usr/bin/env python3
"""Offline tests for install-standalone.py (never-touch.json enforcement, install/disable/enable/uninstall, IPK/shell hook rollback) and alvidaa-directfb-boot.sh."""

from pathlib import Path
import gzip
import hashlib
import importlib.util
import io
import json
import os
import subprocess
import tarfile
import tempfile
import unittest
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
        self.assertNotIn('/var/local/alvidaa/directfb/assets/image-asset', planned_paths)
        self.assertIn('/var/local/alvidaa/directfb/assets/font.ttf', planned_paths)

        # 2) Install
        inst = subprocess.run(common + ['install', '--hook-script', '/' + hook_rel], check=True, capture_output=True, text=True)
        inst_res = json.loads(inst.stdout)
        self.assertTrue(inst_res['ok'])
        self.assertTrue(inst_res['enabled'])
        self.assertIn(b'BEGIN ALVIDAA_DIRECTFB_LAUNCHER_V1', hook_host.read_bytes())

        # Save user prefs to verify --keep-prefs on uninstall.
        prefs_file = self.local_tv / 'var/local/alvidaa/directfb/state/alvidaa-prefs.json'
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
        fb_file = self.local_tv / 'var/local/alvidaa/directfb/runtime/fallback.json'
        fb_file.write_text('{"bootId":"x"}\n', encoding='utf-8')
        subprocess.run(common + ['disable'], check=True, capture_output=True, text=True)
        self.assertTrue((self.local_tv / 'var/local/alvidaa/directfb/disabled').exists())
        self.assertFalse((self.local_tv / 'var/local/alvidaa/directfb/enabled').exists())

        subprocess.run(common + ['enable', '--clear-fallback'], check=True, capture_output=True, text=True)
        self.assertTrue((self.local_tv / 'var/local/alvidaa/directfb/enabled').exists())
        self.assertFalse((self.local_tv / 'var/local/alvidaa/directfb/disabled').exists())
        self.assertFalse(fb_file.exists())

        # 5) Uninstall with --keep-prefs -> exact byte-for-byte hook restoration!
        un = subprocess.run(common + ['uninstall', '--keep-prefs'], check=True, capture_output=True, text=True)
        un_res = json.loads(un.stdout)
        self.assertTrue(un_res['ok'])
        self.assertTrue(un_res['hookRestored'])
        self.assertEqual(hook_host.read_bytes(), orig_hook)
        self.assertFalse((self.local_tv / 'var/local/alvidaa/directfb').exists())
        prefs_bak = self.local_tv / 'var/local/alvidaa/directfb-prefs.backup.json'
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

        # Removing disabled -> calls supervisor with --run and expected paths.
        (d / 'disabled').unlink()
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
        # Execute only the file-copy helper in a host scratch tree; never instantiate SSH.
        backend = object.__new__(self.mod.SshBackend)
        backend.guard = self.mod.NeverTouchGuard()
        backend._run = lambda cmd, **kw: subprocess.run(['/bin/sh', '-c', cmd], capture_output=True, **kw)
        root = self.local_tv
        (root / 'backup').mkdir(parents=True)
        (root / 'state').mkdir()
        path = root / 'state/alvidaa-prefs.json'
        self.assertIsNone(backend.read_prefs(str(path)))
        target = root / 'untouched'
        target.write_bytes(b'original')
        path.symlink_to(target)
        with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
            backend.read_prefs(str(path))
        path.unlink()
        path.hardlink_to(target)
        with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
            backend.read_prefs(str(path))
        path.unlink()
        path.write_bytes(b'prefs')
        self.assertEqual(backend.read_prefs(str(path)), b'prefs')
        self.assertEqual(target.read_bytes(), b'original')
        self.assertEqual(list((root / 'backup').iterdir()), [])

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
            return {'rc': 0, 'json': {'result': dict(ok=True, overrideRemoved=True, rebootRequired=True)}}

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
        with patch.object(self.mod.secrets, 'token_hex', return_value='fixed'):
            with self.assertRaises(subprocess.CalledProcessError):
                self.backend.write_bytes(str(dest), b'new', 0o600)
            with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
                self.backend.read_prefs(str(prefs))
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
        self.script('ln', 'exit 3')  # An ln without -P must not turn a failed pin into absent prefs.
        with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
            self.mod.do_uninstall(str(install), self.backend, keep_prefs=True)
        self.assertEqual((install / 'state/alvidaa-prefs.json').read_bytes(), b'prefs')
        self.assertTrue((install / 'disabled').is_file())
        (self.tools / 'ln').unlink()
        (self.tools / 'ln').symlink_to('/usr/bin/ln')
        un = self.mod.do_uninstall(str(install), self.backend, keep_prefs=True)
        self.assertFalse(install.exists())
        saved = Path(un['prefsBackup'])
        self.assertEqual(saved.read_bytes(), b'prefs')
        self.assertEqual(saved.stat().st_mode & 0o777, 0o600)

    def test_preference_pin_and_rollback_stat_with_sparse_toolboxes(self):
        backup = self.root / 'backup'
        backup.mkdir()
        prefs = self.root / 'state' / 'prefs'
        prefs.parent.mkdir()
        prefs.write_bytes(b'prefs')
        self.root.chmod(0o777)
        for toolbox in ('applets only', 'PATH only'):
            with self.subTest(toolbox=toolbox):
                if toolbox == 'PATH only':
                    Path(self.mod.BUSYBOX).unlink()
                    for name in ('stat', 'rmdir'):
                        (self.tools / name).symlink_to(Path('/usr/bin') / name)
                self.assertEqual(self.backend.read_prefs(str(prefs)), b'prefs')
                self.assertEqual(list(backup.iterdir()), [])
                self.backend.check_rollback_paths(['/usr'])
                with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
                    self.backend.check_rollback_paths([str(self.root)])

        self.script('stat', 'echo 2; exit 3')
        with self.assertRaisesRegex(RuntimeError, 'manual recovery'):
            self.backend.read_prefs(str(prefs))
        self.assertEqual(list(backup.iterdir()), [])
        self.assertEqual(prefs.stat().st_nlink, 1)
        self.assertEqual(prefs.read_bytes(), b'prefs')
        (self.tools / 'stat').unlink()
        with self.assertRaisesRegex(RuntimeError, 'Untrusted'):
            self.backend.check_rollback_paths(['/usr'])


if __name__ == '__main__':
    unittest.main()
