"""Owned Sources gestures/layout plus real worker/private Unix peer; no TV."""
from pathlib import Path
import os
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
UnixPeer = runpy.run_path(str(ROOT / 'tests/test_control_client.py'))['UnixPeer']


class NativeSourceMenuTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = Path(cls.temp.name) / 'sources'
        sources = ['native/home/' + name + '.c' for name in
                   ['actions', 'control-loop', 'source-picker', 'source-menu']]
        sources += ['native/platform/' + name + '.c' for name in
                    ['control-message', 'control-client', 'control-worker', 'native-key-symbols']]
        r = subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pthread',
                            '-Inative/home', '-Inative/platform', 'tests/source-menu-fixture.c',
                            *sources, '-o', str(cls.binary)], cwd=ROOT,
                           capture_output=True, text=True, timeout=25)
        if r.returncode:
            raise RuntimeError(r.stderr)

    def unit(self, case):
        r = subprocess.run([str(self.binary), case], capture_output=True, text=True, timeout=5)
        self.assertEqual(r.returncode, 0, r.stderr)

    def peer(self, case, expected):
        with tempfile.TemporaryDirectory(prefix='ag-source-', dir='/tmp') as tmp:
            directory = Path(tmp).resolve()
            directory.chmod(0o700)
            peer = UnixPeer(directory, 'withhold' if case in ('timeout', 'cancel-sent') else 'reply')
            process = None
            try:
                process = subprocess.Popen([str(self.binary), case, str(directory),
                                            str(os.getuid()), str(os.getpid())],
                                           stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                           stderr=subprocess.PIPE, text=True)
                if case == 'cancel-sent':
                    self.assertTrue(peer.full_request.wait(3))
                    process.stdin.write('x')
                    process.stdin.flush()
                _, stderr = process.communicate(timeout=6)
                self.assertEqual(process.returncode, 0, stderr)
                if expected is None:
                    self.assertFalse(peer.accepted.wait(0.1), 'cancelled/refused selection opened a connection')
                else:
                    self.assertTrue(peer.request_recorded.wait(1))
                self.assertEqual(len(peer.requests), 0 if expected is None else 1)
                if expected is not None:
                    self.assertEqual(peer.requests[0][32:].split(b'\0')[0], expected)
                    self.assertEqual(peer.requests[0][:5], b'AGC1' + (b'\1' if case == 'foreign' else b'\2'))
                self.assertEqual(peer.errors, [])
            finally:
                if process and process.poll() is None:
                    process.kill()
                    process.wait(timeout=3)
                peer.close()

    def test_display_names_are_owned_utf8_and_never_command_ids(self): self.unit('catalog')
    def test_exact_cancellation_retains_running_slot_and_burns_queued_token(self): self.unit('cancel')
    def test_empty_sources_can_be_closed_without_commands(self): self.unit('empty')
    def test_navigation_paging_and_disconnected_hdmi_selection(self): self.unit('navigation')
    def test_repeat_or_consumed_press_cannot_activate_a_source(self): self.unit('fresh')
    def test_channels_require_cancel_default_confirmation_and_fresh_ok(self): self.unit('channels')
    def test_disabled_source_reports_unavailable_without_pending_command(self): self.unit('disabled')
    def test_refresh_preserves_id_and_invalidates_press_and_old_completion(self): self.unit('refresh')
    def test_scope_and_malformed_events_cannot_reuse_selection(self): self.unit('scope')
    def test_request_generation_cannot_wrap(self): self.unit('limit')
    def test_cec_rename_and_reorder_dispatch_exact_id_through_worker(self): self.peer('renamed', b'HDMI1')
    def test_back_before_poll_sends_nothing(self): self.peer('cancel-queued', None)
    def test_refresh_before_poll_sends_nothing(self): self.peer('refresh-queued', None)
    def test_scope_loss_before_poll_sends_nothing(self): self.peer('scope-queued', None)
    def test_only_confirmed_channel_selection_reaches_worker(self): self.peer('channels-command', b'TV')
    def test_stale_control_revision_rejects_selection_without_send(self): self.peer('stale-revision', None)
    def test_menu_does_not_cancel_or_consume_another_app_command(self): self.peer('foreign', b'exact.app')
    def test_withheld_response_finishes_uncertain_without_retry_or_hide(self): self.peer('timeout', b'HDMI1')
    def test_back_after_full_send_drains_stale_without_replay(self): self.peer('cancel-sent', b'HDMI1')
