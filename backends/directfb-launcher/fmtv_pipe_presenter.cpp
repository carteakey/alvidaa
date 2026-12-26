// SPDX-License-Identifier: MIT
// Standalone FMTV2 scene-pipe presenter for renderer:"fmtv-pipe" launchers.
//
// Owns the FMTV2 rasterizer surface (DirectFB/GLES3 on TV, GLES3 pbuffer under
// -DFMTV_HOST_PBUFFER on host) and bridges an external fmtv-pipe executable's
// stdin/stdout JSON stream to both FMTV2 rendering and alvidaa-tvd.sock.
//
// Usage:
//   alvidaa-fmtv-pipe-presenter --assets <dir> --exec <path> [--tvd-socket <sock>]
//                               [--launcher-id <id>] [--once] [-- <exec-args...>]

#include "fmtv_pipe_host.hpp"
#include "sdk/alvidaa_tvd_client.hpp"

extern "C" {
#include "fmtv/raster.h"
}

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string>
#include <vector>

static volatile sig_atomic_t g_stop = 0;
static void on_sig(int) { g_stop = 1; }

int main(int argc, char** argv) {
    std::signal(SIGTERM, on_sig);
    std::signal(SIGINT, on_sig);
    std::signal(SIGPIPE, SIG_IGN);

    std::string assets_dir;
    std::string exec_path;
    std::string tvd_sock;
    std::string launcher_id = "fmtv-pipe";
    bool once_mode = false;
    std::vector<std::string> child_args;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--") {
            for (int j = i + 1; j < argc; ++j) child_args.push_back(argv[j]);
            break;
        } else if (a == "--assets" && i + 1 < argc) {
            assets_dir = argv[++i];
        } else if (a == "--exec" && i + 1 < argc) {
            exec_path = argv[++i];
        } else if (a == "--tvd-socket" && i + 1 < argc) {
            tvd_sock = argv[++i];
        } else if (a == "--launcher-id" && i + 1 < argc) {
            launcher_id = argv[++i];
        } else if (a == "--once") {
            once_mode = true;
        }
    }

    if (assets_dir.empty() || exec_path.empty()) {
        std::fprintf(stderr, "Usage: fmtv-pipe-presenter --assets <dir> --exec <path> [--tvd-socket <sock>] [--once]\n");
        return 2;
    }

    struct fmtv_raster* raster = fmtv_raster_open(assets_dir.c_str());
    if (!raster) {
        std::fprintf(stderr, "fmtv-pipe-presenter: failed to open FMTV assets dir %s\n", assets_dir.c_str());
        return 1;
    }
#ifdef FMTV_HOST_PBUFFER
    fmtv_raster_attach_pbuffer(raster);
#endif

    alvidaa::tvd::Client tvd;
    bool tvd_connected = false;
    if (!tvd_sock.empty() || std::getenv("ALVIDAA_TVD_SOCK")) {
        tvd_connected = tvd.connect(tvd_sock);
        if (tvd_connected) {
            tvd.hello(launcher_id, "fmtv-pipe", false);
        }
    }

    alvidaa::fmtv_pipe::FmtvPipeHost host;
    bool got_frame = false;
    bool failed = false;
    std::string fail_reason;

    alvidaa::fmtv_pipe::PipeCallbacks cb;
    cb.on_frame = [&](const std::vector<unsigned char>& fmtv2, uint32_t rev, uint32_t count) {
        int rc = fmtv_raster_draw(raster, fmtv2.data(), fmtv2.size());
        if (rc != 0) {
            failed = true;
            fail_reason = "fmtv_raster_draw failed";
            return;
        }
        got_frame = true;
        if (tvd_connected) {
            tvd.frame_ready(rev);
        }
        std::printf("{\"stage\":\"frame\",\"revision\":%u,\"commands\":%u,\"missingGlyphs\":%u}\n",
                    rev, count, fmtv_raster_missing(raster));
        std::fflush(stdout);
    };
    cb.on_action = [&](const std::string& method, const picojson::object& params) {
        if (tvd_connected) {
            tvd.call(method, picojson::value(params).serialize());
        }
        std::printf("{\"stage\":\"action\",\"method\":\"%s\"}\n", method.c_str());
        std::fflush(stdout);
    };
    cb.on_error = [&](const std::string& reason) {
        failed = true;
        fail_reason = reason;
    };
    host.set_callbacks(cb);

    std::vector<std::string> env_strs;
    const char* path_env = std::getenv("PATH");
    env_strs.push_back(std::string("PATH=") + (path_env ? path_env : "/usr/bin:/bin"));
    if (!tvd_sock.empty()) env_strs.push_back("ALVIDAA_TVD_SOCK=" + tvd_sock);
    env_strs.push_back("ALVIDAA_LAUNCHER_ID=" + launcher_id);
    env_strs.push_back("ALVIDAA_LAUNCHER_RENDERER=fmtv-pipe");

    std::string start_err;
    if (!host.start(exec_path, child_args, env_strs, start_err)) {
        std::fprintf(stderr, "fmtv-pipe-presenter: %s\n", start_err.c_str());
        fmtv_raster_close(raster);
        return 1;
    }

    picojson::object cat_obj, settings_obj;
    cat_obj["apps"] = picojson::value(picojson::array());
    picojson::array inputs_arr, launchers_arr;
    host.send_init(launcher_id, cat_obj, inputs_arr, launchers_arr, settings_obj);

    while (!g_stop && !failed) {
        if (once_mode && got_frame) break;
        struct pollfd pfds[2];
        int nfds = 0;
        int out_idx = -1, tvd_idx = -1;
        if (host.stdout_fd() >= 0) { out_idx = nfds; pfds[nfds++] = {host.stdout_fd(), POLLIN, 0}; }
        if (tvd_connected && tvd.fd() >= 0) { tvd_idx = nfds; pfds[nfds++] = {tvd.fd(), POLLIN, 0}; }
        if (nfds == 0) break;
        int pr = poll(pfds, static_cast<nfds_t>(nfds), 100);
        if (pr <= 0) continue;
        if (out_idx >= 0 && (pfds[out_idx].revents & (POLLIN | POLLHUP))) {
            if (!host.handle_stdout_readable()) break;
        }
        if (tvd_idx >= 0 && (pfds[tvd_idx].revents & (POLLIN | POLLHUP))) {
            alvidaa::tvd::Event ev;
            if (tvd.poll_event(ev, 0)) {
                picojson::value ev_val;
                picojson::object params;
                if (picojson::parse(ev_val, ev.raw_json).empty() && ev_val.is<picojson::object>()) {
                    picojson::object::const_iterator pit = ev_val.get<picojson::object>().find("params");
                    if (pit != ev_val.get<picojson::object>().end() && pit->second.is<picojson::object>()) {
                        params = pit->second.get<picojson::object>();
                    }
                }
                if (ev.name == "key.event") {
                    std::string k = "select", act = "tap";
                    alvidaa::fmtv_pipe::obj_str(params, "key", k);
                    alvidaa::fmtv_pipe::obj_str(params, "action", act);
                    host.send_key(k, act);
                } else {
                    host.send_event(ev.name, params);
                }
                if (ev.name == "session.suspend") {
                    std::string reason;
                    if (alvidaa::fmtv_pipe::obj_str(params, "reason", reason) &&
                        (reason == "launcher-swap" || reason == "stock-settings" || reason == "shutdown")) {
                        break;
                    }
                }
            }
        }
    }

    host.stop();
    fmtv_raster_close(raster);
    if (failed) {
        std::fprintf(stderr, "fmtv-pipe-presenter: %s\n", fail_reason.c_str());
        return 1;
    }
    return got_frame ? 0 : 1;
}
