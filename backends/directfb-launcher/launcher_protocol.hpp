#pragma once

// TV Runtime IPC Protocol v1 (alvidaa-tvd.sock) for executable Lane 4 launchers.
//
// Newline-delimited JSON-RPC over a local Unix domain socket (default
// /dev/shm/alvidaa-tvd.sock, configurable via --tvd-socket and passed to
// spawned launchers as ALVIDAA_TVD_SOCK).
//
// Queries:
//   hello, frame.ready, catalog.list, inputs.list, settings.get, launchers.list
// Actions:
//   app.launch, input.switch, settings.set, settings.open_stock, launcher.select
// Pushed events (server -> clients):
//   input.changed, catalog.updated, session.suspend, session.resume, key.event

#include "alvidaa/vendor/picojson.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace alvidaa {
namespace tvd {

static const uint32_t kProtocolVersion = 1;
static const size_t kMaxLineBytes = 65536;
static const size_t kMaxClients = 16;

struct TvdCallbacks {
    std::function<picojson::object(const picojson::object& params)> on_hello;
    std::function<picojson::object(const picojson::object& params, std::string& err)> on_frame_ready;
    std::function<picojson::object(std::string& err)> on_catalog_list;
    std::function<picojson::object(std::string& err)> on_inputs_list;
    std::function<picojson::object(const picojson::object& params, std::string& err)> on_settings_get;
    std::function<picojson::object(std::string& err)> on_launchers_list;

    std::function<picojson::object(const picojson::object& params, std::string& err)> on_app_launch;
    std::function<picojson::object(const picojson::object& params, std::string& err)> on_input_switch;
    std::function<picojson::object(const picojson::object& params, std::string& err)> on_settings_set;
    std::function<picojson::object(std::string& err)> on_settings_open_stock;
    std::function<picojson::object(const picojson::object& params, std::string& err)> on_launcher_select;
};

inline picojson::array default_capabilities() {
    static const char* const kCaps[] = {
        "hello",
        "frame.ready",
        "catalog.list",
        "inputs.list",
        "settings.get",
        "settings.set",
        "settings.open_stock",
        "launchers.list",
        "launcher.select",
        "app.launch",
        "input.switch",
        "events.push"
    };
    picojson::array caps;
    for (size_t i = 0; i < sizeof(kCaps) / sizeof(kCaps[0]); ++i) {
        caps.push_back(picojson::value(std::string(kCaps[i])));
    }
    return caps;
}

inline picojson::object make_error_response(const picojson::value& id, int code, const std::string& message) {
    picojson::object err;
    err["code"] = picojson::value(static_cast<double>(code));
    err["message"] = picojson::value(message);
    picojson::object resp;
    resp["jsonrpc"] = picojson::value(std::string("2.0"));
    resp["id"] = id;
    resp["error"] = picojson::value(err);
    return resp;
}

inline picojson::object make_result_response(const picojson::value& id, const picojson::object& result) {
    picojson::object resp;
    resp["jsonrpc"] = picojson::value(std::string("2.0"));
    resp["id"] = id;
    resp["result"] = picojson::value(result);
    return resp;
}

inline picojson::object make_event_message(const std::string& event, const picojson::object& params) {
    picojson::object msg;
    msg["jsonrpc"] = picojson::value(std::string("2.0"));
    msg["event"] = picojson::value(event);
    msg["params"] = picojson::value(params);
    return msg;
}

// Dispatch a single decoded RPC request object and return the response object.
// Shared cleanly by Unix socket transport and stdin/stdout fmtv-pipe action bridge.
inline picojson::object dispatch_rpc_object(const picojson::object& req, const TvdCallbacks& cb) {
    picojson::value id;
    picojson::object::const_iterator id_it = req.find("id");
    if (id_it != req.end()) id = id_it->second;

    picojson::object::const_iterator m_it = req.find("method");
    if (m_it == req.end() || !m_it->second.is<std::string>()) {
        return make_error_response(id, -32600, "missing or invalid method");
    }
    const std::string& method = m_it->second.get<std::string>();

    picojson::object params;
    picojson::object::const_iterator p_it = req.find("params");
    if (p_it != req.end()) {
        if (!p_it->second.is<picojson::object>()) {
            return make_error_response(id, -32602, "params must be an object");
        }
        params = p_it->second.get<picojson::object>();
    }

    std::string err;
    if (method == "hello") {
        picojson::object res;
        if (cb.on_hello) {
            res = cb.on_hello(params);
        } else {
            res["protocolVersion"] = picojson::value(static_cast<double>(kProtocolVersion));
            res["minProtocol"] = picojson::value(1.0);
            res["server"] = picojson::value(std::string("alvidaa-tvd"));
            res["capabilities"] = picojson::value(default_capabilities());
        }
        return make_result_response(id, res);
    }
    if (method == "frame.ready") {
        if (!cb.on_frame_ready) {
            picojson::object res;
            res["ok"] = picojson::value(true);
            return make_result_response(id, res);
        }
        picojson::object res = cb.on_frame_ready(params, err);
        if (!err.empty()) return make_error_response(id, -32000, err);
        return make_result_response(id, res);
    }
    if (method == "catalog.list") {
        if (!cb.on_catalog_list) return make_error_response(id, -32601, "catalog.list unsupported");
        picojson::object res = cb.on_catalog_list(err);
        if (!err.empty()) return make_error_response(id, -32000, err);
        return make_result_response(id, res);
    }
    if (method == "inputs.list") {
        if (!cb.on_inputs_list) return make_error_response(id, -32601, "inputs.list unsupported");
        picojson::object res = cb.on_inputs_list(err);
        if (!err.empty()) return make_error_response(id, -32000, err);
        return make_result_response(id, res);
    }
    if (method == "settings.get") {
        if (!cb.on_settings_get) return make_error_response(id, -32601, "settings.get unsupported");
        picojson::object res = cb.on_settings_get(params, err);
        if (!err.empty()) return make_error_response(id, -32000, err);
        return make_result_response(id, res);
    }
    if (method == "launchers.list") {
        if (!cb.on_launchers_list) return make_error_response(id, -32601, "launchers.list unsupported");
        picojson::object res = cb.on_launchers_list(err);
        if (!err.empty()) return make_error_response(id, -32000, err);
        return make_result_response(id, res);
    }
    if (method == "app.launch") {
        if (!cb.on_app_launch) return make_error_response(id, -32601, "app.launch unsupported");
        picojson::object res = cb.on_app_launch(params, err);
        if (!err.empty()) return make_error_response(id, -32001, err);
        return make_result_response(id, res);
    }
    if (method == "input.switch") {
        if (!cb.on_input_switch) return make_error_response(id, -32601, "input.switch unsupported");
        picojson::object res = cb.on_input_switch(params, err);
        if (!err.empty()) return make_error_response(id, -32002, err);
        return make_result_response(id, res);
    }
    if (method == "settings.set") {
        if (!cb.on_settings_set) return make_error_response(id, -32601, "settings.set unsupported");
        picojson::object res = cb.on_settings_set(params, err);
        if (!err.empty()) return make_error_response(id, -32003, err);
        return make_result_response(id, res);
    }
    if (method == "settings.open_stock") {
        if (!cb.on_settings_open_stock) return make_error_response(id, -32601, "settings.open_stock unsupported");
        picojson::object res = cb.on_settings_open_stock(err);
        if (!err.empty()) return make_error_response(id, -32004, err);
        return make_result_response(id, res);
    }
    if (method == "launcher.select") {
        if (!cb.on_launcher_select) return make_error_response(id, -32601, "launcher.select unsupported");
        picojson::object res = cb.on_launcher_select(params, err);
        if (!err.empty()) return make_error_response(id, -32005, err);
        return make_result_response(id, res);
    }

    return make_error_response(id, -32601, "unknown method: " + method);
}

class TvdServer {
public:
    struct Client {
        int fd;
        std::string rx_buf;
        Client() : fd(-1) {}
        explicit Client(int f) : fd(f) {}
    };

    TvdServer() : listen_fd_(-1) {}
    ~TvdServer() { stop(); }

    bool start(const std::string& socket_path,
               uid_t client_uid,
               bool set_client_ownership,
               std::string& err) {
        stop();
        err.clear();
        if (socket_path.empty() || socket_path.size() >= sizeof(sockaddr_un().sun_path)) {
            err = "tvd socket path empty or too long";
            return false;
        }
        int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) {
            err = std::string("socket(AF_UNIX) failed: ") + std::strerror(errno);
            return false;
        }
        if (!set_nonblock_cloexec(fd)) {
            close(fd);
            err = "failed to configure nonblocking socket";
            return false;
        }
        unlink(socket_path.c_str());

        struct sockaddr_un addr = {};
        addr.sun_family = AF_UNIX;
        std::strncpy(addr.sun_path, socket_path.c_str(), sizeof(addr.sun_path) - 1);
        if (bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
            err = std::string("bind(") + socket_path + ") failed: " + std::strerror(errno);
            close(fd);
            return false;
        }
        if (set_client_ownership && geteuid() == 0) {
            if (chown(socket_path.c_str(), client_uid, static_cast<gid_t>(client_uid)) != 0) {
                err = std::string("chown(") + socket_path + ") failed: " + std::strerror(errno);
                close(fd);
                unlink(socket_path.c_str());
                return false;
            }
        }
        chmod(socket_path.c_str(), 0660);
        if (listen(fd, 8) != 0) {
            err = std::string("listen failed: ") + std::strerror(errno);
            close(fd);
            unlink(socket_path.c_str());
            return false;
        }
        listen_fd_ = fd;
        socket_path_ = socket_path;
        return true;
    }

    void stop() {
        for (size_t i = 0; i < clients_.size(); ++i) {
            if (clients_[i].fd >= 0) close(clients_[i].fd);
        }
        clients_.clear();
        if (listen_fd_ >= 0) {
            close(listen_fd_);
            listen_fd_ = -1;
        }
        if (!socket_path_.empty()) {
            unlink(socket_path_.c_str());
            socket_path_.clear();
        }
    }

    void set_callbacks(const TvdCallbacks& cb) { cb_ = cb; }
    int listen_fd() const { return listen_fd_; }
    const std::string& socket_path() const { return socket_path_; }
    size_t client_count() const { return clients_.size(); }

    void collect_fds(std::vector<int>& out) const {
        if (listen_fd_ >= 0) out.push_back(listen_fd_);
        for (size_t i = 0; i < clients_.size(); ++i) {
            if (clients_[i].fd >= 0) out.push_back(clients_[i].fd);
        }
    }

    void accept_pending() {
        if (listen_fd_ < 0) return;
        for (;;) {
            int cfd = accept(listen_fd_, nullptr, nullptr);
            if (cfd < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (clients_.size() >= kMaxClients || !set_nonblock_cloexec(cfd)) {
                close(cfd);
                continue;
            }
            clients_.push_back(Client(cfd));
        }
    }

    void handle_readable(int fd) {
        if (fd == listen_fd_) {
            accept_pending();
            return;
        }
        for (size_t i = 0; i < clients_.size(); ++i) {
            if (clients_[i].fd != fd) continue;
            if (!read_client(clients_[i])) {
                close(clients_[i].fd);
                clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(i));
            }
            return;
        }
    }

    void broadcast_event(const std::string& event, const picojson::object& params) {
        if (clients_.empty()) return;
        std::string line = picojson::value(make_event_message(event, params)).serialize();
        line.push_back('\n');
        for (size_t i = 0; i < clients_.size(); ) {
            if (!write_best_effort(clients_[i].fd, line)) {
                close(clients_[i].fd);
                clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }

private:
    static bool set_nonblock_cloexec(int fd) {
        int fl = fcntl(fd, F_GETFL);
        if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) != 0) return false;
        int fdfl = fcntl(fd, F_GETFD);
        if (fdfl < 0 || fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC) != 0) return false;
        return true;
    }

    static bool write_best_effort(int fd, const std::string& data) {
        size_t off = 0;
        int retries = 0;
        while (off < data.size()) {
            ssize_t n = write(fd, data.data() + off, data.size() - off);
            if (n < 0) {
                if (errno == EINTR) continue;
                if ((errno == EAGAIN || errno == EWOULDBLOCK) && retries++ < 8) {
                    usleep(2000);
                    continue;
                }
                return false;
            }
            off += static_cast<size_t>(n);
        }
        return true;
    }

    bool read_client(Client& c) {
        char buf[4096];
        for (;;) {
            ssize_t n = read(c.fd, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR) continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                return false;
            }
            if (n == 0) return false;
            if (c.rx_buf.size() + static_cast<size_t>(n) > kMaxLineBytes * 2) return false;
            c.rx_buf.append(buf, static_cast<size_t>(n));
            size_t nl = 0;
            while ((nl = c.rx_buf.find('\n')) != std::string::npos) {
                std::string line = c.rx_buf.substr(0, nl);
                c.rx_buf.erase(0, nl + 1);
                if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
                if (line.empty()) continue;
                if (line.size() > kMaxLineBytes) {
                    std::string out = picojson::value(
                        make_error_response(picojson::value(), -32600, "request too large")).serialize() + "\n";
                    if (!write_best_effort(c.fd, out)) return false;
                    continue;
                }
                picojson::value v;
                std::string perr = picojson::parse(v, line);
                picojson::object resp;
                if (!perr.empty() || !v.is<picojson::object>()) {
                    resp = make_error_response(picojson::value(), -32700, "parse error");
                } else {
                    resp = dispatch_rpc_object(v.get<picojson::object>(), cb_);
                }
                std::string out = picojson::value(resp).serialize();
                out.push_back('\n');
                if (!write_best_effort(c.fd, out)) return false;
            }
        }
        return true;
    }

    int listen_fd_;
    std::string socket_path_;
    std::vector<Client> clients_;
    TvdCallbacks cb_;
};

}  // namespace tvd
}  // namespace alvidaa
