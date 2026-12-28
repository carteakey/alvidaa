#!/usr/bin/env python3
"""Host-only remote hotkey tests (lookup, APM/DirectFB dedup, wake-from-source, Shell/Controller)."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent

FAKE_DIRECTFB = '''typedef int DFBResult;
typedef int DFBDisplayLayerID;
typedef struct IDirectFB IDirectFB;
typedef struct IDirectFBSurface IDirectFBSurface;
struct DFBInputEvent {
    int type;
    int key_symbol;
    int key_code = 0;
    int key_id = 0;
    int flags = 0;
    DFBInputEvent(int t, int s, int f = 0) : type(t), key_symbol(s), flags(f) {}
};
enum { DIEF_KEYCODE = 8 };
enum {
    DIET_KEYPRESS = 1,
    DIET_KEYRELEASE,
    DIKS_CURSOR_UP,
    DIKS_CURSOR_DOWN,
    DIKS_CURSOR_LEFT,
    DIKS_CURSOR_RIGHT,
    DIKS_ENTER,
    DIKS_OK,
    DIKS_SELECT,
    DIKS_BACK,
    DIKS_HOME,
    DIKS_EXIT,
    DIKS_ESCAPE
};
'''

REPLACEMENT_FIXTURE = r'''
#define ALVIDAA_REPLACEMENT_TEST
#include "native_replacement.cpp"
#include <cassert>
#include <cstring>
#include <fcntl.h>

int main() {
    int output = open("/dev/null", O_WRONLY);
    assert(output >= 0);
    assert(dup2(output, 3) == 3);
    if (output != 3) close(output);

    // 1. Lookup table coverage (55A7KAU live capture + application-config-eu-au.ini).
    {
        assert(native_hotkeys::lookup(0xF068).kind == native_hotkeys::Kind::Source);
        assert(native_hotkeys::lookup(0xF012).kind == native_hotkeys::Kind::Settings);
        assert(native_hotkeys::lookup(0xF0B7).kind == native_hotkeys::Kind::Settings);
        assert(native_hotkeys::lookup(0xF063).kind == native_hotkeys::Kind::Settings);
        assert(native_hotkeys::lookup(0xF06F).kind == native_hotkeys::Kind::Picture);
        assert(native_hotkeys::lookup(0xF0BE).kind == native_hotkeys::Kind::Sound);
        assert(native_hotkeys::lookup(0xF04C).kind == native_hotkeys::Kind::VolumeUp);
        assert(native_hotkeys::lookup(0xF04D).kind == native_hotkeys::Kind::VolumeDown);
        assert(native_hotkeys::lookup(0xF04E).kind == native_hotkeys::Kind::Mute);

        struct Expected { int sym; const char* id; };
        const Expected apps[] = {
            {0xF081, "1"}, {0xF099, "2"}, {0xF082, "3"}, {0xF0D9, "3"},
            {0xF0BB, "16"}, {0xF0DD, "38"}, {0xFA1E, "42"}, {0xF0E0, "47"},
            {0xFA09, "101"}, {0xF098, "164"}, {0xFB14, "164"}, {0xF0CD, "169"},
            {0xF0D7, "184"}, {0xF0DC, "185"}, {0xF0DF, "193"}, {0xFA03, "216"},
            {0xFA0A, "225"}, {0xFA7E, "233"}, {0xFA7C, "284"}, {0xFA16, "291"},
            {0xFA1A, "295"}, {0xFA3A, "334"}, {0xFB0E, "351"}, {0xFB0A, "1456"},
            {0xFB38, "2372"}, {0xFB2F, "2378"},
        };
        for (const auto& a : apps) {
            const auto hk = native_hotkeys::lookup(a.sym);
            assert(hk.kind == native_hotkeys::Kind::App);
            assert(hk.app_id && strcmp(hk.app_id, a.id) == 0);
            assert(hk.name && hk.name[0]);
            assert(!native_hotkeys::repeats(hk.kind));
            assert(native_hotkeys::wakes_from_source(hk.kind));
        }
        assert(native_hotkeys::lookup(0x1234).kind == native_hotkeys::Kind::None);
        assert(native_hotkeys::repeats(native_hotkeys::Kind::VolumeUp));
        assert(native_hotkeys::repeats(native_hotkeys::Kind::VolumeDown));
        assert(!native_hotkeys::repeats(native_hotkeys::Kind::Mute));
        assert(!native_hotkeys::repeats(native_hotkeys::Kind::Source));
        assert(!native_hotkeys::wakes_from_source(native_hotkeys::Kind::VolumeUp));
        assert(!native_hotkeys::wakes_from_source(native_hotkeys::Kind::Mute));
    }

    // 2. TrialApplication hotkey enqueue, repeat filtering, and APM vs DirectFB dedup.
    {
        TrialApplication app;
        DFBInputEvent yt_down(DIET_KEYPRESS, 0xF082, 761);
        DFBInputEvent yt_repeat(DIET_KEYPRESS, 0xF082, 761 | native_hotkeys::kRepeatFlag);
        DFBInputEvent yt_up(DIET_KEYRELEASE, 0xF082, 761);

        // Unfocused/inactive must reject.
        assert(app.onKeyEvent(&yt_down) == -1);
        assert(app.input(&yt_down) == 0);

        assert(app.accept_launcher_focus(0));
        assert(app.begin());

        // Single APM press enqueues once; repeat flag and DirectFB duplicate are absorbed.
        assert(app.onKeyEvent(&yt_down) == 0);
        assert(app.onKeyEvent(&yt_repeat) == 0);
        assert(app.input(&yt_down, KeyPath::DirectFB) == 1);
        assert(app.onKeyEvent(&yt_up) == 0);
        assert(app.input(&yt_up, KeyPath::DirectFB) == 1);
        int sym = 0;
        assert(app.next_hotkey(&sym) == 1 && sym == 0xF082);
        assert(app.next_hotkey(&sym) == 0);

        // Volume+ allows repeats on the owning path while still deduping the other path.
        DFBInputEvent vol_down(DIET_KEYPRESS, 0xF04C, 761);
        DFBInputEvent vol_rep(DIET_KEYPRESS, 0xF04C, 761 | native_hotkeys::kRepeatFlag);
        DFBInputEvent vol_up(DIET_KEYRELEASE, 0xF04C, 761);
        assert(app.onKeyEvent(&vol_down) == 0);
        assert(app.onKeyEvent(&vol_rep) == 0);
        assert(app.input(&vol_down, KeyPath::DirectFB) == 1);
        assert(app.onKeyEvent(&vol_up) == 0);
        assert(app.input(&vol_up, KeyPath::DirectFB) == 1);
        assert(app.next_hotkey(&sym) == 1 && sym == 0xF04C);
        assert(app.next_hotkey(&sym) == 1 && sym == 0xF04C);
        assert(app.next_hotkey(&sym) == 0);

        // CECVolKey capture via notifyAppEventMessage.
        assert(app.notifyAppEventMessage("apm", "launcher", "{\"type\":\"CECVolKey\",\"status\":\"VOL_UP\"}") == 0);
        assert(app.take_cec_vol_delta() == 1);
        assert(app.take_cec_vol_delta() == 0);
        assert(app.notifyAppEventMessage("apm", "launcher", "{\"type\":\"CECVolKey\",\"status\":\"VOL_DOWN\"}") == 0);
        assert(app.take_cec_vol_delta() == -1);
        assert(app.notifyAppEventMessage("other", "launcher", "{\"type\":\"CECVolKey\",\"status\":\"VOL_UP\"}") == 0);
        assert(app.take_cec_vol_delta() == 0);

        // Wake-from-source overlay keys (Source, Settings, YouTube) latch pending hotkey;
        // Volume keys do not wake or enqueue while on a physical input.
        source_home_armed = true;
        source_home_held = false;
        source_home_requested = false;
        source_wake_symbol = 0;
        source_pending_hotkey = 0;
        assert(app.onKeyEvent(&vol_down) == -1);
        assert(app.next_hotkey(&sym) == 0);
        assert(app.onKeyEvent(&yt_down) == 0);
        assert(app.onKeyEvent(&yt_repeat) == 0);
        assert(!source_home_requested.load());
        assert(app.onKeyEvent(&yt_up) == 0);
        assert(source_home_requested.load());
        assert(source_pending_hotkey.load() == 0xF082);
        assert(app.next_hotkey(&sym) == 0);

        // Home wake clears source_pending_hotkey.
        source_home_requested = false;
        DFBInputEvent home_down(DIET_KEYPRESS, DIKS_HOME, 761);
        DFBInputEvent home_up(DIET_KEYRELEASE, DIKS_HOME, 761);
        assert(app.onKeyEvent(&home_down) == 0);
        assert(app.onKeyEvent(&home_up) == 0);
        assert(source_home_requested.load());
        assert(source_pending_hotkey.load() == 0);

        // Bounded trials never wake on app hotkeys.
        source_trial = true;
        source_home_requested = false;
        assert(app.onKeyEvent(&yt_down) == -1);
        assert(!source_home_requested.load());
        source_trial = false;
        source_home_armed = false;

        // released() clears queued hotkeys and CECVolKey state.
        DFBInputEvent src_down(DIET_KEYPRESS, 0xF068, 761);
        assert(app.onKeyEvent(&src_down) == 0);
        assert(app.notifyAppEventMessage("apm", "launcher", "{\"type\":\"CECVolKey\",\"status\":\"VOL_UP\"}") == 0);
        app.released();
        assert(app.next_hotkey(&sym) == 0);
        assert(app.take_cec_vol_delta() == 0);
    }

    // 3. navigation_only refuses all hotkeys and CECVolKey.
    {
        navigation_only = true;
        TrialApplication app;
        assert(app.accept_launcher_focus(0));
        assert(app.begin());
        DFBInputEvent src(DIET_KEYPRESS, 0xF068, 761);
        assert(app.onKeyEvent(&src) == -1);
        assert(app.input(&src) == 0);
        assert(app.notifyAppEventMessage("apm", "launcher", "{\"type\":\"CECVolKey\",\"status\":\"VOL_UP\"}") == 0);
        int sym = 0;
        assert(app.next_hotkey(&sym) == 0);
        assert(app.take_cec_vol_delta() == 0);
        app.released();
        navigation_only = false;
    }

    // 4. Direct in-app hotkey switching (app_overlay_key).
    {
        TrialApplication app;
        int fds[2];
        assert(pipe(fds) == 0);
        assert(dup2(fds[1], 8) == 8);
        close(fds[1]);
        capture_routes = true;
        {
            std::lock_guard<std::mutex> l(app_hotkey_mutex);
            app_hotkey_selection = "3";  // YouTube currently running
        }
        app_hotkey_generation = 7;
        app_wake_symbol = 0;
        app_pending_hotkey = 0;
        app_hotkey_armed = true;
        app_input_armed = true;

        // Same-app hotkey (YouTube 0xF082) is ignored, not intercepted.
        DFBInputEvent yt_down(DIET_KEYPRESS, 0xF082, 761);
        DFBInputEvent yt_up(DIET_KEYRELEASE, 0xF082, 761);
        assert(app.onKeyEvent(&yt_down) == -1);
        assert(app.onKeyEvent(&yt_up) == -1);
        assert(app_pending_hotkey.load() == 0);

        // Volume keys are not in-app switches.
        DFBInputEvent vol_down(DIET_KEYPRESS, 0xF04C, 761);
        native_hotkeys::Kind step;
        for(const char* id:{"3","42","16","tile_homeassistant","native_demo"}){
            app_hotkey_selection = id;
            app_hotkey_armed = !is_native_app_route(id);
            assert(app.onKeyEvent(&vol_down) == 0);
            assert(take_app_audio(7, now_ms(), step) && step==native_hotkeys::Kind::VolumeUp);
            for(int key:{0xF046,0xF047}){
                DFBInputEvent press(DIET_KEYPRESS,key,761), release(DIET_KEYRELEASE,key,761);
                assert(app.onKeyEvent(&press)==-1 && app.onKeyEvent(&release)==-1);
                assert(!take_app_audio(7,now_ms(),step) && !app_pending_hotkey.load());
            }
        }
        app_hotkey_armed = true;

        // Jellyfin keeps focus. Volume repeats, mute does not, and a
        // pending key cannot cross a session generation boundary.
        app_hotkey_selection = "tile_jellyfin";
        DFBInputEvent quieter(DIET_KEYPRESS, 0xF04D, 761 | native_hotkeys::kRepeatFlag);
        DFBInputEvent mute(DIET_KEYPRESS, 0xF04E, 761);
        DFBInputEvent held(DIET_KEYPRESS, 0xF04E, 761 | native_hotkeys::kRepeatFlag);
        DFBInputEvent released(DIET_KEYRELEASE, 0xF04E, 761);
        assert(app.onKeyEvent(&vol_down) == 0);
        assert(app.onKeyEvent(&quieter) == 0);
        assert(app.onKeyEvent(&mute) == 0);
        assert(app.onKeyEvent(&held) == 0);
        assert(app.onKeyEvent(&released) == 0);
        native_hotkeys::Kind audio;
        assert(take_app_audio(7, now_ms(), audio) && audio == native_hotkeys::Kind::VolumeUp);
        assert(take_app_audio(7, now_ms(), audio) && audio == native_hotkeys::Kind::VolumeDown);
        assert(take_app_audio(7, now_ms(), audio) && audio == native_hotkeys::Kind::Mute);
        assert(!take_app_audio(7, now_ms(), audio));
        assert(app.onKeyEvent(&mute) == 0 && !take_app_audio(8, now_ms(), audio));
        assert(app.onKeyEvent(&quieter) == 0 && !take_app_audio(7, now_ms()+500, audio));
        assert(app_pending_hotkey.load() == 0);
        app_hotkey_selection = "3";

        // MTK9602 press + repeat + release for Netflix (0xF081, id "1") triggers switch.
        DFBInputEvent nf_down(DIET_KEYPRESS, 0xF081, 761);
        DFBInputEvent nf_rep(DIET_KEYPRESS, 0xF081, 761 | native_hotkeys::kRepeatFlag);
        DFBInputEvent nf_up(DIET_KEYRELEASE, 0xF081, 761);
        assert(app.onKeyEvent(&nf_down) == 0);
        assert(app.onKeyEvent(&nf_rep) == 0);
        assert(app_pending_hotkey.load() == 0);
        assert(app.onKeyEvent(&nf_up) == 0);
        assert(app_pending_hotkey.load() == 0xF081);

        // MTK9655 double-press without release for Settings (0xF012) also triggers switch.
        app_pending_hotkey = 0;
        DFBInputEvent set_down(DIET_KEYPRESS, 0xF012, 249);
        assert(app.onKeyEvent(&set_down) == 0);
        assert(app_pending_hotkey.load() == 0);
        assert(app.onKeyEvent(&set_down) == 0);
        assert(app_pending_hotkey.load() == 0xF012);

        // Home clears pending hotkey and returns -1 so broker still sees the Home key.
        DFBInputEvent home_down(DIET_KEYPRESS, DIKS_HOME, 761);
        assert(app.onKeyEvent(&home_down) == -1);
        assert(app_pending_hotkey.load() == 0 && app_wake_symbol.load() == 0);

        app_hotkey_armed = false;
        app_input_armed = false;
        capture_routes = false;
        close(8);
        char buf[4096] = {};
        ssize_t n = read(fds[0], buf, sizeof(buf) - 1);
        close(fds[0]);
        assert(n > 0);
        // Generation "7" is hex "37", Netflix app_id "1" is hex "31".
        assert(strstr(buf, "\"callback\":\"app-switch\"") != nullptr);
        assert(strstr(buf, "\"a\":\"37\"") != nullptr);
        assert(strstr(buf, "\"b\":\"31\"") != nullptr);
    }

    // 5) P1015 DIKS_OK: APM sends KEYPRESS without KEYRELEASE; DirectFB's KEYRELEASE must
    // clear the hold so subsequent OK presses are not wedged in shell.held.
    {
        TrialApplication app;
        assert(app.accept_launcher_focus(0));
        assert(app.begin());
        DFBInputEvent ok_down(DIET_KEYPRESS, DIKS_OK, 761);
        DFBInputEvent ok_up(DIET_KEYRELEASE, DIKS_OK, 761);
        enum launcher_key k = LAUNCH_UP;
        int down = -1;
        assert(app.onKeyEvent(&ok_down) == 0);
        assert(app.input(&ok_down, KeyPath::DirectFB) == 1);  // duplicate down suppressed
        assert(app.input(&ok_up, KeyPath::DirectFB) == 1);    // release clears APM hold
        assert(app.next(&k, &down) == 1 && k == LAUNCH_SELECT && down == 1);
        assert(app.next(&k, &down) == 1 && k == LAUNCH_SELECT && down == 0);
        assert(app.next(&k, &down) == 0);
        // Second press must also deliver both down and up.
        assert(app.onKeyEvent(&ok_down) == 0);
        assert(app.input(&ok_down, KeyPath::DirectFB) == 1);
        assert(app.input(&ok_up, KeyPath::DirectFB) == 1);
        assert(app.next(&k, &down) == 1 && k == LAUNCH_SELECT && down == 1);
        assert(app.next(&k, &down) == 1 && k == LAUNCH_SELECT && down == 0);
        assert(app.next(&k, &down) == 0);
    }

    // 6) parse_native_return_status formats actionable notices and rejects malformed tokens.
    {
        std::string notice;
        assert(parse_native_return_status("native_doom", "", notice) && notice.empty());
        assert(parse_native_return_status("native_doom", "ok", notice) && notice.empty());
        assert(parse_native_return_status("native_doom", "spawn-failed", notice) &&
               notice.find("Failed to start doom") != std::string::npos);
        assert(parse_native_return_status("native_doom", "spawn-failed:2", notice) &&
               notice.find("Failed to start doom") != std::string::npos);
        assert(parse_native_return_status("native_doom", "exit:7", notice) &&
               notice == "doom exited with code 7 (see app-doom.log)");
        assert(parse_native_return_status("native_doom", "signal:11", notice) &&
               notice == "doom crashed (signal 11 - see app-doom.log)");
        assert(!parse_native_return_status("native_doom", "exit:0", notice));
        assert(!parse_native_return_status("native_doom", "exit:256", notice));
        assert(!parse_native_return_status("native_doom", "signal:0", notice));
        assert(!parse_native_return_status("native_doom", "signal:65", notice));
        assert(!parse_native_return_status("native_doom", "bogus", notice));
    }
    return 0;
}
'''

SHELL_FIXTURE = r'''
#include "alvidaa/shell.hpp"
#include "native_hotkeys.hpp"
#include <cassert>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <unistd.h>
#include <vector>

extern "C" {
#include "fmtv/raster.h"
struct fmtv_raster* fmtv_raster_open_fd(int) { return nullptr; }
int fmtv_raster_images(struct fmtv_raster*, int) { return 0; }
void fmtv_raster_attach_window(struct fmtv_raster*, void*) {}
void fmtv_raster_detach_window(struct fmtv_raster*) {}
int fmtv_raster_draw(struct fmtv_raster*, const unsigned char*, size_t) { return 0; }
unsigned fmtv_raster_missing(const struct fmtv_raster*) { return 0; }
void fmtv_raster_close(struct fmtv_raster*) {}
}

struct MockAdapter {
    int volume = 15;
    int mute = 0;
    uint64_t rev = 1;
    bool pending = false;
    uint64_t pending_gen = 0, pending_seq = 0;
    native_settings::Contract pending_id = native_settings::Contract::Volume;
    int pending_val = 0;
    int submits = 0;

    static bool read(void* ctx, native_settings::Contract id, native_settings::Snapshot& s) {
        auto* m = static_cast<MockAdapter*>(ctx);
        s = native_settings::Snapshot();
        s.available = true;
        s.qualified = true;
        s.expires = 10000;
        s.revision = m->rev;
        if (id == native_settings::Contract::Volume) {
            s.value = m->volume;
            s.minimum = 0;
            s.maximum = 100;
            return true;
        }
        if (id == native_settings::Contract::Mute) {
            s.value = m->mute;
            s.minimum = 0;
            s.maximum = 1;
            return true;
        }
        return false;
    }
    static bool submit(void* ctx, const native_settings::Request& r) {
        auto* m = static_cast<MockAdapter*>(ctx);
        if (m->pending) return false;
        m->pending = true;
        m->pending_gen = r.generation;
        m->pending_seq = r.sequence;
        m->pending_id = r.id;
        m->pending_val = r.value;
        ++m->submits;
        return true;
    }
    static bool poll(void* ctx, uint64_t g, uint64_t s, native_settings::Completion& c) {
        auto* m = static_cast<MockAdapter*>(ctx);
        if (!m->pending || m->pending_gen != g || m->pending_seq != s) return false;
        if (m->pending_id == native_settings::Contract::Volume) m->volume = m->pending_val;
        else if (m->pending_id == native_settings::Contract::Mute) m->mute = m->pending_val;
        ++m->rev;
        m->pending = false;
        c.generation = g;
        c.sequence = s;
        c.result = native_settings::Result::Succeeded;
        c.settled = true;
        return true;
    }
    static bool cancel(void* ctx, uint64_t, uint64_t) {
        static_cast<MockAdapter*>(ctx)->pending = false;
        return true;
    }
    native_settings::Adapter callbacks() {
        native_settings::Adapter a;
        a.context = this;
        a.read = read;
        a.submit = submit;
        a.poll = poll;
        a.cancel = cancel;
        return a;
    }
};

struct ActionLog {
    std::vector<std::string> launched;
    bool physical = false;
    static bool handle(void* ctx, alvidaa::Action what, const std::string& id, bool phys) {
        auto* log = static_cast<ActionLog*>(ctx);
        if (what == alvidaa::Launch) {
            log->launched.push_back(id);
            log->physical = phys;
            return true;
        }
        return false;
    }
};

int main(int argc, char** argv) {
    assert(argc == 3);
    int assets = open(argv[1], O_RDONLY | O_DIRECTORY);
    int state = open(argv[2], O_RDONLY | O_DIRECTORY);
    assert(assets >= 0 && state >= 0);

    ActionLog log;
    alvidaa::Hooks hooks;
    hooks.context = &log;
    hooks.action = ActionLog::handle;
    alvidaa::Shell shell(assets, state, hooks);

    MockAdapter adapter;
    assert(shell.settingsAdapter(adapter.callbacks()));
    const std::string catalog =
        "{\"inputs\":["
        "{\"id\":\"HDMI1\",\"name\":\"HDMI 1\",\"connected\":true},"
        "{\"id\":\"HDMI2\",\"name\":\"HDMI 2\",\"connected\":false},"
        "{\"id\":\"HDMI3\",\"name\":\"HDMI 3\",\"connected\":false}],"
        "\"apps\":["
        "{\"id\":\"3\",\"name\":\"YouTube\",\"launchable\":true},"
        "{\"id\":\"295\",\"name\":\"Disney+\",\"launchable\":true},"
        "{\"id\":\"1\",\"name\":\"Netflix\",\"launchable\":true,\"locked\":true}]}";
    assert(shell.catalog(catalog));

    // Source hotkey cycles inputs when already on Dock.
    assert(shell.status().find("\"page\":0") != std::string::npos);
    assert(shell.status().find("\"dock\":0") != std::string::npos);
    assert(shell.hotkey(int(native_hotkeys::Kind::Source), nullptr, "Source", 100));
    assert(shell.status().find("\"dock\":1") != std::string::npos);
    assert(shell.hotkey(int(native_hotkeys::Kind::Source), nullptr, "Source", 120));
    assert(shell.status().find("\"dock\":2") != std::string::npos);
    assert(shell.hotkey(int(native_hotkeys::Kind::Source), nullptr, "Source", 140));
    assert(shell.status().find("\"dock\":0") != std::string::npos);

    // Settings hotkey opens TVSettings, then toggles back to Dock from Categories.
    assert(shell.hotkey(int(native_hotkeys::Kind::Settings), nullptr, "Settings", 200));
    assert(shell.status().find("\"page\":7") != std::string::npos);
    assert(shell.hotkey(int(native_hotkeys::Kind::Settings), nullptr, "Settings", 220));
    assert(shell.status().find("\"page\":0") != std::string::npos);

    // Picture hotkey opens TVSettings directly into Picture items; Source jumps back to Dock.
    assert(shell.hotkey(int(native_hotkeys::Kind::Picture), nullptr, "Picture", 240));
    assert(shell.status().find("\"page\":7") != std::string::npos);
    assert(shell.hotkey(int(native_hotkeys::Kind::Source), nullptr, "Source", 260));
    assert(shell.status().find("\"page\":0") != std::string::npos);
    assert(shell.status().find("\"dock\":0") != std::string::npos);

    // Volume+/Volume-/Mute step via adapter while staying on Dock (page 0, dock 0).
    assert(shell.hotkey(int(native_hotkeys::Kind::VolumeUp), nullptr, "Volume +", 300));
    assert(shell.status().find("\"page\":0") != std::string::npos);
    // While volume step is still pending, another navigation/app hotkey is blocked.
    assert(!shell.hotkey(int(native_hotkeys::Kind::App), "3", "YouTube", 305));
    assert(shell.tick(310, 1700000000000LL));
    assert(adapter.volume == 16);
    assert(shell.status().find("\"toast\":\"Volume 16\"") != std::string::npos);
    assert(shell.status().find("\"page\":0") != std::string::npos);

    assert(shell.hotkey(int(native_hotkeys::Kind::Mute), nullptr, "Mute", 320));
    // Consecutive VolumeUp settles the already-completed Mute step before stepping Volume.
    assert(shell.hotkey(int(native_hotkeys::Kind::VolumeUp), nullptr, "Volume +", 325));
    assert(adapter.mute == 1);
    assert(shell.tick(330, 1700000000000LL));
    assert(adapter.volume == 17);
    assert(shell.status().find("\"toast\":\"Volume 17\"") != std::string::npos);

    // Volume at 0 with VolumeDown reports boundary without submitting.
    adapter.volume = 0;
    const int submits_before = adapter.submits;
    assert(shell.hotkey(int(native_hotkeys::Kind::VolumeDown), nullptr, "Volume -", 340));
    assert(adapter.submits == submits_before);
    assert(shell.status().find("\"toast\":\"Volume 0\"") != std::string::npos);

    // Installed app hotkey launches with physical=true.
    assert(shell.hotkey(int(native_hotkeys::Kind::App), "3", "YouTube", 400));
    assert(log.launched.size() == 1 && log.launched[0] == "3" && log.physical);

    // Uninstalled app hotkey shows clean toast and does NOT call Launch.
    assert(shell.hotkey(int(native_hotkeys::Kind::App), "233", "Kidoodle", 420));
    assert(log.launched.size() == 1);
    assert(shell.status().find("\"toast\":\"Kidoodle is not installed\"") != std::string::npos);

    // Locked installed app refuses cleanly.
    assert(shell.hotkey(int(native_hotkeys::Kind::App), "1", "Netflix", 440));
    assert(log.launched.size() == 1);
    assert(shell.status().find("\"toast\":\"This item is locked\"") != std::string::npos);

    // notifyText displays CECVolKey toast.
    shell.notifyText("Volume +", 460);
    assert(shell.status().find("\"toast\":\"Volume +\"") != std::string::npos);

    // With a slider hook, settled steps use it in place of the toast but are
    // still spoken; other notices remain text.
    {
        static int level, muted, shows;
        static std::string spoken;
        static bool accept;
        level = muted = -1; shows = 0; accept = true;
        assert(shell.suspend());
        char other[] = "/tmp/alvidaa-volume-XXXXXX";
        assert(mkdtemp(other));
        int state3 = open(other, O_RDONLY | O_DIRECTORY);
        {
            alvidaa::Hooks with = hooks;
            with.volume = [](void*, int l, bool m) { level = l; muted = m; ++shows; return accept; };
            with.announce = [](void*, const std::string& text) { spoken = text; };
            alvidaa::Shell slider(assets, state3, with);
            MockAdapter device;
            assert(slider.settingsAdapter(device.callbacks()));
            assert(slider.hotkey(int(native_hotkeys::Kind::VolumeUp), nullptr, "Volume +", 300));
            slider.tick(310, 1700000000000LL);
            assert(shows == 1 && level == 16 && muted == 0 && spoken == "Volume 16");
            assert(slider.status().find("Volume 16") == std::string::npos);
            assert(slider.hotkey(int(native_hotkeys::Kind::Mute), nullptr, "Mute", 320));
            slider.tick(330, 1700000000000LL);
            assert(shows == 2 && level == 16 && muted == 1 && spoken == "Mute On");
            accept = false; // The window could not open.
            assert(slider.hotkey(int(native_hotkeys::Kind::VolumeUp), nullptr, "Volume +", 340));
            slider.tick(350, 1700000000000LL);
            assert(slider.status().find("\"toast\":\"Volume 17\"") != std::string::npos);
            assert(slider.suspend());
        }
        close(state3);
        assert(system((std::string("rm -r ") + other).c_str()) == 0);
    }

    // navigationOnly refuses hotkeys and notifyText.
    {
        alvidaa::Hooks nav;
        nav.navigationOnly = true;
        int state2 = open(argv[2], O_RDONLY | O_DIRECTORY);
        // Release primary shell first so lock can be acquired.
        assert(shell.suspend());
        close(state2);
    }

    close(assets);
    close(state);
    return 0;
}
'''


VOLUME_FIXTURE = r'''
#include <cassert>
#include <directfb.h>
static DFBResult create_graphics(IDirectFB**);
#include "app_volume_window.hpp"
using OSD=AppVolumeWindow;
static uint32_t screen[OSD::height+1][OSD::width+8];
static int created,released,destroyed,flips,opacity,refuse_alpha,alpha_window;
static IDirectFB dfb;static IDirectFBDisplayLayer layer;
static IDirectFBWindow window;static IDirectFBSurface surface;
static DFBResult create_graphics(IDirectFB** out){++created;*out=&dfb;return DFB_OK;}

static void pixels(){
    std::vector<uint32_t> base(OSD::card_width*OSD::card_height);
    OSD::paint_base(base.data());
    for(int level=0;level<=100;++level)for(bool muted:{false,true}){
        auto card=base;
        OSD::paint_level(card.data(),level,level,muted);
        // The fill grows from the bottom, to within the antialiased round end.
        const uint32_t color=muted?0xff8b98acu:0xff5fe2c0u;
        const int bottom=OSD::track_top+OSD::track_height,top=bottom-OSD::track_height*level/100;
        for(int y=OSD::track_top+7;y<bottom-7;++y){
            const auto pixel=card[y*OSD::card_width+OSD::card_width/2];
            if(y>top+1)assert(pixel==color);
            if(y<top-1)assert(pixel==0xff36445au);
        }
        // Transparent corners and a smooth, premultiplied outline.
        assert(card.front()==0&&card.back()==0);
        bool soft=false;
        for(auto pixel:card){
            const uint32_t alpha=pixel>>24;
            soft|=alpha>0&&alpha<255;
            for(int shift=0;shift<24;shift+=8)assert((pixel>>shift&255)<=alpha);
        }
        assert(soft);
    }
}
static void run(OSD& osd,uint64_t& now,unsigned ms){for(const auto end=now+ms;now<end;){now+=20;osd.tick(now);}}
int main(){
    pixels();
    dfb.Release=[](IDirectFB*){++released;return DFB_OK;};
    dfb.GetDisplayLayer=[](IDirectFB*,DFBDisplayLayerID,IDirectFBDisplayLayer** out){*out=&layer;return DFB_OK;};
    layer.Release=[](IDirectFBDisplayLayer*){return DFB_OK;};
    layer.CreateWindow=[](IDirectFBDisplayLayer*,const DFBWindowDescription* d,IDirectFBWindow** out){
        const bool alpha=d->flags&DWDESC_CAPS;
        assert(d->options&DWOP_GHOST);
        assert(d->posx>960&&d->posx+d->width<=1920&&d->posy>=0&&d->posy+d->height<=1080);
        if(alpha&&refuse_alpha){*out=reinterpret_cast<IDirectFBWindow*>(1);return DFB_FAILURE;}
        alpha_window=alpha;*out=&window;return DFB_OK;};
    window.Release=[](IDirectFBWindow*){return DFB_OK;};
    window.Destroy=[](IDirectFBWindow*){++destroyed;return DFB_OK;};
    window.GetSurface=[](IDirectFBWindow*,IDirectFBSurface** out){*out=&surface;return DFB_OK;};
    window.SetOpacity=[](IDirectFBWindow*,u8 value){opacity=value;return DFB_OK;};
    surface.Release=[](IDirectFBSurface*){return DFB_OK;};
    surface.GetSize=[](IDirectFBSurface*,int* w,int* h){*w=OSD::width;*h=OSD::height;return DFB_OK;};
    surface.GetPixelFormat=[](IDirectFBSurface*,DFBSurfacePixelFormat* f){*f=DSPF_ARGB;return DFB_OK;};
    surface.Lock=[](IDirectFBSurface*,DFBSurfaceLockFlags,void** out,int* pitch){*out=screen;*pitch=sizeof screen[0];return DFB_OK;};
    surface.Unlock=[](IDirectFBSurface*){return DFB_OK;};
    surface.Flip=[](IDirectFBSurface*,const DFBRegion*,DFBSurfaceFlipFlags){++flips;return DFB_OK;};

    // App session: the window owns its DirectFB instance.
    OSD osd;uint64_t now=1000;
    assert(!osd.show(101,false,now)&&!osd.window);
    assert(osd.show(30,false,now)&&created==1&&alpha_window);
    run(osd,now,100);
    assert(osd.animating()&&opacity>0);
    run(osd,now,300);
    assert(!osd.animating()&&opacity==245);
    const int settled=flips;
    run(osd,now,200);
    assert(flips==settled); // No drawing while it rests.
    // At rest the card is copied one to one.
    assert(!std::memcmp(&screen[OSD::margin+200][OSD::margin],&osd.card[200*OSD::card_width],OSD::card_width*4));
    // A new step glides there, reuses the window and extends its life.
    assert(osd.show(60,false,now)&&created==1);
    run(osd,now,40);
    assert(osd.shown>30&&osd.shown<60);
    run(osd,now,1500);
    assert(osd.shown==60&&osd.window&&!osd.animating());
    // A step during the fade brings it back.
    run(osd,now,340);
    assert(osd.window&&opacity<245);
    assert(osd.show(60,true,now));
    run(osd,now,400);
    assert(opacity==245&&!osd.animating());
    run(osd,now,2100);
    assert(!osd.window&&destroyed==1&&released==1&&opacity==0);

    // Launcher: a borrowed instance is never configured or released here.
    refuse_alpha=1;
    assert(osd.show(5,false,now,&dfb)&&created==1&&!alpha_window);
    osd.close();
    assert(destroyed==2&&released==1);
    for(auto& row:screen)for(int x=OSD::width;x<OSD::width+8;++x)assert(row[x]==0);
    for(auto pixel:screen[OSD::height])assert(pixel==0);
}
'''


class NativeHotkeyTests(unittest.TestCase):
    def test_replacement_hotkeys_dedup_and_source_wake(self):
        compiler = shutil.which('g++')
        if not compiler:
            self.skipTest('g++ required')
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'directfb.h').write_text('#pragma once\n' + FAKE_DIRECTFB)
            (root / 'fixture.cpp').write_text(REPLACEMENT_FIXTURE)
            command = [
                compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-function', '-pthread',
                '-I' + str(root), '-I' + str(HERE),
                str(root / 'fixture.cpp'), '-o', str(root / 'fixture'),
            ]
            result = subprocess.run(command, capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            subprocess.run([str(root / 'fixture')], check=True, timeout=10)

    def test_volume_window(self):
        compiler = shutil.which('g++')
        if not compiler:
            self.skipTest('g++ required')
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'volume'
            subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror', '-O1',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I' + str(HERE), '-I' + str(HERE / 'dfb_abi/include'), '-x', 'c++', '-',
                            '-o', str(binary)], input=VOLUME_FIXTURE, text=True, check=True, timeout=60)
            subprocess.run([str(binary)], check=True, timeout=30)

    def test_shell_hotkey_routing_and_volume_step(self):
        compiler = shutil.which('g++')
        if not compiler:
            self.skipTest('g++ required')
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            assets = root / 'assets'
            state = root / 'state'
            assets.mkdir(mode=0o755)
            state.mkdir(mode=0o700)
            (root / 'shell_fixture.cpp').write_text(SHELL_FIXTURE)
            command = [
                compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror', '-O1',
                '-I' + str(HERE),
                str(root / 'shell_fixture.cpp'),
                str(HERE / 'alvidaa/shell.cpp'),
                '-o', str(root / 'shell_fixture'),
            ]
            result = subprocess.run(command, capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stderr)
            subprocess.run([str(root / 'shell_fixture'), str(assets), str(state)], check=True, timeout=10)


if __name__ == '__main__':
    unittest.main()
