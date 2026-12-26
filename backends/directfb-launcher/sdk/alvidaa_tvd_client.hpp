// SPDX-License-Identifier: MIT
// Dependency-free C++11 client header for the alvidaa-tvd.sock IPC protocol (v1).
//
// Third-party native launchers (DirectFB, SDL2-VIDAA, veretOS, custom shells)
// can include this single header with zero external dependencies and integrate
// with Lane 4 (alvidaa-supervisor and the offline emulator) without touching
// vendor APM or Model-RPC libraries.
#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace alvidaa {
namespace tvd {

static const char kDefaultTvdSocket[] = "/dev/shm/alvidaa-tvd.sock";

struct Response {
    bool ok;
    std::string raw_json;
    std::string error;

    Response() : ok(false) {}
};

struct Event {
    std::string name;
    std::string raw_json;
};

namespace detail {

inline std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    out.push_back('"');
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
    return out;
}

// Extract a top-level string field value (minimal helper for event/id routing).
inline bool extract_json_string_field(const std::string& line, const char* key, std::string& out) {
    const std::string needle = std::string("\"") + key + "\":\"";
    size_t pos = line.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    std::string val;
    bool esc = false;
    for (; pos < line.size(); ++pos) {
        char c = line[pos];
        if (esc) {
            val.push_back(c);
            esc = false;
        } else if (c == '\\') {
            esc = true;
        } else if (c == '"') {
            out = val;
            return true;
        } else {
            val.push_back(c);
        }
    }
    return false;
}

inline bool line_has_rpc_id(const std::string& line, uint64_t expected_id) {
    std::ostringstream ss;
    ss << "\"id\":" << expected_id;
    const std::string needle = ss.str();
    size_t pos = line.find(needle);
    if (pos == std::string::npos) return false;
    size_t end = pos + needle.size();
    if (end < line.size() && line[end] >= '0' && line[end] <= '9') return false;
    return true;
}

}  // namespace detail

class Client {
public:
    Client() : fd_(-1), next_id_(1) {}
    ~Client() { disconnect(); }

    bool connect(const std::string& socket_path = "") {
        disconnect();
        std::string path = socket_path;
        if (path.empty()) {
            const char* env = std::getenv("ALVIDAA_TVD_SOCK");
            path = (env && env[0]) ? std::string(env) : std::string(kDefaultTvdSocket);
        }
        if (path.size() >= sizeof(sockaddr_un().sun_path)) return false;

        int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) return false;

        struct sockaddr_un addr = {};
        addr.sun_family = AF_UNIX;
        std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
        if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
            ::close(fd);
            return false;
        }
        fd_ = fd;
        socket_path_ = path;
        return true;
    }

    void disconnect() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        rx_buf_.clear();
        event_queue_.clear();
    }

    bool is_connected() const { return fd_ >= 0; }
    int fd() const { return fd_; }
    const std::string& socket_path() const { return socket_path_; }

    Response call(const std::string& method, const std::string& params_json = "{}", int timeout_ms = 5000) {
        Response resp;
        if (fd_ < 0) {
            resp.error = "not connected";
            return resp;
        }
        const uint64_t id = next_id_++;
        std::ostringstream req;
        req << "{\"jsonrpc\":\"2.0\",\"id\":" << id
            << ",\"method\":" << detail::json_escape(method)
            << ",\"params\":" << (params_json.empty() ? "{}" : params_json)
            << "}\n";
        if (!write_all(req.str())) {
            resp.error = "socket write failed";
            return resp;
        }

        // Read lines until we get the response matching `id`, buffering any
        // interleaved pushed events so callers never lose them.
        for (;;) {
            std::string line;
            if (!read_line(line, timeout_ms)) {
                resp.error = "timeout or EOF waiting for reply";
                return resp;
            }
            std::string ev_name;
            if (detail::extract_json_string_field(line, "event", ev_name) &&
                line.find("\"result\":") == std::string::npos &&
                line.find("\"error\":") == std::string::npos) {
                Event ev;
                ev.name = ev_name;
                ev.raw_json = line;
                event_queue_.push_back(ev);
                continue;
            }
            if (!detail::line_has_rpc_id(line, id)) continue;
            resp.raw_json = line;
            if (line.find("\"error\":") != std::string::npos) {
                resp.ok = false;
                if (!detail::extract_json_string_field(line, "message", resp.error)) {
                    resp.error = "rpc error";
                }
            } else {
                resp.ok = true;
            }
            return resp;
        }
    }

    // Convenience typed helpers for all Protocol v1 queries & actions.
    Response hello(const std::string& launcher_id,
                   const std::string& renderer = "directfb",
                   bool first_frame = false) {
        std::ostringstream p;
        p << "{\"launcherId\":" << detail::json_escape(launcher_id)
          << ",\"renderer\":" << detail::json_escape(renderer)
          << ",\"protocolVersion\":1"
          << ",\"firstFrame\":" << (first_frame ? "true" : "false") << "}";
        return call("hello", p.str());
    }

    Response frame_ready(uint32_t revision = 1) {
        std::ostringstream p;
        p << "{\"revision\":" << revision << "}";
        return call("frame.ready", p.str());
    }

    Response list_catalog() { return call("catalog.list", "{}"); }
    Response list_inputs() { return call("inputs.list", "{}"); }
    Response get_settings(const std::string& key = "") {
        if (key.empty()) return call("settings.get", "{}");
        return call("settings.get", "{\"key\":" + detail::json_escape(key) + "}");
    }
    Response list_launchers() { return call("launchers.list", "{}"); }

    Response launch_app(const std::string& app_id) {
        return call("app.launch", "{\"appId\":" + detail::json_escape(app_id) + "}");
    }
    Response switch_input(const std::string& input_id) {
        return call("input.switch", "{\"inputId\":" + detail::json_escape(input_id) + "}");
    }
    Response set_setting(const std::string& key, const std::string& raw_json_value) {
        return call("settings.set",
                    "{\"key\":" + detail::json_escape(key) + ",\"value\":" + raw_json_value + "}");
    }
    Response open_stock_settings() { return call("settings.open_stock", "{}"); }
    Response select_launcher(const std::string& launcher_id) {
        return call("launcher.select", "{\"id\":" + detail::json_escape(launcher_id) + "}");
    }

    // Poll for the next pushed event (input.changed, catalog.updated,
    // session.suspend, session.resume, key.event). Returns true if an event
    // was delivered, false on timeout or disconnect.
    bool poll_event(Event& out, int timeout_ms) {
        if (!event_queue_.empty()) {
            out = event_queue_.front();
            event_queue_.pop_front();
            return true;
        }
        std::string line;
        if (!read_line(line, timeout_ms)) return false;
        std::string ev_name;
        if (detail::extract_json_string_field(line, "event", ev_name)) {
            out.name = ev_name;
            out.raw_json = line;
            return true;
        }
        return false;
    }

private:
    bool write_all(const std::string& data) {
        size_t off = 0;
        while (off < data.size()) {
            ssize_t n = ::write(fd_, data.data() + off, data.size() - off);
            if (n < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            off += static_cast<size_t>(n);
        }
        return true;
    }

    bool read_line(std::string& out, int timeout_ms) {
        for (;;) {
            size_t nl = rx_buf_.find('\n');
            if (nl != std::string::npos) {
                out = rx_buf_.substr(0, nl);
                rx_buf_.erase(0, nl + 1);
                if (!out.empty() && out[out.size() - 1] == '\r') out.erase(out.size() - 1);
                return true;
            }
            if (fd_ < 0) return false;
            struct pollfd p = {fd_, POLLIN, 0};
            int pr = ::poll(&p, 1, timeout_ms);
            if (pr <= 0) return false;
            char buf[4096];
            ssize_t n = ::read(fd_, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            if (n == 0) {
                ::close(fd_);
                fd_ = -1;
                return false;
            }
            if (rx_buf_.size() + static_cast<size_t>(n) > 131072) return false;
            rx_buf_.append(buf, static_cast<size_t>(n));
        }
    }

    int fd_;
    uint64_t next_id_;
    std::string socket_path_;
    std::string rx_buf_;
    std::deque<Event> event_queue_;
};

}  // namespace tvd
}  // namespace alvidaa
