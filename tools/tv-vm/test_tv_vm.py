#!/usr/bin/env python3
"""Offline unit and integration test suite for tools/tv-vm (Tiers 1, 2, and 3).

Runs completely offline with no live TV and no qemu-* binaries required.
All temporary rootfs fixtures, compiled shared objects, and test outputs live
strictly inside TemporaryDirectory() so the git tree stays clean.
"""

from __future__ import annotations

import json
import os
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
import urllib.error
import urllib.request
from pathlib import Path

TV_VM_DIR = Path(__file__).resolve().parent
REPO_ROOT = TV_VM_DIR.parents[1]
if str(TV_VM_DIR) not in sys.path:
    sys.path.insert(0, str(TV_VM_DIR))

import lane3_harness  # noqa: E402
import mock_tv_ipc  # noqa: E402
import synthetic_rootfs  # noqa: E402
import tv_profiles  # noqa: E402
from dfb_shim import viewer as dfb_viewer  # noqa: E402


def _http_json(url: str, *, method: str = "GET", data: dict | None = None) -> tuple[int, dict]:
    body = json.dumps(data).encode("utf-8") if data is not None else None
    headers = {"Content-Type": "application/json"} if body is not None else {}
    req = urllib.request.Request(url, data=body, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=5) as resp:
            return resp.status, json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as err:
        try:
            return err.code, json.loads(err.read().decode("utf-8"))
        finally:
            err.close()


def _http_text(url: str) -> tuple[int, str]:
    req = urllib.request.Request(url, method="GET")
    try:
        with urllib.request.urlopen(req, timeout=5) as resp:
            return resp.status, resp.read().decode("utf-8", errors="replace")
    except urllib.error.HTTPError as err:
        try:
            return err.code, err.read().decode("utf-8", errors="replace")
        finally:
            err.close()


class TestGitHygieneAndProfiles(unittest.TestCase):
    def test_gitignore_covers_tv_rootfs_and_tv_vm(self) -> None:
        gi = (REPO_ROOT / ".gitignore").read_text(encoding="utf-8")
        self.assertIn("firmware/tv-rootfs/", gi)
        self.assertIn("firmware/tv-vm/", gi)

    def test_all_four_profiles_valid_and_complete(self) -> None:
        expected = {"50A51HUV", "100U7SAU", "70A6K", "55M650ME"}
        self.assertTrue(expected.issubset(set(tv_profiles.list_profile_ids())))
        for pid in sorted(expected):
            prof = tv_profiles.load_profile(pid)
            self.assertEqual(tv_profiles.validate_profile(prof), [])
            self.assertEqual(prof["id"], pid)

        p50 = tv_profiles.load_profile("50A51HUV")
        self.assertEqual(p50["uiStack"]["procName"], "hisenseUI")
        self.assertEqual(p50["security"]["selinuxMode"], "permissive")
        self.assertEqual(p50["uiStack"]["restoreStrategy"], "in-place")
        self.assertEqual(p50["brand"], "his")

        p100 = tv_profiles.load_profile("100U7SAU")
        self.assertEqual(p100["soc"], "MTK9655")
        self.assertEqual(p100["uiStack"]["procName"], "SystemUI")
        self.assertEqual(p100["security"]["selinuxMode"], "enforcing")
        self.assertEqual(p100["uiStack"]["restoreStrategy"], "reboot")
        self.assertIn("/dev/mali0", p100["uiStack"]["extraGraphicsNodes"])

        p70 = tv_profiles.load_profile("70A6K")
        self.assertEqual(p70["region"], "BRA")
        self.assertEqual(p70["apm"]["initialAppStatus"]["appId"], "ginga")
        self.assertEqual(p70["apm"]["initialAppStatus"]["status"], "started")
        for missing_app in ("cmp", "nc", "id"):
            self.assertNotIn(missing_app, p70["busybox"]["applets"])

        p55 = tv_profiles.load_profile("55M650ME")
        self.assertEqual(p55["transport"]["type"], "su")
        self.assertEqual(p55["brand"], "tos")
        self.assertEqual(p55["appService"]["listMethod"], "getAppList")
        self.assertIn("getCurrentShowApps", p55["appService"]["unsupportedMethods"])

    def test_pull_rootfs_never_touch_enforcement_and_dry_run(self) -> None:
        script = TV_VM_DIR / "pull-rootfs.sh"
        for transport in ("ssh", "su"):
            res = subprocess.run(
                [
                    "bash",
                    str(script),
                    "--host",
                    "192.168.0.11",
                    "--model",
                    "50A51HUV",
                    "--transport",
                    transport,
                    "--dry-run",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res.returncode, 0, msg=res.stderr)
            self.assertIn(f"Transport: {transport}", res.stdout)

        # Must refuse never-touch / dangerous paths even in --dry-run
        for bad_path in (
            "/OAD/pkgs",
            "/dev/mmcblk0p20",
            "/var/tvservice/reset_working",
            "/APPS/pkgs/NewUpdatedIPK.txt",
            "/var/local/oem/logos",
        ):
            res = subprocess.run(
                [
                    "bash",
                    str(script),
                    "--host",
                    "192.168.0.11",
                    "--model",
                    "50A51HUV",
                    "--extra-path",
                    bad_path,
                    "--dry-run",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertNotEqual(res.returncode, 0, msg=f"expected refusal for {bad_path}")
            self.assertIn("REFUSED", res.stderr)


class TestTier1SyntheticRootfsAndRunner(unittest.TestCase):
    def test_generate_all_profiles_and_run_doctor_smoke(self) -> None:
        run_rootfs = TV_VM_DIR / "run-rootfs.sh"
        with tempfile.TemporaryDirectory(prefix="tv-vm-t1-") as tmp:
            tmp_path = Path(tmp)
            for pid in ("50A51HUV", "100U7SAU", "70A6K", "55M650ME"):
                out = tmp_path / f"rootfs-{pid}"
                manifest = synthetic_rootfs.generate_synthetic_rootfs(pid, out, force=True)
                self.assertEqual(manifest["model"], pid)
                self.assertTrue((out / "manifest.json").is_file())
                self.assertTrue((out / "etc/rc.d/rc.local").is_file())

                # Run run-rootfs.sh smoke --json
                res = subprocess.run(
                    ["bash", str(run_rootfs), "smoke", str(out), "--json"],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                self.assertEqual(res.returncode, 0, msg=f"{pid} smoke failed: {res.stdout}\n{res.stderr}")
                report = json.loads(res.stdout)
                self.assertTrue(report["ok"])
                checks = {c["name"]: c for c in report["checks"]}
                self.assertTrue(checks["glibcxx_ceiling"]["ok"])
                self.assertTrue(checks["install_standalone_staging"]["ok"])

                if pid == "70A6K":
                    missing = checks["busybox_parity"]["missingRecommended"]
                    self.assertIn("cmp", missing)
                    self.assertIn("nc", missing)
                    self.assertIn("id", missing)
                    # Mock busybox actually fails with exit 127 on missing applets
                    bb = out / "usr/local/bin/busybox"
                    cmp_run = subprocess.run([str(bb), "cmp", "/dev/null", "/dev/null"], capture_output=True, text=True)
                    self.assertEqual(cmp_run.returncode, 127)
                    self.assertIn("applet not found", cmp_run.stderr)

                if pid == "55M650ME":
                    self.assertEqual(checks["resolv_conf"]["mode"], "0o640")
                    self.assertIsNotNone(checks["resolv_conf"]["warning"])
                    self.assertTrue(
                        (out / "APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js/app.js").is_file()
                    )

            # Verify --dry-run command assembly for bwrap and docker backends
            r50 = tmp_path / "rootfs-50A51HUV"
            dry_bwrap = subprocess.run(
                ["bash", str(run_rootfs), str(r50), "--backend", "bwrap", "--dry-run", "--", "/bin/sh", "-c", "id"],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(dry_bwrap.returncode, 0, msg=dry_bwrap.stderr)
            self.assertIn("bwrap", dry_bwrap.stdout)
            self.assertIn("qemu-arm-static", dry_bwrap.stdout)

            dry_docker = subprocess.run(
                ["bash", str(run_rootfs), str(r50), "--backend", "docker", "--dry-run", "--", "/bin/sh"],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(dry_docker.returncode, 0, msg=dry_docker.stderr)
            self.assertIn("linux/arm/v7", dry_docker.stdout)


class TestTier2MockTvIpc(unittest.TestCase):
    def test_70a6k_ginga_refusal_and_whitelist_recovery(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tv-vm-ipc-") as tmp:
            trace_file = Path(tmp) / "trace.jsonl"
            server, state, _thr = mock_tv_ipc.start_mock_ipc_server("70A6K", record_path=trace_file)
            base = f"http://127.0.0.1:{server.server_address[1]}"
            try:
                st, snap = _http_json(f"{base}/apm/status")
                self.assertEqual(st, 200)
                self.assertEqual(snap["statusAppId"], "ginga")
                self.assertEqual(snap["appStatus"], "started")
                self.assertFalse(snap["idleStatus"])

                # Default launch must fail with PR #210 BRA Ginga refusal
                st, refusal = _http_json(f"{base}/apm/launch", method="POST", data={"appId": "netflix"})
                self.assertEqual(st, 409)
                self.assertFalse(refusal["ok"])
                self.assertEqual(refusal["stage"], "native-launch-refused")
                self.assertEqual(refusal["statusAppId"], "ginga")
                self.assertEqual(refusal["appStatus"], "started")
                self.assertFalse(refusal["idleStatus"])
                self.assertTrue(refusal["sourceFree"])

                # Launch succeeds when ginga:started is whitelisted
                st, ok_resp = _http_json(
                    f"{base}/apm/launch",
                    method="POST",
                    data={"appId": "netflix", "allowIdleStatuses": ["ginga:started"]},
                )
                self.assertEqual(st, 200)
                self.assertTrue(ok_resp["ok"])
                self.assertEqual(ok_resp["activeApp"], "netflix")

                # Return home & verify Model-RPC round-trip
                st, ret = _http_json(f"{base}/apm/return", method="POST", data={})
                self.assertEqual(st, 200)
                self.assertEqual(ret["previousApp"], "netflix")

                st, set_r = _http_json(
                    f"{base}/rpc/set",
                    method="POST",
                    data={"key": "kilby.sl2.i32.video.brightness", "value": 65},
                )
                self.assertEqual(st, 200)
                self.assertEqual(set_r["value"], 65)

                st, get_r = _http_json(f"{base}/rpc/get?key=kilby.sl2.i32.video.brightness")
                self.assertEqual(st, 200)
                self.assertEqual(get_r["value"], 65)

                # Stop ginga -> default launch now succeeds
                st, _ = _http_json(
                    f"{base}/apm/app-status",
                    method="POST",
                    data={"appId": "ginga", "status": "stopped"},
                )
                self.assertEqual(st, 200)
                st, ok2 = _http_json(f"{base}/apm/launch", method="POST", data={"appId": "youtube"})
                self.assertEqual(st, 200)
                self.assertTrue(ok2["ok"])

                # Verify recorded JSONL trace replays cleanly into a fresh state
                self.assertTrue(trace_file.is_file())
                replay_state = mock_tv_ipc.MockTvIpcState(tv_profiles.load_profile("70A6K"))
                replayed = replay_state.replay_trace(trace_file)
                self.assertGreaterEqual(len(replayed), 4)
                self.assertEqual(replay_state.rpc["kilby.sl2.i32.video.brightness"], 65)
            finally:
                server.shutdown()
                server.server_close()

    def test_55m650me_app_service_vocabulary_and_503_gate(self) -> None:
        server, _state, _thr = mock_tv_ipc.start_mock_ipc_server("55M650ME")
        base = f"http://127.0.0.1:{server.server_address[1]}"
        try:
            # 09.62 drops getCurrentShowApps, uses getAppList
            st, old_call = _http_json(
                f"{base}/app-service/call",
                method="POST",
                data={"method": "getCurrentShowApps"},
            )
            self.assertEqual(st, 404)
            self.assertFalse(old_call["ok"])

            st, new_call = _http_json(
                f"{base}/app-service/call",
                method="POST",
                data={"method": "getAppList", "params": {"sceneCode": "launcher"}},
            )
            self.assertEqual(st, 200)
            self.assertTrue(new_call["ok"])
            self.assertGreaterEqual(len(new_call["apps"]), 1)

            # Phoenix root returns 503 appconfig gate
            st, ph = _http_json(f"{base}/")
            self.assertEqual(st, 503)
            self.assertIn("appconfig", ph["msg"])

            # SSDP XML carries Toshiba manufacturer
            st, xml = _http_text(f"{base}/dd.xml")
            self.assertEqual(st, 200)
            self.assertIn("<manufacturer>Toshiba</manufacturer>", xml)
            self.assertIn("<modelName>55M650ME</modelName>", xml)
        finally:
            server.shutdown()
            server.server_close()


class TestTier2Lane3Harness(unittest.TestCase):
    def test_open_0901_vs_gated_0962_profiles(self) -> None:
        # Open 09.01 profile (50A51HUV)
        s_open, _st1, _t1 = lane3_harness.start_lane3_harness("50A51HUV")
        base_open = f"http://127.0.0.1:{s_open.server_address[1]}"
        try:
            st, html = _http_text(f"{base_open}/fingerprint-full.html")
            self.assertEqual(st, 200)
            self.assertIn('/__tv_vm__/bridge-shim.js', html)

            st, shim_js = _http_text(f"{base_open}/__tv_vm__/bridge-shim.js")
            self.assertEqual(st, 200)
            self.assertIn("09.01O.P0813", shim_js)
            self.assertIn("Hisense_GetFirmWareVersion", shim_js)

            st, ph = _http_json(f"{base_open}/__tv_vm__/phoenix/")
            self.assertEqual(st, 200)
            self.assertTrue(ph["ret"])

            st, wr = _http_json(
                f"{base_open}/__tv_vm__/bridge/hiutils",
                method="POST",
                data={"action": "fileWrite", "params": {"path": "websdk/test.txt", "writedata": "hello"}},
            )
            self.assertEqual(st, 200)
            self.assertTrue(wr["ret"])

            st, rd = _http_json(
                f"{base_open}/__tv_vm__/bridge/hiutils",
                method="POST",
                data={"action": "fileRead", "params": {"path": "websdk/test.txt"}},
            )
            self.assertEqual(st, 200)
            self.assertEqual(rd["data"], "hello")

            # Recon POST capture
            st, rec = _http_json(
                f"{base_open}/api/recon",
                method="POST",
                data={"tag": "unit-test", "report": {"fw": "09.01O.P0813"}},
            )
            self.assertEqual(st, 200)
            self.assertEqual(rec["stored"], 1)
            st, rec_list = _http_json(f"{base_open}/__tv_vm__/recon")
            self.assertEqual(st, 200)
            self.assertEqual(rec_list["count"], 1)
        finally:
            s_open.shutdown()
            s_open.server_close()

        # Gated 09.62 profile (55M650ME)
        s_gated, _st2, _t2 = lane3_harness.start_lane3_harness("55M650ME")
        base_gated = f"http://127.0.0.1:{s_gated.server_address[1]}"
        try:
            st, ph = _http_json(f"{base_gated}/__tv_vm__/phoenix/")
            self.assertEqual(st, 503)
            self.assertFalse(ph["ret"])
            self.assertIn("appconfig", ph["msg"])

            st, wr = _http_json(
                f"{base_gated}/__tv_vm__/bridge/hiutils",
                method="POST",
                data={"action": "fileWrite", "params": {"path": "websdk/Appinfo.json", "writedata": "{}"}},
            )
            self.assertEqual(st, 503)
            self.assertFalse(wr["ret"])
            self.assertIn("client request permission check error", wr["msg"])
        finally:
            s_gated.shutdown()
            s_gated.server_close()


class TestTier2DirectFbShim(unittest.TestCase):
    def test_host_compile_render_bmp_key_injection_and_viewer(self) -> None:
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not cc:
            self.skipTest("no host C compiler available")

        with tempfile.TemporaryDirectory(prefix="tv-vm-dfb-") as tmp:
            tmp_path = Path(tmp)
            build_dir = tmp_path / "shim-out"
            build_script = TV_VM_DIR / "dfb_shim" / "build-shim.sh"
            res = subprocess.run(
                ["bash", str(build_script), "--target", "host", "--out", str(build_dir)],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res.returncode, 0, msg=f"build-shim failed: {res.stdout}\n{res.stderr}")
            so_path = build_dir / "libdirectfb-1.4.so.0"
            self.assertTrue(so_path.is_file())

            # Compile a minimal C smoke driver using the clean-room directfb.h ABI
            smoke_c = tmp_path / "smoke.c"
            smoke_bin = tmp_path / "smoke"
            abi_inc = REPO_ROOT / "backends" / "directfb-launcher" / "dfb_abi" / "include"
            smoke_c.write_text(
                """
#include "directfb.h"
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

typedef DFBResult (*InitFn)(int *, char ***);
typedef DFBResult (*SetOptFn)(const char *, const char *);
typedef DFBResult (*CreateFn)(IDirectFB **);

int main(int argc, char **argv) {
    void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "dlopen: %s\\n", dlerror()); return 2; }
    InitFn init = (InitFn)dlsym(h, "DirectFBInit");
    SetOptFn setopt = (SetOptFn)dlsym(h, "DirectFBSetOption");
    CreateFn create = (CreateFn)dlsym(h, "DirectFBCreate");
    if (!init || !setopt || !create) return 3;
    if (init(&argc, &argv) != DFB_OK) return 4;
    if (setopt("force-slave", NULL) != DFB_OK) return 5;
    IDirectFB *dfb = NULL;
    IDirectFBDisplayLayer *layer = NULL;
    IDirectFBWindow *win = NULL;
    IDirectFBSurface *surf = NULL;
    IDirectFBEventBuffer *eb = NULL;
    if (create(&dfb) != DFB_OK || !dfb) return 6;
    if (dfb->GetDisplayLayer(dfb, 1, &layer) != DFB_OK || !layer) return 7;
    DFBWindowDescription desc;
    memset(&desc, 0, sizeof(desc));
    desc.flags = DWDESC_WIDTH | DWDESC_HEIGHT | DWDESC_PIXELFORMAT | DWDESC_OPTIONS;
    desc.width = 1920; desc.height = 1080; desc.pixelformat = DSPF_ARGB; desc.options = DWOP_GHOST;
    if (layer->CreateWindow(layer, &desc, &win) != DFB_OK || !win) return 8;
    u8 op = 99;
    if (win->GetOpacity(win, &op) != DFB_OK || op != 0) return 9;
    if (win->GetSurface(win, &surf) != DFB_OK || !surf) return 10;
    if (win->CreateEventBuffer(win, &eb) != DFB_OK || !eb) return 11;
    /* Clear dark navy (12, 17, 26), draw red box at (100, 100, 200, 120) */
    if (surf->Clear(surf, 12, 17, 26, 255) != DFB_OK) return 12;
    if (surf->SetColor(surf, 220, 40, 60, 255) != DFB_OK) return 13;
    if (surf->FillRectangle(surf, 100, 100, 200, 120) != DFB_OK) return 14;
    if (surf->Flip(surf, NULL, DSFLIP_WAITFORSYNC) != DFB_OK) return 15;
    /* Read injected key event */
    DFBEvent ev;
    if (eb->GetEvent(eb, &ev) != DFB_OK) return 16;
    if (ev.clazz != DFEC_WINDOW || ev.window.type != DWET_KEYDOWN || ev.window.key_symbol != DIKS_CURSOR_RIGHT) return 17;
    if (eb->GetEvent(eb, &ev) != DFB_OK) return 18;
    if (ev.clazz != DFEC_WINDOW || ev.window.type != DWET_KEYUP || ev.window.key_symbol != DIKS_CURSOR_RIGHT) return 19;
    eb->Release(eb);
    surf->Release(surf);
    win->Destroy(win);
    win->Release(win);
    layer->Release(layer);
    dfb->Release(dfb);
    dlclose(h);
    return 0;
}
""",
                encoding="utf-8",
            )
            comp = subprocess.run(
                [cc, "-std=c11", f"-I{abi_inc}", str(smoke_c), "-ldl", "-o", str(smoke_bin)],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(comp.returncode, 0, msg=comp.stderr)

            bmp_path = tmp_path / "frame.bmp"
            key_file = tmp_path / "keys.txt"
            viewer_srv, _vst, _vthr = dfb_viewer.start_viewer(bmp_path, key_file)
            viewer_base = f"http://127.0.0.1:{viewer_srv.server_address[1]}"
            try:
                # Inject a key tap via the viewer HTTP API before launching smoke
                st, kres = _http_json(
                    f"{viewer_base}/key",
                    method="POST",
                    data={"key": "right", "action": "tap"},
                )
                self.assertEqual(st, 200)
                self.assertTrue(kres["ok"])

                env = os.environ.copy()
                env["DFB_SHIM_BMP"] = str(bmp_path)
                env["DFB_SHIM_KEY_FILE"] = str(key_file)
                run = subprocess.run([str(smoke_bin), str(so_path)], env=env, capture_output=True, text=True)
                self.assertEqual(run.returncode, 0, msg=f"smoke failed rc={run.returncode}: {run.stderr}")

                self.assertTrue(bmp_path.is_file())
                blob = bmp_path.read_bytes()
                self.assertEqual(blob[:2], b"BM")
                width, height = struct.unpack_from("<ii", blob, 18)
                self.assertEqual((width, height), (1920, 1080))
                self.assertEqual(len(blob), 54 + 1920 * 1080 * 3)

                # BMP rows are bottom-up, BGR order
                def pixel_rgb(x: int, y: int) -> tuple[int, int, int]:
                    row = 1079 - y
                    off = 54 + (row * 1920 + x) * 3
                    b, g, r = blob[off], blob[off + 1], blob[off + 2]
                    return (r, g, b)

                self.assertEqual(pixel_rgb(10, 10), (12, 17, 26))
                self.assertEqual(pixel_rgb(150, 150), (220, 40, 60))

                # Viewer serves the captured BMP and reports status
                st, status_json = _http_json(f"{viewer_base}/status")
                self.assertEqual(st, 200)
                self.assertTrue(status_json["bmpExists"])
                self.assertEqual(status_json["injectedCount"], 1)
                with urllib.request.urlopen(f"{viewer_base}/frame.bmp", timeout=5) as resp:
                    self.assertEqual(resp.status, 200)
                    fetched = resp.read()
                    self.assertEqual(fetched[:2], b"BM")
                    self.assertEqual(len(fetched), len(blob))
            finally:
                viewer_srv.shutdown()
                viewer_srv.server_close()


class TestTier3QemuVirtScripts(unittest.TestCase):
    def test_build_run_and_snapshot_dry_run(self) -> None:
        build_sh = TV_VM_DIR / "build-virt-vm.sh"
        run_sh = TV_VM_DIR / "run-virt-vm.sh"
        snap_sh = TV_VM_DIR / "snapshot.sh"

        with tempfile.TemporaryDirectory(prefix="tv-vm-t3-") as tmp:
            tmp_path = Path(tmp)
            rootfs = tmp_path / "rootfs-50A51HUV"
            synthetic_rootfs.generate_synthetic_rootfs("50A51HUV", rootfs, force=True)

            # 1. build-virt-vm.sh --dry-run for 4.19 and 5.4 kernel classes
            for kclass, selinux in (("4.19", "permissive"), ("5.4", "enforcing")):
                vm_dir = tmp_path / f"vm-{kclass}"
                res = subprocess.run(
                    [
                        "bash",
                        str(build_sh),
                        "--name",
                        f"test-{kclass}",
                        "--rootfs",
                        str(rootfs),
                        "--out",
                        str(vm_dir),
                        "--kernel-class",
                        kclass,
                        "--selinux",
                        selinux,
                        "--dry-run",
                    ],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                self.assertEqual(res.returncode, 0, msg=res.stderr)
                self.assertIn(f"Linux {kclass}", res.stdout)
                self.assertIn("noexec,nodev,nosuid", res.stdout)
                self.assertIn("CONFIG_FUSE_FS=y", res.stdout)
                self.assertIn("CONFIG_IP_NF_IPTABLES=y", res.stdout)

            # 2. Full build-virt-vm.sh workspace generation (writes vm-config.json, initramfs/init, kernel.config)
            #    and run-virt-vm.sh --print-cmd loading that generated vm-config.json
            vm_dir = tmp_path / "vm-run"
            res_build_real = subprocess.run(
                [
                    "bash",
                    str(build_sh),
                    "--name",
                    "vm-run",
                    "--rootfs",
                    str(rootfs),
                    "--out",
                    str(vm_dir),
                    "--kernel-class",
                    "4.19",
                    "--selinux",
                    "enforcing",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res_build_real.returncode, 0, msg=res_build_real.stderr)
            self.assertTrue((vm_dir / "vm-config.json").is_file())
            self.assertTrue((vm_dir / "initramfs/init").is_file())
            self.assertTrue((vm_dir / "kernel.config").is_file())
            init_text = (vm_dir / "initramfs/init").read_text(encoding="utf-8")
            self.assertIn("noexec,nodev,nosuid", init_text)
            self.assertIn("fusectl", init_text)
            self.assertIn("iptables", init_text)

            res_run = subprocess.run(
                [
                    "bash",
                    str(run_sh),
                    "--vm-dir",
                    str(vm_dir),
                    "--loadvm",
                    "clean-base",
                    "--print-cmd",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res_run.returncode, 0, msg=res_run.stderr)
            out = res_run.stdout
            self.assertIn("qemu-system-arm", out)
            self.assertIn("-M virt,highmem=off", out)
            self.assertIn("tv_var_local_opts=noexec,nodev,nosuid", out)
            self.assertIn("selinux=1", out)
            self.assertIn("enforcing=1", out)
            self.assertIn("hostfwd=tcp:127.0.0.1:2222-:2222", out)
            self.assertIn("hostfwd=tcp:127.0.0.1:8008-:8008", out)
            self.assertIn("hostfwd=tcp:127.0.0.1:2323-:2323", out)
            self.assertIn("hostfwd=tcp:127.0.0.1:2324-:2324", out)
            self.assertIn("-loadvm clean-base", out)

            # 3. snapshot.sh --dry-run across save/load/list/delete
            for action, extra in (
                ("save", ["clean-base"]),
                ("load", ["clean-base"]),
                ("list", []),
                ("delete", ["clean-base"]),
            ):
                res_snap = subprocess.run(
                    ["bash", str(snap_sh), action, str(vm_dir), *extra, "--dry-run"],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                self.assertEqual(res_snap.returncode, 0, msg=res_snap.stderr)
                self.assertIn("qemu-img snapshot", res_snap.stdout)


if __name__ == "__main__":
    unittest.main()
