#pragma once

// Executable launcher package registry, manifest validation, active-launcher
// persistence, and boot/runtime fallback recording for alvidaa-supervisor (Lane 4).
//
// Parallel to native_apps.hpp (app.json), each executable launcher lives under
// <launchersDir>/<id>/launcher.json and registers an executable that owns either:
//   - "directfb" / "sdl2": direct graphics surface + alvidaa-tvd.sock IPC
//   - "fmtv-pipe": stdin/stdout JSON scene-pipe presented via FMTV2 host bridge
//
// Built-in default ("default") always resolves to alvidaa-ui (--ui <path>) and
// acts as the automatic fallback whenever a non-default launcher fails
// verification, crashes, or misses first-frame readiness.

#include "hex_json.hpp"
#include "native_apps.hpp"
#include "process_guard.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace alvidaa {
namespace supervisor {

static const uint32_t kLauncherProtocolVersion = 1;
static const char kDefaultLauncherId[] = "default";
static const size_t kMaxLaunchers = 32;
static const size_t kMaxLauncherArgs = 32;
static const size_t kMaxLauncherArgBytes = 256;
static const size_t kMaxLauncherDescBytes = 256;

enum LauncherRenderer {
    kRendererDirectFB = 0,
    kRendererSdl2 = 1,
    kRendererFmtvPipe = 2
};

inline std::string launcher_renderer_name(LauncherRenderer r) {
    switch (r) {
        case kRendererDirectFB: return "directfb";
        case kRendererSdl2: return "sdl2";
        case kRendererFmtvPipe: return "fmtv-pipe";
    }
    return "directfb";
}

inline bool parse_launcher_renderer(const std::string& s, LauncherRenderer& out) {
    if (s == "directfb") { out = kRendererDirectFB; return true; }
    if (s == "sdl2") { out = kRendererSdl2; return true; }
    if (s == "fmtv-pipe") { out = kRendererFmtvPipe; return true; }
    return false;
}

inline bool is_valid_launcher_id(const std::string& id) {
    if (id == kDefaultLauncherId) return true;
    if (id.empty() || id.size() > 48) return false;
    if (id == "builtin") return false;
    char c0 = id[0];
    if (!((c0 >= 'a' && c0 <= 'z') || (c0 >= '0' && c0 <= '9'))) return false;
    for (size_t i = 1; i < id.size(); ++i) {
        char c = id[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

inline bool is_valid_external_launcher_id(const std::string& id) {
    return id != kDefaultLauncherId && is_valid_launcher_id(id);
}

// Enforce tools/launcher-host/never-touch.json hard rules in C++ so launcher
// manifests can never resolve executables or directories into forbidden system,
// OTA, trigger, or raw eMMC paths.
inline bool never_touch_refuses_path(const std::string& abs_path, std::string* matched_rule = nullptr) {
    if (abs_path.empty() || abs_path[0] != '/') {
        if (matched_rule) *matched_rule = "not-absolute";
        return true;
    }
    // Exact rules from tools/launcher-host/never-touch.json.
    static const struct { const char* id; const char* path; } kExact[] = {
        {"factory-reset-trigger", "/var/tvservice/reset_working"},
        {"ipk-flipper-trigger", "/APPS/pkgs/NewUpdatedIPK.txt"},
        {"watcher-backup-pre-native", "/var/local/alvidaa/config.json.bak-nativetest"},
        {"watcher-backup-native-home", "/var/local/alvidaa/config.json.bak-native-home"},
    };
    for (size_t i = 0; i < sizeof(kExact) / sizeof(kExact[0]); ++i) {
        if (abs_path == kExact[i].path) {
            if (matched_rule) *matched_rule = kExact[i].id;
            return true;
        }
    }
    // Prefix rules from tools/launcher-host/never-touch.json.
    static const struct { const char* id; const char* prefix; } kPrefix[] = {
        {"ota-staging", "/OAD"},
        {"engine-shell", "/APPS/channelA/hisenseUI"},
        {"oem-staging", "/var/local/oem"},
        {"rootfs-ro", "/opt"},
        {"system-application", "/application"},
        {"system-config", "/config"},
        {"system-usr-local", "/usr/local"},
        {"system-vendor", "/vendor"},
        {"system-hidata", "/hidata"},
    };
    for (size_t i = 0; i < sizeof(kPrefix) / sizeof(kPrefix[0]); ++i) {
        const std::string pref(kPrefix[i].prefix);
        if (abs_path == pref ||
            (abs_path.size() > pref.size() &&
             abs_path.compare(0, pref.size(), pref) == 0 &&
             abs_path[pref.size()] == '/')) {
            if (matched_rule) *matched_rule = kPrefix[i].id;
            return true;
        }
    }
    // Glob rule: /dev/mmcblk*
    if (abs_path.compare(0, 11, "/dev/mmcblk") == 0) {
        if (matched_rule) *matched_rule = "raw-emmc";
        return true;
    }
    return false;
}

inline bool is_safe_launcher_text(const std::string& s, size_t max_len) {
    if (s.size() > max_len || !is_valid_utf8(s)) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x20u || c == 0x7fu) return false;
    }
    return true;
}

struct LauncherManifest {
    bool valid;
    bool builtin;
    std::string id;
    std::string name;
    std::string description;
    std::string launcher_dir;
    std::string exec_rel;
    std::string exec_abs;
    LauncherRenderer renderer;
    uint32_t min_protocol;
    std::string sha256;
    std::vector<std::string> args;

    LauncherManifest()
        : valid(false),
          builtin(false),
          renderer(kRendererDirectFB),
          min_protocol(1) {}

    picojson::object to_json(bool active) const {
        picojson::object o;
        o["id"] = picojson::value(id);
        o["name"] = picojson::value(name);
        o["renderer"] = picojson::value(launcher_renderer_name(renderer));
        o["minProtocol"] = picojson::value(static_cast<double>(min_protocol));
        o["builtin"] = picojson::value(builtin);
        o["active"] = picojson::value(active);
        if (!description.empty()) o["description"] = picojson::value(description);
        if (!sha256.empty()) o["sha256"] = picojson::value(sha256);
        return o;
    }
};

inline LauncherManifest make_builtin_launcher(const std::string& ui_binary) {
    LauncherManifest m;
    m.valid = !ui_binary.empty();
    m.builtin = true;
    m.id = kDefaultLauncherId;
    m.name = "Built-in (Alvidaa)";
    m.description = "Built-in DirectFB/GLES3 Lane 4 launcher (alvidaa-ui)";
    m.exec_abs = ui_binary;
    m.renderer = kRendererDirectFB;
    m.min_protocol = 1;
    return m;
}

inline bool load_launcher_manifest(const std::string& launchers_dir,
                                   const std::string& expected_id,
                                   uid_t trusted_uid,
                                   bool enforce_ownership,
                                   LauncherManifest& out,
                                   std::string& err,
                                   bool verify_sha256 = true) {
    out = LauncherManifest();
    err.clear();
    if (launchers_dir.empty() || !is_valid_external_launcher_id(expected_id)) {
        err = "invalid launcher id or launchersDir";
        return false;
    }

    std::string real_root;
    if (!resolve_real_path_checked(launchers_dir, trusted_uid, enforce_ownership, real_root, err)) {
        return false;
    }
    std::string nt_rule;
    if (never_touch_refuses_path(real_root, &nt_rule)) {
        err = "launchersDir refused by never-touch rule: " + nt_rule;
        return false;
    }
    struct stat root_st = {};
    if (lstat(real_root.c_str(), &root_st) != 0 || !S_ISDIR(root_st.st_mode) ||
        (root_st.st_mode & 0002) != 0 ||
        (enforce_ownership && root_st.st_uid != trusted_uid)) {
        err = "untrusted launchersDir";
        return false;
    }

    const std::string candidate_dir = real_root + "/" + expected_id;
    struct stat dir_st = {};
    if (lstat(candidate_dir.c_str(), &dir_st) != 0 || !S_ISDIR(dir_st.st_mode) ||
        (dir_st.st_mode & 0002) != 0 ||
        (enforce_ownership && dir_st.st_uid != trusted_uid)) {
        err = "untrusted launcher directory";
        return false;
    }

    std::string real_dir;
    if (!resolve_real_path_checked(candidate_dir, trusted_uid, enforce_ownership, real_dir, err) ||
        !path_within_dir(real_dir, real_root, false)) {
        if (err.empty()) err = "launcher directory escapes launchersDir";
        return false;
    }
    if (never_touch_refuses_path(real_dir, &nt_rule)) {
        err = "launcher directory refused by never-touch rule: " + nt_rule;
        return false;
    }

    FileReadPolicy policy;
    policy.max_bytes = 65536;
    policy.check_uid = enforce_ownership;
    policy.uid = trusted_uid;
    policy.check_nlink_one = true;
    policy.forbidden_mode_bits = 0002;
    policy.require_utf8 = true;

    std::string raw;
    if (!read_file_checked(real_dir + "/launcher.json", policy, raw)) {
        err = "cannot read trusted launcher.json";
        return false;
    }

    picojson::value root;
    if (!parse_json(raw, root) || !root.is<picojson::object>()) {
        err = "malformed launcher.json";
        return false;
    }
    const picojson::object& o = root.get<picojson::object>();

    if (o.find("schema") != o.end()) {
        uint32_t schema = 0;
        if (!json_uint32(o, "schema", schema) || schema != 1) {
            err = "unsupported launcher.json schema";
            return false;
        }
    }

    LauncherManifest m;
    if (!json_string(o, "id", m.id) || m.id != expected_id) {
        err = "launcher.json id mismatch";
        return false;
    }
    m.launcher_dir = real_dir;

    if (!json_string(o, "name", m.name) || m.name.empty() || !is_safe_launcher_text(m.name, 64)) {
        err = "invalid launcher name";
        return false;
    }

    std::string renderer_str;
    if (!json_string(o, "renderer", renderer_str) || !parse_launcher_renderer(renderer_str, m.renderer)) {
        err = "invalid launcher renderer";
        return false;
    }

    uint32_t min_proto = 0;
    if (!json_uint32(o, "minProtocol", min_proto) || min_proto < 1) {
        err = "invalid minProtocol";
        return false;
    }
    if (min_proto > kLauncherProtocolVersion) {
        err = "launcher minProtocol exceeds supported protocolVersion";
        return false;
    }
    m.min_protocol = min_proto;

    if (!json_string(o, "exec", m.exec_rel) || !is_safe_native_rel_path(m.exec_rel)) {
        err = "invalid launcher exec relative path";
        return false;
    }
    const std::string exec_candidate = real_dir + "/" + m.exec_rel;
    struct stat exec_lstat = {};
    if (lstat(exec_candidate.c_str(), &exec_lstat) != 0 || !S_ISREG(exec_lstat.st_mode)) {
        err = "launcher exec must be a regular file";
        return false;
    }
    std::string real_exec;
    if (!resolve_real_path_checked(exec_candidate, trusted_uid, enforce_ownership, real_exec, err) ||
        !path_within_dir(real_exec, real_dir, false)) {
        if (err.empty()) err = "launcher exec escapes launcher directory";
        return false;
    }
    if (never_touch_refuses_path(real_exec, &nt_rule)) {
        err = "launcher exec refused by never-touch rule: " + nt_rule;
        return false;
    }
    struct stat exec_st = {};
    if (lstat(real_exec.c_str(), &exec_st) != 0 || !S_ISREG(exec_st.st_mode) ||
        exec_st.st_nlink != 1 || (exec_st.st_mode & 0002) != 0 ||
        (exec_st.st_mode & 0111) == 0 ||
        (enforce_ownership && exec_st.st_uid != trusted_uid)) {
        err = "untrusted or non-executable launcher binary";
        return false;
    }
    m.exec_abs = real_exec;

    // Optional sha256 verification.
    if (o.find("sha256") != o.end()) {
        std::string expected_sha;
        if (!json_string(o, "sha256", expected_sha) || expected_sha.size() != 64) {
            err = "invalid sha256 field in launcher.json";
            return false;
        }
        for (size_t i = 0; i < expected_sha.size(); ++i) {
            char c = expected_sha[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
                err = "invalid sha256 hex in launcher.json";
                return false;
            }
        }
        m.sha256 = expected_sha;
        if (verify_sha256) {
            std::string actual_sha;
            if (!sha256_file(m.exec_abs, actual_sha, 64u * 1024u * 1024u) || actual_sha != m.sha256) {
                err = "launcher exec sha256 mismatch";
                return false;
            }
        }
    }

    // Optional description.
    if (o.find("description") != o.end()) {
        if (!json_string(o, "description", m.description) ||
            !is_safe_launcher_text(m.description, kMaxLauncherDescBytes)) {
            err = "invalid launcher description";
            return false;
        }
    }

    // Optional args array.
    picojson::object::const_iterator args_it = o.find("args");
    if (args_it != o.end()) {
        if (!args_it->second.is<picojson::array>()) {
            err = "launcher args must be an array";
            return false;
        }
        const picojson::array& arr = args_it->second.get<picojson::array>();
        if (arr.size() > kMaxLauncherArgs) {
            err = "too many launcher args";
            return false;
        }
        for (size_t i = 0; i < arr.size(); ++i) {
            if (!arr[i].is<std::string>() ||
                !is_safe_launcher_text(arr[i].get<std::string>(), kMaxLauncherArgBytes)) {
                err = "invalid launcher arg";
                return false;
            }
            m.args.push_back(arr[i].get<std::string>());
        }
    }

    m.valid = true;
    out = m;
    return true;
}

inline std::vector<LauncherManifest> scan_launchers_dir(const std::string& launchers_dir,
                                                        const std::string& builtin_ui_binary,
                                                        uid_t trusted_uid,
                                                        bool enforce_ownership,
                                                        size_t* refused_out = nullptr) {
    if (refused_out) *refused_out = 0;
    std::vector<LauncherManifest> out;
    if (!builtin_ui_binary.empty()) {
        out.push_back(make_builtin_launcher(builtin_ui_binary));
    }
    if (launchers_dir.empty()) return out;

    std::string real_root, err;
    if (!resolve_real_path_checked(launchers_dir, trusted_uid, enforce_ownership, real_root, err)) {
        return out;
    }
    if (never_touch_refuses_path(real_root)) return out;
    struct stat root_st = {};
    if (lstat(real_root.c_str(), &root_st) != 0 || !S_ISDIR(root_st.st_mode) ||
        (root_st.st_mode & 0002) != 0 ||
        (enforce_ownership && root_st.st_uid != trusted_uid)) {
        return out;
    }

    DIR* dir = opendir(real_root.c_str());
    if (!dir) return out;
    std::vector<std::string> names;
    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        if (name == "." || name == "..") continue;
        names.push_back(name);
    }
    closedir(dir);
    std::sort(names.begin(), names.end());

    size_t external_count = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        if (external_count >= kMaxLaunchers) {
            if (refused_out) ++(*refused_out);
            continue;
        }
        LauncherManifest m;
        std::string merr;
        if (load_launcher_manifest(real_root, names[i], trusted_uid, enforce_ownership, m, merr, true)) {
            out.push_back(m);
            ++external_count;
        } else {
            if (refused_out) ++(*refused_out);
        }
    }
    return out;
}

// Read active_launcher from <state_dir>/alvidaa-prefs.json (defaults to "default").
inline std::string read_active_launcher(const std::string& state_dir,
                                        uid_t ui_uid,
                                        bool enforce_ownership) {
    if (state_dir.empty()) return kDefaultLauncherId;
    FileReadPolicy pol;
    pol.max_bytes = 131072;
    pol.check_uid = enforce_ownership;
    pol.uid = ui_uid;
    pol.allow_uid_zero_or_uid = true;
    pol.check_nlink_one = true;
    pol.forbidden_mode_bits = 0022;
    pol.require_utf8 = true;

    std::string raw;
    if (!read_file_checked(state_dir + "/alvidaa-prefs.json", pol, raw)) {
        return kDefaultLauncherId;
    }
    picojson::value root;
    if (!parse_json(raw, root) || !root.is<picojson::object>()) {
        return kDefaultLauncherId;
    }
    std::string active;
    if (!json_string(root.get<picojson::object>(), "active_launcher", active) ||
        active.empty() || !is_valid_launcher_id(active)) {
        return kDefaultLauncherId;
    }
    return active;
}

// Atomically update active_launcher inside <state_dir>/alvidaa-prefs.json while
// preserving all existing preference keys and honoring UID-311 ownership.
inline bool write_active_launcher(const std::string& state_dir,
                                  const std::string& launcher_id,
                                  uid_t ui_uid,
                                  bool enforce_ownership) {
    if (state_dir.empty() || !is_valid_launcher_id(launcher_id)) return false;

    picojson::object prefs;
    {
        FileReadPolicy pol;
        pol.max_bytes = 131072;
        pol.check_uid = enforce_ownership;
        pol.uid = ui_uid;
        pol.allow_uid_zero_or_uid = true;
        pol.check_nlink_one = true;
        pol.forbidden_mode_bits = 0022;
        pol.require_utf8 = true;
        std::string raw;
        if (read_file_checked(state_dir + "/alvidaa-prefs.json", pol, raw)) {
            picojson::value v;
            if (parse_json(raw, v) && v.is<picojson::object>()) {
                prefs = v.get<picojson::object>();
            }
        }
    }

    prefs["active_launcher"] = picojson::value(launcher_id);
    const std::string body = picojson::value(prefs).serialize();
    const std::string target = state_dir + "/alvidaa-prefs.json";
    const std::string tmp = state_dir + "/.alvidaa-prefs.sup." + std::to_string(static_cast<long>(getpid()));

    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = true;
    size_t off = 0;
    while (off < body.size()) {
        ssize_t n = write(fd, body.data() + off, body.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        off += static_cast<size_t>(n);
    }
    if (ok && enforce_ownership && geteuid() == 0) {
        if (fchown(fd, ui_uid, static_cast<gid_t>(ui_uid)) != 0) ok = false;
    }
    if (ok && fsync(fd) != 0) ok = false;
    close(fd);
    if (!ok || rename(tmp.c_str(), target.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

// Read all settings from <state_dir>/alvidaa-prefs.json as a JSON object.
inline picojson::object read_prefs_object(const std::string& state_dir,
                                          uid_t ui_uid,
                                          bool enforce_ownership) {
    picojson::object empty;
    if (state_dir.empty()) return empty;
    FileReadPolicy pol;
    pol.max_bytes = 131072;
    pol.check_uid = enforce_ownership;
    pol.uid = ui_uid;
    pol.allow_uid_zero_or_uid = true;
    pol.check_nlink_one = true;
    pol.forbidden_mode_bits = 0022;
    pol.require_utf8 = true;
    std::string raw;
    if (!read_file_checked(state_dir + "/alvidaa-prefs.json", pol, raw)) return empty;
    picojson::value root;
    if (!parse_json(raw, root) || !root.is<picojson::object>()) return empty;
    return root.get<picojson::object>();
}

// Atomically merge a validated setting into <state_dir>/alvidaa-prefs.json.
inline bool write_pref_entry(const std::string& state_dir,
                             const std::string& key,
                             const picojson::value& val,
                             uid_t ui_uid,
                             bool enforce_ownership) {
    if (state_dir.empty() || key.empty() || key.size() > 64) return false;
    for (size_t i = 0; i < key.size(); ++i) {
        char c = key[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    picojson::object prefs = read_prefs_object(state_dir, ui_uid, enforce_ownership);
    prefs[key] = val;
    const std::string body = picojson::value(prefs).serialize();
    if (body.size() > 131072) return false;

    const std::string target = state_dir + "/alvidaa-prefs.json";
    const std::string tmp = state_dir + "/.alvidaa-prefs.set." + std::to_string(static_cast<long>(getpid()));
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = true;
    size_t off = 0;
    while (off < body.size()) {
        ssize_t n = write(fd, body.data() + off, body.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        off += static_cast<size_t>(n);
    }
    if (ok && enforce_ownership && geteuid() == 0) {
        if (fchown(fd, ui_uid, static_cast<gid_t>(ui_uid)) != 0) ok = false;
    }
    if (ok && fsync(fd) != 0) ok = false;
    close(fd);
    if (!ok || rename(tmp.c_str(), target.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

// Atomically publish a lightweight snapshot of validated installed launchers
// into <state_dir>/launchers.json so built-in alvidaa-ui's Home Settings
// Launcher Switcher can list and select them safely without scanning paths.
inline bool write_launchers_snapshot(const std::string& state_dir,
                                     const std::vector<LauncherManifest>& launchers,
                                     const std::string& active_id,
                                     uid_t ui_uid,
                                     bool enforce_ownership) {
    if (state_dir.empty()) return false;
    picojson::array arr;
    for (size_t i = 0; i < launchers.size(); ++i) {
        arr.push_back(picojson::value(launchers[i].to_json(launchers[i].id == active_id)));
    }
    picojson::object root;
    root["schema"] = picojson::value(1.0);
    root["active"] = picojson::value(active_id.empty() ? std::string(kDefaultLauncherId) : active_id);
    root["launchers"] = picojson::value(arr);
    const std::string body = picojson::value(root).serialize() + "\n";
    if (body.size() > 131072) return false;

    const std::string target = state_dir + "/launchers.json";
    const std::string tmp = state_dir + "/.launchers.sup." + std::to_string(static_cast<long>(getpid()));
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = true;
    size_t off = 0;
    while (off < body.size()) {
        ssize_t n = write(fd, body.data() + off, body.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        off += static_cast<size_t>(n);
    }
    if (ok && enforce_ownership && geteuid() == 0) {
        if (fchown(fd, ui_uid, static_cast<gid_t>(ui_uid)) != 0) ok = false;
    }
    if (ok && fsync(fd) != 0) ok = false;
    close(fd);
    if (!ok || rename(tmp.c_str(), target.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

// Record a non-default launcher failure in boot_state_dir and runtime_dir so
// operators and diagnostics can see why the supervisor fell back to default.
inline void write_launcher_fallback_record(const GuardConfig& cfg,
                                           const std::string& boot_id,
                                           const std::string& failed_launcher,
                                           const std::string& reason) {
    picojson::object o;
    o["schema"] = picojson::value(1.0);
    o["bootId"] = picojson::value(boot_id);
    o["failedLauncher"] = picojson::value(failed_launcher);
    o["fallbackTo"] = picojson::value(std::string(kDefaultLauncherId));
    o["reason"] = picojson::value(reason);
    o["tMs"] = picojson::value(static_cast<double>(wall_ms()));
    const std::string body = picojson::value(o).serialize() + "\n";

    if (!cfg.boot_state_dir.empty()) {
        mkdir(cfg.boot_state_dir.c_str(), 0700);
        write_atomic_file(cfg.boot_state_dir + "/launcher-fallback.json", body, 0600);
    }
    if (!cfg.runtime_dir.empty()) {
        write_atomic_file(cfg.runtime_dir + "/launcher-fallback.json", body, 0644);
    }
}

}  // namespace supervisor
}  // namespace alvidaa
