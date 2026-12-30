import errno
import json
import os
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path
from unittest.mock import Mock, patch

from server import vidaa_server

DOOM = {"name": "Doom", "url": "http://127.0.0.1:8770/doom"}


def write_config(path, config):
    path.write_text(json.dumps(config))


class ShortcutConfigTests(unittest.TestCase):
    """config.json writes for user-added web app tiles."""

    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp_dir.cleanup)
        self.config_path = Path(self.temp_dir.name) / "config.json"
        write_config(self.config_path, {
            "serverUrl": "http://127.0.0.1:8765",
            "homeView": "next",
            "shortcuts": [dict(DOOM)],
            "watcher": {"enabled": True, "interval": 3, "cooldown": 6,
                        "homeDelay": 0, "paused": False},
        })
        config_patch = patch.object(vidaa_server, "CONFIG_FILE", str(self.config_path))
        config_patch.start()
        self.addCleanup(config_patch.stop)

    def saved(self):
        return json.loads(self.config_path.read_text())

    def test_add_persists_custom_tile_beside_the_builtin(self):
        rows = vidaa_server.upsert_shortcut("Home Assistant", "https://ha.example.com/", "\u2302")

        self.assertEqual([row["name"] for row in rows], ["Doom", "Home Assistant"])
        self.assertFalse(rows[0]["custom"])
        self.assertTrue(rows[1]["custom"])
        saved = self.saved()
        self.assertEqual(saved["shortcuts"][0], DOOM)
        self.assertEqual(saved["shortcuts"][1], {
            "name": "Home Assistant", "url": "https://ha.example.com/",
            "glyph": "\u2302", "custom": True,
        })
        self.assertEqual(saved["serverUrl"], "http://127.0.0.1:8765")
        self.assertEqual(saved["watcher"]["interval"], 3)

    def test_update_replaces_the_tile_in_place(self):
        vidaa_server.upsert_shortcut("Example", "https://example.com/")

        rows = vidaa_server.upsert_shortcut("example", "https://example.com/new", "\u2605")

        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[1]["name"], "example")
        self.assertEqual(rows[1]["url"], "https://example.com/new")
        self.assertEqual(rows[1]["glyph"], "\u2605")
        self.assertEqual(len(self.saved()["shortcuts"]), 2)

    def test_remove_only_deletes_custom_tiles(self):
        vidaa_server.upsert_shortcut("Example", "https://example.com/")

        rows = vidaa_server.remove_shortcut("EXAMPLE")

        self.assertEqual([row["name"] for row in rows], ["Doom"])
        self.assertEqual(self.saved()["shortcuts"], [DOOM])

        before = self.config_path.read_text()
        with self.assertRaises(vidaa_server.ShortcutError) as builtin:
            vidaa_server.remove_shortcut("Doom")
        self.assertEqual(builtin.exception.status, 409)
        self.assertIn("built-in", str(builtin.exception))
        self.assertEqual(self.config_path.read_text(), before)

        with self.assertRaises(vidaa_server.ShortcutError) as missing:
            vidaa_server.remove_shortcut("Absent")
        self.assertEqual(missing.exception.status, 404)

    def test_upsert_refuses_to_overwrite_a_builtin(self):
        before = self.config_path.read_text()

        with self.assertRaises(vidaa_server.ShortcutError) as error:
            vidaa_server.upsert_shortcut("doom", "https://example.com/")

        self.assertEqual(error.exception.status, 409)
        self.assertEqual(self.config_path.read_text(), before)

    def test_invalid_drafts_are_rejected_and_change_nothing(self):
        before = self.config_path.read_text()
        cases = (
            (("X", "javascript:alert(1)", None), "url must start with http"),
            (("X", "file:///var/etc/passwd", None), "url must start with http"),
            (("X", "data:text/html,<b>hi</b>", None), "url must start with http"),
            (("X", "example.com", None), "url must start with http"),
            (("X", "http:example.com", None), "url must include a host"),
            (("X", "http://exa mple.com/", None), "url must not contain spaces"),
            (("X", "http://", None), "url must include a host"),
            (("X", "http://[::1", None), "invalid host or port"),
            (("", "https://example.com/", None), "name is required"),
            (("   ", "https://example.com/", None), "name is required"),
            ((None, "https://example.com/", None), "name is required"),
            (("bad\nname", "https://example.com/", None), "control characters"),
            (("X", "", None), "url is required"),
            (("X", "https://example.com/", "toolongglyph"), "glyph must be at most"),
            (("X", "https://example.com/", 7), "glyph must be text"),
        )
        for args, message in cases:
            with self.subTest(args=args):
                with self.assertRaises(vidaa_server.ShortcutError) as error:
                    vidaa_server.upsert_shortcut(*args)
                self.assertIn(message, str(error.exception))
                self.assertEqual(error.exception.status, 400)
        self.assertEqual(self.config_path.read_text(), before)

    def test_missing_shortcuts_key_is_created(self):
        write_config(self.config_path, {})

        rows = vidaa_server.upsert_shortcut("Example", "https://example.com/")

        self.assertEqual([row["name"] for row in rows], ["Example"])
        self.assertEqual(self.saved()["shortcuts"][0]["custom"], True)

    def test_malformed_shortcuts_key_is_reported(self):
        write_config(self.config_path, {"shortcuts": "nope"})

        with self.assertRaises(ValueError):
            vidaa_server.list_shortcuts()
        with self.assertRaises(ValueError):
            vidaa_server.upsert_shortcut("Example", "https://example.com/")

    def test_inplace_fallback_keeps_the_inode_when_rename_is_unavailable(self):
        before_ino = os.stat(self.config_path).st_ino

        with patch.object(
            vidaa_server.tempfile,
            "NamedTemporaryFile",
            side_effect=OSError(errno.EROFS, "Read-only file system"),
        ):
            rows = vidaa_server.upsert_shortcut("Example", "https://example.com/")

        self.assertEqual(len(rows), 2)
        self.assertEqual(os.stat(self.config_path).st_ino, before_ino)
        self.assertEqual(len(self.saved()["shortcuts"]), 2)
        self.assertEqual(list(Path(self.temp_dir.name).glob(".config-*.tmp")), [])


class ShortcutHttpTests(unittest.TestCase):
    """The /api/shortcuts endpoints over real HTTP."""

    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp_dir.cleanup)
        self.config_path = Path(self.temp_dir.name) / "config.json"
        write_config(self.config_path, {
            "shortcuts": [dict(DOOM)],
            "watcher": {"enabled": True, "interval": 3, "cooldown": 6,
                        "homeDelay": 0, "paused": False},
        })
        config_patch = patch.object(vidaa_server, "CONFIG_FILE", str(self.config_path))
        config_patch.start()
        self.addCleanup(config_patch.stop)

        self.bridge = Mock()
        bridge_patch = patch.object(vidaa_server.Handler, "bridge", self.bridge, create=True)
        bridge_patch.start()
        self.addCleanup(bridge_patch.stop)

        self.httpd = ThreadingHTTPServer(("127.0.0.1", 0), vidaa_server.Handler)
        thread = threading.Thread(target=self.httpd.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join, 2)
        self.addCleanup(self.httpd.server_close)
        self.addCleanup(self.httpd.shutdown)
        self.base = f"http://127.0.0.1:{self.httpd.server_port}"

    def open(self, method, path, body=None, origin=None, raw=None):
        headers = {}
        data = raw
        if body is not None:
            data = json.dumps(body).encode("utf-8")
        if data is not None:
            headers["Content-Type"] = "application/json"
        if origin:
            headers["Origin"] = origin
        req = urllib.request.Request(self.base + path, data=data, headers=headers, method=method)
        return urllib.request.urlopen(req, timeout=5)

    def error(self, method, path, body=None, origin=None, raw=None):
        with self.assertRaises(urllib.error.HTTPError) as raised:
            self.open(method, path, body=body, origin=origin, raw=raw)
        payload = json.loads(raised.exception.read().decode("utf-8"))
        raised.exception.close()
        return raised.exception.code, payload

    def test_get_lists_builtin_and_custom_tiles(self):
        with self.open("GET", "/api/shortcuts") as response:
            payload = json.load(response)
        self.assertTrue(payload["ok"])
        self.assertEqual(payload["shortcuts"], [dict(DOOM, custom=False)])

        vidaa_server.upsert_shortcut("Example", "https://example.com/", "\u2605")
        with self.open("GET", "/api/shortcuts") as response:
            payload = json.load(response)
        self.assertEqual([row["name"] for row in payload["shortcuts"]], ["Doom", "Example"])
        self.assertEqual(payload["shortcuts"][1]["glyph"], "\u2605")

    def test_post_adds_broadcasts_and_rejects_bad_urls(self):
        with self.open("POST", "/api/shortcuts",
                       body={"name": "Example", "url": "https://example.com/", "glyph": "\u2605"},
                       origin=self.base) as response:
            payload = json.load(response)
        self.assertEqual(response.status, 200)
        self.assertEqual([row["name"] for row in payload["shortcuts"]], ["Doom", "Example"])
        self.bridge._emit.assert_called_once()
        event = self.bridge._emit.call_args.args[0]
        self.assertEqual(event["t"], "apps")
        self.assertEqual([row["name"] for row in event["shortcuts"]], ["Doom", "Example"])

        self.bridge._emit.reset_mock()
        status, payload = self.error("POST", "/api/shortcuts",
                                     body={"name": "Evil", "url": "javascript:alert(1)"},
                                     origin=self.base)
        self.assertEqual(status, 400)
        self.assertIn("url must start with http", payload["error"])
        self.bridge._emit.assert_not_called()

        status, payload = self.error("POST", "/api/shortcuts",
                                     body={"name": "", "url": "https://example.com/"},
                                     origin=self.base)
        self.assertEqual(status, 400)
        self.assertIn("name is required", payload["error"])

        status, payload = self.error("POST", "/api/shortcuts",
                                     body={"name": "Doom", "url": "https://example.com/"},
                                     origin=self.base)
        self.assertEqual(status, 409)
        self.assertIn("built-in", payload["error"])

        status, payload = self.error("POST", "/api/shortcuts",
                                     body={"name": "Example", "url": "https://example.com/"},
                                     origin="http://evil.example")
        self.assertEqual(status, 403)

        status, payload = self.error("POST", "/api/shortcuts", raw=b"not json")
        self.assertEqual(status, 400)
        self.assertIn("invalid JSON body", payload["error"])

        status, payload = self.error("POST", "/api/shortcuts", raw=b"[" + b" " * 5000 + b"]")
        self.assertEqual(status, 400)
        self.assertIn("request body must be 1-4096 bytes", payload["error"])

    def test_delete_removes_only_custom_tiles(self):
        vidaa_server.upsert_shortcut("Example", "https://example.com/")
        self.bridge._emit.reset_mock()

        with self.open("DELETE", "/api/shortcuts?name=Example", origin=self.base) as response:
            payload = json.load(response)
        self.assertEqual(response.status, 200)
        self.assertEqual([row["name"] for row in payload["shortcuts"]], ["Doom"])
        self.bridge._emit.assert_called_once()
        self.assertEqual(self.bridge._emit.call_args.args[0]["t"], "apps")

        status, payload = self.error("DELETE", "/api/shortcuts?name=Doom", origin=self.base)
        self.assertEqual(status, 409)
        status, payload = self.error("DELETE", "/api/shortcuts", origin=self.base)
        self.assertEqual(status, 400)
        self.assertIn("name is required", payload["error"])
        status, payload = self.error("DELETE", "/api/shortcuts?name=Example",
                                     origin="http://evil.example")
        self.assertEqual(status, 403)

        with self.open("GET", "/api/shortcuts") as response:
            self.assertEqual([row["name"] for row in json.load(response)["shortcuts"]], ["Doom"])

    def test_settings_page_and_helper_script_are_served(self):
        with self.open("GET", "/settings.html") as response:
            page = response.read().decode("utf-8")
        self.assertIn("Home button delay", page)
        self.assertIn("Custom web apps", page)
        self.assertIn('src="/custom-apps.js"', page)

        with self.open("GET", "/custom-apps.js") as response:
            script = response.read().decode("utf-8")
        self.assertIn("validateDraft", script)
        self.assertIn("tileRows", script)

    def test_options_advertises_delete(self):
        req = urllib.request.Request(self.base + "/api/shortcuts", method="OPTIONS")
        with urllib.request.urlopen(req, timeout=5) as response:
            self.assertEqual(response.status, 200)
            self.assertIn("DELETE", response.headers["Access-Control-Allow-Methods"])


if __name__ == "__main__":
    unittest.main()
