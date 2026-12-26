#!/usr/bin/env python3
"""Offline tests for native C++11 Lane 4 executable launcher variants.

Covers:
1. Host compilation of tvos-exec, deskbox-exec, and fmtv-exec via
   launchers/build-launchers.py into a temporary output directory.
2. Staged launcher.json manifest & SHA-256 verification via
   tools/homebrew/native_app_pkg.py and Homebrew catalog lifecycle checks.
3. Live fmtv-pipe JSON round-trips for each launcher's distinct navigation model:
   - tvos-exec: hero inputs shelf, direct scrollable all-apps grid on Home,
     app launch, quick Switch Launcher & Stock Settings actions, clean shutdown.
   - deskbox-exec: 1768px console stage, 11-app horizontal favorites row scroll,
     4-card bottom input dock, toggleable All Apps library overlay, clean shutdown.
   - fmtv-exec: calm clock/date hero, curated horizontal shelf, live Dark -> Light
     -> OLED-Black palette toggle emitting settings.set + visible color changes,
     Stock Settings & launcher.select, clean shutdown.
4. Direct C++ host integration feeding all 3 launchers' live frames through
   fmtv_pipe_host.hpp (compile_scene_json_to_fmtv2) and supervisor/launchers.hpp
   (load_launcher_manifest) to verify valid FMTV2 binary compilation.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
LAUNCHERS_DIR = HERE / "launchers"
BUILD_SCRIPT = LAUNCHERS_DIR / "build-launchers.py"

if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools.homebrew import homebrew, native_app_pkg  # noqa: E402

VARIANT_IDS = ("tvos-exec", "deskbox-exec", "fmtv-exec")


def sample_init_payload(launcher_id: str, settings: dict | None = None) -> dict:
    apps = [
        {"id": f"app_{i:02d}", "name": f"App {i:02d}", "favorite": i <= 11}
        for i in range(1, 15)
    ]
    apps[0]["name"] = "Netflix"
    apps[1]["name"] = "YouTube"
    apps[2]["name"] = "Plex"
    apps[13]["id"] = "native_doom"
    apps[13]["name"] = "Doom Native"

    inputs = [
        {"id": "hdmi1", "name": "Apple TV", "portTag": "HDMI 1", "connected": True},
        {"id": "hdmi2", "name": "PlayStation 5", "portTag": "HDMI 2", "connected": True},
        {"id": "hdmi3", "name": "Nintendo Switch", "portTag": "HDMI 3", "connected": False},
        {"id": "hdmi4", "name": "Media PC", "portTag": "HDMI 4", "connected": False},
        {"id": "tv", "name": "Live TV", "portTag": "Antenna", "connected": False},
    ]
    launchers = [
        {"id": "default", "name": "Alvidaa (Built-in)", "renderer": "directfb", "builtin": True, "active": False},
        {"id": "tvos-exec", "name": "tvOS Home (Native)", "renderer": "fmtv-pipe", "builtin": False, "active": launcher_id == "tvos-exec"},
        {"id": "deskbox-exec", "name": "Deskbox Console (Native)", "renderer": "fmtv-pipe", "builtin": False, "active": launcher_id == "deskbox-exec"},
        {"id": "fmtv-exec", "name": "Free My TV (Native)", "renderer": "fmtv-pipe", "builtin": False, "active": launcher_id == "fmtv-exec"},
    ]
    merged_settings = {
        "clock_override": "21:45",
        "date_override": "Saturday, December 26",
    }
    if settings:
        merged_settings.update(settings)
    return {
        "type": "init",
        "protocolVersion": 1,
        "width": 1920,
        "height": 1080,
        "launcherId": launcher_id,
        "catalog": {"apps": apps, "inputs": inputs},
        "inputs": inputs,
        "launchers": launchers,
        "settings": merged_settings,
    }


def run_pipe_session(binary: Path, messages: list[dict]) -> tuple[int, list[dict], str]:
    stdin_payload = "".join(json.dumps(m, separators=(",", ":")) + "\n" for m in messages)
    proc = subprocess.run(
        [str(binary)],
        input=stdin_payload,
        text=True,
        capture_output=True,
        timeout=10,
        check=False,
    )
    out_msgs: list[dict] = []
    for line in proc.stdout.splitlines():
        line = line.strip()
        if not line:
            continue
        out_msgs.append(json.loads(line))
    return proc.returncode, out_msgs, proc.stderr


def frame_texts(frame: dict) -> list[str]:
    return [c.get("text", "") for c in frame.get("commands", []) if c.get("op") == "text"]


# C++ host harness that validates staged manifests via supervisor/launchers.hpp
# and drives each native launcher live through FmtvPipeHost -> FMTV2 binary compilation.
CPP_HOST_HARNESS = r'''
#include "fmtv_pipe_host.hpp"
#include "supervisor/launchers.hpp"

#include <cassert>
#include <cstring>
#include <iostream>
#include <poll.h>
#include <string>
#include <unistd.h>
#include <vector>

using namespace alvidaa::fmtv_pipe;
using namespace alvidaa::supervisor;

static picojson::object make_init_catalog() {
    picojson::array apps;
    for (int i = 1; i <= 14; ++i) {
        picojson::object a;
        a["id"] = picojson::value("app_" + std::to_string(i));
        a["name"] = picojson::value("App " + std::to_string(i));
        a["favorite"] = picojson::value(i <= 11);
        apps.push_back(picojson::value(a));
    }
    picojson::array inputs;
    for (int i = 1; i <= 4; ++i) {
        picojson::object in;
        in["id"] = picojson::value("hdmi" + std::to_string(i));
        in["name"] = picojson::value("HDMI " + std::to_string(i));
        in["portTag"] = picojson::value("HDMI " + std::to_string(i));
        in["connected"] = picojson::value(i == 1);
        inputs.push_back(picojson::value(in));
    }
    picojson::object cat;
    cat["apps"] = picojson::value(apps);
    cat["inputs"] = picojson::value(inputs);
    return cat;
}

static void verify_one(const std::string& lroot, const std::string& id,
                       const std::vector<std::string>& keys,
                       const std::string& expect_action) {
    LauncherManifest m;
    std::string err;
    if (!load_launcher_manifest(lroot, id, getuid(), false, m, err, true)) {
        std::cerr << "manifest failed for " << id << ": " << err << "\n";
        assert(false);
    }
    assert(m.valid && m.renderer == kRendererFmtvPipe && m.min_protocol == 1);
    assert(m.sha256.size() == 64);

    FmtvPipeHost host;
    int frames = 0;
    std::vector<std::string> actions;
    PipeCallbacks cb;
    cb.on_frame = [&](const std::vector<unsigned char>& fmtv2, uint32_t rev, uint32_t count) {
        assert(fmtv2.size() > 16);
        assert(std::memcmp(fmtv2.data(), "FMTV2", 5) == 0);
        assert(rev >= 1 && count >= 5);
        ++frames;
    };
    cb.on_action = [&](const std::string& method, const picojson::object&) {
        actions.push_back(method);
    };
    cb.on_error = [&](const std::string& e) {
        std::cerr << "fmtv-pipe host error for " << id << ": " << e << "\n";
        assert(false);
    };
    host.set_callbacks(cb);

    std::vector<std::string> env_strs;
    env_strs.push_back("PATH=/usr/bin:/bin");
    assert(host.start(m.exec_abs, m.args, env_strs, err));

    picojson::object cat = make_init_catalog();
    picojson::array inputs = cat["inputs"].get<picojson::array>();
    picojson::array launchers;
    {
        picojson::object d; d["id"] = picojson::value(std::string("default")); d["name"] = picojson::value(std::string("Default"));
        launchers.push_back(picojson::value(d));
    }
    picojson::object settings;
    settings["clock_override"] = picojson::value(std::string("12:34"));
    settings["date_override"] = picojson::value(std::string("Test Day"));
    assert(host.send_init(id, cat, inputs, launchers, settings));

    auto drain_frames = [&](int target_frames, bool wait_action) {
        for (int i = 0; i < 80; ++i) {
            bool act_ok = !wait_action ||
                std::find(actions.begin(), actions.end(), expect_action) != actions.end();
            if (frames >= target_frames && act_ok) return;
            struct pollfd p = {host.stdout_fd(), POLLIN, 0};
            if (poll(&p, 1, 25) > 0) host.handle_stdout_readable();
        }
    };

    drain_frames(1, false);
    assert(frames >= 1);

    for (size_t k = 0; k < keys.size(); ++k) {
        int before = frames;
        assert(host.send_key(keys[k], "tap"));
        drain_frames(before + 1, k + 1 == keys.size());
    }

    assert(std::find(actions.begin(), actions.end(), expect_action) != actions.end());
    host.stop();
}

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string lroot = argv[1];

    // tvos-exec: down to direct all-apps grid, down to row 2, select -> app.launch
    verify_one(lroot, "tvos-exec", {"down", "down", "select"}, "app.launch");
    // deskbox-exec: up to Top Bar All Apps, select to open overlay, select -> app.launch
    verify_one(lroot, "deskbox-exec", {"up", "select", "select"}, "app.launch");
    // fmtv-exec: down to utility bar, select -> settings.set (palette toggle)
    verify_one(lroot, "fmtv-exec", {"down", "select"}, "settings.set");

    std::cout << "FMTV2_VARIANTS_OK\n";
    return 0;
}
'''


class NativeLauncherVariantsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._tmp = tempfile.TemporaryDirectory(prefix="alvidaa-launcher-variants-")
        cls.tmp_root = Path(cls._tmp.name)
        cls.stage_dir = cls.tmp_root / "launchers"

        res = subprocess.run(
            [
                sys.executable,
                str(BUILD_SCRIPT),
                "--target",
                "host",
                "--out",
                str(cls.stage_dir),
                "--json",
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        if res.returncode != 0:
            raise AssertionError(
                f"build-launchers.py failed ({res.returncode}):\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}"
            )
        cls.build_summary = json.loads(res.stdout)

    @classmethod
    def tearDownClass(cls) -> None:
        cls._tmp.cleanup()

    def test_build_script_packages_all_three_variants_and_refuses_source_tree(self) -> None:
        built_ids = [item["id"] for item in self.build_summary["launchers"]]
        self.assertEqual(built_ids, list(VARIANT_IDS))

        for item in self.build_summary["launchers"]:
            pkg_dir = Path(item["packageDir"])
            self.assertTrue((pkg_dir / "launcher.json").is_file())
            self.assertTrue((pkg_dir / "bin" / item["id"]).is_file())
            self.assertEqual(item["renderer"], "fmtv-pipe")
            self.assertEqual(item["minProtocol"], 1)
            self.assertEqual(len(item["sha256"]), 64)

            summary, files = native_app_pkg.validate_launcher_dir(pkg_dir, allow_any_arch=True)
            self.assertEqual(summary["id"], item["id"])
            self.assertEqual(summary["execSha256"], item["sha256"])
            self.assertEqual(summary["renderer"], "fmtv-pipe")
            self.assertGreaterEqual(len(files), 2)

        # Refuse writing compiled binaries into tracked source directory.
        refuse = subprocess.run(
            [sys.executable, str(BUILD_SCRIPT), "--target", "host", "--out", str(LAUNCHERS_DIR)],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertNotEqual(refuse.returncode, 0)
        self.assertIn("Refusing", refuse.stderr + refuse.stdout)

    def test_homebrew_catalog_registration_and_lifecycle(self) -> None:
        guard = homebrew.NeverTouchGuard()
        catalog = homebrew.load_catalog()
        self.assertEqual(homebrew.validate_catalog(catalog, guard), [])

        local_root = self.tmp_root / "tv-root"
        target = homebrew.LocalTarget(local_root, guard)

        for lid in VARIANT_IDS:
            pkg = homebrew.find_package(catalog, lid)
            self.assertEqual(pkg["kind"], "launcher")
            self.assertEqual(pkg["category"], "launcher")
            self.assertEqual(pkg["renderer"], "fmtv-pipe")
            self.assertEqual(pkg["minProtocol"], 1)

            res = homebrew.install_package(
                target,
                catalog,
                pkg,
                guard,
                artifact=self.stage_dir / lid,
                allow_any_arch=True,
            )
            self.assertTrue(res["ok"])
            self.assertEqual(res["receipt"]["install_dir"], f"/APPS/alvidaa/launchers/{lid}")

        st = homebrew.check_status(target, catalog, guard)
        installed_ids = {item["id"] for item in st["installed"]}
        self.assertEqual(installed_ids, set(VARIANT_IDS))
        self.assertTrue(all(item["intact"] for item in st["installed"]))

        for lid in VARIANT_IDS:
            un = homebrew.uninstall_package(target, catalog, lid, guard)
            self.assertTrue(un["ok"])
        self.assertEqual(homebrew.check_status(target, catalog, guard)["installed"], [])

    def test_tvos_exec_hero_inputs_and_direct_scrollable_grid(self) -> None:
        binary = self.stage_dir / "tvos-exec" / "bin" / "tvos-exec"
        rc, msgs, stderr = run_pipe_session(
            binary,
            [
                sample_init_payload("tvos-exec"),
                # Select focused input on Hero Inputs shelf -> input.switch("hdmi1")
                {"type": "key", "key": "select", "action": "tap"},
                # Move down onto direct All-Apps grid (row 1), scroll down twice to row 3 (app_11)
                {"type": "key", "key": "down", "action": "tap"},
                {"type": "key", "key": "down", "action": "tap"},
                {"type": "key", "key": "down", "action": "tap"},
                {"type": "key", "key": "right", "action": "tap"},
                # Launch app at row 3 col 2 (index 11 -> app_12)
                {"type": "key", "key": "select", "action": "tap"},
                # Up 3 times returns from row 3 -> row 2 -> row 1 -> Inputs shelf -> Quick Actions bar
                {"type": "key", "key": "up", "action": "tap"},
                {"type": "key", "key": "up", "action": "tap"},
                {"type": "key", "key": "up", "action": "tap"},
                {"type": "key", "key": "up", "action": "tap"},
                # Action 0 = Switch Launcher, Action 1 = Settings
                {"type": "key", "key": "select", "action": "tap"},
                {"type": "key", "key": "right", "action": "tap"},
                {"type": "key", "key": "select", "action": "tap"},
                {"type": "event", "event": "input.changed", "params": {"inputId": "hdmi2"}},
                {"type": "shutdown"},
            ],
        )
        self.assertEqual(rc, 0, stderr)
        frames = [m for m in msgs if m.get("type") == "frame"]
        actions = [m for m in msgs if m.get("type") == "action"]
        self.assertGreaterEqual(len(frames), 10)
        self.assertTrue(all(len(f.get("commands", [])) > 10 for f in frames))

        # Verify direct grid row scrolling happened on Home (ROW 3/3 visible in frame text).
        all_texts = " ".join(" ".join(frame_texts(f)) for f in frames)
        self.assertIn("INPUTS SHELF", all_texts)
        self.assertIn("ALL APPS", all_texts)
        self.assertIn("ROW 3/3", all_texts)

        self.assertEqual(
            [(a["method"], a["params"]) for a in actions],
            [
                ("input.switch", {"inputId": "hdmi1"}),
                ("app.launch", {"appId": "app_12"}),
                ("launcher.select", {"id": "deskbox-exec"}),
                ("settings.open_stock", {}),
            ],
        )

    def test_deskbox_exec_stage_favorites_dock_and_library_overlay(self) -> None:
        binary = self.stage_dir / "deskbox-exec" / "bin" / "deskbox-exec"
        # Scroll horizontally across 11-app favorites row to slot 8 (index 7 -> app_08),
        # launch it, drop down to 4-card input dock, switch input, then open All Apps overlay
        # and launch app_14 (native_doom, beyond the 11 favorites!).
        key_seq = [sample_init_payload("deskbox-exec")]
        key_seq += [{"type": "key", "key": "right", "action": "tap"} for _ in range(7)]
        key_seq += [
            {"type": "key", "key": "select", "action": "tap"},  # app_08
            {"type": "key", "key": "down", "action": "tap"},    # 4-card input dock
            {"type": "key", "key": "right", "action": "tap"},   # hdmi2
            {"type": "key", "key": "select", "action": "tap"},  # input.switch(hdmi2)
            {"type": "key", "key": "up", "action": "tap"},      # back to favorites
            {"type": "key", "key": "up", "action": "tap"},      # Top Bar -> All Apps
            {"type": "key", "key": "select", "action": "tap"},  # open full-library overlay
            {"type": "key", "key": "down", "action": "tap"},    # row 2 (index 5)
            {"type": "key", "key": "down", "action": "tap"},    # row 3 (index 10)
            {"type": "key", "key": "right", "action": "tap"},   # index 11
            {"type": "key", "key": "right", "action": "tap"},   # index 12
            {"type": "key", "key": "right", "action": "tap"},   # index 13 -> native_doom
            {"type": "key", "key": "select", "action": "tap"},  # app.launch(native_doom)
            {"type": "key", "key": "back", "action": "tap"},    # close overlay cleanly
            {"type": "shutdown"},
        ]
        rc, msgs, stderr = run_pipe_session(binary, key_seq)
        self.assertEqual(rc, 0, stderr)
        frames = [m for m in msgs if m.get("type") == "frame"]
        actions = [m for m in msgs if m.get("type") == "action"]
        self.assertGreaterEqual(len(frames), 15)

        # Verify 1768px stage geometry is emitted in frame draw commands.
        first_cmds = frames[0]["commands"]
        self.assertTrue(
            any(c.get("x") == 76 and c.get("w") == 1768 for c in first_cmds),
            "Deskbox console stage must align to x=76, w=1768",
        )
        # Verify 11-slot favorites header and All Apps library overlay appear.
        all_texts = " ".join(" ".join(frame_texts(f)) for f in frames)
        self.assertIn("FAVORITES  (11/11 SLOTS)", all_texts)
        self.assertIn("ALL APPS LIBRARY  (14 APPS)", all_texts)
        # Final frame after BACK must return from overlay back to main stage (FAVORITES visible).
        self.assertIn("FAVORITES  (11/11 SLOTS)", " ".join(frame_texts(frames[-1])))

        self.assertEqual(
            [(a["method"], a["params"]) for a in actions],
            [
                ("app.launch", {"appId": "app_08"}),
                ("input.switch", {"inputId": "hdmi2"}),
                ("app.launch", {"appId": "native_doom"}),
            ],
        )

    def test_fmtv_exec_clock_hero_palette_toggle_and_shortcuts(self) -> None:
        binary = self.stage_dir / "fmtv-exec" / "bin" / "fmtv-exec"
        rc, msgs, stderr = run_pipe_session(
            binary,
            [
                sample_init_payload("fmtv-exec", settings={"fmtv_palette": "dark"}),
                # Down to utility bar (Palette toggle), cycle Dark -> Light -> OLED -> Dark
                {"type": "key", "key": "down", "action": "tap"},
                {"type": "key", "key": "select", "action": "tap"},  # -> light
                {"type": "key", "key": "select", "action": "tap"},  # -> oled
                {"type": "key", "key": "select", "action": "tap"},  # -> dark
                # Right -> Stock Settings, Right -> Switch Launcher
                {"type": "key", "key": "right", "action": "tap"},
                {"type": "key", "key": "select", "action": "tap"},
                {"type": "key", "key": "right", "action": "tap"},
                {"type": "key", "key": "select", "action": "tap"},
                {"type": "shutdown"},
            ],
        )
        self.assertEqual(rc, 0, stderr)
        frames = [m for m in msgs if m.get("type") == "frame"]
        actions = [m for m in msgs if m.get("type") == "action"]
        self.assertGreaterEqual(len(frames), 8)

        # Verify calm clock & date hero rendered on first frame.
        f0_texts = frame_texts(frames[0])
        self.assertIn("21:45", f0_texts)
        self.assertIn("Saturday, December 26", f0_texts)

        # Verify live palette switching visibly changes full-screen backdrop colors.
        bg_tops = [f["commands"][0]["top"] for f in frames if f["commands"][0]["op"] == "gradient"]
        self.assertIn("#ff0e1422", bg_tops)  # Dark
        self.assertIn("#fff5f7fb", bg_tops)  # Light
        self.assertIn("#ff000000", bg_tops)  # OLED Black

        self.assertEqual(
            [(a["method"], a["params"]) for a in actions],
            [
                ("settings.set", {"key": "fmtv_palette", "value": "light"}),
                ("settings.set", {"key": "fmtv_palette", "value": "oled"}),
                ("settings.set", {"key": "fmtv_palette", "value": "dark"}),
                ("settings.open_stock", {}),
                ("launcher.select", {"id": "default"}),
            ],
        )

    def test_suspend_and_eof_exit_cleanly(self) -> None:
        for lid in VARIANT_IDS:
            binary = self.stage_dir / lid / "bin" / lid
            # Clean exit on session.suspend(reason="launcher-swap").
            rc, msgs, stderr = run_pipe_session(
                binary,
                [
                    sample_init_payload(lid),
                    {"type": "event", "event": "session.suspend", "params": {"reason": "launcher-swap"}},
                ],
            )
            self.assertEqual(rc, 0, f"{lid} suspend stderr: {stderr}")
            self.assertTrue(any(m.get("type") == "frame" for m in msgs))

            # Clean exit on EOF without explicit shutdown.
            rc2, msgs2, stderr2 = run_pipe_session(binary, [sample_init_payload(lid)])
            self.assertEqual(rc2, 0, f"{lid} EOF stderr: {stderr2}")
            self.assertTrue(any(m.get("type") == "frame" for m in msgs2))

    def test_fmtv_pipe_host_compiles_all_variant_frames_to_fmtv2(self) -> None:
        cxx = os.environ.get("CXX") or shutil.which("g++") or shutil.which("c++")
        self.assertIsNotNone(cxx, "Host C++ compiler required")

        harness_src = self.tmp_root / "fmtv2_variants_harness.cpp"
        harness_bin = self.tmp_root / "fmtv2_variants_harness"
        harness_src.write_text(CPP_HOST_HARNESS, encoding="utf-8")

        subprocess.run(
            [
                str(cxx),
                "-std=c++11",
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{HERE}",
                str(harness_src),
                "-o",
                str(harness_bin),
            ],
            check=True,
        )
        run = subprocess.run(
            [str(harness_bin), str(self.stage_dir)],
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
        )
        self.assertEqual(run.returncode, 0, f"STDOUT:\n{run.stdout}\nSTDERR:\n{run.stderr}")
        self.assertIn("FMTV2_VARIANTS_OK", run.stdout)


if __name__ == "__main__":
    unittest.main()
