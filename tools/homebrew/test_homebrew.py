#!/usr/bin/env python3
"""Offline unit tests for the VIDAA Homebrew Channel CLI, catalog, and server APIs."""

import hashlib
import io
import json
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from unittest.mock import patch

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools.homebrew import homebrew, native_app_pkg  # noqa: E402

STARTER_PNG = REPO_ROOT / "backends" / "directfb-launcher" / "examples" / "native-app-starter" / "icon.png"
ARM_ELF_STUB = b"\x7fELF\x01\x01\x01" + b"\x00" * 9 + b"\x02\x00\x28\x00" + b"\x00" * 32


class HomebrewCatalogAndGuardTests(unittest.TestCase):
    def setUp(self):
        self.guard = homebrew.NeverTouchGuard()
        self.catalog = homebrew.load_catalog()

    def test_catalog_validates_cleanly(self):
        errors = homebrew.validate_catalog(self.catalog, self.guard)
        self.assertEqual(errors, [])
        self.assertEqual(self.catalog["default_base_dir"], "/APPS/alvidaa/homebrew")
        self.assertEqual(self.catalog["selinux_base_dir"], "/APPS/alvidaa/homebrew")
        self.assertEqual(self.catalog["apps_dir"], "/APPS/alvidaa/apps")
        self.assertEqual(self.catalog["app_data_dir"], "/APPS/alvidaa/app-data")
        ids = {p["id"] for p in self.catalog["packages"]}
        self.assertTrue(
            {
                "alvidaa-status",
                "alvidaa-homebrew",
                "jellyfin-web",
                "native-starter",
                "doom-fb",
                "moonlight-vidaa",
                "alvidaa-ambilight",
            }.issubset(ids)
        )
        bad_cat = json.loads(json.dumps(self.catalog))
        bad_cat["packages"][0]["testedSocs"] = []
        self.assertTrue(any("testedSocs" in e for e in homebrew.validate_catalog(bad_cat, self.guard)))
        bad_cat["packages"][0]["testedSocs"] = ["MTK9655", ""]
        self.assertTrue(any("testedSocs" in e for e in homebrew.validate_catalog(bad_cat, self.guard)))

    def test_never_touch_refuses_forbidden_and_traversal_paths(self):
        forbidden = [
            "/OAD/homebrew",
            "/var/local/alvidaa/../../../OAD/evil",
            "/opt/hisenseUI/homebrew",
            "/var/tvservice/reset_working",
            "/APPS/pkgs/NewUpdatedIPK.txt",
            "/APPS/channelA/hisenseUI/index.html",
            "/dev/mmcblk0p20",
            "relative/path",
        ]
        for path in forbidden:
            with self.assertRaises(homebrew.SafetyRefusal, msg=f"expected refusal for {path}"):
                self.guard.assert_allowed(path)

    def test_cli_validate_and_list(self):
        self.assertEqual(homebrew.main(["validate"]), 0)
        self.assertEqual(homebrew.main(["list", "--category", "ambilight", "--json"]), 0)
        self.assertEqual(homebrew.main(["list", "--kind", "native-app", "--json"]), 0)


class HomebrewLifecycleTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.guard = homebrew.NeverTouchGuard()
        self.catalog = homebrew.load_catalog()
        self.target = homebrew.LocalTarget(self.root, self.guard)

        # Seed a realistic stock Appinfo.json with existing apps.
        self.existing_apps = [
            {"Id": "1", "AppName": "Netflix", "URL": "netflix://"},
            {"Id": "3", "AppName": "YouTube", "URL": "youtube://"},
        ]
        self.target.write_text(
            self.catalog["appinfo_path"],
            json.dumps({"AppInfo": self.existing_apps}, indent=2) + "\n",
        )

    def tearDown(self):
        self.tmp.cleanup()

    def test_tile_install_status_drift_and_clean_uninstall(self):
        pkg = homebrew.find_package(self.catalog, "jellyfin-web")
        url = "http://192.168.1.50:8096/"

        res = homebrew.install_package(self.target, self.catalog, pkg, self.guard, url=url)
        self.assertTrue(res["ok"])
        self.assertEqual(res["installed"], "jellyfin-web")

        # Pristine backup preserves stock Appinfo.json byte-for-byte.
        backup_raw = self.target.read_text(res["receipt"]["backup_path"])
        self.assertEqual(json.loads(backup_raw)["AppInfo"], self.existing_apps)

        # Status reports intact.
        st = homebrew.check_status(self.target, self.catalog, self.guard)
        self.assertEqual(len(st["installed"]), 1)
        self.assertTrue(st["installed"][0]["intact"])

        # Re-installing with a new URL updates the tile without overwriting the pristine backup.
        new_url = "http://192.168.1.99:8096/"
        res2 = homebrew.install_package(self.target, self.catalog, pkg, self.guard, url=new_url)
        self.assertTrue(res2["ok"])
        self.assertEqual(json.loads(self.target.read_text(res2["receipt"]["backup_path"]))["AppInfo"], self.existing_apps)

        appinfo = json.loads(self.target.read_text(self.catalog["appinfo_path"]))
        ids = [a["Id"] for a in appinfo["AppInfo"]]
        self.assertEqual(ids, ["1", "3", "jellyfin-web"])
        self.assertEqual(appinfo["AppInfo"][-1]["URL"], new_url)

        # Simulate drift (external modification of URL) and verify status catches it.
        appinfo["AppInfo"][-1]["URL"] = "http://10.0.0.1:8096/"
        self.target.write_text(self.catalog["appinfo_path"], json.dumps(appinfo))
        drifted = homebrew.check_status(self.target, self.catalog, self.guard)
        self.assertFalse(drifted["installed"][0]["intact"])
        self.assertIn("tile URL changed in Appinfo.json", drifted["installed"][0]["drift"])

        # Uninstall removes only jellyfin-web and leaves Netflix + YouTube intact.
        un = homebrew.uninstall_package(self.target, self.catalog, "jellyfin-web", self.guard)
        self.assertTrue(un["ok"])
        after = json.loads(self.target.read_text(self.catalog["appinfo_path"]))
        self.assertEqual(after["AppInfo"], self.existing_apps)
        self.assertEqual(homebrew.check_status(self.target, self.catalog, self.guard)["installed"], [])

    def test_binary_and_daemon_require_matching_sha256_and_support_selinux(self):
        pkg = homebrew.find_package(self.catalog, "alvidaa-ambilight")
        fake_bin = self.root / "build_alvidaa_ambilight"
        payload = b"#!/bin/sh\necho fake-ambilight-daemon\n"
        fake_bin.write_bytes(payload)
        digest = hashlib.sha256(payload).hexdigest()

        # Missing sha256 fails.
        with self.assertRaises(ValueError):
            homebrew.install_package(self.target, self.catalog, pkg, self.guard, artifact=fake_bin)

        # Wrong sha256 is refused.
        with self.assertRaises(homebrew.SafetyRefusal):
            homebrew.install_package(
                self.target,
                self.catalog,
                pkg,
                self.guard,
                artifact=fake_bin,
                expected_sha256="0" * 64,
            )

        # Matching sha256 installs cleanly under canonical /APPS/alvidaa/homebrew/.
        res = homebrew.install_package(
            self.target,
            self.catalog,
            pkg,
            self.guard,
            selinux=True,
            artifact=fake_bin,
            expected_sha256=digest,
        )
        self.assertTrue(res["ok"])
        self.assertTrue(res["receipt"]["install_dir"].startswith("/APPS/alvidaa/homebrew/"))
        self.assertTrue(self.target.exists(res["receipt"]["teardown_script"]))

        st = homebrew.check_status(self.target, self.catalog, self.guard, selinux=True)
        self.assertEqual(len(st["installed"]), 1)
        self.assertTrue(st["installed"][0]["intact"])

        # Mutate binary on target -> drift check detects hash mismatch.
        self.target.write_text(res["receipt"]["binary_path"], "corrupted")
        st_bad = homebrew.check_status(self.target, self.catalog, self.guard, selinux=True)
        self.assertFalse(st_bad["installed"][0]["intact"])
        self.assertIn("binary sha256 mismatch", st_bad["installed"][0]["drift"])

        # Clean uninstall removes install_dir and receipt.
        un = homebrew.uninstall_package(self.target, self.catalog, "alvidaa-ambilight", self.guard, selinux=True)
        self.assertTrue(un["ok"])
        self.assertFalse(self.target.exists(res["receipt"]["install_dir"]))
        self.assertEqual(homebrew.check_status(self.target, self.catalog, self.guard, selinux=True)["installed"], [])

    def test_native_app_dir_tarball_dotfiles_stdlib_png_app_data_and_remote_release(self):
        pkg = homebrew.find_package(self.catalog, "native-starter")

        # 1) Build a directory bundle with PNG icon, .config dotfile, and skipped OS/VCS junk.
        src_dir = self.root / "starter-dir"
        (src_dir / "bin").mkdir(parents=True)
        (src_dir / ".config" / "starter").mkdir(parents=True)
        (src_dir / ".git").mkdir()
        (src_dir / "bin" / "starter").write_bytes(ARM_ELF_STUB)
        (src_dir / "bin" / "starter").chmod(0o755)
        (src_dir / ".config" / "starter" / "prefs.ini").write_text("volume=80\n", encoding="utf-8")
        (src_dir / ".git" / "HEAD").write_text("ref: refs/heads/main\n", encoding="utf-8")
        (src_dir / ".DS_Store").write_bytes(b"junk")
        (src_dir / "._icon.png").write_bytes(b"appledouble")
        (src_dir / "icon.png").write_bytes(STARTER_PNG.read_bytes())
        (src_dir / "app.json").write_text(
            json.dumps({
                "schema": 1,
                "id": "starter",
                "name": "Native Starter",
                "exec": "bin/starter",
                "icon": "icon.png",
            }),
            encoding="utf-8",
        )

        # Force stdlib PNG decoder (no Pillow, no Go) to verify zero-dependency icon conversion.
        with patch.dict(sys.modules, {"PIL": None, "PIL.Image": None}), \
             patch.object(native_app_pkg.shutil, "which", return_value=None):
            res = homebrew.install_package(self.target, self.catalog, pkg, self.guard, artifact=src_dir)

        self.assertTrue(res["ok"])
        rcpt = res["receipt"]
        self.assertEqual(rcpt["install_dir"], "/APPS/alvidaa/apps/starter")
        self.assertEqual(rcpt["app_data_dir"], "/APPS/alvidaa/app-data/starter")
        self.assertTrue(rcpt["icon_staged"])
        self.assertTrue(self.target.exists("/APPS/alvidaa/apps/starter/icon.rgba"))
        icon_raw = self.target.read_bytes("/APPS/alvidaa/apps/starter/icon.rgba")
        self.assertTrue(native_app_pkg.is_valid_fra_icon(icon_raw))
        # Dotfile config preserved; VCS/OS junk excluded.
        self.assertEqual(
            self.target.read_text("/APPS/alvidaa/apps/starter/.config/starter/prefs.ini"),
            "volume=80\n",
        )
        self.assertFalse(self.target.exists("/APPS/alvidaa/apps/starter/.git"))
        self.assertFalse(self.target.exists("/APPS/alvidaa/apps/starter/.DS_Store"))
        self.assertFalse(self.target.exists("/APPS/alvidaa/apps/starter/._icon.png"))

        # Persist user save data inside app-data/starter.
        self.target.write_text("/APPS/alvidaa/app-data/starter/save.dat", "level=7\n")

        # Status reports intact; mutating executable or app.json is detected as drift.
        st = homebrew.check_status(self.target, self.catalog, self.guard)
        self.assertEqual(len(st["installed"]), 1)
        self.assertTrue(st["installed"][0]["intact"])

        self.target.write_text("/APPS/alvidaa/apps/starter/bin/starter", "tampered")
        st_drift = homebrew.check_status(self.target, self.catalog, self.guard)
        self.assertFalse(st_drift["installed"][0]["intact"])
        self.assertIn("executable sha256 mismatch", st_drift["installed"][0]["drift"])

        # 2) Package a .tar.gz with explicit leading './' members including './.config/gzdoom/gzdoom.ini'.
        tgz_path = self.root / "starter-v2.tar.gz"
        v2_elf = ARM_ELF_STUB + b"v2"
        with tarfile.open(tgz_path, "w:gz") as tf:
            for rel, data, mode in (
                ("./app.json", json.dumps({
                    "schema": 1, "id": "starter", "name": "Native Starter v2",
                    "exec": "bin/starter", "icon": "icon.png",
                }).encode("utf-8"), 0o644),
                ("./bin/starter", v2_elf, 0o755),
                ("./icon.png", STARTER_PNG.read_bytes(), 0o644),
                ("./.config/gzdoom/gzdoom.ini", b"[GlobalSettings]\nvid_fps=true\n", 0o644),
                ("./.DS_Store", b"skip-me", 0o644),
            ):
                ti = tarfile.TarInfo(rel)
                ti.size = len(data)
                ti.mode = mode
                tf.addfile(ti, io.BytesIO(data))
        tgz_sha = homebrew.sha256_file(tgz_path)

        # Missing/wrong sha256 refused for archive install.
        with self.assertRaises(ValueError):
            homebrew.install_package(self.target, self.catalog, pkg, self.guard, artifact=tgz_path)
        with self.assertRaises(homebrew.SafetyRefusal):
            homebrew.install_package(
                self.target, self.catalog, pkg, self.guard, artifact=tgz_path, expected_sha256="f" * 64,
            )

        res_v2 = homebrew.install_package(
            self.target, self.catalog, pkg, self.guard, artifact=tgz_path, expected_sha256=tgz_sha,
        )
        self.assertTrue(res_v2["ok"])
        self.assertEqual(res_v2["receipt"]["archive_sha256"], tgz_sha)
        # Leading './' was stripped cleanly without eating the leading dot of '.config/'.
        self.assertEqual(
            self.target.read_text("/APPS/alvidaa/apps/starter/.config/gzdoom/gzdoom.ini"),
            "[GlobalSettings]\nvid_fps=true\n",
        )
        self.assertFalse(self.target.exists("/APPS/alvidaa/apps/starter/config/gzdoom/gzdoom.ini"))
        # User save in app-data survived the upgrade!
        self.assertEqual(self.target.read_text("/APPS/alvidaa/app-data/starter/save.dat"), "level=7\n")

        # 3) Default uninstall preserves app-data; teardown script + app bundle + receipt are removed.
        un = homebrew.uninstall_package(self.target, self.catalog, "native-starter", self.guard)
        self.assertTrue(un["ok"])
        self.assertFalse(un["data_purged"])
        self.assertFalse(self.target.exists("/APPS/alvidaa/apps/starter"))
        self.assertFalse(self.target.exists(res_v2["receipt"]["teardown_script"]))
        self.assertTrue(self.target.exists("/APPS/alvidaa/app-data/starter/save.dat"))

        # 4) Remote release_url download + SHA-256 verification + --purge-data uninstall.
        tgz_bytes = tgz_path.read_bytes()

        class ReleaseHandler(BaseHTTPRequestHandler):
            def do_GET(self):
                self.send_response(200)
                self.send_header("Content-Length", str(len(tgz_bytes)))
                self.end_headers()
                self.wfile.write(tgz_bytes)

            def log_message(self, format, *args):
                pass

        srv = ThreadingHTTPServer(("127.0.0.1", 0), ReleaseHandler)
        th = threading.Thread(target=srv.serve_forever, daemon=True)
        th.start()
        try:
            remote_url = f"http://127.0.0.1:{srv.server_port}/starter-v2.tar.gz"
            bad_pkg = dict(pkg, release_url=remote_url, sha256="a" * 64)
            with self.assertRaises(homebrew.SafetyRefusal):
                homebrew.install_package(self.target, self.catalog, bad_pkg, self.guard)

            good_pkg = dict(pkg, release_url=remote_url, sha256=tgz_sha)
            res_remote = homebrew.install_package(self.target, self.catalog, good_pkg, self.guard)
            self.assertTrue(res_remote["ok"])
            self.assertEqual(res_remote["receipt"]["archive_sha256"], tgz_sha)
        finally:
            srv.shutdown()
            srv.server_close()

        un_purge = homebrew.uninstall_package(
            self.target, self.catalog, "native-starter", self.guard, purge_data=True,
        )
        self.assertTrue(un_purge["ok"])
        self.assertTrue(un_purge["data_purged"])
        self.assertFalse(self.target.exists("/APPS/alvidaa/app-data/starter"))

    def test_native_app_programs_stay_executable_without_host_mode_bits(self):
        # Windows hosts report no execute bit on extracted files: a program that `exec` starts must keep its own.
        src_dir = self.root / "wrapped"
        (src_dir / "bin").mkdir(parents=True)
        for rel, data in (
            ("bin/start.sh", b"#!/bin/sh\nexec bin/game\n"),
            ("bin/game", ARM_ELF_STUB),
            ("bin/helper.sh", b"#!/bin/sh\n"),
            ("data.bin", b"data"),
            ("app.json", json.dumps({"schema": 1, "id": "wrapped", "name": "Wrapped",
                                     "exec": "bin/start.sh"}).encode()),
        ):
            (src_dir / rel).write_bytes(data)
            (src_dir / rel).chmod(0o644)
        _summary, files = native_app_pkg.validate_native_app_dir(src_dir)
        self.assertEqual({f["rel"]: f["mode"] for f in files}, {
            "bin/start.sh": 0o755, "bin/game": 0o755, "bin/helper.sh": 0o755,
            "data.bin": 0o644, "app.json": 0o644,
        })

    def test_native_app_uninstall_refuses_a_directory_without_app_json(self):
        pkg = homebrew.find_package(self.catalog, "native-starter")
        src = self.root / "starter-src"
        (src / "bin").mkdir(parents=True)
        (src / "bin/starter").write_bytes(ARM_ELF_STUB)
        (src / "bin/starter").chmod(0o755)
        (src / "app.json").write_text(json.dumps({
            "schema": 1, "id": "starter", "name": "Starter", "exec": "bin/starter",
        }), encoding="utf-8")
        res = homebrew.install_package(self.target, self.catalog, pkg, self.guard, artifact=src)
        self.assertTrue(res["ok"])
        teardown = self.target.read_text(res["receipt"]["teardown_script"])
        self.assertIn("/app.json ]", teardown)
        self.assertIn("refusing to remove", teardown)

        self.target.remove_file("/APPS/alvidaa/apps/starter/app.json")
        with self.assertRaises(homebrew.SafetyRefusal):
            homebrew.uninstall_package(self.target, self.catalog, "native-starter", self.guard)
        self.assertTrue(self.target.exists("/APPS/alvidaa/apps/starter/bin/starter"))
        with self.assertRaises(homebrew.SafetyRefusal):
            self.target.remove_tree("/APPS/alvidaa/apps")

    def test_launcher_install_status_drift_and_clean_uninstall(self):
        pkg = homebrew.find_package(self.catalog, "minimal-exec")
        launcher_src = REPO_ROOT / "backends" / "directfb-launcher" / "launchers" / "minimal-exec"

        res = homebrew.install_package(
            self.target,
            self.catalog,
            pkg,
            self.guard,
            artifact=launcher_src,
            allow_any_arch=True,
        )
        self.assertTrue(res["ok"])
        self.assertEqual(res["installed"], "minimal-exec")
        self.assertEqual(res["receipt"]["kind"], "launcher")
        self.assertEqual(res["receipt"]["install_dir"], "/APPS/alvidaa/launchers/minimal-exec")

        st = homebrew.check_status(self.target, self.catalog, self.guard)
        entry = next(x for x in st["installed"] if x["id"] == "minimal-exec")
        self.assertTrue(entry["intact"])
        self.assertEqual(entry["drift"], [])

        # Tampering with the executable triggers SHA-256 drift.
        self.target.write_text(res["receipt"]["exec_path"], "#!/bin/sh\necho tampered\n", mode=0o755)
        st2 = homebrew.check_status(self.target, self.catalog, self.guard)
        entry2 = next(x for x in st2["installed"] if x["id"] == "minimal-exec")
        self.assertFalse(entry2["intact"])
        self.assertIn("executable sha256 mismatch", entry2["drift"])

        # Clean uninstall removes launcher directory and receipt.
        un = homebrew.uninstall_package(self.target, self.catalog, "minimal-exec", self.guard)
        self.assertTrue(un["ok"])
        self.assertFalse(self.target.exists(res["receipt"]["install_dir"]))

    def test_shared_dirs_script_unlocks_and_relocks_an_immutable_base(self):
        # Stub lsattr/chattr/mkdir: "immutable" is a marker file, and mkdir fails while it exists.
        work = self.root / "lock"
        stubs = work / "bin"
        stubs.mkdir(parents=True)
        lock = work / "locked"
        base = work / "alvidaa"
        base.mkdir()
        for name, body in (
            ("lsattr", 'if [ -f "$LOCK" ]; then echo "----i--------- $2"; else echo "-------------- $2"; fi'),
            ("chattr", 'case "$1" in +i) : > "$LOCK";; -i) rm -f "$LOCK";; esac'),
            ("mkdir", '[ -f "$LOCK" ] && exit 1; exec /bin/mkdir "$@"'),
        ):
            (stubs / name).write_text(f"#!/bin/sh\n{body}\n", encoding="utf-8")
            (stubs / name).chmod(0o755)
        env = {"PATH": f"{stubs}:/usr/bin:/bin", "LOCK": str(lock)}
        dirs = [str(base / "apps"), str(base / "app-data"), str(base / "homebrew")]

        def run(paths):
            return subprocess.run(["sh", "-c", homebrew.shared_dirs_script(str(base), paths)],
                                  env=env, capture_output=True, text=True)

        lock.write_text("")
        done = run(dirs)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertTrue(all(Path(d).is_dir() for d in dirs))
        self.assertTrue(lock.exists(), "the immutable flag must be put back")

        lock.unlink()
        self.assertEqual(run(dirs + [str(base / "extra")]).returncode, 0)
        self.assertTrue((base / "extra").is_dir())
        self.assertFalse(lock.exists(), "an unlocked base must stay unlocked")

        (base / "linked").symlink_to(base / "apps")
        refused = run([str(base / "linked")])
        self.assertNotEqual(refused.returncode, 0)
        self.assertFalse(lock.exists())

    def test_dry_run_install_does_not_write(self):
        rc = homebrew.main([
            "install",
            "alvidaa-status",
            "--url",
            "http://127.0.0.1:8765/status.html",
            "--local-root",
            str(self.root),
        ])
        self.assertEqual(rc, 0)
        self.assertEqual(homebrew.check_status(self.target, self.catalog, self.guard)["installed"], [])


class ServerHomebrewEndpointsTests(unittest.TestCase):
    def test_status_and_homebrew_http_endpoints(self):
        try:
            from server import vidaa_server
        except ImportError as exc:
            self.skipTest(f"server dependencies not installed: {exc}")

        with patch.object(vidaa_server, "HOST", ""), patch.object(vidaa_server, "probe_tcp", return_value=False):
            httpd = ThreadingHTTPServer(("127.0.0.1", 0), vidaa_server.Handler)
            thread = threading.Thread(target=httpd.serve_forever, daemon=True)
            thread.start()
            base = f"http://127.0.0.1:{httpd.server_port}"
            try:
                with urllib.request.urlopen(base + "/api/status", timeout=2) as resp:
                    self.assertEqual(resp.status, 200)
                    data = json.load(resp)
                    self.assertTrue(data["ok"])
                    self.assertGreaterEqual(data["homebrew"]["catalogCount"], 6)
                    self.assertIn("ssh", data)
                    self.assertIn("mqtt", data)

                with urllib.request.urlopen(base + "/api/homebrew/catalog", timeout=2) as resp:
                    self.assertEqual(resp.status, 200)
                    cat = json.load(resp)
                    self.assertTrue(cat["ok"])
                    self.assertGreaterEqual(len(cat["catalog"]["packages"]), 6)

                with urllib.request.urlopen(base + "/status.html", timeout=2) as resp:
                    self.assertEqual(resp.status, 200)
                    self.assertIn(b"alvidaa", resp.read())

                with urllib.request.urlopen(base + "/homebrew.html", timeout=2) as resp:
                    self.assertEqual(resp.status, 200)
                    self.assertIn(b"VIDAA Homebrew Channel", resp.read())
            finally:
                httpd.shutdown()
                httpd.server_close()


if __name__ == "__main__":
    unittest.main()
