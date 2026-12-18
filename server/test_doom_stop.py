import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from server import vidaa_server


class DoomStopTests(unittest.TestCase):
    def test_skips_ssh_when_key_missing(self):
        with patch.object(vidaa_server, "DOOM_KEY", "/nonexistent/tv_root_ed25519"), \
             patch.object(vidaa_server, "doom_ssh") as ssh_mock:
            res = vidaa_server.doom_stop()
        self.assertEqual(res, {"ok": True})
        ssh_mock.assert_not_called()

    def test_handles_ssh_timeout_when_key_present(self):
        with tempfile.TemporaryDirectory() as tmp:
            key = Path(tmp) / "tv_root_ed25519"
            key.write_text("dummy")
            with patch.object(vidaa_server, "DOOM_KEY", str(key)), \
                 patch.object(vidaa_server, "doom_ssh",
                              side_effect=subprocess.TimeoutExpired("ssh", 5)):
                res = vidaa_server.doom_stop()
        self.assertEqual(res, {"ok": False, "error": "ssh timeout"})

    def test_returns_ok_when_doom_stopped(self):
        with tempfile.TemporaryDirectory() as tmp:
            key = Path(tmp) / "tv_root_ed25519"
            key.write_text("dummy")
            fake = subprocess.CompletedProcess(["ssh"], 0, stdout="", stderr="")
            with patch.object(vidaa_server, "DOOM_KEY", str(key)), \
                 patch.object(vidaa_server, "doom_ssh", return_value=fake):
                res = vidaa_server.doom_stop()
        self.assertEqual(res, {"ok": True})


if __name__ == "__main__":
    unittest.main()
