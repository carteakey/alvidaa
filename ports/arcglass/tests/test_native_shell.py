"""Integrated CPU/command/storage/modal owner with private mock peers only."""
from pathlib import Path
import runpy
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]

class NativeShellIntegrationTests(unittest.TestCase):
    def scenario(self,name):
        runner=runpy.run_path(str(ROOT/'tools/run-offline-shell.py'))
        with tempfile.TemporaryDirectory() as tmp:
            result=runner['run'](Path(tmp)/'proof',scenario=name)
            self.assertFalse(result['gpu'])
            self.assertEqual(result['hiddenSkips'],500)
            self.assertEqual(result['commands'],4)
            self.assertGreaterEqual(result['frames'],10)
            self.assertTrue(result['joined'])
            self.assertEqual(result['sourceRefreshAccepted'],name=='normal')
    def test_native_shell_routes_modals_actions_worker_storage_and_500_mock_returns(self):self.scenario('normal')
    def test_bad_source_refresh_retains_last_known_catalog_and_other_features_work(self):self.scenario('refresh-fail')
    def denied(self,scenario):
        runner=runpy.run_path(str(ROOT/'tools/run-offline-shell.py'))
        with tempfile.TemporaryDirectory() as tmp:
            result=runner['run'](Path(tmp)/'proof',scenario=scenario)
            self.assertEqual(result['commandsObserved'],[])
            self.assertEqual(result['barriers'],0)
            self.assertTrue(result['joined'])
    def test_missing_transition_provider_cancels_before_worker_dispatch(self):self.denied('denied')
    def test_fixed_session_expiry_stops_owned_workers_without_commands(self):self.denied('expiry')
    def test_context_loss_ends_session_and_joins_workers(self):self.denied('context-loss')
    def test_channels_grid_tile_opens_cancel_default_confirmation_without_app_dispatch(self):self.denied('channels-shortcut')
    def test_owner_processes_500_navigation_updates_while_source_reader_is_held(self):
        runner=runpy.run_path(str(ROOT/'tools/run-offline-shell.py'))
        with tempfile.TemporaryDirectory() as tmp:
            result=runner['run'](Path(tmp)/'proof',scenario='held-source')
            self.assertEqual(result['commands'],4);self.assertTrue(result['joined'])
