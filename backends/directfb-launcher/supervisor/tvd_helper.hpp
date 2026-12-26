#pragma once

// Headless UID-311 TVD runtime helper host for alvidaa-supervisor (Lane 4).
//
// When a non-default executable launcher owns the display (DirectFB/SDL2 or
// fmtv-pipe), alvidaa-supervisor spawns a headless UID-311 helper process
// (either an explicit --tvd-helper binary or --ui with --tvd-helper-mode)
// that owns vendor APM (libapp-manager-client) and Model-RPC (lomodelrpc/kilby)
// WITHOUT initializing DirectFB/GLES3.
//
// Internal FD protocol (reuses the proven native_replacement FD layout):
//   FD 0: /dev/null
//   FD 1/2: stdout/stderr diagnostic pipes (drained by supervisor)
//   FD 3: helper -> supervisor newline-delimited JSON events & replies:
//         - {"stage":"replacement-ready"} (optional, triggers OWN_LAUNCHER on FD 4)
//         - {"stage":"tvd-helper-ready","capabilities":[...]}
//         - {"stage":"tvd-helper-reply","id":<n>,"ok":true,"result":{...}}
//         - {"stage":"tvd-helper-reply","id":<n>,"ok":false,"error":"..."}
//         - {"stage":"tvd-helper-event","event":"input.changed|catalog.updated|session.resume|session.suspend|key.event","params":{...}}
//         - {"stage":"stock-settings-request"}
//         - existing NativeSession / NativeModelService broker events
//   FD 4: supervisor -> helper ownership grant ("OWN_LAUNCHER\n") & heartbeats ("H")
//   FD 6: supervisor -> helper newline-delimited requests & broker commands:
//         - {"tvd":1,"id":<n>,"method":"...","params":{...}}\n
//         - existing NativeBroker text commands (model-*, admit, return, ...)
//   FD 7: read-only 42_config.json (or /dev/null when skip_firmware_pins)
//   FD 8: helper -> supervisor route capture lines (forwarded to NativeBroker)

#include "hex_json.hpp"
#include "process_guard.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <poll.h>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace alvidaa {
namespace supervisor {

struct TvdHelperCallbacks {
    std::function<void(const std::string& event, const picojson::object& params)> on_event;
    std::function<void(const picojson::object& obj)> on_broker_event;
    std::function<void(const std::string& line)> on_route_line;
    std::function<void(const char* data, size_t len)> on_output;
    std::function<void()> on_stock_settings_request;
    std::function<void(const picojson::object& obj)> on_log_json;
};

class TvdHelperHost {
public:
    TvdHelperHost()
        : pid_(-1),
          fd1_r_(-1),
          fd2_r_(-1),
          fd3_r_(-1),
          fd4_w_(-1),
          fd6_w_(-1),
          fd8_r_(-1),
          running_(false),
          replacement_ready_(false),
          ready_(false),
          in_call_(false),
          waiting_req_id_(0),
          reply_received_(false),
          reply_ok_(false),
          next_req_id_(0),
          next_heartbeat_ms_(0) {}

    ~TvdHelperHost() { close_pipes(); }

    void set_callbacks(const TvdHelperCallbacks& cb) { cb_ = cb; }

    bool is_running() const { return running_ && pid_ > 0; }
    bool is_ready() const { return running_ && pid_ > 0 && ready_; }
    pid_t pid() const { return pid_; }
    const ProcIdentity& identity() const { return id_; }

    bool start(const std::string& helper_binary,
               const std::string& profile_path,
               bool skip_firmware_pins,
               const std::string& plex_profile_sha256,
               const std::vector<std::string>& env_strs,
               const GuardConfig& guard,
               std::string& err) {
        stop(guard);
        err.clear();
        if (helper_binary.empty()) {
            err = "tvd helper binary path is empty";
            return false;
        }

        int profile_fd = open(profile_path.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        if (profile_fd < 0 && skip_firmware_pins) {
            profile_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        }
        if (profile_fd < 0) {
            err = "cannot open profile fd for tvd helper";
            return false;
        }
        if (!skip_firmware_pins) {
            std::string p_hash;
            if (plex_profile_sha256.empty() ||
                !sha256_fd(profile_fd, p_hash, 1024u * 1024u) ||
                p_hash != plex_profile_sha256 ||
                lseek(profile_fd, 0, SEEK_SET) != 0) {
                close(profile_fd);
                err = "opened 42_config.json pin mismatch for tvd helper";
                return false;
            }
        }

        int p1[2] = {-1, -1}, p2[2] = {-1, -1}, p3[2] = {-1, -1};
        int p4[2] = {-1, -1}, p6[2] = {-1, -1}, p8[2] = {-1, -1};
        bool pipes_ok = make_pipe(p1) && make_pipe(p2) && make_pipe(p3) &&
                        make_pipe(p4) && make_pipe(p6) && make_pipe(p8);
        if (!pipes_ok) {
            close(profile_fd);
            int all[] = {p1[0], p1[1], p2[0], p2[1], p3[0], p3[1], p4[0], p4[1], p6[0], p6[1], p8[0], p8[1]};
            for (size_t i = 0; i < 12; ++i) if (all[i] >= 0) close(all[i]);
            err = "failed to create tvd helper pipes";
            return false;
        }

        std::vector<std::string> child_env = env_strs;
        child_env.push_back("ALVIDAA_TVD_HELPER=1");

        pid_t child = fork();
        if (child < 0) {
            close(profile_fd);
            int all[] = {p1[0], p1[1], p2[0], p2[1], p3[0], p3[1], p4[0], p4[1], p6[0], p6[1], p8[0], p8[1]};
            for (size_t i = 0; i < 12; ++i) if (all[i] >= 0) close(all[i]);
            err = std::string("fork tvd helper failed: ") + std::strerror(errno);
            return false;
        }
        if (child == 0) {
            int devnull = open("/dev/null", O_RDWR);
            if (devnull < 0) _exit(125);
            int src_fds[9] = {devnull, p1[1], p2[1], p3[1], p4[0], devnull, p6[0], profile_fd, p8[1]};
            int tmp_fds[9];
            for (int i = 0; i < 9; ++i) {
                tmp_fds[i] = fcntl(src_fds[i], F_DUPFD, 20);
                if (tmp_fds[i] < 0) _exit(125);
            }
            for (int i = 0; i < 9; ++i) {
                if (dup2(tmp_fds[i], i) != i) _exit(125);
                int fl = fcntl(i, F_GETFD);
                if (fl >= 0) fcntl(i, F_SETFD, fl & ~FD_CLOEXEC);
            }
            long max_fd = sysconf(_SC_OPEN_MAX);
            if (max_fd <= 0 || max_fd > 4096) max_fd = 1024;
            for (int fd = 9; fd < static_cast<int>(max_fd); ++fd) close(fd);

            std::vector<char*> envp;
            for (size_t i = 0; i < child_env.size(); ++i) {
                envp.push_back(const_cast<char*>(child_env[i].c_str()));
            }
            envp.push_back(nullptr);

            std::string arg0 = helper_binary;
            std::string arg1 = "--tvd-helper-mode";
            char* argv_ptrs[] = {const_cast<char*>(arg0.c_str()),
                                 const_cast<char*>(arg1.c_str()),
                                 nullptr};
            execve(helper_binary.c_str(), argv_ptrs, envp.data());
            _exit(127);
        }

        close(profile_fd);
        close(p1[1]); close(p2[1]); close(p3[1]);
        close(p4[0]); close(p6[0]); close(p8[1]);

        fd1_r_ = p1[0];
        fd2_r_ = p2[0];
        fd3_r_ = p3[0];
        fd4_w_ = p4[1];
        fd6_w_ = p6[1];
        fd8_r_ = p8[0];
        set_nonblock(fd1_r_);
        set_nonblock(fd2_r_);
        set_nonblock(fd3_r_);
        set_nonblock(fd4_w_);
        set_nonblock(fd6_w_);
        set_nonblock(fd8_r_);

        pid_ = child;
        id_ = read_proc_identity(guard.proc_root, pid_);
        if (!id_.valid) {
            int st = 0;
            waitpid(pid_, &st, WNOHANG);
            pid_ = -1;
            close_pipes();
            err = "tvd helper exited immediately after fork";
            return false;
        }
        id_.exe = guard.resolved_path(helper_binary);
        running_ = true;
        replacement_ready_ = false;
        ready_ = false;
        pending3_.clear();
        pending8_.clear();
        queued_events_.clear();
        return true;
    }

    void stop(const GuardConfig& guard) {
        if (pid_ > 0) {
            close_write_pipes();
            ProcIdentity cur = read_proc_identity(guard.proc_root, pid_);
            if (cur.valid && cur.start == id_.start) {
                stop_owned_process(guard.proc_root, cur, 1500, 1000);
            }
            int st = 0;
            waitpid(pid_, &st, 0);
            pid_ = -1;
        }
        close_pipes();
        running_ = false;
        replacement_ready_ = false;
        ready_ = false;
        pending3_.clear();
        pending8_.clear();
        queued_events_.clear();
    }

    void collect_fds(std::vector<int>& out) const {
        if (fd1_r_ >= 0) out.push_back(fd1_r_);
        if (fd2_r_ >= 0) out.push_back(fd2_r_);
        if (fd3_r_ >= 0) out.push_back(fd3_r_);
        if (fd8_r_ >= 0) out.push_back(fd8_r_);
    }

    void tick(uint64_t now, const GuardConfig& guard) {
        if (!running_ || pid_ <= 0) return;
        reap_if_exited(guard);
        if (!running_) return;
        if (replacement_ready_ && fd4_w_ >= 0 && now >= next_heartbeat_ms_) {
            if (!write_all(fd4_w_, "H")) {
                handle_unavailable("helper-heartbeat-pipe-closed", guard);
                return;
            }
            next_heartbeat_ms_ = now + guard.heartbeat_ms;
        }
    }

    void handle_readable(int fd, const GuardConfig& guard) {
        if (!running_) return;
        char buf[4096];
        if (fd == fd1_r_ && fd1_r_ >= 0) {
            ssize_t n = read(fd1_r_, buf, sizeof(buf));
            if (n == 0) { close(fd1_r_); fd1_r_ = -1; }
            else if (n > 0 && cb_.on_output) cb_.on_output(buf, static_cast<size_t>(n));
            return;
        }
        if (fd == fd2_r_ && fd2_r_ >= 0) {
            ssize_t n = read(fd2_r_, buf, sizeof(buf));
            if (n == 0) { close(fd2_r_); fd2_r_ = -1; }
            else if (n > 0 && cb_.on_output) cb_.on_output(buf, static_cast<size_t>(n));
            return;
        }
        if (fd == fd8_r_ && fd8_r_ >= 0) {
            for (;;) {
                ssize_t n = read(fd8_r_, buf, sizeof(buf));
                if (n < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (n == 0) { close(fd8_r_); fd8_r_ = -1; break; }
                pending8_.append(buf, static_cast<size_t>(n));
                if (pending8_.size() > 32768) {
                    handle_unavailable("helper-route-overflow", guard);
                    return;
                }
                size_t nl = 0;
                while ((nl = pending8_.find('\n')) != std::string::npos) {
                    std::string line = pending8_.substr(0, nl);
                    pending8_.erase(0, nl + 1);
                    if (cb_.on_route_line) cb_.on_route_line(line);
                }
            }
            return;
        }
        if (fd == fd3_r_ && fd3_r_ >= 0) {
            for (;;) {
                ssize_t n = read(fd3_r_, buf, sizeof(buf));
                if (n < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (n == 0) {
                    close(fd3_r_);
                    fd3_r_ = -1;
                    reap_if_exited(guard);
                    if (running_) handle_unavailable("helper-fd3-closed", guard);
                    return;
                }
                pending3_.append(buf, static_cast<size_t>(n));
                if (pending3_.size() > 131072) {
                    handle_unavailable("helper-fd3-overflow", guard);
                    return;
                }
                size_t nl = 0;
                while ((nl = pending3_.find('\n')) != std::string::npos) {
                    std::string line = pending3_.substr(0, nl);
                    pending3_.erase(0, nl + 1);
                    if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
                    if (!line.empty()) process_fd3_line(line, guard);
                    if (!running_) return;
                }
            }
        }
    }

    bool send_broker_line(const std::string& line) {
        if (!running_ || fd6_w_ < 0) return false;
        return write_all(fd6_w_, line);
    }

    // Wait briefly for helper startup readiness if it is still initializing.
    bool wait_until_ready(const GuardConfig& guard, uint64_t timeout_ms) {
        if (!running_) return false;
        if (ready_) return true;
        const uint64_t deadline = monotonic_ms() + timeout_ms;
        while (running_ && !ready_) {
            uint64_t now = monotonic_ms();
            if (now >= deadline) break;
            tick(now, guard);
            if (!running_ || ready_) break;
            poll_once(guard, static_cast<int>(std::min<uint64_t>(deadline - now, 50)));
        }
        return running_ && ready_;
    }

    // Forward a TVD RPC action/query to the headless UID-311 helper over FD 6
    // and await its matching tvd-helper-reply on FD 3 (bounded by timeout_ms).
    bool call(const std::string& method,
              const picojson::object& params,
              picojson::object& result_out,
              std::string& err_out,
              const GuardConfig& guard,
              uint64_t timeout_ms = 2000) {
        result_out.clear();
        err_out.clear();
        if (!running_ || fd6_w_ < 0 || fd3_r_ < 0) {
            err_out = "tvd-helper-not-running";
            return false;
        }
        if (!ready_) {
            if (!wait_until_ready(guard, std::min<uint64_t>(timeout_ms, 1500))) {
                err_out = "tvd-helper-not-ready";
                return false;
            }
        }

        const uint64_t req_id = ++next_req_id_;
        picojson::object req;
        req["tvd"] = picojson::value(1.0);
        req["id"] = picojson::value(static_cast<double>(req_id));
        req["method"] = picojson::value(method);
        req["params"] = picojson::value(params);
        std::string wire = picojson::value(req).serialize();
        wire.push_back('\n');

        if (!write_all(fd6_w_, wire)) {
            handle_unavailable("helper-request-write-failed", guard);
            err_out = "tvd-helper-write-failed";
            return false;
        }

        in_call_ = true;
        waiting_req_id_ = req_id;
        reply_received_ = false;
        reply_ok_ = false;
        reply_result_.clear();
        reply_error_.clear();

        const uint64_t deadline = monotonic_ms() + timeout_ms;
        while (running_ && !reply_received_) {
            uint64_t now = monotonic_ms();
            if (now >= deadline) break;
            tick(now, guard);
            if (!running_ || reply_received_) break;
            poll_once(guard, static_cast<int>(std::min<uint64_t>(deadline - now, 50)));
        }

        in_call_ = false;
        waiting_req_id_ = 0;

        if (!reply_received_) {
            err_out = running_ ? "tvd-helper-timeout" : "tvd-helper-closed";
            return false;
        }
        if (!reply_ok_) {
            err_out = reply_error_.empty() ? "tvd-helper-rejected" : reply_error_;
            return false;
        }
        result_out = reply_result_;
        return true;
    }

    void flush_queued_events() {
        if (queued_events_.empty()) return;
        std::vector<std::pair<std::string, picojson::object> > batch;
        batch.swap(queued_events_);
        if (!cb_.on_event) return;
        for (size_t i = 0; i < batch.size(); ++i) {
            cb_.on_event(batch[i].first, batch[i].second);
        }
    }

private:
    static bool set_nonblock(int fd) {
        if (fd < 0) return false;
        int fl = fcntl(fd, F_GETFL);
        if (fl < 0) return false;
        return fcntl(fd, F_SETFL, fl | O_NONBLOCK) == 0;
    }

    static bool make_pipe(int fds[2]) {
        if (pipe(fds) != 0) return false;
        for (int i = 0; i < 2; ++i) {
            int fl = fcntl(fds[i], F_GETFD);
            if (fl < 0 || fcntl(fds[i], F_SETFD, fl | FD_CLOEXEC) != 0) {
                close(fds[0]);
                close(fds[1]);
                return false;
            }
        }
        return true;
    }

    static bool write_all(int fd, const std::string& data) {
        if (fd < 0) return false;
        size_t off = 0;
        int retries = 0;
        while (off < data.size()) {
            ssize_t n = write(fd, data.data() + off, data.size() - off);
            if (n < 0) {
                if (errno == EINTR) continue;
                if ((errno == EAGAIN || errno == EWOULDBLOCK) && retries++ < 50) {
                    usleep(1000);
                    continue;
                }
                return false;
            }
            off += static_cast<size_t>(n);
        }
        return true;
    }

    void close_write_pipes() {
        if (fd4_w_ >= 0) { close(fd4_w_); fd4_w_ = -1; }
        if (fd6_w_ >= 0) { close(fd6_w_); fd6_w_ = -1; }
    }

    void close_pipes() {
        int* const all[] = {&fd1_r_, &fd2_r_, &fd3_r_, &fd4_w_, &fd6_w_, &fd8_r_};
        for (size_t i = 0; i < 6; ++i) {
            if (*all[i] >= 0) {
                close(*all[i]);
                *all[i] = -1;
            }
        }
    }

    void poll_once(const GuardConfig& guard, int timeout_ms) {
        std::vector<struct pollfd> pfds;
        if (fd3_r_ >= 0) pfds.push_back({fd3_r_, POLLIN, 0});
        if (fd8_r_ >= 0) pfds.push_back({fd8_r_, POLLIN, 0});
        if (fd1_r_ >= 0) pfds.push_back({fd1_r_, POLLIN, 0});
        if (fd2_r_ >= 0) pfds.push_back({fd2_r_, POLLIN, 0});
        if (pfds.empty()) return;
        int pr = poll(&pfds[0], static_cast<nfds_t>(pfds.size()), timeout_ms);
        if (pr <= 0) return;
        for (size_t i = 0; i < pfds.size(); ++i) {
            if (pfds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                handle_readable(pfds[i].fd, guard);
            }
        }
    }

    void reap_if_exited(const GuardConfig& guard) {
        if (pid_ <= 0) return;
        int status = 0;
        pid_t w = waitpid(pid_, &status, WNOHANG);
        if (w != pid_) return;
        pid_ = -1;
        std::string reason = WIFSIGNALED(status)
            ? ("helper-killed-by-signal-" + std::to_string(WTERMSIG(status)))
            : ("helper-exited-code-" + std::to_string(WEXITSTATUS(status)));
        handle_unavailable(reason, guard);
    }

    void handle_unavailable(const std::string& reason, const GuardConfig& guard) {
        if (!running_) return;
        running_ = false;
        ready_ = false;
        replacement_ready_ = false;
        if (pid_ > 0) {
            ProcIdentity cur = read_proc_identity(guard.proc_root, pid_);
            if (cur.valid && cur.start == id_.start) {
                stop_owned_process(guard.proc_root, cur, 500, 500);
            }
            int st = 0;
            waitpid(pid_, &st, WNOHANG);
            pid_ = -1;
        }
        close_pipes();
        if (cb_.on_log_json) {
            picojson::object ev;
            ev["stage"] = picojson::value(std::string("tvd-helper"));
            ev["available"] = picojson::value(false);
            ev["reason"] = picojson::value(reason);
            cb_.on_log_json(ev);
        }
    }

    void process_fd3_line(const std::string& line, const GuardConfig& guard) {
        if (line.size() > 65536) return;
        picojson::value val;
        if (!parse_json(line, val) || !val.is<picojson::object>()) return;
        const picojson::object& obj = val.get<picojson::object>();
        std::string stage;
        if (!json_string(obj, "stage", stage)) return;

        if (stage == "replacement-ready") {
            ProcIdentity cur = read_proc_identity(guard.proc_root, pid_);
            bool uid_ok = !guard.require_ui_uid311 || cur.all_uids_equal(guard.ui_uid);
            if (replacement_ready_ || !same_identity(cur, id_) || !uid_ok) {
                handle_unavailable("invalid-helper-identity-on-ready", guard);
                return;
            }
            replacement_ready_ = true;
            if (!write_all(fd4_w_, "OWN_LAUNCHER\n")) {
                handle_unavailable("helper-grant-write-failed", guard);
                return;
            }
            next_heartbeat_ms_ = monotonic_ms() + guard.heartbeat_ms;
            return;
        }

        if (stage == "tvd-helper-ready") {
            ready_ = true;
            if (cb_.on_log_json) {
                picojson::object ev;
                ev["stage"] = picojson::value(std::string("tvd-helper"));
                ev["available"] = picojson::value(true);
                ev["pid"] = picojson::value(static_cast<double>(pid_));
                picojson::object::const_iterator cap_it = obj.find("capabilities");
                if (cap_it != obj.end() && cap_it->second.is<picojson::array>()) {
                    ev["capabilities"] = cap_it->second;
                }
                cb_.on_log_json(ev);
            }
            return;
        }

        if (stage == "tvd-helper-reply") {
            uint64_t rid = 0;
            picojson::object::const_iterator id_it = obj.find("id");
            if (id_it != obj.end() && id_it->second.is<double>()) {
                double d = id_it->second.get<double>();
                if (d >= 0.0) rid = static_cast<uint64_t>(d);
            }
            if (rid != 0 && in_call_ && rid == waiting_req_id_) {
                reply_received_ = true;
                bool ok = false;
                reply_ok_ = json_bool(obj, "ok", ok) && ok;
                picojson::object::const_iterator res_it = obj.find("result");
                if (res_it != obj.end() && res_it->second.is<picojson::object>()) {
                    reply_result_ = res_it->second.get<picojson::object>();
                }
                json_string(obj, "error", reply_error_);
            }
            return;
        }

        if (stage == "tvd-helper-event") {
            std::string ev_name;
            if (!json_string(obj, "event", ev_name) || ev_name.empty()) return;
            picojson::object params;
            picojson::object::const_iterator pit = obj.find("params");
            if (pit != obj.end() && pit->second.is<picojson::object>()) {
                params = pit->second.get<picojson::object>();
            }
            if (in_call_) {
                if (queued_events_.size() < 64) {
                    queued_events_.push_back(std::make_pair(ev_name, params));
                }
            } else if (cb_.on_event) {
                cb_.on_event(ev_name, params);
            }
            return;
        }

        if (stage == "stock-settings-request") {
            if (cb_.on_stock_settings_request) cb_.on_stock_settings_request();
            return;
        }

        if (cb_.on_broker_event) {
            cb_.on_broker_event(obj);
        }
    }

    pid_t pid_;
    ProcIdentity id_;
    int fd1_r_;
    int fd2_r_;
    int fd3_r_;
    int fd4_w_;
    int fd6_w_;
    int fd8_r_;
    bool running_;
    bool replacement_ready_;
    bool ready_;
    bool in_call_;
    uint64_t waiting_req_id_;
    bool reply_received_;
    bool reply_ok_;
    picojson::object reply_result_;
    std::string reply_error_;
    uint64_t next_req_id_;
    uint64_t next_heartbeat_ms_;
    std::string pending3_;
    std::string pending8_;
    std::vector<std::pair<std::string, picojson::object> > queued_events_;
    TvdHelperCallbacks cb_;
};

}  // namespace supervisor
}  // namespace alvidaa
