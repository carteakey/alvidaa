#pragma once

// Thin scene-pipe host adapter (renderer: "fmtv-pipe") for executable Lane 4 launchers.
//
// Owns the newline-delimited JSON stdin/stdout bridge with an external launcher
// executable in any language:
//   Host -> Child (stdin):
//     {"type":"init","protocolVersion":1,"width":1920,"height":1080,"launcherId":"...",...}
//     {"type":"state","catalog":{...},"inputs":[...],"launchers":[...],"settings":{...}}
//     {"type":"key","key":"up|down|left|right|select|back|home","action":"tap|press|release"}
//     {"type":"event","event":"input.changed|catalog.updated|session.suspend|session.resume","params":{...}}
//     {"type":"shutdown"}
//   Child -> Host (stdout):
//     {"type":"frame","revision":1,"commands":[...]}
//     {"type":"action","method":"app.launch|input.switch|settings.set|settings.open_stock|launcher.select","params":{...}}
//
// Compiles validated JSON frame commands directly into the binary FMTV2 scene
// stream consumed by fmtv/raster.c (fmtv_raster_draw) so both on-TV DirectFB/GLES3
// presenters and the offline host emulator share the exact same contract.

#include "alvidaa/vendor/picojson.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace alvidaa {
namespace fmtv_pipe {

static const uint32_t kFmtvPipeProtocolVersion = 1;
static const int kScreenWidth = 1920;
static const int kScreenHeight = 1080;
static const size_t kMaxFrameCommands = 1024;
static const size_t kMaxPayloadBytes = 256;
static const size_t kMaxLineBytes = 262144;

inline bool parse_argb_color(const picojson::value& v, uint32_t& out) {
    if (v.is<double>()) {
        double d = v.get<double>();
        if (d < 0.0 || d > 4294967295.0) return false;
        out = static_cast<uint32_t>(d);
        return true;
    }
    if (!v.is<std::string>()) return false;
    std::string s = v.get<std::string>();
    if (s.empty()) return false;
    if (s[0] == '#') {
        s.erase(0, 1);
    } else if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.erase(0, 2);
    }
    if (s.size() != 6 && s.size() != 8) return false;
    uint32_t val = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        uint32_t nib = 0;
        if (c >= '0' && c <= '9') nib = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') nib = static_cast<uint32_t>(10 + (c - 'a'));
        else if (c >= 'A' && c <= 'F') nib = static_cast<uint32_t>(10 + (c - 'A'));
        else return false;
        val = (val << 4) | nib;
    }
    if (s.size() == 6) val |= 0xff000000u;
    out = val;
    return true;
}

inline bool obj_int(const picojson::object& o, const char* key, int& out, int def = 0, bool required = false) {
    picojson::object::const_iterator it = o.find(key);
    if (it == o.end()) {
        out = def;
        return !required;
    }
    if (!it->second.is<double>()) return false;
    double d = it->second.get<double>();
    if (d < -100000.0 || d > 100000.0) return false;
    out = static_cast<int>(d);
    return true;
}

inline bool obj_str(const picojson::object& o, const char* key, std::string& out) {
    picojson::object::const_iterator it = o.find(key);
    if (it == o.end() || !it->second.is<std::string>()) return false;
    out = it->second.get<std::string>();
    return true;
}

inline void append_le32(std::vector<unsigned char>& buf, uint32_t v) {
    buf.push_back(static_cast<unsigned char>(v & 0xffu));
    buf.push_back(static_cast<unsigned char>((v >> 8) & 0xffu));
    buf.push_back(static_cast<unsigned char>((v >> 16) & 0xffu));
    buf.push_back(static_cast<unsigned char>((v >> 24) & 0xffu));
}

// Compile a JSON frame object {"type":"frame","revision":N,"commands":[...]}
// into a valid binary FMTV2 scene buffer accepted by fmtv_raster_draw().
inline bool compile_scene_json_to_fmtv2(const picojson::object& frame,
                                        std::vector<unsigned char>& out_bytes,
                                        uint32_t& out_revision,
                                        uint32_t& out_count,
                                        std::string& err) {
    out_bytes.clear();
    out_revision = 1;
    out_count = 0;
    err.clear();

    int rev_i = 1;
    if (!obj_int(frame, "revision", rev_i, 1, false) || rev_i < 0) {
        err = "invalid frame revision";
        return false;
    }
    out_revision = static_cast<uint32_t>(rev_i);

    picojson::object::const_iterator cmds_it = frame.find("commands");
    if (cmds_it == frame.end() || !cmds_it->second.is<picojson::array>()) {
        err = "frame missing commands array";
        return false;
    }
    const picojson::array& cmds = cmds_it->second.get<picojson::array>();
    if (cmds.empty() || cmds.size() > kMaxFrameCommands) {
        err = "frame commands count out of bounds";
        return false;
    }

    out_bytes.assign(16, 0);
    std::memcpy(out_bytes.data(), "FMTV2", 5);
    uint32_t emitted = 0;

    for (size_t i = 0; i < cmds.size(); ++i) {
        if (!cmds[i].is<picojson::object>()) {
            err = "command must be an object";
            return false;
        }
        const picojson::object& c = cmds[i].get<picojson::object>();
        std::string op_name;
        if (!obj_str(c, "op", op_name)) {
            err = "command missing op";
            return false;
        }

        int x = 0, y = 0, w = 0, h = 0;
        if (!obj_int(c, "x", x, 0, true) || !obj_int(c, "y", y, 0, true) ||
            !obj_int(c, "w", w, 0, true)) {
            err = "command missing x/y/w";
            return false;
        }

        if (op_name == "rect") {
            if (!obj_int(c, "h", h, 0, true)) { err = "rect missing h"; return false; }
            int radius = 0;
            if (!obj_int(c, "r", radius, 0, false) || radius < 0) { err = "invalid rect radius"; return false; }
            uint32_t color = 0xff000000u;
            picojson::object::const_iterator cit = c.find("color");
            if (cit == c.end() || !parse_argb_color(cit->second, color)) {
                err = "invalid rect color";
                return false;
            }
            if (w <= 0 || h <= 0 || x >= kScreenWidth || y >= kScreenHeight || x + w <= 0 || y + h <= 0) continue;
            int cx = std::max(0, x), cy = std::max(0, y);
            int cw = std::min(kScreenWidth, x + w) - cx;
            int ch = std::min(kScreenHeight, y + h) - cy;
            append_le32(out_bytes, 1u);
            append_le32(out_bytes, static_cast<uint32_t>(cx));
            append_le32(out_bytes, static_cast<uint32_t>(cy));
            append_le32(out_bytes, static_cast<uint32_t>(cw));
            append_le32(out_bytes, static_cast<uint32_t>(ch));
            append_le32(out_bytes, color);
            append_le32(out_bytes, static_cast<uint32_t>(radius));
            append_le32(out_bytes, 0u);
            ++emitted;
        } else if (op_name == "gradient") {
            if (!obj_int(c, "h", h, 0, true)) { err = "gradient missing h"; return false; }
            int radius = 0;
            if (!obj_int(c, "r", radius, 0, false) || radius < 0) { err = "invalid gradient radius"; return false; }
            uint32_t top_c = 0xff101827u, bot_c = 0xff07080cu;
            picojson::object::const_iterator tit = c.find("top");
            picojson::object::const_iterator bit = c.find("bottom");
            if (tit == c.end() || bit == c.end() ||
                !parse_argb_color(tit->second, top_c) || !parse_argb_color(bit->second, bot_c)) {
                err = "invalid gradient top/bottom color";
                return false;
            }
            if (w <= 0 || h <= 0 || x >= kScreenWidth || y >= kScreenHeight || x + w <= 0 || y + h <= 0) continue;
            int cx = std::max(0, x), cy = std::max(0, y);
            int cw = std::min(kScreenWidth, x + w) - cx;
            int ch = std::min(kScreenHeight, y + h) - cy;
            append_le32(out_bytes, 8u);
            append_le32(out_bytes, static_cast<uint32_t>(cx));
            append_le32(out_bytes, static_cast<uint32_t>(cy));
            append_le32(out_bytes, static_cast<uint32_t>(cw));
            append_le32(out_bytes, static_cast<uint32_t>(ch));
            append_le32(out_bytes, top_c);
            append_le32(out_bytes, static_cast<uint32_t>(radius));
            append_le32(out_bytes, 4u);
            append_le32(out_bytes, bot_c);
            ++emitted;
        } else if (op_name == "text") {
            std::string txt;
            if (!obj_str(c, "text", txt) || txt.size() > kMaxPayloadBytes) {
                err = "invalid text payload";
                return false;
            }
            std::replace(txt.begin(), txt.end(), '\n', ' ');
            int size_px = 28, weight = 500;
            if (!obj_int(c, "size", size_px, 28, false) || size_px < 8 || size_px > 200) {
                err = "invalid text size";
                return false;
            }
            if (!obj_int(c, "weight", weight, 500, false) || weight < 100 || weight > 900) {
                err = "invalid text weight";
                return false;
            }
            if (!obj_int(c, "h", h, (size_px * 135 + 99) / 100, false)) {
                err = "invalid text h";
                return false;
            }
            uint32_t color = 0xfff8fafcu;
            picojson::object::const_iterator cit = c.find("color");
            if (cit != c.end() && !parse_argb_color(cit->second, color)) {
                err = "invalid text color";
                return false;
            }
            uint32_t op = 2u;  // left
            std::string align;
            if (obj_str(c, "align", align)) {
                if (align == "center") op = 6u;
                else if (align == "right") op = 7u;
                else if (align != "left") { err = "invalid text align"; return false; }
            }
            if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > kScreenWidth || y + h > kScreenHeight) continue;
            append_le32(out_bytes, op);
            append_le32(out_bytes, static_cast<uint32_t>(x));
            append_le32(out_bytes, static_cast<uint32_t>(y));
            append_le32(out_bytes, static_cast<uint32_t>(w));
            append_le32(out_bytes, static_cast<uint32_t>(h));
            append_le32(out_bytes, color);
            append_le32(out_bytes, static_cast<uint32_t>(size_px) | (static_cast<uint32_t>(weight) << 16));
            append_le32(out_bytes, static_cast<uint32_t>(txt.size()));
            out_bytes.insert(out_bytes.end(), txt.begin(), txt.end());
            ++emitted;
        } else if (op_name == "image") {
            std::string key;
            if (!obj_str(c, "key", key) || key.empty() || key.size() > 80) {
                err = "invalid image key";
                return false;
            }
            if (!obj_int(c, "h", h, 0, true)) { err = "image missing h"; return false; }
            uint32_t tint = 0;
            picojson::object::const_iterator tit = c.find("tint");
            if (tit != c.end() && !parse_argb_color(tit->second, tint)) {
                err = "invalid image tint";
                return false;
            }
            if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > kScreenWidth || y + h > kScreenHeight) continue;
            append_le32(out_bytes, 3u);
            append_le32(out_bytes, static_cast<uint32_t>(x));
            append_le32(out_bytes, static_cast<uint32_t>(y));
            append_le32(out_bytes, static_cast<uint32_t>(w));
            append_le32(out_bytes, static_cast<uint32_t>(h));
            append_le32(out_bytes, tint);
            append_le32(out_bytes, 0u);
            append_le32(out_bytes, static_cast<uint32_t>(key.size()));
            out_bytes.insert(out_bytes.end(), key.begin(), key.end());
            ++emitted;
        } else {
            err = "unsupported draw op: " + op_name;
            return false;
        }
    }

    if (emitted == 0) {
        err = "frame produced zero visible draw commands";
        return false;
    }

    for (int i = 0; i < 4; ++i) {
        out_bytes[8 + i] = static_cast<unsigned char>((emitted >> (8 * i)) & 0xffu);
        out_bytes[12 + i] = static_cast<unsigned char>((out_revision >> (8 * i)) & 0xffu);
    }
    out_count = emitted;
    return true;
}

struct PipeCallbacks {
    std::function<void(const std::vector<unsigned char>& fmtv2, uint32_t revision, uint32_t cmd_count)> on_frame;
    std::function<void(const std::string& method, const picojson::object& params)> on_action;
    std::function<void(const std::string& reason)> on_error;
};

class FmtvPipeHost {
public:
    FmtvPipeHost() : pid_(-1), stdin_fd_(-1), stdout_fd_(-1), stderr_fd_(-1), frames_(0) {}
    ~FmtvPipeHost() { stop(); }

    bool start(const std::string& exec_path,
               const std::vector<std::string>& args,
               const std::vector<std::string>& env_strs,
               std::string& err) {
        stop();
        err.clear();
        int in_pipe[2] = {-1, -1}, out_pipe[2] = {-1, -1}, err_pipe[2] = {-1, -1};
        if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0 || pipe(err_pipe) != 0) {
            close_pair(in_pipe); close_pair(out_pipe); close_pair(err_pipe);
            err = "failed to create fmtv-pipe pipes";
            return false;
        }
        pid_t pid = fork();
        if (pid < 0) {
            close_pair(in_pipe); close_pair(out_pipe); close_pair(err_pipe);
            err = "fork failed for fmtv-pipe child";
            return false;
        }
        if (pid == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            dup2(err_pipe[1], STDERR_FILENO);
            close_pair(in_pipe);
            close_pair(out_pipe);
            close_pair(err_pipe);

            std::vector<char*> argv;
            argv.push_back(const_cast<char*>(exec_path.c_str()));
            for (size_t i = 0; i < args.size(); ++i) {
                argv.push_back(const_cast<char*>(args[i].c_str()));
            }
            argv.push_back(nullptr);

            std::vector<char*> envp;
            for (size_t i = 0; i < env_strs.size(); ++i) {
                envp.push_back(const_cast<char*>(env_strs[i].c_str()));
            }
            envp.push_back(nullptr);

            execve(exec_path.c_str(), argv.data(), envp.data());
            _exit(127);
        }

        close(in_pipe[0]);
        close(out_pipe[1]);
        close(err_pipe[1]);
        pid_ = pid;
        stdin_fd_ = in_pipe[1];
        stdout_fd_ = out_pipe[0];
        stderr_fd_ = err_pipe[0];
        set_nonblock_cloexec(stdin_fd_);
        set_nonblock_cloexec(stdout_fd_);
        set_nonblock_cloexec(stderr_fd_);
        frames_ = 0;
        rx_buf_.clear();
        return true;
    }

    void set_callbacks(const PipeCallbacks& cb) { cb_ = cb; }
    pid_t pid() const { return pid_; }
    int stdout_fd() const { return stdout_fd_; }
    int stderr_fd() const { return stderr_fd_; }
    uint32_t frames() const { return frames_; }
    const std::vector<unsigned char>& last_fmtv2() const { return last_fmtv2_; }

    bool send_json(const picojson::object& obj) {
        if (stdin_fd_ < 0) return false;
        std::string line = picojson::value(obj).serialize();
        line.push_back('\n');
        size_t off = 0;
        int retries = 0;
        while (off < line.size()) {
            ssize_t n = write(stdin_fd_, line.data() + off, line.size() - off);
            if (n < 0) {
                if (errno == EINTR) continue;
                if ((errno == EAGAIN || errno == EWOULDBLOCK) && retries++ < 10) {
                    usleep(2000);
                    continue;
                }
                return false;
            }
            off += static_cast<size_t>(n);
        }
        return true;
    }

    bool send_init(const std::string& launcher_id,
                   const picojson::object& catalog,
                   const picojson::array& inputs,
                   const picojson::array& launchers,
                   const picojson::object& settings) {
        picojson::object o;
        o["type"] = picojson::value(std::string("init"));
        o["protocolVersion"] = picojson::value(static_cast<double>(kFmtvPipeProtocolVersion));
        o["width"] = picojson::value(static_cast<double>(kScreenWidth));
        o["height"] = picojson::value(static_cast<double>(kScreenHeight));
        o["launcherId"] = picojson::value(launcher_id);
        o["catalog"] = picojson::value(catalog);
        o["inputs"] = picojson::value(inputs);
        o["launchers"] = picojson::value(launchers);
        o["settings"] = picojson::value(settings);
        return send_json(o);
    }

    bool send_key(const std::string& key, const std::string& action = "tap") {
        picojson::object o;
        o["type"] = picojson::value(std::string("key"));
        o["key"] = picojson::value(key);
        o["action"] = picojson::value(action);
        return send_json(o);
    }

    bool send_event(const std::string& event, const picojson::object& params) {
        picojson::object o;
        o["type"] = picojson::value(std::string("event"));
        o["event"] = picojson::value(event);
        o["params"] = picojson::value(params);
        return send_json(o);
    }

    // Drain available stdout lines; returns false on EOF or fatal protocol error.
    bool handle_stdout_readable() {
        if (stdout_fd_ < 0) return false;
        char buf[4096];
        for (;;) {
            ssize_t n = read(stdout_fd_, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR) continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK) return true;
                return false;
            }
            if (n == 0) {
                close(stdout_fd_);
                stdout_fd_ = -1;
                return false;
            }
            if (rx_buf_.size() + static_cast<size_t>(n) > kMaxLineBytes * 2) {
                if (cb_.on_error) cb_.on_error("fmtv-pipe stdout line exceeded limit");
                return false;
            }
            rx_buf_.append(buf, static_cast<size_t>(n));
            size_t nl = 0;
            while ((nl = rx_buf_.find('\n')) != std::string::npos) {
                std::string line = rx_buf_.substr(0, nl);
                rx_buf_.erase(0, nl + 1);
                if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
                if (line.empty()) continue;
                if (!process_line(line)) return false;
            }
        }
    }

    void drain_stderr(std::string* tail_out = nullptr) {
        if (stderr_fd_ < 0) return;
        char buf[1024];
        for (;;) {
            ssize_t n = read(stderr_fd_, buf, sizeof(buf));
            if (n > 0) {
                if (tail_out) {
                    tail_out->append(buf, static_cast<size_t>(n));
                    if (tail_out->size() > 4096) tail_out->erase(0, tail_out->size() - 4096);
                }
            } else if (n == 0) {
                close(stderr_fd_);
                stderr_fd_ = -1;
                break;
            } else {
                if (errno == EINTR) continue;
                break;
            }
        }
    }

    void stop() {
        if (stdin_fd_ >= 0) {
            picojson::object o;
            o["type"] = picojson::value(std::string("shutdown"));
            send_json(o);
            close(stdin_fd_);
            stdin_fd_ = -1;
        }
        if (stdout_fd_ >= 0) { close(stdout_fd_); stdout_fd_ = -1; }
        if (stderr_fd_ >= 0) { close(stderr_fd_); stderr_fd_ = -1; }
        if (pid_ > 0) {
            int st = 0;
            bool reaped = false;
            for (int i = 0; i < 20; ++i) {
                if (waitpid(pid_, &st, WNOHANG) == pid_) { reaped = true; break; }
                usleep(25000);
            }
            if (!reaped) {
                kill(pid_, SIGTERM);
                for (int i = 0; i < 20; ++i) {
                    if (waitpid(pid_, &st, WNOHANG) == pid_) { reaped = true; break; }
                    usleep(25000);
                }
            }
            if (!reaped) {
                kill(pid_, SIGKILL);
                waitpid(pid_, &st, 0);
            }
            pid_ = -1;
        }
        rx_buf_.clear();
    }

private:
    static void close_pair(int fds[2]) {
        if (fds[0] >= 0) close(fds[0]);
        if (fds[1] >= 0) close(fds[1]);
    }

    static void set_nonblock_cloexec(int fd) {
        int fl = fcntl(fd, F_GETFL);
        if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int fdfl = fcntl(fd, F_GETFD);
        if (fdfl >= 0) fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC);
    }

    bool process_line(const std::string& line) {
        picojson::value v;
        std::string perr = picojson::parse(v, line);
        if (!perr.empty() || !v.is<picojson::object>()) {
            if (cb_.on_error) cb_.on_error("malformed fmtv-pipe JSON");
            return false;
        }
        const picojson::object& obj = v.get<picojson::object>();
        std::string type;
        if (!obj_str(obj, "type", type)) {
            if (cb_.on_error) cb_.on_error("fmtv-pipe message missing type");
            return false;
        }
        if (type == "frame") {
            std::vector<unsigned char> fmtv2;
            uint32_t rev = 1, count = 0;
            std::string cerr;
            if (!compile_scene_json_to_fmtv2(obj, fmtv2, rev, count, cerr)) {
                if (cb_.on_error) cb_.on_error(cerr);
                return false;
            }
            last_fmtv2_ = fmtv2;
            ++frames_;
            if (cb_.on_frame) cb_.on_frame(last_fmtv2_, rev, count);
            return true;
        }
        if (type == "action") {
            std::string method;
            if (!obj_str(obj, "method", method)) {
                if (cb_.on_error) cb_.on_error("action missing method");
                return false;
            }
            picojson::object params;
            picojson::object::const_iterator pit = obj.find("params");
            if (pit != obj.end() && pit->second.is<picojson::object>()) {
                params = pit->second.get<picojson::object>();
            }
            if (cb_.on_action) cb_.on_action(method, params);
            return true;
        }
        // Ignore unknown benign message types? Fail closed on unknown types.
        if (cb_.on_error) cb_.on_error("unknown fmtv-pipe message type: " + type);
        return false;
    }

    pid_t pid_;
    int stdin_fd_;
    int stdout_fd_;
    int stderr_fd_;
    uint32_t frames_;
    std::string rx_buf_;
    std::vector<unsigned char> last_fmtv2_;
    PipeCallbacks cb_;
};

}  // namespace fmtv_pipe
}  // namespace alvidaa
