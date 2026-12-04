#!/usr/bin/env python3
"""Offline host unit tests for supervisor C++11 headers: sha256, hex_json, app_profile, catalog, broker."""

from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent

CPP_HARNESS = r'''
#include "supervisor/sha256.hpp"
#include "supervisor/hex_json.hpp"
#include "supervisor/app_profile.hpp"
#include "supervisor/catalog.hpp"
#include "supervisor/broker.hpp"
#include "supervisor/model_profile.hpp"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace alvidaa::supervisor;

static void write_file(const std::string& p, const std::string& content, mode_t mode = 0640) {
    std::ofstream f(p.c_str(), std::ios::binary | std::ios::trunc);
    assert(f.good());
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    f.close();
    assert(chmod(p.c_str(), mode) == 0);
}

static std::string read_file(const std::string& p) {
    std::ifstream f(p.c_str(), std::ios::binary);
    assert(f.good());
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static void test_sha256(const std::string& tmp) {
    assert(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    assert(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    std::string long_msg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    assert(sha256_hex(long_msg) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    std::string f = tmp + "/hash_test.bin";
    write_file(f, "abc", 0600);
    std::string digest;
    assert(sha256_file(f, digest));
    assert(digest == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    std::string link = tmp + "/hash_link.bin";
    assert(symlink(f.c_str(), link.c_str()) == 0);
    assert(!sha256_file(link, digest));  // O_NOFOLLOW must refuse symlinks.
}

static void test_decode_model_object() {
    std::vector<std::string> keys;
    keys.push_back("sessionId");
    keys.push_back("sourceName");
    std::map<std::string, std::string> out;

    assert(decode_model_object(hex_encode("{\"sessionId\":\"100\",\"sourceName\":\"browser\"}"), keys, out));
    assert(out["sessionId"] == "100" && out["sourceName"] == "browser");

    // Reject duplicate keys, escapes, unknown keys, uppercase hex, bad chars.
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"sessionId\":\"2\",\"sourceName\":\"dmp\"}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\\u0030\",\"sourceName\":\"dmp\"}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"extra\":\"x\"}"), keys, out));
    assert(!decode_model_object("7B7D", keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1 2\",\"sourceName\":\"dmp\"}"), keys, out));

    // MTK9655 (rtype-cpu): the current-source record carries a third key. Unknown flat
    // scalar members are tolerated and dropped; required keys still decide.
    assert(decode_model_object(hex_encode("{\"sessionId\":\"1796349870282_NotUpdateLastSource\",\"sourceName\":\"dmp\",\"sourceStatus\":\"switched\"}"), keys, out));
    assert(out.size() == 2 && out["sessionId"] == "1796349870282_NotUpdateLastSource" && out["sourceName"] == "dmp");
    assert(decode_model_object(hex_encode(" { \"n\" : -1.5e3, \"b\":true, \"z\":null, \"sessionId\":\"7\", \"sourceName\":\"None\", \"t\":\"any text: ok\" }\n"), keys, out));
    assert(out["sessionId"] == "7" && out["sourceName"] == "None");
    // An unknown key never satisfies a required one (case variant, missing required key).
    assert(!decode_model_object(hex_encode("{\"SessionId\":\"1\",\"sourceName\":\"dmp\"}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sourceName\":\"dmp\",\"sourceStatus\":\"switched\"}"), keys, out));
    // Strict shape: no nesting, no duplicates of unknown keys, no escapes, no odd key names, no trailing comma.
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"sourceName\":\"dmp\",\"x\":{\"a\":\"b\"}}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"sourceName\":\"dmp\",\"x\":[1]}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"sourceName\":\"dmp\",\"x\":\"a\",\"x\":\"b\"}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"sourceName\":\"dmp\",\"x\":\"a\\\\n\"}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"sourceName\":\"dmp\",\"a b\":1}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"sourceName\":\"dmp\",}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":1,\"sourceName\":\"dmp\"}"), keys, out));
    assert(!decode_model_object(hex_encode("{\"sessionId\":\"1\",\"sourceName\":\"dmp\"} x"), keys, out));
}

static std::string key_route(const std::string& a, const std::string& b, const std::string& c) {
    return "{\"callback\":\"key\",\"a\":\"" + hex_encode(a) + "\",\"b\":\"" + hex_encode(b) + "\",\"c\":\"" + hex_encode(c) + "\"}";
}

static void test_route_keys() {
    picojson::value v;
    bool mal = false;
    // Home: flags 761 (MTK9602) and 249 (MTK9655, rtype-cpu); nothing else.
    assert(parse_json(key_route("1", "61445", "102,63051,761"), v) && parse_home_key(v.get<picojson::object>(), mal) == 1 && !mal);
    assert(parse_json(key_route("1", "61445", "102,63051,249"), v) && parse_home_key(v.get<picojson::object>(), mal) == 1 && !mal);
    assert(parse_json(key_route("2", "61445", "102,63051,249"), v) && parse_home_key(v.get<picojson::object>(), mal) == 2);
    assert(parse_json(key_route("1", "61445", "102,63051,1"), v) && parse_home_key(v.get<picojson::object>(), mal) == 0);
    assert(parse_json(key_route("1", "61445", "102,63051"), v) && parse_home_key(v.get<picojson::object>(), mal) == 0);
    assert(parse_json(key_route("1", "61445", "102,630510,761"), v) && parse_home_key(v.get<picojson::object>(), mal) == 0);
    assert(parse_json(key_route("1", "61445", "103,63051,761"), v) && parse_home_key(v.get<picojson::object>(), mal) == 0);
    assert(parse_json(key_route("1", "61538", "174,62976,249"), v) && parse_exit_key(v.get<picojson::object>(), mal) == 1);
}

static void test_side_loaded_tiles() {
    // URL policy.
    assert(!side_loaded_tile_url_allowed("file:///APPS/t/index.html", kSideLoadedTilesOff));
    assert(side_loaded_tile_url_allowed("file:///APPS/t/index.html", kSideLoadedTilesLocal));
    assert(side_loaded_tile_url_allowed("http://192.168.1.20:5004/lineup", kSideLoadedTilesLocal));
    assert(side_loaded_tile_url_allowed("http://10.0.0.5/", kSideLoadedTilesLocal));
    assert(side_loaded_tile_url_allowed("http://172.31.255.1", kSideLoadedTilesLocal));
    assert(side_loaded_tile_url_allowed("https://127.0.0.1:8443/x?y#z", kSideLoadedTilesLocal));
    assert(side_loaded_tile_url_allowed("http://localhost:8080/", kSideLoadedTilesLocal));
    assert(side_loaded_tile_url_allowed("http://169.254.3.4/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("https://example.com/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://172.32.0.1/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://8.8.8.8/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://192.168.1.020/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://192.168.1/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://192.168.1.256/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://192.168.1.2.nip.io/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://user@192.168.1.2/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://[::1]/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://192.168.1.2:99999/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("ftp://192.168.1.2/", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("file:///a b", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("javascript:alert(1)", kSideLoadedTilesLocal));
    assert(!side_loaded_tile_url_allowed("http://" + std::string(2048, 'a'), kSideLoadedTilesLocal));
    // Policy names.
    int pol = -1;
    assert(parse_side_loaded_tile_policy("local", pol) && pol == kSideLoadedTilesLocal);
    assert(!parse_side_loaded_tile_policy("on", pol));
    assert(!parse_side_loaded_tile_policy("open-web", pol));
    // Ids.
    assert(is_side_loaded_tile_id("tile_psx") && !is_side_loaded_tile_id("tile_42") && !is_side_loaded_tile_id("psx"));

    // Parsing Appinfo.json: store rows are left alone, bad tiles refused, duplicates dropped.
    picojson::value inst;
    assert(parse_json(R"({"AppInfo":[
      {"Id":"100","Title":"Store app","URL":"https://store.invalid/"},
      {"Id":"vidaa-home","Title":"Home"},
      {"Id":"psx","Title":"PSX","URL":"file:///APPS/tiles/psx/index.html"},
      {"Id":"hdhr","Title":"HDHomeRun","URL":"http://192.168.1.20:5004/"},
      {"Id":"web","Title":"Open web","URL":"https://example.com/"},
      {"Id":"dup","Title":"A","URL":"file:///a.html"},
      {"Id":"dup","Title":"B","URL":"file:///b.html"},
      {"Id":"bad id","Title":"X","URL":"file:///x.html"},
      {"Id":"notitle","URL":"file:///x.html"},
      "junk"
    ]})", inst));
    std::vector<SideLoadedTile> tiles;
    assert(parse_side_loaded_tiles(inst, kSideLoadedTilesOff, tiles) == 0 && tiles.empty());
    size_t refused = parse_side_loaded_tiles(inst, kSideLoadedTilesLocal, tiles);
    assert(tiles.size() == 2 && tiles[0].id == "tile_psx" && tiles[0].title == "PSX" && tiles[1].id == "tile_hdhr");
    assert(refused == 5);  // web (policy), dup x2, bad id, no title
    // Cap.
    std::string many = "{\"AppInfo\":[";
    for (int i = 0; i < 40; ++i) many += std::string(i ? "," : "") + "{\"Id\":\"t" + std::to_string(i) + "\",\"Title\":\"T\",\"URL\":\"file:///t.html\"}";
    many += "]}";
    assert(parse_json(many, inst));
    assert(parse_side_loaded_tiles(inst, kSideLoadedTilesLocal, tiles) == 8 && tiles.size() == kMaxSideLoadedTiles);
}

static void test_trusted_paths(const std::string& tmp) {
    const std::string base = tmp + "/paths";
    assert(mkdir(base.c_str(), 0755) == 0);
    assert(mkdir((base + "/mnt").c_str(), 0755) == 0);
    assert(mkdir((base + "/mnt/tvroot").c_str(), 0755) == 0);
    assert(mkdir((base + "/mnt/tvroot/opt").c_str(), 0755) == 0);
    assert(mkdir((base + "/mnt/tvroot/opt/hisenseUI").c_str(), 0755) == 0);
    write_file(base + "/mnt/tvroot/opt/hisenseUI/startgui.sh", "#!/bin/sh\n", 0755);
    // /opt -> mnt/tvroot/opt (relative) and an absolute link with ".." inside.
    assert(symlink("mnt/tvroot/opt", (base + "/opt").c_str()) == 0);
    assert(symlink((base + "/mnt/tvroot/../tvroot/opt").c_str(), (base + "/opt2").c_str()) == 0);
    std::string out, err;
    const uid_t me = getuid();
    assert(resolve_trusted_path(base + "/opt/hisenseUI/startgui.sh", me, out, err));
    assert(out == base + "/mnt/tvroot/opt/hisenseUI/startgui.sh");
    assert(resolve_trusted_path(base + "/opt2/hisenseUI/startgui.sh", me, out, err));
    assert(out == base + "/mnt/tvroot/opt/hisenseUI/startgui.sh");
    // No symlink: unchanged. Missing tail kept literally.
    assert(resolve_trusted_path(base + "/mnt/tvroot/opt/hisenseUI/startgui.sh", me, out, err) && out == base + "/mnt/tvroot/opt/hisenseUI/startgui.sh");
    assert(resolve_trusted_path(base + "/opt/hisenseUI/bin/SystemUI", me, out, err) && out == base + "/mnt/tvroot/opt/hisenseUI/bin/SystemUI");
    assert(resolve_trusted_path(base + "/nope/x", me, out, err) && out == base + "/nope/x");
    // A link the trusted owner did not plant is refused (here: owner not root and not trusted).
    assert(!resolve_trusted_path(base + "/opt/hisenseUI/startgui.sh", me + 1, out, err) || me == 0);
    // A link in a group/world-writable directory is refused even when owned by us.
    assert(mkdir((base + "/open").c_str(), 0755) == 0 && chmod((base + "/open").c_str(), 0777) == 0);
    assert(symlink((base + "/mnt").c_str(), (base + "/open/link").c_str()) == 0);
    assert(!resolve_trusted_path(base + "/open/link/tvroot", me, out, err));
    assert(err.find("untrusted") != std::string::npos);
    // Loops end.
    assert(symlink((base + "/loop").c_str(), (base + "/loop").c_str()) == 0);
    assert(!resolve_trusted_path(base + "/loop/x", me, out, err));
    assert(!resolve_trusted_path("relative/path", me, out, err));

    // GuardConfig aliases: literal plus resolution; mountinfo matches the real path.
    GuardConfig cfg;
    cfg.trusted_path_uid = me;
    cfg.startgui_path = base + "/opt/hisenseUI/startgui.sh";
    cfg.stock_ui_exes.clear();
    cfg.stock_ui_exes.push_back(base + "/opt/hisenseUI/bin/SystemUI");
    cfg.lower_exes.clear();
    cfg.lower_exes.push_back(base + "/mnt/tvroot/opt/hisenseUI/startgui.sh");
    assert(resolve_guard_paths(cfg, err));
    assert(cfg.startgui_real_path() == base + "/mnt/tvroot/opt/hisenseUI/startgui.sh");
    std::vector<std::string> exes = cfg.effective_stock_ui_exes();
    assert(exes.size() == 2 && exes[0] == base + "/opt/hisenseUI/bin/SystemUI" &&
           exes[1] == base + "/mnt/tvroot/opt/hisenseUI/bin/SystemUI");
    assert(cfg.path_aliases(cfg.lower_exes[0]).size() == 1);
    cfg.mountinfo_path = tmp + "/mountinfo";
    write_file(cfg.mountinfo_path, "36 25 0:31 / " + base + "/mnt/tvroot/opt/hisenseUI/startgui.sh rw,relatime - tmpfs tmpfs rw\n", 0644);
    assert(is_override_mounted(cfg));
    write_file(cfg.mountinfo_path, "36 25 0:31 / /elsewhere rw,relatime - tmpfs tmpfs rw\n", 0644);
    assert(!is_override_mounted(cfg));
    cfg.startgui_path = base + "/open/link/tvroot/opt/hisenseUI/startgui.sh";
    assert(!resolve_guard_paths(cfg, err));
}

static void test_reboot_marker_gate(const std::string& tmp) {
    GuardConfig cfg;
    cfg.boot_state_dir = tmp + "/rebootstate";
    cfg.restore_reboot = true;
    RebootMarker m;
    assert(consume_reboot_marker(cfg, "boot-A", m) == kRebootGateNone);
    // Failure reboot asked in boot A.
    RebootMarker w;
    w.boot_id = "boot-A"; w.reason = "ui-exited-code-1"; w.failure = true; w.timestamp_ms = 1;
    assert(write_reboot_marker(cfg, w));
    assert(consume_reboot_marker(cfg, "boot-A", m) == kRebootGatePending);   // reboot did not happen
    const std::string busy = reboot_marker_path(cfg) + ".tmp." + std::to_string(getpid());
    write_file(busy, "busy", 0600);
    assert(consume_reboot_marker(cfg, "boot-B", m) == kRebootGatePending);
    assert(read_reboot_marker(cfg).consumed_boot_id.empty());
    assert(unlink(busy.c_str()) == 0);
    assert(consume_reboot_marker(cfg, "boot-B", m) == kRebootGateCooldown);  // first boot after: stock only
    assert(read_reboot_marker(cfg).consumed_boot_id == "boot-B");
    assert(consume_reboot_marker(cfg, "boot-B", m) == kRebootGateCooldown);  // restart in the same boot
    assert(consume_reboot_marker(cfg, "boot-C", m) == kRebootGateNone);      // next boot: normal
    // Deliberate stop: no cooldown. Settings handoff: wait for Home once.
    w.reason = "stop-file"; w.failure = false;
    assert(write_reboot_marker(cfg, w));
    assert(consume_reboot_marker(cfg, "boot-B", m) == kRebootGateNone);
    w.reason = "stock-settings";
    assert(write_reboot_marker(cfg, w));
    assert(consume_reboot_marker(cfg, "boot-B", m) == kRebootGateSettingsReturn);
    assert(consume_reboot_marker(cfg, "boot-B", m) == kRebootGateNone);

    // controlled_reboot refusals and the simulated reboot.
    RestorePlan plan;
    std::string err;
    GuardConfig inplace = cfg;
    inplace.restore_reboot = false;
    assert(!controlled_reboot(inplace, plan, "restore-command", picojson::object(), err));
    GuardConfig sim = cfg;
    sim.sim_mount_file = tmp + "/sim.mount";
    assert(!controlled_reboot(sim, plan, "restore-command", picojson::object(), err));  // simulation never reboots
    sim.sim_reboot_file = tmp + "/sim.reboot";
    sim.reboot_observe_ms = 200;
    sim.boot_id_path = tmp + "/boot_id";
    write_file(sim.boot_id_path, "boot-D\n", 0644);
    plan.boot_id = "boot-D";
    sim.lower_exes.resize(2);
    sim.require_lower_baseline = true;
    assert(!controlled_reboot(sim, plan, "restore-command", picojson::object(), err));  // no lower baseline
    assert(err.find("baseline") != std::string::npos);
    plan.lower.push_back(read_proc_identity("/proc", getpid()));
    ProcIdentity gone = plan.lower[0];
    gone.start = "0";
    plan.lower.push_back(gone);
    assert(!controlled_reboot(sim, plan, "restore-command", picojson::object(), err));  // lower changed: shutdown
    plan.lower.pop_back();
    sim.lower_exes.resize(1);
    assert(!controlled_reboot(sim, plan, "ui-exited-code-1", picojson::object(), err));
    assert(controlled_reboot(sim, plan, "restore-command", picojson::object(), err));
    assert(read_file(tmp + "/sim.reboot") == "restore-command\n");
    RebootMarker after = read_reboot_marker(sim);
    assert(after.boot_id == "boot-D" && !after.failure && after.reason == "restore-command");
    picojson::value diag;
    assert(parse_json(read_file(sim.boot_state_dir + "/diag-restore.json"), diag) && diag.is<picojson::object>());
    assert(diag.get<picojson::object>().count("deviceHolders") && diag.get<picojson::object>().count("stockSurvivedWindow"));
}

static void test_app_profile_and_catalog(const std::string& tmp) {
    assert(mkdir((tmp + "/configs").c_str(), 0755) == 0);
    assert(mkdir((tmp + "/shadow1").c_str(), 0755) == 0);
    assert(mkdir((tmp + "/shadow2").c_str(), 0755) == 0);
    assert(mkdir((tmp + "/state").c_str(), 0700) == 0);

    const std::string all_apps = R"({
      "columns": [{
        "tiles": [
          {"appInfo":{"unifiedAppName":"42","url":"https://app.plex.tv/tv-vidaa","openMode":"98","packaged":0,"configUrlDownload":0},"showInfo":{"title":"Plex"}},
          {"appInfo":{"unifiedAppName":"100","url":"https://disneyplus.example/tv","openMode":"99","packaged":0,"configUrlDownload":0},"showInfo":{"title":"Disney+"}},
          {"appInfo":{"unifiedAppName":"3","url":"https://youtube.example/tv","openMode":"98","packaged":0,"configUrlDownload":0},"showInfo":{"title":"YouTube"}},
          {"appInfo":{"unifiedAppName":"2","url":"https://prime.example/tv","openMode":"98","packaged":0,"configUrlDownload":0},"showInfo":{"title":"Prime Video"}},
          {"appInfo":{"unifiedAppName":"16","url":"https://tvbrowser.example","openMode":"98","packaged":0,"configUrlDownload":0},"showInfo":{"title":"TV Browser"}},
          {"appInfo":{"unifiedAppName":"206","url":"https://launcher.local","openMode":"98","packaged":0,"configUrlDownload":0},"showInfo":{"title":"Launcher"}}
        ]
      }]
    })";
    write_file(tmp + "/AllAppsData", all_apps, 0644);
    write_file(tmp + "/appconfig_index.json", "[]", 0644);
    write_file(tmp + "/appinfo.json", "[]", 0644);
    write_file(tmp + "/configs/100_config.json", "{\"isGameApplication\":true,\"name\":\"disney\"}", 0640);
    write_file(tmp + "/vidaaAdsClientID", "[{\"id\":\"plex-key\",\"cid\":\"abc123\"},{\"id\":\"other\",\"cid\":\"zzz\"}]", 0640);
    write_file(tmp + "/lockedAppsData", "{\"100\":true}", 0644);

    AppPaths ap;
    ap.catalog_path = tmp + "/AllAppsData";
    ap.config_index_path = tmp + "/appconfig_index.json";
    ap.packages_path = tmp + "/appinfo.json";
    ap.webengine_config_dir = tmp + "/configs";
    ap.shadow_dir_1 = tmp + "/shadow1";
    ap.shadow_dir_2 = tmp + "/shadow2";
    ap.ads_cache_path = tmp + "/vidaaAdsClientID";
    ap.enforce_ownership = false;
    ap.skip_firmware_pins = true;

    BrowserApps ba(ap);
    ResolvedApp disney = ba.resolve("100");
    assert(disney.valid && !disney.is_native && disney.store_type == 99 && disney.url == "https://disneyplus.example/tv");
    ResolvedApp disney_launch;
    assert(ba.launch_fields(disney, disney_launch));
    assert(disney_launch.is_game_app);
    assert(disney_launch.config.find("disney") != std::string::npos);

    // Shadow config blocks browser resolution.
    write_file(tmp + "/shadow1/100_config.json", "{}", 0644);
    assert(!ba.resolve("100").valid);
    assert(unlink((tmp + "/shadow1/100_config.json").c_str()) == 0);
    assert(ba.resolve("100").valid);

    // Native families: YouTube (recordUrl=false) & Prime Video (recordUrl=true).
    ResolvedApp yt = ba.resolve("3");
    assert(yt.valid && yt.is_native && yt.source_name == "youtube" && yt.url.empty());
    ResolvedApp prime = ba.resolve("2");
    assert(prime.valid && prime.is_native && prime.source_name == "amazon" && prime.url == "https://prime.example/tv");

    // Non-browser system IDs refused.
    assert(!ba.resolve("16").valid);
    assert(!ba.resolve("206").valid);
    assert(!ba.resolve("42").valid);  // Plex uses its own pinned path.

    // Catalog publication.
    CatalogPaths cp;
    cp.cloud_path = tmp + "/AllAppsData";
    cp.installed_path = tmp + "/Appinfo.json";
    cp.backup_path = tmp + "/brugerInfo.json";
    cp.locked_path = tmp + "/lockedAppsData";
    cp.hotel_path = tmp + "/hotelLockedApp.txt";
    cp.enforce_ownership = false;

    picojson::value seed;
    assert(parse_json("{\"apps\":[{\"id\":\"42\",\"iconKey\":\"plex_seed\"}],\"inputs\":[{\"id\":\"HDMI1\",\"name\":\"HDMI 1\"}]}", seed));
    NativeCatalog cat(tmp + "/state", seed, cp, &ba);
    assert(cat.valid());
    std::map<std::string, std::string> art;
    art["3"] = "photo_" + std::string(64, 'a');
    assert(cat.set_artwork(art));
    assert(cat.refresh());

    picojson::value pub;
    assert(parse_json(read_file(tmp + "/state/catalog.json"), pub) && pub.is<picojson::object>());
    const picojson::array& apps = pub.get<picojson::object>().at("apps").get<picojson::array>();
    // 206 excluded -> 5 apps: 42, 100, 3, 2, 16
    assert(apps.size() == 5);
    bool saw_100_locked_launchable = false;
    bool saw_3_art = false;
    for (size_t i = 0; i < apps.size(); ++i) {
        const picojson::object& a = apps[i].get<picojson::object>();
        std::string id = a.at("id").get<std::string>();
        assert(id != "206");
        if (id == "100") {
            assert(a.at("locked").get<bool>() == true);
            assert(a.at("launchable").get<bool>() == true);
            saw_100_locked_launchable = true;
        }
        if (id == "3") {
            assert(a.at("iconKey").get<std::string>() == "photo_" + std::string(64, 'a'));
            assert(a.at("launchable").get<bool>() == true);
            saw_3_art = true;
        }
    }
    assert(saw_100_locked_launchable && saw_3_art);
}

static void test_broker_lifecycles(const std::string& tmp) {
    AppPaths ap;
    ap.catalog_path = tmp + "/AllAppsData";
    ap.config_index_path = tmp + "/appconfig_index.json";
    ap.packages_path = tmp + "/appinfo.json";
    ap.webengine_config_dir = tmp + "/configs";
    ap.shadow_dir_1 = tmp + "/shadow1";
    ap.shadow_dir_2 = tmp + "/shadow2";
    ap.ads_cache_path = tmp + "/vidaaAdsClientID";
    ap.enforce_ownership = false;
    ap.skip_firmware_pins = true;
    BrowserApps ba(ap);

    std::vector<std::string> sent;
    std::vector<std::string> logs;
    uint64_t fake_now = 1700000000000ULL;

    NativeBroker::Callbacks cb;
    cb.send = [&](const std::string& line) { sent.push_back(line); };
    cb.qualify = [](const std::string&) { return true; };
    cb.now_ms = [&]() { return fake_now; };
    cb.log_json = [&](const std::string& line) { logs.push_back(line); };

    NativeBroker broker(cb, &ba, true);

    // 1) Generation 1: Plex (42) launch + ads reply + Exit key return.
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":1,\"detail\":\"42\"}"));
    assert(sent.back() == "model-snapshot 1\n");

    std::string idle_cur = hex_encode("{\"sessionId\":\"1\",\"sourceName\":\"dmp\"}");
    std::string idle_st = hex_encode("{\"appId\":\"launcher\",\"appStatus\":\"registered\"}");
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":10,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,\"currentHex\":\"" + idle_cur + "\",\"statusHex\":\"" + idle_st + "\"}"));
    assert(sent.back() == "admit 1 1\n");

    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":1,\"detail\":\"42\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":10,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,\"currentHex\":\"" + idle_cur + "\",\"statusHex\":\"" + idle_st + "\"}"));
    assert(sent.back() == "state 1 none 10 1\n");

    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"launch\",\"generation\":1,\"detail\":\"42\"}"));
    assert(sent.back() == "model-launch 1 1700000000000\n");

    assert(broker.handle_line("{\"stage\":\"native-model-submitted\",\"generation\":1,\"request\":55}"));
    assert(sent.back() == "launch 1 1\n");

    std::string plex_cur = hex_encode("{\"sessionId\":\"1700000000000\",\"sourceName\":\"browser\"}");
    std::string plex_st = hex_encode("{\"appId\":\"42\",\"appStatus\":\"started\"}");
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":11,\"kind\":0,\"valueHex\":\"" + plex_cur + "\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":12,\"kind\":1,\"valueHex\":\"" + plex_st + "\"}"));
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":1,\"detail\":\"42\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":12,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":false,\"currentHex\":\"" + plex_cur + "\",\"statusHex\":\"" + plex_st + "\"}"));
    assert(sent.back() == "state 1 42 12 1\n");

    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":1,\"detail\":\"42\"}"));
    assert(broker.is_native());

    // Ads request -> snapshot -> reply with filtered vidaaAdsClientID record.
    std::string ads_json = "{\"type\":\"APPMessage\",\"AppId\":\"42\",\"MsgType\":\"ads\",\"action\":\"getAdsParameters\",\"pingType\":3,\"sessionId\":\"sess-1\",\"msgCtx\":{\"funcAds\":\"getAdsParameters\",\"args\":{\"vidaaAppKey\":\"plex-key\"}}}";
    assert(broker.app_event_line("{\"callback\":\"event\",\"a\":\"" + hex_encode("browser") + "\",\"b\":\"" + hex_encode("launcher") + "\",\"c\":\"" + hex_encode(ads_json) + "\"}"));
    assert(sent.back() == "model-app-snapshot 1\n");
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":12,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":false,\"currentHex\":\"" + plex_cur + "\",\"statusHex\":\"" + plex_st + "\"}"));
    assert(sent.back().compare(0, 18, "model-app-reply 1 ") == 0);
    assert(broker.handle_line("{\"stage\":\"native-app-replied\",\"generation\":1,\"sequence\":1,\"result\":0}"));

    // Physical Exit key down + up -> exit-snapshot -> exit-profile -> model-exit -> stoppedRoute -> return.
    assert(broker.app_event_line("{\"callback\":\"key\",\"a\":\"" + hex_encode("1") + "\",\"b\":\"" + hex_encode("61538") + "\",\"c\":\"" + hex_encode("174,62976,761") + "\"}"));
    assert(broker.app_event_line("{\"callback\":\"key\",\"a\":\"" + hex_encode("2") + "\",\"b\":\"" + hex_encode("61538") + "\",\"c\":\"" + hex_encode("174,62976,761") + "\"}"));
    assert(sent.back() == "model-exit-snapshot 1\n");

    fake_now += 5000;
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":12,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":false,\"currentHex\":\"" + plex_cur + "\",\"statusHex\":\"" + plex_st + "\"}"));
    std::string last_src = hex_encode("{\"type\":\"lastsource\",\"sourceType\":\"launcher\",\"id\":\"206\",\"name\":\"launcher\"}");
    assert(broker.app_event_line("{\"callback\":\"exit-profile\",\"a\":\"" + last_src + "\",\"b\":\"" + hex_encode("HDMI1") + "\",\"c\":\"" + hex_encode("1") + "\"}"));
    assert(sent.back() == "model-exit 1 1700000005000\n");

    assert(broker.handle_line("{\"stage\":\"native-exit-submitted\",\"generation\":1,\"request\":77}"));
    std::string none_cur = hex_encode("{\"sessionId\":\"1700000005000\",\"sourceName\":\"None\"}");
    std::string stopped_st = hex_encode("{\"appId\":\"42\",\"appStatus\":\"stopped\"}");
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":13,\"kind\":2,\"request\":77,\"code\":0}"));
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":14,\"kind\":0,\"valueHex\":\"" + none_cur + "\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":15,\"kind\":1,\"valueHex\":\"" + stopped_st + "\"}"));
    std::string stop_evt = hex_encode("{\"type\":\"AppStatus\",\"source\":\"browser\",\"status\":\"stopped\",\"subAppId\":\"42\",\"parentId\":\"206\",\"exitway\":\"exitByApm\"}");
    assert(broker.app_event_line("{\"callback\":\"event\",\"a\":\"" + hex_encode("browser") + "\",\"b\":\"" + hex_encode("launcher") + "\",\"c\":\"" + stop_evt + "\"}"));
    assert(sent.back() == "model-return-snapshot 1\n");

    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":15,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,\"currentHex\":\"" + none_cur + "\",\"statusHex\":\"" + stopped_st + "\"}"));
    assert(sent.back() == "model-return 1 15\n");
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":2,\"detail\":\"launcher\"}"));
    assert(!broker.is_native() && broker.return_sent());

    // 2) Generation 2: Native YouTube (3) -> learns "Youtube" statusId -> state-based 1000ms settle self-return + retry.
    fake_now += 5000;
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":2,\"detail\":\"3\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":2,\"revision\":15,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,\"currentHex\":\"" + none_cur + "\",\"statusHex\":\"" + stopped_st + "\"}"));
    assert(sent.back() == "admit 2 1\n");
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":2,\"detail\":\"3\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":2,\"revision\":15,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,\"currentHex\":\"" + none_cur + "\",\"statusHex\":\"" + stopped_st + "\"}"));
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"launch\",\"generation\":2,\"detail\":\"3\"}"));
    assert(sent.back() == "model-launch 2 1700000010000 -\n");
    assert(broker.handle_line("{\"stage\":\"native-model-submitted\",\"generation\":2,\"request\":88}"));

    std::string yt_cur = hex_encode("{\"sessionId\":\"1700000010000\",\"sourceName\":\"youtube\"}");
    std::string yt_st = hex_encode("{\"appId\":\"Youtube\",\"appStatus\":\"started\"}");
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":16,\"kind\":0,\"valueHex\":\"" + yt_cur + "\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":17,\"kind\":1,\"valueHex\":\"" + yt_st + "\"}"));
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":2,\"detail\":\"3\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":2,\"revision\":17,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":false,\"currentHex\":\"" + yt_cur + "\",\"statusHex\":\"" + yt_st + "\"}"));
    assert(sent.back() == "state 2 3 17 1\n");
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":2,\"detail\":\"3\"}"));

    // YouTube self-exits to resting dmp + paused -> arms 1000ms settle timer.
    std::string dmp_cur = hex_encode("{\"sessionId\":\"999\",\"sourceName\":\"dmp\"}");
    std::string yt_paused = hex_encode("{\"appId\":\"Youtube\",\"appStatus\":\"paused\"}");
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":18,\"kind\":0,\"valueHex\":\"" + dmp_cur + "\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":19,\"kind\":1,\"valueHex\":\"" + yt_paused + "\"}"));
    assert(broker.settle_armed());
    broker.tick(fake_now + 500);
    assert(broker.settle_armed());  // Not settled yet.
    fake_now += 1100;
    broker.tick(fake_now);
    assert(sent.back() == "model-self-return-snapshot 2\n");

    // Simulate one transient race (idleAppsStopped=false) -> retry -> settle again -> commit.
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":2,\"revision\":19,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":false,\"currentHex\":\"" + dmp_cur + "\",\"statusHex\":\"" + yt_paused + "\"}"));
    assert(broker.settle_armed());
    fake_now += 1100;
    broker.tick(fake_now);
    assert(sent.back() == "model-self-return-snapshot 2\n");
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":2,\"revision\":19,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,\"currentHex\":\"" + dmp_cur + "\",\"statusHex\":\"" + yt_paused + "\"}"));
    assert(sent.back() == "model-self-return 2 19\n");
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":3,\"detail\":\"launcher\"}"));
    assert(!broker.is_native() && broker.return_sent());

    // 3) Source generation ignored cleanly, then Generation 3 catalog browser app (100 Disney+).
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":3,\"detail\":\"source:HDMI1\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":20,\"kind\":0,\"valueHex\":\"dead\"}"));
    assert(!broker.failed());
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":4,\"detail\":\"launcher\"}"));

    fake_now += 5000;
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":4,\"detail\":\"100\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":4,\"revision\":21,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,\"currentHex\":\"" + dmp_cur + "\",\"statusHex\":\"" + yt_paused + "\"}"));
    assert(sent.back() == "admit 4 1\n");
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":4,\"detail\":\"100\"}"));
    assert(broker.handle_line("{\"stage\":\"native-model-snapshot\",\"generation\":4,\"revision\":21,\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":true,\"currentHex\":\"" + dmp_cur + "\",\"statusHex\":\"" + yt_paused + "\"}"));
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"launch\",\"generation\":4,\"detail\":\"100\"}"));
    assert(sent.back().find("model-launch 4 ") == 0);
    assert(sent.back().find(" 99 ") != std::string::npos);
    assert(sent.back().rfind(" 1\n") == sent.back().size() - 3);  // isGameApp == 1

    // 4) Fail-closed on revision regression.
    assert(!broker.handle_line("{\"stage\":\"native-model-event\",\"revision\":5,\"kind\":0,\"valueHex\":\"" + dmp_cur + "\"}"));
    assert(broker.failed());
    assert(sent.back() == "cancel\n");
}


static std::string snapshot_row(int gen, int rev, bool idle, const std::string& cur, const std::string& st) {
    return "{\"stage\":\"native-model-snapshot\",\"generation\":" + std::to_string(gen) + ",\"revision\":" + std::to_string(rev) +
           ",\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":" + (idle ? "true" : "false") +
           ",\"currentHex\":\"" + hex_encode(cur) + "\",\"statusHex\":\"" + hex_encode(st) + "\"}";
}
static std::string event_row(int rev, int kind, const std::string& value) {
    return "{\"stage\":\"native-model-event\",\"revision\":" + std::to_string(rev) + ",\"kind\":" + std::to_string(kind) +
           ",\"valueHex\":\"" + hex_encode(value) + "\"}";
}
static std::string cur_json(const std::string& session, const std::string& source, bool status_key = false) {
    return "{\"sessionId\":\"" + session + "\",\"sourceName\":\"" + source + "\"" +
           (status_key ? ",\"sourceStatus\":\"switched\"" : "") + "}";
}
static std::string st_json(const std::string& app, const std::string& status) {
    return "{\"appId\":\"" + app + "\",\"appStatus\":\"" + status + "\"}";
}

// Prepare -> admit -> baseline -> launch -> activation -> wait-return for one route.
static void launch_route(NativeBroker& b, std::vector<std::string>& sent, uint64_t& now, int gen, const std::string& route,
                         const std::string& idle_cur, const std::string& idle_st, int& rev) {
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":" + std::to_string(gen) + ",\"detail\":\"" + route + "\"}"));
    assert(b.handle_line(snapshot_row(gen, rev, true, idle_cur, idle_st)));
    assert(sent.back() == "admit " + std::to_string(gen) + " 1\n");
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":" + std::to_string(gen) + ",\"detail\":\"" + route + "\"}"));
    assert(b.handle_line(snapshot_row(gen, rev, true, idle_cur, idle_st)));
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"launch\",\"generation\":" + std::to_string(gen) + ",\"detail\":\"" + route + "\"}"));
    assert(sent.back().find("model-launch " + std::to_string(gen) + " " + std::to_string(now)) == 0);
    assert(b.handle_line("{\"stage\":\"native-model-submitted\",\"generation\":" + std::to_string(gen) + ",\"request\":" + std::to_string(100 + gen) + "}"));
    const std::string ts = std::to_string(now);
    assert(b.handle_line(event_row(++rev, 0, cur_json(ts, "browser", true))));
    assert(b.handle_line(event_row(++rev, 1, st_json(route, "started"))));
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":" + std::to_string(gen) + ",\"detail\":\"" + route + "\"}"));
    assert(b.handle_line(snapshot_row(gen, rev, false, cur_json(ts, "browser", true), st_json(route, "started"))));
    assert(sent.back() == "state " + std::to_string(gen) + " " + route + " " + std::to_string(rev) + " 1\n");
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":" + std::to_string(gen) + ",\"detail\":\"" + route + "\"}"));
    assert(b.is_native());
}

// MTK9655 behaviours fixed by rtype-cpu's field patch, plus side-loaded tiles end to end.
static void test_broker_mtk9655(const std::string& tmp) {
    const std::string root = tmp + "/k9655";
    assert(mkdir(root.c_str(), 0755) == 0);
    assert(mkdir((root + "/configs").c_str(), 0755) == 0);
    assert(mkdir((root + "/shadow1").c_str(), 0755) == 0);
    assert(mkdir((root + "/shadow2").c_str(), 0755) == 0);
    assert(mkdir((root + "/state").c_str(), 0700) == 0);
    write_file(root + "/AllAppsData", R"({"columns":[{"tiles":[
      {"appInfo":{"unifiedAppName":"100","url":"https://disneyplus.example/tv","openMode":"99","packaged":0,"configUrlDownload":0},"showInfo":{"title":"Disney+"}},
      {"appInfo":{"unifiedAppName":"1","url":"https://netflix.example","openMode":"98","packaged":0,"configUrlDownload":0},"showInfo":{"title":"Netflix"}},
      {"appInfo":{"unifiedAppName":"bogus id","url":"https://x.example","openMode":"98","packaged":0,"configUrlDownload":0},"showInfo":{"title":"Bad"}},
      "junk"
    ]}]})", 0644);
    write_file(root + "/appconfig_index.json", "[]", 0644);
    write_file(root + "/appinfo.json", "[]", 0644);
    write_file(root + "/configs/100_config.json", "{\"name\":\"disney\"}", 0640);
    write_file(root + "/Appinfo.json", R"({"AppInfo":[
      {"Id":"200","Title":"Installed","URL":"https://installed.example"},
      {"Id":"psx","Title":"PSX","URL":"file:///APPS/tiles/psx/index.html"},
      {"Id":"web","Title":"Open web","URL":"https://example.com/"},
      {"Id":"","Title":"Empty"}
    ]})", 0644);

    AppPaths ap;
    ap.catalog_path = root + "/AllAppsData";
    ap.config_index_path = root + "/appconfig_index.json";
    ap.packages_path = root + "/appinfo.json";
    ap.webengine_config_dir = root + "/configs";
    ap.shadow_dir_1 = root + "/shadow1";
    ap.shadow_dir_2 = root + "/shadow2";
    ap.installed_apps_path = root + "/Appinfo.json";
    ap.enforce_ownership = false;
    ap.skip_firmware_pins = true;

    // Tiles off (the default): inert, nothing listed or resolved.
    BrowserApps off(ap);
    assert(!off.resolve("tile_psx").valid);

    ap.side_loaded_tiles = kSideLoadedTilesLocal;
    BrowserApps ba(ap);
    ResolvedApp psx = ba.resolve("tile_psx");
    assert(psx.valid && psx.is_side_loaded && !psx.is_native && psx.store_type == 99 &&
           psx.url == "file:///APPS/tiles/psx/index.html" && psx.source_name == "browser");
    assert(!ba.resolve("tile_web").valid);   // outside the local policy
    assert(!ba.resolve("tile_nope").valid);
    ResolvedApp psx_launch;
    assert(ba.launch_fields(psx, psx_launch) && psx_launch.config == "{}" && !psx_launch.is_game_app);
    // Store apps are unchanged.
    ResolvedApp disney = ba.resolve("100");
    assert(disney.valid && !disney.is_side_loaded && disney.store_type == 99);

    // Catalogue: bad rows are skipped, not fatal; the tile is listed under its tile id.
    CatalogPaths cp;
    cp.cloud_path = root + "/AllAppsData";
    cp.installed_path = root + "/Appinfo.json";
    cp.backup_path = root + "/brugerInfo.json";
    cp.locked_path = root + "/lockedAppsData";
    cp.hotel_path = root + "/hotelLockedApp.txt";
    cp.enforce_ownership = false;
    picojson::value seed;
    assert(parse_json("{\"apps\":[],\"inputs\":[]}", seed));
    NativeCatalog cat(root + "/state", seed, cp, &ba);
    assert(cat.refresh());
    picojson::value pub;
    assert(parse_json(read_file(root + "/state/catalog.json"), pub));
    const picojson::array& apps = pub.get<picojson::object>().at("apps").get<picojson::array>();
    std::vector<std::string> ids;
    for (size_t i = 0; i < apps.size(); ++i) ids.push_back(apps[i].get<picojson::object>().at("id").get<std::string>());
    assert(ids.size() == 4 && ids[0] == "100" && ids[1] == "1" && ids[2] == "200" && ids[3] == "tile_psx");
    assert(apps[3].get<picojson::object>().at("launchable").get<bool>());
    assert(apps[3].get<picojson::object>().at("name").get<std::string>() == "PSX");
    assert(cat.skipped_rows() == 3 && cat.side_loaded_tiles() == 1 && cat.side_loaded_tiles_refused() == 2);
    NativeCatalog cat_off(root + "/state", seed, cp, &off);
    assert(cat_off.refresh());
    assert(parse_json(read_file(root + "/state/catalog.json"), pub));
    assert(pub.get<picojson::object>().at("apps").get<picojson::array>().size() == 3);

    // Appinfo.json owner: 314:713 (MTK9602) or 311:713 (MTK9655) via the alternate uid.
    FileReadPolicy own;
    own.check_uid = true;
    own.uid = getuid() + 1;
    std::string raw;
    assert(!read_file_checked(root + "/Appinfo.json", own, raw));
    own.allow_alt_uid = true;
    own.alt_uid = getuid();
    assert(read_file_checked(root + "/Appinfo.json", own, raw));

    std::vector<std::string> sent, logs;
    uint64_t now = 1800000000000ULL;
    NativeBroker::Callbacks cb;
    cb.send = [&](const std::string& line) { sent.push_back(line); };
    cb.qualify = [](const std::string&) { return true; };
    cb.now_ms = [&]() { return now; };
    cb.log_json = [&](const std::string& line) { logs.push_back(line); };

    // 1) Three-key current record admits a launch; ai_manager/registered is idle.
    int rev = 10;
    {
        NativeBroker b(cb, &ba, true);
        launch_route(b, sent, now, 1, "100", cur_json("1796349870282_NotUpdateLastSource", "dmp", true),
                     st_json("ai_manager", "registered"), rev);
        const std::string ts = std::to_string(now);
        // 2) Foreign status reports while ours runs are ignored and logged.
        assert(b.handle_line(event_row(++rev, 1, st_json("ambilight", "stopped"))));
        assert(b.handle_line(event_row(++rev, 1, st_json("DMP", "started"))));
        assert(!b.failed() && !b.settle_armed());
        bool logged = false;
        for (size_t i = 0; i < logs.size(); ++i) logged = logged || logs[i].find("native-status-ignored") != std::string::npos;
        assert(logged);
        // 3) Home: presses only, each twice, flags 249 -> one exit snapshot; the copy is ignored.
        assert(b.app_event_line(key_route("1", "61445", "102,63051,249")));
        assert(sent.back().find("model-exit-snapshot") != 0);
        assert(b.app_event_line(key_route("1", "61445", "102,63051,249")));
        assert(sent.back() == "model-exit-snapshot 1\n");
        size_t count = sent.size();
        assert(b.app_event_line(key_route("1", "61445", "102,63051,249")));
        assert(sent.size() == count);
        // The exit snapshot's status record names DMP while the source is still our launch: ours is kept.
        assert(b.handle_line(snapshot_row(1, rev, false, cur_json(ts, "browser", true), st_json("DMP", "started"))));
        assert(!b.failed());
    }
    // 4) A browser app (here a side-loaded tile) that closes itself: stopped, source still our launch -> state return.
    now += 10000;
    {
        NativeBroker b(cb, &ba, true);
        launch_route(b, sent, now, 2, "tile_psx", cur_json("1", "dmp", true), st_json("launcher", "registered"), rev);
        std::string launch;
        for (size_t i = 0; i < sent.size(); ++i) if (sent[i].find("model-launch 2 ") == 0) launch = sent[i];
        const std::string ts = std::to_string(now);
        assert(launch == "model-launch 2 " + ts + " 99 " + hex_encode("file:///APPS/tiles/psx/index.html") + " " + hex_encode("{}") + " 0\n");
        assert(b.handle_line(event_row(++rev, 1, st_json("tile_psx", "stopped"))));
        assert(b.settle_armed());
        now += 1100;
        b.tick(now);
        assert(sent.back() == "model-self-return-snapshot 2\n");
        assert(b.handle_line(snapshot_row(2, rev, true, cur_json(ts, "browser", true), st_json("tile_psx", "stopped"))));
        assert(sent.back() == "model-self-return 2 " + std::to_string(rev) + "\n");
    }
    // 5) A tile outside the profile's URL policy is never admitted.
    now += 10000;
    {
        NativeBroker b(cb, &ba, true);
        b.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":3,\"detail\":\"tile_web\"}");
        assert(b.handle_line(snapshot_row(3, rev, true, cur_json("1", "dmp"), st_json("launcher", "registered"))));
        assert(sent.back() == "admit 3 0\n");  // refused tile: not admitted
    }
    // 6) MTK9602 Home (press, release, flags 761) still works.
    now += 10000;
    {
        NativeBroker b(cb, &ba, true);
        launch_route(b, sent, now, 4, "100", cur_json("1", "dmp"), st_json("launcher", "registered"), rev);
        assert(b.app_event_line(key_route("1", "61445", "102,63051,761")));
        assert(sent.back().find("model-exit-snapshot") != 0);
        assert(b.app_event_line(key_route("2", "61445", "102,63051,761")));
        assert(sent.back() == "model-exit-snapshot 4\n");
    }
}

int main(int argc, char** argv) {
    assert(argc == 2);
    std::string tmp = argv[1];
    ModelProfile model;
    model.valid = true;
    GuardConfig guard;
    AppPaths paths;
    CatalogPaths catalog;
    for (const char* id : {"mtk9655-systemui", "mtk9602-hisenseui"}) {
        model.id = id;
        apply_model_profile(model, guard, paths, catalog);
        assert(paths.installed_apps_alt_owner == (model.id == "mtk9655-systemui"));
    }
    test_sha256(tmp);
    test_decode_model_object();
    test_app_profile_and_catalog(tmp);
    test_broker_lifecycles(tmp);
    test_route_keys();
    test_side_loaded_tiles();
    test_trusted_paths(tmp);
    test_reboot_marker_gate(tmp);
    test_broker_mtk9655(tmp);
    std::cout << "ALL_BROKER_TESTS_PASSED\n";
    return 0;
}
'''


class SupervisorBrokerTests(unittest.TestCase):
    def test_cpp_supervisor_components(self) -> None:
        with tempfile.TemporaryDirectory(prefix='alvidaa-sup-broker-') as td:
            src = Path(td) / 'harness.cpp'
            exe = Path(td) / 'harness'
            work = Path(td) / 'work'
            work.mkdir()
            src.write_text(CPP_HARNESS, encoding='utf-8')
            subprocess.run(
                ['g++', '-std=c++11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-I' + str(HERE), str(src), '-o', str(exe)],
                check=True,
                timeout=60,
            )
            res = subprocess.run([str(exe), str(work)], check=True, capture_output=True, text=True, timeout=30)
            self.assertIn('ALL_BROKER_TESTS_PASSED', res.stdout)


if __name__ == '__main__':
    unittest.main()
