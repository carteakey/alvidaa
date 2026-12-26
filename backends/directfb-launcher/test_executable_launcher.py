#!/usr/bin/env python3
"""Offline unit & integration tests for the Lane 4 Executable Launcher Layer.

Covers:
1. launcher.json manifest validation, path-traversal/symlink/never-touch/sha256/minProtocol
   rejection, and alvidaa-prefs.json active_launcher persistence (C++ unit harness).
2. alvidaa-tvd.sock JSON-RPC v1 round-trips (hello, catalog.list, inputs.list,
   settings.get/set, launchers.list, input.switch -> input.changed, app.launch ->
   session.suspend) against compiled alvidaa-supervisor.
3. Live launcher swap via launcher.select (default -> launcher-starter -> minimal-exec -> default).
4. Automatic crash, first-frame-timeout, and SHA-256 mismatch fallback to built-in alvidaa-ui
   with launcher-fallback.json recording in boot-state & runtime-dir.
5. fmtv-pipe external executable round-trip (minimal-exec) compiling JSON frames to FMTV2
   binary buffers and dispatching actions.
6. examples/launcher-starter build.py compilation and emulator/tvd-socket.cjs parity smoke.
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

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

# Minimal built-in alvidaa-ui stand-in speaking the FD 3/4/6/7/8/9/10 protocol.
MOCK_BUILTIN_UI_C = r'''
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    write_str(3, "{\"stage\":\"first-frame\"}\n");
    const char* state_dir = getenv("ALVIDAA_STATE_DIR");
    char trig_path[512] = {0};
    if (state_dir && state_dir[0]) {
        snprintf(trig_path, sizeof(trig_path), "%s/swap-trigger.txt", state_dir);
    }
    while (!stop) {
        if (trig_path[0]) {
            FILE* tf = fopen(trig_path, "r");
            if (tf) {
                char target[128] = {0};
                if (fgets(target, sizeof(target), tf)) {
                    size_t len = strlen(target);
                    while (len > 0 && (target[len - 1] == '\n' || target[len - 1] == '\r')) target[--len] = 0;
                    fclose(tf);
                    unlink(trig_path);
                    if (len > 0) {
                        char msg[256];
                        snprintf(msg, sizeof(msg),
                                 "{\"stage\":\"launcher-swap-request\",\"generation\":1,\"id\":\"%s\"}\n",
                                 target);
                        write_str(3, msg);
                        return 0;
                    }
                } else {
                    fclose(tf);
                }
            }
        }
        struct pollfd p = {4, POLLIN, 0};
        int pr = poll(&p, 1, 50);
        if (pr > 0) {
            char b[64];
            if (read(4, b, sizeof(b)) <= 0) break;
        }
    }
    return 0;
}
'''

# Mock headless UID-311 TVD runtime helper speaking the FD 3/4/6 protocol.
MOCK_TVD_HELPER_C = r'''
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop = 0;
static void on_term(int s) { (void)s; stop = 1; }

static void write_str(int fd, const char* s) {
    size_t n = strlen(s), off = 0;
    while (off < n) {
        ssize_t w = write(fd, s + off, n - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) break;
        off += (size_t)w;
    }
}

static long long mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void log_action(const char* log_path, const char* line) {
    if (!log_path || !log_path[0]) return;
    FILE* f = fopen(log_path, "a");
    if (!f) return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

static int extract_str(const char* src, const char* key, char* out, size_t out_sz) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char* p = strstr(src, pat);
    if (!p) return 0;
    p += strlen(pat);
    size_t i = 0;
    while (p[i] && p[i] != '"' && i + 1 < out_sz) {
        out[i] = p[i];
        ++i;
    }
    out[i] = '\0';
    return i > 0;
}

static int extract_int(const char* src, const char* key, int* out) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char* p = strstr(src, pat);
    if (!p) return 0;
    p += strlen(pat);
    char* end = NULL;
    long v = strtol(p, &end, 10);
    if (end == p) return 0;
    *out = (int)v;
    return 1;
}

int main(int argc, char** argv) {
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    if (argc != 2 || strcmp(argv[1], "--tvd-helper-mode") != 0) return 91;

    const char* state_dir = getenv("ALVIDAA_STATE_DIR");
    char log_path[512] = {0};
    char pid_path[512] = {0};
    if (state_dir && state_dir[0]) {
        snprintf(log_path, sizeof(log_path), "%s/mock-helper.log", state_dir);
        snprintf(pid_path, sizeof(pid_path), "%s/mock-helper.pid", state_dir);
    }
    if (pid_path[0]) {
        FILE* pf = fopen(pid_path, "w");
        if (pf) { fprintf(pf, "%ld\n", (long)getpid()); fclose(pf); }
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

    write_str(3, "{\"stage\":\"tvd-helper-ready\",\"capabilities\":[\"app.launch\",\"input.switch\",\"settings.get\",\"settings.set\",\"settings.open_stock\"]}\n");

    int fl6 = fcntl(6, F_GETFL);
    fcntl(6, F_SETFL, fl6 | O_NONBLOCK);
    int fl4 = fcntl(4, F_GETFL);
    fcntl(4, F_SETFL, fl4 | O_NONBLOCK);

    int volume = 42;
    long long resume_at = 0;
    char resume_app[64] = {0};
    char rx[8192];
    size_t rx_len = 0;

    while (!stop) {
        if (resume_at > 0 && mono_ms() >= resume_at) {
            char ev[256];
            snprintf(ev, sizeof(ev),
                     "{\"stage\":\"tvd-helper-event\",\"event\":\"session.resume\",\"params\":{\"reason\":\"app-return\",\"appId\":\"%s\"}}\n",
                     resume_app);
            write_str(3, ev);
            write_str(3, "{\"stage\":\"tvd-helper-event\",\"event\":\"catalog.updated\",\"params\":{\"inputsChanged\":true}}\n");
            resume_at = 0;
            resume_app[0] = '\0';
        }

        struct pollfd pfds[2] = {{4, POLLIN, 0}, {6, POLLIN, 0}};
        int pr = poll(pfds, 2, 25);
        if (pr <= 0) continue;

        if (pfds[0].revents & (POLLIN | POLLHUP)) {
            char b[64];
            ssize_t n = read(4, b, sizeof(b));
            if (n == 0) break;
        }
        if (pfds[1].revents & (POLLIN | POLLHUP)) {
            char b[1024];
            ssize_t n = read(6, b, sizeof(b));
            if (n == 0) break;
            if (n > 0 && rx_len + (size_t)n < sizeof(rx)) {
                memcpy(rx + rx_len, b, (size_t)n);
                rx_len += (size_t)n;
                rx[rx_len] = '\0';
                char* nl = NULL;
                while ((nl = strchr(rx, '\n')) != NULL) {
                    *nl = '\0';
                    int id = 0;
                    char method[64] = {0};
                    if (extract_int(rx, "id", &id) && extract_str(rx, "method", method, sizeof(method))) {
                        char resp[512];
                        if (strcmp(method, "settings.get") == 0) {
                            char key[64] = {0};
                            log_action(log_path, "settings.get");
                            if (extract_str(rx, "key", key, sizeof(key))) {
                                if (strcmp(key, "volume") == 0) {
                                    snprintf(resp, sizeof(resp),
                                             "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":true,\"result\":{\"key\":\"volume\",\"value\":%d,\"min\":0,\"max\":100,\"via\":\"tvd-helper\",\"settings\":{\"volume\":%d}}}\n",
                                             id, volume, volume);
                                } else {
                                    snprintf(resp, sizeof(resp),
                                             "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":true,\"result\":{\"key\":\"%s\",\"value\":null,\"via\":\"tvd-helper\",\"settings\":{\"volume\":%d}}}\n",
                                             id, key, volume);
                                }
                            } else {
                                snprintf(resp, sizeof(resp),
                                         "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":true,\"result\":{\"via\":\"tvd-helper\",\"settings\":{\"volume\":%d}}}\n",
                                         id, volume);
                            }
                            write_str(3, resp);
                        } else if (strcmp(method, "settings.set") == 0) {
                            char key[64] = {0};
                            int val = 0;
                            log_action(log_path, "settings.set");
                            if (extract_str(rx, "key", key, sizeof(key)) && strcmp(key, "volume") == 0 &&
                                extract_int(rx, "value", &val) && val >= 0 && val <= 100) {
                                volume = val;
                                snprintf(resp, sizeof(resp),
                                         "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":true,\"result\":{\"ok\":true,\"key\":\"volume\",\"value\":%d,\"applied\":true,\"via\":\"tvd-helper\"}}\n",
                                         id, volume);
                            } else {
                                snprintf(resp, sizeof(resp),
                                         "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":false,\"error\":\"setting-write-rejected\"}\n",
                                         id);
                            }
                            write_str(3, resp);
                        } else if (strcmp(method, "input.switch") == 0) {
                            char iid[64] = {0};
                            log_action(log_path, "input.switch");
                            if (extract_str(rx, "inputId", iid, sizeof(iid))) {
                                snprintf(resp, sizeof(resp),
                                         "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":true,\"result\":{\"ok\":true,\"inputId\":\"%s\",\"via\":\"tvd-helper\",\"emitsEvents\":true}}\n",
                                         id, iid);
                                write_str(3, resp);
                                snprintf(resp, sizeof(resp),
                                         "{\"stage\":\"tvd-helper-event\",\"event\":\"input.changed\",\"params\":{\"inputId\":\"%s\",\"connected\":true}}\n",
                                         iid);
                                write_str(3, resp);
                            } else {
                                snprintf(resp, sizeof(resp),
                                         "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":false,\"error\":\"invalid-input\"}\n",
                                         id);
                                write_str(3, resp);
                            }
                        } else if (strcmp(method, "app.launch") == 0) {
                            char aid[64] = {0};
                            log_action(log_path, "app.launch");
                            if (extract_str(rx, "appId", aid, sizeof(aid)) && strcmp(aid, "999") != 0) {
                                snprintf(resp, sizeof(resp),
                                         "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":true,\"result\":{\"ok\":true,\"appId\":\"%s\",\"status\":\"launching\",\"via\":\"tvd-helper\"}}\n",
                                         id, aid);
                                write_str(3, resp);
                                strncpy(resume_app, aid, sizeof(resume_app) - 1);
                                resume_at = mono_ms() + 150;
                            } else {
                                snprintf(resp, sizeof(resp),
                                         "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":false,\"error\":\"app-launch-refused\"}\n",
                                         id);
                                write_str(3, resp);
                            }
                        } else if (strcmp(method, "settings.open_stock") == 0) {
                            log_action(log_path, "settings.open_stock");
                            snprintf(resp, sizeof(resp),
                                     "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":true,\"result\":{\"ok\":true,\"status\":\"handoff-requested\",\"via\":\"tvd-helper\"}}\n",
                                     id);
                            write_str(3, resp);
                            stop = 1;
                        } else {
                            snprintf(resp, sizeof(resp),
                                     "{\"stage\":\"tvd-helper-reply\",\"id\":%d,\"ok\":false,\"error\":\"unknown-method\"}\n",
                                     id);
                            write_str(3, resp);
                        }
                    }
                    size_t rest = rx_len - (size_t)(nl - rx + 1);
                    memmove(rx, nl + 1, rest);
                    rx_len = rest;
                    rx[rx_len] = '\0';
                }
            }
        }
    }
    return 0;
}
'''

# C++ unit harness for supervisor/launchers.hpp + fmtv_pipe_host.hpp.
CPP_UNIT_HARNESS = r'''
#include "supervisor/launchers.hpp"
#include "fmtv_pipe_host.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace alvidaa::supervisor;
using namespace alvidaa::fmtv_pipe;

static void write_file(const std::string& p, const std::string& body, mode_t mode) {
    std::ofstream f(p.c_str(), std::ios::binary);
    f << body;
    f.close();
    assert(chmod(p.c_str(), mode) == 0);
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const std::string tmp = argv[1];
    const std::string minimal_exec = argv[2];

    // 1. never_touch_refuses_path checks.
    std::string rule;
    assert(never_touch_refuses_path("/OAD/launcher", &rule) && rule == "ota-staging");
    assert(never_touch_refuses_path("/opt/hisenseUI/bin", &rule) && rule == "rootfs-ro");
    assert(never_touch_refuses_path("/APPS/channelA/hisenseUI/app.js", &rule) && rule == "engine-shell");
    assert(never_touch_refuses_path("/var/tvservice/reset_working", &rule) && rule == "factory-reset-trigger");
    assert(never_touch_refuses_path("/APPS/pkgs/NewUpdatedIPK.txt", &rule) && rule == "ipk-flipper-trigger");
    assert(never_touch_refuses_path("/dev/mmcblk0p20", &rule) && rule == "raw-emmc");
    assert(!never_touch_refuses_path("/APPS/alvidaa/launchers/demo/bin/demo", &rule));

    // 2. Manifest loading: valid, bad sha256, path traversal, symlink escape, reserved id, minProtocol.
    const std::string lroot = tmp + "/launchers";
    assert(mkdir(lroot.c_str(), 0755) == 0);

    // Valid launcher with pinned sha256 + args + description.
    const std::string good_dir = lroot + "/demo";
    assert(mkdir(good_dir.c_str(), 0755) == 0);
    assert(mkdir((good_dir + "/bin").c_str(), 0755) == 0);
    const std::string exec_body = "#!/bin/sh\nexit 0\n";
    write_file(good_dir + "/bin/run", exec_body, 0755);
    const std::string exec_sha = sha256_hex(exec_body);
    write_file(good_dir + "/launcher.json",
               "{\"schema\":1,\"id\":\"demo\",\"name\":\"Demo\",\"description\":\"Test\","
               "\"exec\":\"bin/run\",\"renderer\":\"sdl2\",\"minProtocol\":1,"
               "\"sha256\":\"" + exec_sha + "\",\"args\":[\"--fast\"]}\n",
               0644);
    LauncherManifest m;
    std::string err;
    assert(load_launcher_manifest(lroot, "demo", getuid(), false, m, err, true));
    assert(m.valid && m.id == "demo" && m.renderer == kRendererSdl2 && m.args.size() == 1 && m.args[0] == "--fast");

    // Bad SHA-256 must fail.
    const std::string badsha_dir = lroot + "/badsha";
    assert(mkdir(badsha_dir.c_str(), 0755) == 0);
    write_file(badsha_dir + "/run", exec_body, 0755);
    write_file(badsha_dir + "/launcher.json",
               "{\"id\":\"badsha\",\"name\":\"BadSha\",\"exec\":\"run\",\"renderer\":\"directfb\","
               "\"minProtocol\":1,\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\"}\n",
               0644);
    assert(!load_launcher_manifest(lroot, "badsha", getuid(), false, m, err, true));

    // Path traversal in exec must fail.
    const std::string trav_dir = lroot + "/trav";
    assert(mkdir(trav_dir.c_str(), 0755) == 0);
    write_file(trav_dir + "/launcher.json",
               "{\"id\":\"trav\",\"name\":\"Trav\",\"exec\":\"../demo/bin/run\",\"renderer\":\"directfb\",\"minProtocol\":1}\n",
               0644);
    assert(!load_launcher_manifest(lroot, "trav", getuid(), false, m, err, true));

    // Symlink escape in exec must fail.
    const std::string sym_dir = lroot + "/sym";
    assert(mkdir(sym_dir.c_str(), 0755) == 0);
    assert(symlink((good_dir + "/bin/run").c_str(), (sym_dir + "/run").c_str()) == 0);
    write_file(sym_dir + "/launcher.json",
               "{\"id\":\"sym\",\"name\":\"Sym\",\"exec\":\"run\",\"renderer\":\"directfb\",\"minProtocol\":1}\n",
               0644);
    assert(!load_launcher_manifest(lroot, "sym", getuid(), false, m, err, true));

    // Incompatible minProtocol must fail.
    const std::string proto_dir = lroot + "/future";
    assert(mkdir(proto_dir.c_str(), 0755) == 0);
    write_file(proto_dir + "/run", exec_body, 0755);
    write_file(proto_dir + "/launcher.json",
               "{\"id\":\"future\",\"name\":\"Future\",\"exec\":\"run\",\"renderer\":\"directfb\",\"minProtocol\":99}\n",
               0644);
    assert(!load_launcher_manifest(lroot, "future", getuid(), false, m, err, true));

    // Reserved id "default" rejected as external launcher.
    assert(!load_launcher_manifest(lroot, "default", getuid(), false, m, err, true));

    // scan_launchers_dir returns built-in + 1 valid external, and counts 4 refused.
    size_t refused = 0;
    std::vector<LauncherManifest> scanned = scan_launchers_dir(lroot, "/tmp/ui", getuid(), false, &refused);
    assert(scanned.size() == 2);
    assert(scanned[0].id == "default" && scanned[0].builtin);
    assert(scanned[1].id == "demo" && !scanned[1].builtin);
    assert(refused == 4);

    // 3. active_launcher persistence preserves existing keys in alvidaa-prefs.json.
    const std::string sdir = tmp + "/state";
    assert(mkdir(sdir.c_str(), 0700) == 0);
    write_file(sdir + "/alvidaa-prefs.json", "{\"alvidaa_theme\":\"tvos\",\"alvidaa_clock_12h\":true}", 0600);
    assert(read_active_launcher(sdir, getuid(), false) == "default");
    assert(write_active_launcher(sdir, "demo", getuid(), false));
    assert(read_active_launcher(sdir, getuid(), false) == "demo");
    picojson::object prefs = read_prefs_object(sdir, getuid(), false);
    assert(prefs["alvidaa_theme"].get<std::string>() == "tvos");
    assert(prefs["alvidaa_clock_12h"].get<bool>() == true);
    assert(prefs["active_launcher"].get<std::string>() == "demo");

    // 4. FmtvPipeHost round-trip with minimal-exec: init -> frame -> keys -> actions.
    FmtvPipeHost host;
    int frame_count = 0;
    std::string last_action_method;
    std::string last_action_target;
    PipeCallbacks cb;
    cb.on_frame = [&](const std::vector<unsigned char>& fmtv2, uint32_t rev, uint32_t cmds) {
        assert(fmtv2.size() > 16);
        assert(std::memcmp(fmtv2.data(), "FMTV2", 5) == 0);
        assert(rev >= 1 && cmds >= 4);
        ++frame_count;
    };
    cb.on_action = [&](const std::string& method, const picojson::object& params) {
        last_action_method = method;
        picojson::object::const_iterator it = params.find("appId");
        if (it != params.end()) last_action_target = it->second.get<std::string>();
        it = params.find("inputId");
        if (it != params.end()) last_action_target = it->second.get<std::string>();
        it = params.find("id");
        if (it != params.end()) last_action_target = it->second.get<std::string>();
    };
    cb.on_error = [&](const std::string& e) {
        std::cerr << "fmtv-pipe error: " << e << "\n";
        assert(false);
    };
    host.set_callbacks(cb);

    std::vector<std::string> env_strs;
    const char* path_env = std::getenv("PATH");
    env_strs.push_back(std::string("PATH=") + (path_env ? path_env : "/usr/bin:/bin"));
    assert(host.start(minimal_exec, std::vector<std::string>(), env_strs, err));

    picojson::object cat_obj, settings_obj;
    picojson::array apps_arr, inputs_arr, launchers_arr;
    {
        picojson::object a1; a1["id"] = picojson::value(std::string("42")); a1["name"] = picojson::value(std::string("Plex"));
        picojson::object a2; a2["id"] = picojson::value(std::string("native_starter")); a2["name"] = picojson::value(std::string("Starter"));
        apps_arr.push_back(picojson::value(a1));
        apps_arr.push_back(picojson::value(a2));
    }
    {
        picojson::object i1; i1["id"] = picojson::value(std::string("hdmi1")); i1["name"] = picojson::value(std::string("HDMI 1")); i1["connected"] = picojson::value(true);
        inputs_arr.push_back(picojson::value(i1));
    }
    cat_obj["apps"] = picojson::value(apps_arr);
    cat_obj["inputs"] = picojson::value(inputs_arr);
    assert(host.send_init("minimal-exec", cat_obj, inputs_arr, launchers_arr, settings_obj));

    auto drain_until = [&](int want_frames, const std::string& want_action) {
        for (int i = 0; i < 60; ++i) {
            if (frame_count >= want_frames && (want_action.empty() || last_action_method == want_action)) return;
            struct pollfd p = {host.stdout_fd(), POLLIN, 0};
            if (poll(&p, 1, 50) > 0) host.handle_stdout_readable();
        }
    };
    drain_until(1, "");
    assert(frame_count >= 1);

    // Navigate down to second app ("native_starter") and select -> app.launch.
    assert(host.send_key("down", "tap"));
    drain_until(2, "");
    assert(host.send_key("select", "tap"));
    drain_until(3, "app.launch");
    assert(last_action_method == "app.launch" && last_action_target == "native_starter");

    // Switch to Inputs tab (right) and select -> input.switch.
    last_action_method.clear();
    assert(host.send_key("right", "tap"));
    drain_until(4, "");
    assert(host.send_key("select", "tap"));
    drain_until(5, "input.switch");
    assert(last_action_method == "input.switch" && last_action_target == "hdmi1");

    // Back -> launcher.select("default").
    last_action_method.clear();
    assert(host.send_key("back", "tap"));
    drain_until(6, "launcher.select");
    assert(last_action_method == "launcher.select" && last_action_target == "default");

    host.stop();
    std::cout << "CPP_UNIT_OK\n";
    return 0;
}
'''


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


class TvdSocketClient:
    """Minimal Python client for alvidaa-tvd.sock JSON-RPC v1 tests."""

    def __init__(self, sock_path: Path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(5.0)
        self.sock.connect(str(sock_path))
        self.rx = b""
        self.events: list[dict] = []
        self.next_id = 1

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass

    def _read_line(self, timeout: float = 5.0) -> dict:
        self.sock.settimeout(timeout)
        while b"\n" not in self.rx:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise EOFError("tvd socket closed")
            self.rx += chunk
        line, self.rx = self.rx.split(b"\n", 1)
        return json.loads(line.decode("utf-8"))

    def call(self, method: str, params: dict | None = None, timeout: float = 5.0) -> dict:
        rid = self.next_id
        self.next_id += 1
        req = {"jsonrpc": "2.0", "id": rid, "method": method, "params": params or {}}
        self.sock.sendall((json.dumps(req) + "\n").encode("utf-8"))
        while True:
            msg = self._read_line(timeout=timeout)
            if "event" in msg and "id" not in msg:
                self.events.append(msg)
                continue
            if msg.get("id") == rid:
                return msg

    def wait_event(self, event_name: str, timeout: float = 3.0) -> dict:
        for i, ev in enumerate(self.events):
            if ev.get("event") == event_name:
                return self.events.pop(i)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            msg = self._read_line(timeout=max(0.1, deadline - time.monotonic()))
            if msg.get("event") == event_name:
                return msg
            if "event" in msg:
                self.events.append(msg)
        raise TimeoutError(f"timed out waiting for event {event_name!r}")


class SupervisorHarness:
    """Runs compiled alvidaa-supervisor with fake stock UI and isolated dirs."""

    def __init__(self, tmp: Path, sup_bin: Path, stock_bin: Path, ui_bin: Path):
        self.tmp = tmp
        self.sup_bin = sup_bin
        self.stock_bin = stock_bin
        self.ui_bin = ui_bin
        self.assets = tmp / "assets"
        self.state = tmp / "state"
        self.boot_state = tmp / "boot_state"
        self.runtime = tmp / "runtime"
        self.launchers = tmp / "launchers"
        self.app_root = tmp / "app_root"
        for d in (self.assets, self.state, self.boot_state, self.runtime, self.launchers, self.app_root):
            d.mkdir(parents=True, exist_ok=True)
        os.chmod(self.state, 0o700)
        os.chmod(self.boot_state, 0o700)

        (self.assets / "catalog.json").write_text(
            json.dumps({
                "apps": [{"id": "42", "name": "Plex"}, {"id": "native_starter", "name": "Native Starter"}],
                "inputs": [{"id": "hdmi1", "name": "HDMI 1", "connected": True}],
            }),
            encoding="utf-8",
        )
        self.startgui = tmp / "startgui.sh"
        self.startgui.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
        self.startgui.chmod(0o755)
        self.boot_id = tmp / "boot_id"
        self.boot_id.write_text("test-boot-id-1234\n", encoding="utf-8")
        self.mountinfo = tmp / "mountinfo"
        self.mountinfo.write_text("", encoding="utf-8")
        self.sim_mount = tmp / "sim_mount"
        self.stop_file = tmp / "stop.flag"
        self.pid_file = tmp / "sup.pid"
        self.tvd_sock = self.runtime / "alvidaa-tvd.sock"
        self.events: list[dict] = []
        self._lock = threading.Lock()
        self.stock_proc: subprocess.Popen | None = None
        self.sup_proc: subprocess.Popen | None = None
        self._reader: threading.Thread | None = None

    def start(self, first_frame_timeout_ms: int = 4000, tvd_helper: Path | str | None = None) -> None:
        self.stock_proc = subprocess.Popen([str(self.stock_bin)])
        cmd = [
            str(self.sup_bin),
            "--run",
            "--ui", str(self.ui_bin),
            "--assets", str(self.assets),
            "--state", str(self.state),
            "--launchers-dir", str(self.launchers),
            "--tvd-socket", str(self.tvd_sock),
            "--boot-state", str(self.boot_state),
            "--runtime-dir", str(self.runtime),
            "--stop-file", str(self.stop_file),
            "--pid-file", str(self.pid_file),
            "--first-frame-timeout-ms", str(first_frame_timeout_ms),
            "--heartbeat-ms", "200",
            "--catalog-refresh-ms", "5000",
            "--stock-wait-explicit-ms", "150",
            "--stock-wait-total-ms", "400",
            "--test-boot-id", str(self.boot_id),
            "--test-mountinfo", str(self.mountinfo),
            "--test-startgui", str(self.startgui),
            "--test-hisense-exe", str(self.stock_bin),
            "--test-sim-mount", str(self.sim_mount),
            "--test-app-root", str(self.app_root),
            "--test-relaxed",
        ]
        if tvd_helper is not None:
            cmd.extend(["--tvd-helper", str(tvd_helper)])
        self.sup_proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

        def read_loop():
            assert self.sup_proc and self.sup_proc.stdout
            for line in self.sup_proc.stdout:
                line = line.strip()
                if not line:
                    continue
                try:
                    ev = json.loads(line)
                except ValueError:
                    continue
                with self._lock:
                    self.events.append(ev)

        self._reader = threading.Thread(target=read_loop, daemon=True)
        self._reader.start()

    def wait_stage(self, stage: str, predicate=None, timeout: float = 8.0) -> dict:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            with self._lock:
                for ev in self.events:
                    if ev.get("stage") == stage and (predicate is None or predicate(ev)):
                        return ev
            time.sleep(0.05)
        with self._lock:
            seen = [e.get("stage") for e in self.events]
        raise TimeoutError(f"timed out waiting for stage={stage!r}; seen={seen}")

    def stop(self) -> None:
        self.stop_file.write_text("stop\n", encoding="utf-8")
        if self.sup_proc:
            try:
                self.sup_proc.wait(timeout=8)
            except subprocess.TimeoutExpired:
                self.sup_proc.kill()
                self.sup_proc.wait()
        if self._reader:
            self._reader.join(timeout=2)
        if self.sup_proc:
            if self.sup_proc.stdout:
                self.sup_proc.stdout.close()
            if self.sup_proc.stderr:
                self.sup_proc.stderr.close()
        if self.stock_proc and self.stock_proc.poll() is None:
            self.stock_proc.terminate()
            try:
                self.stock_proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.stock_proc.kill()
                self.stock_proc.wait()


class ExecutableLauncherLayerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.build_tmp = Path(tempfile.mkdtemp(prefix="alvidaa-exec-launcher-"))
        cls.sup_bin = cls.build_tmp / "alvidaa-supervisor"
        cls.stock_bin = cls.build_tmp / "fake_stock"
        cls.ui_bin = cls.build_tmp / "mock_builtin_ui"
        cls.helper_bin = cls.build_tmp / "mock_tvd_helper"
        cls.unit_bin = cls.build_tmp / "cpp_unit_harness"
        cls.starter_pkg = cls.build_tmp / "starter-pkg"

        cxx = os.environ.get("CXX", "c++")
        cc = os.environ.get("CC", "cc")

        subprocess.run(
            [cxx, "-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror",
             str(HERE / "supervisor" / "supervisor_main.cpp"), "-o", str(cls.sup_bin)],
            check=True,
        )

        stock_c = cls.build_tmp / "fake_stock.c"
        stock_c.write_text(FAKE_STOCK_C, encoding="utf-8")
        subprocess.run([cc, "-O1", str(stock_c), "-o", str(cls.stock_bin)], check=True)

        ui_c = cls.build_tmp / "mock_builtin_ui.c"
        ui_c.write_text(MOCK_BUILTIN_UI_C, encoding="utf-8")
        subprocess.run([cc, "-O1", str(ui_c), "-o", str(cls.ui_bin)], check=True)

        helper_c = cls.build_tmp / "mock_tvd_helper.c"
        helper_c.write_text(MOCK_TVD_HELPER_C, encoding="utf-8")
        subprocess.run([cc, "-O1", "-Wall", "-Wextra", "-Werror", str(helper_c), "-o", str(cls.helper_bin)], check=True)

        unit_cpp = cls.build_tmp / "unit.cpp"
        unit_cpp.write_text(CPP_UNIT_HARNESS, encoding="utf-8")
        subprocess.run(
            [cxx, "-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror",
             "-I", str(HERE), str(unit_cpp), "-o", str(cls.unit_bin)],
            check=True,
        )

        # Build the reference launcher-starter package via its real build.py script.
        subprocess.run(
            [sys.executable, str(HERE / "examples" / "launcher-starter" / "build.py"),
             "--cxx", cxx, "--output", str(cls.starter_pkg)],
            check=True,
            stdout=subprocess.DEVNULL,
        )

    @classmethod
    def tearDownClass(cls) -> None:
        shutil.rmtree(cls.build_tmp, ignore_errors=True)

    def _stage_minimal_exec(self, launchers_dir: Path) -> None:
        src = HERE / "launchers" / "minimal-exec"
        dst = launchers_dir / "minimal-exec"
        shutil.copytree(src, dst)
        (dst / "bin" / "minimal-exec").chmod(0o755)

    def _stage_starter(self, launchers_dir: Path) -> None:
        dst = launchers_dir / "launcher-starter"
        shutil.copytree(self.starter_pkg, dst)
        (dst / "bin" / "launcher-starter").chmod(0o755)

    def test_cpp_manifest_security_prefs_and_fmtv_pipe_roundtrip(self) -> None:
        with tempfile.TemporaryDirectory(prefix="alvidaa-cpp-unit-") as td:
            res = subprocess.run(
                [str(self.unit_bin), td, str(HERE / "launchers" / "minimal-exec" / "bin" / "minimal-exec")],
                capture_output=True,
                text=True,
                check=True,
            )
            self.assertIn("CPP_UNIT_OK", res.stdout)

    def test_tvd_rpc_and_live_launcher_swap(self) -> None:
        with tempfile.TemporaryDirectory(prefix="alvidaa-swap-") as td:
            h = SupervisorHarness(Path(td), self.sup_bin, self.stock_bin, self.ui_bin)
            self._stage_starter(h.launchers)
            self._stage_minimal_exec(h.launchers)
            try:
                h.start()
                h.wait_stage("tvd-socket", lambda e: e.get("available") is True)
                h.wait_stage("first-frame")

                client = TvdSocketClient(h.tvd_sock)
                try:
                    # Query round-trips.
                    hello = client.call("hello", {"launcherId": "probe", "protocolVersion": 1})
                    self.assertEqual(hello["result"]["protocolVersion"], 1)
                    self.assertEqual(hello["result"]["activeLauncher"], "default")
                    self.assertIn("launcher.select", hello["result"]["capabilities"])

                    cat = client.call("catalog.list")
                    self.assertTrue(any(a["id"] == "42" for a in cat["result"]["apps"]))

                    ins = client.call("inputs.list")
                    self.assertTrue(any(i["id"] == "hdmi1" for i in ins["result"]["inputs"]))

                    ll = client.call("launchers.list")
                    ids = {x["id"] for x in ll["result"]["launchers"]}
                    self.assertEqual(ids, {"default", "launcher-starter", "minimal-exec"})
                    self.assertEqual(ll["result"]["active"], "default")

                    # Settings set/get round-trip.
                    ss = client.call("settings.set", {"key": "alvidaa_clock_12h", "value": True})
                    self.assertTrue(ss["result"]["ok"])
                    sg = client.call("settings.get", {"key": "alvidaa_clock_12h"})
                    self.assertIs(sg["result"]["value"], True)

                    # Input switch broadcasts input.changed event.
                    isw = client.call("input.switch", {"inputId": "hdmi1"})
                    self.assertTrue(isw["result"]["ok"])
                    ev = client.wait_event("input.changed")
                    self.assertEqual(ev["params"]["inputId"], "hdmi1")

                    # App launch broadcasts session.suspend event.
                    al = client.call("app.launch", {"appId": "42"})
                    self.assertTrue(al["result"]["ok"])
                    sev = client.wait_event("session.suspend")
                    self.assertEqual(sev["params"]["reason"], "app-launch")
                    self.assertEqual(sev["params"]["appId"], "42")

                    # Reject unknown launcher cleanly.
                    bad_sel = client.call("launcher.select", {"id": "nonexistent"})
                    self.assertIn("error", bad_sel)

                    # Live swap: default -> launcher-starter (directfb mode).
                    sel1 = client.call("launcher.select", {"id": "launcher-starter"})
                    self.assertTrue(sel1["result"]["ok"])
                    self.assertTrue(sel1["result"]["swapPending"])
                    h.wait_stage("launcher-swapped", lambda e: e.get("to") == "launcher-starter")
                    h.wait_stage("launcher-selected", lambda e: e.get("id") == "launcher-starter")
                    # Verify launcher-starter connected and signaled first-frame.
                    deadline = time.monotonic() + 5.0
                    while time.monotonic() < deadline:
                        ll2 = client.call("launchers.list")
                        if ll2["result"]["active"] == "launcher-starter":
                            break
                        time.sleep(0.05)
                    self.assertEqual(client.call("launchers.list")["result"]["active"], "launcher-starter")

                    # Live swap: launcher-starter -> minimal-exec (fmtv-pipe mode).
                    sel2 = client.call("launcher.select", {"id": "minimal-exec"})
                    self.assertTrue(sel2["result"]["ok"])
                    h.wait_stage("launcher-swapped", lambda e: e.get("to") == "minimal-exec")
                    frame_ev = h.wait_stage("fmtv-pipe-frame", lambda e: e.get("launcherId") == "minimal-exec")
                    self.assertGreater(frame_ev["commands"], 4)
                    self.assertGreater(frame_ev["bytes"], 64)

                    # Live swap back to built-in default.
                    sel3 = client.call("launcher.select", {"id": "default"})
                    self.assertTrue(sel3["result"]["ok"])
                    h.wait_stage("launcher-swapped", lambda e: e.get("to") == "default")
                    prefs = json.loads((h.state / "alvidaa-prefs.json").read_text(encoding="utf-8"))
                    self.assertEqual(prefs["active_launcher"], "default")
                finally:
                    client.close()
            finally:
                h.stop()

    def test_crashing_launcher_falls_back_automatically_to_default(self) -> None:
        with tempfile.TemporaryDirectory(prefix="alvidaa-crash-fb-") as td:
            h = SupervisorHarness(Path(td), self.sup_bin, self.stock_bin, self.ui_bin)
            crash_dir = h.launchers / "crasher"
            crash_dir.mkdir(parents=True)
            exe = crash_dir / "run"
            exe.write_text("#!/bin/sh\nexit 139\n", encoding="utf-8")
            exe.chmod(0o755)
            (crash_dir / "launcher.json").write_text(
                json.dumps({
                    "schema": 1,
                    "id": "crasher",
                    "name": "Crashing Launcher",
                    "exec": "run",
                    "renderer": "directfb",
                    "minProtocol": 1,
                }),
                encoding="utf-8",
            )
            (h.state / "alvidaa-prefs.json").write_text(
                json.dumps({"active_launcher": "crasher"}),
                encoding="utf-8",
            )
            os.chmod(h.state / "alvidaa-prefs.json", 0o600)
            try:
                h.start(first_frame_timeout_ms=2000)
                fb = h.wait_stage("launcher-fallback", lambda e: e.get("failedLauncher") == "crasher")
                self.assertEqual(fb["fallbackTo"], "default")
                h.wait_stage("launcher-selected", lambda e: e.get("id") == "default")
                h.wait_stage("first-frame")

                # Verify diagnostic fallback record written in both boot_state and runtime_dir.
                rec = json.loads((h.boot_state / "launcher-fallback.json").read_text(encoding="utf-8"))
                self.assertEqual(rec["failedLauncher"], "crasher")
                self.assertEqual(rec["fallbackTo"], "default")
                self.assertTrue((h.runtime / "launcher-fallback.json").is_file())
                prefs = json.loads((h.state / "alvidaa-prefs.json").read_text(encoding="utf-8"))
                self.assertEqual(prefs["active_launcher"], "default")
            finally:
                h.stop()

    def test_first_frame_timeout_falls_back_automatically_to_default(self) -> None:
        with tempfile.TemporaryDirectory(prefix="alvidaa-hang-fb-") as td:
            h = SupervisorHarness(Path(td), self.sup_bin, self.stock_bin, self.ui_bin)
            hang_dir = h.launchers / "hanger"
            hang_dir.mkdir(parents=True)
            exe = hang_dir / "run"
            exe.write_text("#!/bin/sh\nsleep 30\n", encoding="utf-8")
            exe.chmod(0o755)
            (hang_dir / "launcher.json").write_text(
                json.dumps({
                    "schema": 1,
                    "id": "hanger",
                    "name": "Hanging Launcher",
                    "exec": "run",
                    "renderer": "directfb",
                    "minProtocol": 1,
                }),
                encoding="utf-8",
            )
            (h.state / "alvidaa-prefs.json").write_text(
                json.dumps({"active_launcher": "hanger"}),
                encoding="utf-8",
            )
            os.chmod(h.state / "alvidaa-prefs.json", 0o600)
            try:
                h.start(first_frame_timeout_ms=800)
                fb = h.wait_stage("launcher-fallback", lambda e: e.get("failedLauncher") == "hanger")
                self.assertEqual(fb["reason"], "first-frame-timeout")
                self.assertEqual(fb["fallbackTo"], "default")
                h.wait_stage("launcher-selected", lambda e: e.get("id") == "default")
                h.wait_stage("first-frame")
            finally:
                h.stop()

    def test_tampered_sha256_launcher_falls_back_before_exec(self) -> None:
        with tempfile.TemporaryDirectory(prefix="alvidaa-sha-fb-") as td:
            h = SupervisorHarness(Path(td), self.sup_bin, self.stock_bin, self.ui_bin)
            self._stage_starter(h.launchers)
            # Tamper with launcher.json sha256.
            mpath = h.launchers / "launcher-starter" / "launcher.json"
            doc = json.loads(mpath.read_text(encoding="utf-8"))
            doc["sha256"] = "f" * 64
            mpath.write_text(json.dumps(doc), encoding="utf-8")
            (h.state / "alvidaa-prefs.json").write_text(
                json.dumps({"active_launcher": "launcher-starter"}),
                encoding="utf-8",
            )
            os.chmod(h.state / "alvidaa-prefs.json", 0o600)
            try:
                h.start()
                fb = h.wait_stage("launcher-fallback", lambda e: e.get("failedLauncher") == "launcher-starter")
                self.assertIn("sha256", fb["reason"])
                h.wait_stage("launcher-selected", lambda e: e.get("id") == "default")
                h.wait_stage("first-frame")
            finally:
                h.stop()

    def test_launcher_starter_smoke_against_emulator_tvd_socket(self) -> None:
        """Prove C++ starter SDK and Node emulator/tvd-socket.cjs speak identical protocol v1."""
        script = r'''
const path = require('node:path');
const fs = require('node:fs');
const os = require('node:os');
const {execFile} = require('node:child_process');
const {promisify} = require('node:util');
const execFileAsync = promisify(execFile);
const {TvdSocketServer, EmulatorFmtvPipeHost} = require(process.argv[1]);
const starterBin = process.argv[2];
const minimalExec = process.argv[3];

(async () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'alvidaa-emu-tvd-'));
  const sock = path.join(dir, 'tvd.sock');
  let launched = null;
  const srv = new TvdSocketServer({
    socketPath: sock,
    handlers: {
      'frame.ready': () => ({ok: true}),
      'catalog.list': () => ({apps: [{id: '42', name: 'Plex'}], revision: 1}),
      'inputs.list': () => ({inputs: [{id: 'hdmi1', name: 'HDMI 1', connected: true}], activeInput: 'hdmi1'}),
      'launchers.list': () => ({active: 'launcher-starter', launchers: [{id: 'default', builtin: true}]}),
      'app.launch': ({appId}) => { launched = appId; return {ok: true, appId}; },
    },
  });
  await srv.start();
  try {
    const {stdout: out} = await execFileAsync(starterBin, ['--tvd-socket', sock, '--launch', '42', '--smoke'], {encoding: 'utf8'});
    if (!out.includes('"stage":"first-frame"') || launched !== '42') {
      throw new Error('unexpected starter output: ' + out);
    }
    const pipe = new EmulatorFmtvPipeHost({execPath: minimalExec});
    const gotFrame = new Promise((resolve, reject) => {
      pipe.once('frame', f => resolve(f));
      pipe.once('error', reject);
    });
    pipe.start({launcherId: 'minimal-exec', catalog: {apps: [{id: '42', name: 'Plex'}]}, inputs: [], launchers: [], settings: {}});
    const frame = await gotFrame;
    if (!frame.commands || frame.commands.length < 4) throw new Error('missing frame commands');
    await pipe.stop();
    console.log('EMU_TVD_PARITY_OK');
  } finally {
    await srv.close();
    fs.rmSync(dir, {recursive: true, force: true});
  }
})().catch(e => { console.error(e); process.exit(1); });
'''
        res = subprocess.run(
            [
                "node", "-e", script,
                str(HERE / "emulator" / "tvd-socket.cjs"),
                str(self.starter_pkg / "bin" / "launcher-starter"),
                str(HERE / "launchers" / "minimal-exec" / "bin" / "minimal-exec"),
            ],
            capture_output=True,
            text=True,
            check=True,
        )
        self.assertIn("EMU_TVD_PARITY_OK", res.stdout)

    def test_tvd_helper_forwarding_events_and_stock_handoff(self) -> None:
        """Verify alvidaa-tvd.sock forwards actions through headless UID-311 helper and pushes real events back."""
        with tempfile.TemporaryDirectory(prefix="alvidaa-tvd-helper-") as td:
            td_path = Path(td)
            h = SupervisorHarness(td_path, self.sup_bin, self.stock_bin, self.ui_bin)
            helper_log = h.state / "mock-helper.log"
            helper_pid_file = h.state / "mock-helper.pid"
            self._stage_starter(h.launchers)
            self._stage_minimal_exec(h.launchers)
            # Start directly on external launcher-starter so the headless helper spawns immediately.
            (h.state / "alvidaa-prefs.json").write_text(
                json.dumps({"active_launcher": "launcher-starter", "alvidaa_clock_12h": False}),
                encoding="utf-8",
            )
            os.chmod(h.state / "alvidaa-prefs.json", 0o600)
            try:
                h.start(tvd_helper=self.helper_bin)
                h.wait_stage("tvd-socket", lambda e: e.get("available") is True)
                h.wait_stage("launcher-selected", lambda e: e.get("id") == "launcher-starter")
                h.wait_stage("tvd-helper", lambda e: e.get("available") is True)
                h.wait_stage("first-frame")

                first_helper_pid = int(helper_pid_file.read_text(encoding="utf-8").strip())
                client = TvdSocketClient(h.tvd_sock)
                try:
                    # 1. settings.get forwards TV hardware settings to helper and merges launcher prefs.
                    sg = client.call("settings.get", {"key": "volume"})
                    self.assertEqual(sg["result"]["value"], 42)
                    self.assertEqual(sg["result"]["via"], "tvd-helper")
                    self.assertEqual(sg["result"]["min"], 0)
                    self.assertEqual(sg["result"]["max"], 100)

                    # 2. settings.set forwards TV settings to helper and enforces rejection on invalid values.
                    ss = client.call("settings.set", {"key": "volume", "value": 55})
                    self.assertTrue(ss["result"]["ok"])
                    self.assertTrue(ss["result"]["applied"])
                    self.assertEqual(ss["result"]["via"], "tvd-helper")

                    sg2 = client.call("settings.get", {"key": "volume"})
                    self.assertEqual(sg2["result"]["value"], 55)

                    bad_ss = client.call("settings.set", {"key": "volume", "value": 999})
                    self.assertIn("error", bad_ss)

                    # Launcher preference (alvidaa_*) persists locally and merges into settings.get({}).
                    ps = client.call("settings.set", {"key": "alvidaa_clock_12h", "value": True})
                    self.assertTrue(ps["result"]["ok"])
                    all_s = client.call("settings.get")
                    self.assertIs(all_s["result"]["settings"]["alvidaa_clock_12h"], True)
                    self.assertEqual(all_s["result"]["settings"]["volume"], 55)

                    # 3. input.switch forwards to helper and pushes real input.changed back.
                    isw = client.call("input.switch", {"inputId": "hdmi2"})
                    self.assertTrue(isw["result"]["ok"])
                    self.assertEqual(isw["result"]["via"], "tvd-helper")
                    ic = client.wait_event("input.changed")
                    self.assertEqual(ic["params"]["inputId"], "hdmi2")
                    self.assertIs(ic["params"]["connected"], True)

                    # 4. app.launch refusal broadcasts session.resume(app-launch-refused) and returns error.
                    ref = client.call("app.launch", {"appId": "999"})
                    self.assertIn("error", ref)
                    _ = client.wait_event("session.suspend")
                    ref_res = client.wait_event("session.resume")
                    self.assertEqual(ref_res["params"]["reason"], "app-launch-refused")
                    self.assertEqual(ref_res["params"]["appId"], "999")

                    # 5. app.launch success forwards to helper, suspends launcher, and receives
                    #    real async session.resume + catalog.updated when vendor app exits!
                    al = client.call("app.launch", {"appId": "42"})
                    self.assertTrue(al["result"]["ok"])
                    self.assertEqual(al["result"]["via"], "tvd-helper")
                    self.assertEqual(al["result"]["status"], "launching")
                    susp = client.wait_event("session.suspend")
                    self.assertEqual(susp["params"]["reason"], "app-launch")
                    self.assertEqual(susp["params"]["appId"], "42")
                    res = client.wait_event("session.resume", timeout=3.0)
                    self.assertEqual(res["params"]["reason"], "app-return")
                    self.assertEqual(res["params"]["appId"], "42")
                    cat_ev = client.wait_event("catalog.updated", timeout=3.0)
                    self.assertIs(cat_ev["params"]["inputsChanged"], True)

                    # 6. Swapping back to default built-in stops the headless helper cleanly.
                    sel_def = client.call("launcher.select", {"id": "default"})
                    self.assertTrue(sel_def["result"]["ok"])
                    h.wait_stage("launcher-swapped", lambda e: e.get("to") == "default")
                    h.wait_stage("launcher-selected", lambda e: e.get("id") == "default")
                    deadline = time.monotonic() + 3.0
                    helper_gone = False
                    while time.monotonic() < deadline:
                        try:
                            os.kill(first_helper_pid, 0)
                        except ProcessLookupError:
                            helper_gone = True
                            break
                        time.sleep(0.05)
                    self.assertTrue(helper_gone, "headless tvd helper should be stopped when returning to default UI")

                    # 7. Swap back to launcher-starter and verify settings.open_stock forwards to helper.
                    sel_ext = client.call("launcher.select", {"id": "launcher-starter"})
                    self.assertTrue(sel_ext["result"]["ok"])
                    h.wait_stage("launcher-swapped", lambda e: e.get("to") == "launcher-starter")
                    h.wait_stage("launcher-selected", lambda e: e.get("id") == "launcher-starter")

                    # Wait briefly for new helper instance readiness, then invoke settings.open_stock.
                    st_res = client.call("settings.open_stock")
                    self.assertTrue(st_res["result"]["ok"])
                    self.assertEqual(st_res["result"]["via"], "tvd-helper")
                    h.wait_stage("stock-settings-handoff")

                    actions_seen = helper_log.read_text(encoding="utf-8").splitlines()
                    for expected in ("settings.get", "settings.set", "input.switch", "app.launch", "settings.open_stock"):
                        self.assertIn(expected, actions_seen)
                finally:
                    client.close()
            finally:
                h.stop()

    def test_builtin_ui_home_settings_launcher_swap_request_and_fallback(self) -> None:
        """Verify launchers.json snapshot + FD 3 launcher-swap-request from built-in UI (and fallback on bad target)."""
        with tempfile.TemporaryDirectory(prefix="alvidaa-ui-swap-") as td:
            h = SupervisorHarness(Path(td), self.sup_bin, self.stock_bin, self.ui_bin)
            self._stage_starter(h.launchers)
            self._stage_minimal_exec(h.launchers)
            try:
                h.start(tvd_helper="none")
                h.wait_stage("tvd-socket", lambda e: e.get("available") is True)
                h.wait_stage("first-frame")

                # Supervisor must publish state/launchers.json for built-in alvidaa-ui Home settings.
                snap_path = h.state / "launchers.json"
                self.assertTrue(snap_path.is_file())
                snap = json.loads(snap_path.read_text(encoding="utf-8"))
                self.assertEqual(snap["active"], "default")
                ids = {item["id"] for item in snap["launchers"]}
                self.assertEqual(ids, {"default", "launcher-starter", "minimal-exec"})
                default_item = [item for item in snap["launchers"] if item["id"] == "default"][0]
                self.assertEqual(default_item["name"], "Built-in (Alvidaa)")

                # Built-in UI emits launcher-swap-request("minimal-exec") on FD 3 -> live swap!
                (h.state / "swap-trigger.txt").write_text("minimal-exec\n", encoding="utf-8")
                h.wait_stage("launcher-swapped", lambda e: e.get("to") == "minimal-exec")
                h.wait_stage("fmtv-pipe-frame", lambda e: e.get("launcherId") == "minimal-exec")
                prefs = json.loads((h.state / "alvidaa-prefs.json").read_text(encoding="utf-8"))
                self.assertEqual(prefs["active_launcher"], "minimal-exec")

                # Swap back to built-in default via tvd socket.
                client = TvdSocketClient(h.tvd_sock)
                try:
                    self.assertTrue(client.call("launcher.select", {"id": "default"})["result"]["ok"])
                finally:
                    client.close()
                h.wait_stage("launcher-swapped", lambda e: e.get("to") == "default")
                # Wait until built-in UI finishes startup on the new pass before triggering fallback.
                deadline = time.monotonic() + 5.0
                while time.monotonic() < deadline:
                    snap2 = json.loads(snap_path.read_text(encoding="utf-8"))
                    if snap2["active"] == "default":
                        break
                    time.sleep(0.05)
                time.sleep(0.3)

                # Built-in UI requests swap to a nonexistent/invalid launcher -> supervisor falls back to default!
                (h.state / "swap-trigger.txt").write_text("nonexistent-exec\n", encoding="utf-8")
                fb = h.wait_stage("launcher-fallback", lambda e: e.get("failedLauncher") == "nonexistent-exec")
                self.assertEqual(fb["fallbackTo"], "default")
                rec = json.loads((h.boot_state / "launcher-fallback.json").read_text(encoding="utf-8"))
                self.assertEqual(rec["failedLauncher"], "nonexistent-exec")
                self.assertEqual(rec["fallbackTo"], "default")
                prefs2 = json.loads((h.state / "alvidaa-prefs.json").read_text(encoding="utf-8"))
                self.assertEqual(prefs2["active_launcher"], "default")
            finally:
                h.stop()


if __name__ == "__main__":
    unittest.main()
