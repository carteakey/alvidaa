// SPDX-License-Identifier: MIT
// Reference standalone executable launcher for Lane 4 (directfb / sdl2 mode).
//
// Demonstrates integrating a custom native launcher binary with alvidaa-tvd.sock
// using the single-header SDK (../../sdk/alvidaa_tvd_client.hpp) in ~50 lines
// of core logic, without linking vendor APM or Model-RPC libraries.

#include "../../sdk/alvidaa_tvd_client.hpp"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int) {
    g_stop = 1;
}

int main(int argc, char** argv) {
    std::signal(SIGTERM, on_signal);
    std::signal(SIGINT, on_signal);
    std::signal(SIGPIPE, SIG_IGN);

    std::string sock_path;
    std::string launch_app_id;
    std::string select_launcher_id;
    bool exit_after_smoke = false;
    bool suspended = false;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--tvd-socket") == 0 && i + 1 < argc) {
            sock_path = argv[++i];
        } else if (std::strcmp(argv[i], "--launch") == 0 && i + 1 < argc) {
            launch_app_id = argv[++i];
        } else if (std::strcmp(argv[i], "--select-launcher") == 0 && i + 1 < argc) {
            select_launcher_id = argv[++i];
        } else if (std::strcmp(argv[i], "--smoke") == 0) {
            exit_after_smoke = true;
        }
    }

    const char* env_id = std::getenv("ALVIDAA_LAUNCHER_ID");
    const std::string launcher_id = (env_id && env_id[0]) ? env_id : "launcher-starter";
    const char* env_renderer = std::getenv("ALVIDAA_LAUNCHER_RENDERER");
    const std::string renderer = (env_renderer && env_renderer[0]) ? env_renderer : "directfb";

    alvidaa::tvd::Client tvd;
    if (!tvd.connect(sock_path)) {
        std::fprintf(stderr, "launcher-starter: failed to connect to alvidaa-tvd.sock\n");
        return 1;
    }

    // 1. Handshake with alvidaa-tvd and report capabilities.
    alvidaa::tvd::Response hello = tvd.hello(launcher_id, renderer, false);
    if (!hello.ok) {
        std::fprintf(stderr, "launcher-starter: hello failed: %s\n", hello.error.c_str());
        return 2;
    }
    std::printf("{\"stage\":\"hello\",\"response\":%s}\n", hello.raw_json.c_str());

    // 2. Query catalog, inputs, and installed launchers.
    alvidaa::tvd::Response catalog = tvd.list_catalog();
    alvidaa::tvd::Response inputs = tvd.list_inputs();
    alvidaa::tvd::Response launchers = tvd.list_launchers();
    std::printf("{\"stage\":\"inventory\",\"catalogOk\":%s,\"inputsOk\":%s,\"launchersOk\":%s}\n",
                catalog.ok ? "true" : "false",
                inputs.ok ? "true" : "false",
                launchers.ok ? "true" : "false");

    // 3. Render first frame (DirectFB / SDL2 surface init goes here on TV) and
    //    notify alvidaa-supervisor so first-frame timeout is satisfied.
    alvidaa::tvd::Response ready = tvd.frame_ready(1);
    if (!ready.ok) {
        std::fprintf(stderr, "launcher-starter: frame.ready failed: %s\n", ready.error.c_str());
        return 3;
    }
    std::printf("{\"stage\":\"first-frame\",\"launcherId\":\"%s\"}\n", launcher_id.c_str());
    std::fflush(stdout);

    // Optional one-shot actions for automated smoke/integration runs.
    if (!launch_app_id.empty()) {
        alvidaa::tvd::Response r = tvd.launch_app(launch_app_id);
        std::printf("{\"stage\":\"app-launch\",\"appId\":\"%s\",\"ok\":%s}\n",
                    launch_app_id.c_str(), r.ok ? "true" : "false");
        std::fflush(stdout);
    }
    if (!select_launcher_id.empty()) {
        alvidaa::tvd::Response r = tvd.select_launcher(select_launcher_id);
        std::printf("{\"stage\":\"launcher-select\",\"id\":\"%s\",\"ok\":%s}\n",
                    select_launcher_id.c_str(), r.ok ? "true" : "false");
        std::fflush(stdout);
    }
    if (exit_after_smoke) {
        return 0;
    }

    // 4. Event loop: react to pushed runtime events and yield cleanly on
    //    session.suspend (release DirectFB/SDL2 surface) or SIGTERM.
    while (!g_stop && tvd.is_connected()) {
        alvidaa::tvd::Event ev;
        if (!tvd.poll_event(ev, 200)) continue;
        if (ev.name == "session.suspend") {
            // Release DirectFB/EGL/SDL2 surface here so launched app or swapped
            // launcher can acquire layer 1 cleanly.
            suspended = true;
            std::printf("{\"stage\":\"suspended\",\"event\":%s}\n", ev.raw_json.c_str());
            std::fflush(stdout);
            if (ev.raw_json.find("\"launcher-swap\"") != std::string::npos ||
                ev.raw_json.find("\"stock-settings\"") != std::string::npos ||
                ev.raw_json.find("\"shutdown\"") != std::string::npos) {
                break;
            }
        } else if (ev.name == "session.resume") {
            suspended = false;
            // Re-acquire DirectFB/SDL2 surface and redraw here.
            std::printf("{\"stage\":\"resumed\",\"event\":%s}\n", ev.raw_json.c_str());
            std::fflush(stdout);
        } else if (ev.name == "key.event" && !suspended) {
            std::printf("{\"stage\":\"key\",\"event\":%s}\n", ev.raw_json.c_str());
            std::fflush(stdout);
        } else if (ev.name == "input.changed" || ev.name == "catalog.updated") {
            std::printf("{\"stage\":\"event\",\"name\":\"%s\"}\n", ev.name.c_str());
            std::fflush(stdout);
        }
    }

    return 0;
}
