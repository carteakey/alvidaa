#pragma once

// C++11 port of native_app_profile.cjs, native_plex_profile.cjs, and
// native_app_message.cjs for the standalone on-TV DirectFB launcher supervisor.

#include "hex_json.hpp"
#include "sha256.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace alvidaa {
namespace supervisor {

struct NativeFamily {
    const char* source_name;
    bool record_url;
};

inline bool is_valid_engine_store_type(int store_type) {
    switch (store_type) {
        case 93: case 95: case 97: case 98:
        case 99: case 100: case 101: case 102:
            return true;
        default:
            return false;
    }
}

inline bool is_non_browser_id(const std::string& id) {
    static const char* const kNonBrowser[] = {
        "1", "2", "3", "4", "16", "38", "188", "190", "193",
        "2105", "2359", "165", "364", "365", "370", "44", "34",
        "206", "369", "1724", "391"
    };
    for (size_t i = 0; i < sizeof(kNonBrowser) / sizeof(kNonBrowser[0]); ++i) {
        if (id == kNonBrowser[i]) return true;
    }
    return false;
}

// The vendor standalone web browser (TV Browser, appId 16). is_valid_engine_store_type(100)
// is already true, but it is in is_non_browser_id, its catalogue url is the token "browser"
// (not https), and it is listed as a package -- so the default browser path rejects it in
// four places. A narrow exception admits exactly this app so the launcher issues the same
// storeType-100 launchapp the stock UI uses to open Chromium.
inline bool is_browser_app_id(const std::string& id) { return id == "16"; }

// AccuWeather (15): the catalogue url is the token "accuweather"; stock apc-service
// expands it to this hosted page and launches it as an ordinary storeType-99 web app.
// Stock also appends the TV's MAC address and feature/region codes; the page treats
// them as optional, so they are left out. The app config is the one its catalogue row
// links to (downloaded by stock, so not in /opt/webengine/configs), fixed here so a
// launch does not depend on a file the stock UI can rewrite.
inline bool is_weather_app_id(const std::string& id) { return id == "15"; }
static const char kWeatherToken[] = "accuweather";
static const char kWeatherUrl[] =
    "https://tvmodules-vidaa.vidaahub.com/AccuWeather/V1.0/index-accu-weather.html"
    "?storeType=opera&dpi=1080p&verify=true&tvVersion=8.0&webappLogo=false&startMethod="
    "&hotelMode=0&lmtinstall=true&isVidaa=true&screenMagnification=0&appName=accuweather_webapp";
static const char kWeatherConfig[] =
    "{\"ConfigVersion\":2,\"OpenType\":\"web\",\"OpenMode\":\"1080P\",\"Resolution\":\"1080\",\"NeedDownload\":true,"
    "\"Preferences\":{\"mainWindow\":{\"service_worker_enabled\":\"true\"}},"
    "\"Portals\":[{\"Id\":\"main\",\"StartCfg\":{\"SupportedPeripherals\":[\"pointing_remote\"]}}],"
    "\"Permissions\":{\"APPMessage\":{\"appControl\":[\"startLocalApp\",\"startThirdApp\",\"openVidaaPlus\",\"updateAppState\"]},"
    "\"Service\":{\"AppManager\":[\"*\"],\"Signature\":[\"*\"],\"LogReport\":[\"*\"],"
    "\"Account\":[\"getCustomerID\",\"getRoleID\"]}}}";

inline const NativeFamily* lookup_native_family(const std::string& app_id) {
    static const struct Entry {
        const char* id;
        NativeFamily family;
    } kFamilies[] = {
        {"1", {"netflix", false}},
        {"2", {"amazon", true}},
        {"3", {"youtube", false}},
        {"38", {"youtube_kids", true}},
        {"193", {"youtube_tv", true}},
        {"2105", {"freevee", true}},
    };
    for (size_t i = 0; i < sizeof(kFamilies) / sizeof(kFamilies[0]); ++i) {
        if (app_id == kFamilies[i].id) return &kFamilies[i].family;
    }
    return nullptr;
}

inline bool is_native_family_status_id(const std::string& app_id) {
    static const char* const kIds[] = {"1", "2", "3", "38", "193", "2105"};
    static const char* const kSources[] = {"netflix", "amazon", "youtube", "youtube_kids", "youtube_tv", "freevee"};
    std::string lower = app_id;
    for (size_t i = 0; i < lower.size(); ++i) {
        if (lower[i] >= 'A' && lower[i] <= 'Z') lower[i] = static_cast<char>(lower[i] - 'A' + 'a');
    }
    for (size_t i = 0; i < 6; ++i) {
        if (app_id == kIds[i] || lower == kSources[i]) return true;
    }
    return false;
}

inline bool is_catalog_app_id(const std::string& app_id) {
    return is_decimal_digits(app_id, 1, 16, false) && app_id != "42" && !is_non_browser_id(app_id);
}

inline bool is_valid_https_url(const std::string& url) {
    if (url.size() <= 8 || url.size() > 2048) return false;
    if (url.compare(0, 8, "https://") != 0) return false;
    for (size_t i = 8; i < url.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(url[i]);
        if (c < 0x21u || c > 0x7eu) return false;
    }
    return true;
}

inline bool is_printable_ascii(const std::string& s, size_t max_len) {
    if (s.size() > max_len) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x20u || c > 0x7eu) return false;
    }
    return true;
}

inline bool is_zero_flag(const picojson::value& v) {
    if (v.is<double>()) return v.get<double>() == 0.0;
    if (v.is<std::string>()) return v.get<std::string>() == "0";
    return false;
}

inline bool is_valid_app_label(const std::string& v) {
    if (v.empty() || v.size() > 240) return false;
    if (!is_valid_utf8(v)) return false;
    for (size_t i = 0; i < v.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(v[i]);
        if (c < 0x20u || c == 0x7fu) return false;
    }
    return true;
}

// Side-loaded web tiles: rows that users add to /APPS/websdk/Appinfo.json with a
// non-numeric Id, a Title and a file:/// or http(s):// URL, and no AllAppsData
// entry or webengine config (rtype-cpu, MTK9655). Appinfo.json is writable by the
// stock UI's user, and a tile makes the TV browser open its URL, so the profile
// chooses what a tile may open ("sideLoadedTiles"):
//   off      - tiles are not listed or launched (default; no profile sets less);
//   local    - file:/// pages, and http(s) to loopback, RFC 1918 or link-local IPv4
//              literals or "localhost" only; no DNS names, so no open web.
// Any other value makes the profile invalid.
// A tile is known everywhere (catalogue, UI selection, broker route, launch payload
// id, app-status match) as "tile_" + its Appinfo Id: never numeric, so it cannot
// collide with a store id, a native family or a system app id such as "launcher".
enum SideLoadedTilePolicy { kSideLoadedTilesOff = 0, kSideLoadedTilesLocal = 1 };
static const size_t kMaxSideLoadedTiles = 32;
static const int kSideLoadedTileStoreType = 99;  // engine "store", 1080P: what every tile was tested with

inline bool parse_side_loaded_tile_policy(const std::string& name, int& out) {
    if (name == "off") out = kSideLoadedTilesOff;
    else if (name == "local") out = kSideLoadedTilesLocal;
    else return false;
    return true;
}

inline bool is_side_loaded_tile_appinfo_id(const std::string& id) {
    if (id.empty() || id.size() > 48 || is_decimal_digits(id, 1, 48, true)) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        char c = id[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

inline bool is_side_loaded_tile_id(const std::string& id) {
    return id.compare(0, 5, "tile_") == 0 && is_side_loaded_tile_appinfo_id(id.substr(5));
}

// Dotted-quad IPv4 literal (no leading zeros) in 127/8, 10/8, 172.16/12, 192.168/16, 169.254/16.
inline bool is_lan_or_loopback_ipv4(const std::string& host) {
    unsigned parts[4] = {0, 0, 0, 0};
    size_t pos = 0;
    for (int i = 0; i < 4; ++i) {
        size_t end = host.find('.', pos);
        if (i == 3) end = host.size();
        if (end == std::string::npos || end == pos || end - pos > 3) return false;
        std::string part = host.substr(pos, end - pos);
        if (!is_decimal_digits(part, 1, 3, part.size() == 1)) return false;
        parts[i] = static_cast<unsigned>(std::atoi(part.c_str()));
        if (parts[i] > 255) return false;
        pos = end + 1;
    }
    return parts[0] == 127 || parts[0] == 10 || (parts[0] == 172 && parts[1] >= 16 && parts[1] <= 31) ||
           (parts[0] == 192 && parts[1] == 168) || (parts[0] == 169 && parts[1] == 254);
}

inline bool side_loaded_tile_url_allowed(const std::string& url, int policy) {
    if (policy == kSideLoadedTilesOff || url.size() <= 8 || url.size() > 2048) return false;
    for (size_t i = 0; i < url.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(url[i]);
        if (c < 0x21u || c > 0x7eu) return false;
    }
    if (url.compare(0, 8, "file:///") == 0) return true;
    size_t authority_start = 0;
    if (url.compare(0, 7, "http://") == 0) authority_start = 7;
    else if (url.compare(0, 8, "https://") == 0) authority_start = 8;
    else return false;
    size_t authority_end = url.find_first_of("/?#", authority_start);
    if (authority_end == std::string::npos) authority_end = url.size();
    const std::string authority = url.substr(authority_start, authority_end - authority_start);
    if (authority.empty() || authority.find('@') != std::string::npos) return false;
    if (authority[0] == '[') return false;  // IPv6 literal
    std::string host = authority;
    size_t colon = authority.find(':');
    if (colon != std::string::npos) {
        host = authority.substr(0, colon);
        const std::string port = authority.substr(colon + 1);
        if (!is_decimal_digits(port, 1, 5, false) || std::atoi(port.c_str()) > 65535) return false;
    }
    if (host.empty()) return false;
    for (size_t i = 0; i < host.size(); ++i) {
        char c = host[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '-';
        if (!ok) return false;
    }
    return host == "localhost" || is_lan_or_loopback_ipv4(host);
}

struct SideLoadedTile {
    std::string id;  // "tile_" + Appinfo Id
    std::string title;
    std::string url;
};

// Accepted tiles of Appinfo.json's AppInfo array, in file order. Rows with a numeric Id
// are store apps and are left to the catalogue. Returns how many tile rows were refused
// (bad Id/Title/URL, URL outside the policy, duplicate Id, over the cap).
inline size_t parse_side_loaded_tiles(const picojson::value& installed, int policy,
                                      std::vector<SideLoadedTile>& out) {
    out.clear();
    if (policy == kSideLoadedTilesOff || !installed.is<picojson::object>()) return 0;
    const picojson::object& o = installed.get<picojson::object>();
    picojson::object::const_iterator a = o.find("AppInfo");
    if (a == o.end() || !a->second.is<picojson::array>()) return 0;
    const picojson::array& rows = a->second.get<picojson::array>();
    std::vector<SideLoadedTile> candidates;
    std::map<std::string, size_t> id_count;
    size_t refused = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (!rows[i].is<picojson::object>()) continue;
        const picojson::object& r = rows[i].get<picojson::object>();
        picojson::object::const_iterator id_it = r.find("Id");
        if (id_it == r.end() || !id_it->second.is<std::string>()) continue;
        const std::string& raw_id = id_it->second.get<std::string>();
        if (raw_id == "vidaa-home" || is_decimal_digits(raw_id, 1, 16, true)) continue;
        SideLoadedTile tile;
        if (!is_side_loaded_tile_appinfo_id(raw_id) || !json_string(r, "Title", tile.title) ||
            !is_valid_app_label(tile.title) || !json_string(r, "URL", tile.url) ||
            !side_loaded_tile_url_allowed(tile.url, policy)) {
            ++refused;
            continue;
        }
        tile.id = "tile_" + raw_id;
        ++id_count[tile.id];
        candidates.push_back(tile);
    }
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (id_count[candidates[i].id] != 1 || out.size() >= kMaxSideLoadedTiles) {
            ++refused;
            continue;
        }
        out.push_back(candidates[i]);
    }
    return refused;
}

struct ResolvedApp {
    bool valid;
    bool is_native;
    bool is_side_loaded;
    bool is_browser_shell;
    bool is_weather;
    std::string app_id;
    std::string source_name;
    std::string url;
    int store_type;
    std::string config;
    bool is_game_app;

    ResolvedApp()
        : valid(false), is_native(false), is_side_loaded(false), is_browser_shell(false),
          is_weather(false), store_type(0), is_game_app(false) {}
};

inline ResolvedApp resolve_browser_launch_fields(const picojson::value& catalogue,
                                                 const picojson::value& index,
                                                 const picojson::value& packages,
                                                 const std::string& app_id) {
    ResolvedApp out;
    const bool browser_app = is_browser_app_id(app_id);
    if (!browser_app && !is_catalog_app_id(app_id)) return out;
    if (!catalogue.is<picojson::object>() || !index.is<picojson::array>() || !packages.is<picojson::array>()) return out;
    const picojson::object& cat_obj = catalogue.get<picojson::object>();
    picojson::object::const_iterator cols_it = cat_obj.find("columns");
    if (cols_it == cat_obj.end() || !cols_it->second.is<picojson::array>()) return out;
    const picojson::array& cols = cols_it->second.get<picojson::array>();
    if (cols.empty() || !cols[0].is<picojson::object>()) return out;
    const picojson::object& col0 = cols[0].get<picojson::object>();
    picojson::object::const_iterator tiles_it = col0.find("tiles");
    if (tiles_it == col0.end() || !tiles_it->second.is<picojson::array>()) return out;
    const picojson::array& tiles = tiles_it->second.get<picojson::array>();

    const picojson::object* matched_app = nullptr;
    size_t match_count = 0;
    for (size_t i = 0; i < tiles.size(); ++i) {
        if (!tiles[i].is<picojson::object>()) continue;
        const picojson::object& t = tiles[i].get<picojson::object>();
        picojson::object::const_iterator ai = t.find("appInfo");
        if (ai == t.end() || !ai->second.is<picojson::object>()) continue;
        const picojson::object& info = ai->second.get<picojson::object>();
        picojson::object::const_iterator uid = info.find("unifiedAppName");
        if (uid == info.end()) continue;
        if (json_stringify_id(uid->second) == app_id) {
            matched_app = &info;
            ++match_count;
        }
    }
    if (match_count != 1 || matched_app == nullptr) return out;

    std::string url;
    if (!json_string(*matched_app, "url", url)) return out;
    const bool browser_shell = browser_app && (url == "browser");
    const bool weather = is_weather_app_id(app_id) && url == kWeatherToken;
    if (weather) url = kWeatherUrl;
    if (!browser_shell && !is_valid_https_url(url)) return out;
    picojson::object::const_iterator om = matched_app->find("openMode");
    if (om == matched_app->end()) return out;
    std::string om_str = json_stringify_id(om->second);
    uint64_t om_val = 0;
    if (!is_decimal_digits(om_str, 1, 4, false) || !parse_u64_strict(om_str, om_val)) return out;
    int store_type = static_cast<int>(om_val);
    if (!is_valid_engine_store_type(store_type)) return out;
    if (browser_shell && store_type != 100) return out;
    if (weather && store_type != 99) return out;

    picojson::object::const_iterator pkg_it = matched_app->find("packaged");
    picojson::object::const_iterator cfg_it = matched_app->find("configUrlDownload");
    if (pkg_it == matched_app->end() || !is_zero_flag(pkg_it->second)) return out;
    if (!weather && (cfg_it == matched_app->end() || !is_zero_flag(cfg_it->second))) return out;

    const picojson::array& idx_arr = index.get<picojson::array>();
    for (size_t i = 0; !weather && i < idx_arr.size(); ++i) {
        if (!idx_arr[i].is<picojson::object>()) return out;
        const picojson::object& row = idx_arr[i].get<picojson::object>();
        picojson::object::const_iterator it = row.find("appId");
        if (it != row.end() && json_stringify_id(it->second) == app_id) return out;
    }
    if (!browser_shell) {
        const picojson::array& pkg_arr = packages.get<picojson::array>();
        for (size_t i = 0; i < pkg_arr.size(); ++i) {
            if (!pkg_arr[i].is<picojson::object>()) return out;
            const picojson::object& row = pkg_arr[i].get<picojson::object>();
            picojson::object::const_iterator it = row.find("AppId");
            if (it != row.end() && json_stringify_id(it->second) == app_id) return out;
        }
    }

    out.valid = true;
    out.is_native = false;
    out.is_browser_shell = browser_shell;
    out.is_weather = weather;
    out.app_id = app_id;
    out.source_name = "browser";
    out.url = url;
    out.store_type = store_type;
    return out;
}

inline ResolvedApp resolve_native_launch_fields(const picojson::value& catalogue,
                                                const std::string& app_id) {
    ResolvedApp out;
    const NativeFamily* family = lookup_native_family(app_id);
    if (!family || !catalogue.is<picojson::object>()) return out;
    const picojson::object& cat_obj = catalogue.get<picojson::object>();
    picojson::object::const_iterator cols_it = cat_obj.find("columns");
    if (cols_it == cat_obj.end() || !cols_it->second.is<picojson::array>()) return out;
    const picojson::array& cols = cols_it->second.get<picojson::array>();
    if (cols.empty() || !cols[0].is<picojson::object>()) return out;
    const picojson::object& col0 = cols[0].get<picojson::object>();
    picojson::object::const_iterator tiles_it = col0.find("tiles");
    if (tiles_it == col0.end() || !tiles_it->second.is<picojson::array>()) return out;
    const picojson::array& tiles = tiles_it->second.get<picojson::array>();

    const picojson::object* matched_app = nullptr;
    size_t match_count = 0;
    for (size_t i = 0; i < tiles.size(); ++i) {
        if (!tiles[i].is<picojson::object>()) continue;
        const picojson::object& t = tiles[i].get<picojson::object>();
        picojson::object::const_iterator ai = t.find("appInfo");
        if (ai == t.end() || !ai->second.is<picojson::object>()) continue;
        const picojson::object& info = ai->second.get<picojson::object>();
        picojson::object::const_iterator uid = info.find("unifiedAppName");
        if (uid == info.end()) continue;
        if (json_stringify_id(uid->second) == app_id) {
            matched_app = &info;
            ++match_count;
        }
    }
    if (match_count != 1 || matched_app == nullptr) return out;

    std::string url;
    if (family->record_url) {
        picojson::object::const_iterator u = matched_app->find("url");
        if (u != matched_app->end() && !u->second.is<picojson::null>()) {
            if (!u->second.is<std::string>()) return out;
            url = u->second.get<std::string>();
            if (!is_printable_ascii(url, 2048)) return out;
        }
    }

    out.valid = true;
    out.is_native = true;
    out.app_id = app_id;
    out.source_name = family->source_name;
    out.url = url;
    return out;
}

// Owner of /APPS/websdk/Appinfo.json: 314:713 on MTK9602; SystemUI (311) rewrites
// it at boot on MTK9655, so it is 311:713 there (rtype-cpu).
static const uid_t kInstalledAppsUid = 314;
static const uid_t kInstalledAppsAltUid = 311;
static const gid_t kInstalledAppsGid = 713;

struct FirmwarePin {
    std::string rel_path;
    std::string sha256;
};

struct AppPaths {
    std::string catalog_path;
    std::string config_index_path;
    std::string packages_path;
    std::string webengine_config_dir;
    std::string shadow_dir_1;
    std::string shadow_dir_2;
    std::string ads_cache_path;
    std::string channel_a_root;
    std::string installed_apps_path;
    bool installed_apps_alt_owner;
    int side_loaded_tiles;
    uid_t webengine_config_uid;
    uid_t ads_uid;
    gid_t ads_gid;
    std::string plex_profile_sha256;
    std::vector<FirmwarePin> browser_firmware_pins;
    bool enforce_ownership;
    bool skip_firmware_pins;

    AppPaths()
        : catalog_path("/APPS/hisenseUI_applications/UI/launcher/AllAppsData"),
          config_index_path("/APPS/hisenseUI_shared_data/appconfig/appconfig_index.json"),
          packages_path("/APPS/pkgs/appinfo.json"),
          webengine_config_dir("/opt/webengine/configs"),
          shadow_dir_1("/APPS/hisenseUI_shared_data/appconfig"),
          shadow_dir_2("/APPS/phoenix_common/configs"),
          ads_cache_path("/APPS/hisenseUI_applications/UI/vidaaAdsClientID"),
          channel_a_root("/APPS/channelA"),
          installed_apps_path("/APPS/websdk/Appinfo.json"),
          installed_apps_alt_owner(false),
          side_loaded_tiles(kSideLoadedTilesOff),
          webengine_config_uid(313),
          ads_uid(311),
          ads_gid(311),
          plex_profile_sha256("b8eaf4c0b434efd188f35fec8ab9c743b6a3c2f9ea9bc7a45901e0e41452b085"),
          enforce_ownership(true),
          skip_firmware_pins(false) {
        static const struct DefaultPin {
            const char* rel_path;
            const char* sha256;
        } kDefaultPins[] = {
            {"/hisenseUI/static/js/537.js", "a32da977444d521a7b4c81ea1fac0a5c859468d6db059d26f755d4c5549e1e48"},
            {"/hisenseUI/static/js/sdk.js", "7d4ffed168b771ef7c9705825e5c9ad9ae2278907a36b2d52e75ad80f8f348a7"},
            {"/system-ui/apps/apc-service/js/app.js", "b05166c3dc8a5b86e53963bd6767b3ffa083179c0c1fbe0fde30211c518e72ae"},
            {"/system-ui/apps/coretv-service/js/app.js", "a3b07d542745a80d362f1880ca8182a86c0945ea4fc7a2004d10b68ed4b1f862"},
            {"/operation-ui/apps/app-service/js/app.js", "30ea3242fef4fe087a3c09cf20646279ac2755a5f06004d34e43f6a1b071d5f6"},
            {"/operation-ui/apps/ads/js/app.js", "4f8657d78a13958c75504bafc69a707738ca2ba89278b0da7f4b7bb0a9851cce"},
        };
        for (size_t i = 0; i < sizeof(kDefaultPins) / sizeof(kDefaultPins[0]); ++i) {
            FirmwarePin pin;
            pin.rel_path = kDefaultPins[i].rel_path;
            pin.sha256 = kDefaultPins[i].sha256;
            browser_firmware_pins.push_back(pin);
        }
    }

    std::string config_path(const std::string& app_id) const {
        return webengine_config_dir + "/" + app_id + "_config.json";
    }
};

class BrowserApps {
public:
    explicit BrowserApps(const AppPaths& paths = AppPaths()) : paths_(paths) {}

    const AppPaths& paths() const { return paths_; }

    ResolvedApp resolve(const std::string& app_id) const {
        if (is_side_loaded_tile_id(app_id)) return resolve_side_loaded_tile(app_id);
        picojson::value catalogue;
        if (!read_json_file(paths_.catalog_path, catalogue)) return ResolvedApp();
        if (lookup_native_family(app_id) != nullptr) {
            return resolve_native_launch_fields(catalogue, app_id);
        }
        if (!is_catalog_app_id(app_id) && !is_browser_app_id(app_id)) return ResolvedApp();
        picojson::value index, packages;
        if (!read_json_file(paths_.config_index_path, index)) return ResolvedApp();
        if (!read_json_file(paths_.packages_path, packages)) return ResolvedApp();
        ResolvedApp fields = resolve_browser_launch_fields(catalogue, index, packages, app_id);
        return eligible(fields) ? fields : ResolvedApp();
    }

    std::set<std::string> launchable(const picojson::value& catalogue) const {
        std::set<std::string> out;
        picojson::value index, packages;
        if (!read_json_file(paths_.config_index_path, index)) return out;
        if (!read_json_file(paths_.packages_path, packages)) return out;
        if (!catalogue.is<picojson::object>()) return out;
        const picojson::object& cat_obj = catalogue.get<picojson::object>();
        picojson::object::const_iterator cols_it = cat_obj.find("columns");
        if (cols_it == cat_obj.end() || !cols_it->second.is<picojson::array>()) return out;
        const picojson::array& cols = cols_it->second.get<picojson::array>();
        if (cols.empty() || !cols[0].is<picojson::object>()) return out;
        const picojson::object& col0 = cols[0].get<picojson::object>();
        picojson::object::const_iterator tiles_it = col0.find("tiles");
        if (tiles_it == col0.end() || !tiles_it->second.is<picojson::array>()) return out;
        const picojson::array& tiles = tiles_it->second.get<picojson::array>();
        for (size_t i = 0; i < tiles.size(); ++i) {
            if (!tiles[i].is<picojson::object>()) continue;
            const picojson::object& t = tiles[i].get<picojson::object>();
            picojson::object::const_iterator ai = t.find("appInfo");
            if (ai == t.end() || !ai->second.is<picojson::object>()) continue;
            const picojson::object& info = ai->second.get<picojson::object>();
            picojson::object::const_iterator uid = info.find("unifiedAppName");
            if (uid == info.end()) continue;
            std::string app_id = json_stringify_id(uid->second);
            if (app_id.empty()) continue;
            if (resolve_native_launch_fields(catalogue, app_id).valid ||
                eligible(resolve_browser_launch_fields(catalogue, index, packages, app_id))) {
                out.insert(app_id);
            }
        }
        return out;
    }

    // Appinfo.json under the catalogue's ownership rule. Tiles launch from it, so a
    // file with the wrong owner, a hard link or world write access yields no tiles.
    bool read_installed_apps(picojson::value& out) const {
        FileReadPolicy p;
        p.max_bytes = 1048576;
        p.check_uid = paths_.enforce_ownership;
        p.uid = kInstalledAppsUid;
        p.allow_alt_uid = paths_.installed_apps_alt_owner;
        p.alt_uid = kInstalledAppsAltUid;
        p.check_gid = paths_.enforce_ownership;
        p.gid = kInstalledAppsGid;
        p.check_nlink_one = true;
        p.forbidden_mode_bits = 0002;
        p.require_utf8 = true;
        std::string raw;
        return read_file_checked(paths_.installed_apps_path, p, raw) && parse_json(raw, out) &&
               out.is<picojson::object>();
    }

    ResolvedApp resolve_side_loaded_tile(const std::string& app_id) const {
        ResolvedApp out;
        picojson::value installed;
        if (paths_.side_loaded_tiles == kSideLoadedTilesOff || !read_installed_apps(installed)) return out;
        std::vector<SideLoadedTile> tiles;
        parse_side_loaded_tiles(installed, paths_.side_loaded_tiles, tiles);
        for (size_t i = 0; i < tiles.size(); ++i) {
            if (tiles[i].id != app_id) continue;
            out.valid = true;
            out.is_side_loaded = true;
            out.app_id = app_id;
            out.source_name = "browser";
            out.url = tiles[i].url;
            // HiBrowser has its own remote-controlled virtual mouse.
            // Qualify that engine with Home Assistant before using it elsewhere.
            out.store_type = app_id == "tile_homeassistant" ? 100 : kSideLoadedTileStoreType;
        }
        return out;
    }

    bool launch_fields(const ResolvedApp& admitted, ResolvedApp& out) const {
        if (!admitted.valid) return false;
        ResolvedApp fields = resolve(admitted.app_id);
        if (admitted.is_side_loaded) {
            // No webengine config exists for a tile; the browser takes an empty AppConfigs.
            if (!fields.valid || !fields.is_side_loaded || fields.url != admitted.url ||
                fields.store_type != admitted.store_type) {
                return false;
            }
            fields.config = "{}";
            fields.is_game_app = false;
            out = fields;
            return true;
        }
        if (admitted.is_native) {
            if (!fields.valid || !fields.is_native || fields.url != admitted.url) return false;
            out = fields;
            return true;
        }
        if (!fields.valid || fields.is_native ||
            fields.url != admitted.url || fields.store_type != admitted.store_type) {
            return false;
        }
        if (admitted.is_weather) {
            if (!fields.is_weather) return false;
            fields.config = kWeatherConfig;
            fields.is_game_app = false;
            out = fields;
            return true;
        }
        if (admitted.is_browser_shell) {
            if (!fields.is_browser_shell) return false;
            fields.config = "{}";
            fields.is_game_app = false;
            out = fields;
            return true;
        }
        FileReadPolicy policy;
        policy.max_bytes = 10240;
        policy.check_uid = paths_.enforce_ownership;
        policy.uid = paths_.webengine_config_uid;
        policy.allow_uid_zero_or_uid = true;
        policy.forbidden_mode_bits = 0022;
        policy.require_utf8 = true;
        policy.reject_nul = true;
        std::string config;
        if (!read_file_checked(paths_.config_path(fields.app_id), policy, config)) return false;
        bool is_game = false;
        picojson::value parsed;
        if (parse_json(config, parsed) && parsed.is<picojson::object>()) {
            const picojson::object& o = parsed.get<picojson::object>();
            picojson::object::const_iterator it = o.find("isGameApplication");
            if (it != o.end()) {
                if (it->second.is<bool>()) is_game = it->second.get<bool>();
                else if (it->second.is<double>()) is_game = (it->second.get<double>() != 0.0);
                else if (it->second.is<std::string>()) is_game = !it->second.get<std::string>().empty();
            }
        }
        fields.config = config;
        fields.is_game_app = is_game;
        out = fields;
        return true;
    }

    bool check_browser_firmware() const {
        if (paths_.skip_firmware_pins) return true;
        if (paths_.browser_firmware_pins.empty()) return false;
        for (size_t i = 0; i < paths_.browser_firmware_pins.size(); ++i) {
            std::string digest;
            if (!sha256_file(paths_.channel_a_root + paths_.browser_firmware_pins[i].rel_path,
                             digest, 2u * 1024u * 1024u)) {
                return false;
            }
            if (digest != paths_.browser_firmware_pins[i].sha256) return false;
        }
        return true;
    }

    bool check_plex_profile() const {
        if (paths_.skip_firmware_pins) return true;
        if (!check_browser_firmware()) return false;
        if (paths_.plex_profile_sha256.empty()) return false;
        const std::string profile_path = paths_.config_path("42");
        FileReadPolicy p;
        p.max_bytes = 2u * 1024u * 1024u;
        p.check_uid = paths_.enforce_ownership;
        p.uid = paths_.webengine_config_uid;
        p.allow_uid_zero_or_uid = false;
        p.forbidden_mode_bits = 0222;
        p.require_utf8 = false;
        std::string profile_bytes;
        if (!read_file_checked(profile_path, p, profile_bytes)) return false;
        if (sha256_hex(profile_bytes) != paths_.plex_profile_sha256) {
            return false;
        }
        if (!shadows_absent("42")) return false;
        picojson::value catalogue, index, packages;
        if (!read_json_file(paths_.catalog_path, catalogue, 256u * 1024u)) return false;
        if (!read_json_file(paths_.config_index_path, index, 256u * 1024u)) return false;
        if (!read_json_file(paths_.packages_path, packages, 256u * 1024u)) return false;
        return plex_eligible(catalogue, index, packages);
    }

    static bool plex_eligible(const picojson::value& catalogue,
                              const picojson::value& index,
                              const picojson::value& packages) {
        if (!catalogue.is<picojson::object>() || !index.is<picojson::array>() || !packages.is<picojson::array>()) {
            return false;
        }
        const picojson::object& cat_obj = catalogue.get<picojson::object>();
        picojson::object::const_iterator cols_it = cat_obj.find("columns");
        if (cols_it == cat_obj.end() || !cols_it->second.is<picojson::array>()) return false;
        const picojson::array& cols = cols_it->second.get<picojson::array>();
        if (cols.empty() || !cols[0].is<picojson::object>()) return false;
        const picojson::object& col0 = cols[0].get<picojson::object>();
        picojson::object::const_iterator tiles_it = col0.find("tiles");
        if (tiles_it == col0.end() || !tiles_it->second.is<picojson::array>()) return false;
        const picojson::array& tiles = tiles_it->second.get<picojson::array>();
        const picojson::object* matched = nullptr;
        size_t count = 0;
        for (size_t i = 0; i < tiles.size(); ++i) {
            if (!tiles[i].is<picojson::object>()) continue;
            const picojson::object& t = tiles[i].get<picojson::object>();
            picojson::object::const_iterator ai = t.find("appInfo");
            if (ai == t.end() || !ai->second.is<picojson::object>()) continue;
            const picojson::object& info = ai->second.get<picojson::object>();
            picojson::object::const_iterator uid = info.find("unifiedAppName");
            if (uid != info.end() && json_stringify_id(uid->second) == "42") {
                matched = &info;
                ++count;
            }
        }
        if (count != 1 || !matched) return false;
        std::string url;
        if (!json_string(*matched, "url", url) || url != "https://app.plex.tv/tv-vidaa") return false;
        picojson::object::const_iterator om = matched->find("openMode");
        if (om == matched->end() || !om->second.is<std::string>() || om->second.get<std::string>() != "98") {
            return false;
        }
        picojson::object::const_iterator pkg = matched->find("packaged");
        picojson::object::const_iterator cfg = matched->find("configUrlDownload");
        if (pkg == matched->end() || !pkg->second.is<double>() || pkg->second.get<double>() != 0.0) return false;
        if (cfg == matched->end() || !cfg->second.is<double>() || cfg->second.get<double>() != 0.0) return false;
        const picojson::array& idx_arr = index.get<picojson::array>();
        for (size_t i = 0; i < idx_arr.size(); ++i) {
            if (!idx_arr[i].is<picojson::object>()) return false;
            const picojson::object& row = idx_arr[i].get<picojson::object>();
            picojson::object::const_iterator it = row.find("appId");
            if (it != row.end() && json_stringify_id(it->second) == "42") return false;
        }
        const picojson::array& pkg_arr = packages.get<picojson::array>();
        for (size_t i = 0; i < pkg_arr.size(); ++i) {
            if (!pkg_arr[i].is<picojson::object>()) return false;
            const picojson::object& row = pkg_arr[i].get<picojson::object>();
            picojson::object::const_iterator it = row.find("AppId");
            if (it != row.end() && json_stringify_id(it->second) == "42") return false;
        }
        return true;
    }

private:
    bool read_json_file(const std::string& path, picojson::value& out, size_t max_bytes = 1048576) const {
        FileReadPolicy p;
        p.max_bytes = max_bytes;
        p.forbidden_mode_bits = 0002;
        p.require_utf8 = true;
        std::string raw;
        if (!read_file_checked(path, p, raw)) return false;
        return parse_json(raw, out);
    }

    bool shadows_absent(const std::string& app_id) const {
        const std::string s1 = paths_.shadow_dir_1 + "/" + app_id + "_config.json";
        const std::string s2 = paths_.shadow_dir_2 + "/" + app_id + "_config.json";
        struct stat st = {};
        if (lstat(s1.c_str(), &st) == 0 || errno != ENOENT) return false;
        if (lstat(s2.c_str(), &st) == 0 || errno != ENOENT) return false;
        return true;
    }

    bool config_present(const std::string& app_id) const {
        struct stat st = {};
        if (lstat(paths_.config_path(app_id).c_str(), &st) != 0) return false;
        if (!S_ISREG(st.st_mode)) return false;
        if (paths_.enforce_ownership && st.st_uid != 0 && st.st_uid != paths_.webengine_config_uid) return false;
        if ((st.st_mode & 0022) != 0) return false;
        return st.st_size > 0 && st.st_size <= 10240;
    }

    bool eligible(const ResolvedApp& fields) const {
        if (fields.is_weather) return fields.valid;  // Fixed config: no file can shadow it.
        if (fields.is_browser_shell) return fields.valid && shadows_absent(fields.app_id);
        return fields.valid && shadows_absent(fields.app_id) && config_present(fields.app_id);
    }

    AppPaths paths_;
};

// --- Private APM message helpers (port of native_app_message.cjs) ---

struct ExitProfile {
    bool valid;
    uint32_t generation;
    std::string input;

    ExitProfile() : valid(false), generation(0) {}
};

inline bool is_session_id_token(const std::string& s) {
    if (s.empty() || s.size() > 80) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '-';
        if (!ok) return false;
    }
    return true;
}

inline bool is_exit_input_name(const std::string& input) {
    return input == "TV" || input == "AVS" || input == "HDMI1" || input == "HDMI2" || input == "HDMI3" ||
           input == "HDMI4";
}

// Returns: 0 = not an ads request (ignore), 1 = valid ads request (out populated), -1 = malformed/fatal.
inline int parse_ads_request(const picojson::object& route,
                             const std::string& app_id,
                             picojson::object& out_req,
                             std::string& out_session_id,
                             std::string& out_vidaa_app_key) {
    std::string cb, a_hex, b_hex, c_hex;
    if (!json_string(route, "callback", cb) || cb != "event") return 0;
    if (!json_string(route, "a", a_hex) || !json_string(route, "b", b_hex) || !json_string(route, "c", c_hex)) {
        return -1;
    }
    std::string a, b, c;
    if (!hex_decode_utf8(a_hex, 32, a) || !hex_decode_utf8(b_hex, 32, b)) return -1;
    if (a != "browser" || b != "launcher") return 0;
    if (!hex_decode_utf8(c_hex, 4096, c)) return -1;
    if (c.empty() || c[0] != '{') return 0;
    picojson::value v;
    if (!parse_json(c, v) || !v.is<picojson::object>()) return 0;
    const picojson::object& obj = v.get<picojson::object>();
    std::string type, req_app_id, msg_type, action;
    int ping_type = 0;
    if (!json_string(obj, "type", type) || type != "APPMessage" ||
        !json_string(obj, "AppId", req_app_id) || req_app_id != app_id ||
        !json_string(obj, "MsgType", msg_type) || msg_type != "ads" ||
        !json_string(obj, "action", action) || action != "getAdsParameters" ||
        !json_int(obj, "pingType", ping_type) || ping_type != 3) {
        return 0;
    }
    picojson::object::const_iterator ctx_it = obj.find("msgCtx");
    if (ctx_it == obj.end() || !ctx_it->second.is<picojson::object>()) return 0;
    const picojson::object& ctx = ctx_it->second.get<picojson::object>();
    std::string func_ads;
    if (!json_string(ctx, "funcAds", func_ads) || func_ads != "getAdsParameters") return 0;

    std::string session_id;
    if (!json_string(obj, "sessionId", session_id) || !is_session_id_token(session_id)) return -1;
    picojson::object::const_iterator args_it = ctx.find("args");
    if (args_it == ctx.end() || !args_it->second.is<picojson::object>()) return -1;
    std::string app_key;
    if (!json_string(args_it->second.get<picojson::object>(), "vidaaAppKey", app_key) || app_key.size() > 256) {
        return -1;
    }
    out_req = obj;
    out_session_id = session_id;
    out_vidaa_app_key = app_key;
    return 1;
}

inline bool read_ads_cache(const AppPaths& paths, picojson::array& out_records) {
    FileReadPolicy p;
    p.max_bytes = 65536;
    p.check_uid = paths.enforce_ownership;
    p.uid = paths.ads_uid;
    p.check_gid = paths.enforce_ownership;
    p.gid = paths.ads_gid;
    p.check_exact_mode = paths.enforce_ownership;
    p.exact_mode = 0640;
    p.forbidden_mode_bits = 0002;
    p.require_utf8 = true;
    p.verify_lstat_path = true;
    std::string raw;
    if (!read_file_checked(paths.ads_cache_path, p, raw)) return false;
    picojson::value v;
    if (!parse_json(raw, v) || !v.is<picojson::array>()) return false;
    const picojson::array& arr = v.get<picojson::array>();
    for (size_t i = 0; i < arr.size(); ++i) {
        if (!arr[i].is<picojson::object>()) return false;
    }
    out_records = arr;
    return true;
}

inline bool build_ads_reply(const picojson::object& request,
                            const std::string& vidaa_app_key,
                            const picojson::array& records,
                            std::string& out_reply) {
    picojson::array filtered;
    for (size_t i = 0; i < records.size(); ++i) {
        if (!records[i].is<picojson::object>()) return false;
        const picojson::object& row = records[i].get<picojson::object>();
        picojson::object::const_iterator id_it = row.find("id");
        if (id_it != row.end() && id_it->second.is<std::string>() &&
            id_it->second.get<std::string>() == vidaa_app_key) {
            filtered.push_back(records[i]);
        }
    }
    picojson::object reply = request;
    reply["pingType"] = picojson::value(4.0);
    picojson::object::const_iterator app_id_it = request.find("AppId");
    if (app_id_it == request.end()) return false;
    reply["DestAppID"] = app_id_it->second;
    picojson::object cbk;
    cbk["resultCode"] = picojson::value(0.0);
    cbk["errorCode"] = picojson::value(std::string(""));
    cbk["data"] = picojson::value(filtered);
    reply["cbkData"] = picojson::value(cbk);
    std::string serialized = picojson::value(reply).serialize();
    if (serialized.size() > 4096) return false;
    out_reply.swap(serialized);
    return true;
}

inline ExitProfile parse_exit_profile(const picojson::object& route) {
    ExitProfile out;
    std::string cb, a_hex, b_hex, c_hex;
    if (!json_string(route, "callback", cb) || cb != "exit-profile") return out;
    if (!json_string(route, "a", a_hex) || !json_string(route, "b", b_hex) || !json_string(route, "c", c_hex)) {
        return out;
    }
    std::string a_str, input, gen_str;
    if (!hex_decode_utf8(a_hex, 512, a_str) ||
        !hex_decode_utf8(b_hex, 32, input) ||
        !hex_decode_utf8(c_hex, 10, gen_str)) {
        return out;
    }
    picojson::value last_v;
    if (!parse_json(a_str, last_v) || !last_v.is<picojson::object>()) return out;
    const picojson::object& last = last_v.get<picojson::object>();
    std::string type, source_type, id, name;
    if (!json_string(last, "type", type) || type != "lastsource") return out;
    if (!json_string(last, "sourceType", source_type) ||
        !json_string(last, "id", id) ||
        !json_string(last, "name", name)) {
        return out;
    }
    bool supported = (source_type == "launcher" && id == "206" && name == "launcher") ||
                     (source_type == "physical" && id == input);
    uint64_t gen = 0;
    if (!supported || !is_exit_input_name(input) ||
        !is_decimal_digits(gen_str, 1, 10, false) || !parse_u64_strict(gen_str, gen) ||
        gen == 0 || gen > 0xffffffffu) {
        return out;
    }
    out.valid = true;
    out.generation = static_cast<uint32_t>(gen);
    out.input = input;
    return out;
}

inline bool parse_stopped_route(const picojson::object& route, const std::string& app_id) {
    std::string cb, a_hex, b_hex, c_hex;
    if (!json_string(route, "callback", cb) || cb != "event") return false;
    if (!json_string(route, "a", a_hex) || !json_string(route, "b", b_hex) || !json_string(route, "c", c_hex)) {
        return false;
    }
    std::string a, b, c;
    if (!hex_decode_utf8(a_hex, 32, a) || !hex_decode_utf8(b_hex, 32, b)) return false;
    if (a != "browser" || b != "launcher") return false;
    if (!hex_decode_utf8(c_hex, 1024, c)) return false;
    picojson::value v;
    if (!parse_json(c, v) || !v.is<picojson::object>()) return false;
    const picojson::object& o = v.get<picojson::object>();
    std::string type, source, status, sub_app_id, parent_id, exitway;
    return json_string(o, "type", type) && type == "AppStatus" &&
           json_string(o, "source", source) && source == "browser" &&
           json_string(o, "status", status) && status == "stopped" &&
           json_string(o, "subAppId", sub_app_id) && sub_app_id == app_id &&
           json_string(o, "parentId", parent_id) && parent_id == "206" &&
           json_string(o, "exitway", exitway) && exitway == "exitByApm";
}

// Returns 1 on down, 2 on up, 0 otherwise. expected_c is "<code>,<key id>"; the
// trailing flags are 761 on MTK9602 and 249 (0x200 clear) on MTK9655 (rtype-cpu).
inline int parse_route_key_envelope(const picojson::object& route,
                                    const char* expected_b,
                                    const char* expected_c,
                                    bool& malformed) {
    malformed = false;
    std::string cb, a_hex, b_hex, c_hex;
    if (!json_string(route, "callback", cb) || cb != "key") return 0;
    if (!json_string(route, "a", a_hex) || !json_string(route, "b", b_hex) || !json_string(route, "c", c_hex)) {
        malformed = true;
        return 0;
    }
    std::string a, b, c;
    if (!hex_decode_utf8(b_hex, 10, b) || !hex_decode_utf8(c_hex, 32, c)) {
        malformed = true;
        return 0;
    }
    const std::string prefix = std::string(expected_c) + ",";
    if (b != expected_b || c.compare(0, prefix.size(), prefix) != 0) return 0;
    const std::string flags = c.substr(prefix.size());
    if (flags != "761" && flags != "249") return 0;
    if (!hex_decode_utf8(a_hex, 2, a)) {
        malformed = true;
        return 0;
    }
    if (a == "1") return 1;
    if (a == "2") return 2;
    return 0;
}

inline int parse_exit_key(const picojson::object& route, bool& malformed) {
    return parse_route_key_envelope(route, "61538", "174,62976", malformed);
}

inline int parse_home_key(const picojson::object& route, bool& malformed) {
    return parse_route_key_envelope(route, "61445", "102,63051", malformed);
}

}  // namespace supervisor
}  // namespace alvidaa
