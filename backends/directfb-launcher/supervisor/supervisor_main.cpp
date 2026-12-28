// Standalone on-TV C++11 supervisor for the DirectFB native launcher.
// Replaces the Node (phoenix) supervisor stack (takeover.cjs, restore-stock.cjs,
// native_service.cjs, native_catalog.cjs, native_app_profile.cjs,
// native_app_message.cjs, native_plex_profile.cjs, fmtv-guard.sh) while keeping
// the root vs UID-311 privilege boundary and exact FD 3/4/6/7/8/9/10 protocol.

#include "app_profile.hpp"
#include "broker.hpp"
#include "catalog.hpp"
#include "hex_json.hpp"
#include "gamepad.hpp"
#include "launchers.hpp"
#include "tvd_helper.hpp"
#include "model_profile.hpp"
#include "native_apps.hpp"
#include "process_guard.hpp"
#include "sha256.hpp"
#include "../fmtv_pipe_host.hpp"
#include "../launcher_protocol.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/input.h>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

using namespace alvidaa::supervisor;

volatile sig_atomic_t g_stop_signal = 0;
volatile sig_atomic_t g_return_signal = 0;

void handle_stop_signal(int sig) {
    g_stop_signal = sig;
}

void handle_return_signal(int sig) {
    g_return_signal = sig;
}

// Every log line carries wall-clock ms so events can be matched to what the owner saw.
void emit_json(picojson::object o) {
    o["tMs"] = picojson::value(static_cast<double>(wall_ms()));
    std::string line = picojson::value(o).serialize();
    line.push_back('\n');
    ssize_t unused = write(STDOUT_FILENO, line.data(), line.size());
    (void)unused;
}

void emit_stage(const std::string& stage, const std::string& detail = "") {
    picojson::object o;
    o["stage"] = picojson::value(stage);
    if (!detail.empty()) o["detail"] = picojson::value(detail);
    emit_json(o);
}

bool set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0) return false;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool set_cloexec(int fd) {
    int flags = fcntl(fd, F_GETFD);
    if (flags < 0) return false;
    return fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

bool make_pipe_cloexec(int fds[2]) {
    if (pipe(fds) != 0) return false;
    if (!set_cloexec(fds[0]) || !set_cloexec(fds[1])) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    return true;
}

bool write_all_best_effort(int fd, const std::string& data) {
    if (fd < 0) return false;
    size_t off = 0;
    while (off < data.size()) {
        ssize_t n = write(fd, data.data() + off, data.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                struct pollfd p = {fd, POLLOUT, 0};
                if (poll(&p, 1, 200) <= 0) return false;
                continue;
            }
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

bool file_exists(const std::string& path) {
    if (path.empty()) return false;
    struct stat st = {};
    return lstat(path.c_str(), &st) == 0;
}

struct CliOptions {
    std::string mode;  // "run", "restore", "status", "self-check"
    std::string ui_binary;
    std::string assets_dir;
    std::string state_dir;
    std::string apps_dir;
    std::string launchers_dir;
    std::string tvd_socket;
    std::string tvd_helper;
    std::string pipe_presenter;
    std::string return_file;
    std::string test_input_event;
    std::string gpu_swap_interval;
    std::string profile_path;
    std::string profile_id;
    bool stock_browser_handoff = false;
    std::string profile_error;
    std::string ipc_queue;
    std::string model_rpc;
    std::string proc_name;
    std::string ld_library_path;
    std::string hotkey_config_path;
    std::string apm_dir;
    std::string immutable_path;
    std::string immutable_set;
    std::vector<std::string> extra_env;
    uint64_t trial_deadline_ms = 0;
    uint64_t trial_wrapper_pid = 0;
    bool allow_trial_reboot = false;
    bool trial_expired() const { return trial_deadline_ms && monotonic_ms() >= trial_deadline_ms; }
    bool defer_reboot = false;
    bool apm_arrow_keys;
    std::vector<std::string> resident_idle_status;
    uint64_t stock_return_grace_ms;
    bool gpu_finish;
    GuardConfig guard;
    AppPaths app_paths;
    CatalogPaths catalog_paths;

    CliOptions()
        : apm_dir("/usr/local/etc/apm"),
          apm_arrow_keys(false),
          stock_return_grace_ms(1500),
          gpu_finish(false) {}
};

// Discover a regional APM hotkey INI (application-config.ini or application-config-*.ini)
// so non-EU/AU firmwares and zero-profile runs work without hardcoded filenames.
std::string discover_hotkey_config_path(const std::string& configured, const std::string& apm_dir) {
    if (!configured.empty() && configured != "auto") {
        if (file_exists(configured)) return configured;
        const std::string prefix = apm_dir + "/";
        if (configured.compare(0, prefix.size(), prefix) != 0) return configured;
    }
    if (apm_dir.empty()) return "";
    const std::string exact = apm_dir + "/application-config.ini";
    if (file_exists(exact)) return exact;
    DIR* dir = opendir(apm_dir.c_str());
    if (!dir) return (configured == "auto") ? "" : configured;
    std::vector<std::string> matches;
    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        if (name.size() <= 23 || name.size() > 64) continue;  // "application-config-.ini" = 23
        if (name.compare(0, 19, "application-config-") != 0) continue;
        if (name.compare(name.size() - 4, 4, ".ini") != 0) continue;
        bool safe = true;
        for (size_t i = 0; i < name.size(); ++i) {
            char c = name[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) {
                safe = false;
                break;
            }
        }
        if (safe) matches.push_back(apm_dir + "/" + name);
    }
    closedir(dir);
    std::sort(matches.begin(), matches.end());
    if (!matches.empty()) return matches[0];
    return (configured == "auto") ? "" : configured;
}

// After the normal restoration has proved stock ownership, start only the
// fixed browser action. The child drops to the usual UI credentials and never
// registers as launcher or acquires graphics while stock HisenseUI is active.
pid_t start_stock_browser(const CliOptions& opt, const RestoreResult& restored, int& log_fd) {
    BrowserApps apps(opt.app_paths);
    ResolvedApp fields;
    const auto stock = scan_processes_by_exes(opt.guard.proc_root, opt.guard.effective_stock_ui_exes());
    if (!opt.stock_browser_handoff || opt.guard.restore_reboot || !restored.ok ||
        !apps.check_browser_firmware() || !apps.launch_fields(apps.resolve("16"), fields) ||
        !fields.is_browser_shell || stock.size() != 1 || stock[0].pid != restored.stock_pid ||
        !stock[0].all_uids_equal(opt.guard.ui_uid) ||
        (opt.guard.check_memory_floor && read_mem_available_kib(opt.guard.meminfo_path) < opt.guard.runtime_mem_kib)) {
        emit_stage("stock-browser-launch-refused");
        return -1;
    }
    int channel[2];
    if (!make_pipe_cloexec(channel)) return -1;
    if (!set_nonblock(channel[0])) { close(channel[0]); close(channel[1]); return -1; }
    pid_t pid = fork();
    if (pid != 0) {
        close(channel[1]);
        if (pid < 0) { close(channel[0]); return -1; }
        log_fd = channel[0];
        return pid;
    }
    close(channel[0]);
    if (dup2(channel[1], 3) < 0) _exit(125);
    if (fcntl(3, F_SETFD, 0) < 0) _exit(125);
    if (channel[1] != 3) close(channel[1]);
    long max_fd = sysconf(_SC_OPEN_MAX);
    if (max_fd <= 0 || max_fd > 4096) max_fd = 1024;
    for (int fd = 4; fd < max_fd; ++fd) close(fd);
    std::string idle;
    for (const auto& status : opt.resident_idle_status) {
        if (!idle.empty()) idle += ',';
        idle += status;
    }
    std::vector<std::string> env = {
        "PATH=/usr/local/bin:/usr/sbin:/usr/bin:/basic/bin:/sbin:/bin",
        "LD_LIBRARY_PATH=" + (opt.ld_library_path.empty() ? std::string("/lib:/usr/local/lib:/basic/lib:/vendor/lib/directfb:/mslib:/vendor/lib") : opt.ld_library_path),
        "DB_HOME=/var/tvservice", "ALVIDAA_IPC_QUEUE=" + opt.ipc_queue,
        "ALVIDAA_MODEL_RPC=" + opt.model_rpc, "ALVIDAA_RESIDENT_IDLE=" + idle
    };
    std::vector<char*> envp;
    for (auto& item : env) envp.push_back(&item[0]);
    envp.push_back(nullptr);
    char* const argv[] = {const_cast<char*>(opt.ui_binary.c_str()), const_cast<char*>("--replacement-stock-browser"), nullptr};
    execve(opt.ui_binary.c_str(), argv, envp.data());
    _exit(127);
}

// Wait while stock HisenseUI owns the TV, observing input read-only without
// grabbing devices. Returns true to re-takeover, false to exit cleanly.
bool wait_for_stock_settings_return(const CliOptions& opt, std::string& trigger_out, pid_t browser_child = -1, int browser_log = -1) {
    const std::string ret_file = opt.return_file.empty()
        ? (opt.guard.runtime_dir + "/return-from-stock")
        : opt.return_file;
    if (!ret_file.empty()) unlink(ret_file.c_str());
    g_return_signal = 0;

    std::vector<int> ev_fds;
    if (!opt.test_input_event.empty()) {
        int fd = open(opt.test_input_event.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) ev_fds.push_back(fd);
    } else {
        for (int i = 0; i < 8; ++i) {
            std::string p = "/dev/input/event" + std::to_string(i);
            int fd = open(p.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd >= 0) ev_fds.push_back(fd);
        }
    }

    std::string browser_pending;
    auto drain_browser_log = [&]() {
        if(browser_log<0)return;
        char buffer[4096];ssize_t n;
        while((n=read(browser_log,buffer,sizeof(buffer)))>0){
            browser_pending.append(buffer,size_t(n));
            size_t newline;
            while((newline=browser_pending.find('\n'))!=std::string::npos){
                picojson::value value;
                if(parse_json(browser_pending.substr(0,newline),value)&&value.is<picojson::object>())
                    emit_json(value.get<picojson::object>());
                browser_pending.erase(0,newline+1);
            }
            if(browser_pending.size()>16384)browser_pending.clear();
        }
    };
    auto close_ev = [&]() {
        for (size_t i = 0; i < ev_fds.size(); ++i) {
            if (ev_fds[i] >= 0) close(ev_fds[i]);
        }
        ev_fds.clear();
        if (browser_child > 0) {
            kill(browser_child, SIGTERM);
            for (int i=0; i<20; ++i) {
                if (waitpid(browser_child, nullptr, WNOHANG) == browser_child) { browser_child=-1; break; }
                sleep_ms(50);
            }
            if (browser_child > 0) { kill(browser_child, SIGKILL); waitpid(browser_child,nullptr,0); }
        }
        drain_browser_log();
        if(browser_log>=0)close(browser_log);
    };

    const uint64_t started_ms = monotonic_ms();
    while (true) {
        drain_browser_log();
        if (browser_child > 0) {
            int status=0;
            if (waitpid(browser_child,&status,WNOHANG)==browser_child) {
                emit_stage(WIFEXITED(status)&&WEXITSTATUS(status)==0?"stock-browser-active":"stock-browser-launch-failed");
                browser_child=-1;
            }
        }
        if (g_stop_signal != 0) {
            trigger_out = "stop-signal";
            close_ev();
            return false;
        }
        if (!opt.guard.stop_file.empty() && file_exists(opt.guard.stop_file)) {
            trigger_out = "stop-file";
            close_ev();
            return false;
        }
        if (opt.trial_expired()) {
            trigger_out = "trial-expired";
            close_ev();
            return false;
        }
        if (g_return_signal != 0) {
            g_return_signal = 0;
            trigger_out = "signal";
            close_ev();
            return true;
        }
        if (!ret_file.empty() && file_exists(ret_file)) {
            unlink(ret_file.c_str());
            trigger_out = "return-file";
            close_ev();
            return true;
        }

        std::vector<struct pollfd> pfds;
        for (size_t i = 0; i < ev_fds.size(); ++i) {
            if (ev_fds[i] >= 0) {
                struct pollfd p = {ev_fds[i], POLLIN, 0};
                pfds.push_back(p);
            }
        }
        if (pfds.empty()) {
            sleep_ms(150);
            continue;
        }
        int pr = poll(&pfds[0], static_cast<nfds_t>(pfds.size()), 150);
        if (pr <= 0) continue;

        const bool past_grace = (monotonic_ms() - started_ms) >= opt.stock_return_grace_ms;
        for (size_t i = 0; i < pfds.size(); ++i) {
            if (!(pfds[i].revents & (POLLIN | POLLHUP))) continue;
            struct input_event ev = {};
            while (true) {
                ssize_t n = read(pfds[i].fd, &ev, sizeof(ev));
                if (n == static_cast<ssize_t>(sizeof(ev))) {
                    if (past_grace && ev.type == EV_KEY && ev.value == 1 &&
                        (ev.code == KEY_HOME || ev.code == KEY_HOMEPAGE)) {
                        trigger_out = "home-key";
                        close_ev();
                        return true;
                    }
                    continue;
                }
                if (n == 0) {
                    close(pfds[i].fd);
                    for (size_t j = 0; j < ev_fds.size(); ++j) {
                        if (ev_fds[j] == pfds[i].fd) ev_fds[j] = -1;
                    }
                }
                break;
            }
        }
    }
}

void print_usage() {
    const char* msg =
        "Usage: alvidaa-supervisor <mode> [options]\n"
        "Modes:\n"
        "  --run          Take over from stock hisenseUI and supervise the UID-311 UI\n"
        "  --restore      Idempotent stock hisenseUI restoration\n"
        "  --read-prefs   Snapshot bounded UI preferences from --state (3 if absent)\n"
        "  --status       Print JSON health status without changing TV state\n"
        "  --self-check   Verify SHA-256 and JSON primitives and exit 0\n"
        "Options:\n"
        "  --profile <path>             Model profile JSON (staged model-profile.json or models.json)\n"
        "  --profile-id <id>            Profile ID to select when --profile points to models.json\n"
        "  --ui <path>                  UID-311 launcher binary\n"
        "  --assets <dir>               Read-only root-owned assets directory\n"
        "  --state <dir>                UID-311 state directory (catalog.json, alvidaa-prefs.json)\n"
        "  --apps-dir <dir>             Sideloaded native apps directory (default <parent-of-installDir>/apps)\n"
        "  --launchers-dir <dir>        Executable launchers directory (default <parent-of-installDir>/launchers)\n"
        "  --tvd-socket <path>          Unix socket for TV runtime IPC (default <runtime-dir>/alvidaa-tvd.sock)\n"
        "  --tvd-helper <path|none>     Headless UID-311 helper binary for external launchers (default: --ui; 'none' disables)\n"
        "  --pipe-presenter <path>      Optional FMTV2 presenter binary for renderer:\"fmtv-pipe\" launchers\n"
        "  --boot-state <dir>           Persistent boot/fallback state directory\n"
        "  --runtime-dir <dir>          Ephemeral tmpfs staging directory (default /dev/shm)\n"
        "  --stop-file <path>           Kill-switch / stop request flag file\n"
        "  --return-file <path>         Flag file to return from temporary stock TV Settings\n"
        "  --pid-file <path>            Supervisor PID file path\n"
        "  --trial-seconds <N>          Monotonic takeover limit; requires --trial-wrapper-pid <PID>\n"
        "  --allow-reboot               Consent to intentional reboot-strategy trial restore\n"
        "  --first-frame-timeout-ms <N> Startup first-frame deadline (default 20000)\n"
        "  --heartbeat-ms <N>           Heartbeat interval (default 500)\n"
        "  --catalog-refresh-ms <N>     Catalog refresh interval (default 2000)\n";
    ssize_t unused = write(STDERR_FILENO, msg, std::strlen(msg));
    (void)unused;
}

bool parse_args(int argc, char** argv, CliOptions& opt) {
    // Pre-pass: load --profile / --profile-id first so explicit CLI flags always override it.
    std::string pre_profile, pre_profile_id;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--profile") {
            if (i + 1 >= argc) return false;
            pre_profile = argv[++i];
        } else if (a == "--profile-id") {
            if (i + 1 >= argc) return false;
            pre_profile_id = argv[++i];
        }
    }
    if (!pre_profile.empty()) {
        ModelProfile prof;
        std::string perr;
        if (!load_model_profile_file(pre_profile, pre_profile_id, prof, perr)) {
            opt.profile_error = perr;
            return false;
        }
        apply_model_profile(prof, opt.guard, opt.app_paths, opt.catalog_paths);
        opt.profile_path = pre_profile;
        opt.profile_id = prof.id;
        opt.stock_browser_handoff = prof.stock_browser_handoff;
        opt.ipc_queue = prof.ipc_queue;
        opt.model_rpc = prof.model_rpc;
        opt.proc_name = prof.proc_name;
        opt.ld_library_path = prof.ld_library_path;
        opt.hotkey_config_path = prof.hotkey_config_path;
        opt.extra_env = prof.extra_env;
        opt.apm_arrow_keys = prof.apm_arrow_keys;
        opt.resident_idle_status = prof.resident_idle_status;
        if (!prof.apps_dir.empty()) {
            opt.apps_dir = prof.apps_dir;
        } else if (!prof.install_dir.empty()) {
            size_t slash = prof.install_dir.rfind('/');
            if (slash != std::string::npos && slash > 0) {
                opt.apps_dir = prof.install_dir.substr(0, slash) + "/apps";
            }
        }
        if (!prof.launchers_dir.empty()) {
            opt.launchers_dir = prof.launchers_dir;
        } else if (!prof.install_dir.empty()) {
            size_t slash = prof.install_dir.rfind('/');
            if (slash != std::string::npos && slash > 0) {
                opt.launchers_dir = prof.install_dir.substr(0, slash) + "/launchers";
            }
        }
    }

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto need_val = [&](std::string& out) -> bool {
            if (i + 1 >= argc) return false;
            out = argv[++i];
            return true;
        };
        if (a == "--run") opt.mode = "run";
        else if (a == "--restore") opt.mode = "restore";
        else if (a == "--defer-reboot") opt.defer_reboot = true;
        else if (a == "--read-prefs") opt.mode = "read-prefs";
        else if (a == "--dir-immutable") {
            opt.mode = "dir-immutable";
            if (!need_val(opt.immutable_path)) return false;
        } else if (a == "--set") {
            if (!need_val(opt.immutable_set)) return false;
            if (opt.immutable_set != "on" && opt.immutable_set != "off") return false;
        }
        else if (a == "--status") opt.mode = "status";
        else if (a == "--self-check") opt.mode = "self-check";
        else if (a == "--profile") { std::string unused; if (!need_val(unused)) return false; }
        else if (a == "--profile-id") { std::string unused; if (!need_val(unused)) return false; }
        else if (a == "--ui") { if (!need_val(opt.ui_binary)) return false; }
        else if (a == "--assets") { if (!need_val(opt.assets_dir)) return false; }
        else if (a == "--state") { if (!need_val(opt.state_dir)) return false; }
        else if (a == "--apps-dir") { if (!need_val(opt.apps_dir)) return false; }
        else if (a == "--launchers-dir") { if (!need_val(opt.launchers_dir)) return false; }
        else if (a == "--tvd-socket") { if (!need_val(opt.tvd_socket)) return false; }
        else if (a == "--tvd-helper") { if (!need_val(opt.tvd_helper)) return false; }
        else if (a == "--pipe-presenter") { if (!need_val(opt.pipe_presenter)) return false; }
        else if (a == "--boot-state") { if (!need_val(opt.guard.boot_state_dir)) return false; }
        else if (a == "--runtime-dir") { if (!need_val(opt.guard.runtime_dir)) return false; }
        else if (a == "--hotkey-config") { if (!need_val(opt.hotkey_config_path)) return false; }
        else if (a == "--stop-file") { if (!need_val(opt.guard.stop_file)) return false; }
        else if (a == "--return-file") { if (!need_val(opt.return_file)) return false; }
        else if (a == "--pid-file") { if (!need_val(opt.guard.pid_file)) return false; }
        else if (a == "--gpu-swap-interval") { if (!need_val(opt.gpu_swap_interval)) return false; }
        else if (a == "--gpu-finish") { opt.gpu_finish = true; }
        else if (a == "--allow-reboot") opt.allow_trial_reboot = true;
        else if (a == "--trial-wrapper-pid") {
            std::string v;
            if (!need_val(v) || !parse_u64_strict(v, opt.trial_wrapper_pid) || opt.trial_wrapper_pid <= 1) return false;
        } else if (a == "--trial-seconds") {
            std::string v;
            uint64_t seconds, now = monotonic_ms();
            if (!now || !need_val(v) || !parse_u64_strict(v, seconds) || !seconds || seconds > (UINT64_MAX - now) / 1000) return false;
            opt.trial_deadline_ms = now + seconds * 1000;
        } else if (a == "--first-frame-timeout-ms") {
            std::string v;
            if (!need_val(v) || !parse_u64_strict(v, opt.guard.first_frame_timeout_ms)) return false;
        } else if (a == "--heartbeat-ms") {
            std::string v;
            if (!need_val(v) || !parse_u64_strict(v, opt.guard.heartbeat_ms)) return false;
        } else if (a == "--catalog-refresh-ms") {
            std::string v;
            if (!need_val(v) || !parse_u64_strict(v, opt.guard.catalog_refresh_ms)) return false;
        } else if (a == "--stock-wait-explicit-ms") {
            std::string v;
            if (!need_val(v) || !parse_u64_strict(v, opt.guard.stock_wait_before_explicit_ms)) return false;
        } else if (a == "--stock-wait-total-ms") {
            std::string v;
            if (!need_val(v) || !parse_u64_strict(v, opt.guard.stock_wait_total_ms)) return false;
        } else if (a == "--stock-return-grace-ms") {
            std::string v;
            if (!need_val(v) || !parse_u64_strict(v, opt.stock_return_grace_ms)) return false;
        }
        // Test-harness path overrides (offline host integration tests only).
        else if (a == "--test-proc-root") { if (!need_val(opt.guard.proc_root)) return false; }
        else if (a == "--test-mountinfo") { if (!need_val(opt.guard.mountinfo_path)) return false; }
        else if (a == "--test-boot-id") { if (!need_val(opt.guard.boot_id_path)) return false; }
        else if (a == "--test-meminfo") { if (!need_val(opt.guard.meminfo_path)) return false; }
        else if (a == "--test-startgui") { if (!need_val(opt.guard.startgui_path)) return false; }
        else if (a == "--test-secure-exec") { if (!need_val(opt.guard.secure_exec_path)) return false; }
        else if (a == "--test-hisense-exe") {
            if (!need_val(opt.guard.hisense_ui_exe)) return false;
            opt.guard.stock_ui_exes.clear();
        }
        else if (a == "--test-sim-mount") { if (!need_val(opt.guard.sim_mount_file)) return false; }
        else if (a == "--test-sim-reboot") { if (!need_val(opt.guard.sim_reboot_file)) return false; }
        else if (a == "--test-diag-shm-dir") { if (!need_val(opt.guard.diag_shm_dir)) return false; }
        else if (a == "--test-apm-dir") { if (!need_val(opt.apm_dir)) return false; }
        else if (a == "--test-reboot-observe-ms") {
            std::string v;
            if (!need_val(v) || !parse_u64_strict(v, opt.guard.reboot_observe_ms)) return false;
        }
        else if (a == "--test-input-event") { if (!need_val(opt.test_input_event)) return false; }
        else if (a == "--test-app-root") {
            std::string root;
            if (!need_val(root)) return false;
            opt.app_paths.catalog_path = root + "/AllAppsData";
            opt.app_paths.config_index_path = root + "/appconfig_index.json";
            opt.app_paths.packages_path = root + "/appinfo.json";
            opt.app_paths.webengine_config_dir = root + "/configs";
            opt.app_paths.shadow_dir_1 = root + "/shadow1";
            opt.app_paths.shadow_dir_2 = root + "/shadow2";
            opt.app_paths.ads_cache_path = root + "/vidaaAdsClientID";
            opt.app_paths.channel_a_root = root + "/channelA";
            opt.catalog_paths.cloud_path = root + "/AllAppsData";
            opt.catalog_paths.installed_path = root + "/Appinfo.json";
            opt.app_paths.installed_apps_path = root + "/Appinfo.json";
            opt.catalog_paths.backup_path = root + "/brugerInfo.json";
            opt.catalog_paths.locked_path = root + "/lockedAppsData";
            opt.catalog_paths.hotel_path = root + "/hotelLockedApp.txt";
        } else if (a == "--test-relaxed") {
            // Only for unprivileged host simulation tests.
            opt.guard.require_lower_baseline = false;
            opt.guard.require_stock_uid311 = false;
            opt.guard.require_ui_uid311 = false;
            opt.guard.pin_secure_exec = false;
            opt.guard.check_memory_floor = false;
            opt.app_paths.enforce_ownership = false;
            opt.app_paths.skip_firmware_pins = true;
            opt.catalog_paths.enforce_ownership = false;
            opt.guard.trusted_path_uid = getuid();
        } else {
            return false;
        }
    }
    if (opt.trial_deadline_ms || opt.trial_wrapper_pid || opt.allow_trial_reboot) {
        if (opt.mode != "run" || !opt.trial_deadline_ms || !opt.trial_wrapper_pid ||
            opt.guard.restore_reboot != opt.allow_trial_reboot) return false;
    }
    return !opt.mode.empty() && (!opt.defer_reboot || opt.mode == "restore");
}

int run_self_check() {
    std::string h = sha256_hex("abc");
    const std::string expected = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    picojson::value v;
    bool json_ok = parse_json("{\"ok\":true,\"n\":42}", v) && v.is<picojson::object>();
    bool ok = (h == expected) && json_ok;
    picojson::object o;
    o["stage"] = picojson::value(std::string("self-check"));
    o["ok"] = picojson::value(ok);
    o["sha256"] = picojson::value(h);
    emit_json(o);
    return ok ? 0 : 1;
}

int run_dir_immutable(const CliOptions& opt) {
    picojson::object o;
    o["stage"] = picojson::value(std::string("dir-immutable"));
    o["path"] = picojson::value(opt.immutable_path);
    if (!is_safe_abs_path(opt.immutable_path)) {
        o["error"] = picojson::value(std::string("invalid path"));
        emit_json(o);
        return 2;
    }
    int fd = open(opt.immutable_path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        int e = errno;
        o["error"] = picojson::value(std::string(std::strerror(e)));
        emit_json(o);
        return (e == ENOTDIR || e == ELOOP) ? 2 : 1;
    }
    struct stat st = {};
    if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode)) {
        close(fd);
        o["error"] = picojson::value(std::string("not a directory"));
        emit_json(o);
        return 2;
    }
    int flags = 0;
    if (ioctl(fd, FS_IOC_GETFLAGS, &flags) != 0) {
        int e = errno;
        close(fd);
        if (e == ENOTTY || e == EOPNOTSUPP || e == EINVAL) {
            o["supported"] = picojson::value(false);
            emit_json(o);
            return 3;
        }
        o["error"] = picojson::value(std::string(std::strerror(e)));
        emit_json(o);
        return 1;
    }
    if (!opt.immutable_set.empty()) {
        int next = (opt.immutable_set == "on") ? (flags | FS_IMMUTABLE_FL) : (flags & ~FS_IMMUTABLE_FL);
        if (next != flags && ioctl(fd, FS_IOC_SETFLAGS, &next) != 0) {
            int e = errno;
            close(fd);
            if (e == ENOTTY || e == EOPNOTSUPP || e == EINVAL) {
                o["supported"] = picojson::value(false);
                emit_json(o);
                return 3;
            }
            o["supported"] = picojson::value(true);
            o["error"] = picojson::value(std::string(std::strerror(e)));
            emit_json(o);
            return 1;
        }
        if (ioctl(fd, FS_IOC_GETFLAGS, &flags) != 0) {
            int e = errno;
            close(fd);
            o["supported"] = picojson::value(true);
            o["error"] = picojson::value(std::string(std::strerror(e)));
            emit_json(o);
            return 1;
        }
    }
    close(fd);
    bool is_imm = (flags & FS_IMMUTABLE_FL) != 0;
    o["supported"] = picojson::value(true);
    o["immutable"] = picojson::value(is_imm);
    emit_json(o);
    if (!opt.immutable_set.empty()) {
        bool want = (opt.immutable_set == "on");
        if (is_imm != want) return 1;
    }
    return 0;
}

// The same open-file-description lock stays with the forked watchdog until rollback
// ends. Concurrent restores cannot race the marker or delete a still-active stage.
struct BootStateLock {
    int fd = -1;
    ~BootStateLock() { if (fd >= 0) close(fd); }
    bool acquire(const GuardConfig& cfg, bool create = true) {
        if (cfg.boot_state_dir.empty()) return false;
        if (create) mkdir(cfg.boot_state_dir.c_str(), 0700);
        fd = open(cfg.boot_state_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        struct stat st = {};
        return fd >= 0 && fstat(fd, &st) == 0 && st.st_uid == geteuid() && !(st.st_mode & 0022) &&
               flock(fd, LOCK_EX | LOCK_NB) == 0;
    }
};

int run_status(const CliOptions& opt) {
    std::string boot_id = read_boot_id(opt.guard.boot_id_path);
    std::vector<ProcIdentity> guis = scan_processes_by_exes(opt.guard.proc_root, opt.guard.effective_stock_ui_exes());
    FallbackMarker marker = read_fallback_marker(opt.guard);
    bool fallback_active = marker.valid && !boot_id.empty() && marker.boot_id == boot_id;
    bool override_mounted = is_override_mounted(opt.guard);
    bool disabled = !opt.guard.stop_file.empty() && file_exists(opt.guard.stop_file);

    pid_t sup_pid = 0;
    bool sup_alive = false;
    if (!opt.guard.pid_file.empty()) {
        std::string raw;
        if (read_proc_file(opt.guard.pid_file, raw, 4096)) {
            picojson::value pv;
            if (parse_json(raw, pv) && pv.is<picojson::object>()) {
                const picojson::object& po = pv.get<picojson::object>();
                uint32_t pid_u = 0;
                std::string start, exe;
                if (json_uint32(po, "pid", pid_u) && json_string(po, "start", start) && json_string(po, "exe", exe)) {
                    ProcIdentity expected;
                    expected.valid = true;
                    expected.pid = static_cast<pid_t>(pid_u);
                    expected.start = start;
                    expected.exe = exe;
                    sup_pid = expected.pid;
                    sup_alive = same_identity(read_proc_identity(opt.guard.proc_root, expected.pid), expected);
                }
            }
        }
    }

    picojson::object o;
    o["stage"] = picojson::value(std::string("status"));
    if (!opt.profile_id.empty()) o["profileId"] = picojson::value(opt.profile_id);
    if (!opt.ipc_queue.empty()) o["ipcQueue"] = picojson::value(opt.ipc_queue);
    if (!opt.model_rpc.empty()) o["modelRpc"] = picojson::value(opt.model_rpc);
    const std::string resolved_hk = discover_hotkey_config_path(opt.hotkey_config_path, opt.apm_dir);
    if (!resolved_hk.empty()) o["hotkeyConfigPath"] = picojson::value(resolved_hk);
    o["runtimeDir"] = picojson::value(opt.guard.runtime_dir);
    if (!opt.launchers_dir.empty()) o["launchersDir"] = picojson::value(opt.launchers_dir);
    if (!opt.state_dir.empty()) {
        o["activeLauncher"] = picojson::value(
            read_active_launcher(opt.state_dir, opt.guard.ui_uid, opt.catalog_paths.enforce_ownership));
    }
    const std::string tvd_sock = opt.tvd_socket.empty()
        ? (opt.guard.runtime_dir + "/alvidaa-tvd.sock")
        : opt.tvd_socket;
    o["tvdSocket"] = picojson::value(tvd_sock);
    if (!opt.tvd_helper.empty()) o["tvdHelper"] = picojson::value(opt.tvd_helper);
    o["bootId"] = picojson::value(boot_id);
    o["stockRunning"] = picojson::value(!guis.empty());
    o["stockCount"] = picojson::value(double(guis.size()));
    BootStateLock lock;
    if (!opt.ui_binary.empty()) {
        o["bootStateIdle"] = picojson::value(lock.acquire(opt.guard, false));
        o["replacementRunning"] = picojson::value(
            !scan_processes_by_exes(opt.guard.proc_root, opt.guard.path_aliases(opt.ui_binary)).empty());
    }
    if (!guis.empty()) o["stockPid"] = picojson::value(double(guis[0].pid));
    o["overrideMounted"] = picojson::value(override_mounted);
    o["disabled"] = picojson::value(disabled);
    o["fallbackActive"] = picojson::value(fallback_active);
    if (marker.valid) {
        o["lastFallbackBootId"] = picojson::value(marker.boot_id);
        o["lastFallbackReason"] = picojson::value(marker.reason);
        o["lastFallbackRecovered"] = picojson::value(marker.recovered);
    }
    o["restoreStrategy"] = picojson::value(std::string(opt.guard.restore_reboot ? "reboot" : "in-place"));
    RebootMarker reboot_marker = read_reboot_marker(opt.guard);
    if (reboot_marker.valid) {
        o["lastRebootBootId"] = picojson::value(reboot_marker.boot_id);
        o["lastRebootReason"] = picojson::value(reboot_marker.reason);
        o["lastRebootFailure"] = picojson::value(reboot_marker.failure);
        o["lastRebootConsumedBootId"] = picojson::value(reboot_marker.consumed_boot_id);
    }
    o["supervisorRunning"] = picojson::value(sup_alive);
    if (sup_pid > 0) o["supervisorPid"] = picojson::value(double(sup_pid));
    emit_json(o);
    return 0;
}

// restoreStrategy "reboot": a restore that stopped before the reboot decision (the
// override would not unmount, or the original script's hash changed) leaves no GUI,
// and stock cannot start in place. No second automatic reboot path: say it plainly.
void report_manual_power_cycle(const GuardConfig& cfg, const RestoreResult& res) {
    if (!cfg.restore_reboot || res.ok || res.reboot_required) return;
    emit_stage("manual-power-cycle-required",
               "restore failed before the reboot step (" + res.error +
                   "); stock GUI cannot start in place: power-cycle the TV by hand");
}

int run_restore(const CliOptions& opt) {
    bool supervisor_was_running = false;
    // Stop recorded supervisor first if still alive.  A supervisor stopped by a
    // signal never reboots (the signal may be system shutdown); this command does.
    if (!opt.guard.pid_file.empty()) {
        std::string raw;
        if (read_proc_file(opt.guard.pid_file, raw, 4096)) {
            picojson::value pv;
            if (parse_json(raw, pv) && pv.is<picojson::object>()) {
                const picojson::object& po = pv.get<picojson::object>();
                uint32_t pid_u = 0;
                std::string start, exe;
                if (json_uint32(po, "pid", pid_u) && json_string(po, "start", start) && json_string(po, "exe", exe)) {
                    ProcIdentity sup;
                    sup.valid = true;
                    sup.pid = static_cast<pid_t>(pid_u);
                    sup.start = start;
                    sup.exe = exe;
                    supervisor_was_running = same_identity(read_proc_identity(opt.guard.proc_root, sup.pid), sup);
                    if (supervisor_was_running && (sup.exe != read_proc_identity(opt.guard.proc_root, getpid()).exe ||
                        !stop_owned_process(opt.guard.proc_root, sup, 6000, 2000))) {
                        emit_stage("manual-recovery-required", "cannot verify/stop launcher supervisor; keep files, power-cycle manually");
                        return 1;
                    }
                }
            }
        }
    }

    BootStateLock lock;
    if (!lock.acquire(opt.guard)) {
        emit_stage("manual-recovery-required", "boot state busy or untrusted; keep files and retry after a manual power cycle");
        return 1;
    }
    if (opt.defer_reboot && (opt.ui_binary.empty() ||
            !scan_processes_by_exes(opt.guard.proc_root, opt.guard.path_aliases(opt.ui_binary)).empty())) {
        emit_stage("manual-recovery-required", "replacement UI not verified stopped; keep files and retry after a manual power cycle");
        return 1;
    }
    mkdir(opt.guard.runtime_dir.c_str(), 0711);
    RestorePlan plan;
    plan.boot_id = read_boot_id(opt.guard.boot_id_path);
    plan.restart_claim_path = opt.guard.runtime_dir + "/alvidaa-restore-claim-" +
                              std::to_string(static_cast<long>(getpid()));
    if (opt.guard.require_lower_baseline) {
        for (size_t i = 0; i < opt.guard.lower_exes.size(); ++i) {
            std::vector<ProcIdentity> found =
                scan_processes_by_exes(opt.guard.proc_root, opt.guard.path_aliases(opt.guard.lower_exes[i]));
            if (found.size() == 1) plan.lower.push_back(found[0]);
        }
    }
    plan.takeover = supervisor_was_running || is_override_mounted(opt.guard);
    {
        std::string baseline;
        int error = 0;
        FileReadPolicy policy;
        policy.check_uid = true;
        policy.uid = geteuid();
        policy.forbidden_mode_bits = 0022;
        policy.max_bytes = 256;
        if (read_file_checked(opt.guard.boot_state_dir + "/startgui-baseline", policy, baseline, &error)) {
            const size_t nl = baseline.find('\n');
            if (nl == std::string::npos || nl == 0 || baseline.size() != nl + 65 ||
                baseline.find_first_not_of("0123456789abcdef", nl + 1) != std::string::npos) {
                emit_stage("manual-recovery-required", "invalid rollback baseline; keep files and power-cycle manually");
                return 1;
            }
            if (baseline.substr(0, nl) == plan.boot_id) plan.original_hash = baseline.substr(nl + 1);
        } else if (error != ENOENT) {
            emit_stage("manual-recovery-required", "cannot verify rollback baseline; keep files and power-cycle manually");
            return 1;
        }
        if (plan.boot_id.empty() || (plan.takeover && plan.original_hash.empty())) {
            emit_stage("manual-recovery-required", "no verified rollback baseline; keep files and power-cycle manually");
            return 1;
        }
    }
    RestoreResult res = restore_stock_gui(opt.guard, plan);
    unlink(plan.restart_claim_path.c_str());
    report_manual_power_cycle(opt.guard, res);
    if (res.reboot_required && opt.defer_reboot) {
        res.ok = true;  // unmount and hash verified; let uninstall finish before manual power cycling
        res.error.clear();
    } else if (res.reboot_required) {
        emit_stage("controlled-reboot", "restore-command");
        std::string err;
        res.ok = controlled_reboot(opt.guard, plan, "restore-command", picojson::object(), err, &g_stop_signal);
        res.error = err;
    }

    picojson::value rv;
    parse_json(res.to_json(), rv);
    picojson::object o;
    o["stage"] = picojson::value(std::string("restore"));
    o["result"] = rv;
    emit_json(o);
    return res.ok ? 0 : 1;
}

// Independent forked watchdog process: monitors supervisor liveness via pipe EOF
// + /proc identity and restores stock hisenseUI if supervisor dies unexpectedly.
void run_watchdog_child(int read_fd,
                        const GuardConfig& cfg,
                        const ProcIdentity& parent_id,
                        RestorePlan plan,
                        const std::string& stage_dir, uint64_t trial_deadline_ms) {
    signal(SIGINT, SIG_IGN);
    signal(SIGTERM, SIG_DFL);
    setsid();
    set_nonblock(read_fd);

    std::string pending;
    bool disarmed = false;
    bool parent_lost = false;

    while (!disarmed && !parent_lost) {
        struct pollfd p = {read_fd, POLLIN, 0};
        int pr = poll(&p, 1, 250);
        if (pr > 0) {
            char buf[512];
            ssize_t n = read(read_fd, buf, sizeof(buf));
            if (n > 0) {
                pending.append(buf, static_cast<size_t>(n));
                size_t nl = 0;
                while ((nl = pending.find('\n')) != std::string::npos) {
                    std::string line = pending.substr(0, nl);
                    pending.erase(0, nl + 1);
                    if (line == "DISARM") {
                        disarmed = true;
                        break;
                    }
                    if (line == "RESTORING") trial_deadline_ms = 0;
                    if (line == "TAKEOVER") plan.takeover = true;
                    if (line.compare(0, 4, "ARM ") == 0) {
                        std::istringstream ss(line.substr(4));
                        long pid_l = 0;
                        std::string start, exe;
                        if (ss >> pid_l >> start && std::getline(ss, exe)) {
                            if (!exe.empty() && exe[0] == ' ') exe.erase(0, 1);
                            plan.ui_child.valid = true;
                            plan.ui_child.pid = static_cast<pid_t>(pid_l);
                            plan.ui_child.start = start;
                            plan.ui_child.exe = exe;
                        }
                    }
                }
            } else if (n == 0) {
                parent_lost = true;
            } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                parent_lost = true;
            }
        } else if (pr == 0) {
            if (!same_identity(read_proc_identity(cfg.proc_root, parent_id.pid), parent_id)) {
                parent_lost = true;
            }
        }
        // A stuck setup must not outlive the trial. Allow the ordinary loop to begin
        // verified rollback first; recovery itself is not subject to the trial limit.
        uint64_t now = monotonic_ms();
        if (pr == 0 && trial_deadline_ms && now >= trial_deadline_ms && now - trial_deadline_ms >= 1000) {
            owned_kill(cfg.proc_root, parent_id, SIGKILL);
        }
    }
    close(read_fd);
    if (disarmed) _exit(0);

    // Supervisor died without disarming: restore stock hisenseUI immediately.
    RestoreResult res = restore_stock_gui(cfg, plan);
    write_fallback_marker(cfg, plan.boot_id, "supervisor-exited", res.ok);
    write_atomic_file(stage_dir + "/watchdog.json", res.to_json() + "\n", 0600);
    report_manual_power_cycle(cfg, res);
    if (res.reboot_required) {
        unlink(plan.override_path.c_str());
        unlink((stage_dir + "/hotkeys.ini").c_str());
        res.error = "supervisor loss may be standby: not rebooting; power-cycle manually if stock stays dark";
        emit_stage("manual-power-cycle-required", res.error);
        write_atomic_file(stage_dir + "/watchdog.json", res.to_json() + "\n", 0600);
        _exit(1);
    }
    if (res.ok) {
        unlink(plan.override_path.c_str());
        unlink(plan.restart_claim_path.c_str());
        unlink((stage_dir + "/hotkeys.ini").c_str());
        unlink((stage_dir + "/watchdog.json").c_str());
        rmdir(stage_dir.c_str());
    }
    _exit(res.ok ? 0 : 1);
}

int run_supervisor(const CliOptions& opt) {
    if (opt.ui_binary.empty() || opt.assets_dir.empty() || opt.state_dir.empty()) {
        emit_stage("preparation-error", "missing required --ui, --assets, or --state");
        return 1;
    }
    if (!opt.guard.stop_file.empty() && file_exists(opt.guard.stop_file)) {
        emit_stage("disabled", "stop file present before start");
        return 0;
    }

    std::string boot_id = read_boot_id(opt.guard.boot_id_path);
    if (boot_id.empty()) {
        emit_stage("preparation-error", "unable to read boot_id");
        return 1;
    }

    BootStateLock lock;
    if (!lock.acquire(opt.guard)) {
        emit_stage("preparation-error", "boot state busy or untrusted; takeover refused");
        return 1;
    }
    if (file_exists(opt.guard.boot_state_dir + "/uninstalling")) {
        emit_stage("disabled", "uninstall in progress");
        return 0;
    }
    // Profiles that restore stock by rebooting cannot retry in place: a failure on this
    // boot still means stock for the rest of it (later boots: the reboot marker cooldown).
    FallbackMarker prev_fb = read_fallback_marker(opt.guard);
    if (opt.guard.restore_reboot && prev_fb.valid && prev_fb.boot_id == boot_id) {
        picojson::object o;
        o["stage"] = picojson::value(std::string("fallback-active-for-boot"));
        o["bootId"] = picojson::value(boot_id);
        o["reason"] = picojson::value(prev_fb.reason);
        emit_json(o);
        return 0;
    }

    if (opt.guard.restore_reboot) {
        // Probe the persistent boot-state dir: without a writable marker a restore
        // could not reboot safely, so never take over.
        const std::string probe = opt.guard.boot_state_dir + "/.write-probe";
        mkdir(opt.guard.boot_state_dir.c_str(), 0700);
        if (opt.guard.boot_state_dir.empty() || !write_atomic_file(probe, "probe\n", 0600) || unlink(probe.c_str()) != 0) {
            emit_stage("preparation-error", "restoreStrategy reboot needs a writable persistent --boot-state");
            return 1;
        }
        RebootMarker marker;
        RebootGate gate = consume_reboot_marker(opt.guard, boot_id, marker);
        if (gate == kRebootGateCooldown || gate == kRebootGatePending) {
            picojson::object o;
            o["stage"] = picojson::value(std::string(gate == kRebootGateCooldown ? "reboot-restore-cooldown"
                                                                              : "reboot-restore-pending"));
            o["bootId"] = picojson::value(boot_id);
            o["rebootBootId"] = picojson::value(marker.boot_id);
            o["reason"] = picojson::value(marker.reason);
            emit_json(o);
            return 0;
        }
        if (gate == kRebootGateSettingsReturn) {
            // Rebooted into stock TV Settings: stay out until the viewer asks to come back.
            emit_stage("stock-settings-active", "after-reboot");
            std::string trigger;
            if (!wait_for_stock_settings_return(opt, trigger)) {
                emit_stage("stock-settings-exit", trigger);
                return 0;
            }
            emit_stage("stock-settings-return", trigger);
        }
    }

    // Baseline verification before touching anything.
    std::vector<ProcIdentity> lower_baseline;
    if (opt.guard.require_lower_baseline) {
        for (size_t i = 0; i < opt.guard.lower_exes.size(); ++i) {
            std::vector<ProcIdentity> found =
                scan_processes_by_exes(opt.guard.proc_root, opt.guard.path_aliases(opt.guard.lower_exes[i]));
            if (found.size() != 1) {
                emit_stage("preparation-error", "missing or duplicate lower service: " + opt.guard.lower_exes[i]);
                return 1;
            }
            lower_baseline.push_back(found[0]);
        }
    }

    std::vector<ProcIdentity> stock_guis = scan_processes_by_exes(opt.guard.proc_root, opt.guard.effective_stock_ui_exes());
    if (stock_guis.size() != 1) {
        emit_stage("preparation-error", "unexpected stock GUI count");
        return 1;
    }
    ProcIdentity stock_gui = stock_guis[0];
    if (opt.guard.require_stock_uid311 && !stock_gui.all_uids_equal(opt.guard.ui_uid)) {
        emit_stage("preparation-error", "stock GUI credentials mismatch");
        return 1;
    }

    if (opt.guard.check_memory_floor) {
        uint64_t avail = read_mem_available_kib(opt.guard.meminfo_path);
        if (avail < opt.guard.pre_takeover_kib) {
            emit_stage("preparation-error", "memory floor not met before takeover");
            return 1;
        }
    }

    if (is_override_mounted(opt.guard)) {
        emit_stage("preparation-error", "existing startgui override mounted");
        return 1;
    }

    std::string original_startgui_hash;
    if (!sha256_file(opt.guard.startgui_real_path(), original_startgui_hash, 1024u * 1024u)) {
        emit_stage("preparation-error", "cannot hash startgui.sh");
        return 1;
    }
    if (!write_atomic_file(opt.guard.boot_state_dir + "/startgui-baseline",
                           boot_id + "\n" + original_startgui_hash, 0600)) {
        emit_stage("preparation-error", "cannot save rollback baseline");
        return 1;
    }
    if (opt.guard.pin_secure_exec) {
        std::string se_hash;
        if (!sha256_file(opt.guard.secure_exec_path, se_hash, 8u * 1024u * 1024u) ||
            se_hash != opt.guard.secure_exec_sha256) {
            emit_stage("preparation-error", "secure_exec pin mismatch");
            return 1;
        }
    }

    BrowserApps browser_apps(opt.app_paths);
    if (!opt.app_paths.skip_firmware_pins && !browser_apps.check_plex_profile()) {
        emit_stage("preparation-error", "unsupported firmware or Plex profile");
        return 1;
    }

    // Prepare ephemeral stage directory for bind-mount override and claim lock.
    mkdir(opt.guard.runtime_dir.c_str(), 0711);
    std::string stage_dir = opt.guard.runtime_dir + "/alvidaa-supervisor-" + std::to_string(static_cast<long>(getpid()));
    if (mkdir(stage_dir.c_str(), 0711) != 0) {
        emit_stage("preparation-error", "cannot create ephemeral stage dir: " + stage_dir);
        return 1;
    }
    std::string override_path = stage_dir + "/startgui.sh";
    const std::string override_body = "#!/bin/sh\n# Reversible alvidaa supervisor override: original untouched.\nexit 0\n";
    if (!write_atomic_file(override_path, override_body, 0555)) {
        rmdir(stage_dir.c_str());
        emit_stage("preparation-error", "cannot write override startgui.sh");
        return 1;
    }

    ProcIdentity self_id = read_proc_identity(opt.guard.proc_root, getpid());
    if (!self_id.valid) {
        unlink(override_path.c_str());
        rmdir(stage_dir.c_str());
        emit_stage("preparation-error", "cannot verify supervisor identity for watchdog");
        return 1;
    }
    if (!opt.guard.pid_file.empty()) {
        picojson::object po;
        po["pid"] = picojson::value(double(self_id.pid));
        po["start"] = picojson::value(self_id.start);
        po["exe"] = picojson::value(self_id.exe);
        write_atomic_file(opt.guard.pid_file, picojson::value(po).serialize() + "\n", 0600);
    }

    RestorePlan plan;
    plan.override_path = override_path;
    plan.original_hash = original_startgui_hash;
    plan.boot_id = boot_id;
    plan.restart_claim_path = stage_dir + "/restart.claim";
    plan.lower = lower_baseline;

    // Seed catalog.json and initialize metadata publisher.
    std::string raw_seed = "{\"apps\":[{\"id\":\"42\",\"name\":\"Plex\"}],\"inputs\":[]}";
    std::string packaged_catalog = opt.assets_dir + "/catalog.json";
    {
        FileReadPolicy cp;
        cp.max_bytes = 131072;
        cp.check_nlink_one = true;
        cp.forbidden_mode_bits = 0002;
        cp.require_utf8 = true;
        std::string tmp_seed;
        if (read_file_checked(packaged_catalog, cp, tmp_seed)) {
            raw_seed = tmp_seed;
        }
    }
    picojson::value seed_val;
    if (!parse_json(raw_seed, seed_val) || !seed_val.is<picojson::object>()) {
        parse_json("{\"apps\":[{\"id\":\"42\",\"name\":\"Plex\"}],\"inputs\":[]}", seed_val);
        raw_seed = "{\"apps\":[{\"id\":\"42\",\"name\":\"Plex\"}],\"inputs\":[]}";
    }
    NativeCatalog catalog(opt.state_dir, seed_val, opt.catalog_paths, &browser_apps);
    if (!opt.apps_dir.empty()) {
        catalog.set_native_apps_dir(opt.apps_dir, opt.guard.trusted_path_uid);
    }
    if (!catalog.valid() || !catalog.publish(raw_seed)) {
        unlink(override_path.c_str());
        rmdir(stage_dir.c_str());
        if (!opt.guard.pid_file.empty()) unlink(opt.guard.pid_file.c_str());
        emit_stage("preparation-error", "unsafe or unwritable state directory");
        return 1;
    }

    // Signal handlers for clean shutdown and stock-settings return.
    struct sigaction sa = {};
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = handle_stop_signal;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    struct sigaction sa_ret = {};
    sigemptyset(&sa_ret.sa_mask);
    sa_ret.sa_handler = handle_return_signal;
    sigaction(SIGUSR1, &sa_ret, nullptr);
    signal(SIGPIPE, SIG_IGN);

    bool is_failure = false;
    std::string failure_reason;
    std::string stop_cause;
    bool settings_reboot = false;
    RestoreResult restored;
    // Owner decision (finding 151): a launcher that fails goes back up, not to stock for
    // good. Stock is kept only after three restarts in a row that did not last a minute.
    uint64_t frame_ms = 0;
    int failed_starts = 0;
    auto rediscover_stock = [&]() -> bool {
        std::vector<ProcIdentity> found;
        const std::vector<std::string> return_exes = opt.guard.effective_stock_ui_exes();
        for (int i = 0; i < 50; ++i) {
            found = scan_processes_by_exes(opt.guard.proc_root, return_exes);
            if (found.size() == 1) break;
            sleep_ms(100);
        }
        if (found.size() != 1) {
            is_failure = true;
            failure_reason = found.empty() ? "stock-missing-on-return" : "stock-ambiguous-on-return";
            return false;
        }
        if (opt.guard.require_stock_uid311 && !found[0].all_uids_equal(opt.guard.ui_uid)) {
            is_failure = true;
            failure_reason = "stock-uid-mismatch-on-return";
            return false;
        }
        stock_gui = found[0];
        return true;
    };
    // Tail of the UI's stdout/stderr, kept for the restore diagnostics only.
    std::string ui_output_tail;
    auto keep_ui_output = [&](const char* data, size_t n) {
        if (!opt.guard.restore_reboot) return;
        ui_output_tail.append(data, n);
        if (ui_output_tail.size() > 4096) ui_output_tail.erase(0, ui_output_tail.size() - 4096);
    };

    while (true) {
        plan.takeover = false;
        plan.ui_child = ProcIdentity();
        plan.original_stock = stock_gui;
        unlink(plan.restart_claim_path.c_str());

        // Arm independent forked watchdog BEFORE mounting override or stopping stock.
        int wd_pipe[2] = {-1, -1};
        if (!make_pipe_cloexec(wd_pipe)) {
            unlink(override_path.c_str());
            rmdir(stage_dir.c_str());
            if (!opt.guard.pid_file.empty()) unlink(opt.guard.pid_file.c_str());
            emit_stage("preparation-error", "cannot create watchdog pipe");
            return 1;
        }
        pid_t wd_pid = fork();
        if (wd_pid < 0) {
            close(wd_pipe[0]);
            close(wd_pipe[1]);
            unlink(override_path.c_str());
            rmdir(stage_dir.c_str());
            if (!opt.guard.pid_file.empty()) unlink(opt.guard.pid_file.c_str());
            emit_stage("preparation-error", "cannot fork watchdog");
            return 1;
        }
        if (wd_pid == 0) {
            close(wd_pipe[1]);
            run_watchdog_child(wd_pipe[0], opt.guard, self_id, plan, stage_dir, opt.trial_deadline_ms);
        }
        close(wd_pipe[0]);
        emit_stage("watchdog-armed");

        is_failure = false;
        failure_reason.clear();
        frame_ms = 0;
        bool stock_settings_handoff = false;
        bool stock_browser_requested = false;
        pid_t ui_pid = -1;
        int fd1_r = -1, fd2_r = -1, fd3_r = -1, fd4_w = -1, fd6_w = -1, fd8_r = -1;

    auto setup_stopped = [&]() {
        if (g_stop_signal) stop_cause = "stop-signal";
        else if (opt.trial_wrapper_pid && static_cast<uint64_t>(getppid()) != opt.trial_wrapper_pid)
            stop_cause = "trial-wrapper-lost";
        else if (opt.trial_expired()) stop_cause = "trial-expired";
        else if (file_exists(opt.guard.stop_file)) stop_cause = "stop-file";
        else return false;
        emit_stage(stop_cause);
        return true;
    };
    do {
        if (setup_stopped()) break;
        // Bind-mount startgui.sh override.
        std::string mount_err;
        if (!mount_startgui_override(opt.guard, override_path, mount_err)) {
            is_failure = true;
            failure_reason = mount_err;
            break;
        }

        // Stop stock hisenseUI cleanly.
        if (!same_identity(read_proc_identity(opt.guard.proc_root, stock_gui.pid), stock_gui)) {
            is_failure = true;
            failure_reason = "stock identity changed before stop";
            break;
        }
        write_graphics_diagnostics(opt.guard, "pre-takeover");
        // From here on a stock GUI that shows up is a respawn, not the stock we stopped.
        if (setup_stopped()) break;
        if (!write_all_best_effort(wd_pipe[1], "TAKEOVER\n")) {
            is_failure = true;
            failure_reason = "watchdog unavailable before stock stop";
            break;
        }
        plan.takeover = true;
        if (!stop_owned_process(opt.guard.proc_root, stock_gui, 3000, 2000) ||
            !scan_processes_by_exes(opt.guard.proc_root, opt.guard.effective_stock_ui_exes()).empty()) {
            is_failure = true;
            failure_reason = "stock GUI failed to stop";
            break;
        }
        emit_stage("stock-owner-stopped");
        if (setup_stopped()) break;
        write_graphics_diagnostics(opt.guard, "stock-stopped");

        // Publish fresh catalog metadata before launching UI.
        bool cat_ok = catalog.refresh();
        {
            picojson::object co;
            co["stage"] = picojson::value(std::string("native-catalog"));
            co["available"] = picojson::value(cat_ok);
            co["skippedRows"] = picojson::value(double(catalog.skipped_rows()));
            co["sideLoadedTiles"] = picojson::value(double(catalog.side_loaded_tiles()));
            co["sideLoadedTilesRefused"] = picojson::value(double(catalog.side_loaded_tiles_refused()));
            co["nativeApps"] = picojson::value(double(catalog.native_apps()));
            co["nativeAppsRefused"] = picojson::value(double(catalog.native_apps_refused()));
            emit_json(co);
        }

        // Stage read-only copy of the APM hotkey INI for UID-311 UI and extract bgAppType IDs.
        // Auto-discovers regional application-config*.ini when configured is empty, "auto",
        // or points to a missing file under apm_dir.
        std::string staged_hotkeys_path;
        std::set<std::string> apm_bg_apps;
        const std::string resolved_hk = discover_hotkey_config_path(opt.hotkey_config_path, opt.apm_dir);
        if (!opt.hotkey_config_path.empty() || !resolved_hk.empty()) {
            FileReadPolicy hk_pol;
            hk_pol.max_bytes = 128u * 1024u;
            hk_pol.forbidden_mode_bits = 0022;
            hk_pol.require_utf8 = false;
            hk_pol.reject_nul = true;
            std::string hk_raw;
            bool hk_ok = !resolved_hk.empty() && read_file_checked(resolved_hk, hk_pol, hk_raw) && !hk_raw.empty();
            if (hk_ok) {
                apm_bg_apps = parse_apm_bg_apps(hk_raw);
                std::string candidate_hk = stage_dir + "/hotkeys.ini";
                if (write_atomic_file(candidate_hk, hk_raw, 0444)) {
                    staged_hotkeys_path = candidate_hk;
                } else {
                    hk_ok = false;
                }
            }
            picojson::object ho;
            ho["stage"] = picojson::value(std::string("hotkey-config"));
            ho["available"] = picojson::value(hk_ok);
            if (hk_ok) {
                ho["path"] = picojson::value(resolved_hk);
                ho["bytes"] = picojson::value(double(hk_raw.size()));
                ho["bgApps"] = picojson::value(double(apm_bg_apps.size()));
            }
            emit_json(ho);
        }

        // Start the local TV runtime IPC socket (alvidaa-tvd.sock) for executable
        // launchers and live launcher switching.
        const std::string tvd_sock_path = opt.tvd_socket.empty()
            ? (opt.guard.runtime_dir + "/alvidaa-tvd.sock")
            : opt.tvd_socket;
        alvidaa::tvd::TvdServer tvd_server;
        {
            std::string tvd_err;
            bool tvd_ok = tvd_server.start(tvd_sock_path, opt.guard.ui_uid, opt.guard.require_ui_uid311, tvd_err);
            picojson::object to;
            to["stage"] = picojson::value(std::string("tvd-socket"));
            to["path"] = picojson::value(tvd_sock_path);
            to["available"] = picojson::value(tvd_ok);
            if (!tvd_ok) to["reason"] = picojson::value(tvd_err);
            emit_json(to);
            if (!tvd_ok && !opt.tvd_socket.empty()) {
                is_failure = true;
                failure_reason = "tvd-socket-bind-failed: " + tvd_err;
                break;
            }
        }

        uint64_t catalog_revision = 1;
        std::string active_input_id;
        std::string pending_launcher_id;

        auto load_catalog_json = [&]() -> picojson::object {
            picojson::object obj;
            FileReadPolicy cp;
            cp.max_bytes = 262144;
            cp.check_uid = false;
            cp.forbidden_mode_bits = 0002;
            cp.require_utf8 = true;
            std::string raw;
            if (read_file_checked(opt.state_dir + "/catalog.json", cp, raw)) {
                picojson::value v;
                if (parse_json(raw, v) && v.is<picojson::object>()) {
                    obj = v.get<picojson::object>();
                }
            }
            if (obj.find("apps") == obj.end() || !obj["apps"].is<picojson::array>()) {
                obj["apps"] = picojson::value(picojson::array());
            }
            if (obj.find("inputs") == obj.end() || !obj["inputs"].is<picojson::array>()) {
                obj["inputs"] = picojson::value(picojson::array());
            }
            return obj;
        };

        // One pass per UI process. A failed UI is replaced here with stock still stopped, so
        // the screen goes from the launcher straight back to the launcher (finding 151).
        for (;;) {
        frame_ms = 0;

        // Resolve which executable launcher owns this pass.
        std::string desired_launcher = pending_launcher_id.empty()
            ? read_active_launcher(opt.state_dir, opt.guard.ui_uid, opt.catalog_paths.enforce_ownership)
            : pending_launcher_id;
        pending_launcher_id.clear();

        LauncherManifest active_manifest = make_builtin_launcher(opt.ui_binary);
        if (desired_launcher != kDefaultLauncherId) {
            LauncherManifest ext;
            std::string lerr;
            if (load_launcher_manifest(opt.launchers_dir, desired_launcher,
                                       opt.guard.trusted_path_uid,
                                       opt.catalog_paths.enforce_ownership,
                                       ext, lerr, true)) {
                active_manifest = ext;
            } else {
                write_launcher_fallback_record(opt.guard, boot_id, desired_launcher, lerr);
                write_active_launcher(opt.state_dir, kDefaultLauncherId,
                                      opt.guard.ui_uid, opt.catalog_paths.enforce_ownership);
                picojson::object fbo;
                fbo["stage"] = picojson::value(std::string("launcher-fallback"));
                fbo["failedLauncher"] = picojson::value(desired_launcher);
                fbo["reason"] = picojson::value(lerr);
                fbo["fallbackTo"] = picojson::value(std::string(kDefaultLauncherId));
                emit_json(fbo);
                active_manifest = make_builtin_launcher(opt.ui_binary);
            }
        }
        const bool is_builtin_ui = active_manifest.builtin;
        const bool use_embedded_pipe = (!is_builtin_ui &&
                                        active_manifest.renderer == kRendererFmtvPipe &&
                                        opt.pipe_presenter.empty());
        auto publish_launchers_snapshot = [&]() {
            std::vector<LauncherManifest> llist = scan_launchers_dir(
                opt.launchers_dir, opt.ui_binary, opt.guard.trusted_path_uid,
                opt.catalog_paths.enforce_ownership);
            write_launchers_snapshot(opt.state_dir, llist, active_manifest.id,
                                     opt.guard.ui_uid, opt.catalog_paths.enforce_ownership);
        };
        publish_launchers_snapshot();
        {
            picojson::object lso;
            lso["stage"] = picojson::value(std::string("launcher-selected"));
            lso["id"] = picojson::value(active_manifest.id);
            lso["renderer"] = picojson::value(launcher_renderer_name(active_manifest.renderer));
            lso["builtin"] = picojson::value(is_builtin_ui);
            lso["embeddedPipe"] = picojson::value(use_embedded_pipe);
            emit_json(lso);
        }

        auto build_common_env = [&]() -> std::vector<std::string> {
            std::vector<std::string> env_strs;
            env_strs.push_back("PATH=/usr/local/bin:/usr/sbin:/usr/bin:/basic/bin:/sbin:/bin");
            const std::string ld_path = opt.ld_library_path.empty()
                ? std::string("/lib:/usr/local/lib:/basic/lib:/vendor/lib/directfb:/mslib:/vendor/lib")
                : opt.ld_library_path;
            env_strs.push_back("LD_LIBRARY_PATH=" + ld_path);
            env_strs.push_back("DB_HOME=/var/tvservice");
            for (size_t i = 0; i < opt.extra_env.size(); ++i) {
                env_strs.push_back(opt.extra_env[i]);
            }
            if (!tvd_server.socket_path().empty()) {
                env_strs.push_back("ALVIDAA_TVD_SOCK=" + tvd_server.socket_path());
            }
            env_strs.push_back("ALVIDAA_LAUNCHER_ID=" + active_manifest.id);
            env_strs.push_back("ALVIDAA_LAUNCHER_RENDERER=" + launcher_renderer_name(active_manifest.renderer));
            env_strs.push_back("ALVIDAA_LAUNCHER_PROTOCOL=" + std::to_string(kLauncherProtocolVersion));
            env_strs.push_back("ALVIDAA_ASSETS_DIR=" + opt.assets_dir);
            env_strs.push_back("ALVIDAA_STATE_DIR=" + opt.state_dir);
            if (!opt.ipc_queue.empty() && opt.ipc_queue != "auto") {
                env_strs.push_back("ALVIDAA_IPC_QUEUE=" + opt.ipc_queue);
            }
            if (!opt.model_rpc.empty() && opt.model_rpc != "auto") {
                env_strs.push_back("ALVIDAA_MODEL_RPC=" + opt.model_rpc);
            }
            if (!opt.proc_name.empty()) {
                env_strs.push_back("ALVIDAA_PROC_NAME=" + opt.proc_name);
            }
            if (!staged_hotkeys_path.empty()) {
                env_strs.push_back("ALVIDAA_HOTKEY_CONFIG=" + staged_hotkeys_path);
            }
            if (!opt.gpu_swap_interval.empty()) {
                env_strs.push_back("ALVIDAA_GPU_SWAP_INTERVAL=" + opt.gpu_swap_interval);
            }
            if (opt.gpu_finish) {
                env_strs.push_back("ALVIDAA_GPU_FINISH=1");
            }
            if (opt.profile_id == "mtk9655-systemui" || opt.proc_name == "SystemUI") {
                env_strs.push_back("ALVIDAA_EXTRA_GRAPHICS_NODES=1");
            }
            if (opt.apm_arrow_keys) {
                env_strs.push_back("ALVIDAA_APM_ARROWS=1");
            }
            if (!opt.resident_idle_status.empty()) {
                std::string joined;
                for (size_t i = 0; i < opt.resident_idle_status.size(); ++i) {
                    if (i) joined += ",";
                    joined += opt.resident_idle_status[i];
                }
                env_strs.push_back("ALVIDAA_RESIDENT_IDLE=" + joined);
            }
            return env_strs;
        };

        alvidaa::fmtv_pipe::FmtvPipeHost pipe_host;
        ProcIdentity ui_id;
        if (setup_stopped()) break;

        if (use_embedded_pipe) {
            std::string perr;
            std::vector<std::string> env_strs = build_common_env();
            if (!pipe_host.start(active_manifest.exec_abs, active_manifest.args, env_strs, perr)) {
                is_failure = true;
                failure_reason = "fmtv-pipe-spawn-failed: " + perr;
            } else {
                ui_pid = pipe_host.pid();
                ui_id = read_proc_identity(opt.guard.proc_root, ui_pid);
                if (!ui_id.valid) {
                    is_failure = true;
                    failure_reason = "fmtv-pipe child exited immediately after fork";
                }
            }
        } else {
        // Open FD 7 (42_config.json), FD 9 (assets), FD 10 (state) + pipes 1,2,3,4,6,8.
        int p1[2] = {-1, -1}, p2[2] = {-1, -1}, p3[2] = {-1, -1};
        int p4[2] = {-1, -1}, p6[2] = {-1, -1}, p8[2] = {-1, -1};
        int profile_fd = open(opt.app_paths.config_path("42").c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        if (profile_fd < 0 && opt.app_paths.skip_firmware_pins) {
            profile_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        }
        if (profile_fd < 0) {
            is_failure = true;
            failure_reason = "cannot open 42_config.json";
            break;
        }
        if (!opt.app_paths.skip_firmware_pins) {
            std::string p_hash;
            if (opt.app_paths.plex_profile_sha256.empty() ||
                !sha256_fd(profile_fd, p_hash, 1024u * 1024u) ||
                p_hash != opt.app_paths.plex_profile_sha256 ||
                lseek(profile_fd, 0, SEEK_SET) != 0) {
                close(profile_fd);
                is_failure = true;
                failure_reason = "opened 42_config.json pin mismatch";
                break;
            }
        }
        int assets_fd = open(opt.assets_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        int state_fd = open(opt.state_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (assets_fd >= 0 && opt.guard.require_ui_uid311) {
            struct stat ast = {};
            if (fstat(assets_fd, &ast) != 0 || ast.st_uid != 0 || (ast.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
                close(profile_fd);
                close(assets_fd);
                if (state_fd >= 0) close(state_fd);
                is_failure = true;
                failure_reason = "assets dir must be owned by root (uid 0) and not group/world writable";
                break;
            }
        }
        bool pipes_ok = assets_fd >= 0 && state_fd >= 0 &&
                        make_pipe_cloexec(p1) && make_pipe_cloexec(p2) &&
                        make_pipe_cloexec(p3) && make_pipe_cloexec(p4) &&
                        make_pipe_cloexec(p6) && make_pipe_cloexec(p8);
        if (!pipes_ok) {
            close(profile_fd);
            if (assets_fd >= 0) close(assets_fd);
            if (state_fd >= 0) close(state_fd);
            int all[] = {p1[0], p1[1], p2[0], p2[1], p3[0], p3[1], p4[0], p4[1], p6[0], p6[1], p8[0], p8[1]};
            for (size_t i = 0; i < 12; ++i) if (all[i] >= 0) close(all[i]);
            is_failure = true;
            failure_reason = "failed to prepare UI descriptors";
            break;
        }

        std::string spawn_exec;
        std::vector<std::string> spawn_argv;
        if (is_builtin_ui) {
            spawn_exec = opt.ui_binary;
            spawn_argv.push_back(opt.ui_binary);
            spawn_argv.push_back("--replacement-fmtv-session");
        } else if (active_manifest.renderer == kRendererFmtvPipe) {
            spawn_exec = opt.pipe_presenter;
            spawn_argv.push_back(opt.pipe_presenter);
            spawn_argv.push_back("--assets");
            spawn_argv.push_back(opt.assets_dir);
            spawn_argv.push_back("--exec");
            spawn_argv.push_back(active_manifest.exec_abs);
            spawn_argv.push_back("--launcher-id");
            spawn_argv.push_back(active_manifest.id);
            if (!tvd_server.socket_path().empty()) {
                spawn_argv.push_back("--tvd-socket");
                spawn_argv.push_back(tvd_server.socket_path());
            }
            if (!active_manifest.args.empty()) {
                spawn_argv.push_back("--");
                for (size_t i = 0; i < active_manifest.args.size(); ++i) {
                    spawn_argv.push_back(active_manifest.args[i]);
                }
            }
        } else {
            spawn_exec = active_manifest.exec_abs;
            spawn_argv.push_back(active_manifest.exec_abs);
            for (size_t i = 0; i < active_manifest.args.size(); ++i) {
                spawn_argv.push_back(active_manifest.args[i]);
            }
        }

        ui_pid = fork();
        if (ui_pid < 0) {
            close(profile_fd);
            close(assets_fd);
            close(state_fd);
            int all[] = {p1[0], p1[1], p2[0], p2[1], p3[0], p3[1], p4[0], p4[1], p6[0], p6[1], p8[0], p8[1]};
            for (size_t i = 0; i < 12; ++i) if (all[i] >= 0) close(all[i]);
            is_failure = true;
            failure_reason = "fork UI failed";
            break;
        }
        if (ui_pid == 0) {
            // Child: wire exact FDs 0..10 (clearing CLOEXEC on inherited descriptors).
            int devnull = open("/dev/null", O_RDWR);
            if (devnull < 0) _exit(125);

            // Duplicate all target descriptors above 15 first so dup2(src, dst) never clobbers.
            int src_fds[11] = {devnull, p1[1], p2[1], p3[1], p4[0], devnull, p6[0], profile_fd, p8[1], assets_fd, state_fd};
            int tmp_fds[11];
            for (int i = 0; i < 11; ++i) {
                tmp_fds[i] = fcntl(src_fds[i], F_DUPFD, 20);
                if (tmp_fds[i] < 0) _exit(125);
            }
            for (int i = 0; i < 11; ++i) {
                if (dup2(tmp_fds[i], i) != i) _exit(125);
                int fl = fcntl(i, F_GETFD);
                if (fl >= 0) fcntl(i, F_SETFD, fl & ~FD_CLOEXEC);
            }
            long max_fd = sysconf(_SC_OPEN_MAX);
            if (max_fd <= 0 || max_fd > 4096) max_fd = 1024;
            for (int fd = 11; fd < static_cast<int>(max_fd); ++fd) close(fd);

            std::vector<std::string> env_strs = build_common_env();
            if (opt.stock_browser_handoff && !opt.guard.restore_reboot) {
                env_strs.push_back("ALVIDAA_STOCK_BROWSER=1");
            }
            std::vector<char*> envp;
            for (size_t i = 0; i < env_strs.size(); ++i) envp.push_back(const_cast<char*>(env_strs[i].c_str()));
            envp.push_back(nullptr);

            std::vector<char*> argv_ptrs;
            for (size_t i = 0; i < spawn_argv.size(); ++i) argv_ptrs.push_back(const_cast<char*>(spawn_argv[i].c_str()));
            argv_ptrs.push_back(nullptr);

            execve(spawn_exec.c_str(), argv_ptrs.data(), envp.data());
            _exit(127);
        }

        // Parent closes child ends and keeps parent ends non-blocking.
        close(profile_fd);
        close(assets_fd);
        close(state_fd);
        close(p1[1]); close(p2[1]); close(p3[1]);
        close(p4[0]); close(p6[0]); close(p8[1]);
        fd1_r = p1[0]; fd2_r = p2[0]; fd3_r = p3[0];
        fd4_w = p4[1]; fd6_w = p6[1]; fd8_r = p8[0];
        set_nonblock(fd1_r); set_nonblock(fd2_r); set_nonblock(fd3_r);
        set_nonblock(fd4_w); set_nonblock(fd6_w); set_nonblock(fd8_r);

        ui_id = read_proc_identity(opt.guard.proc_root, ui_pid);
        if (!ui_id.valid) {
            is_failure = true;
            failure_reason = "ui child exited immediately after fork";
        } else if (is_builtin_ui) {
            // Exec may still be in progress; bind expected exe to ui_binary as the
            // kernel will report it (resolved in main()).
            ui_id.exe = opt.guard.resolved_path(opt.ui_binary);
        } else {
            ui_id.exe = spawn_exec;
        }
        }

        if (!is_failure) {
            plan.ui_child = ui_id;
            std::ostringstream arm;
            arm << "ARM " << static_cast<long>(ui_id.pid) << " " << ui_id.start << " " << ui_id.exe << "\n";
            write_all_best_effort(wd_pipe[1], arm.str());
        }

        bool ready = false;
        bool registered = false;
        bool first_frame = false;
        bool native_drawing = false;
        GamepadNavigation gamepads;
        bool child_exited = is_failure;
        bool swap_requested = false;
        std::string swap_target_id;
        uint64_t spawn_ms = monotonic_ms();
        uint64_t next_heartbeat_ms = 0;
        uint64_t next_catalog_ms = spawn_ms + opt.guard.catalog_refresh_ms;

        TvdHelperHost tvd_helper;
        NativeBroker::Callbacks bcb;
        bcb.send = [&](const std::string& line) {
            if (is_builtin_ui) {
                if (fd6_w >= 0) write_all_best_effort(fd6_w, line);
            } else if (tvd_helper.is_running()) {
                tvd_helper.send_broker_line(line);
            }
        };
        // Logged once per change: a refused launch otherwise says only "qualified:false".
        std::string qualify_refusal;
        auto qualify_reason = [&](const std::string& route, bool check_mem) -> std::string {
            if (!ready || !registered || !first_frame || child_exited) return "ui-not-ready";
            if (check_mem && opt.guard.check_memory_floor &&
                read_mem_available_kib(opt.guard.meminfo_path) < opt.guard.runtime_mem_kib) {
                return "memory-floor";
            }
            if (!scan_processes_by_exes(opt.guard.proc_root, opt.guard.effective_stock_ui_exes()).empty()) {
                return "stock-ui-present";
            }
            ProcIdentity cur = read_proc_identity(opt.guard.proc_root, ui_pid);
            if (!same_identity(cur, ui_id)) return "ui-identity";
            if (route == "AirPlayBridge") return "";
            return ((route == "42") ? browser_apps.check_plex_profile() : browser_apps.check_browser_firmware())
                       ? "" : "firmware-pins";
        };
        auto check_qualify = [&](const std::string& route, bool check_mem) -> bool {
            const std::string reason = qualify_reason(route, check_mem);
            if (reason != qualify_refusal) {
                qualify_refusal = reason;
                if (!reason.empty()) emit_stage("qualify-refused", reason);
            }
            return reason.empty();
        };
        bcb.qualify = [&](const std::string& route) -> bool {
            return check_qualify(route, true);
        };
        bcb.qualify_active = [&](const std::string& route) -> bool {
            return check_qualify(route, false);
        };
        bcb.now_ms = []() -> uint64_t { return wall_ms(); };
        bcb.log_json = [](const std::string& line) {
            picojson::value v;
            if (parse_json(line, v) && v.is<picojson::object>()) emit_json(v.get<picojson::object>());
        };
        NativeBroker broker(bcb, &browser_apps, true, opt.profile_id);
        if (!apm_bg_apps.empty()) broker.set_bg_apps(apm_bg_apps);

        NativeAppRunnerConfig ncfg;
        ncfg.apps_dir = opt.apps_dir;
        ncfg.runtime_dir = opt.guard.runtime_dir;
        ncfg.ui_uid = opt.guard.ui_uid;
        ncfg.ui_gid = static_cast<gid_t>(opt.guard.ui_uid);
        ncfg.trusted_uid = opt.guard.trusted_path_uid;
        ncfg.enforce_ownership = opt.catalog_paths.enforce_ownership;
        ncfg.ld_library_path = opt.ld_library_path.empty()
            ? std::string("/lib:/usr/local/lib:/basic/lib:/vendor/lib/directfb:/mslib:/vendor/lib")
            : opt.ld_library_path;
        ncfg.extra_env = opt.extra_env;
        NativeAppRunner::Callbacks ncb;
        ncb.send = bcb.send;
        ncb.qualify = [&]() -> bool {
            if (!ready || !registered || !first_frame || child_exited) return false;
            if (opt.guard.check_memory_floor &&
                read_mem_available_kib(opt.guard.meminfo_path) < opt.guard.runtime_mem_kib) {
                return false;
            }
            if (!scan_processes_by_exes(opt.guard.proc_root, opt.guard.effective_stock_ui_exes()).empty()) {
                return false;
            }
            ProcIdentity cur = read_proc_identity(opt.guard.proc_root, ui_pid);
            return same_identity(cur, ui_id);
        };
        ncb.now_ms = []() -> uint64_t { return monotonic_ms(); };
        ncb.log_json = bcb.log_json;
        NativeAppRunner native_runner(ncb, ncfg);

        // When a non-default executable launcher owns the screen, optionally
        // spawn the headless UID-311 runtime helper (--tvd-helper, or auto-reuse
        // --ui with --tvd-helper-mode) to execute real APM / Model-RPC actions
        // behind alvidaa-tvd.sock without touching DirectFB/GLES3.
        if (!is_builtin_ui && !is_failure) {
            std::string helper_bin;
            if (opt.tvd_helper.empty()) {
                helper_bin = opt.ui_binary;
            } else if (opt.tvd_helper != "none" && opt.tvd_helper != "off") {
                helper_bin = opt.tvd_helper;
            }
            if (!helper_bin.empty()) {
                TvdHelperCallbacks hcb;
                hcb.on_event = [&](const std::string& ev_name, const picojson::object& ev_params) {
                    if (ev_name == "input.changed") {
                        std::string iid;
                        if (json_string(ev_params, "inputId", iid) && !iid.empty()) {
                            active_input_id = iid;
                        }
                    }
                    tvd_server.broadcast_event(ev_name, ev_params);
                    if (use_embedded_pipe) pipe_host.send_event(ev_name, ev_params);
                };
                hcb.on_broker_event = [&](const picojson::object& obj) {
                    broker.handle(obj);
                };
                hcb.on_route_line = [&](const std::string& line) {
                    broker.app_event_line(line);
                };
                hcb.on_output = [&](const char* data, size_t len) {
                    keep_ui_output(data, len);
                };
                hcb.on_stock_settings_request = [&]() {
                    if (!stock_settings_handoff) {
                        stock_settings_handoff = true;
                        emit_stage("stock-settings-handoff");
                    }
                };
                hcb.on_log_json = [](const picojson::object& obj) {
                    emit_json(obj);
                };
                tvd_helper.set_callbacks(hcb);
                std::string herr;
                if (!tvd_helper.start(helper_bin,
                                      opt.app_paths.config_path("42"),
                                      opt.app_paths.skip_firmware_pins,
                                      opt.app_paths.plex_profile_sha256,
                                      build_common_env(),
                                      opt.guard,
                                      herr)) {
                    picojson::object hev;
                    hev["stage"] = picojson::value(std::string("tvd-helper"));
                    hev["available"] = picojson::value(false);
                    hev["reason"] = picojson::value(herr);
                    emit_json(hev);
                }
            }
        }

        // Wire alvidaa-tvd.sock JSON-RPC callbacks for this launcher pass.
        alvidaa::tvd::TvdCallbacks tvd_cb;
        tvd_cb.on_hello = [&](const picojson::object& params) -> picojson::object {
            if (!is_builtin_ui && !use_embedded_pipe) {
                ready = true;
                registered = true;
                bool ff = false;
                if (json_bool(params, "firstFrame", ff) && ff && !first_frame) {
                    first_frame = true;
                    frame_ms = monotonic_ms();
                    native_drawing = true;
                    emit_stage("first-frame");
                }
            }
            picojson::object res;
            res["protocolVersion"] = picojson::value(static_cast<double>(alvidaa::tvd::kProtocolVersion));
            res["minProtocol"] = picojson::value(1.0);
            res["server"] = picojson::value(std::string("alvidaa-tvd"));
            res["mode"] = picojson::value(std::string("supervisor"));
            res["activeLauncher"] = picojson::value(active_manifest.id);
            res["renderer"] = picojson::value(launcher_renderer_name(active_manifest.renderer));
            res["capabilities"] = picojson::value(alvidaa::tvd::default_capabilities());
            return res;
        };
        tvd_cb.on_frame_ready = [&](const picojson::object& params, std::string&) -> picojson::object {
            (void)params;
            if (!is_builtin_ui) {
                ready = true;
                registered = true;
                if (!first_frame) {
                    first_frame = true;
                    frame_ms = monotonic_ms();
                    native_drawing = true;
                    emit_stage("first-frame");
                }
            }
            picojson::object res;
            res["ok"] = picojson::value(true);
            return res;
        };
        tvd_cb.on_catalog_list = [&](std::string&) -> picojson::object {
            picojson::object cat = load_catalog_json();
            picojson::object res;
            res["apps"] = cat["apps"];
            res["revision"] = picojson::value(static_cast<double>(catalog_revision));
            return res;
        };
        tvd_cb.on_inputs_list = [&](std::string&) -> picojson::object {
            picojson::object cat = load_catalog_json();
            picojson::object res;
            res["inputs"] = cat["inputs"];
            res["activeInput"] = picojson::value(active_input_id);
            return res;
        };
        tvd_cb.on_settings_get = [&](const picojson::object& params, std::string&) -> picojson::object {
            picojson::object prefs = read_prefs_object(opt.state_dir, opt.guard.ui_uid,
                                                       opt.catalog_paths.enforce_ownership);
            std::string key;
            const bool has_key = json_string(params, "key", key) && !key.empty();
            const bool is_launcher_pref = has_key && key.compare(0, 8, "alvidaa_") == 0;
            if (!is_builtin_ui && !is_launcher_pref && tvd_helper.is_running() &&
                tvd_helper.wait_until_ready(opt.guard, 1500)) {
                picojson::object hres;
                std::string herr;
                if (tvd_helper.call("settings.get", params, hres, herr, opt.guard, 2000)) {
                    picojson::object merged = prefs;
                    picojson::object::const_iterator sit = hres.find("settings");
                    if (sit != hres.end() && sit->second.is<picojson::object>()) {
                        const picojson::object& hset = sit->second.get<picojson::object>();
                        for (picojson::object::const_iterator it = hset.begin(); it != hset.end(); ++it) {
                            merged[it->first] = it->second;
                        }
                    }
                    hres["settings"] = picojson::value(merged);
                    if (has_key) {
                        hres["key"] = picojson::value(key);
                        picojson::object::const_iterator vit = hres.find("value");
                        if ((vit == hres.end() || vit->second.is<picojson::null>()) &&
                            prefs.find(key) != prefs.end()) {
                            hres["value"] = prefs[key];
                        }
                    }
                    return hres;
                }
            }
            picojson::object res;
            if (has_key) {
                res["key"] = picojson::value(key);
                picojson::object::const_iterator it = prefs.find(key);
                res["value"] = (it != prefs.end()) ? it->second : picojson::value();
            }
            res["settings"] = picojson::value(prefs);
            return res;
        };
        tvd_cb.on_launchers_list = [&](std::string&) -> picojson::object {
            std::vector<LauncherManifest> list = scan_launchers_dir(
                opt.launchers_dir, opt.ui_binary, opt.guard.trusted_path_uid,
                opt.catalog_paths.enforce_ownership);
            picojson::array arr;
            for (size_t i = 0; i < list.size(); ++i) {
                arr.push_back(picojson::value(list[i].to_json(list[i].id == active_manifest.id)));
            }
            picojson::object res;
            res["active"] = picojson::value(active_manifest.id);
            res["launchers"] = picojson::value(arr);
            return res;
        };
        tvd_cb.on_app_launch = [&](const picojson::object& params, std::string& err) -> picojson::object {
            std::string app_id;
            if ((!json_string(params, "appId", app_id) && !json_string(params, "id", app_id)) ||
                app_id.empty() || app_id.size() > 64) {
                err = "missing or invalid appId";
                return picojson::object();
            }
            for (size_t i = 0; i < app_id.size(); ++i) {
                char c = app_id[i];
                bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '_' || c == '-';
                if (!ok) {
                    err = "invalid appId characters";
                    return picojson::object();
                }
            }
            picojson::object ev;
            ev["stage"] = picojson::value(std::string("tvd-app-launch"));
            ev["appId"] = picojson::value(app_id);
            ev["launcherId"] = picojson::value(active_manifest.id);
            emit_json(ev);

            picojson::object sp;
            sp["reason"] = picojson::value(std::string("app-launch"));
            sp["appId"] = picojson::value(app_id);
            tvd_server.broadcast_event("session.suspend", sp);
            if (use_embedded_pipe) pipe_host.send_event("session.suspend", sp);

            if (!is_builtin_ui && tvd_helper.is_running() &&
                tvd_helper.wait_until_ready(opt.guard, 1500)) {
                picojson::object hparams;
                hparams["appId"] = picojson::value(app_id);
                picojson::object hres;
                std::string herr;
                if (!tvd_helper.call("app.launch", hparams, hres, herr, opt.guard, 2500)) {
                    picojson::object sr;
                    sr["reason"] = picojson::value(std::string("app-launch-refused"));
                    sr["appId"] = picojson::value(app_id);
                    tvd_server.broadcast_event("session.resume", sr);
                    if (use_embedded_pipe) pipe_host.send_event("session.resume", sr);
                    err = herr;
                    return picojson::object();
                }
                hres["ok"] = picojson::value(true);
                hres["appId"] = picojson::value(app_id);
                if (hres.find("via") == hres.end()) hres["via"] = picojson::value(std::string("tvd-helper"));
                return hres;
            }

            picojson::object res;
            res["ok"] = picojson::value(true);
            res["appId"] = picojson::value(app_id);
            res["status"] = picojson::value(std::string("accepted"));
            return res;
        };
        tvd_cb.on_input_switch = [&](const picojson::object& params, std::string& err) -> picojson::object {
            std::string input_id;
            if ((!json_string(params, "inputId", input_id) && !json_string(params, "id", input_id)) ||
                input_id.empty() || !is_safe_launcher_text(input_id, 64)) {
                err = "missing or invalid inputId";
                return picojson::object();
            }
            if (!is_builtin_ui && tvd_helper.is_running() &&
                tvd_helper.wait_until_ready(opt.guard, 1500)) {
                picojson::object hparams;
                hparams["inputId"] = picojson::value(input_id);
                picojson::object hres;
                std::string herr;
                if (!tvd_helper.call("input.switch", hparams, hres, herr, opt.guard, 2500)) {
                    err = herr;
                    return picojson::object();
                }
                active_input_id = input_id;
                picojson::object ev;
                ev["stage"] = picojson::value(std::string("tvd-input-switch"));
                ev["inputId"] = picojson::value(input_id);
                ev["via"] = picojson::value(std::string("tvd-helper"));
                emit_json(ev);
                bool helper_emits = false;
                if (!json_bool(hres, "emitsEvents", helper_emits) || !helper_emits) {
                    picojson::object ic;
                    ic["inputId"] = picojson::value(input_id);
                    ic["connected"] = picojson::value(true);
                    tvd_server.broadcast_event("input.changed", ic);
                    if (use_embedded_pipe) pipe_host.send_event("input.changed", ic);
                }
                hres["ok"] = picojson::value(true);
                hres["inputId"] = picojson::value(input_id);
                if (hres.find("via") == hres.end()) hres["via"] = picojson::value(std::string("tvd-helper"));
                return hres;
            }

            active_input_id = input_id;
            picojson::object ev;
            ev["stage"] = picojson::value(std::string("tvd-input-switch"));
            ev["inputId"] = picojson::value(input_id);
            emit_json(ev);

            picojson::object ic;
            ic["inputId"] = picojson::value(input_id);
            ic["connected"] = picojson::value(true);
            tvd_server.broadcast_event("input.changed", ic);
            if (use_embedded_pipe) pipe_host.send_event("input.changed", ic);

            picojson::object res;
            res["ok"] = picojson::value(true);
            res["inputId"] = picojson::value(input_id);
            return res;
        };
        tvd_cb.on_settings_set = [&](const picojson::object& params, std::string& err) -> picojson::object {
            std::string key;
            picojson::object::const_iterator vit = params.find("value");
            if (!json_string(params, "key", key) || vit == params.end()) {
                err = "settings.set requires key and value";
                return picojson::object();
            }
            if (key == "active_launcher") {
                err = "use launcher.select to change active_launcher";
                return picojson::object();
            }
            const bool is_launcher_pref = key.compare(0, 8, "alvidaa_") == 0;
            if (!is_launcher_pref && !is_builtin_ui && tvd_helper.is_running() &&
                tvd_helper.wait_until_ready(opt.guard, 1500)) {
                picojson::object hres;
                std::string herr;
                if (!tvd_helper.call("settings.set", params, hres, herr, opt.guard, 2500)) {
                    err = herr;
                    return picojson::object();
                }
                hres["ok"] = picojson::value(true);
                hres["key"] = picojson::value(key);
                if (hres.find("via") == hres.end()) hres["via"] = picojson::value(std::string("tvd-helper"));
                return hres;
            }
            if (!write_pref_entry(opt.state_dir, key, vit->second, opt.guard.ui_uid,
                                  opt.catalog_paths.enforce_ownership)) {
                err = "failed to persist setting";
                return picojson::object();
            }
            picojson::object res;
            res["ok"] = picojson::value(true);
            res["key"] = picojson::value(key);
            res["settings"] = picojson::value(read_prefs_object(opt.state_dir, opt.guard.ui_uid,
                                                                opt.catalog_paths.enforce_ownership));
            return res;
        };
        tvd_cb.on_settings_open_stock = [&](std::string&) -> picojson::object {
            picojson::object sp;
            sp["reason"] = picojson::value(std::string("stock-settings"));
            tvd_server.broadcast_event("session.suspend", sp);
            if (use_embedded_pipe) pipe_host.send_event("session.suspend", sp);

            picojson::object res;
            res["ok"] = picojson::value(true);
            res["status"] = picojson::value(std::string("handoff-requested"));
            if (!is_builtin_ui && tvd_helper.is_running() &&
                tvd_helper.wait_until_ready(opt.guard, 1500)) {
                picojson::object hres;
                std::string herr;
                if (tvd_helper.call("settings.open_stock", picojson::object(), hres, herr, opt.guard, 2000)) {
                    res = hres;
                    res["ok"] = picojson::value(true);
                    if (res.find("via") == res.end()) res["via"] = picojson::value(std::string("tvd-helper"));
                }
            }
            if (!stock_settings_handoff) {
                stock_settings_handoff = true;
                emit_stage("stock-settings-handoff");
            }
            return res;
        };
        tvd_cb.on_launcher_select = [&](const picojson::object& params, std::string& err) -> picojson::object {
            std::string target_id;
            if ((!json_string(params, "id", target_id) && !json_string(params, "launcherId", target_id)) ||
                !is_valid_launcher_id(target_id)) {
                err = "invalid launcher id";
                return picojson::object();
            }
            if (target_id != kDefaultLauncherId) {
                LauncherManifest check;
                std::string lerr;
                if (!load_launcher_manifest(opt.launchers_dir, target_id,
                                            opt.guard.trusted_path_uid,
                                            opt.catalog_paths.enforce_ownership,
                                            check, lerr, true)) {
                    err = "launcher rejected: " + lerr;
                    return picojson::object();
                }
            }
            if (!write_active_launcher(opt.state_dir, target_id, opt.guard.ui_uid,
                                       opt.catalog_paths.enforce_ownership)) {
                err = "failed to persist active_launcher";
                return picojson::object();
            }
            bool pending_swap = (target_id != active_manifest.id);
            if (pending_swap) {
                swap_requested = true;
                swap_target_id = target_id;
                picojson::object ev;
                ev["stage"] = picojson::value(std::string("launcher-swap-requested"));
                ev["from"] = picojson::value(active_manifest.id);
                ev["to"] = picojson::value(target_id);
                emit_json(ev);

                picojson::object sp;
                sp["reason"] = picojson::value(std::string("launcher-swap"));
                sp["targetLauncher"] = picojson::value(target_id);
                tvd_server.broadcast_event("session.suspend", sp);
                if (use_embedded_pipe) pipe_host.send_event("session.suspend", sp);
            }
            picojson::object res;
            res["ok"] = picojson::value(true);
            res["active"] = picojson::value(target_id);
            res["swapPending"] = picojson::value(pending_swap);
            return res;
        };
        tvd_server.set_callbacks(tvd_cb);

        if (use_embedded_pipe && !is_failure) {
            alvidaa::fmtv_pipe::PipeCallbacks pcb;
            pcb.on_frame = [&](const std::vector<unsigned char>& fmtv2, uint32_t rev, uint32_t count) {
                ready = true;
                registered = true;
                if (!first_frame) {
                    first_frame = true;
                    frame_ms = monotonic_ms();
                    native_drawing = true;
                    emit_stage("first-frame");
                }
                picojson::object fev;
                fev["stage"] = picojson::value(std::string("fmtv-pipe-frame"));
                fev["launcherId"] = picojson::value(active_manifest.id);
                fev["revision"] = picojson::value(static_cast<double>(rev));
                fev["commands"] = picojson::value(static_cast<double>(count));
                fev["bytes"] = picojson::value(static_cast<double>(fmtv2.size()));
                emit_json(fev);
            };
            pcb.on_action = [&](const std::string& method, const picojson::object& params) {
                picojson::object req;
                req["id"] = picojson::value(1.0);
                req["method"] = picojson::value(method);
                req["params"] = picojson::value(params);
                alvidaa::tvd::dispatch_rpc_object(req, tvd_cb);
            };
            pcb.on_error = [&](const std::string& reason) {
                is_failure = true;
                failure_reason = "fmtv-pipe-error: " + reason;
            };
            pipe_host.set_callbacks(pcb);

            picojson::object cat_obj = load_catalog_json();
            picojson::array inputs_arr = cat_obj["inputs"].get<picojson::array>();
            std::vector<LauncherManifest> llist = scan_launchers_dir(
                opt.launchers_dir, opt.ui_binary, opt.guard.trusted_path_uid,
                opt.catalog_paths.enforce_ownership);
            picojson::array launchers_arr;
            for (size_t i = 0; i < llist.size(); ++i) {
                launchers_arr.push_back(picojson::value(llist[i].to_json(llist[i].id == active_manifest.id)));
            }
            picojson::object prefs_obj = read_prefs_object(opt.state_dir, opt.guard.ui_uid,
                                                           opt.catalog_paths.enforce_ownership);
            if (!pipe_host.send_init(active_manifest.id, cat_obj, inputs_arr, launchers_arr, prefs_obj)) {
                is_failure = true;
                failure_reason = "fmtv-pipe-init-write-failed";
                child_exited = true;
            }
        }

        std::string pending3, pending8;
        char drain_buf[4096];
        // Last few UI reports, written to the log only when the UI fails: stage names and
        // small scalar fields, never model payloads. Says why a render loop returned.
        std::vector<std::string> ui_trail;
        size_t ui_lifecycle_logs = 0;
        static const size_t kMaxUiLifecycleLogs = 64;
        auto note_ui = [&](const picojson::object& obj) {
            std::string stage;
            if (!json_string(obj, "stage", stage) || stage.size() > 48 || stage.compare(0, 13, "native-model-") == 0) return;
            std::string entry = stage;
            for (const char* key : {"action", "detail", "reason", "phase"}) {
                std::string text;
                if (json_string(obj, key, text) && text.size() <= 48) entry += std::string(" ") + key + "=" + text;
            }
            for (const char* key : {"result", "generation"}) {
                picojson::object::const_iterator it = obj.find(key);
                if (it != obj.end() && it->second.is<double>()) {
                    entry += std::string(" ") + key + "=" + std::to_string(static_cast<long long>(it->second.get<double>()));
                }
            }
            if (ui_trail.size() >= 32) ui_trail.erase(ui_trail.begin());
            ui_trail.push_back(entry);
        };

        uint64_t next_competing_check_ms = 0;
        while (!child_exited) {
            if (g_stop_signal != 0) {
                emit_stage("stop-signal", std::to_string(static_cast<int>(g_stop_signal)));
                stop_cause = "stop-signal";
                break;
            }
            if (!opt.guard.stop_file.empty() && file_exists(opt.guard.stop_file)) {
                emit_stage("stop-file-detected");
                stop_cause = "stop-file";
                break;
            }

            if (opt.trial_expired()) {
                emit_stage("trial-expired");
                stop_cause = "trial-expired";
                break;
            }
            // Reap UI if it exited.
            int status = 0;
            pid_t w = waitpid(ui_pid, &status, WNOHANG);
            if (w == ui_pid) {
                child_exited = true;
                ui_pid = -1;
                if (fd3_r >= 0) {
                    while (true) {
                        ssize_t n = read(fd3_r, drain_buf, sizeof(drain_buf));
                        if (n <= 0) break;
                        pending3.append(drain_buf, static_cast<size_t>(n));
                        if (pending3.size() > 65536) break;
                    }
                    size_t nl = 0;
                    while ((nl = pending3.find('\n')) != std::string::npos) {
                        std::string line = pending3.substr(0, nl);
                        pending3.erase(0, nl + 1);
                        picojson::value ev;
                        std::string stg;
                        if (line.size() <= 16384 && parse_json(line, ev) && ev.is<picojson::object>()) {
                            note_ui(ev.get<picojson::object>());
                        }
                        if (line.size() <= 16384 && parse_json(line, ev) && ev.is<picojson::object>() &&
                            json_string(ev.get<picojson::object>(), "stage", stg) &&
                            (stg == "stock-settings-request" || (stg == "stock-browser-request" && opt.stock_browser_handoff && !opt.guard.restore_reboot)) && ready && native_drawing) {
                            stock_settings_handoff = true;
                            stock_browser_requested = stg == "stock-browser-request";
                            emit_stage(stock_browser_requested?"stock-browser-handoff":"stock-settings-handoff");
                            break;
                        }
                        if (line.size() <= 16384 && parse_json(line, ev) && ev.is<picojson::object>() &&
                            json_string(ev.get<picojson::object>(), "stage", stg) &&
                            stg == "launcher-swap-request" && ready && native_drawing) {
                            std::string target_id;
                            if (json_string(ev.get<picojson::object>(), "id", target_id) &&
                                is_valid_launcher_id(target_id)) {
                                bool valid_target = true;
                                std::string lerr;
                                if (target_id != kDefaultLauncherId) {
                                    LauncherManifest check;
                                    valid_target = load_launcher_manifest(
                                        opt.launchers_dir, target_id, opt.guard.trusted_path_uid,
                                        opt.catalog_paths.enforce_ownership, check, lerr, true);
                                }
                                if (valid_target) {
                                    write_active_launcher(opt.state_dir, target_id, opt.guard.ui_uid,
                                                          opt.catalog_paths.enforce_ownership);
                                    swap_requested = true;
                                    swap_target_id = target_id;
                                    picojson::object sev;
                                    sev["stage"] = picojson::value(std::string("launcher-swap-requested"));
                                    sev["from"] = picojson::value(active_manifest.id);
                                    sev["to"] = picojson::value(target_id);
                                    emit_json(sev);
                                } else {
                                    write_launcher_fallback_record(opt.guard, boot_id, target_id, lerr);
                                    write_active_launcher(opt.state_dir, kDefaultLauncherId,
                                                          opt.guard.ui_uid, opt.catalog_paths.enforce_ownership);
                                    picojson::object fbo;
                                    fbo["stage"] = picojson::value(std::string("launcher-fallback"));
                                    fbo["failedLauncher"] = picojson::value(target_id);
                                    fbo["reason"] = picojson::value(lerr);
                                    fbo["fallbackTo"] = picojson::value(std::string(kDefaultLauncherId));
                                    emit_json(fbo);
                                    swap_requested = true;
                                    swap_target_id = kDefaultLauncherId;
                                }
                                break;
                            }
                        }
                    }
                }
                if (!stock_settings_handoff && !swap_requested) {
                    is_failure = true;
                    if (WIFSIGNALED(status)) {
                        failure_reason = "ui-killed-by-signal-" + std::to_string(WTERMSIG(status));
                    } else {
                        failure_reason = "ui-exited-code-" + std::to_string(WEXITSTATUS(status));
                    }
                }
                break;
            }

            uint64_t now = monotonic_ms();
            if (!first_frame && (now - spawn_ms >= opt.guard.first_frame_timeout_ms)) {
                is_failure = true;
                failure_reason = "first-frame-timeout";
                break;
            }
            if (broker.failed()) {
                is_failure = true;
                failure_reason = "broker-failed";
                break;
            }
            if (now >= next_competing_check_ms) {
                next_competing_check_ms = now + 1000;
                if (!scan_processes_by_exes(opt.guard.proc_root, opt.guard.effective_stock_ui_exes()).empty()) {
                    is_failure = true;
                    failure_reason = "competing-stock-gui";
                    break;
                }
            }

            if (is_builtin_ui && ready && now >= next_heartbeat_ms) {
                if (!write_all_best_effort(fd4_w, "H")) {
                    is_failure = true;
                    failure_reason = "heartbeat-pipe-closed";
                    break;
                }
                next_heartbeat_ms = now + opt.guard.heartbeat_ms;
            }

            broker.tick(wall_ms());
            native_runner.tick(now);
            tvd_helper.tick(now, opt.guard);

            if (first_frame && native_drawing && !broker.is_native() && !native_runner.is_active() &&
                now >= next_catalog_ms) {
                if (catalog.refresh()) {
                    ++catalog_revision;
                    publish_launchers_snapshot();
                    picojson::object cat_obj = load_catalog_json();
                    picojson::object cu;
                    cu["appsCount"] = picojson::value(static_cast<double>(cat_obj["apps"].get<picojson::array>().size()));
                    cu["inputsCount"] = picojson::value(static_cast<double>(cat_obj["inputs"].get<picojson::array>().size()));
                    cu["revision"] = picojson::value(static_cast<double>(catalog_revision));
                    tvd_server.broadcast_event("catalog.updated", cu);
                    if (use_embedded_pipe) pipe_host.send_event("catalog.updated", cu);
                }
                next_catalog_ms = now + opt.guard.catalog_refresh_ms;
            }

            gamepads.tick(now, !opt.trial_deadline_ms && ready && first_frame && native_drawing &&
                          !broker.is_native() && !native_runner.is_active(),
                [&](const char* key) {
                    if (write_all_best_effort(fd6_w, std::string("gamepad-key ") + key + "\n"))
                        emit_stage("gamepad-key", key);
                },
                [&](const std::string& path) { emit_stage("gamepad-connected", path); });

            std::vector<struct pollfd> pfds;
            int idx1 = -1, idx2 = -1, idx3 = -1, idx8 = -1;
            int idx_pipe_out = -1, idx_pipe_err = -1;
            if (fd1_r >= 0) { idx1 = static_cast<int>(pfds.size()); pfds.push_back({fd1_r, POLLIN, 0}); }
            if (fd2_r >= 0) { idx2 = static_cast<int>(pfds.size()); pfds.push_back({fd2_r, POLLIN, 0}); }
            if (fd3_r >= 0) { idx3 = static_cast<int>(pfds.size()); pfds.push_back({fd3_r, POLLIN, 0}); }
            if (fd8_r >= 0) { idx8 = static_cast<int>(pfds.size()); pfds.push_back({fd8_r, POLLIN, 0}); }
            if (use_embedded_pipe && pipe_host.stdout_fd() >= 0) {
                idx_pipe_out = static_cast<int>(pfds.size());
                pfds.push_back({pipe_host.stdout_fd(), POLLIN, 0});
            }
            if (use_embedded_pipe && pipe_host.stderr_fd() >= 0) {
                idx_pipe_err = static_cast<int>(pfds.size());
                pfds.push_back({pipe_host.stderr_fd(), POLLIN, 0});
            }
            size_t tvd_start = pfds.size();
            std::vector<int> tvd_fds;
            tvd_server.collect_fds(tvd_fds);
            for (size_t i = 0; i < tvd_fds.size(); ++i) {
                pfds.push_back({tvd_fds[i], POLLIN, 0});
            }
            size_t tvd_end = pfds.size();
            size_t helper_start = pfds.size();
            std::vector<int> helper_fds;
            tvd_helper.collect_fds(helper_fds);
            for (size_t i = 0; i < helper_fds.size(); ++i) {
                pfds.push_back({helper_fds[i], POLLIN, 0});
            }

            int pr = pfds.empty() ? 0 : poll(&pfds[0], static_cast<nfds_t>(pfds.size()), 100);
            if (pr <= 0) continue;

            for (size_t i = tvd_start; i < tvd_end; ++i) {
                if (pfds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                    tvd_server.handle_readable(pfds[i].fd);
                    tvd_helper.flush_queued_events();
                }
            }
            for (size_t i = helper_start; i < pfds.size(); ++i) {
                if (pfds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                    tvd_helper.handle_readable(pfds[i].fd, opt.guard);
                }
            }
            if (idx_pipe_out >= 0 && (pfds[static_cast<size_t>(idx_pipe_out)].revents & (POLLIN | POLLHUP))) {
                if (!pipe_host.handle_stdout_readable() && !swap_requested && !stock_settings_handoff) {
                    if (!is_failure) {
                        is_failure = true;
                        failure_reason = "fmtv-pipe-closed";
                    }
                    break;
                }
                tvd_helper.flush_queued_events();
            }
            if (idx_pipe_err >= 0 && (pfds[static_cast<size_t>(idx_pipe_err)].revents & (POLLIN | POLLHUP))) {
                pipe_host.drain_stderr(&ui_output_tail);
            }
            if (is_failure || stock_settings_handoff || swap_requested) break;

            if (idx1 >= 0 && (pfds[idx1].revents & (POLLIN | POLLHUP))) {
                ssize_t n = read(fd1_r, drain_buf, sizeof(drain_buf));
                if (n == 0) { close(fd1_r); fd1_r = -1; }
                if (n > 0) keep_ui_output(drain_buf, static_cast<size_t>(n));
            }
            if (idx2 >= 0 && (pfds[idx2].revents & (POLLIN | POLLHUP))) {
                ssize_t n = read(fd2_r, drain_buf, sizeof(drain_buf));
                if (n == 0) { close(fd2_r); fd2_r = -1; }
                if (n > 0) keep_ui_output(drain_buf, static_cast<size_t>(n));
            }
            if (idx3 >= 0 && (pfds[idx3].revents & (POLLIN | POLLHUP))) {
                ssize_t n = read(fd3_r, drain_buf, sizeof(drain_buf));
                if (n > 0) {
                    pending3.append(drain_buf, static_cast<size_t>(n));
                    size_t nl = 0;
                    while ((nl = pending3.find('\n')) != std::string::npos) {
                        std::string line = pending3.substr(0, nl);
                        pending3.erase(0, nl + 1);
                        if (line.size() > 16384) {
                            broker.fail();
                            break;
                        }
                        picojson::value ev;
                        if (!parse_json(line, ev) || !ev.is<picojson::object>()) {
                            broker.fail();
                            break;
                        }
                        const picojson::object& obj = ev.get<picojson::object>();
                        std::string stage;
                        json_string(obj, "stage", stage);
                        note_ui(obj);
                        if (stage == "replacement-ready") {
                            ProcIdentity cur = read_proc_identity(opt.guard.proc_root, ui_pid);
                            bool uid_ok = !opt.guard.require_ui_uid311 || cur.all_uids_equal(opt.guard.ui_uid);
                            if (ready || !same_identity(cur, ui_id) || !uid_ok ||
                                !scan_processes_by_exes(opt.guard.proc_root, opt.guard.effective_stock_ui_exes()).empty()) {
                                is_failure = true;
                                failure_reason = "invalid-ui-identity-on-ready";
                                break;
                            }
                            ready = true;
                            if (!write_all_best_effort(fd4_w, "OWN_LAUNCHER\n")) {
                                is_failure = true;
                                failure_reason = "grant-write-failed";
                                break;
                            }
                            next_heartbeat_ms = monotonic_ms() + opt.guard.heartbeat_ms;
                            emit_stage("ownership-granted");
                        } else if (stage == "registration-returned") {
                            int res_code = -1;
                            registered = json_int(obj, "result", res_code) && res_code == 0;
                        } else if (stage == "first-frame") {
                            first_frame = true;
                            frame_ms = monotonic_ms();
                            native_drawing = ready && registered;
                            emit_stage("first-frame");
                        } else if (stage == "redraw") {
                            native_drawing = ready && registered;
                        } else if (stage == "graphics-released" || stage == "shutdown-starting") {
                            native_drawing = false;
                        } else if (stage == "stock-settings-request" || (stage == "stock-browser-request" && opt.stock_browser_handoff && !opt.guard.restore_reboot)) {
                            if (ready && native_drawing) {
                                stock_settings_handoff = true;
                                stock_browser_requested = stage == "stock-browser-request";
                                emit_stage(stock_browser_requested?"stock-browser-handoff":"stock-settings-handoff");
                                break;
                            }
                        } else if (stage == "launcher-swap-request") {
                            std::string target_id;
                            if (ready && native_drawing && json_string(obj, "id", target_id) &&
                                is_valid_launcher_id(target_id)) {
                                bool valid_target = true;
                                std::string lerr;
                                if (target_id != kDefaultLauncherId) {
                                    LauncherManifest check;
                                    valid_target = load_launcher_manifest(
                                        opt.launchers_dir, target_id, opt.guard.trusted_path_uid,
                                        opt.catalog_paths.enforce_ownership, check, lerr, true);
                                }
                                if (valid_target) {
                                    write_active_launcher(opt.state_dir, target_id, opt.guard.ui_uid,
                                                          opt.catalog_paths.enforce_ownership);
                                    swap_requested = true;
                                    swap_target_id = target_id;
                                    picojson::object sev;
                                    sev["stage"] = picojson::value(std::string("launcher-swap-requested"));
                                    sev["from"] = picojson::value(active_manifest.id);
                                    sev["to"] = picojson::value(target_id);
                                    emit_json(sev);
                                    picojson::object sp;
                                    sp["reason"] = picojson::value(std::string("launcher-swap"));
                                    sp["targetLauncher"] = picojson::value(target_id);
                                    tvd_server.broadcast_event("session.suspend", sp);
                                } else {
                                    write_launcher_fallback_record(opt.guard, boot_id, target_id, lerr);
                                    write_active_launcher(opt.state_dir, kDefaultLauncherId,
                                                          opt.guard.ui_uid, opt.catalog_paths.enforce_ownership);
                                    picojson::object fbo;
                                    fbo["stage"] = picojson::value(std::string("launcher-fallback"));
                                    fbo["failedLauncher"] = picojson::value(target_id);
                                    fbo["reason"] = picojson::value(lerr);
                                    fbo["fallbackTo"] = picojson::value(std::string(kDefaultLauncherId));
                                    emit_json(fbo);
                                    swap_requested = true;
                                    swap_target_id = kDefaultLauncherId;
                                }
                                break;
                            }
                        } else if (stage == "native-app-remove") {
                            std::string app_id;
                            if (ready && native_drawing && json_string(obj, "id", app_id) &&
                                is_valid_native_app_id(app_id)) {
                                std::string rm_err;
                                bool ok = false;
                                if (opt.apps_dir.empty()) {
                                    rm_err = "apps-dir-unset";
                                } else if (native_runner.is_active() || broker.is_native()) {
                                    rm_err = "app-active";
                                } else {
                                    ok = remove_native_app_dir(opt.apps_dir, app_id,
                                                               opt.guard.trusted_path_uid,
                                                               opt.catalog_paths.enforce_ownership,
                                                               rm_err);
                                }
                                picojson::object ev_out;
                                ev_out["stage"] = picojson::value(std::string("native-app-removed"));
                                ev_out["id"] = picojson::value(app_id);
                                ev_out["ok"] = picojson::value(ok);
                                if (!rm_err.empty()) ev_out["reason"] = picojson::value(rm_err);
                                emit_json(ev_out);
                                if (ok) {
                                    catalog.remove_native_log();
                                    catalog.refresh();
                                    next_catalog_ms = monotonic_ms() + opt.guard.catalog_refresh_ms;
                                }
                                if (fd6_w >= 0) {
                                    write_all_best_effort(
                                        fd6_w, "native-app-removed " + app_id + (ok ? " ok\n" : " failed\n"));
                                }
                            }
                        } else if (stage == "native-app-log") {
                            std::string app_id;
                            if (ready && native_drawing && json_string(obj, "id", app_id) &&
                                is_valid_native_app_id(app_id)) {
                                std::vector<std::string> log_lines;
                                bool log_exists = false;
                                std::string log_err;
                                std::string status = "failed";
                                if (read_native_app_log_tail(opt.guard.runtime_dir, app_id, log_lines,
                                                             log_exists, log_err)) {
                                    const std::string body =
                                        serialize_native_app_log_json(app_id, log_lines, log_exists);
                                    if (catalog.publish_native_log(body)) {
                                        status = log_exists ? "ok" : "empty";
                                    } else {
                                        log_err = "publish-failed";
                                    }
                                }
                                picojson::object ev_out;
                                ev_out["stage"] = picojson::value(std::string("native-app-log"));
                                ev_out["id"] = picojson::value(app_id);
                                ev_out["status"] = picojson::value(status);
                                ev_out["lines"] = picojson::value(static_cast<double>(log_lines.size()));
                                if (!log_err.empty()) ev_out["reason"] = picojson::value(log_err);
                                emit_json(ev_out);
                                if (fd6_w >= 0) {
                                    write_all_best_effort(fd6_w, "native-app-log " + app_id + " " + status + "\n");
                                }
                            }
                        } else if (stage == "session") {
                            std::string act, det;
                            if (json_string(obj, "action", act) && act == "phase" &&
                                json_string(obj, "detail", det) && det != "drawing") {
                                native_drawing = false;
                            }
                        } else if ((stage == "focus-gained" || stage == "focus-lost" ||
                                    stage == "ui-ready-notified" ||
                                    stage == "browser-ime-request" || stage == "browser-back-observed" ||
                                    stage == "browser-ime-grabs" || stage == "browser-ime-input" ||
                                    stage == "browser-ime-focus-lost" || stage == "browser-ime-send-failed" ||
                                    stage == "browser-ime-close" || stage == "browser-ime-cancel" ||
                                    stage.compare(0, 4, "str-") == 0 ||
                                    stage.compare(0, 8, "airplay-") == 0) &&
                                   stage.size() <= 48 && ui_lifecycle_logs < kMaxUiLifecycleLogs) {
                            ++ui_lifecycle_logs;
                            picojson::object ev_out;
                            ev_out["stage"] = picojson::value(stage);
                            int res_code = 0;
                            if (json_int(obj, "result", res_code)) {
                                ev_out["result"] = picojson::value(static_cast<double>(res_code));
                            }
                            emit_json(ev_out);
                        }
                        native_runner.handle(obj);
                        broker.handle(obj);
                    }
                    if (is_failure || stock_settings_handoff || swap_requested) break;
                } else if (n == 0) {
                    close(fd3_r);
                    fd3_r = -1;
                }
            }
            if (idx8 >= 0 && (pfds[idx8].revents & (POLLIN | POLLHUP))) {
                ssize_t n = read(fd8_r, drain_buf, sizeof(drain_buf));
                if (n > 0) {
                    pending8.append(drain_buf, static_cast<size_t>(n));
                    size_t nl = 0;
                    while ((nl = pending8.find('\n')) != std::string::npos) {
                        std::string line = pending8.substr(0, nl);
                        pending8.erase(0, nl + 1);
                        if (line.size() > 4096) {
                            broker.fail();
                            break;
                        }
                        if (native_runner.is_active()) {
                            native_runner.on_route_line(line);
                        } else {
                            broker.app_event_line(line);
                        }
                    }
                    if (pending8.size() > 4096) broker.fail();
                } else if (n == 0) {
                    close(fd8_r);
                    fd8_r = -1;
                }
            }
        }
        native_runner.stop_active();

        auto stop_current_launcher_child = [&]() -> bool {
            tvd_helper.stop(opt.guard);
            if (use_embedded_pipe) {
                pipe_host.stop();
                ui_pid = -1;
            } else if (ui_pid > 0) {
                ProcIdentity cur = read_proc_identity(opt.guard.proc_root, ui_pid);
                if (cur.valid && cur.start == ui_id.start) {
                    if (!stop_owned_process(opt.guard.proc_root, cur, 3000, 2000)) return false;
                }
                int st = 0;
                waitpid(ui_pid, &st, 0);
                ui_pid = -1;
            }
            int* const ends[] = {&fd1_r, &fd2_r, &fd3_r, &fd4_w, &fd6_w, &fd8_r};
            for (size_t i = 0; i < 6; ++i) {
                if (*ends[i] >= 0) close(*ends[i]);
                *ends[i] = -1;
            }
            return true;
        };

        // Clean live launcher swap triggered via alvidaa-tvd.sock launcher.select.
        if (swap_requested && stop_cause.empty() && !stock_settings_handoff) {
            if (!stop_current_launcher_child()) {
                is_failure = true;
                failure_reason = "launcher-swap-stop-failed";
                break;
            }
            picojson::object sev;
            sev["stage"] = picojson::value(std::string("launcher-swapped"));
            sev["from"] = picojson::value(active_manifest.id);
            sev["to"] = picojson::value(swap_target_id);
            emit_json(sev);
            pending_launcher_id = swap_target_id;
            is_failure = false;
            failure_reason.clear();
            continue;
        }

        // Automatic crash / first-frame-timeout fallback: if a non-default
        // executable launcher fails, record the failure and fall back in place
        // to built-in alvidaa-ui without touching stock or rebooting.
        if (is_failure && !is_builtin_ui && stop_cause.empty() && !stock_settings_handoff &&
            failure_reason != "competing-stock-gui") {
            stop_current_launcher_child();
            write_launcher_fallback_record(opt.guard, boot_id, active_manifest.id, failure_reason);
            write_active_launcher(opt.state_dir, kDefaultLauncherId,
                                  opt.guard.ui_uid, opt.catalog_paths.enforce_ownership);
            picojson::object fbo;
            fbo["stage"] = picojson::value(std::string("launcher-fallback"));
            fbo["failedLauncher"] = picojson::value(active_manifest.id);
            fbo["reason"] = picojson::value(failure_reason);
            fbo["fallbackTo"] = picojson::value(std::string(kDefaultLauncherId));
            emit_json(fbo);
            pending_launcher_id = kDefaultLauncherId;
            is_failure = false;
            failure_reason.clear();
            continue;
        }

        if (is_failure && !ui_trail.empty()) {
            picojson::array trail;
            for (size_t i = 0; i < ui_trail.size(); ++i) trail.push_back(picojson::value(ui_trail[i]));
            picojson::object ev;
            ev["stage"] = picojson::value(std::string("ui-trail"));
            ev["reason"] = picojson::value(failure_reason);
            ev["reports"] = picojson::value(trail);
            emit_json(ev);
        }
        // shortcut: in-place restart is unverified on reboot-restore profiles (MTK9655); enable after a hardware trial.
        if (!is_failure || !stop_cause.empty() || stock_settings_handoff || opt.guard.restore_reboot ||
            failure_reason == "competing-stock-gui") {
            tvd_helper.stop(opt.guard);
            if (use_embedded_pipe) {
                pipe_host.stop();
                ui_pid = -1;
            }
            break;
        }
        if (frame_ms && monotonic_ms() - frame_ms >= 60000) failed_starts = 0;
        if (++failed_starts > 3) break;
        if (!stop_current_launcher_child()) break;
        if (!scan_processes_by_exes(opt.guard.proc_root, opt.guard.path_aliases(opt.ui_binary)).empty()) break;
        picojson::object ev;
        ev["stage"] = picojson::value(std::string("launcher-restart"));
        ev["reason"] = picojson::value(failure_reason);
        ev["failedStarts"] = picojson::value(double(failed_starts));
        ev["inPlace"] = picojson::value(true);
        emit_json(ev);
        is_failure = false;
        failure_reason.clear();
        }
        tvd_server.stop();
    } while (false);

    // Close pipes so child sees EOF if still alive.
    if (fd4_w >= 0) close(fd4_w);
    if (fd6_w >= 0) close(fd6_w);
    if (fd1_r >= 0) close(fd1_r);
    if (fd2_r >= 0) close(fd2_r);
    if (fd3_r >= 0) close(fd3_r);
    if (fd8_r >= 0) close(fd8_r);

    write_all_best_effort(wd_pipe[1], "RESTORING\n");

    // On voluntary stock-settings handoff, give alvidaa-ui a brief window to
    // finish its graceful unregister + exit before restarting stock hisenseUI.
    if (stock_settings_handoff && ui_pid > 0) {
        int st = 0;
        bool exited = false;
        for (int i = 0; i < 60; ++i) {
            if (waitpid(ui_pid, &st, WNOHANG) == ui_pid) {
                exited = true;
                ui_pid = -1;
                break;
            }
            sleep_ms(50);
        }
        if (!exited) {
            ProcIdentity cur = read_proc_identity(opt.guard.proc_root, ui_pid);
            if (cur.valid) stop_owned_process(opt.guard.proc_root, cur, 1500, 1500);
            waitpid(ui_pid, &st, WNOHANG);
            ui_pid = -1;
        }
    }

    // This opt-in, voluntary browser handoff needs stock HisenseUI for its
    // keyboard. Give automatic respawn a brief chance before explicitly
    // starting it; the usual longer recovery wait remains for failures.
    GuardConfig restore_guard = opt.guard;
    if (stock_browser_requested && stock_settings_handoff && !is_failure &&
        opt.stock_browser_handoff && !opt.guard.restore_reboot) {
        restore_guard.stock_wait_before_explicit_ms =
            std::min<uint64_t>(restore_guard.stock_wait_before_explicit_ms, 2000);
    }
    restored = restore_stock_gui(restore_guard, plan);
    if (ui_pid > 0) {
        int st = 0;
        waitpid(ui_pid, &st, WNOHANG);
    }

    // Disarm and reap independent watchdog.
    write_all_best_effort(wd_pipe[1], "DISARM\n");
    close(wd_pipe[1]);
    int wd_st = 0;
    for (int i = 0; i < 30; ++i) {
        if (waitpid(wd_pid, &wd_st, WNOHANG) == wd_pid) break;
        sleep_ms(100);
    }
    kill(wd_pid, SIGTERM);
    waitpid(wd_pid, &wd_st, 0);

    if (stock_settings_handoff && !is_failure && restored.reboot_required) settings_reboot = true;
    if (stock_settings_handoff && !is_failure && restored.ok) {
        picojson::object active_ev;
        active_ev["stage"] = picojson::value(std::string("stock-settings-active"));
        active_ev["stockPid"] = picojson::value(double(restored.stock_pid));
        emit_json(active_ev);

        std::string trigger;
        int browser_log=-1;
        pid_t browser_child=stock_browser_requested?start_stock_browser(opt,restored,browser_log):-1;
        if(stock_browser_requested&&browser_child<0)emit_stage("stock-browser-launch-failed");
        bool should_return = wait_for_stock_settings_return(opt, trigger, browser_child, browser_log);
        if (!should_return) {
            failure_reason = "stop-during-stock-settings";
            break;
        }
        picojson::object ret_ev;
        ret_ev["stage"] = picojson::value(std::string("stock-settings-return"));
        ret_ev["trigger"] = picojson::value(trigger);
        emit_json(ret_ev);

        if (!rediscover_stock()) break;
        continue;
    }

    if (frame_ms && monotonic_ms() - frame_ms >= 60000) failed_starts = 0;
    if (is_failure && stop_cause.empty() && restored.ok && !restored.reboot_required && ++failed_starts <= 3) {
        picojson::object ev;
        ev["stage"] = picojson::value(std::string("launcher-restart"));
        ev["reason"] = picojson::value(failure_reason);
        ev["failedStarts"] = picojson::value(double(failed_starts));
        emit_json(ev);
        if (!rediscover_stock()) break;
        continue;
    }

    break;
    }

    if (is_failure) {
        write_fallback_marker(opt.guard, boot_id, failure_reason, restored.ok);
    }

    // Clean ephemeral stage and pid file.
    if (restored.ok || restored.reboot_required) {
        unlink(override_path.c_str());
        unlink(plan.restart_claim_path.c_str());
        unlink((stage_dir + "/hotkeys.ini").c_str());
        unlink((stage_dir + "/watchdog.json").c_str());
        rmdir(stage_dir.c_str());
    }
    if (!opt.guard.pid_file.empty()) {
        unlink(opt.guard.pid_file.c_str());
    }

    picojson::value rv;
    parse_json(restored.to_json(), rv);
    picojson::object summary;
    summary["stage"] = picojson::value(std::string("supervisor-exit"));
    summary["failure"] = picojson::value(is_failure);
    if (!failure_reason.empty()) summary["reason"] = picojson::value(failure_reason);
    summary["bootId"] = picojson::value(boot_id);
    summary["recovery"] = rv;
    emit_json(summary);
    report_manual_power_cycle(opt.guard, restored);

    if (restored.reboot_required) {
        // restoreStrategy "reboot". A stop signal may be the system shutting down, so it
        // never reboots: whoever sent it (alvidaa-supervisor --restore) does that. This
        // holds even when the UI died first (the system may stop it before us).
        std::string reason = g_stop_signal != 0 ? std::string()
                           : is_failure ? std::string()
                           : settings_reboot ? std::string("stock-settings")
                           : stop_cause == "trial-expired" && opt.allow_trial_reboot ? stop_cause
                           : stop_cause == "stop-file" ? std::string("stop-file") : std::string();
        if (reason.empty()) {
            emit_stage("controlled-reboot-skipped", g_stop_signal != 0 ? std::string("stop-signal")
                                                    : is_failure ? "ambiguous failure: no reboot; power-cycle manually if stock stays dark" : stop_cause);
            return 1;
        }
        picojson::object o;
        o["stage"] = picojson::value(std::string("controlled-reboot"));
        o["reason"] = picojson::value(reason);
        o["failure"] = picojson::value(is_failure);
        emit_json(o);
        picojson::object extra;
        extra["uiOutputTail"] = picojson::value(ui_output_tail);
        std::string err;
        if (controlled_reboot(opt.guard, plan, reason, extra, err, &g_stop_signal)) {
            emit_stage("controlled-reboot-requested", reason);
            return 0;
        }
        emit_stage("controlled-reboot-refused", err);
        return 1;
    }
    return (is_failure || !restored.ok) ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    CliOptions opt;
    if (!parse_args(argc, argv, opt)) {
        if (!opt.profile_error.empty()) {
            emit_stage("preparation-error", opt.profile_error);
            return 1;
        }
        print_usage();
        return 2;
    }
    if (opt.mode == "self-check") return run_self_check();
    if (opt.mode == "dir-immutable") return run_dir_immutable(opt);
    if (opt.mode == "read-prefs") {
        // The installer proves the state directory's parent before invoking us.
        int dir = open(opt.state_dir.c_str(), O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC);
        if (dir < 0) return 1;
        struct stat state = {};
        FileReadPolicy policy;
        policy.check_uid = policy.check_nlink_one = policy.verify_lstat_path = true;
        policy.uid = opt.guard.ui_uid;
        std::string prefs;
        int error = 0;
        bool ok = fstat(dir, &state) == 0 && state.st_uid == policy.uid &&
                  read_file_checked("alvidaa-prefs.json", policy, prefs, &error, dir);
        close(dir);
        if (!ok) return error == ENOENT ? 3 : 1;
        return fwrite(prefs.data(), 1, prefs.size(), stdout) == prefs.size() && fflush(stdout) == 0 ? 0 : 1;
    }
    {
        std::string err;
        if (!resolve_guard_paths(opt.guard, err)) {
            if (opt.mode == "status") {
                picojson::object status;
                status["stage"] = picojson::value(std::string("status"));
                status["pathsVerified"] = picojson::value(false);
                status["error"] = picojson::value(err);
                emit_json(status);
                return 1;
            }
            emit_stage(opt.mode == "restore" ? "manual-recovery-required" : "preparation-error",
                       err + "; no action taken: disable launcher autostart and power-cycle manually");
            return 1;
        }
        if ((opt.mode == "run" || opt.mode == "status" || opt.defer_reboot) && !opt.ui_binary.empty()) {
            std::string real;
            if (!resolve_trusted_path(opt.ui_binary, opt.guard.trusted_path_uid, real, err)) {
                emit_stage("preparation-error", err);
                return 1;
            }
            opt.guard.resolved_paths[opt.ui_binary] = real;
        }
    }
    if (opt.mode == "run" || opt.mode == "restore") {
        std::string verified, path_error;
        for (const std::string& path : {opt.guard.boot_state_dir, opt.guard.runtime_dir, opt.guard.pid_file}) {
            if (!path.empty() && !resolve_trusted_path(path, opt.guard.trusted_path_uid, verified, path_error)) {
                emit_stage("manual-recovery-required", path_error + "; keep files and power-cycle manually");
                return 1;
            }
        }
    }
    if (opt.mode == "status") return run_status(opt);
    if (opt.mode == "restore") return run_restore(opt);
    if (opt.mode == "run") return run_supervisor(opt);
    print_usage();
    return 2;
}
