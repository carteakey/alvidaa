#pragma once

// C++11 port of native_service.cjs (NativeService) for the standalone C++
// DirectFB launcher supervisor. Supervises app launch admission, private
// app-message replies (ads cache), Exit/Home return, and state-based settle
// return over the existing FD 3 / FD 6 / FD 8 pipe protocol.

#include "app_profile.hpp"
#include "hex_json.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace alvidaa {
namespace supervisor {

inline std::string trim_ini_ascii(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

// Parse an APM application-config-*.ini and return all identifiers (section name,
// uiname, vendor_name, process_name) belonging exclusively to app_type = bgAppType
// services. Any identifier also claimed by a non-bgAppType section is excluded.
inline std::set<std::string> parse_apm_bg_apps(const std::string& ini) {
    std::set<std::string> bg_ids;
    std::set<std::string> fg_ids;
    std::string cur_section;
    std::string cur_type;
    std::vector<std::string> cur_ids;

    auto flush = [&]() {
        if (cur_section.empty() || cur_type.empty()) {
            cur_section.clear();
            cur_type.clear();
            cur_ids.clear();
            return;
        }
        std::set<std::string>& dst = (cur_type == "bgAppType") ? bg_ids : fg_ids;
        dst.insert(cur_section);
        for (size_t i = 0; i < cur_ids.size(); ++i) {
            if (!cur_ids[i].empty()) dst.insert(cur_ids[i]);
        }
        cur_section.clear();
        cur_type.clear();
        cur_ids.clear();
    };

    size_t pos = 0;
    while (pos <= ini.size()) {
        size_t nl = ini.find('\n', pos);
        std::string line = (nl == std::string::npos) ? ini.substr(pos) : ini.substr(pos, nl - pos);
        std::string trimmed = trim_ini_ascii(line);
        if (!trimmed.empty() && trimmed[0] != '#' && trimmed[0] != ';') {
            if (trimmed[0] == '[' && trimmed[trimmed.size() - 1] == ']') {
                flush();
                cur_section = trim_ini_ascii(trimmed.substr(1, trimmed.size() - 2));
            } else if (!cur_section.empty()) {
                size_t eq = trimmed.find('=');
                if (eq != std::string::npos) {
                    std::string k = trim_ini_ascii(trimmed.substr(0, eq));
                    std::string v = trim_ini_ascii(trimmed.substr(eq + 1));
                    if (k == "app_type") {
                        cur_type = v;
                    } else if ((k == "uiname" || k == "vendor_name" || k == "process_name") && !v.empty()) {
                        cur_ids.push_back(v);
                    }
                }
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    flush();

    for (std::set<std::string>::const_iterator it = fg_ids.begin(); it != fg_ids.end(); ++it) {
        bg_ids.erase(*it);
    }
    return bg_ids;
}

class NativeBroker {
public:
    static const uint64_t kSettleMs = 1000;
    // After Exit/Home the source may move more than once (dmp, None, dmp within ~0.1 s).
    static const uint64_t kExitRestMs = 300;
    // Source at rest but no confirmation that the app left: give up as before.
    static const uint64_t kExitConfirmMs = 10000;

    struct ModelCurrent {
        bool valid;
        uint32_t revision;
        bool has_value;
        std::string session_id;
        std::string source_name;

        ModelCurrent() : valid(false), revision(0), has_value(false) {}
    };

    struct ModelStatus {
        bool valid;
        uint32_t revision;
        bool has_value;
        std::string app_id;
        std::string app_status;

        ModelStatus() : valid(false), revision(0), has_value(false) {}
    };

    struct QueuedAdsRequest {
        picojson::object obj;
        std::string session_id;
        std::string vidaa_app_key;
    };

    struct Callbacks {
        std::function<void(const std::string&)> send;
        std::function<bool(const std::string&)> qualify;
        // Qualification for an already-running app (exit/return/app-message).
        // Omits the launch memory floor so returning from heavy resident apps
        // succeeds in place instead of failing the broker. Defaults to qualify.
        std::function<bool(const std::string&)> qualify_active;
        std::function<uint64_t()> now_ms;
        std::function<void(const std::string&)> log_json;
    };

    NativeBroker(const Callbacks& cb,
                 const BrowserApps* browser_apps,
                 bool allow_exit = true, const std::string& profile_id = "")
        : cb_(cb),
          browser_apps_(browser_apps),
          allow_exit_(allow_exit),
          qda_idle_profile_(profile_id == "mtk9602-hisenseui" || profile_id == "auto-hisenseui"),
          route_("42"),
          app_id_("42"),
          source_name_("browser"),
          exit_requested_(false),
          native_(false),
          activated_(false),
          app_sequence_(0),
          generation_(0),
          revision_(0),
          baseline_(0),
          timestamp_(0),
          has_request_(false),
          request_id_(0),
          admitted_(false),
          submitted_(false),
          failed_(false),
          has_exit_request_(false),
          exit_request_id_(0),
          has_exit_snapshot_(false),
          exit_snapshot_revision_(0),
          exit_timestamp_(0),
          exit_ack_(false),
          exit_routed_(false),
          exit_rest_ms_(0),
          return_retries_(0),
          return_sent_(false),
          baselined_(false),
          has_prepared_(false),
          prepared_revision_(0),
          has_continuation_(false),
          continuation_timestamp_(0),
          has_return_revision_(false),
          return_revision_(0),
          drawing_generation_(0),
          exit_key_pending_(false),
          source_generation_(0),
          active_revision_(0),
          self_returning_(false),
          self_return_retries_(0),
          settle_armed_(false),
          settle_deadline_ms_(0),
          settle_generation_(0),
          left_at_(0),
          has_return_receipt_(false) {}

    void set_bg_apps(const std::set<std::string>& bg_apps) { bg_apps_ = bg_apps; }

    bool failed() const { return failed_; }
    bool is_native() const { return native_; }
    bool return_sent() const { return return_sent_; }
    uint32_t generation() const { return generation_; }
    const std::string& route() const { return route_; }
    bool settle_armed() const { return settle_armed_; }
    uint64_t settle_deadline_ms() const { return settle_deadline_ms_; }

    // The UI ended its session itself; its reason is a short fixed word, not vendor data.
    void log_session_end(const std::string& action, const std::string& detail) {
        if (!cb_.log_json) return;
        picojson::object o;
        o["stage"] = picojson::value(std::string("session-ended"));
        o["action"] = picojson::value(action);
        o["detail"] = picojson::value(detail.substr(0, 64));
        o["pending"] = picojson::value(pending_);
        o["native"] = picojson::value(native_);
        o["route"] = picojson::value(route_);
        cb_.log_json(picojson::value(o).serialize());
    }

    // The caller's line and the row being handled name which rule failed in the log.
    bool fail(int line = __builtin_LINE()) {
        cancel_settle();
        if (!failed_) {
            failed_ = true;
            if (cb_.log_json) {
                picojson::object o;
                o["stage"] = picojson::value(std::string("broker-fail"));
                o["line"] = picojson::value(static_cast<double>(line));
                o["row"] = picojson::value(row_stage_);
                o["pending"] = picojson::value(pending_);
                o["native"] = picojson::value(native_);
                cb_.log_json(picojson::value(o).serialize());
            }
            if (cb_.send) {
                cb_.send("cancel\n");
            }
        }
        return false;
    }

    // Drive the state-based return settle timer from the supervisor's poll() loop.
    void tick(uint64_t now_ms) {
        exit_settled(now_ms);
        if (!settle_armed_ || failed_) return;
        if (now_ms >= settle_deadline_ms_) {
            uint32_t gen = settle_generation_;
            std::string key = settle_key_;
            settled(gen, key);
        }
    }

    bool handle_line(const std::string& line) {
        if (failed_) return false;
        picojson::value v;
        if (!parse_json(line, v) || !v.is<picojson::object>()) return fail();
        return handle(v.get<picojson::object>());
    }

    bool handle(const picojson::object& row) {
        if (failed_) return false;
        std::string stage;
        if (!json_string(row, "stage", stage)) return true;
        row_stage_ = stage;
        std::string action;
        if (json_string(row, "action", action) && action.size() <= 32) row_stage_ += ":" + action;

        if (stage == "session") {
            return handle_session(row);
        }
        if (stage == "native-model-event") {
            return handle_model_event(row);
        }
        if (stage == "native-model-submitted") {
            uint32_t gen = 0, req = 0;
            if (!json_uint32(row, "generation", gen) || gen != generation_ ||
                pending_ != "submission" || !json_uint32(row, "request", req)) {
                return fail();
            }
            has_request_ = true;
            request_id_ = req;
            pending_.clear();
            submitted_ = true;
            send_line("launch " + std::to_string(generation_) + " 1\n");
            return true;
        }
        if (stage == "native-exit-submitted") {
            uint32_t gen = 0, req = 0;
            if (!native_ || pending_ != "exit-submission" ||
                !json_uint32(row, "generation", gen) || gen != generation_ ||
                !json_uint32(row, "request", req) || (has_request_ && req == request_id_)) {
                return fail();
            }
            has_exit_request_ = true;
            exit_request_id_ = req;
            pending_.clear();
            maybe_return();
            return true;
        }
        if (stage == "native-return-retry") {
            uint32_t gen = 0;
            if (!native_ || !return_sent_ || !json_uint32(row, "generation", gen) || gen != generation_) {
                return fail();
            }
            return retry_return();
        }
        if (stage == "native-self-return-retry") {
            uint32_t gen = 0;
            if (!native_ || (pending_ != "self-return" && pending_ != "self-return-commit") ||
                !json_uint32(row, "generation", gen) || gen != generation_) {
                return fail();
            }
            return retry_self_return();
        }
        if (stage == "native-app-replied") {
            uint32_t gen = 0, seq = 0;
            int result = -1;
            if (!native_ || pending_ != "app-reply" ||
                !json_uint32(row, "generation", gen) || gen != generation_ ||
                !json_uint32(row, "sequence", seq) || seq != app_sequence_ ||
                !json_int(row, "result", result) || result != 0) {
                return fail();
            }
            pending_.clear();
            has_active_app_request_ = false;
            pump_app();
            return true;
        }
        if (stage == "native-model-snapshot") {
            return handle_model_snapshot(row);
        }
        return true;
    }

    bool app_event_line(const std::string& line) {
        if (failed_) return false;
        picojson::value v;
        if (!parse_json(line, v) || !v.is<picojson::object>()) return fail();
        return app_event(v.get<picojson::object>());
    }

    bool app_event(const picojson::object& route) {
        if (failed_) return false;
        std::string cb_kind;
        if (!json_string(route, "callback", cb_kind)) return true;

        if (cb_kind == "app-status") {
            // Remembered only to explain a refused launch in the log; never an input to a decision.
            std::string a_hex, b_hex, target, value;
            if (json_string(route, "a", a_hex) && json_string(route, "b", b_hex) &&
                hex_decode_utf8(a_hex, 32, target) && hex_decode_utf8(b_hex, 32, value) &&
                (idle_app_status_.size() < 8 || idle_app_status_.count(target))) {
                idle_app_status_[target] = value;
            }
        }
        if (cb_kind == "key") {
            if (!allow_exit_ || !native_ || exit_requested_) return true;
            bool mal1 = false, mal2 = false;
            int ex = parse_exit_key(route, mal1);
            int hm = parse_home_key(route, mal2);
            if (mal1 || mal2) return fail();
            int type = ex ? ex : hm;
            std::string key = ex ? "exit" : (hm ? "home" : "");
            // A release completes the press (MTK9602). MTK9655 never forwards a release
            // while an app has focus but delivers every press twice, so a second press of
            // the held key completes it too. A lone press still waits.
            bool complete = !key.empty() && exit_held_ == key && (type == 1 || type == 2);
            if (type == 1 && !complete) exit_held_ = key;
            if (complete) {
                exit_held_.clear();
                exit_key_pending_ = true;
                pump_app();
            }
            return true;
        }
        if (cb_kind == "app-switch") {
            if (!allow_exit_ || !native_ || exit_requested_) return true;
            std::string a_hex, gen_str;
            uint64_t gen_val = 0;
            if (!json_string(route, "a", a_hex) || !hex_decode_utf8(a_hex, 32, gen_str) ||
                !parse_u64_strict(gen_str, gen_val)) {
                return fail();
            }
            if (gen_val != generation_) return true;
            exit_held_.clear();
            exit_key_pending_ = true;
            pump_app();
            return true;
        }

        if (cb_kind == "exit-profile") {
            if (self_returning_ && exit_requested_) return true;
            if (!native_ || !exit_requested_ || pending_ != "exit") return fail();
            ExitProfile prof = parse_exit_profile(route);
            if (!prof.valid || prof.generation != generation_ || exit_profile_.valid) return fail();
            exit_profile_ = prof;
            submit_exit();
            return true;
        }

        if (exit_requested_) {
            if ((pending_ == "exit-submission" || has_exit_request_) && parse_stopped_route(route, app_id_)) {
                exit_routed_ = true;
                maybe_return();
            }
            return true;
        }

        picojson::object req_obj;
        std::string session_id, app_key;
        int rc = parse_ads_request(route, app_id_, req_obj, session_id, app_key);
        if (rc < 0) return fail();
        if (rc == 0) return true;
        if (!submitted_) return fail();
        if (app_seen_.find(session_id) != app_seen_.end() ||
            previous_app_seen_.find(session_id) != previous_app_seen_.end()) {
            return true;
        }
        if (app_seen_.size() >= 16 || app_queue_.size() >= 4) return fail();
        app_seen_.insert(session_id);
        QueuedAdsRequest q;
        q.obj = req_obj;
        q.session_id = session_id;
        q.vidaa_app_key = app_key;
        app_queue_.push_back(q);
        pump_app();
        return true;
    }

    bool request_exit() {
        if (!allow_exit_ || !native_ || !pending_.empty() || exit_requested_ || failed_) return false;
        if (!qualified_active()) return fail();
        exit_requested_ = true;
        pending_ = "exit";
        cancel_settle();
        send_model("exit-snapshot");
        return true;
    }

private:
    void send_line(const std::string& line) {
        if (cb_.send) cb_.send(line);
    }

    void send_model(const std::string& cmd, const std::string& extra = "") {
        std::ostringstream os;
        os << "model-" << cmd << " " << generation_;
        if (!extra.empty()) os << " " << extra;
        os << "\n";
        send_line(os.str());
    }

    bool qualified() const {
        return cb_.qualify && cb_.qualify(route_);
    }

    bool qualified_active() const {
        return cb_.qualify_active ? cb_.qualify_active(route_) : qualified();
    }

    uint64_t now_ms() const {
        return cb_.now_ms ? cb_.now_ms() : 0;
    }

    bool is_airplay_route(const std::string& r) const { return r == "AirPlayBridge"; }

    bool source_matches(const std::string& cur_source) const {
        if (is_airplay_route(route_)) {
            return cur_source == "AirPlayBridge" || cur_source == "airplay";
        }
        return cur_source == source_name_;
    }

    bool is_left_status(const std::string& app_status) const {
        return app_status == "stopped" ||
               (catalog_app_.valid && catalog_app_.is_native && app_status == "paused") ||
               (is_airplay_route(route_) && app_status == "background");
    }

    // Native status is shared telemetry. Identity comes from the requested source and
    // session; browser routes additionally carry the app ID we submitted.
    // AirPlayBridge only accepts AirPlay app IDs so unrelated daemons cannot mimic exit.
    bool status_compatible(const std::string& id) const {
        if (is_airplay_route(route_)) {
            return id == "AirPlayBridge" || id == "AirPlayApp";
        }
        return (catalog_app_.valid && catalog_app_.is_native) || id == app_id_;
    }

    bool model_left(const std::string& cur_source, const std::string& cur_session,
                    const std::string& st_app_id, const std::string& st_status) const {
        return resting_source(cur_source, cur_session) && status_compatible(st_app_id) && is_left_status(st_status);
    }

    bool home_left(const std::string& cur_source, const std::string& cur_session,
                   const std::string& st_app_id, const std::string& st_status) const {
        if (!current_.valid || !status_.valid || status_.revision <= active_revision_) return false;
        if (current_.revision > active_revision_ && model_left(cur_source, cur_session, st_app_id, st_status)) {
            return true;
        }
        return is_airplay_route(route_) && own_source(cur_source, cur_session) &&
               status_compatible(st_app_id) && is_left_status(st_status);
    }

    bool own_source(const std::string& cur_source, const std::string& cur_session) const {
        return source_matches(cur_source) && cur_session == std::to_string(timestamp_);
    }

    bool resting_source(const std::string& cur_source, const std::string& cur_session) const {
        return (cur_source == "dmp" || cur_source == "None") && cur_session != std::to_string(timestamp_);
    }

    bool state_rule() const {
        return allow_exit_ && native_ && activated_ && !exit_requested_ && !return_sent_ && !failed_;
    }

    bool state_left(const std::string& cur_source, const std::string& cur_session,
                    const std::string& st_app_id, const std::string& st_status) const {
        if (!state_rule() || !current_.valid || !status_.valid || status_.revision <= active_revision_ ||
            !status_compatible(st_app_id) || !is_left_status(st_status)) {
            return false;
        }
        if (current_.revision > active_revision_ && resting_source(cur_source, cur_session)) return true;
        if (is_airplay_route(route_) && own_source(cur_source, cur_session)) return true;
        // A browser app that closed itself (window.close(), exitByUser) reports "stopped", but
        // without the stock home screen nothing moves the current source off our launch
        // (MTK9655, rtype-cpu). The source still being our own launch is then a rest state.
        return !catalog_app_.is_native && st_status == "stopped" && own_source(cur_source, cur_session);
    }

    bool is_bg_app(const std::string& st_app_id) const {
        return !st_app_id.empty() && bg_apps_.find(st_app_id) != bg_apps_.end();
    }

    // While our app runs the TV's single app-status record is also written by others: a
    // background service (bgAppType) reporting lifecycle transitions, a service reporting
    // "stopped" (ambilight), or an app ours handed off to reporting while the current source
    // is still our launch (DMP "started" for a stream given to the TV's player). None of
    // these say anything about our app, so the broker keeps our app's last status. An app
    // that really takes the screen moves the current source, and then the record is not
    // foreign any more.
    bool foreign_status(const std::string& st_app_id, const std::string& st_status,
                        const std::string& cur_source, const std::string& cur_session) const {
        if (!status_.valid || !status_.has_value) return false;
        if ((native_ || submitted_) && is_bg_app(st_app_id) &&
            status_compatible(status_.app_id) && !status_compatible(st_app_id)) {
            return true;
        }
        if (!native_) return false;
        if (is_airplay_route(route_)) {
            return status_compatible(status_.app_id) && !status_compatible(st_app_id) &&
                   (st_status == "stopped" || own_source(cur_source, cur_session));
        }
        return !(catalog_app_.valid && catalog_app_.is_native) &&
               status_.app_id == app_id_ && st_app_id != app_id_ &&
               (st_status == "stopped" || own_source(cur_source, cur_session));
    }

    void log_foreign_status(const std::string& st_app_id, const std::string& st_status) {
        if (!cb_.log_json) return;
        std::string key = "foreign " + st_app_id + " " + st_status;
        if (wait_logged_.find(key) != wait_logged_.end() || wait_logged_.size() >= 16) return;
        wait_logged_.insert(key);
        picojson::object o;
        o["stage"] = picojson::value(std::string("native-status-ignored"));
        o["appId"] = picojson::value(app_id_);
        o["generation"] = picojson::value(double(generation_));
        o["statusAppId"] = picojson::value(st_app_id);
        o["appStatus"] = picojson::value(st_status);
        cb_.log_json(picojson::value(o).serialize());
    }

    bool state_left_current() const {
        if (!current_.valid || !current_.has_value || !status_.valid || !status_.has_value) return false;
        return state_left(current_.source_name, current_.session_id, status_.app_id, status_.app_status);
    }

    bool exit_observed() const {
        bool route_ok = exit_routed_ || (catalog_app_.valid && catalog_app_.is_native);
        return exit_ack_ && route_ok && has_exit_snapshot_ &&
               current_.valid && current_.has_value && status_.valid && status_.has_value &&
               current_.revision > exit_snapshot_revision_ &&
               status_.revision > exit_snapshot_revision_ &&
               current_.session_id == std::to_string(exit_timestamp_) &&
               current_.source_name == "None" &&
               status_compatible(status_.app_id) && is_left_status(status_.app_status);
    }

    bool exit_moved_none(const std::string& cur_source, const std::string& cur_session) const {
        return cur_source == "None" && cur_session == std::to_string(exit_timestamp_);
    }

    // The exit action selects the physical input that was current (exit_profile_.input), so
    // the TV may report that input instead of None. A 75A61GEVS with "TV" current does.
    bool exit_rest(const std::string& cur_source, const std::string& cur_session) const {
        return resting_source(cur_source, cur_session) ||
               (exit_profile_.valid && cur_source == exit_profile_.input &&
                cur_session != std::to_string(timestamp_));
    }

    // Exit/Home left the source at rest somewhere other than our None: return once it holds.
    void exit_settled(uint64_t now) {
        if (exit_rest_ms_ == 0 || failed_ || !native_ || !has_exit_request_ || !pending_.empty() ||
            return_sent_ || now < exit_rest_ms_ + kExitRestMs) {
            return;
        }
        const bool left = exit_ack_ && status_.valid && status_.has_value &&
                          status_.revision > exit_snapshot_revision_ &&
                          status_compatible(status_.app_id) && is_left_status(status_.app_status);
        if (!left) {
            if (now >= exit_rest_ms_ + kExitConfirmMs) fail();
            return;
        }
        exit_rest_ms_ = 0;
        pending_ = "return";
        send_model("return-snapshot");
    }

    // The model moved between the return snapshot and the return: let it settle again.
    bool retry_return() {
        if (return_retries_ >= 4) return fail();
        ++return_retries_;
        return_sent_ = false;
        has_return_receipt_ = false;
        exit_rest_ms_ = now_ms();
        return true;
    }

    void cancel_settle() {
        settle_armed_ = false;
        settle_deadline_ms_ = 0;
        settle_generation_ = 0;
        settle_key_.clear();
    }

    void log_waiting(const std::string& reason,
                     const std::string& cur_source,
                     const std::string& st_app_id,
                     const std::string& st_status) {
        if (!cb_.log_json) return;
        std::string key = reason + " " + cur_source + " " + st_app_id + " " + st_status;
        if (wait_logged_.find(key) != wait_logged_.end() || wait_logged_.size() >= 16) return;
        wait_logged_.insert(key);
        picojson::object o;
        o["stage"] = picojson::value(std::string("native-return-wait"));
        o["reason"] = picojson::value(reason);
        o["appId"] = picojson::value(app_id_);
        o["generation"] = picojson::value(double(generation_));
        o["sourceName"] = picojson::value(cur_source);
        o["statusAppId"] = picojson::value(st_app_id);
        o["appStatus"] = picojson::value(st_status);
        cb_.log_json(picojson::value(o).serialize());
    }

    void log_returned() {
        if (!has_return_receipt_) return;
        has_return_receipt_ = false;
        if (!cb_.log_json) return;
        uint64_t since = (return_receipt_rule_ == "launcher" || return_receipt_rule_ == "launcher-rest") ? exit_timestamp_ : left_at_;
        picojson::object o;
        o["stage"] = picojson::value(std::string("native-return"));
        o["rule"] = picojson::value(return_receipt_rule_);
        o["appId"] = picojson::value(app_id_);
        o["generation"] = picojson::value(double(generation_));
        o["sourceName"] = picojson::value(return_receipt_source_);
        o["statusAppId"] = picojson::value(return_receipt_app_id_);
        o["appStatus"] = picojson::value(return_receipt_app_status_);
        if (since > 0 && now_ms() >= since) {
            o["settleMs"] = picojson::value(double(now_ms() - since));
        }
        o["retries"] = picojson::value(double(self_return_retries_ + return_retries_));
        cb_.log_json(picojson::value(o).serialize());
    }

    void watch_state() {
        if (!state_rule()) {
            cancel_settle();
            return;
        }
        if (!current_.valid || !current_.has_value || !status_.valid || !status_.has_value) return;
        if (current_.revision <= active_revision_ && status_.revision <= active_revision_) return;
        std::string key = std::to_string(current_.revision) + ":" + std::to_string(status_.revision);
        if (settle_armed_ && key == settle_key_) return;
        cancel_settle();
        bool holding = own_source(current_.source_name, current_.session_id);
        const bool airplay_running = is_airplay_route(route_) && status_.app_status == "resumed";
        if (left_at_ == 0 && !(holding && status_compatible(status_.app_id) && (status_.app_status == "started" || airplay_running))) {
            left_at_ = now_ms();
        }
        if (state_left_current()) {
            settle_armed_ = true;
            settle_generation_ = generation_;
            settle_key_ = key;
            settle_deadline_ms_ = now_ms() + kSettleMs;
        } else if (!holding) {
            bool rest = resting_source(current_.source_name, current_.session_id);
            log_waiting(rest ? "app-not-left" : "screen-taken",
                        current_.source_name, status_.app_id, status_.app_status);
        }
    }

    void settled(uint32_t gen, const std::string& key) {
        if (failed_ || generation_ != gen || !settle_armed_ || settle_key_ != key) return;
        cancel_settle();
        if (!pending_.empty() || !state_left_current()) return;
        self_returning_ = true;
        pending_ = "self-return";
        send_model("self-return-snapshot");
    }

    bool retry_self_return() {
        if (self_return_retries_ >= 4) return fail();
        ++self_return_retries_;
        pending_.clear();
        self_returning_ = false;
        if (exit_requested_) {
            self_returning_ = true;
            pending_ = "self-return";
            send_model("self-return-snapshot");
        } else {
            pump_app();
        }
        return true;
    }

    void pump_app() {
        if (!native_ || !pending_.empty() || failed_ || exit_requested_) return;
        if (exit_key_pending_) {
            exit_key_pending_ = false;
            request_exit();
            return;
        }
        watch_state();
        if (app_queue_.empty()) return;
        active_app_request_ = app_queue_.front();
        app_queue_.pop_front();
        has_active_app_request_ = true;
        pending_ = "app-message";
        send_model("app-snapshot");
    }

    void submit_exit() {
        if (!exit_profile_.valid || !has_exit_snapshot_) return;
        if (!native_ || pending_ != "exit" || revision_ > exit_snapshot_revision_ || !qualified_active()) {
            fail();
            return;
        }
        exit_timestamp_ = now_ms();
        if (exit_timestamp_ <= timestamp_) {
            fail();
            return;
        }
        pending_ = "exit-submission";
        send_model("exit", std::to_string(exit_timestamp_));
    }

    void maybe_return() {
        if (!native_ || !pending_.empty() || return_sent_ || failed_ || !exit_observed()) return;
        pending_ = "return";
        send_model("return-snapshot");
    }

    void reset_for_next_generation(bool preserve_returned) {
        uint32_t saved_revision = revision_;
        std::set<std::string> saved_seen = preserve_returned ? app_seen_ : previous_app_seen_;
        bool saved_cont = preserve_returned ? true : has_continuation_;
        std::string saved_cont_session = preserve_returned ? return_current_session_ : continuation_session_;
        uint64_t saved_cont_ts = preserve_returned ? (exit_timestamp_ ? exit_timestamp_ : timestamp_) : continuation_timestamp_;

        cancel_settle();
        catalog_app_ = ResolvedApp();
        route_ = "42";
        app_id_ = "42";
        source_name_ = "browser";
        exit_requested_ = false;
        native_ = false;
        activated_ = false;
        app_queue_.clear();
        app_seen_.clear();
        app_sequence_ = 0;
        generation_ = 0;
        revision_ = saved_revision;
        baseline_ = 0;
        pending_.clear();
        timestamp_ = 0;
        has_request_ = false;
        request_id_ = 0;
        admitted_ = false;
        current_ = ModelCurrent();
        status_ = ModelStatus();
        submitted_ = false;
        has_exit_request_ = false;
        exit_request_id_ = 0;
        exit_profile_ = ExitProfile();
        has_exit_snapshot_ = false;
        exit_snapshot_revision_ = 0;
        exit_timestamp_ = 0;
        exit_ack_ = false;
        exit_routed_ = false;
        exit_rest_ms_ = 0;
        return_retries_ = 0;
        return_sent_ = false;
        baselined_ = false;
        has_active_app_request_ = false;
        has_prepared_ = false;
        prepared_revision_ = 0;
        has_continuation_ = saved_cont;
        continuation_session_ = saved_cont_session;
        continuation_timestamp_ = saved_cont_ts;
        has_return_revision_ = false;
        return_revision_ = 0;
        drawing_generation_ = 0;
        previous_app_seen_ = saved_seen;
        exit_held_.clear();
        exit_key_pending_ = false;
        source_generation_ = 0;
        active_revision_ = 0;
        self_returning_ = false;
        self_return_retries_ = 0;
        left_at_ = 0;
        wait_logged_.clear();
        has_return_receipt_ = false;
    }

    bool handle_session(const picojson::object& row) {
        std::string action, detail;
        json_string(row, "action", action);
        json_string(row, "detail", detail);
        uint32_t gen = 0;
        bool has_gen = json_uint32(row, "generation", gen);

        if (action == "prepare" &&
            (detail.compare(0, 7, "source:") == 0 || detail.compare(0, 7, "native_") == 0)) {
            if (!has_gen || gen == 0) return fail();
            source_generation_ = gen;
            return true;
        }
        if (source_generation_ != 0 && has_gen && gen == source_generation_) {
            if (action == "stop" || action == "failure") { log_session_end(action, detail); failed_ = true; }
            return true;
        }
        if (source_generation_ != 0 && has_gen && gen > source_generation_) {
            source_generation_ = 0;
            if (action == "phase" && detail == "launcher") {
                drawing_generation_ = gen;
                return true;
            }
        }

        if (action == "prepare") {
            bool airplay_route = is_airplay_route(detail);
            bool catalog_route = (browser_apps_ != nullptr) && detail != "42" && !airplay_route &&
                                 (is_decimal_digits(detail, 1, 16, false) || is_side_loaded_tile_id(detail));
            if (!has_gen || gen == 0 || (detail != route_ && !catalog_route && !airplay_route && detail != "42")) {
                return fail();
            }
            if (generation_ != 0) {
                bool refused = !admitted_ && !submitted_ && pending_.empty() && !native_;
                if (!(refused || (return_sent_ && !native_)) ||
                    drawing_generation_ != gen || gen <= generation_) {
                    return fail();
                }
                reset_for_next_generation(return_sent_);
            }
            route_ = detail;
            app_id_ = detail;
            if (airplay_route) {
                catalog_app_ = ResolvedApp();
                catalog_app_.valid = true;
                catalog_app_.is_native = true;
                catalog_app_.app_id = "AirPlayBridge";
                catalog_app_.source_name = "AirPlayBridge";
                source_name_ = "AirPlayBridge";
            } else {
                if (catalog_route) {
                    catalog_app_ = browser_apps_->resolve(detail);
                } else {
                    catalog_app_ = ResolvedApp();
                }
                if (catalog_app_.valid && catalog_app_.is_native) {
                    source_name_ = catalog_app_.source_name;
                } else {
                    source_name_ = "browser";
                }
            }
            generation_ = gen;
            pending_ = "prepare";
            send_model("snapshot");
            return true;
        }
        if (action == "state") {
            if (!admitted_ || !has_gen || gen != generation_ || !pending_.empty()) return fail();
            pending_ = submitted_ ? "activation" : "baseline";
            send_model("snapshot");
            return true;
        }
        if (action == "launch") {
            if (!admitted_ || !baselined_ || !has_gen || gen != generation_ ||
                timestamp_ != 0 || !pending_.empty() || detail != route_ ||
                revision_ > baseline_ || !qualified()) {
                return fail();
            }
            timestamp_ = now_ms();
            uint64_t prev_ts = 0;
            if (has_continuation_) {
                uint64_t parsed_session = 0;
                parse_u64_strict(continuation_session_, parsed_session);
                prev_ts = (parsed_session > continuation_timestamp_) ? parsed_session : continuation_timestamp_;
            }
            if (timestamp_ == 0 || (has_continuation_ && timestamp_ <= prev_ts)) return fail();
            pending_ = "submission";
            if (!catalog_app_.valid || is_airplay_route(route_)) {
                send_model("launch", std::to_string(timestamp_));
                return true;
            }
            ResolvedApp app;
            if (!browser_apps_ || !browser_apps_->launch_fields(catalog_app_, app)) return fail();
            if (app.is_native) {
                std::string arg = std::to_string(timestamp_) + " " +
                                  (app.url.empty() ? std::string("-") : hex_encode(app.url));
                send_model("launch", arg);
                return true;
            }
            std::ostringstream os;
            os << timestamp_ << " " << app.store_type << " "
               << hex_encode(app.url) << " " << hex_encode(app.config) << " "
               << (app.is_game_app ? 1 : 0);
            send_model("launch", os.str());
            return true;
        }
        if (action == "wait-return") {
            if (!activated_ || !has_gen || gen != generation_ || detail != route_) return fail();
            native_ = true;
            pump_app();
            return true;
        }
        if (action == "phase" && detail != "native") {
            if (pending_ == "self-return-commit" && detail == "launcher") {
                pending_.clear();
                return_sent_ = true;
            }
            if (detail == "launcher" && return_sent_) log_returned();
            native_ = false;
            cancel_settle();
            if (detail == "launcher" && has_gen) drawing_generation_ = gen;
            return true;
        }
        if (action == "stop" || action == "failure") {
            log_session_end(action, detail);
            failed_ = true;
            return true;
        }
        return true;
    }

    bool handle_model_event(const picojson::object& row) {
        uint32_t rev = 0, kind = 0;
        if (!json_uint32(row, "revision", rev) || rev <= revision_ ||
            !json_uint32(row, "kind", kind) || kind > 3) {
            return fail();
        }
        revision_ = rev;
        if (source_generation_ != 0) return true;

        std::string value_hex;
        json_string(row, "valueHex", value_hex);
        bool strict = submitted_ || !pending_.empty() || native_;

        if (kind == 0) {
            std::vector<std::string> keys;
            keys.push_back("sessionId");
            keys.push_back("sourceName");
            std::map<std::string, std::string> decoded;
            current_.valid = true;
            current_.revision = rev;
            if (decode_model_object(value_hex, keys, decoded)) {
                current_.has_value = true;
                current_.session_id = decoded["sessionId"];
                current_.source_name = decoded["sourceName"];
            } else {
                if (strict) return fail();
                current_.has_value = false;
                current_.session_id.clear();
                current_.source_name.clear();
            }
        }
        if (kind == 1) {
            std::vector<std::string> keys;
            keys.push_back("appId");
            keys.push_back("appStatus");
            std::map<std::string, std::string> decoded;
            bool decoded_ok = decode_model_object(value_hex, keys, decoded);
            const bool cur_known = current_.valid && current_.has_value;
            if (decoded_ok && foreign_status(decoded["appId"], decoded["appStatus"],
                                             cur_known ? current_.source_name : std::string(),
                                             cur_known ? current_.session_id : std::string())) {
                log_foreign_status(decoded["appId"], decoded["appStatus"]);
                return true;
            }
            status_.valid = true;
            status_.revision = rev;
            if (decoded_ok) {
                status_.has_value = true;
                status_.app_id = decoded["appId"];
                status_.app_status = decoded["appStatus"];
            } else {
                if (strict) return fail();
                status_.has_value = false;
                status_.app_id.clear();
                status_.app_status.clear();
            }
        }
        if (kind >= 2) {
            uint32_t req = 0;
            int code = 0;
            if (!json_uint32(row, "request", req) || !json_int(row, "code", code)) return fail();
            if (kind == 3 && ((has_request_ && req == request_id_) ||
                              (has_exit_request_ && req == exit_request_id_))) {
                return fail();
            }
            if (kind == 2 && has_exit_request_ && req == exit_request_id_) {
                if (code != 0) return fail();
                exit_ack_ = true;
            }
        }
        if (native_ && exit_requested_ && !self_returning_ && kind == 0) {
            if (!current_.has_value) return fail();
            bool still_app = (source_matches(current_.source_name) &&
                              current_.session_id == std::to_string(timestamp_));
            bool moved_none = exit_moved_none(current_.source_name, current_.session_id);
            bool rest = !moved_none && exit_rest(current_.source_name, current_.session_id);
            if (!still_app && !moved_none && !rest) return fail();
            exit_rest_ms_ = rest ? now_ms() : 0;
        }
        maybe_return();
        watch_state();
        return true;
    }

    bool handle_model_snapshot(const picojson::object& row) {
        uint32_t gen = 0, rev = 0;
        bool policy = false, profile_provided = false;
        if (!json_uint32(row, "generation", gen) || gen != generation_ ||
            !json_uint32(row, "revision", rev) || rev < revision_ ||
            !json_bool(row, "policy", policy) || !json_bool(row, "profileProvided", profile_provided)) {
            return fail();
        }
        if (pending_ != "prepare" && pending_ != "baseline" && pending_ != "activation" &&
            pending_ != "app-message" && pending_ != "exit" && pending_ != "return" &&
            pending_ != "self-return") {
            return fail();
        }
        bool idle_apps_stopped = false;
        json_bool(row, "idleAppsStopped", idle_apps_stopped);

        std::string cur_hex, st_hex;
        json_string(row, "currentHex", cur_hex);
        json_string(row, "statusHex", st_hex);

        std::vector<std::string> cur_keys;
        cur_keys.push_back("sessionId");
        cur_keys.push_back("sourceName");
        std::vector<std::string> st_keys;
        st_keys.push_back("appId");
        st_keys.push_back("appStatus");

        std::map<std::string, std::string> cur_map, st_map;
        bool decoded_ok = decode_model_object(cur_hex, cur_keys, cur_map) &&
                          decode_model_object(st_hex, st_keys, st_map);
        if (!decoded_ok && pending_ != "prepare") return fail();
        if (decoded_ok && foreign_status(st_map["appId"], st_map["appStatus"], cur_map["sourceName"], cur_map["sessionId"])) {
            log_foreign_status(st_map["appId"], st_map["appStatus"]);
            st_map["appId"] = status_.app_id;
            st_map["appStatus"] = status_.app_status;
        }

        std::string pending = pending_;
        pending_.clear();

        if (pending == "prepare") {
            bool idle_status = false;
            if (decoded_ok) {
                const std::string& st_id = st_map["appId"];
                const std::string& st_st = st_map["appStatus"];
                idle_status = (st_st == "stopped") ||
                              (st_id == "launcher" && st_st == "registered") ||
                              // Background services (app_type = bgAppType in APM INI) never own
                              // the foreground screen; their status in the shared slot must not
                              // block foreground launches.
                              is_bg_app(st_id) ||
                              // Fallbacks when no APM INI is loaded:
                              // MTK9655: this background service registers with APM after the
                              // launcher and was seen as the last status app (rtype-cpu).
                              (st_id == "ai_manager" && st_st == "registered") ||
                              (st_id == "AirPlayDaemon" && st_st == "started") ||
                              (st_id == "AirPlayBridge" && (st_st == "paused" || st_st == "background" || st_st == "stopped")) ||
                              (st_id == "AirPlayApp" && (st_st == "paused" || st_st == "stopped")) ||
                              // MTK9655 light standby wake: background phoenix service writes started (rtype-cpu).
                              (st_id == "phoenix" && st_st == "started") ||
                              // P1015 fast boot: delayed bgAppType service registers after Lane 4 starts.
                              (st_id == "remoteapp_biz_client" && st_st == "registered") ||
                              // P1015 boot Home: the shared status retains paused QDA while dmp is current.
                              (qda_idle_profile_ && cur_map["sourceName"] == "dmp" &&
                               st_id == "QDA" && st_st == "paused") ||
                              // BRA (ISDB-Tb) MTK9602: resident Ginga DTV middleware holds the shared
                              // app-status slot at ginga=started while Home is idle (70A6K P1124).
                              // Require a resting source (None/dmp) so an active DTV screen still gates.
                              (qda_idle_profile_ &&
                               (cur_map["sourceName"] == "None" || cur_map["sourceName"] == "dmp") &&
                               st_id == "ginga" && st_st == "started") ||
                              (st_st == "paused" && browser_apps_ != nullptr && is_native_family_status_id(st_id));
            }
            admitted_ = decoded_ok && policy && profile_provided && idle_apps_stopped &&
                        (!source_matches(cur_map["sourceName"]) || is_airplay_route(route_)) && idle_status &&
                        (route_ == "42" || catalog_app_.valid) && qualified();
            if (admitted_) {
                has_prepared_ = true;
                prepared_revision_ = rev;
                prepared_session_ = cur_map["sessionId"];
                prepared_source_ = cur_map["sourceName"];
                prepared_app_id_ = st_map["appId"];
                prepared_app_status_ = st_map["appStatus"];
            }
            if (!admitted_ && cb_.log_json) {
                // A refusal shows the user only a generic notice: record which gate said no.
                picojson::object o;
                o["stage"] = picojson::value(std::string("native-launch-refused"));
                o["route"] = picojson::value(route_);
                o["decoded"] = picojson::value(decoded_ok);
                o["policy"] = picojson::value(bool(policy));
                o["profileProvided"] = picojson::value(bool(profile_provided));
                o["idleAppsStopped"] = picojson::value(idle_apps_stopped);
                o["idleStatus"] = picojson::value(idle_status);
                o["sourceFree"] = picojson::value(!source_matches(cur_map["sourceName"]) || is_airplay_route(route_));
                o["catalogApp"] = picojson::value(route_ == "42" || catalog_app_.valid);
                o["qualified"] = picojson::value(qualified());
                o["sourceName"] = picojson::value(cur_map["sourceName"]);
                o["statusAppId"] = picojson::value(st_map["appId"]);
                o["appStatus"] = picojson::value(st_map["appStatus"]);
                std::string apps;
                for (std::map<std::string, std::string>::const_iterator it = idle_app_status_.begin();
                     it != idle_app_status_.end(); ++it) {
                    apps += (apps.empty() ? "" : ",") + it->first + "=" + it->second;
                }
                o["appStatuses"] = picojson::value(apps);
                cb_.log_json(picojson::value(o).serialize());
            }
            send_line("admit " + std::to_string(generation_) + (admitted_ ? " 1\n" : " 0\n"));
            return true;
        }

        const std::string& cur_session = cur_map["sessionId"];
        const std::string& cur_source = cur_map["sourceName"];
        const std::string& st_app_id = st_map["appId"];
        const std::string& st_status = st_map["appStatus"];

        if (pending == "baseline") {
            if (!profile_provided || !has_prepared_ || rev != prepared_revision_ ||
                cur_session != prepared_session_ || cur_source != prepared_source_ ||
                st_app_id != prepared_app_id_ || st_status != prepared_app_status_) {
                return fail();
            }
            baseline_ = rev;
            baselined_ = true;
            send_line("state " + std::to_string(generation_) + " none " + std::to_string(rev) + " 1\n");
            return true;
        }

        if (pending == "return") {
            if (!native_ || !profile_provided || !qualified_active()) return fail();
            const bool moved_none = exit_moved_none(cur_source, cur_session);
            if (!exit_ack_ || !status_compatible(st_app_id) || !is_left_status(st_status) ||
                (!moved_none && !exit_rest(cur_source, cur_session))) {
                return retry_return();
            }
            return_current_session_ = cur_session;
            return_sent_ = true;
            has_return_revision_ = true;
            return_revision_ = rev;
            has_return_receipt_ = true;
            return_receipt_rule_ = moved_none ? "launcher" : "launcher-rest";
            return_receipt_source_ = cur_source;
            return_receipt_app_id_ = st_app_id;
            return_receipt_app_status_ = st_status;
            send_model("return", std::to_string(rev));
            return true;
        }

        if (pending == "self-return") {
            bool home = exit_requested_;
            if (!native_ || !self_returning_ || !allow_exit_ || !profile_provided || !qualified_active()) {
                return fail();
            }
            if (home) {
                if (!idle_apps_stopped || !home_left(cur_source, cur_session, st_app_id, st_status)) {
                    return fail();
                }
            } else {
                if (!idle_apps_stopped || !state_left(cur_source, cur_session, st_app_id, st_status)) {
                    return retry_self_return();
                }
            }
            return_current_session_ = cur_session;
            has_return_revision_ = true;
            return_revision_ = rev;
            has_return_receipt_ = true;
            return_receipt_rule_ = home ? "launcher-after-left" : "state";
            return_receipt_source_ = cur_source;
            return_receipt_app_id_ = st_app_id;
            return_receipt_app_status_ = st_status;
            pending_ = "self-return-commit";
            send_model("self-return", std::to_string(rev));
            return true;
        }

        // activation / exit / app-message
        bool active = current_.valid && current_.has_value && status_.valid && status_.has_value &&
                      current_.revision > baseline_ && status_.revision > baseline_ &&
                      cur_session == std::to_string(timestamp_) && source_matches(cur_source) &&
                      status_compatible(st_app_id) &&
                      (st_status == "started" || (is_airplay_route(route_) && st_status == "resumed")) &&
                      current_.session_id == cur_session && source_matches(current_.source_name) &&
                      status_compatible(status_.app_id) && status_.app_status == st_status;

        if (pending == "exit") {
            if (!active && allow_exit_ && native_ && profile_provided && idle_apps_stopped &&
                qualified_active() && home_left(cur_source, cur_session, st_app_id, st_status)) {
                self_returning_ = true;
                pending_ = "self-return";
                send_model("self-return-snapshot");
                return true;
            }
            if (!active || !native_ || !policy || !profile_provided) return fail();
            pending_ = "exit";
            has_exit_snapshot_ = true;
            exit_snapshot_revision_ = rev;
            submit_exit();
            return true;
        }

        if (pending == "app-message") {
            if (!active || !native_ || !profile_provided || !qualified_active() ||
                !has_active_app_request_ || !browser_apps_) {
                return fail();
            }
            picojson::array records;
            if (!read_ads_cache(browser_apps_->paths(), records)) return fail();
            std::string reply;
            if (!build_ads_reply(active_app_request_.obj, active_app_request_.vidaa_app_key, records, reply)) {
                return fail();
            }
            pending_ = "app-reply";
            ++app_sequence_;
            send_model("app-reply", std::to_string(app_sequence_) + " " + hex_encode(reply));
            return true;
        }

        // activation
        if (!active) {
            // Says which condition a launch that never confirms is stuck on (finding 151).
            const bool session_ok = cur_session == std::to_string(timestamp_);
            const bool fresh = current_.valid && status_.valid &&
                               current_.revision > baseline_ && status_.revision > baseline_;
            log_waiting(std::string("activation") + (session_ok ? "" : " session") + (fresh ? "" : " stale") +
                            (cur_source == source_name_ ? "" : " source") +
                            (status_compatible(st_app_id) ? "" : " app"),
                        cur_source, st_app_id, st_status);
        }
        activated_ = active;
        if (activated_) active_revision_ = rev;
        send_line("state " + std::to_string(generation_) + " " + (active ? route_ : std::string("none")) +
                  " " + std::to_string(rev) + " 1\n");
        return true;
    }

    Callbacks cb_;
    const BrowserApps* browser_apps_;
    bool allow_exit_;
    const bool qda_idle_profile_;
    std::set<std::string> bg_apps_;

    ResolvedApp catalog_app_;
    std::string route_;
    std::string app_id_;
    std::string source_name_;
    bool exit_requested_;
    bool native_;
    bool activated_;
    std::deque<QueuedAdsRequest> app_queue_;
    std::set<std::string> app_seen_;
    uint32_t app_sequence_;
    uint32_t generation_;
    uint32_t revision_;
    uint32_t baseline_;
    std::string pending_;
    uint64_t timestamp_;
    bool has_request_;
    uint32_t request_id_;
    bool admitted_;
    ModelCurrent current_;
    ModelStatus status_;
    bool submitted_;
    bool failed_;
    bool has_exit_request_;
    uint32_t exit_request_id_;
    ExitProfile exit_profile_;
    bool has_exit_snapshot_;
    uint32_t exit_snapshot_revision_;
    uint64_t exit_timestamp_;
    bool exit_ack_;
    bool exit_routed_;
    uint64_t exit_rest_ms_;
    int return_retries_;
    bool return_sent_;
    bool baselined_;
    bool has_active_app_request_;
    QueuedAdsRequest active_app_request_;
    bool has_prepared_;
    uint32_t prepared_revision_;
    std::string prepared_session_;
    std::string prepared_source_;
    std::string prepared_app_id_;
    std::string prepared_app_status_;
    bool has_continuation_;
    std::string continuation_session_;
    uint64_t continuation_timestamp_;
    std::string return_current_session_;
    bool has_return_revision_;
    uint32_t return_revision_;
    uint32_t drawing_generation_;
    std::set<std::string> previous_app_seen_;
    std::string exit_held_;
    bool exit_key_pending_;
    uint32_t source_generation_;
    uint32_t active_revision_;
    bool self_returning_;
    int self_return_retries_;
    bool settle_armed_;
    uint64_t settle_deadline_ms_;
    uint32_t settle_generation_;
    std::string settle_key_;
    uint64_t left_at_;
    std::set<std::string> wait_logged_;
    std::string row_stage_;
    std::map<std::string, std::string> idle_app_status_;
    bool has_return_receipt_;
    std::string return_receipt_rule_;
    std::string return_receipt_source_;
    std::string return_receipt_app_id_;
    std::string return_receipt_app_status_;
};

}  // namespace supervisor
}  // namespace alvidaa
