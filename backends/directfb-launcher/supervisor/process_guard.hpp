#pragma once

// Process identity verification, reversible bind-mount override, stock hisenseUI
// restore, boot-scoped crash-loop guard, and independent forked fallback watchdog
// for the standalone C++ DirectFB launcher supervisor.
// Replaces takeover.cjs + restore-stock.cjs + fmtv-guard.sh with zero Node deps.

#include "hex_json.hpp"
#include "sha256.hpp"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace alvidaa {
namespace supervisor {

inline uint64_t monotonic_ms() {
    struct timespec ts = {};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1000000u;
}

inline uint64_t wall_ms() {
    struct timespec ts = {};
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
    return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1000000u;
}

inline void sleep_ms(uint64_t ms) {
    struct timespec req = {};
    req.tv_sec = static_cast<time_t>(ms / 1000u);
    req.tv_nsec = static_cast<long>((ms % 1000u) * 1000000u);
    while (nanosleep(&req, &req) != 0 && errno == EINTR) {}
}

struct ProcIdentity {
    bool valid;
    pid_t pid;
    std::string start;
    std::string exe;
    uid_t uids[4];
    bool has_uids;

    ProcIdentity() : valid(false), pid(0), has_uids(false) {
        uids[0] = uids[1] = uids[2] = uids[3] = 0;
    }

    bool all_uids_equal(uid_t expected) const {
        if (!has_uids) return false;
        return uids[0] == expected && uids[1] == expected &&
               uids[2] == expected && uids[3] == expected;
    }
};

inline bool same_identity(const ProcIdentity& a, const ProcIdentity& b) {
    return a.valid && b.valid && a.pid == b.pid && a.start == b.start && a.exe == b.exe;
}

inline bool read_symlink_path(const std::string& path, std::string& out) {
    char buf[4096];
    ssize_t n = readlink(path.c_str(), buf, sizeof(buf) - 1);
    if (n <= 0) return false;
    buf[n] = '\0';
    out.assign(buf, static_cast<size_t>(n));
    return true;
}

// Resolves the symlinks in an absolute profile path the way the kernel reports it
// (readlink /proc/PID/exe, mountinfo). On MTK9655 /opt and /usr/local/bin are
// symlinks into /mnt/tvroot (rtype-cpu). Only links a less privileged user cannot
// have planted are followed: the link and the directory holding it must be owned by
// root (or trusted_uid, host tests only) and that directory must not be group or
// world writable; anything else is an error, never a silent redirect. A missing
// component ends resolution and the rest is kept literally. Existing components must
// be trusted; sticky shared directories can contain trusted, non-replaceable entries.
inline bool resolve_trusted_path(const std::string& path, uid_t trusted_uid, std::string& out, std::string& err) {
    if (path.empty() || path[0] != '/') {
        err = "not an absolute path: " + path;
        return false;
    }
    auto split = [](const std::string& p, std::deque<std::string>& parts, bool front) {
        std::vector<std::string> items;
        size_t pos = 0;
        while (pos <= p.size()) {
            size_t slash = p.find('/', pos);
            if (slash == std::string::npos) slash = p.size();
            std::string c = p.substr(pos, slash - pos);
            if (!c.empty() && c != ".") items.push_back(c);
            pos = slash + 1;
        }
        if (front) parts.insert(parts.begin(), items.begin(), items.end());
        else parts.insert(parts.end(), items.begin(), items.end());
    };
    auto owner_ok = [&](uid_t uid) { return uid == 0 || uid == trusted_uid; };
    std::deque<std::string> todo;
    split(path, todo, false);
    std::string cur;  // resolved so far, no symlinks; "" is "/"
    int links = 0;
    while (!todo.empty()) {
        const std::string c = todo.front();
        todo.pop_front();
        if (c == "..") {
            size_t slash = cur.rfind('/');
            cur = (slash == std::string::npos) ? std::string() : cur.substr(0, slash);
            continue;
        }
        const std::string next = cur + "/" + c;
        struct stat st = {};
        if (lstat(next.c_str(), &st) != 0) {
            if (errno != ENOENT && errno != ENOTDIR) {
                err = "cannot inspect " + next + ": " + std::strerror(errno);
                return false;
            }
            out = next;
            for (size_t i = 0; i < todo.size(); ++i) out += "/" + todo[i];
            return true;
        }
        if (!S_ISLNK(st.st_mode)) {
            if (!owner_ok(st.st_uid) || ((st.st_mode & 0022) && !(S_ISDIR(st.st_mode) && (st.st_mode & S_ISVTX)))) {
                err = "untrusted rollback path component: " + next;
                return false;
            }
            cur = next;
            continue;
        }
        if (++links > 16) {
            err = "too many symlinks in " + path;
            return false;
        }
        struct stat dir = {};
        const std::string parent = cur.empty() ? std::string("/") : cur;
        if (lstat(parent.c_str(), &dir) != 0 || !owner_ok(st.st_uid) || !owner_ok(dir.st_uid) ||
            (dir.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
            err = "untrusted symlink in profile path: " + next;
            return false;
        }
        std::string target;
        if (!read_symlink_path(next, target) || target.empty()) {
            err = "cannot read symlink " + next;
            return false;
        }
        if (target[0] == '/') cur.clear();
        split(target, todo, true);
    }
    out = cur.empty() ? std::string("/") : cur;
    return true;
}

inline ProcIdentity read_proc_identity(const std::string& proc_root, pid_t pid) {
    ProcIdentity id;
    if (pid <= 0) return id;
    std::string base = proc_root + "/" + std::to_string(static_cast<long>(pid));
    std::string stat_text;
    if (!read_proc_file(base + "/stat", stat_text, 16384)) return id;
    size_t rparen = stat_text.rfind(')');
    if (rparen == std::string::npos || rparen + 2 >= stat_text.size()) return id;
    std::istringstream ss(stat_text.substr(rparen + 2));
    std::string field;
    // After ') ', field 0 is state (stat field 3); index 19 is starttime (stat field 22).
    for (int i = 0; i <= 19; ++i) {
        if (!(ss >> field)) return id;
    }
    std::string exe;
    if (!read_symlink_path(base + "/exe", exe)) return id;

    std::string status_text;
    if (read_proc_file(base + "/status", status_text, 65536)) {
        size_t pos = status_text.find("\nUid:");
        if (pos == std::string::npos && status_text.compare(0, 4, "Uid:") == 0) pos = 0;
        else if (pos != std::string::npos) pos += 1;
        if (pos != std::string::npos) {
            size_t nl = status_text.find('\n', pos);
            std::string line = status_text.substr(pos + 4, nl == std::string::npos ? std::string::npos : nl - (pos + 4));
            std::istringstream us(line);
            unsigned long u0 = 0, u1 = 0, u2 = 0, u3 = 0;
            if (us >> u0 >> u1 >> u2 >> u3) {
                id.uids[0] = static_cast<uid_t>(u0);
                id.uids[1] = static_cast<uid_t>(u1);
                id.uids[2] = static_cast<uid_t>(u2);
                id.uids[3] = static_cast<uid_t>(u3);
                id.has_uids = true;
            }
        }
    }

    id.valid = true;
    id.pid = pid;
    id.start = field;
    id.exe = exe;
    return id;
}

inline std::vector<ProcIdentity> scan_processes_by_exe(const std::string& proc_root,
                                                       const std::string& target_exe) {
    std::vector<ProcIdentity> out;
    DIR* dir = opendir(proc_root.c_str());
    if (!dir) return out;
    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        if (!is_decimal_digits(name, 1, 10, false)) continue;
        uint64_t p = 0;
        if (!parse_u64_strict(name, p) || p == 0) continue;
        ProcIdentity id = read_proc_identity(proc_root, static_cast<pid_t>(p));
        if (id.valid && id.exe == target_exe) out.push_back(id);
    }
    closedir(dir);
    return out;
}

inline std::vector<ProcIdentity> scan_processes_by_exes(const std::string& proc_root,
                                                        const std::vector<std::string>& target_exes) {
    std::vector<ProcIdentity> out;
    if (target_exes.empty()) return out;
    DIR* dir = opendir(proc_root.c_str());
    if (!dir) return out;
    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        if (!is_decimal_digits(name, 1, 10, false)) continue;
        uint64_t p = 0;
        if (!parse_u64_strict(name, p) || p == 0) continue;
        ProcIdentity id = read_proc_identity(proc_root, static_cast<pid_t>(p));
        if (!id.valid) continue;
        for (size_t i = 0; i < target_exes.size(); ++i) {
            if (id.exe == target_exes[i]) {
                out.push_back(id);
                break;
            }
        }
    }
    closedir(dir);
    return out;
}

inline bool owned_kill(const std::string& proc_root, const ProcIdentity& expected, int sig) {
    if (!expected.valid) return false;
    ProcIdentity cur = read_proc_identity(proc_root, expected.pid);
    if (!same_identity(cur, expected)) return false;
    return kill(expected.pid, sig) == 0;
}

inline bool stop_owned_process(const std::string& proc_root,
                               const ProcIdentity& target,
                               uint64_t term_wait_ms = 4000,
                               uint64_t kill_wait_ms = 2000) {
    if (!target.valid) return true;
    if (!same_identity(read_proc_identity(proc_root, target.pid), target)) return true;
    owned_kill(proc_root, target, SIGTERM);
    uint64_t deadline = monotonic_ms() + term_wait_ms;
    while (monotonic_ms() < deadline) {
        if (!same_identity(read_proc_identity(proc_root, target.pid), target)) return true;
        sleep_ms(100);
    }
    owned_kill(proc_root, target, SIGKILL);
    deadline = monotonic_ms() + kill_wait_ms;
    while (monotonic_ms() < deadline) {
        if (!same_identity(read_proc_identity(proc_root, target.pid), target)) return true;
        sleep_ms(100);
    }
    return !same_identity(read_proc_identity(proc_root, target.pid), target);
}

inline uint64_t read_mem_available_kib(const std::string& meminfo_path) {
    std::string text;
    if (!read_proc_file(meminfo_path, text, 65536)) return 0;
    std::istringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.compare(0, 13, "MemAvailable:") == 0) {
            std::istringstream ls(line.substr(13));
            uint64_t kib = 0;
            if (ls >> kib) return kib;
        }
    }
    return 0;
}

inline std::string read_boot_id(const std::string& boot_id_path) {
    std::string text;
    if (!read_proc_file(boot_id_path, text, 1024)) return std::string();
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

inline bool is_mountpoint_in_mountinfo(const std::string& mountinfo_path, const std::string& target) {
    std::string text;
    if (!read_proc_file(mountinfo_path, text, 262144) || text.empty()) return true;  // cannot prove unmounted
    std::istringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        std::istringstream ls(line);
        std::string f0, f1, f2, f3, f4;
        if (ls >> f0 >> f1 >> f2 >> f3 >> f4) {
            if (f4 == target) return true;
        }
    }
    return false;
}

inline bool write_atomic_file(const std::string& path, const std::string& data, mode_t mode) {
    std::string tmp = path + ".tmp." + std::to_string(static_cast<long>(getpid()));
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
    if (fd < 0) return false;
    size_t off = 0;
    bool ok = true;
    while (off < data.size()) {
        ssize_t n = write(fd, data.data() + off, data.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        off += static_cast<size_t>(n);
    }
    if (ok && (fchmod(fd, mode) != 0 || fsync(fd) != 0)) ok = false;
    close(fd);
    if (ok && rename(tmp.c_str(), path.c_str()) == 0) return true;
    unlink(tmp.c_str());
    return false;
}

struct GuardConfig {
    std::string proc_root;
    std::string mountinfo_path;
    std::string boot_id_path;
    std::string meminfo_path;
    std::string startgui_path;
    std::string secure_exec_path;
    std::string secure_exec_arg;
    std::string secure_exec_sha256;
    std::string hisense_ui_exe;
    std::vector<std::string> stock_ui_exes;
    std::vector<std::string> lower_exes;
    uid_t ui_uid;
    std::string runtime_dir;
    std::string boot_state_dir;
    std::string stop_file;
    std::string pid_file;
    bool require_lower_baseline;
    bool require_stock_uid311;
    bool require_ui_uid311;
    bool pin_secure_exec;
    bool check_memory_floor;
    uint64_t pre_takeover_kib;
    uint64_t runtime_mem_kib;
    uint64_t first_frame_timeout_ms;
    uint64_t heartbeat_ms;
    uint64_t catalog_refresh_ms;
    uint64_t stock_wait_before_explicit_ms;
    uint64_t stock_wait_total_ms;
    // Owner (besides root) trusted for symlinks in profile paths: 0 on the TV,
    // the test user's uid under --test-relaxed.
    uid_t trusted_path_uid;
    // Literal profile path -> trusted resolution (resolve_guard_paths). Entries
    // only differ from their key on firmware whose system dirs are symlinks.
    std::map<std::string, std::string> resolved_paths;
    // Profile restoreStrategy "reboot": stock cannot restart in place (MTK9655,
    // rtype-cpu), so a restore ends in a controlled, marker-guarded reboot.
    bool restore_reboot;
    std::string reboot_command;
    uint64_t reboot_observe_ms;
    std::string diag_shm_dir;
    // Non-empty ONLY in offline host tests (never touches /opt or /usr/local).
    std::string sim_mount_file;
    // Non-empty ONLY in offline host tests: a controlled reboot writes its reason here.
    std::string sim_reboot_file;

    GuardConfig()
        : proc_root("/proc"),
          mountinfo_path("/proc/self/mountinfo"),
          boot_id_path("/proc/sys/kernel/random/boot_id"),
          meminfo_path("/proc/meminfo"),
          startgui_path("/opt/hisenseUI/startgui.sh"),
          secure_exec_path("/usr/local/bin/secure_exec"),
          secure_exec_arg("hisenseUI"),
          secure_exec_sha256("56d583ec6362d1c601d9da91d684fd30ca492c229d3e710fb36931506e63d06f"),
          hisense_ui_exe("/opt/hisenseUI/bin/hisenseUI"),
          ui_uid(311),
          runtime_dir("/dev/shm"),
          boot_state_dir("/var/local/alvidaa/directfb/runtime"),
          require_lower_baseline(true),
          require_stock_uid311(true),
          require_ui_uid311(true),
          pin_secure_exec(true),
          check_memory_floor(true),
          pre_takeover_kib(65536),
          runtime_mem_kib(196608),
          first_frame_timeout_ms(20000),
          heartbeat_ms(500),
          catalog_refresh_ms(2000),
          stock_wait_before_explicit_ms(20000),
          stock_wait_total_ms(30000),
          trusted_path_uid(0),
          restore_reboot(false),
          reboot_command("/sbin/reboot"),
          reboot_observe_ms(8000),
          diag_shm_dir("/dev/shm/shm_tmp") {
        lower_exes.push_back("/usr/local/bin/systemserver");
        lower_exes.push_back("/usr/local/bin/tvmain");
        lower_exes.push_back("/basic/app_man");
    }

    // The literal profile path plus its trusted resolution when that differs.
    std::vector<std::string> path_aliases(const std::string& literal) const {
        std::vector<std::string> out;
        out.reserve(2);
        out.push_back(literal);
        std::map<std::string, std::string>::const_iterator it = resolved_paths.find(literal);
        if (it != resolved_paths.end() && it->second != literal) out.push_back(it->second);
        return out;
    }

    std::string resolved_path(const std::string& literal) const {
        std::map<std::string, std::string>::const_iterator it = resolved_paths.find(literal);
        return it == resolved_paths.end() ? literal : it->second;
    }

    // Where the bind mount goes and where mountinfo reports it.
    std::string startgui_real_path() const { return resolved_path(startgui_path); }

    std::vector<std::string> configured_stock_ui_exes() const {
        if (!stock_ui_exes.empty()) return stock_ui_exes;
        std::vector<std::string> one;
        if (!hisense_ui_exe.empty()) one.push_back(hisense_ui_exe);
        return one;
    }

    std::vector<std::string> effective_stock_ui_exes() const {
        std::vector<std::string> out;
        const std::vector<std::string> configured = configured_stock_ui_exes();
        for (size_t i = 0; i < configured.size(); ++i) {
            const std::vector<std::string> aliases = path_aliases(configured[i]);
            out.insert(out.end(), aliases.begin(), aliases.end());
        }
        return out;
    }
};

// Resolves every profile path the supervisor compares with what the kernel reports:
// the stock GUI and lower-service executables and the startgui.sh bind-mount target.
inline bool resolve_guard_paths(GuardConfig& cfg, std::string& err) {
    std::vector<std::string> paths = cfg.configured_stock_ui_exes();
    paths.insert(paths.end(), cfg.lower_exes.begin(), cfg.lower_exes.end());
    paths.push_back(cfg.startgui_path);
    paths.push_back(cfg.secure_exec_path);
    cfg.resolved_paths.clear();
    for (size_t i = 0; i < paths.size(); ++i) {
        std::string real;
        if (!resolve_trusted_path(paths[i], cfg.trusted_path_uid, real, err)) return false;
        cfg.resolved_paths[paths[i]] = real;
    }
    return true;
}

struct FallbackMarker {
    bool valid;
    std::string boot_id;
    std::string reason;
    bool recovered;
    uint64_t timestamp_ms;

    FallbackMarker() : valid(false), recovered(false), timestamp_ms(0) {}
};

inline std::string fallback_marker_path(const GuardConfig& cfg) {
    return cfg.boot_state_dir + "/fallback.json";
}

inline FallbackMarker read_fallback_marker(const GuardConfig& cfg) {
    FallbackMarker out;
    std::string raw;
    if (!read_proc_file(fallback_marker_path(cfg), raw, 16384)) return out;
    picojson::value v;
    if (!parse_json(raw, v) || !v.is<picojson::object>()) return out;
    const picojson::object& o = v.get<picojson::object>();
    if (!json_string(o, "bootId", out.boot_id) || out.boot_id.empty()) return out;
    json_string(o, "reason", out.reason);
    json_bool(o, "recovered", out.recovered);
    picojson::object::const_iterator ts_it = o.find("timestampMs");
    if (ts_it != o.end() && ts_it->second.is<double>()) {
        out.timestamp_ms = static_cast<uint64_t>(ts_it->second.get<double>());
    }
    out.valid = true;
    return out;
}

inline bool write_fallback_marker(const GuardConfig& cfg,
                                  const std::string& boot_id,
                                  const std::string& reason,
                                  bool recovered) {
    if (cfg.boot_state_dir.empty()) return false;
    mkdir(cfg.boot_state_dir.c_str(), 0700);
    picojson::object o;
    o["bootId"] = picojson::value(boot_id);
    o["reason"] = picojson::value(reason);
    o["recovered"] = picojson::value(recovered);
    o["timestampMs"] = picojson::value(double(wall_ms()));
    return write_atomic_file(fallback_marker_path(cfg), picojson::value(o).serialize() + "\n", 0600);
}

// mountinfo lists the real path of a bind mount; accept the literal path too.
inline bool startgui_in_mountinfo(const GuardConfig& cfg) {
    const std::vector<std::string> aliases = cfg.path_aliases(cfg.startgui_path);
    for (size_t i = 0; i < aliases.size(); ++i) {
        if (is_mountpoint_in_mountinfo(cfg.mountinfo_path, aliases[i])) return true;
    }
    return false;
}

inline bool is_override_mounted(const GuardConfig& cfg) {
    if (!cfg.sim_mount_file.empty()) {
        struct stat st = {};
        return lstat(cfg.sim_mount_file.c_str(), &st) == 0;
    }
    return startgui_in_mountinfo(cfg);
}

inline bool mount_startgui_override(const GuardConfig& cfg,
                                    const std::string& override_path,
                                    std::string& err) {
    if (is_override_mounted(cfg)) {
        err = "existing startgui override";
        return false;
    }
    if (!cfg.sim_mount_file.empty()) {
        // Offline host test simulation: refuse if target looks like a real TV system path.
        const std::vector<std::string> aliases = cfg.path_aliases(cfg.startgui_path);
        for (size_t i = 0; i < aliases.size(); ++i) {
            if (aliases[i].compare(0, 5, "/opt/") == 0 || aliases[i].compare(0, 11, "/usr/local/") == 0 ||
                aliases[i].compare(0, 12, "/mnt/tvroot/") == 0) {
                err = "sim-mount refused on system path";
                return false;
            }
        }
        if (!write_atomic_file(cfg.sim_mount_file, override_path + "\n", 0600)) {
            err = "sim-mount write failed";
            return false;
        }
        return true;
    }
    const std::string target = cfg.startgui_real_path();
    if (mount(override_path.c_str(), target.c_str(), nullptr, MS_BIND, nullptr) != 0) {
        err = std::string("mount --bind failed: ") + std::strerror(errno);
        return false;
    }
    struct stat a = {}, b = {};
    if (stat(override_path.c_str(), &a) != 0 || stat(target.c_str(), &b) != 0 ||
        a.st_dev != b.st_dev || a.st_ino != b.st_ino) {
        umount2(target.c_str(), 0);
        err = "override not mounted";
        return false;
    }
    return true;
}

inline bool unmount_startgui_override(const GuardConfig& cfg,
                                      const std::string& override_path,
                                      const std::string& expected_original_hash,
                                      std::string& err) {
    if (!cfg.sim_mount_file.empty()) {
        std::string content;
        if (read_proc_file(cfg.sim_mount_file, content, 4096)) {
            while (!content.empty() && (content.back() == '\n' || content.back() == '\r')) content.pop_back();
            if (!override_path.empty() && content != override_path) {
                err = "unowned sim launch override";
                return false;
            }
            unlink(cfg.sim_mount_file.c_str());
        }
    } else if (startgui_in_mountinfo(cfg)) {
        const std::string target = cfg.startgui_real_path();
        if (!override_path.empty()) {
            struct stat a = {}, b = {};
            if (stat(override_path.c_str(), &a) != 0 || stat(target.c_str(), &b) != 0 ||
                a.st_dev != b.st_dev || a.st_ino != b.st_ino) {
                err = "unowned launch override";
                return false;
            }
        }
        if (umount2(target.c_str(), 0) != 0) {
            if (startgui_in_mountinfo(cfg)) {
                err = std::string("umount failed: ") + std::strerror(errno);
                return false;
            }
        }
    }
    if (is_override_mounted(cfg)) {
        err = "override still mounted";
        return false;
    }
    if (!expected_original_hash.empty()) {
        std::string current_hash;
        if (!sha256_file(cfg.startgui_real_path(), current_hash, 1024u * 1024u) ||
            current_hash != expected_original_hash) {
            err = "original launch script hash mismatch after unmount";
            return false;
        }
    }
    return true;
}

struct RestorePlan {
    std::string override_path;
    std::string original_hash;
    std::string boot_id;
    std::string restart_claim_path;
    std::vector<ProcIdentity> lower;
    ProcIdentity ui_child;
    // Stock was stopped (or may have been) by this session: under restoreStrategy
    // "reboot" a stock GUI seen afterwards is an APM respawn, not a restored stock.
    bool takeover;

    RestorePlan() : takeover(false) {}
};

struct RestoreResult {
    bool ok;
    bool override_removed;
    bool explicit_stock_launch;
    bool lower_unchanged;
    bool same_boot;
    bool reboot_required;
    pid_t stock_pid;
    std::string error;

    RestoreResult()
        : ok(false),
          override_removed(false),
          explicit_stock_launch(false),
          lower_unchanged(true),
          same_boot(true),
          reboot_required(false),
          stock_pid(0) {}

    std::string to_json() const {
        picojson::object o;
        o["ok"] = picojson::value(ok);
        o["overrideRemoved"] = picojson::value(override_removed);
        o["explicitStockLaunch"] = picojson::value(explicit_stock_launch);
        o["lowerUnchanged"] = picojson::value(lower_unchanged);
        o["sameBoot"] = picojson::value(same_boot);
        if (reboot_required) o["rebootRequired"] = picojson::value(true);
        if (stock_pid > 0) o["stockPid"] = picojson::value(double(stock_pid));
        if (!error.empty()) o["error"] = picojson::value(error);
        return picojson::value(o).serialize();
    }
};

inline bool check_lower_unchanged(const GuardConfig& cfg, const std::vector<ProcIdentity>& lower) {
    if (!cfg.require_lower_baseline) return true;
    for (size_t i = 0; i < lower.size(); ++i) {
        if (!same_identity(read_proc_identity(cfg.proc_root, lower[i].pid), lower[i])) {
            return false;
        }
    }
    return true;
}

// Bounded, idempotent stock restoration (C++ port of restore-stock.cjs).
// Never runs power/reset commands and never spawns a competing GUI. Under
// restoreStrategy "reboot" it only reports reboot_required; the caller decides
// whether controlled_reboot() may run.
inline RestoreResult restore_stock_gui(const GuardConfig& cfg, const RestorePlan& plan) {
    RestoreResult res;
    if (plan.ui_child.valid) {
        if (!stop_owned_process(cfg.proc_root, plan.ui_child, 4000, 2000)) {
            res.error = "replacement UI still alive";
            return res;
        }
    }

    GuardConfig checked = cfg;
    if (!resolve_guard_paths(checked, res.error)) return res;
    for (const auto& entry : checked.resolved_paths) {
        if (cfg.resolved_path(entry.first) != entry.second) {
            res.error = "rollback path identity changed; manual recovery required";
            return res;
        }
    }
    struct stat launch_script = {};
    if (lstat(cfg.startgui_real_path().c_str(), &launch_script) != 0 || !S_ISREG(launch_script.st_mode)) {
        res.error = "cannot verify original launch path; manual recovery required";
        return res;
    }
    if (is_override_mounted(cfg) && (plan.override_path.empty() || plan.original_hash.empty())) {
        res.error = "cannot prove ownership of launch override; manual recovery required";
        return res;
    }
    std::string umount_err;
    if (!unmount_startgui_override(cfg, plan.override_path, plan.original_hash, umount_err)) {
        res.error = umount_err;
        return res;
    }
    res.override_removed = true;

    if (cfg.restore_reboot) {
        // Without a takeover in this call, a stock GUI that is up and stays up with the
        // right credentials is already the restored state (for example --restore on a
        // TV that never ran the launcher this boot). Anything else needs the reboot.
        if (!plan.takeover) {
            std::vector<ProcIdentity> guis = scan_processes_by_exes(cfg.proc_root, cfg.effective_stock_ui_exes());
            if (guis.size() == 1 && (!cfg.require_stock_uid311 || guis[0].all_uids_equal(cfg.ui_uid))) {
                sleep_ms(2000);
                if (same_identity(read_proc_identity(cfg.proc_root, guis[0].pid), guis[0])) {
                    res.ok = true;
                    res.stock_pid = guis[0].pid;
                    return res;
                }
            }
        }
        res.reboot_required = true;
        res.error = "stock GUI does not restart in place on this profile (restoreStrategy reboot)";
        return res;
    }

    bool launched = false;
    uint64_t start_ms = monotonic_ms();
    uint64_t explicit_at = start_ms + cfg.stock_wait_before_explicit_ms;
    uint64_t deadline = start_ms + cfg.stock_wait_total_ms;

    for (;;) {
        std::vector<ProcIdentity> guis = scan_processes_by_exes(cfg.proc_root, cfg.effective_stock_ui_exes());
        if (guis.size() > 1) {
            res.error = "multiple stock GUI processes";
            return res;
        }
        if (guis.size() == 1) {
            if (cfg.require_stock_uid311 && !guis[0].all_uids_equal(cfg.ui_uid)) {
                res.error = "unexpected stock GUI credentials";
                return res;
            }
            res.lower_unchanged = check_lower_unchanged(cfg, plan.lower);
            res.same_boot = plan.boot_id.empty() || (read_boot_id(cfg.boot_id_path) == plan.boot_id);
            if (!res.lower_unchanged || !res.same_boot) {
                res.error = "lower services or boot changed";
                return res;
            }
            res.ok = true;
            res.stock_pid = guis[0].pid;
            res.explicit_stock_launch = launched;
            return res;
        }

        uint64_t now = monotonic_ms();
        if (!launched && now >= explicit_at && !plan.restart_claim_path.empty()) {
            if (cfg.pin_secure_exec) {
                std::string se_hash;
                if (!sha256_file(cfg.secure_exec_path, se_hash, 8u * 1024u * 1024u) ||
                    se_hash != cfg.secure_exec_sha256) {
                    res.error = "secure_exec pin changed";
                    return res;
                }
            }
            if (!check_lower_unchanged(cfg, plan.lower) ||
                (!plan.boot_id.empty() && read_boot_id(cfg.boot_id_path) != plan.boot_id)) {
                res.error = "baseline changed before stock launch";
                return res;
            }
            // Single-attempt claim shared with independent watchdog.
            int claim_fd = open(plan.restart_claim_path.c_str(),
                                O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
            if (claim_fd >= 0) {
                const char msg[] = "claimed\n";
                ssize_t unused = write(claim_fd, msg, sizeof(msg) - 1);
                (void)unused;
                close(claim_fd);
                launched = true;
                pid_t p = fork();
                if (p == 0) {
                    setsid();
                    int devnull = open("/dev/null", O_RDWR);
                    if (devnull >= 0) {
                        dup2(devnull, 0);
                        dup2(devnull, 1);
                        dup2(devnull, 2);
                        if (devnull > 2) close(devnull);
                    }
                    // Extract directory of startgui_path as cwd (e.g. /opt/hisenseUI)
                    size_t slash = cfg.startgui_path.rfind('/');
                    if (slash != std::string::npos && slash > 0) {
                        std::string dir = cfg.startgui_path.substr(0, slash);
                        int rc = chdir(dir.c_str());
                        (void)rc;
                    }
                    const std::string& arg1 = cfg.secure_exec_arg.empty() ? std::string("hisenseUI") : cfg.secure_exec_arg;
                    char* const argv[] = {
                        const_cast<char*>(cfg.secure_exec_path.c_str()),
                        const_cast<char*>(arg1.c_str()),
                        const_cast<char*>(cfg.startgui_path.c_str()),
                        nullptr
                    };
                    execv(cfg.secure_exec_path.c_str(), argv);
                    _exit(127);
                }
            } else if (errno != EEXIST) {
                res.error = std::string("restart claim failed: ") + std::strerror(errno);
                return res;
            }
        }

        if (now >= deadline) {
            res.error = "launch override removed, but stock GUI restoration deadline expired; no reset attempted";
            return res;
        }
        sleep_ms(100);
    }
}

// --- restoreStrategy "reboot" ---------------------------------------------------
// The marker lives in the boot-state dir, which is persistent on every profile
// that uses this strategy (MTK9655: /APPS, the only persistent location SELinux
// lets us write). It records the boot that asked for the reboot. The next boot
// consumes it: after a failure that boot stays on stock (cooldown), so every
// automatic reboot is followed by a stock boot and can never repeat by itself.
struct RebootMarker {
    bool valid;
    bool absent;
    std::string boot_id;
    std::string reason;
    bool failure;
    std::string consumed_boot_id;
    uint64_t timestamp_ms;

    RebootMarker() : valid(false), absent(false), failure(false), timestamp_ms(0) {}
};

inline std::string reboot_marker_path(const GuardConfig& cfg) {
    return cfg.boot_state_dir + "/reboot-restore.json";
}

inline RebootMarker read_reboot_marker(const GuardConfig& cfg) {
    RebootMarker out;
    std::string raw;
    FileReadPolicy policy;
    policy.max_bytes = 16384;
    policy.check_uid = true;
    policy.uid = geteuid();
    policy.check_nlink_one = true;
    policy.forbidden_mode_bits = 0022;
    int error = 0;
    if (!read_file_checked(reboot_marker_path(cfg), policy, raw, &error)) {
        out.absent = error == ENOENT;
        return out;
    }
    picojson::value v;
    if (!parse_json(raw, v) || !v.is<picojson::object>()) return out;
    const picojson::object& o = v.get<picojson::object>();
    if (!json_string(o, "bootId", out.boot_id) || out.boot_id.empty()) return out;
    if (!json_string(o, "reason", out.reason) || out.reason.empty() || !json_bool(o, "failure", out.failure) ||
        (o.count("consumedBootId") && !json_string(o, "consumedBootId", out.consumed_boot_id))) return out;
    picojson::object::const_iterator ts = o.find("timestampMs");
    if (ts != o.end() && ts->second.is<double>()) out.timestamp_ms = static_cast<uint64_t>(ts->second.get<double>());
    out.valid = true;
    return out;
}

inline bool write_reboot_marker(const GuardConfig& cfg, const RebootMarker& m) {
    if (cfg.boot_state_dir.empty()) return false;
    mkdir(cfg.boot_state_dir.c_str(), 0700);
    picojson::object o;
    o["bootId"] = picojson::value(m.boot_id);
    o["reason"] = picojson::value(m.reason);
    o["failure"] = picojson::value(m.failure);
    if (!m.consumed_boot_id.empty()) o["consumedBootId"] = picojson::value(m.consumed_boot_id);
    o["timestampMs"] = picojson::value(double(m.timestamp_ms));
    return write_atomic_file(reboot_marker_path(cfg), picojson::value(o).serialize() + "\n", 0600);
}

enum RebootGate {
    kRebootGateNone,            // take over as usual
    kRebootGateCooldown,        // first boot after a failure reboot: stay on stock
    kRebootGateSettingsReturn,  // rebooted into stock TV Settings: take over on Home
    kRebootGatePending          // this boot asked for a reboot that did not happen
};

inline RebootGate consume_reboot_marker(const GuardConfig& cfg, const std::string& boot_id, RebootMarker& m) {
    m = read_reboot_marker(cfg);
    if (!m.valid) return m.absent ? kRebootGateNone : kRebootGatePending;
    if (m.boot_id == boot_id) return kRebootGatePending;
    if (m.consumed_boot_id.empty()) {
        m.consumed_boot_id = boot_id;
        // Unwritable marker: refuse rather than risk taking over again.
        if (!write_reboot_marker(cfg, m)) return kRebootGatePending;
        if (m.failure) return kRebootGateCooldown;
        return m.reason == "stock-settings" ? kRebootGateSettingsReturn : kRebootGateNone;
    }
    if (m.consumed_boot_id == boot_id && m.failure) return kRebootGateCooldown;
    return kRebootGateNone;
}

// Groups line etc. of /proc/PID/status, for the diagnostics.
inline std::string proc_status_line(const std::string& proc_root, pid_t pid, const char* key) {
    std::string text;
    if (!read_proc_file(proc_root + "/" + std::to_string(static_cast<long>(pid)) + "/status", text, 65536)) return "";
    std::istringstream ss(text);
    std::string line;
    const size_t n = std::strlen(key);
    while (std::getline(ss, line)) {
        if (line.compare(0, n, key) == 0) return line.substr(n);
    }
    return "";
}

// Evidence for why stock does not come back (rtype-cpu, MTK9655): who still holds
// the graphics devices and DirectFB shared memory, what is left in the fusion shm
// directory, and the credentials/groups of any stock GUI process. On MTK9602 a
// missing mali group gave the same "Failed creating base context" abort.
inline picojson::object graphics_diagnostics(const GuardConfig& cfg) {
    static const char* const kDevices[] = {"/dev/mali0", "/dev/fusion0", "/dev/fb0", "/dev/iommu_mtkd"};
    const std::string shm_prefix = cfg.diag_shm_dir + "/fusion.";
    picojson::array holders;
    DIR* proc = opendir(cfg.proc_root.c_str());
    struct dirent* ent = nullptr;
    while (proc && holders.size() < 64 && (ent = readdir(proc)) != nullptr) {
        std::string pid_name(ent->d_name);
        if (!is_decimal_digits(pid_name, 1, 10, false)) continue;
        const std::string fd_dir = cfg.proc_root + "/" + pid_name + "/fd";
        DIR* fds = opendir(fd_dir.c_str());
        if (!fds) continue;
        struct dirent* fd_ent = nullptr;
        std::string exe;
        read_symlink_path(cfg.proc_root + "/" + pid_name + "/exe", exe);
        while (holders.size() < 64 && (fd_ent = readdir(fds)) != nullptr) {
            std::string target;
            if (!is_decimal_digits(fd_ent->d_name, 1, 10, true) ||
                !read_symlink_path(fd_dir + "/" + fd_ent->d_name, target)) {
                continue;
            }
            bool match = target.compare(0, shm_prefix.size(), shm_prefix) == 0;
            for (size_t i = 0; !match && i < sizeof(kDevices) / sizeof(kDevices[0]); ++i) match = target == kDevices[i];
            if (!match) continue;
            picojson::object h;
            h["pid"] = picojson::value(pid_name);
            h["exe"] = picojson::value(exe);
            h["path"] = picojson::value(target);
            holders.push_back(picojson::value(h));
        }
        closedir(fds);
    }
    if (proc) closedir(proc);

    picojson::array shm;
    DIR* dir = opendir(cfg.diag_shm_dir.c_str());
    while (dir && shm.size() < 64 && (ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        struct stat st = {};
        if (name == "." || name == ".." || lstat((cfg.diag_shm_dir + "/" + name).c_str(), &st) != 0) continue;
        picojson::object e;
        e["name"] = picojson::value(name);
        e["uid"] = picojson::value(double(st.st_uid));
        e["gid"] = picojson::value(double(st.st_gid));
        e["mode"] = picojson::value(double(st.st_mode & 07777));
        e["bytes"] = picojson::value(double(st.st_size));
        shm.push_back(picojson::value(e));
    }
    if (dir) closedir(dir);

    picojson::array stock;
    std::vector<ProcIdentity> guis = scan_processes_by_exes(cfg.proc_root, cfg.effective_stock_ui_exes());
    for (size_t i = 0; i < guis.size() && i < 8; ++i) {
        picojson::object s;
        s["pid"] = picojson::value(double(guis[i].pid));
        s["exe"] = picojson::value(guis[i].exe);
        s["uid"] = picojson::value(proc_status_line(cfg.proc_root, guis[i].pid, "Uid:"));
        s["gid"] = picojson::value(proc_status_line(cfg.proc_root, guis[i].pid, "Gid:"));
        s["groups"] = picojson::value(proc_status_line(cfg.proc_root, guis[i].pid, "Groups:"));
        stock.push_back(picojson::value(s));
    }

    picojson::object o;
    o["timestampMs"] = picojson::value(double(wall_ms()));
    o["bootId"] = picojson::value(read_boot_id(cfg.boot_id_path));
    o["deviceHolders"] = picojson::value(holders);
    o["fusionShm"] = picojson::value(shm);
    o["stockProcesses"] = picojson::value(stock);
    return o;
}

// Writes <boot-state>/diag-<label>.json (latest session only) when the profile uses
// restoreStrategy "reboot"; the file survives the reboot for the next look.
inline void write_graphics_diagnostics(const GuardConfig& cfg, const std::string& label,
                                       const picojson::object& extra = picojson::object()) {
    if (!cfg.restore_reboot || cfg.boot_state_dir.empty()) return;
    picojson::object o = graphics_diagnostics(cfg);
    o["label"] = picojson::value(label);
    for (picojson::object::const_iterator it = extra.begin(); it != extra.end(); ++it) o[it->first] = it->second;
    mkdir(cfg.boot_state_dir.c_str(), 0700);
    write_atomic_file(cfg.boot_state_dir + "/diag-" + label + ".json", picojson::value(o).serialize() + "\n", 0600);
}

// Watches APM respawn the stock GUI after the override is gone: each pid seen, how
// long it lived and its groups. A pid alive for the whole window would show that an
// in-place restore can work after all.
inline picojson::object observe_stock_respawn(const GuardConfig& cfg) {
    struct Seen { pid_t pid; uint64_t first; uint64_t last; std::string groups; std::string uid; };
    std::vector<Seen> seen;
    const uint64_t start = monotonic_ms();
    const uint64_t end = start + cfg.reboot_observe_ms;
    for (;;) {
        const uint64_t now = monotonic_ms();
        std::vector<ProcIdentity> guis = scan_processes_by_exes(cfg.proc_root, cfg.effective_stock_ui_exes());
        for (size_t i = 0; i < guis.size(); ++i) {
            size_t j = 0;
            while (j < seen.size() && seen[j].pid != guis[i].pid) ++j;
            if (j == seen.size()) {
                if (seen.size() >= 16) continue;
                Seen s = {guis[i].pid, now - start, now - start,
                          proc_status_line(cfg.proc_root, guis[i].pid, "Groups:"),
                          proc_status_line(cfg.proc_root, guis[i].pid, "Uid:")};
                seen.push_back(s);
            } else {
                seen[j].last = now - start;
            }
        }
        if (now >= end) break;
        sleep_ms(200);
    }
    picojson::array arr;
    bool survived = false;
    for (size_t i = 0; i < seen.size(); ++i) {
        picojson::object s;
        s["pid"] = picojson::value(double(seen[i].pid));
        s["firstSeenMs"] = picojson::value(double(seen[i].first));
        s["lastSeenMs"] = picojson::value(double(seen[i].last));
        s["groups"] = picojson::value(seen[i].groups);
        s["uid"] = picojson::value(seen[i].uid);
        arr.push_back(picojson::value(s));
        if (seen[i].last + 400 >= cfg.reboot_observe_ms && seen[i].first + 1000 < seen[i].last) survived = true;
    }
    picojson::object o;
    o["windowMs"] = picojson::value(double(cfg.reboot_observe_ms));
    o["stockRespawns"] = picojson::value(arr);
    o["stockSurvivedWindow"] = picojson::value(survived);
    return o;
}

// The end of a restore under restoreStrategy "reboot". Refuses (returns false with
// err) unless: the profile opted in, this is not an offline simulation without a
// sim reboot file, the TV's lower services are still the ones from before the
// takeover (twice, a second apart: if they are going away the system is shutting
// down and a reboot would turn power-off into power-on), no stop signal arrived
// (stop_signal, checked again after the observe window), and the persistent marker
// was written. A failure already recorded for this boot stays recorded, so a
// second reboot request in the same boot cannot lift the cooldown. Never runs a
// reset, never touches the never-touch paths.
inline bool controlled_reboot(const GuardConfig& cfg, const RestorePlan& plan, const std::string& reason,
                              const picojson::object& diag_extra, std::string& err,
                              const volatile sig_atomic_t* stop_signal = nullptr) {
    if (!cfg.restore_reboot) {
        err = "restore strategy is in-place";
        return false;
    }
    if (reason != "restore-command" && reason != "stop-file" && reason != "stock-settings") {
        err = "no deliberate restore request; not rebooting";
        return false;
    }
    if (!cfg.sim_mount_file.empty() && cfg.sim_reboot_file.empty()) {
        err = "offline simulation never reboots";
        return false;
    }
    if (cfg.require_lower_baseline && (plan.lower.empty() || plan.lower.size() != cfg.lower_exes.size())) {
        err = "no lower-service baseline; not rebooting";
        return false;
    }
    picojson::object extra = observe_stock_respawn(cfg);
    for (picojson::object::const_iterator it = diag_extra.begin(); it != diag_extra.end(); ++it) extra[it->first] = it->second;
    extra["reason"] = picojson::value(reason);
    write_graphics_diagnostics(cfg, "restore", extra);
    if (!check_lower_unchanged(cfg, plan.lower)) {
        err = "lower services changed (system shutting down?); not rebooting";
        return false;
    }
    sleep_ms(1000);
    if (!check_lower_unchanged(cfg, plan.lower)) {
        err = "lower services changed (system shutting down?); not rebooting";
        return false;
    }
    if (stop_signal != nullptr && *stop_signal != 0) {
        err = "stop signal received (system shutting down?); not rebooting";
        return false;
    }
    RebootMarker m;
    m.boot_id = read_boot_id(cfg.boot_id_path);
    if (m.boot_id.empty() || m.boot_id != plan.boot_id) {
        err = "boot identity changed; not rebooting";
        return false;
    }
    m.reason = reason;
    const RebootMarker prev = read_reboot_marker(cfg);
    if ((!prev.valid && !prev.absent) || (prev.valid && (prev.boot_id == m.boot_id ||
            (prev.failure && (prev.consumed_boot_id.empty() || prev.consumed_boot_id == m.boot_id))))) {
        err = "persistent reboot marker pending, unreadable or in cooldown; not rebooting";
        return false;
    }
    struct stat st = {};
    if (lstat((cfg.boot_state_dir + "/uninstalling").c_str(), &st) == 0 || errno != ENOENT) {
        err = "uninstall in progress; not rebooting";
        return false;
    }
    m.timestamp_ms = wall_ms();
    if (!write_reboot_marker(cfg, m)) {
        err = "cannot write persistent reboot marker; not rebooting";
        return false;
    }
    if (cfg.sim_reboot_file.empty()) sync();
    if ((stop_signal && *stop_signal != 0) || lstat((cfg.boot_state_dir + "/uninstalling").c_str(), &st) == 0 || errno != ENOENT) {
        err = "shutdown or uninstall pending; reboot marker retained, not rebooting";
        return false;
    }
    if (!cfg.sim_reboot_file.empty()) {
        if (!write_atomic_file(cfg.sim_reboot_file, reason + "\n", 0600)) {
            err = "sim reboot write failed";
            return false;
        }
        return true;
    }
    pid_t child = fork();
    if (child == 0) {
        setsid();
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, 0);
            dup2(devnull, 1);
            dup2(devnull, 2);
        }
        char* const argv[] = {const_cast<char*>(cfg.reboot_command.c_str()), nullptr};
        execv(cfg.reboot_command.c_str(), argv);
        _exit(127);
    }
    int status = 0;
    bool command_ok = false;
    for (int i = 0; child > 0 && i < 150; ++i) {
        if (waitpid(child, &status, WNOHANG) == child) {
            command_ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
            break;
        }
        sleep_ms(100);
    }
    if (!command_ok) err = "reboot command failed or timed out; power-cycle manually if needed";
    return command_ok;
}

}  // namespace supervisor
}  // namespace alvidaa
