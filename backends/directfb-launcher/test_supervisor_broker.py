#!/usr/bin/env python3
"""Offline host unit tests for supervisor C++11 headers: sha256, hex_json, app_profile, catalog, broker."""

import subprocess
import tempfile
import unittest
from pathlib import Path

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
    // A read-only view of writable storage is not an immutable system partition.
    const std::string ro_bind = "17 9 8:1 / /opt ro,nosuid shared:1 - ext4 /dev/a rw,data=ordered\n";
    const std::string ro_fs = "18 9 8:1 / /opt ro - ext4 /dev/a ro,data=ordered\n";
    const std::string ro_erofs = "19 9 8:2 / /mnt/tvroot ro - erofs /dev/block/dm-0 ro\n";
    const std::string ro_erofs_bind = "20 9 8:2 / /mnt/tvroot ro - erofs /dev/block/dm-0 rw\n";
    assert(!readonly_system_mount(ro_bind + ro_fs + ro_erofs + ro_erofs_bind, "17"));
    assert(readonly_system_mount(ro_bind + ro_fs + ro_erofs + ro_erofs_bind, "18"));
    assert(readonly_system_mount(ro_bind + ro_fs + ro_erofs + ro_erofs_bind, "19"));
    assert(!readonly_system_mount(ro_bind + ro_fs + ro_erofs + ro_erofs_bind, "20"));
    assert(!readonly_system_mount(ro_bind + ro_fs + ro_erofs + ro_erofs_bind, "21"));
    assert(!readonly_system_mount("18 9 8:1 / /opt rw - ext4 /dev/a ro\n", "18"));
    // Owner decision: only the mount root of a vendor data partition may be writable by others.
    const std::string data = "30 17 179:39 / /var/local rw,relatime - ext4 /dev/mmcblk0p39 rw\n"
                             "31 17 179:39 /sub /var/bind rw - ext4 /dev/mmcblk0p39 rw\n";
    assert(mount_root_dir(data, "30", "/var/local"));
    assert(!mount_root_dir(data, "30", "/var/local/alvidaa"));
    assert(!mount_root_dir(data, "31", "/var/bind"));
    assert(!mount_root_dir(data, "32", "/var/local"));
    assert(!mount_root_dir("17 0 253:0 / / rw - ext4 /dev/root rw\n", "17", "/"));
    // A world-writable directory that is not a mount root stays untrusted, links in it too.
    assert(!vendor_data_root(base + "/open", [&] { struct stat s = {}; lstat((base + "/open").c_str(), &s); return s; }()));
    assert(!resolve_trusted_path(base + "/nope/../open/link", me, out, err));
    assert(!resolve_trusted_path(base + "/mnt/tvroot/opt/hisenseUI/startgui.sh/else", me, out, err));
    assert(chmod((base + "/open").c_str(), 01777) == 0);
    assert(!resolve_trusted_path(base + "/open/missing", me, out, err));
    assert(mkfifo((base + "/pipe").c_str(), 0600) == 0);
    assert(!resolve_trusted_path(base + "/pipe", me, out, err));
    // Loops end.
    assert(symlink((base + "/loop").c_str(), (base + "/loop").c_str()) == 0);
    assert(!resolve_trusted_path(base + "/loop/x", me, out, err));
    assert(!resolve_trusted_path("relative/path", me, out, err));

    // GuardConfig aliases: literal plus resolution; mountinfo matches the real path.
    GuardConfig cfg;
    cfg.trusted_path_uid = me;
    cfg.startgui_path = base + "/opt/hisenseUI/startgui.sh";
    cfg.secure_exec_path = base + "/mnt/tvroot/opt/hisenseUI/startgui.sh";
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
    const std::string dest = tmp + "/state/catalog.json", other = tmp + "/unrelated";
    write_file(other, "original", 0600);
    assert(link(other.c_str(), dest.c_str()) == 0);
    assert(cat.publish(seed.serialize()) && read_file(dest) == seed.serialize());
    struct stat st = {};
    assert(read_file(other) == "original" && stat(other.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
    assert(unlink(dest.c_str()) == 0 && mkfifo(dest.c_str(), 0600) == 0);
    assert(cat.publish(seed.serialize()) && read_file(dest) == seed.serialize());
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

    // 5) Only the requested source/session identifies a native route, not the status reporter.
    {
        NativeBroker p(cb, &ba, true);
        auto ev = [&](int rev, int kind, const std::string& hex) {
            return "{\"stage\":\"native-model-event\",\"revision\":" + std::to_string(rev) + ",\"kind\":" + std::to_string(kind) + ",\"valueHex\":\"" + hex + "\"}";
        };
        auto snap = [&](int rev, bool idle, const std::string& cur, const std::string& st) {
            return "{\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":" + std::to_string(rev) +
                   ",\"policy\":true,\"profileProvided\":true,\"idleAppsStopped\":" + (idle ? "true" : "false") +
                   ",\"currentHex\":\"" + cur + "\",\"statusHex\":\"" + st + "\"}";
        };
        auto st = [](const char* id, const char* state) {
            return hex_encode(std::string("{\"appId\":\"") + id + "\",\"appStatus\":\"" + state + "\"}");
        };
        const std::string state_row = "{\"stage\":\"session\",\"action\":\"state\",\"generation\":1,\"detail\":\"2\"}";
        assert(p.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":1,\"detail\":\"2\"}"));
        assert(p.handle_line(snap(30, true, idle_cur, idle_st)));
        assert(sent.back() == "admit 1 1\n");
        assert(p.handle_line(state_row));
        assert(p.handle_line(snap(30, true, idle_cur, idle_st)));
        assert(p.handle_line("{\"stage\":\"session\",\"action\":\"launch\",\"generation\":1,\"detail\":\"2\"}"));
        assert(p.handle_line("{\"stage\":\"native-model-submitted\",\"generation\":1,\"request\":7}"));
        const std::string cur = hex_encode("{\"sessionId\":\"" + std::to_string(fake_now) + "\",\"sourceName\":\"amazon\"}");
        const std::string hdmi = hex_encode("{\"sessionId\":\"" + std::to_string(fake_now) + "\",\"sourceName\":\"HDMI1\"}");
        assert(p.handle_line(ev(31, 0, hdmi)));
        assert(p.handle_line(ev(32, 1, st("AMAZON", "started"))));
        assert(p.handle_line(state_row));
        assert(p.handle_line(snap(32, false, hdmi, st("AMAZON", "started"))));
        assert(sent.back() == "state 1 none 32 1\n");
        const std::string old = hex_encode("{\"sessionId\":\"previous\",\"sourceName\":\"amazon\"}");
        assert(p.handle_line(ev(33, 0, old)));
        assert(p.handle_line(state_row));
        assert(p.handle_line(snap(33, false, old, st("AMAZON", "started"))));
        assert(sent.back() == "state 1 none 33 1\n");
        assert(p.handle_line(ev(34, 0, cur)));
        assert(p.handle_line(state_row));
        assert(p.handle_line(snap(34, false, cur, st("opaque-reporter", "started"))));
        assert(sent.back() == "state 1 2 34 1\n");
        assert(p.handle_line("{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":1,\"detail\":\"2\"}"));
        assert(p.is_native());
        assert(p.handle_line(ev(35, 1, st("another-reporter", "paused"))));
        assert(!p.settle_armed());
        assert(p.handle_line(ev(36, 0, hdmi)));
        assert(!p.settle_armed());
        const std::string home = hex_encode("{\"sessionId\":\"local_app_7\",\"sourceName\":\"dmp\"}");
        assert(p.handle_line(ev(37, 0, home)));
        assert(p.settle_armed());
        p.tick(fake_now + 5000);
        assert(sent.back() == "model-self-return-snapshot 1\n");
        assert(p.handle_line(snap(37, true, home, st("another-reporter", "paused"))));
        assert(sent.back() == "model-self-return 1 37\n");
    }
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

    auto qda_admits = [&](const char* profile, const char* source, const char* id, const char* state, bool resident_idle) {
        NativeBroker b(cb, &ba, true, profile);
        assert(b.handle_line(R"({"stage":"session","action":"prepare","generation":1,"detail":"100"})"));
        assert(b.handle_line(snapshot_row(1, 10, resident_idle, cur_json("1", source), st_json(id, state))));
        return sent.back() == "admit 1 1\n";
    };
    const char* p = "mtk9602-hisenseui";
    assert(qda_admits(p, "dmp", "QDA", "paused", true));
    assert(!qda_admits("mtk9655-systemui", "dmp", "QDA", "paused", true));
    assert(!qda_admits(p, "HDMI1", "QDA", "paused", true));
    assert(!qda_admits(p, "dmp", "QDA", "started", true));
    assert(!qda_admits(p, "dmp", "other", "paused", true));
    assert(!qda_admits(p, "dmp", "QDA", "paused", false));
    // MTK9655 light standby wake leaves phoenix/started in the shared status record.
    assert(qda_admits("mtk9655-systemui", "None", "phoenix", "started", true));
    assert(!qda_admits("mtk9655-systemui", "None", "phoenix", "paused", true));
    assert(!qda_admits("mtk9655-systemui", "None", "phoenix", "started", false));
    // Fallback without APM INI: remoteapp_biz_client/registered is admitted, paused is not.
    assert(qda_admits(p, "None", "remoteapp_biz_client", "registered", true));
    assert(!qda_admits(p, "None", "remoteapp_biz_client", "paused", true));

    // BRA (ISDB-Tb) MTK9602 (70A6K P1124): resident ginga=started on a resting source
    // (None/dmp) is idle on mtk9602-hisenseui and auto-hisenseui profiles, while active
    // sources, non-started ginga, other profiles, idleAppsStopped=false, and real
    // foreground apps (netflix/youtube/amazon) still refuse admission.
    for (const char* gp : {"mtk9602-hisenseui", "auto-hisenseui"}) {
        assert(qda_admits(gp, "None", "ginga", "started", true));
        assert(qda_admits(gp, "dmp", "ginga", "started", true));
        assert(!qda_admits(gp, "TV", "ginga", "started", true));
        assert(!qda_admits(gp, "HDMI1", "ginga", "started", true));
        assert(!qda_admits(gp, "None", "ginga", "paused", true));
        assert(!qda_admits(gp, "None", "ginga", "started", false));
    }
    assert(!qda_admits("mtk9655-systemui", "None", "ginga", "started", true));
    assert(!qda_admits(p, "None", "netflix", "started", true));
    assert(!qda_admits(p, "None", "youtube", "started", true));
    assert(!qda_admits(p, "None", "amazon", "started", true));

    // Full vendor app launch + clean return starting from ginga=started idle state.
    {
        int ginga_rev = 40;
        NativeBroker b(cb, &ba, true, "auto-hisenseui");
        launch_route(b, sent, now, 1, "100", cur_json("1", "None"), st_json("ginga", "started"), ginga_rev);
        const std::string launch_ts = std::to_string(now);
        assert(b.app_event_line(key_route("1", "61445", "102,63051,761")));
        assert(b.app_event_line(key_route("2", "61445", "102,63051,761")));
        assert(!b.failed() && sent.back() == "model-exit-snapshot 1\n");
        now += 5000;
        const std::string exit_ts = std::to_string(now);
        assert(b.handle_line(snapshot_row(1, ginga_rev, false, cur_json(launch_ts, "browser"), st_json("100", "started"))));
        std::string last_src = hex_encode("{\"type\":\"lastsource\",\"sourceType\":\"launcher\",\"id\":\"206\",\"name\":\"launcher\"}");
        assert(b.app_event_line("{\"callback\":\"exit-profile\",\"a\":\"" + last_src + "\",\"b\":\"" + hex_encode("HDMI1") + "\",\"c\":\"" + hex_encode("1") + "\"}"));
        assert(!b.failed() && sent.back() == "model-exit 1 " + exit_ts + "\n");
        assert(b.handle_line("{\"stage\":\"native-exit-submitted\",\"generation\":1,\"request\":41}"));
        assert(b.handle_line("{\"stage\":\"native-model-event\",\"revision\":" + std::to_string(++ginga_rev) + ",\"kind\":2,\"request\":41,\"code\":0}"));
        assert(b.handle_line(event_row(++ginga_rev, 0, cur_json(exit_ts, "None"))));
        assert(b.handle_line(event_row(++ginga_rev, 1, st_json("100", "stopped"))));
        std::string stop_evt = hex_encode("{\"type\":\"AppStatus\",\"source\":\"browser\",\"status\":\"stopped\",\"subAppId\":\"100\",\"parentId\":\"206\",\"exitway\":\"exitByApm\"}");
        assert(b.app_event_line("{\"callback\":\"event\",\"a\":\"" + hex_encode("browser") + "\",\"b\":\"" + hex_encode("launcher") + "\",\"c\":\"" + stop_evt + "\"}"));
        assert(!b.failed() && sent.back() == "model-return-snapshot 1\n");
        assert(b.handle_line(snapshot_row(1, ginga_rev, true, cur_json(exit_ts, "None"), st_json("100", "stopped"))));
        assert(!b.failed() && sent.back() == "model-return 1 " + std::to_string(ginga_rev) + "\n");
        assert(b.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":2,\"detail\":\"launcher\"}"));
        assert(!b.failed() && !b.is_native() && b.return_sent());

        // Subsequent launch also succeeds when ginga=started reappears on idle Home.
        now += 5000;
        assert(b.handle_line(R"({"stage":"session","action":"prepare","generation":2,"detail":"100"})"));
        assert(b.handle_line(snapshot_row(2, ginga_rev, true, cur_json(exit_ts, "None"), st_json("ginga", "started"))));
        assert(!b.failed() && sent.back() == "admit 2 1\n");
    }
    sent.clear(); logs.clear();

    // APM INI bgAppType parsing: collects bgAppType identifiers, excludes foreground apps & overlaps.
    const std::string sample_apm_ini =
        "# comment\n"
        "[hotkey]\n"
        "netflix = 1\n\n"
        "[Youtube]\n"
        "uiname = youtube\n"
        "vendor_name = youtube\n"
        "process_name = shared_proc\n"
        "app_type = nativeType\n\n"
        "[browser]\n"
        "uiname = browser\n"
        "app_type = browserType\n\n"
        "[remoteapp_biz_client]\n"
        "uiname = remoteapp_biz_client\n"
        "vendor_name = remoteapp_biz_client\n"
        "process_name = remoteapp_biz_client\n"
        "app_type = bgAppType\n\n"
        "[MessageChannel]\r\n"
        "uiname = MessageChannel\r\n"
        "vendor_name = LauncherService\r\n"
        "process_name = shared_proc\r\n"
        "app_type = bgAppType\r\n\n"
        "[avsservice]\n"
        "uiname = avsservice\n"
        "app_type = bgAppType\n";
    std::set<std::string> bg_apps = parse_apm_bg_apps(sample_apm_ini);
    assert(bg_apps.count("remoteapp_biz_client") == 1);
    assert(bg_apps.count("MessageChannel") == 1);
    assert(bg_apps.count("LauncherService") == 1);
    assert(bg_apps.count("avsservice") == 1);
    assert(bg_apps.count("Youtube") == 0 && bg_apps.count("youtube") == 0);
    assert(bg_apps.count("browser") == 0 && bg_apps.count("hotkey") == 0);
    assert(bg_apps.count("shared_proc") == 0);  // claimed by foreground Youtube too

    auto bg_admits = [&](const char* id, const char* state, bool resident_idle) {
        NativeBroker b(cb, &ba, true, p);
        b.set_bg_apps(bg_apps);
        assert(b.handle_line(R"({"stage":"session","action":"prepare","generation":1,"detail":"100"})"));
        assert(b.handle_line(snapshot_row(1, 10, resident_idle, cur_json("1", "None"), st_json(id, state))));
        return sent.back() == "admit 1 1\n";
    };
    assert(bg_admits("remoteapp_biz_client", "registered", true));
    assert(bg_admits("avsservice", "started", true));
    assert(bg_admits("LauncherService", "paused", true));
    assert(!bg_admits("remoteapp_biz_client", "registered", false));
    assert(!bg_admits("youtube", "started", true));
    assert(!bg_admits("other", "paused", true));
    sent.clear(); logs.clear();

    // bgAppType status writes while a foreground app is active are ignored as foreign.
    {
        int bg_rev = 5;
        NativeBroker b(cb, &ba, true, p);
        b.set_bg_apps(bg_apps);
        launch_route(b, sent, now, 1, "100", cur_json("1", "None"), st_json("remoteapp_biz_client", "registered"), bg_rev);
        const std::string ts = std::to_string(now);
        assert(b.handle_line(event_row(++bg_rev, 1, st_json("avsservice", "registered"))));
        assert(b.handle_line(event_row(++bg_rev, 1, st_json("LauncherService", "started"))));
        assert(!b.failed() && !b.settle_armed());
        assert(b.app_event_line(key_route("1", "61445", "102,63051,761")));
        assert(b.app_event_line(key_route("2", "61445", "102,63051,761")));
        assert(sent.back() == "model-exit-snapshot 1\n");
        assert(b.handle_line(snapshot_row(1, bg_rev, false, cur_json(ts, "browser"), st_json("avsservice", "registered"))));
        assert(!b.failed());
    }
    now += 10000;
    sent.clear(); logs.clear();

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
    // 7) Direct in-app hotkey switch (app-switch): active generation requests exit snapshot;
    //    stale generation is ignored; malformed generation fails closed.
    now += 10000;
    {
        NativeBroker b(cb, &ba, true);
        launch_route(b, sent, now, 5, "100", cur_json("1", "dmp"), st_json("launcher", "registered"), rev);
        size_t before = sent.size();
        // Stale generation is ignored without failing the broker.
        assert(b.app_event_line("{\"callback\":\"app-switch\",\"a\":\"" + hex_encode("4") + "\",\"b\":\"" + hex_encode("1") + "\"}"));
        assert(!b.failed() && sent.size() == before);
        // Matching generation triggers clean exit snapshot.
        assert(b.app_event_line("{\"callback\":\"app-switch\",\"a\":\"" + hex_encode("5") + "\",\"b\":\"" + hex_encode("1") + "\"}"));
        assert(!b.failed() && sent.back() == "model-exit-snapshot 5\n");
    }
    now += 10000;
    {
        NativeBroker b(cb, &ba, true);
        launch_route(b, sent, now, 6, "100", cur_json("1", "dmp"), st_json("launcher", "registered"), rev);
        // Malformed generation fails closed while exit is still pending/active.
        assert(!b.app_event_line("{\"callback\":\"app-switch\",\"a\":\"" + hex_encode("not-a-number") + "\",\"b\":\"\"}"));
        assert(b.failed());
    }
    // 8) Active-app exit/return uses qualify_active (omitting launch memory-floor):
    //    even if qualify() drops false while heavy apps are resident, exiting the
    //    running app returns cleanly in place; new launch admission stays refused,
    //    and qualify_active=false still fails closed.
    now += 10000;
    {
        bool launch_ok = true;
        bool active_ok = true;
        NativeBroker::Callbacks mcb = cb;
        mcb.qualify = [&](const std::string&) { return launch_ok; };
        mcb.qualify_active = [&](const std::string&) { return active_ok; };
        NativeBroker b(mcb, &ba, true);
        launch_route(b, sent, now, 7, "100", cur_json("1", "dmp"), st_json("launcher", "registered"), rev);
        const std::string launch_ts = std::to_string(now);
        // Resident apps push MemAvailable below launch floor.
        launch_ok = false;
        assert(b.app_event_line(key_route("1", "61445", "102,63051,761")));
        assert(b.app_event_line(key_route("2", "61445", "102,63051,761")));
        assert(!b.failed() && sent.back() == "model-exit-snapshot 7\n");
        now += 5000;
        std::string exit_ts = std::to_string(now);
        assert(b.handle_line(snapshot_row(7, rev, false, cur_json(launch_ts, "browser", true), st_json("100", "started"))));
        std::string last_src = hex_encode("{\"type\":\"lastsource\",\"sourceType\":\"launcher\",\"id\":\"206\",\"name\":\"launcher\"}");
        assert(b.app_event_line("{\"callback\":\"exit-profile\",\"a\":\"" + last_src + "\",\"b\":\"" + hex_encode("HDMI1") + "\",\"c\":\"" + hex_encode("7") + "\"}"));
        assert(!b.failed() && sent.back() == "model-exit 7 " + exit_ts + "\n");
        assert(b.handle_line("{\"stage\":\"native-exit-submitted\",\"generation\":7,\"request\":91}"));
        assert(b.handle_line("{\"stage\":\"native-model-event\",\"revision\":" + std::to_string(++rev) + ",\"kind\":2,\"request\":91,\"code\":0}"));
        assert(b.handle_line(event_row(++rev, 0, cur_json(exit_ts, "None"))));
        assert(b.handle_line(event_row(++rev, 1, st_json("100", "stopped"))));
        std::string stop_evt = hex_encode("{\"type\":\"AppStatus\",\"source\":\"browser\",\"status\":\"stopped\",\"subAppId\":\"100\",\"parentId\":\"206\",\"exitway\":\"exitByApm\"}");
        assert(b.app_event_line("{\"callback\":\"event\",\"a\":\"" + hex_encode("browser") + "\",\"b\":\"" + hex_encode("launcher") + "\",\"c\":\"" + stop_evt + "\"}"));
        assert(!b.failed() && sent.back() == "model-return-snapshot 7\n");
        assert(b.handle_line(snapshot_row(7, rev, true, cur_json(exit_ts, "None"), st_json("100", "stopped"))));
        assert(!b.failed() && sent.back() == "model-return 7 " + std::to_string(rev) + "\n");
        assert(b.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":8,\"detail\":\"launcher\"}"));
        assert(!b.failed() && !b.is_native() && b.return_sent());

        // While launch_ok stays false, admitting a NEW launch is refused cleanly without failing the broker.
        assert(b.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":8,\"detail\":\"100\"}"));
        assert(b.handle_line(snapshot_row(8, rev, true, cur_json(exit_ts, "None"), st_json("100", "stopped"))));
        assert(!b.failed() && sent.back() == "admit 8 0\n");
        assert(b.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":9,\"detail\":\"launcher\"}"));

        // If qualify_active itself fails (e.g. stock UI present), exit fails closed.
        launch_ok = true;
        now += 5000;
        launch_route(b, sent, now, 9, "100", cur_json(exit_ts, "None"), st_json("100", "stopped"), rev);
        active_ok = false;
        b.app_event_line("{\"callback\":\"app-switch\",\"a\":\"" + hex_encode("9") + "\",\"b\":\"" + hex_encode("1") + "\"}");
        assert(b.failed());
    }
    // 9) Exit with each physical input current, HDMI4 included (100U7SAU, MTK9655,
    //    has four HDMI ports); an unknown input still fails closed.
    for (const char* input : {"TV", "AVS", "HDMI1", "HDMI2", "HDMI3", "HDMI4", "HDMI5"}) {
        now += 10000;
        NativeBroker b(cb, &ba, true);
        launch_route(b, sent, now, 7, "100", cur_json("1", "dmp"), st_json("launcher", "registered"), rev);
        const std::string launch_ts = std::to_string(now);
        assert(b.app_event_line(key_route("1", "61445", "102,63051,761")));
        assert(b.app_event_line(key_route("2", "61445", "102,63051,761")));
        assert(!b.failed() && sent.back() == "model-exit-snapshot 7\n");
        now += 5000;
        assert(b.handle_line(snapshot_row(7, rev, false, cur_json(launch_ts, "browser", true), st_json("100", "started"))));
        std::string last_src = hex_encode("{\"type\":\"lastsource\",\"sourceType\":\"launcher\",\"id\":\"206\",\"name\":\"launcher\"}");
        b.app_event_line("{\"callback\":\"exit-profile\",\"a\":\"" + last_src + "\",\"b\":\"" + hex_encode(input) + "\",\"c\":\"" + hex_encode("7") + "\"}");
        const bool known = std::string(input) != "HDMI5";
        if (b.failed() == known) fprintf(stderr, "exit with input %s: failed=%d\n", input, int(b.failed()));
        assert(b.failed() == !known);
        if (known) assert(sent.back() == "model-exit 7 " + std::to_string(now) + "\n");
    }
}

static void test_native_apps_and_runner(const std::string& tmp) {
    // 1) ID / route / path / env validators.
    assert(is_valid_native_app_id("demo"));
    assert(is_valid_native_app_id("retro_arch-2"));
    assert(!is_valid_native_app_id(""));
    assert(!is_valid_native_app_id("_bad"));
    assert(!is_valid_native_app_id("-bad"));
    assert(!is_valid_native_app_id("Upper"));
    assert(!is_valid_native_app_id("bad/id"));
    assert(is_native_app_route("native_demo"));
    assert(native_app_id_from_route("native_demo") == "demo");
    assert(!is_native_app_route("native_"));
    assert(!is_native_app_route("tile_demo"));
    assert(!is_native_app_route("100"));
    assert(is_safe_native_rel_path("bin/app"));
    assert(!is_safe_native_rel_path("/bin/app"));
    assert(!is_safe_native_rel_path("../bin/app"));
    assert(!is_safe_native_rel_path("a//b"));
    assert(is_safe_native_env_kv("SDL_VIDEODRIVER", "directfb"));
    assert(!is_safe_native_env_kv("LD_PRELOAD", "/tmp/x.so"));
    assert(!is_safe_native_env_kv("ALVIDAA_IPC_QUEUE", "lmq"));
    assert(!is_safe_native_env_kv("PATH", "/tmp"));
    assert(!is_safe_native_env_kv("lower", "1"));

    // 2) Manifest loading & scanning.
    const std::string apps_dir = tmp + "/native_apps";
    std::vector<NativeAppManifest> scanned;
    size_t refused = 99;
    assert(scan_native_apps(apps_dir, getuid(), false, scanned, &refused) == 0 && refused == 0);

    assert(mkdir(apps_dir.c_str(), 0755) == 0);
    // Valid app "alpha" with libraryPaths, args, env, root, ignore.
    assert(mkdir((apps_dir + "/alpha").c_str(), 0755) == 0);
    assert(mkdir((apps_dir + "/alpha/bin").c_str(), 0755) == 0);
    assert(mkdir((apps_dir + "/alpha/lib").c_str(), 0755) == 0);
    write_file(apps_dir + "/alpha/bin/run", "#!/bin/sh\nexit 0\n", 0755);
    std::string fra1_icon("FRA1", 4);
    const unsigned char fra1_dims[8] = {2, 0, 0, 0, 2, 0, 0, 0};
    fra1_icon.append(reinterpret_cast<const char*>(fra1_dims), 8);
    fra1_icon.append(16, '\x7f');
    write_file(apps_dir + "/alpha/icon.rgba", fra1_icon, 0644);
    write_file(apps_dir + "/alpha/app.json",
               R"({"schema":1,"id":"alpha","name":"Alpha App","exec":"bin/run","args":["--fast"],"libraryPaths":["lib"],"env":{"FOO":"bar"},"runAs":"root","homeKey":"ignore","icon":"icon.png"})",
               0644);
    // Valid app "beta" with defaults (runAs=ui, homeKey=sigterm).
    assert(mkdir((apps_dir + "/beta").c_str(), 0755) == 0);
    write_file(apps_dir + "/beta/demo", "#!/bin/sh\nexit 0\n", 0755);
    write_file(apps_dir + "/beta/app.json",
               R"({"schema":1,"id":"beta","name":"Beta App","exec":"demo"})", 0644);

    // Invalid apps that must be refused:
    // - bad schema
    assert(mkdir((apps_dir + "/bad_schema").c_str(), 0755) == 0);
    write_file(apps_dir + "/bad_schema/run", "#!/bin/sh\n", 0755);
    write_file(apps_dir + "/bad_schema/app.json",
               R"({"schema":2,"id":"bad_schema","name":"Bad","exec":"run"})", 0644);
    // - non-executable binary
    assert(mkdir((apps_dir + "/no_exec").c_str(), 0755) == 0);
    write_file(apps_dir + "/no_exec/run", "#!/bin/sh\n", 0644);
    write_file(apps_dir + "/no_exec/app.json",
               R"({"schema":1,"id":"no_exec","name":"NoExec","exec":"run"})", 0644);
    // - symlink escape
    write_file(tmp + "/outside_bin", "#!/bin/sh\n", 0755);
    assert(mkdir((apps_dir + "/sym_escape").c_str(), 0755) == 0);
    assert(symlink((tmp + "/outside_bin").c_str(), (apps_dir + "/sym_escape/run").c_str()) == 0);
    write_file(apps_dir + "/sym_escape/app.json",
               R"({"schema":1,"id":"sym_escape","name":"Escape","exec":"run"})", 0644);
    // - disallowed env
    assert(mkdir((apps_dir + "/bad_env").c_str(), 0755) == 0);
    write_file(apps_dir + "/bad_env/run", "#!/bin/sh\n", 0755);
    write_file(apps_dir + "/bad_env/app.json",
               R"({"schema":1,"id":"bad_env","name":"BadEnv","exec":"run","env":{"LD_PRELOAD":"/tmp/x.so"}})", 0644);
    // - world-writable exec
    assert(mkdir((apps_dir + "/ww_exec").c_str(), 0755) == 0);
    write_file(apps_dir + "/ww_exec/run", "#!/bin/sh\n", 0777);
    write_file(apps_dir + "/ww_exec/app.json",
               R"({"schema":1,"id":"ww_exec","name":"WW","exec":"run"})", 0644);

    assert(scan_native_apps(apps_dir, getuid(), false, scanned, &refused) == 2);
    assert(refused == 5);
    assert(scanned[0].id == "alpha" && scanned[0].tile_id == "native_alpha" &&
           scanned[0].run_as == "root" && scanned[0].home_key == "ignore" &&
           scanned[0].args.size() == 1 && scanned[0].library_paths.size() == 1 &&
           scanned[0].env.at("FOO") == "bar" && !scanned[0].icon_abs.empty());
    assert(scanned[1].id == "beta" && scanned[1].tile_id == "native_beta" &&
           scanned[1].run_as == "ui" && scanned[1].home_key == "sigterm" &&
           scanned[1].icon_abs.empty());

    // 3) NativeCatalog includes native_<id> tiles as launchable and unlocked,
    // stages valid FRA icons as photo_<sha256>.rgba, and cleans them up on removal.
    const std::string cat_state = tmp + "/native_cat_state";
    assert(mkdir(cat_state.c_str(), 0700) == 0);
    CatalogPaths cp;
    cp.cloud_path = tmp + "/AllAppsData";
    cp.installed_path = tmp + "/Appinfo.json";
    cp.backup_path = tmp + "/brugerInfo.json";
    cp.locked_path = tmp + "/lockedAppsData";
    cp.hotel_path = tmp + "/hotelLockedApp.txt";
    cp.enforce_ownership = false;
    picojson::value seed;
    assert(parse_json("{\"apps\":[{\"id\":\"42\"}],\"inputs\":[]}", seed));
    NativeCatalog cat(cat_state, seed, cp, nullptr);
    cat.set_native_apps_dir(apps_dir, getuid());
    assert(cat.refresh());
    assert(cat.native_apps() == 2 && cat.native_apps_refused() == 5);
    picojson::value pub;
    assert(parse_json(read_file(cat_state + "/catalog.json"), pub) && pub.is<picojson::object>());
    const picojson::array& apps = pub.get<picojson::object>().at("apps").get<picojson::array>();
    bool saw_alpha = false, saw_beta = false;
    std::string alpha_icon_key;
    for (size_t i = 0; i < apps.size(); ++i) {
        const picojson::object& a = apps[i].get<picojson::object>();
        const std::string id = a.at("id").get<std::string>();
        if (id == "native_alpha") {
            assert(a.at("name").get<std::string>() == "Alpha App");
            assert(a.at("launchable").get<bool>() && !a.at("locked").get<bool>());
            assert(a.count("iconKey") == 1);
            alpha_icon_key = a.at("iconKey").get<std::string>();
            assert(alpha_icon_key.compare(0, 6, "photo_") == 0);
            assert(read_file(cat_state + "/" + alpha_icon_key + ".rgba") == fra1_icon);
            saw_alpha = true;
        } else if (id == "native_beta") {
            assert(a.at("name").get<std::string>() == "Beta App");
            assert(a.at("launchable").get<bool>() && !a.at("locked").get<bool>());
            assert(a.count("iconKey") == 0);
            saw_beta = true;
        }
    }
    assert(saw_alpha && saw_beta);
    // Removing icon.rgba drops iconKey and unlinks the staged photo_<sha256>.rgba.
    assert(unlink((apps_dir + "/alpha/icon.rgba").c_str()) == 0);
    assert(cat.refresh());
    struct stat stale_st = {};
    assert(lstat((cat_state + "/" + alpha_icon_key + ".rgba").c_str(), &stale_st) != 0);
    assert(parse_json(read_file(cat_state + "/catalog.json"), pub) && pub.is<picojson::object>());
    const picojson::array& apps2 = pub.get<picojson::object>().at("apps").get<picojson::array>();
    for (size_t i = 0; i < apps2.size(); ++i) {
        const picojson::object& a = apps2[i].get<picojson::object>();
        if (a.at("id").get<std::string>() == "native_alpha") {
            assert(a.count("iconKey") == 0);
        }
    }

    // 4) NativeAppRunner lifecycle tests (mocked spawn/kill/waitpid).
    std::vector<std::string> sent;
    std::vector<std::string> logs;
    std::vector<std::pair<pid_t, int> > signals_sent;
    uint64_t now = 10000;
    bool child_exited = false;
    int child_status = 0;
    pid_t next_pid = 4242;
    int forced_spawn_err = 0;

    NativeAppRunner::Callbacks rcb;
    rcb.send = [&](const std::string& l) { sent.push_back(l); };
    rcb.qualify = []() { return true; };
    rcb.now_ms = [&]() { return now; };
    rcb.log_json = [&](const std::string& l) { logs.push_back(l); };
    rcb.spawn = [&](const NativeAppManifest&, const std::string&, int& err_out) -> pid_t {
        if (forced_spawn_err != 0) {
            err_out = forced_spawn_err;
            return -1;
        }
        return next_pid++;
    };
    rcb.kill_pgid = [&](pid_t pid, int sig) -> int {
        signals_sent.push_back(std::make_pair(pid, sig));
        return 0;
    };
    rcb.wait_pid = [&](pid_t pid, int* st, int) -> pid_t {
        if (child_exited) {
            if (st) *st = child_status;
            return pid;
        }
        return 0;
    };

    NativeAppRunnerConfig rcfg;
    rcfg.apps_dir = apps_dir;
    rcfg.runtime_dir = tmp;
    rcfg.trusted_uid = getuid();
    rcfg.enforce_ownership = false;
    rcfg.kill_grace_ms = 2500;

    auto send_session = [](NativeAppRunner& r, const std::string& json) {
        picojson::value v;
        assert(parse_json(json, v) && v.is<picojson::object>());
        return r.handle(v.get<picojson::object>());
    };

    NativeAppRunner runner(rcb, rcfg);

    // 4a) Unknown/refused app is denied cleanly.
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":1,\"detail\":\"native_bad_env\"}"));
    assert(sent.back() == "admit 1 0\n" && !runner.is_active());

    // 4b) Happy launch of beta (homeKey=sigterm), Exit ignored, Home triggers SIGTERM -> SIGKILL escalation.
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":2,\"detail\":\"native_beta\"}"));
    assert(sent.back() == "admit 2 1\n" && runner.is_active());
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":2,\"detail\":\"native_beta\"}"));
    assert(sent.back() == "state 2 none 1 1\n");
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"launch\",\"generation\":2,\"detail\":\"native_beta\"}"));
    assert(sent.back() == "launch 2 1\n" && runner.child_pid() == 4242);
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":2,\"detail\":\"native_beta\"}"));
    assert(sent.back() == "state 2 native_beta 2 1\n");
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":2,\"detail\":\"native_beta\"}"));
    assert(runner.phase() == NativeAppRunner::Running);

    // Exit key must NOT kill sideloaded app (Home-only kill-switch).
    assert(runner.on_route_line(key_route("1", "61538", "174,62976,761")));
    assert(runner.on_route_line(key_route("2", "61538", "174,62976,761")));
    assert(signals_sent.empty());

    // Home press + release (MTK9602) sends SIGTERM to pgid 4242.
    assert(runner.on_route_line(key_route("1", "61445", "102,63051,761")));
    assert(signals_sent.empty());
    assert(runner.on_route_line(key_route("2", "61445", "102,63051,761")));
    assert(signals_sent.size() == 1 && signals_sent[0].first == 4242 && signals_sent[0].second == SIGTERM);

    // Before grace period expires, no SIGKILL yet.
    now += 2000;
    runner.tick(now);
    assert(signals_sent.size() == 1);
    // After grace period expires, escalates to SIGKILL.
    now += 600;
    runner.tick(now);
    assert(signals_sent.size() == 2 && signals_sent[1].first == 4242 && signals_sent[1].second == SIGKILL);

    // Reap child -> emits native-app-return -> phase: launcher resets to Idle.
    child_exited = true;
    child_status = SIGKILL;
    runner.tick(now + 10);
    assert(sent.back() == "native-app-return 2 native_beta\n");
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"phase\",\"generation\":3,\"detail\":\"launcher\"}"));
    assert(!runner.is_active());

    // 4c) homeKey="ignore" (alpha): Home press/release and double-press do NOT signal; self-exit returns cleanly.
    signals_sent.clear();
    child_exited = false;
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":3,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":3,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"launch\",\"generation\":3,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":3,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":3,\"detail\":\"native_alpha\"}"));
    assert(runner.on_route_line(key_route("1", "61445", "102,63051,249")));
    assert(runner.on_route_line(key_route("1", "61445", "102,63051,249")));
    assert(signals_sent.empty());
    child_exited = true;
    child_status = 0;
    runner.tick(now + 20);
    assert(sent.back() == "native-app-return 3 native_alpha\n");
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"phase\",\"generation\":4,\"detail\":\"launcher\"}"));
    assert(!runner.is_active());

    // 4d) MTK9655 double-press Home (flags 249) kills beta cleanly.
    signals_sent.clear();
    child_exited = false;
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":4,\"detail\":\"native_beta\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":4,\"detail\":\"native_beta\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"launch\",\"generation\":4,\"detail\":\"native_beta\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":4,\"detail\":\"native_beta\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":4,\"detail\":\"native_beta\"}"));
    assert(runner.on_route_line(key_route("1", "61445", "102,63051,249")));
    assert(signals_sent.empty());
    assert(runner.on_route_line(key_route("1", "61445", "102,63051,249")));
    assert(signals_sent.size() == 1 && signals_sent[0].second == SIGTERM);
    child_exited = true;
    runner.tick(now + 30);
    assert(sent.back() == "native-app-return 4 native_beta\n");
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"phase\",\"generation\":5,\"detail\":\"launcher\"}"));
    assert(!runner.is_active());

    // 4d2) IR/mstarloopback Home (key_code 65535 or -1, DIKI_HOME 63051) also kills cleanly,
    // while unknown key codes and DIEF_REPEAT flags are ignored.
    {
        picojson::value kv;
        bool km = false;
        assert(parse_json(key_route("1", "61445", "65535,63051,761"), kv) &&
               NativeAppRunner::parse_native_home_key(kv.get<picojson::object>(), km) == 1 && !km);
        assert(parse_json(key_route("2", "61445", "-1,63051,761"), kv) &&
               NativeAppRunner::parse_native_home_key(kv.get<picojson::object>(), km) == 2 && !km);
        assert(parse_json(key_route("1", "61445", "999,63051,761"), kv) &&
               NativeAppRunner::parse_native_home_key(kv.get<picojson::object>(), km) == 0 && !km);
        assert(parse_json(key_route("1", "61445", "102,63051,1785"), kv) &&
               NativeAppRunner::parse_native_home_key(kv.get<picojson::object>(), km) == 0 && !km);
    }

    // 4e) Spawn failure returns cleanly with spawn-failed:<errno> status token.
    forced_spawn_err = ENOENT;
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":5,\"detail\":\"native_beta\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":5,\"detail\":\"native_beta\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"launch\",\"generation\":5,\"detail\":\"native_beta\"}"));
    assert(sent.back() == "launch 5 1\n" && runner.child_pid() == -1);
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":5,\"detail\":\"native_beta\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":5,\"detail\":\"native_beta\"}"));
    assert(sent.back() == "native-app-return 5 native_beta spawn-failed:" + std::to_string(ENOENT) + "\n");
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"phase\",\"generation\":6,\"detail\":\"launcher\"}"));
    assert(!runner.is_active());

    // 4f) Non-zero exit emits exit:<code> status token.
    forced_spawn_err = 0;
    child_exited = false;
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":6,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":6,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"launch\",\"generation\":6,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":6,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":6,\"detail\":\"native_alpha\"}"));
    child_exited = true;
    child_status = (7 << 8);
    runner.tick(now + 40);
    assert(sent.back() == "native-app-return 6 native_alpha exit:7\n");
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"phase\",\"generation\":7,\"detail\":\"launcher\"}"));
    assert(!runner.is_active());

    // 4g) Unexpected signal crash emits signal:<sig> status token.
    child_exited = false;
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":7,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":7,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"launch\",\"generation\":7,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"state\",\"generation\":7,\"detail\":\"native_alpha\"}"));
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":7,\"detail\":\"native_alpha\"}"));
    child_exited = true;
    child_status = SIGSEGV;
    runner.tick(now + 50);
    assert(sent.back() == "native-app-return 7 native_alpha signal:" + std::to_string(SIGSEGV) + "\n");
    assert(send_session(runner, "{\"stage\":\"session\",\"action\":\"phase\",\"generation\":8,\"detail\":\"launcher\"}"));
    assert(!runner.is_active());

    // 5) NativeBroker ignores native_* generations cleanly and still launches stock apps afterwards.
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
    std::vector<std::string> bsent;
    NativeBroker::Callbacks bcb;
    bcb.send = [&](const std::string& l) { bsent.push_back(l); };
    bcb.qualify = [](const std::string&) { return true; };
    bcb.now_ms = [&]() { return now; };
    bcb.log_json = [&](const std::string&) {};
    NativeBroker broker(bcb, &ba, true);
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":1,\"detail\":\"native_beta\"}"));
    assert(bsent.empty() && !broker.failed());
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":2,\"detail\":\"launcher\"}"));
    assert(!broker.failed());
    assert(broker.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":2,\"detail\":\"100\"}"));
    assert(bsent.back() == "model-snapshot 2\n");

    // 6) PWD is rejected in user-supplied env and remove_native_app_dir safely removes only valid nested app dirs.
    assert(!is_safe_native_env_kv("PWD", "/tmp"));
    const std::string rm_root = tmp + "/rm_apps";
    assert(mkdir(rm_root.c_str(), 0755) == 0);
    const std::string keep_dir = rm_root + "/keepme";
    const std::string doomed_dir = rm_root + "/doomed";
    const std::string doomed_sub = doomed_dir + "/data";
    const std::string outside_dir = tmp + "/outside_target";
    assert(mkdir(keep_dir.c_str(), 0755) == 0);
    assert(mkdir(doomed_dir.c_str(), 0755) == 0);
    assert(mkdir(doomed_sub.c_str(), 0755) == 0);
    assert(mkdir(outside_dir.c_str(), 0755) == 0);
    write_file(keep_dir + "/keep.txt", "stay");
    write_file(doomed_dir + "/app.json", "{}");
    write_file(doomed_sub + "/wad.bin", "1234");
    write_file(outside_dir + "/secret.txt", "safe");
    // Symlink inside app dir must be unlinked without following into outside_dir.
    assert(symlink(outside_dir.c_str(), (doomed_dir + "/link_out").c_str()) == 0);
    // Top-level symlink as an app dir must be refused.
    assert(symlink(outside_dir.c_str(), (rm_root + "/symapp").c_str()) == 0);

    std::string rm_err;
    assert(!remove_native_app_dir(rm_root, "../escape", 0, false, rm_err));
    assert(!remove_native_app_dir(rm_root, "missing", 0, false, rm_err));
    assert(rm_err == "app not found");
    assert(!remove_native_app_dir(rm_root, "symapp", 0, false, rm_err));
    assert(remove_native_app_dir(rm_root, "doomed", 0, false, rm_err));
    struct stat st_chk = {};
    assert(lstat(doomed_dir.c_str(), &st_chk) != 0 && errno == ENOENT);
    assert(lstat((keep_dir + "/keep.txt").c_str(), &st_chk) == 0);
    assert(lstat((outside_dir + "/secret.txt").c_str(), &st_chk) == 0);

    // 7) read_native_app_log_tail() & serialize_native_app_log_json(): missing, ANSI/control stripping,
    //    >4 KiB tail bounding, >24 line cap, and symlink refusal.
    const std::string log_rt = tmp + "/log_runtime";
    assert(mkdir(log_rt.c_str(), 0700) == 0);
    std::vector<std::string> log_lines;
    bool log_exists = true;
    std::string log_err;
    assert(read_native_app_log_tail(log_rt, "alpha", log_lines, log_exists, log_err));
    assert(!log_exists && log_lines.empty());
    assert(!read_native_app_log_tail(log_rt, "../bad", log_lines, log_exists, log_err));

    std::string big_log;
    for (int i = 0; i < 60; ++i) {
        big_log += "padding-line-" + std::to_string(i) + " " + std::string(80, 'x') + "\n";
    }
    big_log += "\x1b[32mgreen\x1b[0m\tbell\x07\xc3\xa9tail-final\r\n";
    write_file(log_rt + "/app-alpha.log", big_log, 0644);
    assert(read_native_app_log_tail(log_rt, "alpha", log_lines, log_exists, log_err));
    assert(log_exists && log_lines.size() == 24);
    assert(log_lines.back() == "green  belltail-final");
    const std::string serialized = serialize_native_app_log_json("alpha", log_lines, log_exists);
    picojson::value parsed_log;
    assert(parse_json(serialized, parsed_log) && parsed_log.is<picojson::object>());
    assert(parsed_log.get<picojson::object>().at("id").get<std::string>() == "alpha");
    assert(parsed_log.get<picojson::object>().at("exists").get<bool>() == true);
    assert(parsed_log.get<picojson::object>().at("lines").get<picojson::array>().size() == 24);

    // Symlink log file must be refused (O_NOFOLLOW).
    write_file(tmp + "/outside.log", "secret\n", 0644);
    assert(symlink((tmp + "/outside.log").c_str(), (log_rt + "/app-sym.log").c_str()) == 0);
    assert(!read_native_app_log_tail(log_rt, "sym", log_lines, log_exists, log_err));
}

static void test_airplay_bridge_lifecycle(const std::string& tmp) {
    AppPaths ap;
    ap.catalog_path = tmp + "/ap_AllAppsData";
    ap.config_index_path = tmp + "/ap_appconfig_index.json";
    ap.packages_path = tmp + "/ap_appinfo.json";
    ap.webengine_config_dir = tmp + "/ap_configs";
    ap.shadow_dir_1 = tmp + "/ap_shadow1";
    ap.shadow_dir_2 = tmp + "/ap_shadow2";
    ap.installed_apps_path = tmp + "/ap_Appinfo.json";
    ap.enforce_ownership = false;
    BrowserApps ba(ap);
    assert(!ba.check_browser_firmware()); // Firmware pins intentionally unconfigured!

    std::vector<std::string> sent;
    std::vector<std::string> logs;
    uint64_t now = 20000;
    NativeBroker::Callbacks cb;
    cb.send = [&](const std::string& line) { sent.push_back(line); };
    cb.qualify = [](const std::string& route) {
        // Matches supervisor_main: AirPlayBridge does not depend on browser firmware pins.
        return route == "AirPlayBridge";
    };
    cb.now_ms = [&]() { return now; };
    cb.log_json = [&](const std::string& s) { logs.push_back(s); };

    NativeBroker b(cb, &ba, true, "mtk9602-hisenseui");
    int rev = 100;

    // 1) Prepare & launch AirPlayBridge while residual status is AirPlayBridge/background.
    sent.clear();
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":1,\"detail\":\"AirPlayBridge\"}"));
    assert(sent.back() == "model-snapshot 1\n");
    assert(b.handle_line(snapshot_row(1, rev, true, cur_json("_NotUpdateLastSource", "None"),
                                      st_json("AirPlayBridge", "background"))));
    assert(sent.back() == "admit 1 1\n");
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":1,\"detail\":\"\"}"));
    assert(b.handle_line(snapshot_row(1, rev, true, cur_json("_NotUpdateLastSource", "None"),
                                      st_json("AirPlayBridge", "background"))));
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"launch\",\"generation\":1,\"detail\":\"AirPlayBridge\"}"));
    assert(sent.back() == "model-launch 1 " + std::to_string(now) + "\n");
    assert(b.handle_line("{\"stage\":\"native-model-submitted\",\"generation\":1,\"request\":55}"));

    // 2) Activation: firmware reports sourceName:"airplay" (or "AirPlayBridge") and AirPlayBridge/resumed.
    const std::string ts1 = std::to_string(now);
    assert(b.handle_line(event_row(++rev, 0, cur_json(ts1, "airplay"))));
    assert(b.handle_line(event_row(++rev, 1, st_json("AirPlayBridge", "resumed"))));
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":1,\"detail\":\"\"}"));
    assert(b.handle_line(snapshot_row(1, rev, true, cur_json(ts1, "airplay"),
                                      st_json("AirPlayBridge", "resumed"))));
    assert(sent.back() == "state 1 AirPlayBridge " + std::to_string(rev) + " 1\n");
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":1,\"detail\":\"AirPlayBridge\"}"));
    assert(b.is_native());

    // 2b) Foreign background daemons emitting stopped/paused must be ignored and must not arm settle.
    assert(b.handle_line(event_row(++rev, 1, st_json("ambilight", "stopped"))));
    assert(b.handle_line(event_row(++rev, 1, st_json("phoenix", "paused"))));
    b.tick(now + 2000);
    assert(b.is_native() && !b.return_sent() && !b.failed());
    bool saw_ignored = false;
    for (size_t i = 0; i < logs.size(); ++i) {
        if (logs[i].find("\"stage\":\"native-status-ignored\"") != std::string::npos &&
            logs[i].find("\"statusAppId\":\"ambilight\"") != std::string::npos) {
            saw_ignored = true;
        }
    }
    assert(saw_ignored);

    // 3) Apple device disconnects / cancels PIN -> AirPlayBridge reports "background" while sourceName stays "airplay".
    assert(b.handle_line(event_row(++rev, 1, st_json("AirPlayBridge", "background"))));
    b.tick(now + 999);
    assert(!b.return_sent());
    now += 1000;
    b.tick(now);
    assert(sent.back() == "model-self-return-snapshot 1\n");
    assert(b.handle_line(snapshot_row(1, rev, true, cur_json(ts1, "airplay"),
                                      st_json("AirPlayBridge", "background"))));
    assert(sent.back() == "model-self-return 1 " + std::to_string(rev) + "\n");
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":2,\"detail\":\"launcher\"}"));
    assert(b.return_sent() && !b.is_native() && !b.failed());
    bool saw_ret = false;
    for (size_t i = 0; i < logs.size(); ++i) {
        if (logs[i].find("\"stage\":\"native-return\"") != std::string::npos &&
            logs[i].find("\"appId\":\"AirPlayBridge\"") != std::string::npos) {
            saw_ret = true;
        }
    }
    assert(saw_ret);

    // 4) Second AirPlay session activates cleanly with sourceName:"AirPlayBridge" and appStatus:"started",
    // then enters "background" while Home is pressed during the 1s settle window (pending == "exit" -> "self-return").
    now += 5000;
    sent.clear();
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"prepare\",\"generation\":2,\"detail\":\"AirPlayBridge\"}"));
    assert(b.handle_line(snapshot_row(2, rev, true, cur_json(ts1, "airplay"),
                                      st_json("AirPlayBridge", "paused"))));
    assert(sent.back() == "admit 2 1\n");
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":2,\"detail\":\"\"}"));
    assert(b.handle_line(snapshot_row(2, rev, true, cur_json(ts1, "airplay"),
                                      st_json("AirPlayBridge", "paused"))));
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"launch\",\"generation\":2,\"detail\":\"AirPlayBridge\"}"));
    assert(b.handle_line("{\"stage\":\"native-model-submitted\",\"generation\":2,\"request\":56}"));
    const std::string ts2 = std::to_string(now);
    assert(b.handle_line(event_row(++rev, 0, cur_json(ts2, "AirPlayBridge"))));
    assert(b.handle_line(event_row(++rev, 1, st_json("AirPlayApp", "started"))));
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"state\",\"generation\":2,\"detail\":\"\"}"));
    assert(b.handle_line(snapshot_row(2, rev, true, cur_json(ts2, "AirPlayBridge"),
                                      st_json("AirPlayApp", "started"))));
    assert(sent.back() == "state 2 AirPlayBridge " + std::to_string(rev) + " 1\n");
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"wait-return\",\"generation\":2,\"detail\":\"AirPlayBridge\"}"));
    assert(b.handle_line(event_row(++rev, 1, st_json("AirPlayBridge", "background"))));
    b.tick(now + 200);
    assert(b.app_event_line("{\"callback\":\"key\",\"a\":\"" + hex_encode("1") + "\",\"b\":\"" + hex_encode("61538") + "\",\"c\":\"" + hex_encode("174,62976,761") + "\"}"));
    assert(b.app_event_line("{\"callback\":\"key\",\"a\":\"" + hex_encode("2") + "\",\"b\":\"" + hex_encode("61538") + "\",\"c\":\"" + hex_encode("174,62976,761") + "\"}"));
    assert(sent.back() == "model-exit-snapshot 2\n");
    assert(b.handle_line(snapshot_row(2, rev, true, cur_json(ts2, "AirPlayBridge"),
                                      st_json("AirPlayBridge", "background"))));
    assert(sent.back() == "model-self-return-snapshot 2\n");
    assert(b.handle_line(snapshot_row(2, rev, true, cur_json(ts2, "AirPlayBridge"),
                                      st_json("AirPlayBridge", "background"))));
    assert(sent.back() == "model-self-return 2 " + std::to_string(rev) + "\n");
    assert(b.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":3,\"detail\":\"launcher\"}"));
    assert(b.return_sent() && !b.is_native() && !b.failed());
}

// Exit/Home when the TV does not settle on None: it reports the physical input the exit
// action selected ("TV" on a 75A61GEVS), or moves more than once (dmp, None, dmp).
static void test_broker_exit_settle() {
    std::vector<std::string> sent, logs;
    uint64_t now = 1700000000000ULL;
    NativeBroker::Callbacks cb;
    cb.send = [&](const std::string& line) { sent.push_back(line); };
    cb.qualify = [](const std::string&) { return true; };
    cb.now_ms = [&]() { return now; };
    cb.log_json = [&](const std::string& line) { logs.push_back(line); };

    struct Exit {
        NativeBroker b;
        std::vector<std::string>& sent;
        uint64_t& now;
        int rev;
        std::string launch_ts, exit_ts;

        // Launch Plex, press Home with `input` as the physical input, submit the exit.
        Exit(const NativeBroker::Callbacks& cb, std::vector<std::string>& s, uint64_t& n, const std::string& input)
            : b(cb, nullptr, true), sent(s), now(n), rev(10) {
            now += 10000;
            launch_ts = std::to_string(now);
            launch_route(b, sent, now, 1, "42", cur_json("1", "dmp"), st_json("launcher", "registered"), rev);
            assert(b.app_event_line(key_route("1", "61445", "102,63051,761")));
            assert(b.app_event_line(key_route("2", "61445", "102,63051,761")));
            now += 5000;
            exit_ts = std::to_string(now);
            assert(b.handle_line(snapshot_row(1, rev, false, cur_json(launch_ts, "browser", true), st_json("42", "started"))));
            const std::string last = hex_encode("{\"type\":\"lastsource\",\"sourceType\":\"launcher\",\"id\":\"206\",\"name\":\"launcher\"}");
            assert(b.app_event_line("{\"callback\":\"exit-profile\",\"a\":\"" + last + "\",\"b\":\"" + hex_encode(input) + "\",\"c\":\"" + hex_encode("1") + "\"}"));
            assert(sent.back() == "model-exit 1 " + exit_ts + "\n");
            assert(b.handle_line("{\"stage\":\"native-exit-submitted\",\"generation\":1,\"request\":77}"));
        }
        bool source(const std::string& name, const std::string& session) { return b.handle_line(event_row(++rev, 0, cur_json(session, name))); }
        bool stopped() { return b.handle_line(event_row(++rev, 1, st_json("42", "stopped"))); }
        bool ack() { return b.handle_line("{\"stage\":\"native-model-event\",\"revision\":" + std::to_string(++rev) + ",\"kind\":2,\"request\":77,\"code\":0}"); }
        bool snapshot(const std::string& name, const std::string& session) {
            return b.handle_line(snapshot_row(1, rev, false, cur_json(session, name), st_json("42", "stopped")));
        }
        bool retry() { return b.handle_line("{\"stage\":\"native-return-retry\",\"generation\":1}"); }
        void wait(uint64_t ms) { now += ms; b.tick(now); }
        bool asked() const { return sent.back() == "model-return-snapshot 1\n"; }
        void returns(const std::string& name, const std::string& session) {
            assert(asked() && snapshot(name, session) && sent.back() == "model-return 1 " + std::to_string(rev) + "\n");
            assert(b.handle_line("{\"stage\":\"session\",\"action\":\"phase\",\"generation\":2,\"detail\":\"launcher\"}"));
            assert(b.return_sent() && !b.is_native() && !b.failed());
        }
    };
    {   // The TV goes to the current physical input and stays there.
        Exit e(cb, sent, now, "TV");
        assert(e.ack() && e.source("TV", e.exit_ts) && e.stopped());
        e.wait(299); assert(!e.asked());
        e.wait(1); e.returns("TV", e.exit_ts);
        assert(logs.back().find("\"rule\":\"launcher-rest\"") != std::string::npos);
        assert(logs.back().find("\"settleMs\":300") != std::string::npos);
    }
    {   // dmp, None, dmp: every move restarts the wait.
        Exit e(cb, sent, now, "HDMI1");
        assert(e.source("dmp", "local_app_3")); e.wait(200);
        assert(e.source("None", e.exit_ts)); e.wait(50);
        assert(e.ack() && e.stopped() && e.source("dmp", "local_app_4"));
        e.wait(250); assert(!e.asked());
        e.wait(50); e.returns("dmp", "local_app_4");
    }
    {   // Moves between the return snapshot and the return: asks again, then returns.
        Exit e(cb, sent, now, "TV");
        assert(e.ack() && e.source("TV", e.exit_ts) && e.stopped());
        e.wait(300); assert(e.asked() && e.snapshot("TV", e.exit_ts));
        assert(e.source("dmp", "local_app_5") && e.retry() && !e.b.return_sent());
        e.wait(300); e.returns("dmp", "local_app_5");
    }
    {   // Never settles: gives up after a bounded number of retries.
        Exit e(cb, sent, now, "TV");
        assert(e.ack() && e.source("TV", e.exit_ts) && e.stopped());
        int retries = 0;
        for (;; ++retries) {
            e.wait(300); assert(e.asked() && e.snapshot("TV", e.exit_ts));
            if (!e.retry()) break;
        }
        assert(retries == 4 && e.b.failed() && sent.back() == "cancel\n");
    }
    {   // A slow app: Prime Video took up to 7.4 s to return on a 75A61GEVS.
        Exit e(cb, sent, now, "TV");
        assert(e.ack() && e.source("TV", e.exit_ts));
        e.wait(7379); assert(!e.b.failed() && !e.asked());
        assert(e.stopped());
        e.wait(0); e.returns("TV", e.exit_ts);
    }
    {   // At rest, but the app never confirms it left: still fails, only later.
        Exit e(cb, sent, now, "TV");
        assert(e.ack() && e.source("TV", e.exit_ts));
        e.wait(9999); assert(!e.b.failed() && !e.asked());
        e.wait(1); assert(e.b.failed() && sent.back() == "cancel\n");
    }
    {   // Another app, or an input the exit did not ask for, takes the screen: fails at once.
        Exit app(cb, sent, now, "TV"); assert(!app.source("netflix", "9") && app.b.failed());
        Exit input(cb, sent, now, "TV"); assert(!input.source("HDMI2", "9") && input.b.failed());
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
    test_native_apps_and_runner(tmp);
    test_airplay_bridge_lifecycle(tmp);
    test_broker_exit_settle();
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
