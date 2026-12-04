#!/usr/bin/env python3
"""Offline end-to-end lifecycle & fallback tests for the compiled C++ alvidaa-supervisor."""

from pathlib import Path
import json
import os
import signal
import struct
import subprocess
import tempfile
import time
import unittest

HERE = Path(__file__).resolve().parent

FAKE_STOCK_C = r'''
#include <signal.h>
#include <unistd.h>
static volatile sig_atomic_t stop = 0;
static void h(int s) { (void)s; stop = 1; }
int main(void) {
    signal(SIGTERM, h);
    signal(SIGINT, h);
    while (!stop) usleep(50000);
    return 0;
}
'''

# Mock UID-311 UI binary (compiled C so /proc/<pid>/exe matches exactly).
# Modes controlled by file `<state>/mock_mode`: "happy", "hang", "crash".
MOCK_UI_C = r'''
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static volatile sig_atomic_t stop = 0;
static void on_term(int s) { (void)s; stop = 1; }

static void write_str(int fd, const char* s) {
    size_t n = strlen(s), off = 0;
    while (off < n) {
        ssize_t w = write(fd, s + off, n - off);
        if (w <= 0) break;
        off += (size_t)w;
    }
}

int main(int argc, char** argv) {
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    if (argc != 2 || strcmp(argv[1], "--replacement-fmtv-session") != 0) return 90;

    // Verify exact FD layout 3,4,6,7,8,9,10.
    struct stat st;
    if (fstat(3, &st) != 0 || !S_ISFIFO(st.st_mode)) return 91;
    if (fstat(4, &st) != 0 || !S_ISFIFO(st.st_mode)) return 92;
    if (fstat(6, &st) != 0 || !S_ISFIFO(st.st_mode)) return 93;
    if (fstat(7, &st) != 0 || !S_ISREG(st.st_mode)) return 94;
    if (fstat(8, &st) != 0 || !S_ISFIFO(st.st_mode)) return 95;
    if (fstat(9, &st) != 0 || !S_ISDIR(st.st_mode)) return 96;
    if (fstat(10, &st) != 0 || !S_ISDIR(st.st_mode)) return 97;

    // Read 42_config.json from FD 7.
    char cfg[128] = {0};
    if (read(7, cfg, sizeof(cfg) - 1) <= 0) return 98;
    close(7);

    // Check catalog.json exists in FD 10 and read optional mock_mode file.
    int cat_fd = openat(10, "catalog.json", O_RDONLY);
    if (cat_fd < 0) return 99;
    close(cat_fd);

    char mode[32] = "happy";
    int mode_fd = openat(10, "mock_mode", O_RDONLY);
    if (mode_fd >= 0) {
        ssize_t n = read(mode_fd, mode, sizeof(mode) - 1);
        if (n > 0) {
            mode[n] = '\0';
            while (n > 0 && (mode[n - 1] == '\n' || mode[n - 1] == '\r')) mode[--n] = '\0';
        }
        close(mode_fd);
    }

    write_str(3, "{\"stage\":\"replacement-ready\"}\n");

    char grant[16] = {0};
    size_t got = 0;
    while (got < 13) {
        struct pollfd p = {4, POLLIN, 0};
        if (poll(&p, 1, 3000) <= 0) return 101;
        ssize_t n = read(4, grant + got, 13 - got);
        if (n <= 0) return 102;
        got += (size_t)n;
    }
    if (memcmp(grant, "OWN_LAUNCHER\n", 13) != 0) return 103;

    write_str(3, "{\"stage\":\"registration-returned\",\"result\":0}\n");

    if (strcmp(mode, "hang") == 0) {
        // Hang without emitting first-frame until killed by supervisor timeout.
        while (!stop) usleep(50000);
        return 0;
    }

    write_str(3, "{\"stage\":\"first-frame\"}\n");

    if (strcmp(mode, "crash") == 0) {
        usleep(120000);
        return 139;
    }

    if (strcmp(mode, "stock_settings") == 0) {
        int runs = openat(10, "ui_runs", O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (runs >= 0) {
            write_str(runs, "run\n");
            close(runs);
        }
        while (!stop) {
            int trig = openat(10, "trigger_handoff", O_RDONLY);
            if (trig >= 0) {
                close(trig);
                unlinkat(10, "trigger_handoff", 0);
                write_str(3, "{\"stage\":\"stock-settings-request\",\"generation\":1}\n");
                return 0;
            }
            struct pollfd pf = {4, POLLIN, 0};
            int pr = poll(&pf, 1, 50);
            if (pr > 0) {
                char b[64];
                if (read(4, b, sizeof(b)) <= 0) break;
            }
        }
        return 0;
    }

    // In happy mode, exercise FD 3 -> broker -> FD 6 round trip once.
    write_str(3, "{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":1,\"detail\":\"42\"}\n");
    char line[256] = {0};
    struct pollfd p6 = {6, POLLIN, 0};
    if (poll(&p6, 1, 3000) <= 0) return 104;
    ssize_t r6 = read(6, line, sizeof(line) - 1);
    if (r6 <= 0 || strstr(line, "model-snapshot 1") == NULL) return 105;

    // Reply with snapshot and verify admit 1 1.
    // hex("{\"sessionId\":\"1\",\"sourceName\":\"dmp\"}")
    const char* cur_hex = "7b2273657373696f6e4964223a2231222c22736f757263654e616d65223a22646d70227d";
    // hex("{\"appId\":\"launcher\",\"appStatus\":\"registered\"}")
    const char* st_hex = "7b226170704964223a226c61756e63686572222c22617070537461747573223a2272656769737465726564227d";
    char snap[512];
    snprintf(snap, sizeof(snap),
             "{\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":10,"
             "\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,"
             "\"currentHex\":\"%s\",\"statusHex\":\"%s\"}\n",
             cur_hex, st_hex);
    write_str(3, snap);

    memset(line, 0, sizeof(line));
    if (poll(&p6, 1, 3000) <= 0) return 106;
    r6 = read(6, line, sizeof(line) - 1);
    if (r6 <= 0 || strstr(line, "admit 1 1") == NULL) return 107;

    // Wait for at least one 'H' heartbeat on FD 4, then signal ready file.
    struct pollfd p4 = {4, POLLIN, 0};
    if (poll(&p4, 1, 2000) <= 0) return 108;
    char hb = 0;
    if (read(4, &hb, 1) != 1 || hb != 'H') return 109;

    int envf = openat(10, "ui_env", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (envf >= 0) {
        const char* q = getenv("ALVIDAA_IPC_QUEUE");
        const char* r = getenv("ALVIDAA_MODEL_RPC");
        const char* p = getenv("ALVIDAA_PROC_NAME");
        const char* ld = getenv("LD_LIBRARY_PATH");
        const char* dfb = getenv("UI_IGNORE_DFB_WAIT");
        const char* kmq = getenv("KMQR2_UDPHOST");
        const char* arrows = getenv("ALVIDAA_APM_ARROWS");
        const char* resident = getenv("ALVIDAA_RESIDENT_IDLE");
        char ebuf[1024];
        snprintf(ebuf, sizeof(ebuf), "q=%s\nr=%s\np=%s\nld=%s\ndfb=%s\nkmq=%s\narrows=%s\nresident=%s\nextra=%s\n",
                 q ? q : "", r ? r : "", p ? p : "",
                 ld ? ld : "", dfb ? dfb : "", kmq ? kmq : "",
                 arrows ? arrows : "", resident ? resident : "",
                 getenv("ALVIDAA_EXTRA_GRAPHICS_NODES") ? getenv("ALVIDAA_EXTRA_GRAPHICS_NODES") : "");
        write_str(envf, ebuf);
        close(envf);
    }

    int marker = openat(10, "ui_verified", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (marker >= 0) {
        write_str(marker, "OK\n");
        close(marker);
    }

    // Drain heartbeats until SIGTERM or pipe close.
    while (!stop) {
        struct pollfd pf = {4, POLLIN, 0};
        int pr = poll(&pf, 1, 100);
        if (pr > 0) {
            char b[64];
            if (read(4, b, sizeof(b)) <= 0) break;
        }
    }
    return 0;
}
'''


def find_pids_for_exe(exe_path: Path) -> list[int]:
    target = str(exe_path.resolve())
    found = []
    for name in os.listdir('/proc'):
        if not name.isdigit():
            continue
        try:
            if os.readlink(f'/proc/{name}/exe') == target:
                found.append(int(name))
        except OSError:
            continue
    return found


class SupervisorLifecycleTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.td = tempfile.TemporaryDirectory(prefix='alvidaa-sup-life-')
        cls.root = Path(cls.td.name)
        cls.supervisor = cls.root / 'alvidaa-supervisor'
        cls.fake_stock = cls.root / 'fake_hisenseUI'
        cls.mock_ui = cls.root / 'mock_ui'

        subprocess.run(
            ['g++', '-std=c++11', '-O2', '-Wall', '-Wextra', '-Werror',
             str(HERE / 'supervisor/supervisor_main.cpp'), '-o', str(cls.supervisor)],
            check=True,
            timeout=60,
        )
        stock_src = cls.root / 'fake_stock.c'
        stock_src.write_text(FAKE_STOCK_C, encoding='utf-8')
        subprocess.run(['gcc', '-O2', str(stock_src), '-o', str(cls.fake_stock)], check=True, timeout=30)

        ui_src = cls.root / 'mock_ui.c'
        ui_src.write_text(MOCK_UI_C, encoding='utf-8')
        subprocess.run(['gcc', '-O2', str(ui_src), '-o', str(cls.mock_ui)], check=True, timeout=30)

    @classmethod
    def tearDownClass(cls) -> None:
        # Ensure no stray fake_hisenseUI or mock_ui processes remain.
        for exe in (cls.fake_stock, cls.mock_ui):
            for pid in find_pids_for_exe(exe):
                try:
                    os.kill(pid, signal.SIGKILL)
                except OSError:
                    pass
        cls.td.cleanup()

    def _make_env(self, name: str) -> dict:
        d = self.root / name
        d.mkdir()
        assets = d / 'assets'
        state = d / 'state'
        runtime = d / 'runtime'
        boot_state = d / 'boot_state'
        app_root = d / 'app_root'
        (app_root / 'configs').mkdir(parents=True)
        (app_root / 'shadow1').mkdir()
        (app_root / 'shadow2').mkdir()
        assets.mkdir()
        state.mkdir(mode=0o700)
        runtime.mkdir(mode=0o700)
        boot_state.mkdir(mode=0o700)

        (assets / 'catalog.json').write_text('{"apps":[{"id":"42","name":"Plex"}],"inputs":[]}', encoding='utf-8')
        (app_root / 'configs/42_config.json').write_text('{"app":"plex"}', encoding='utf-8')
        (app_root / 'AllAppsData').write_text(
            '{"columns":[{"tiles":[{"appInfo":{"unifiedAppName":"42","url":"https://app.plex.tv/tv-vidaa","openMode":"98","packaged":0,"configUrlDownload":0},"showInfo":{"title":"Plex"}}]}]}',
            encoding='utf-8',
        )
        (app_root / 'appconfig_index.json').write_text('[]', encoding='utf-8')
        (app_root / 'appinfo.json').write_text('[]', encoding='utf-8')

        startgui = d / 'startgui.sh'
        startgui.write_text('#!/bin/sh\nexec ' + str(self.fake_stock) + '\n', encoding='utf-8')
        startgui.chmod(0o755)

        secure_exec = d / 'secure_exec'
        secure_exec.write_text('#!/bin/sh\nshift\nexec "$1"\n', encoding='utf-8')
        secure_exec.chmod(0o755)

        boot_id = d / 'boot_id'
        boot_id.write_text('boot-1111-aaaa\n', encoding='utf-8')

        sim_mount = d / 'sim.mount'
        stop_file = d / 'disabled'
        pid_file = boot_state / 'supervisor.pid'

        return {
            'dir': d,
            'assets': assets,
            'state': state,
            'runtime': runtime,
            'boot_state': boot_state,
            'app_root': app_root,
            'startgui': startgui,
            'secure_exec': secure_exec,
            'boot_id': boot_id,
            'sim_mount': sim_mount,
            'stop_file': stop_file,
            'pid_file': pid_file,
        }

    def _base_args(self, env: dict) -> list[str]:
        return [
            str(self.supervisor),
            '--ui', str(self.mock_ui),
            '--assets', str(env['assets']),
            '--state', str(env['state']),
            '--boot-state', str(env['boot_state']),
            '--runtime-dir', str(env['runtime']),
            '--stop-file', str(env['stop_file']),
            '--pid-file', str(env['pid_file']),
            '--test-boot-id', str(env['boot_id']),
            '--test-startgui', str(env['startgui']),
            '--test-secure-exec', str(env['secure_exec']),
            '--test-hisense-exe', str(self.fake_stock),
            '--test-sim-mount', str(env['sim_mount']),
            '--test-app-root', str(env['app_root']),
            '--test-relaxed',
            '--heartbeat-ms', '150',
            '--stock-wait-explicit-ms', '200',
            '--stock-wait-total-ms', '5000',
        ]

    def _spawn_stock(self) -> subprocess.Popen:
        # Kill any lingering fake_stock first so baseline count == 1.
        for pid in find_pids_for_exe(self.fake_stock):
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass
        time.sleep(0.05)
        proc = subprocess.Popen([str(self.fake_stock)])
        for _ in range(40):
            if find_pids_for_exe(self.fake_stock):
                return proc
            time.sleep(0.05)
        raise RuntimeError('fake_hisenseUI did not appear')

    def _kill_all_stock(self) -> None:
        for pid in find_pids_for_exe(self.fake_stock):
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass

    def test_01_self_check_and_status(self) -> None:
        r = subprocess.run([str(self.supervisor), '--self-check'], check=True, capture_output=True, text=True)
        data = json.loads(r.stdout.strip())
        self.assertTrue(data['ok'])

        env = self._make_env('t01')
        stock = self._spawn_stock()
        try:
            r2 = subprocess.run(self._base_args(env) + ['--status'], check=True, capture_output=True, text=True)
            st = json.loads(r2.stdout.strip())
            self.assertTrue(st['stockRunning'])
            self.assertEqual(st['stockPid'], stock.pid)
            self.assertFalse(st['overrideMounted'])
            self.assertFalse(st['fallbackActive'])
        finally:
            stock.terminate()
            stock.wait(timeout=3)
            self._kill_all_stock()

    def test_02_happy_path_and_clean_stop(self) -> None:
        env = self._make_env('t02')
        (env['state'] / 'mock_mode').write_text('happy\n', encoding='utf-8')
        stock = self._spawn_stock()
        try:
            sup = subprocess.Popen(
                self._base_args(env) + ['--run', '--profile', str(HERE / 'models.json'),
                                        '--profile-id', 'mtk9602-hisenseui', '--test-sim-reboot',
                                        str(env['dir'] / 'sim.reboot'), '--first-frame-timeout-ms', '5000'],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            # Wait for mock UI to complete FD verification, broker round trip, and heartbeat receipt.
            verified = env['state'] / 'ui_verified'
            for _ in range(80):
                if verified.exists():
                    break
                time.sleep(0.05)
            self.assertTrue(verified.exists(), 'mock UI did not complete full protocol handshake')
            self.assertTrue(env['sim_mount'].exists(), 'override should be mounted while UI runs')
            self.assertEqual(find_pids_for_exe(self.fake_stock), [], 'stock should be stopped while UI runs')

            # Trigger clean stop via stop-file.
            env['stop_file'].write_text('stop\n', encoding='utf-8')
            out, err = sup.communicate(timeout=10)
            self.assertEqual(sup.returncode, 0, f'clean stop failed: out={out} err={err}')
            self.assertNotIn('controlled-reboot', out)
            self.assertFalse((env['dir'] / 'sim.reboot').exists())
            self.assertIn('extra=\n', (env['state'] / 'ui_env').read_text())
            self.assertFalse(env['sim_mount'].exists(), 'override must be unmounted on exit')
            self.assertFalse((env['boot_state'] / 'fallback.json').exists(), 'clean stop must not write fallback marker')
            self.assertEqual(len(find_pids_for_exe(self.fake_stock)), 1, 'stock must be restored')
        finally:
            stock.poll()
            self._kill_all_stock()

    def test_03_first_frame_timeout_fallback_and_boot_loop_guard(self) -> None:
        env = self._make_env('t03')
        (env['state'] / 'mock_mode').write_text('hang\n', encoding='utf-8')
        stock = self._spawn_stock()
        try:
            r = subprocess.run(
                self._base_args(env) + ['--run', '--first-frame-timeout-ms', '600'],
                capture_output=True,
                text=True,
                timeout=15,
            )
            self.assertEqual(r.returncode, 1)
            self.assertIn('first-frame-timeout', r.stdout)
            self.assertFalse(env['sim_mount'].exists())
            restored_pids = find_pids_for_exe(self.fake_stock)
            self.assertEqual(len(restored_pids), 1, 'stock must be restored after first-frame timeout')

            fb = json.loads((env['boot_state'] / 'fallback.json').read_text(encoding='utf-8'))
            self.assertEqual(fb['bootId'], 'boot-1111-aaaa')
            self.assertEqual(fb['reason'], 'first-frame-timeout')
            self.assertTrue(fb['recovered'])

            # Second run on the SAME boot_id must refuse takeover to prevent boot loops.
            r2 = subprocess.run(
                self._base_args(env) + ['--run', '--first-frame-timeout-ms', '600'],
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(r2.returncode, 0)
            self.assertIn('fallback-active-for-boot', r2.stdout)
            self.assertEqual(find_pids_for_exe(self.fake_stock), restored_pids, 'stock PID must remain untouched')
        finally:
            stock.poll()
            self._kill_all_stock()

    def test_04_mid_session_ui_crash_fallback(self) -> None:
        env = self._make_env('t04')
        (env['state'] / 'mock_mode').write_text('crash\n', encoding='utf-8')
        stock = self._spawn_stock()
        try:
            r = subprocess.run(
                self._base_args(env) + ['--run', '--first-frame-timeout-ms', '5000'],
                capture_output=True,
                text=True,
                timeout=15,
            )
            self.assertEqual(r.returncode, 1)
            self.assertIn('ui-exited-code-139', r.stdout)
            self.assertFalse(env['sim_mount'].exists())
            self.assertEqual(len(find_pids_for_exe(self.fake_stock)), 1)
            fb = json.loads((env['boot_state'] / 'fallback.json').read_text(encoding='utf-8'))
            self.assertEqual(fb['reason'], 'ui-exited-code-139')
            self.assertTrue(fb['recovered'])
        finally:
            stock.poll()
            self._kill_all_stock()

    def test_05_independent_watchdog_restores_on_supervisor_sigkill(self) -> None:
        env = self._make_env('t05')
        (env['state'] / 'mock_mode').write_text('happy\n', encoding='utf-8')
        stock = self._spawn_stock()
        try:
            sup = subprocess.Popen(
                self._base_args(env) + ['--run', '--first-frame-timeout-ms', '5000'],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            verified = env['state'] / 'ui_verified'
            for _ in range(80):
                if verified.exists():
                    break
                time.sleep(0.05)
            self.assertTrue(verified.exists())

            # Abruptly SIGKILL the supervisor (simulating OOM/crash) — independent watchdog must recover!
            os.kill(sup.pid, signal.SIGKILL)
            sup.wait(timeout=5)
            if sup.stdout:
                sup.stdout.close()
            if sup.stderr:
                sup.stderr.close()

            # Wait for watchdog to kill mock_ui, unmount override, restore stock, and write fallback.json.
            fb_path = env['boot_state'] / 'fallback.json'
            for _ in range(100):
                if fb_path.exists() and not env['sim_mount'].exists() and len(find_pids_for_exe(self.fake_stock)) == 1:
                    break
                time.sleep(0.05)

            self.assertTrue(fb_path.exists(), 'watchdog did not write fallback marker')
            fb = json.loads(fb_path.read_text(encoding='utf-8'))
            self.assertEqual(fb['reason'], 'supervisor-exited')
            self.assertTrue(fb['recovered'])
            self.assertFalse(env['sim_mount'].exists(), 'watchdog did not unmount override')
            self.assertEqual(find_pids_for_exe(self.mock_ui), [], 'watchdog did not stop orphaned UI')
            self.assertEqual(len(find_pids_for_exe(self.fake_stock)), 1, 'watchdog did not restore stock')
        finally:
            stock.poll()
            self._kill_all_stock()

    def test_06_stock_settings_handoff_home_key_return_and_stop(self) -> None:
        env = self._make_env('t06')
        (env['state'] / 'mock_mode').write_text('stock_settings\n', encoding='utf-8')
        ev_fifo = env['runtime'] / 'ev.fifo'
        os.mkfifo(ev_fifo, 0o600)
        runs_file = env['state'] / 'ui_runs'
        trigger_file = env['state'] / 'trigger_handoff'
        stock = self._spawn_stock()
        try:
            sup = subprocess.Popen(
                self._base_args(env) + [
                    '--run',
                    '--first-frame-timeout-ms', '5000',
                    '--test-input-event', str(ev_fifo),
                    '--stock-return-grace-ms', '0',
                ],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )

            # 1. Initial takeover reaches first-frame (run #1).
            for _ in range(100):
                if runs_file.exists() and len(runs_file.read_text(encoding='utf-8').splitlines()) >= 1:
                    break
                time.sleep(0.05)
            self.assertTrue(runs_file.exists())
            self.assertEqual(len(runs_file.read_text(encoding='utf-8').splitlines()), 1)
            self.assertTrue(env['sim_mount'].exists())

            # 2. Request temporary stock TV Settings handoff -> stock restored, no fallback marker.
            trigger_file.write_text('go\n', encoding='utf-8')
            wfd = -1
            for _ in range(120):
                if not env['sim_mount'].exists() and len(find_pids_for_exe(self.fake_stock)) == 1:
                    try:
                        wfd = os.open(str(ev_fifo), os.O_WRONLY | os.O_NONBLOCK)
                        break
                    except OSError:
                        pass
                time.sleep(0.05)
            self.assertGreaterEqual(wfd, 0, 'supervisor did not enter stock-settings-active watcher')
            self.assertFalse((env['boot_state'] / 'fallback.json').exists())

            # 3. Send KEY_HOME (EV_KEY=1, code=102, value=1) -> supervisor returns to Lane 4 (run #2).
            try:
                os.write(wfd, struct.pack('llHHi', 0, 0, 1, 102, 1))
            finally:
                os.close(wfd)

            for _ in range(120):
                if len(runs_file.read_text(encoding='utf-8').splitlines()) >= 2:
                    break
                time.sleep(0.05)
            self.assertEqual(len(runs_file.read_text(encoding='utf-8').splitlines()), 2,
                             'supervisor did not re-takeover after KEY_HOME')
            self.assertTrue(env['sim_mount'].exists())
            self.assertEqual(find_pids_for_exe(self.fake_stock), [])

            # 4. Handoff a second time, then touch stop-file while stock TV Settings is active -> clean exit 0.
            trigger_file.write_text('go\n', encoding='utf-8')
            for _ in range(120):
                if not env['sim_mount'].exists() and len(find_pids_for_exe(self.fake_stock)) == 1:
                    break
                time.sleep(0.05)
            self.assertEqual(len(find_pids_for_exe(self.fake_stock)), 1)

            env['stop_file'].write_text('stop\n', encoding='utf-8')
            out, err = sup.communicate(timeout=10)
            self.assertEqual(sup.returncode, 0, f'stop during stock settings failed: out={out} err={err}')
            self.assertIn('stock-settings-handoff', out)
            self.assertIn('stock-settings-active', out)
            self.assertIn('"trigger":"home-key"', out)
            self.assertIn('stop-during-stock-settings', out)
            self.assertFalse((env['boot_state'] / 'fallback.json').exists())
            self.assertEqual(len(find_pids_for_exe(self.fake_stock)), 1)
        finally:
            stock.poll()
            self._kill_all_stock()

    def test_07_model_profile_loading_validation_and_systemui_handoff(self) -> None:
        models_json = HERE / 'models.json'
        # 1) All checked-in profiles load cleanly via --status.
        for pid, expected_q, expected_r, expected_rt in (
            ('mtk9602-hisenseui', 'lmq', 'lomodelrpc', '/dev/shm'),
            ('mtk9655-systemui', 'kmq', 'kimodelrpc', '/APPS/alvidaa/directfb/runtime'),
            ('mtk9618-systemui', 'auto', 'auto', '/dev/shm'),
        ):
            r = subprocess.run(
                [str(self.supervisor), '--status', '--profile', str(models_json), '--profile-id', pid],
                check=True,
                capture_output=True,
                text=True,
            )
            st = json.loads(r.stdout.strip())
            self.assertEqual(st['profileId'], pid)
            self.assertEqual(st['restoreStrategy'], 'reboot' if pid == 'mtk9655-systemui' else 'in-place')
            self.assertEqual(st['ipcQueue'], expected_q)
            self.assertEqual(st['modelRpc'], expected_r)
            self.assertEqual(st['runtimeDir'], expected_rt)

        # Explicit --runtime-dir overrides profile runtimeDir.
        r_override = subprocess.run(
            [str(self.supervisor), '--status', '--profile', str(models_json),
             '--profile-id', 'mtk9655-systemui', '--runtime-dir', '/APPS/.alvidaa-test/runtime'],
            check=True,
            capture_output=True,
            text=True,
        )
        self.assertEqual(json.loads(r_override.stdout.strip())['runtimeDir'], '/APPS/.alvidaa-test/runtime')

        # 2) Invalid profiles are rejected cleanly with preparation-error.
        bad_dir = self.root / 'bad_profiles'
        bad_dir.mkdir(exist_ok=True)
        valid_base = {
            'id': 'base',
            'ipcQueue': 'kmq',
            'modelRpc': 'kimodelrpc',
            'procName': 'SystemUI',
            'startguiPath': '/opt/hisenseUI/startgui.sh',
            'stockUiExes': ['/opt/hisenseUI/bin/SystemUI'],
            'lowerExes': ['/usr/local/bin/systemserver'],
            'secureExecPath': '/usr/local/bin/secure_exec',
            'pinSecureExec': False,
            'skipFirmwarePins': True,
        }
        for name, payload in (
            ('bad_ipc.json', {'id': 'bad1', 'ipcQueue': 'bogus'}),
            ('bad_sha.json', {'id': 'bad2', 'secureExecSha256': 'not-a-sha'}),
            ('bad_path.json', {'id': 'bad3', 'startguiPath': 'relative/startgui.sh'}),
            ('bad_exes.json', {'id': 'bad4', 'stockUiExes': []}),
            ('bad_ld_rel.json', dict(valid_base, id='bad5', ldLibraryPath='relative/lib:/usr/lib')),
            ('bad_ld_empty.json', dict(valid_base, id='bad6', ldLibraryPath='/lib::/usr/lib')),
            ('bad_env_preload.json', dict(valid_base, id='bad7', extraEnv=['LD_PRELOAD=/tmp/evil.so'])),
            ('bad_env_alvidaa.json', dict(valid_base, id='bad8', extraEnv=['ALVIDAA_IPC_QUEUE=lmq'])),
            ('bad_env_dup.json', dict(valid_base, id='bad9', extraEnv=['UI_IGNORE_DFB_WAIT=true', 'UI_IGNORE_DFB_WAIT=false'])),
            ('bad_rt_rel.json', dict(valid_base, id='bad10', runtimeDir='relative/runtime')),
            ('bad_rt_type.json', dict(valid_base, id='bad11', runtimeDir=123)),
            ('bad_reboot_mtk9602.json', dict(valid_base, id='mtk9602-hisenseui', restoreStrategy='reboot')),
            ('bad_tiles_open_web.json', dict(valid_base, id='bad12', sideLoadedTiles='open-web')),
        ):
            p = bad_dir / name
            p.write_text(json.dumps(payload), encoding='utf-8')
            r = subprocess.run(
                [str(self.supervisor), '--status', '--profile', str(p)],
                capture_output=True,
                text=True,
            )
            self.assertEqual(r.returncode, 1, f'{name} should fail: {r.stdout} {r.stderr}')
            self.assertIn('preparation-error', r.stdout)

        r_missing = subprocess.run(
            [str(self.supervisor), '--status', '--profile', str(models_json), '--profile-id', 'no-such-profile'],
            capture_output=True,
            text=True,
        )
        self.assertEqual(r_missing.returncode, 1)
        self.assertIn('preparation-error', r_missing.stdout)

        # 3) End-to-end takeover using a staged MTK9655-like SystemUI profile (no --test-hisense-exe or --runtime-dir override).
        env = self._make_env('t07')
        (env['state'] / 'mock_mode').write_text('happy\n', encoding='utf-8')
        # Simulate a non-55A7KAU model without 42_config.json when skipFirmwarePins is true.
        cfg42 = env['app_root'] / 'webengine_configs/42_config.json'
        if cfg42.exists():
            cfg42.unlink()
        fake_sysui = env['dir'] / 'fake_SystemUI'
        fake_sysui.write_bytes(self.fake_stock.read_bytes())
        fake_sysui.chmod(0o755)
        env['startgui'].write_text('#!/bin/sh\nexec ' + str(fake_sysui) + '\n', encoding='utf-8')
        env['startgui'].chmod(0o755)

        profile_runtime = env['dir'] / 'profile_runtime_auto'
        custom_ld = '/usr/local/lib:/opt/hisenseUI/lib:/vendor/lib/directfb'
        staged_profile = env['dir'] / 'model-profile.json'
        staged_profile.write_text(json.dumps({
            'id': 'mtk9655-systemui',
            'status': 'provisional',
            'runtimeDir': str(profile_runtime),
            'ipcQueue': 'kmq',
            'modelRpc': 'kimodelrpc',
            'procName': 'SystemUI',
            'startguiPath': str(env['startgui']),
            'stockUiExes': ['/opt/hisenseUI/bin/SystemUI', str(fake_sysui)],
            'lowerExes': ['/usr/local/bin/systemserver'],
            'uiUid': os.getuid(),
            'secureExecPath': str(env['secure_exec']),
            'secureExecArg': 'hisenseUI',
            'pinSecureExec': False,
            'skipFirmwarePins': True,
            'plexProfileSha256': '',
            'browserFirmwarePins': [],
            'ldLibraryPath': custom_ld,
            'extraEnv': ['UI_IGNORE_DFB_WAIT=true', 'KMQR2_UDPHOST=127.0.0.1:12321'],
        }), encoding='utf-8')

        sysui_proc = subprocess.Popen([str(fake_sysui)])
        for _ in range(40):
            if find_pids_for_exe(fake_sysui):
                break
            time.sleep(0.05)
        sup = None
        try:
            args = [
                str(self.supervisor),
                '--profile', str(staged_profile),
                '--ui', str(self.mock_ui),
                '--assets', str(env['assets']),
                '--state', str(env['state']),
                '--boot-state', str(env['boot_state']),
                '--stop-file', str(env['stop_file']),
                '--pid-file', str(env['pid_file']),
                '--test-boot-id', str(env['boot_id']),
                '--test-sim-mount', str(env['sim_mount']),
                '--test-app-root', str(env['app_root']),
                '--test-relaxed',
                '--heartbeat-ms', '150',
                '--stock-wait-explicit-ms', '200',
                '--stock-wait-total-ms', '5000',
                '--run',
                '--first-frame-timeout-ms', '5000',
            ]
            sup = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            verified = env['state'] / 'ui_verified'
            for _ in range(80):
                if verified.exists() or sup.poll() is not None:
                    break
                time.sleep(0.05)
            if not verified.exists():
                out, err = sup.communicate(timeout=5)
                self.fail(f'SystemUI profile takeover did not reach ui_verified: rc={sup.returncode} out={out} err={err}')
            self.assertEqual(find_pids_for_exe(fake_sysui), [], 'fake_SystemUI should be stopped during takeover')

            ui_env = (env['state'] / 'ui_env').read_text(encoding='utf-8')
            self.assertIn('q=kmq\n', ui_env)
            self.assertIn('r=kimodelrpc\n', ui_env)
            self.assertIn('p=SystemUI\n', ui_env)
            self.assertIn(f'ld={custom_ld}\n', ui_env)
            self.assertIn('dfb=true\n', ui_env)
            self.assertIn('kmq=127.0.0.1:12321\n', ui_env)

            env['stop_file'].write_text('stop\n', encoding='utf-8')
            out, err = sup.communicate(timeout=10)
            self.assertEqual(sup.returncode, 0, f'SystemUI clean stop failed: out={out} err={err}')
            self.assertEqual(len(find_pids_for_exe(fake_sysui)), 1, 'fake_SystemUI must be restored on clean stop')
        finally:
            if sup is not None:
                if sup.poll() is None:
                    sup.kill()
                    sup.wait(timeout=5)
                if sup.stdout:
                    sup.stdout.close()
                if sup.stderr:
                    sup.stderr.close()
            sysui_proc.poll()
            for pid in find_pids_for_exe(fake_sysui):
                try:
                    os.kill(pid, signal.SIGKILL)
                except OSError:
                    pass


    def _wait_verified(self, env: dict, sup: subprocess.Popen) -> None:
        verified = env['state'] / 'ui_verified'
        for _ in range(100):
            if verified.exists() or sup.poll() is not None:
                break
            time.sleep(0.05)
        if not verified.exists():
            out, err = sup.communicate(timeout=5)
            self.fail(f'UI did not reach ui_verified: rc={sup.returncode} out={out} err={err}')

    def test_08_symlinked_system_paths_resolve_and_untrusted_links_refuse(self) -> None:
        # MTK9655 (rtype-cpu): /opt -> /mnt/tvroot/opt, so /proc/PID/exe and mountinfo report
        # the real path. The profile keeps the natural path and the supervisor resolves it.
        env = self._make_env('t08')
        (env['state'] / 'mock_mode').write_text('happy\n', encoding='utf-8')
        real = env['dir'] / 'mnt' / 'tvroot' / 'opt' / 'hisenseUI'
        (real / 'bin').mkdir(parents=True)
        fake_sysui = real / 'bin' / 'SystemUI'
        fake_sysui.write_bytes(self.fake_stock.read_bytes())
        fake_sysui.chmod(0o755)
        real_startgui = real / 'startgui.sh'
        real_startgui.write_text('#!/bin/sh\nexec ' + str(fake_sysui) + '\n', encoding='utf-8')
        real_startgui.chmod(0o755)
        os.symlink('mnt/tvroot/opt', env['dir'] / 'opt')
        natural_startgui = env['dir'] / 'opt' / 'hisenseUI' / 'startgui.sh'
        natural_exe = env['dir'] / 'opt' / 'hisenseUI' / 'bin' / 'SystemUI'

        def args(extra: list[str]) -> list[str]:
            base = self._base_args(env)
            base[base.index('--test-startgui') + 1] = str(natural_startgui)
            base[base.index('--test-hisense-exe') + 1] = str(natural_exe)
            return base + extra

        sysui = subprocess.Popen([str(fake_sysui)])
        sup = None
        try:
            for _ in range(40):
                if find_pids_for_exe(fake_sysui):
                    break
                time.sleep(0.05)
            st = json.loads(subprocess.run(args(['--status']), check=True, capture_output=True, text=True).stdout)
            self.assertTrue(st['stockRunning'], 'stock exe must match through the /opt symlink')
            self.assertEqual(st['stockPid'], sysui.pid)

            # mountinfo lists the bind mount under the real path.
            mountinfo = env['dir'] / 'mountinfo'
            mountinfo.write_text(f'36 25 0:31 / {real_startgui} rw,relatime - tmpfs tmpfs rw\n', encoding='utf-8')
            no_sim = args(['--status', '--test-mountinfo', str(mountinfo)])
            i = no_sim.index('--test-sim-mount')
            del no_sim[i:i + 2]
            st = json.loads(subprocess.run(no_sim, check=True, capture_output=True, text=True).stdout)
            self.assertTrue(st['overrideMounted'], 'override mount must be found under the real path')

            # Full takeover and in-place restore through the symlinked paths.
            sup = subprocess.Popen(args(['--run', '--first-frame-timeout-ms', '5000']),
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            self._wait_verified(env, sup)
            self.assertEqual(find_pids_for_exe(fake_sysui), [])
            env['stop_file'].write_text('stop\n', encoding='utf-8')
            out, err = sup.communicate(timeout=10)
            self.assertEqual(sup.returncode, 0, f'out={out} err={err}')
            self.assertEqual(len(find_pids_for_exe(fake_sysui)), 1, 'stock must be restored through the symlink')

            # A symlink in a world-writable directory is never followed.
            open_dir = env['dir'] / 'open'
            open_dir.mkdir()
            open_dir.chmod(0o777)
            os.symlink(str(real), open_dir / 'hisenseUI')
            bad = args(['--status'])
            bad[bad.index('--test-startgui') + 1] = str(open_dir / 'hisenseUI' / 'startgui.sh')
            r = subprocess.run(bad, capture_output=True, text=True)
            self.assertEqual(r.returncode, 1)
            self.assertFalse(json.loads(r.stdout)['pathsVerified'])
            env['sim_mount'].write_text('unverified override\n')
            bad[bad.index('--status')] = '--restore'
            r = subprocess.run(bad, capture_output=True, text=True)
            self.assertEqual(r.returncode, 1)
            self.assertIn('manual-recovery-required', r.stdout)
            self.assertEqual(env['sim_mount'].read_text(), 'unverified override\n')
        finally:
            if sup is not None and sup.poll() is None:
                sup.kill()
                sup.wait(timeout=5)
            sysui.poll()
            for pid in find_pids_for_exe(fake_sysui):
                try:
                    os.kill(pid, signal.SIGKILL)
                except OSError:
                    pass

    def test_09_reboot_restore_strategy_marker_cooldown_and_watchdog(self) -> None:
        # MTK9655 (rtype-cpu): stock never restarts in place. restoreStrategy "reboot"
        # permits intentional restores only. Ambiguous failures stay on stock.
        env = self._make_env('t09')
        profile = env['dir'] / 'model-profile.json'
        profile.write_text(json.dumps({
            'id': 'mtk9655-systemui',
            'startguiPath': str(env['startgui']),
            'stockUiExes': [str(self.fake_stock)],
            'lowerExes': ['/usr/local/bin/systemserver'],
            'uiUid': os.getuid(),
            'secureExecPath': str(env['secure_exec']),
            'pinSecureExec': False,
            'skipFirmwarePins': True,
            'restoreStrategy': 'reboot',
            'apmArrowKeys': True,
            'residentIdleStatus': ['browser:background', 'AirPlayBridge:paused'],
            'sideLoadedTiles': 'local',
        }), encoding='utf-8')
        sim_reboot = env['dir'] / 'sim.reboot'
        shm = env['dir'] / 'shm'
        shm.mkdir()
        (shm / 'fusion.0').write_text('x', encoding='utf-8')
        marker = env['boot_state'] / 'reboot-restore.json'

        def args(extra: list[str]) -> list[str]:
            return self._base_args(env) + ['--profile', str(profile), '--test-sim-reboot', str(sim_reboot),
                                           '--test-reboot-observe-ms', '200', '--test-diag-shm-dir', str(shm)] + extra

        def run_until_verified(mode: str) -> subprocess.Popen:
            (env['state'] / 'mock_mode').write_text(mode + '\n', encoding='utf-8')
            # catalog.json is published 0444; root rewrites it on the TV, the test user cannot.
            for name in ('ui_verified', 'ui_env', 'catalog.json'):
                if (env['state'] / name).exists():
                    (env['state'] / name).unlink()
            sup = subprocess.Popen(args(['--run', '--first-frame-timeout-ms', '5000']),
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            if mode == 'happy':
                self._wait_verified(env, sup)
            return sup

        try:
            # Boot 1: clean stop-file stop -> deliberate reboot, no cooldown, stock not restarted in place.
            self._spawn_stock()
            sup = run_until_verified('happy')
            ui_env = (env['state'] / 'ui_env').read_text(encoding='utf-8')
            self.assertIn('extra=1\n', ui_env)
            self.assertIn('arrows=1\n', ui_env)
            self.assertIn('resident=browser:background,AirPlayBridge:paused\n', ui_env)
            env['stop_file'].write_text('stop\n', encoding='utf-8')
            out, err = sup.communicate(timeout=15)
            self.assertEqual(sup.returncode, 0, f'out={out} err={err}')
            self.assertIn('controlled-reboot-requested', out)
            self.assertEqual(sim_reboot.read_text(encoding='utf-8'), 'stop-file\n')
            m = json.loads(marker.read_text(encoding='utf-8'))
            self.assertEqual((m['bootId'], m['reason'], m['failure']), ('boot-1111-aaaa', 'stop-file', False))
            self.assertEqual(find_pids_for_exe(self.fake_stock), [], 'reboot strategy never relaunches stock in place')
            self.assertFalse(env['sim_mount'].exists())
            for label in ('pre-takeover', 'stock-stopped', 'restore'):
                diag = json.loads((env['boot_state'] / f'diag-{label}.json').read_text(encoding='utf-8'))
                self.assertEqual(diag['label'], label)
                self.assertIn('fusion.0', [e['name'] for e in diag['fusionShm']])
            restore_diag = json.loads((env['boot_state'] / 'diag-restore.json').read_text(encoding='utf-8'))
            self.assertIn('uiOutputTail', restore_diag)
            self.assertFalse(restore_diag['stockSurvivedWindow'])
            env['stop_file'].unlink()

            # This boot already requested reboot: neither takeover nor a second restore can repeat it.
            sim_reboot.unlink()
            pending = subprocess.run(args(['--run']), capture_output=True, text=True, check=True)
            self.assertIn('reboot-restore-pending', pending.stdout)
            repeat = subprocess.run(args(['--restore']), capture_output=True, text=True)
            self.assertNotEqual(repeat.returncode, 0)
            self.assertFalse(sim_reboot.exists())

            # A UI crash alone could be standby: leave stock selected without a reboot.
            env['boot_id'].write_text('boot-2222-bbbb\n')
            self._spawn_stock()
            sup = run_until_verified('crash')
            out, err = sup.communicate(timeout=15)
            self.assertIn('controlled-reboot-skipped', out, err)
            self.assertFalse(sim_reboot.exists())
            self.assertFalse(env['sim_mount'].exists())

            # Previously deployed supervisors could record a failure reboot.
            marker.write_text(json.dumps(dict(bootId='boot-2222-bbbb', reason='ui-exit', failure=True)))
            # Boot 3: first boot after a failure reboot stays on stock, even when retried.
            env['boot_id'].write_text('boot-3333-cccc\n', encoding='utf-8')
            self._spawn_stock()
            for _ in range(2):
                r = subprocess.run(args(['--run']), capture_output=True, text=True, timeout=15)
                if (env['state'] / 'catalog.json').exists():
                    (env['state'] / 'catalog.json').unlink()
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn('reboot-restore-cooldown', r.stdout)
            self.assertEqual(len(find_pids_for_exe(self.fake_stock)), 1, 'cooldown boot must leave stock alone')
            self.assertFalse(sim_reboot.exists())
            st = json.loads(subprocess.run(args(['--status']), check=True, capture_output=True, text=True).stdout)
            self.assertEqual(st['restoreStrategy'], 'reboot')
            self.assertEqual(st['lastRebootConsumedBootId'], 'boot-3333-cccc')

            # Boot 4: takes over again. A stop signal (maybe system shutdown) never reboots.
            env['boot_id'].write_text('boot-4444-dddd\n', encoding='utf-8')
            sup = run_until_verified('happy')
            sup.send_signal(signal.SIGTERM)
            out, err = sup.communicate(timeout=15)
            self.assertIn('controlled-reboot-skipped', out)
            self.assertFalse(sim_reboot.exists())

            # A stop arriving after a deliberate transition was already selected still wins.
            self._spawn_stock()
            sup = run_until_verified('happy')
            env['stop_file'].touch()
            for line in sup.stdout:
                if json.loads(line).get('stage') == 'controlled-reboot':
                    break
            sup.send_signal(signal.SIGTERM)
            out, err = sup.communicate(timeout=10)
            self.assertIn('controlled-reboot-refused', out, err)
            self.assertFalse(sim_reboot.exists())
            env['stop_file'].unlink()

            # Standby may stop just the UI, without ever signalling its supervisor.
            self._spawn_stock()
            sup = run_until_verified('happy')
            ui_pid, = find_pids_for_exe(self.mock_ui)
            os.kill(ui_pid, signal.SIGTERM)
            out, err = sup.communicate(timeout=10)
            self.assertIn('controlled-reboot-skipped', out, err)
            self.assertFalse(sim_reboot.exists())

            # Parent loss is ambiguous too. The watchdog unmounts but never reboots.
            env['boot_id'].write_text('boot-5555-eeee\n')
            self._spawn_stock()
            sup = run_until_verified('happy')
            # Hold our forked watchdog so --restore deterministically overlaps its rollback.
            children = Path(f'/proc/{sup.pid}/task/{sup.pid}/children').read_text().split()
            watchdog, = [int(pid) for pid in children if Path(f'/proc/{pid}/exe').resolve() == self.supervisor]
            os.kill(watchdog, signal.SIGSTOP)
            try:
                os.kill(sup.pid, signal.SIGKILL)
                sup.wait(timeout=5)
                busy = subprocess.run(args(['--restore', '--defer-reboot']), capture_output=True, text=True)
                self.assertNotEqual(busy.returncode, 0)
                self.assertIn('busy or untrusted', busy.stdout)
                self.assertTrue(env['sim_mount'].exists())
            finally:
                os.kill(watchdog, signal.SIGCONT)
            out, err = sup.communicate(timeout=10)
            self.assertIn('manual-power-cycle-required', out, err)
            self.assertFalse(sim_reboot.exists())
            self.assertFalse(env['sim_mount'].exists())
            self.assertEqual(find_pids_for_exe(self.mock_ui), [])

            # Healthy stock means no reboot. Competing explicit restores of missing stock
            # must make exactly one request; the loser cannot overwrite the marker.
            self._spawn_stock()
            r = subprocess.run(args(['--restore']), capture_output=True, text=True, check=True)
            self.assertTrue(json.loads(r.stdout.splitlines()[-1])['result']['ok'])
            self.assertFalse(sim_reboot.exists())
            self._kill_all_stock()
            contenders = [subprocess.Popen(args(['--restore']), stdout=subprocess.PIPE, text=True) for _ in range(2)]
            for c in contenders:
                c.communicate(timeout=10)
            self.assertEqual(sorted(c.returncode for c in contenders), [0, 1])
            self.assertEqual(sim_reboot.read_text(), 'restore-command\n')
            sim_reboot.unlink()
            marker.unlink()

            env['boot_id'].write_text('marker-tests\n')
            # A corrupt (including valid JSON with missing fields) or an unwritable marker
            # cannot authorize either a takeover or a reboot, even via a standalone restore.
            for malformed in ('{', '{"bootId":"old"}'):
                marker.write_text(malformed)
                r = subprocess.run(args(['--run']), capture_output=True, text=True, check=True)
                self.assertIn('reboot-restore-pending', r.stdout)
                r = subprocess.run(args(['--restore']), capture_output=True, text=True)
                self.assertNotEqual(r.returncode, 0)
                self.assertEqual(marker.read_text(), malformed)
            marker.unlink()
            marker.mkdir()
            r = subprocess.run(args(['--restore']), capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertFalse(sim_reboot.exists())
            marker.rmdir()
            # Occupy the atomic-write temp after the command PID is known, without relying on uid/mode.
            blocked = subprocess.Popen(args(['--restore']), stdout=subprocess.PIPE, text=True)
            tmp_marker = marker.with_name(f'{marker.name}.tmp.{blocked.pid}')
            tmp_marker.touch()
            out, _ = blocked.communicate(timeout=10)
            self.assertNotEqual(blocked.returncode, 0, out)
            self.assertIn('cannot write persistent reboot marker', out)
            self.assertFalse(marker.exists())
            self.assertFalse(sim_reboot.exists())
            tmp_marker.unlink()

            # A pending uninstall suppresses the normal disabled-file reboot. The deferred
            # restore acknowledges a manual power cycle only after checking the saved hash.
            env['boot_id'].write_text('boot-6666-ffff\n')
            self._spawn_stock()
            sup = run_until_verified('happy')
            (env['boot_state'] / 'uninstalling').touch()
            env['stop_file'].touch()
            out, err = sup.communicate(timeout=10)
            self.assertIn('controlled-reboot-refused', out, err)
            self.assertFalse(sim_reboot.exists())
            deferred = args(['--restore', '--defer-reboot'])
            r = subprocess.run(deferred, capture_output=True, text=True, check=True)
            self.assertTrue(json.loads(r.stdout.splitlines()[-1])['result']['rebootRequired'])
            # An unremovable bind must never trigger either automatic or deferred success.
            env['boot_id'].write_text('boot-unmount-test\n')
            (env['boot_state'] / 'uninstalling').unlink()
            env['stop_file'].unlink()
            self._spawn_stock()
            sup = run_until_verified('happy')
            env['sim_mount'].unlink()
            env['sim_mount'].mkdir()
            env['stop_file'].touch()
            out, err = sup.communicate(timeout=10)
            self.assertNotEqual(sup.returncode, 0)
            self.assertIn('override still mounted', out, err)
            self.assertIn('manual-power-cycle-required', out)
            self.assertFalse(sim_reboot.exists())
            env['sim_mount'].rmdir()
            env['startgui'].write_text('changed')
            r = subprocess.run(deferred, capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn('manual-power-cycle-required', r.stdout)
            self.assertFalse(sim_reboot.exists())
            env['sim_mount'].write_text('unowned')
            r = subprocess.run(deferred, capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertTrue(env['sim_mount'].exists())
            self.assertIn('cannot prove ownership', r.stdout)
        finally:
            self._kill_all_stock()
            for pid in find_pids_for_exe(self.mock_ui):
                try:
                    os.kill(pid, signal.SIGKILL)
                except OSError:
                    pass


if __name__ == '__main__':
    unittest.main()
