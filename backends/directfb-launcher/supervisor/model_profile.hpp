#pragma once

// Runtime model-profile loader for alvidaa-supervisor.
// Supports loading either a single staged model-profile.json file or a profile
// selected by ID from models.json, applying SoC/firmware-specific process paths,
// IPC transport preferences, and optional hash pins while failing closed on
// malformed profiles.

#include "app_profile.hpp"
#include "catalog.hpp"
#include "hex_json.hpp"
#include "process_guard.hpp"

#include <string>
#include <vector>

namespace alvidaa {
namespace supervisor {

struct ModelProfile {
    bool valid;
    std::string id;
    std::string status;
    std::string soc;
    std::string install_dir;
    std::string runtime_dir;
    std::string apps_dir;
    std::string launchers_dir;
    std::string ipc_queue;
    std::string model_rpc;
    std::string proc_name;
    std::string startgui_path;
    std::vector<std::string> stock_ui_exes;
    std::vector<std::string> lower_exes;
    uid_t ui_uid;
    uid_t webengine_config_uid;
    uid_t ads_uid;
    gid_t ads_gid;
    std::string secure_exec_path;
    std::string secure_exec_arg;
    std::string secure_exec_sha256;
    bool pin_secure_exec;
    bool skip_firmware_pins;
    std::string plex_profile_sha256;
    std::vector<FirmwarePin> browser_firmware_pins;
    std::string hotkey_config_path;

    // Optional path overrides (empty keeps defaults).
    std::string catalog_path;
    std::string config_index_path;
    std::string packages_path;
    std::string webengine_config_dir;
    std::string shadow_dir_1;
    std::string shadow_dir_2;
    std::string ads_cache_path;
    std::string channel_a_root;
    std::string ld_library_path;
    std::vector<std::string> extra_env;

    // Per-model behaviour switches; the defaults are the verified MTK9602 behaviour.
    bool restore_reboot;          // restoreStrategy "reboot" (default "in-place")
    std::string reboot_command;   // rebootCommand (default /sbin/reboot)
    int side_loaded_tiles;        // sideLoadedTiles "off" | "local"
    bool apm_arrow_keys;          // apmArrowKeys: arrows arrive only via APM KeyArrive
    bool stock_browser_handoff;   // stockBrowserHandoff: retain the vendor IME for app 16
    std::vector<std::string> resident_idle_status;  // residentIdleStatus "target:status"

    ModelProfile()
        : valid(false),
          ipc_queue("auto"),
          model_rpc("auto"),
          proc_name("hisenseUI"),
          ui_uid(311),
          webengine_config_uid(313),
          ads_uid(311),
          ads_gid(311),
          secure_exec_arg("hisenseUI"),
          pin_secure_exec(false),
          skip_firmware_pins(false),
          restore_reboot(false),
          reboot_command("/sbin/reboot"),
          side_loaded_tiles(kSideLoadedTilesOff),
          apm_arrow_keys(false),
          stock_browser_handoff(false) {}
};

inline bool is_safe_abs_path(const std::string& p, size_t max_len = 256) {
    if (p.empty() || p.size() > max_len || p[0] != '/') return false;
    for (size_t i = 0; i < p.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(p[i]);
        if (c < 0x20u || c > 0x7eu) return false;
    }
    if (p.find("/../") != std::string::npos ||
        (p.size() >= 3 && p.compare(p.size() - 3, 3, "/..") == 0)) {
        return false;
    }
    return true;
}

inline bool is_sha256_hex_string(const std::string& s) {
    if (s.size() != 64) return false;
    for (size_t i = 0; i < 64; ++i) {
        char c = s[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

inline bool parse_string_array_paths(const picojson::object& obj,
                                     const char* key,
                                     std::vector<std::string>& out,
                                     size_t max_items = 16) {
    picojson::object::const_iterator it = obj.find(key);
    if (it == obj.end()) return false;
    if (!it->second.is<picojson::array>()) return false;
    const picojson::array& arr = it->second.get<picojson::array>();
    if (arr.empty() || arr.size() > max_items) return false;
    out.clear();
    for (size_t i = 0; i < arr.size(); ++i) {
        if (!arr[i].is<std::string>()) return false;
        const std::string& s = arr[i].get<std::string>();
        if (!is_safe_abs_path(s)) return false;
        out.push_back(s);
    }
    return true;
}

inline bool is_safe_ld_library_path(const std::string& s) {
    if (s.empty() || s.size() > 2048) return false;
    size_t start = 0;
    size_t count = 0;
    while (start <= s.size()) {
        size_t colon = s.find(':', start);
        std::string part = (colon == std::string::npos) ? s.substr(start) : s.substr(start, colon - start);
        if (!is_safe_abs_path(part, 256)) return false;
        ++count;
        if (count > 32) return false;
        if (colon == std::string::npos) break;
        start = colon + 1;
    }
    return count > 0;
}

inline bool is_safe_extra_env_entry(const std::string& entry, std::string& key_out) {
    if (entry.empty() || entry.size() > 256) return false;
    size_t eq = entry.find('=');
    if (eq == std::string::npos || eq == 0 || eq > 64) return false;
    std::string key = entry.substr(0, eq);
    std::string val = entry.substr(eq + 1);
    if (val.size() > 192) return false;
    for (size_t i = 0; i < key.size(); ++i) {
        char c = key[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    if (key[0] >= '0' && key[0] <= '9') return false;
    // Reject loader/control env vars that must remain supervisor-controlled.
    if (key.compare(0, 3, "LD_") == 0 || key.compare(0, 8, "ALVIDAA_") == 0 ||
        key == "PATH" || key == "HOME" || key == "DB_HOME" || key == "IFS" ||
        key == "ENV" || key == "BASH_ENV" || key == "SHELL" || key == "TMPDIR" ||
        key == "GCONV_PATH" || key == "HOSTALIASES" || key == "LOCPATH" ||
        key == "MALLOC_TRACE" || key == "NLSPATH" || key == "RESOLV_HOST_CONF") {
        return false;
    }
    for (size_t i = 0; i < val.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(val[i]);
        if (c < 0x20u || c > 0x7eu) return false;
    }
    key_out = key;
    return true;
}

// "<target>:<status>": an app status the UI's idle check may treat as not owning
// the screen. Targets are the two apps the UI polls (browser, AirPlayBridge).
inline bool is_resident_idle_status(const std::string& entry) {
    size_t colon = entry.find(':');
    if (colon == std::string::npos) return false;
    const std::string target = entry.substr(0, colon), status = entry.substr(colon + 1);
    if (target != "browser" && target != "AirPlayBridge") return false;
    if (status.empty() || status.size() > 32 || status == "started") return false;
    for (size_t i = 0; i < status.size(); ++i) {
        char c = status[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_')) return false;
    }
    return true;
}

inline bool parse_model_profile_object(const picojson::object& o, ModelProfile& out, std::string& err) {
    ModelProfile p;
    if (!json_string(o, "id", p.id) || p.id.empty() || p.id.size() > 64) {
        err = "missing or invalid profile id";
        return false;
    }
    json_string(o, "status", p.status);
    json_string(o, "soc", p.soc);
    json_string(o, "installDir", p.install_dir);
    if (!p.install_dir.empty() && !is_safe_abs_path(p.install_dir)) {
        err = "invalid installDir";
        return false;
    }
    picojson::object::const_iterator rd_it = o.find("runtimeDir");
    if (rd_it != o.end()) {
        if (!rd_it->second.is<std::string>()) {
            err = "runtimeDir must be a string";
            return false;
        }
        p.runtime_dir = rd_it->second.get<std::string>();
        if (!p.runtime_dir.empty() && !is_safe_abs_path(p.runtime_dir)) {
            err = "invalid runtimeDir";
            return false;
        }
    }
    picojson::object::const_iterator ad_it = o.find("appsDir");
    if (ad_it != o.end()) {
        if (!ad_it->second.is<std::string>()) {
            err = "appsDir must be a string";
            return false;
        }
        p.apps_dir = ad_it->second.get<std::string>();
        if (!p.apps_dir.empty() && !is_safe_abs_path(p.apps_dir)) {
            err = "invalid appsDir";
            return false;
        }
    }
    picojson::object::const_iterator lnd_it = o.find("launchersDir");
    if (lnd_it != o.end()) {
        if (!lnd_it->second.is<std::string>()) {
            err = "launchersDir must be a string";
            return false;
        }
        p.launchers_dir = lnd_it->second.get<std::string>();
        if (!p.launchers_dir.empty() && !is_safe_abs_path(p.launchers_dir)) {
            err = "invalid launchersDir";
            return false;
        }
    }

    if (!json_string(o, "ipcQueue", p.ipc_queue)) p.ipc_queue = "auto";
    if (p.ipc_queue != "auto" && p.ipc_queue != "lmq" && p.ipc_queue != "kmq") {
        err = "unsupported ipcQueue";
        return false;
    }
    if (!json_string(o, "modelRpc", p.model_rpc)) p.model_rpc = "auto";
    if (p.model_rpc != "auto" && p.model_rpc != "lomodelrpc" && p.model_rpc != "kimodelrpc") {
        err = "unsupported modelRpc";
        return false;
    }
    if (!json_string(o, "procName", p.proc_name)) p.proc_name = "hisenseUI";
    if (p.proc_name != "hisenseUI" && p.proc_name != "SystemUI") {
        err = "unsupported procName";
        return false;
    }

    if (!json_string(o, "startguiPath", p.startgui_path) || !is_safe_abs_path(p.startgui_path)) {
        err = "missing or invalid startguiPath";
        return false;
    }
    if (!parse_string_array_paths(o, "stockUiExes", p.stock_ui_exes)) {
        err = "missing or invalid stockUiExes";
        return false;
    }
    if (!parse_string_array_paths(o, "lowerExes", p.lower_exes)) {
        err = "missing or invalid lowerExes";
        return false;
    }

    uint32_t u = 0;
    if (json_uint32(o, "uiUid", u)) p.ui_uid = static_cast<uid_t>(u);
    if (json_uint32(o, "webengineConfigUid", u)) p.webengine_config_uid = static_cast<uid_t>(u);
    if (json_uint32(o, "adsUid", u)) p.ads_uid = static_cast<uid_t>(u);
    if (json_uint32(o, "adsGid", u)) p.ads_gid = static_cast<gid_t>(u);

    if (!json_string(o, "secureExecPath", p.secure_exec_path) || !is_safe_abs_path(p.secure_exec_path)) {
        err = "missing or invalid secureExecPath";
        return false;
    }
    if (!json_string(o, "secureExecArg", p.secure_exec_arg) || p.secure_exec_arg.empty() ||
        p.secure_exec_arg.size() > 64) {
        p.secure_exec_arg = "hisenseUI";
    }
    json_string(o, "secureExecSha256", p.secure_exec_sha256);
    json_bool(o, "pinSecureExec", p.pin_secure_exec);
    if (p.pin_secure_exec && !is_sha256_hex_string(p.secure_exec_sha256)) {
        err = "pinSecureExec requires 64-hex secureExecSha256";
        return false;
    }

    json_bool(o, "skipFirmwarePins", p.skip_firmware_pins);
    json_string(o, "plexProfileSha256", p.plex_profile_sha256);
    if (!p.skip_firmware_pins && !is_sha256_hex_string(p.plex_profile_sha256)) {
        err = "firmware pinning requires 64-hex plexProfileSha256";
        return false;
    }

    picojson::object::const_iterator pins_it = o.find("browserFirmwarePins");
    if (pins_it != o.end()) {
        if (!pins_it->second.is<picojson::array>()) {
            err = "browserFirmwarePins must be an array";
            return false;
        }
        const picojson::array& arr = pins_it->second.get<picojson::array>();
        if (arr.size() > 32) {
            err = "too many browserFirmwarePins";
            return false;
        }
        for (size_t i = 0; i < arr.size(); ++i) {
            if (!arr[i].is<picojson::object>()) {
                err = "invalid browserFirmwarePins entry";
                return false;
            }
            const picojson::object& po = arr[i].get<picojson::object>();
            FirmwarePin pin;
            if (!json_string(po, "relPath", pin.rel_path) || !is_safe_abs_path(pin.rel_path) ||
                !json_string(po, "sha256", pin.sha256) || !is_sha256_hex_string(pin.sha256)) {
                err = "invalid browserFirmwarePins relPath or sha256";
                return false;
            }
            p.browser_firmware_pins.push_back(pin);
        }
    }
    if (!p.skip_firmware_pins && p.browser_firmware_pins.empty()) {
        err = "firmware pinning requires non-empty browserFirmwarePins";
        return false;
    }

    json_string(o, "hotkeyConfigPath", p.hotkey_config_path);
    if (!p.hotkey_config_path.empty() && p.hotkey_config_path != "auto" &&
        !is_safe_abs_path(p.hotkey_config_path)) {
        err = "invalid hotkeyConfigPath";
        return false;
    }

    picojson::object::const_iterator ap_it = o.find("appPaths");
    if (ap_it != o.end()) {
        if (!ap_it->second.is<picojson::object>()) {
            err = "appPaths must be an object";
            return false;
        }
        const picojson::object& ap = ap_it->second.get<picojson::object>();
        struct PathField { const char* key; std::string* dst; };
        PathField fields[] = {
            {"catalogPath", &p.catalog_path},
            {"configIndexPath", &p.config_index_path},
            {"packagesPath", &p.packages_path},
            {"webengineConfigDir", &p.webengine_config_dir},
            {"shadowDir1", &p.shadow_dir_1},
            {"shadowDir2", &p.shadow_dir_2},
            {"adsCachePath", &p.ads_cache_path},
            {"channelARoot", &p.channel_a_root},
        };
        for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
            if (json_string(ap, fields[i].key, *fields[i].dst)) {
                if (!is_safe_abs_path(*fields[i].dst)) {
                    err = std::string("invalid appPaths.") + fields[i].key;
                    return false;
                }
            }
        }
    }

    picojson::object::const_iterator ld_it = o.find("ldLibraryPath");
    if (ld_it != o.end()) {
        if (!ld_it->second.is<std::string>()) {
            err = "ldLibraryPath must be a string";
            return false;
        }
        p.ld_library_path = ld_it->second.get<std::string>();
        if (!p.ld_library_path.empty() && !is_safe_ld_library_path(p.ld_library_path)) {
            err = "invalid ldLibraryPath";
            return false;
        }
    }

    picojson::object::const_iterator env_it = o.find("extraEnv");
    if (env_it != o.end()) {
        if (!env_it->second.is<picojson::array>()) {
            err = "extraEnv must be an array";
            return false;
        }
        const picojson::array& arr = env_it->second.get<picojson::array>();
        if (arr.size() > 16) {
            err = "too many extraEnv entries";
            return false;
        }
        std::vector<std::string> seen_keys;
        for (size_t i = 0; i < arr.size(); ++i) {
            if (!arr[i].is<std::string>()) {
                err = "extraEnv entry must be a string";
                return false;
            }
            const std::string& entry = arr[i].get<std::string>();
            std::string key;
            if (!is_safe_extra_env_entry(entry, key)) {
                err = "unsafe or invalid extraEnv entry";
                return false;
            }
            for (size_t j = 0; j < seen_keys.size(); ++j) {
                if (seen_keys[j] == key) {
                    err = "duplicate extraEnv key: " + key;
                    return false;
                }
            }
            seen_keys.push_back(key);
            p.extra_env.push_back(entry);
        }
    }

    picojson::object::const_iterator rs_it = o.find("restoreStrategy");
    if (rs_it != o.end()) {
        if (!rs_it->second.is<std::string>() ||
            (rs_it->second.get<std::string>() != "in-place" && rs_it->second.get<std::string>() != "reboot")) {
            err = "restoreStrategy must be \"in-place\" or \"reboot\"";
            return false;
        }
        p.restore_reboot = rs_it->second.get<std::string>() == "reboot";
        if (p.restore_reboot && p.id == "mtk9602-hisenseui") {
            err = "mtk9602-hisenseui requires in-place restore";
            return false;
        }
    }
    picojson::object::const_iterator rc_it = o.find("rebootCommand");
    if (rc_it != o.end()) {
        if (!rc_it->second.is<std::string>() || !is_safe_abs_path(rc_it->second.get<std::string>())) {
            err = "invalid rebootCommand";
            return false;
        }
        p.reboot_command = rc_it->second.get<std::string>();
    }
    picojson::object::const_iterator tiles_it = o.find("sideLoadedTiles");
    if (tiles_it != o.end() &&
        (!tiles_it->second.is<std::string>() ||
         !parse_side_loaded_tile_policy(tiles_it->second.get<std::string>(), p.side_loaded_tiles))) {
        err = "sideLoadedTiles must be \"off\" or \"local\"";
        return false;
    }
    picojson::object::const_iterator arrows_it = o.find("apmArrowKeys");
    if (arrows_it != o.end()) {
        if (!arrows_it->second.is<bool>()) {
            err = "apmArrowKeys must be a boolean";
            return false;
        }
        p.apm_arrow_keys = arrows_it->second.get<bool>();
    }
    picojson::object::const_iterator browser_it = o.find("stockBrowserHandoff");
    if (browser_it != o.end()) {
        if (!browser_it->second.is<bool>() || (browser_it->second.get<bool>() && p.restore_reboot)) {
            err = "stockBrowserHandoff must be a boolean and requires in-place restore";
            return false;
        }
        p.stock_browser_handoff = browser_it->second.get<bool>();
    }
    picojson::object::const_iterator idle_it = o.find("residentIdleStatus");
    if (idle_it != o.end()) {
        if (!idle_it->second.is<picojson::array>() || idle_it->second.get<picojson::array>().size() > 4) {
            err = "residentIdleStatus must be an array of at most 4 entries";
            return false;
        }
        const picojson::array& arr = idle_it->second.get<picojson::array>();
        for (size_t i = 0; i < arr.size(); ++i) {
            if (!arr[i].is<std::string>() || !is_resident_idle_status(arr[i].get<std::string>())) {
                err = "invalid residentIdleStatus entry";
                return false;
            }
            p.resident_idle_status.push_back(arr[i].get<std::string>());
        }
    }

    p.valid = true;
    out = p;
    return true;
}

inline bool load_model_profile_file(const std::string& path,
                                    const std::string& requested_id,
                                    ModelProfile& out,
                                    std::string& err) {
    FileReadPolicy policy;
    policy.max_bytes = 262144;
    policy.forbidden_mode_bits = 0002;
    policy.require_utf8 = true;
    std::string raw;
    if (!read_file_checked(path, policy, raw)) {
        err = "cannot read model profile file";
        return false;
    }
    picojson::value v;
    if (!parse_json(raw, v) || !v.is<picojson::object>()) {
        err = "invalid model profile JSON";
        return false;
    }
    const picojson::object& root = v.get<picojson::object>();
    picojson::object::const_iterator profiles_it = root.find("profiles");
    if (profiles_it != root.end() && profiles_it->second.is<picojson::array>()) {
        std::string target = requested_id;
        if (target.empty()) json_string(root, "defaultProfile", target);
        if (target.empty()) {
            err = "models catalog requires --profile-id or defaultProfile";
            return false;
        }
        const picojson::array& arr = profiles_it->second.get<picojson::array>();
        for (size_t i = 0; i < arr.size(); ++i) {
            if (!arr[i].is<picojson::object>()) continue;
            const picojson::object& po = arr[i].get<picojson::object>();
            std::string pid;
            if (json_string(po, "id", pid) && pid == target) {
                return parse_model_profile_object(po, out, err);
            }
        }
        err = "profile id not found: " + target;
        return false;
    }
    // Single staged model-profile.json
    if (!parse_model_profile_object(root, out, err)) return false;
    if (!requested_id.empty() && out.id != requested_id) {
        err = "staged profile id mismatch";
        out = ModelProfile();
        return false;
    }
    return true;
}

inline void apply_model_profile(const ModelProfile& p,
                                GuardConfig& guard,
                                AppPaths& app_paths,
                                CatalogPaths& catalog_paths) {
    if (!p.valid) return;
    guard.startgui_path = p.startgui_path;
    if (!p.runtime_dir.empty()) guard.runtime_dir = p.runtime_dir;
    guard.stock_ui_exes = p.stock_ui_exes;
    if (!p.stock_ui_exes.empty()) guard.hisense_ui_exe = p.stock_ui_exes[0];
    guard.lower_exes = p.lower_exes;
    guard.ui_uid = p.ui_uid;
    guard.secure_exec_path = p.secure_exec_path;
    guard.secure_exec_arg = p.secure_exec_arg;
    guard.secure_exec_sha256 = p.secure_exec_sha256;
    guard.pin_secure_exec = p.pin_secure_exec;
    guard.restore_reboot = p.restore_reboot;
    guard.reboot_command = p.reboot_command;
    app_paths.side_loaded_tiles = p.side_loaded_tiles;
    app_paths.installed_apps_alt_owner = (p.id == "mtk9655-systemui" || p.proc_name == "SystemUI");

    app_paths.webengine_config_uid = p.webengine_config_uid;
    app_paths.ads_uid = p.ads_uid;
    app_paths.ads_gid = p.ads_gid;
    app_paths.skip_firmware_pins = p.skip_firmware_pins;
    app_paths.plex_profile_sha256 = p.plex_profile_sha256;
    app_paths.browser_firmware_pins = p.browser_firmware_pins;
    if (!p.catalog_path.empty()) {
        app_paths.catalog_path = p.catalog_path;
        catalog_paths.cloud_path = p.catalog_path;
    }
    if (!p.config_index_path.empty()) app_paths.config_index_path = p.config_index_path;
    if (!p.packages_path.empty()) app_paths.packages_path = p.packages_path;
    if (!p.webengine_config_dir.empty()) app_paths.webengine_config_dir = p.webengine_config_dir;
    if (!p.shadow_dir_1.empty()) app_paths.shadow_dir_1 = p.shadow_dir_1;
    if (!p.shadow_dir_2.empty()) app_paths.shadow_dir_2 = p.shadow_dir_2;
    if (!p.ads_cache_path.empty()) app_paths.ads_cache_path = p.ads_cache_path;
    if (!p.channel_a_root.empty()) app_paths.channel_a_root = p.channel_a_root;
}

}  // namespace supervisor
}  // namespace alvidaa
