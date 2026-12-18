import json
import tempfile
import threading
import unittest
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path
from unittest.mock import patch

from server import vidaa_server


class HomeViewRoutingTests(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.config_path = Path(self.temp_dir.name) / "config.json"
        self.config_path.write_text("{}")
        self.config_patch = patch.object(vidaa_server, "CONFIG_FILE", str(self.config_path))
        self.config_patch.start()
        self.addCleanup(self.config_patch.stop)

    def tearDown(self):
        self.temp_dir.cleanup()

    def test_allowlist_and_fallback(self):
        self.assertEqual(vidaa_server.resolve_home_path(), "/next/app.html")

        for name, expected in (
            ("next", "/next/app.html"),
            ("minimal", "/next/minimal.html"),
            ("canvas", "/index.html"),
            ("arcglass", "/arcglass/index.html"),
            ("MINIMAL", "/next/minimal.html"),
            ("ARCGLASS", "/arcglass/index.html"),
        ):
            self.config_path.write_text(json.dumps({"homeView": name}))
            self.assertEqual(vidaa_server.resolve_home_path(), expected)

        for bad in ("unknown", "../etc/passwd", "/arcglass/index.html", "", None, 123):
            self.config_path.write_text(json.dumps({"homeView": bad}))
            self.assertEqual(vidaa_server.resolve_home_path(), "/next/app.html")

    def test_http_root_serves_configured_view(self):
        httpd = ThreadingHTTPServer(("127.0.0.1", 0), vidaa_server.Handler)
        t = threading.Thread(target=httpd.serve_forever, daemon=True)
        t.start()
        self.addCleanup(httpd.shutdown)
        self.addCleanup(httpd.server_close)
        port = httpd.server_address[1]

        self.config_path.write_text(json.dumps({"homeView": "minimal"}))
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=5) as r:
            body = r.read().decode("utf-8", "replace")
        self.assertIn("alvidaa_usage_v2", body)

        self.config_path.write_text(json.dumps({"homeView": "arcglass"}))
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=5) as r:
            body = r.read().decode("utf-8", "replace")
        self.assertIn("<title>ArcGlass</title>", body)

        self.config_path.write_text(json.dumps({"homeView": "../secret"}))
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/index.html", timeout=5) as r:
            body = r.read().decode("utf-8", "replace")
        self.assertIn("alvidaa_cache_v1", body)


if __name__ == "__main__":
    unittest.main()
