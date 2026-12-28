# Lane 4 DirectFB launcher on the 50A51HUV (2026-12-08)

**Owner-authorized, LAN-local verification** on `50A51HUV` (`09.01O.P0813`,
`MTK9602`, NA/SA, SELinux permissive). Root SSH target `<tv-ip>:2222`.

This records the first live hardware deployment of the standalone Lane 4
DirectFB launcher (`backends/directfb-launcher/`) on the `50A51HUV`, using the
prebuilt CI bundle without touching `/var/local/otaTest.sh` or any read-only
partition.

## Bundle and live auto-probe

- **Bundle:** prebuilt CI artifact `alvidaa-directfb-armv7` from GitHub
  Actions run `47992013380` (`6.13 MiB` uncompressed footprint, `79` asset
  files).
- **Auto-probe (`install-standalone.py`):**

| Field / Probe | Observed Value |
| --- | --- |
| Profile | `auto-hisenseui` |
| Target UI process | `proc=hisenseUI` |
| Install directory | `/var/local/alvidaa/directfb` |
| Restore strategy | `in-place` |
| APM hotkey config | `/usr/local/etc/apm/application-config-na-sa.ini` |
| On-TV busybox | `/usr/local/bin/busybox` v1.34.1 |
| C++ runtime | `/lib/libstdc++.so.6.0.28` |
| Vendor IPC / dock libs | `libcsp-lmq-r2tcp.so`, `liblodock.so` |

## Ephemeral RAM trials (`15s` and `3s`)

Two ephemeral RAM-backed trials (`15s` and `3s`) passed before staging to
`/var/local/alvidaa/directfb`:

- **Time to first frame:** ~`1.0 s`.
- **In-place stock `hisenseUI` restoration:** clean recovery with
  `failure: false`, `recovery.ok: true`, `overrideRemoved: true`,
  `sameBoot: true`, `lowerUnchanged: true`.

## Live staged deployment

Staged to `/var/local/alvidaa/directfb` without modifying
`/var/local/otaTest.sh`:

- **Detached launch:** started via
  `/var/local/tvtools/busybox setsid /var/local/alvidaa/directfb/boot.sh`
  (this firmware has no `nohup` command; see [11-firmware-notes.md](11-firmware-notes.md)).
- **Time to first frame:** ~`1.19 s`.
- **Visual verification (`1920x1080` HAL screenshot via `/usr/local/bin/screenshot`):**
  - `Nordic Fjord` backdrop rendered cleanly.
  - EST local clock displayed via glibc `localtime_r`.
  - 5 studio-rendered dock cards visible: `TV Channels▶`, `AV`, `HDMI1`,
    `PlayStation 5` (`LIVE`), and `Fire TV Stick` (`LIVE`).

## Operational trap: `otaTest.sh` v13 30 s dropbear kill loop

During live trials and installation, long SSH commands (`trial`, `install`,
`status`) were repeatedly severed with exit code `255` on a 30-second cadence.

- **Root cause:** `otaTest.sh` v13's immortal watchdog loop checked
  `pgrep -f 'dropbear -F' > /dev/null`, and its boot check ran
  `pgrep -f dropbear > /dev/null`. `pgrep` is absent on `50A51HUV`
  (`pgrep: command not found`), so the watchdog check failed every 30 s and
  fell into the fallback branch `kill -9 $(pidof dropbear)` — terminating the
  running `dropbear` daemon and every active SSH session along with it before
  restarting `dropbear`.
- **Deployment workaround:** pausing `/var/local/otaTest.sh` with
  `SIGSTOP`/`SIGCONT` around long-running deployment steps prevented the
  30 s kills without editing the TV's boot hook mid-test.
- **Canonical template fix:** [tools/otaTest-hook.sh](../../../../../tools/otaTest-hook.sh)
  is updated to v14, replacing both `pgrep -f dropbear` and
  `pgrep -f 'dropbear -F'` with `pidof dropbear > /dev/null 2>&1` (matching
  `pidof telnetd` and `pidof alvidaa-bridge` on the same watchdog line).

## Follow-up live verification (2026-12-08/09, `PR #165`)

After staging the initial bundle above, three follow-up live checks were
verified on `50A51HUV`:

- **Physical HDMI switching (`HDMI 3`) & app launch:** Fixing the missing
  `kilby.sl2.hdr.*` PVR policy keys when `type == 0` (`96151dd`) unblocked
  live HDMI input switching (`HDMI 3`) and app launch under `auto-hisenseui`.
- **Incoming AirPlay pairing PIN (`4785812` / `8dfef69`):** Sending an AirPlay
  request from an Apple device launches `AirPlayApp` via the `AirPlayBridge`
  APM event path and renders the 4-digit pairing PIN cleanly on-screen
  (post-`a7ff394`/`2853bf9` disconnect/settle self-return and daemon filtering
  remain pending live re-verification).
- **`Native Starter` sideload packaging:** Cross-built `examples/native-app-starter`
  (`GLIBC_2.4`), sideloaded it to `/var/local/alvidaa/apps/starter` via
  `install-standalone.py install-app`, and confirmed `alvidaa-supervisor`
  published `native_starter` (`"launchable": true, "runAs": "ui"`) in
  `/var/local/alvidaa/directfb/state/catalog.json`.

## Operational trap: cold-boot Power key discarded until `gui.loop.finished=1`

When Lane 4 (`boot.sh`) runs at cold boot from `/var/local/otaTest.sh`, the
physical Power button (`DIKS_POWER` / `0xF00F`) on the remote can stop working
entirely for the duration of the boot.

- **Root cause (`systemserver` + `tvmain`):** `hs::appmanager::KeyEventDispatcher::isKeyDiscard(DFBInputEvent*)`
  checks `event->key_symbol == 0xF00F` (`DIKS_POWER`) and tests
  `ApplicationManager+0x154` (`m_uiFinished`). When `0`, it logs
  `"UI is not ready, discard Power Key"` and discards the key before it ever
  reaches `postHotKeyEvent` or `SystemCtrlClient::issueSwitchOff()`.
- **How stock satisfies it:** `ApmBizValueObserver::ApmObserverUIFinished::notifyNewValue(int)`
  sets `ApplicationManager+0x154 = 1` when `kilby.sl2.i32.system.gui.loop.finished`
  transitions to non-zero (calling `stopAnimation(true)` if needed). Stock
  `/opt/hisenseUI/bin/hisenseUI` sets `kilby.sl2.i32.system.gui.loop.started = 1`
  in C++ and `kilby.sl2.i32.system.gui.loop.finished = 1` in JS (`uiLoadFinish(1)`).
  Because `boot.sh` stops stock `hisenseUI` early on cold boot (before JS
  finishes loading), `m_uiFinished` stayed `0` indefinitely.
- **Fix:** `NativeModelService::notify_ui_ready()` (called once per process
  right after `first-frame` in `native_replacement.cpp`) inspects
  `kilby.sl2.i32.system.gui.loop.started` and
  `kilby.sl2.i32.system.gui.loop.finished` over Model-RPC and sets any present
  `0` key to `1`, logging `{"stage":"ui-ready-notified","result":<bitmask>}` via
  `alvidaa-supervisor` (`result: 0` when already `1` in a warm restart, `2` or `3`
  when written on cold boot).

## 43A5FE native browser continuation (2026-12-18)

The companion model's native browser handoff (`docs/models/43A5FE/V0000.09.09F.P0930/NATIVE-BROWSER-WIP.md`)
identified the supervisor and UI admission gates for appId `16`. The UI also
has a separate URL scheme and length check in `catalog_launch`: the stock
catalogue token `browser` fails both. The UI now accepts this token only for
appId `16` with the `hibrowser` engine (store type `100`). Ordinary catalogue
apps and side-loaded tiles retain their existing URL checks. Host tests cover
the exact browser tuple and reject mismatched IDs, URLs and store types.

The current `fmtv/gl_raster.c` declares its minimal Khronos ABI types locally
and resolves EGL/GLES symbols via `dlopen`. The vendor EGL headers previously
reported missing are optional for this source revision. The remaining build
dependency is the complete ARM runtime, including FreeType, HarfBuzz and Boost.
The runtime subsequently built successfully using the repository's pinned
setup script. The resulting ARM UI passes the TV's actual C++ ABI check and
has the same shared-library and GLIBC requirements as the installed UI. It
was installed with a verified backup and byte-exact readback. A cold boot and
interactive launch are pending.

## Unverified on `50A51HUV` (not yet exercised)

- Native TV settings, pro sub-menus, and *"Open stock TV Settings
  (temporary)"* escape hatch.
- Post-`a7ff394`/`2853bf9` AirPlay disconnect/settle exit paths and STR
  standby/resume on `50A51HUV`.
- Interactive `Native Starter` launch, remote key input, audio chime, exit,
  log viewer, and in-UI removal.
- Persistent boot hook integration in `/var/local/otaTest.sh` (and cold-boot
  verification with the v14 watchdog fix installed on the TV).

### 43A5FE native browser keyboard follow-up (2026-12-18)

The owner confirmed successful appId 16 launch and page load after a cold boot. All text input fields lack the software keyboard and remote Back is ineffective. Stock HisenseUI owns the keyboard overlay and receives browser APM `vidaaInputMethod` events, then sends `IMEMessage` replies to `browser` with action `vidaaInputMethod`. The DirectFB replacement has no equivalent receiver or overlay. Back routing remains unqualified. The model working notes (`docs/models/43A5FE/V0000.09.09F.P0930/NATIVE-BROWSER-WIP.md`) contain the observed protocol and live launch evidence. Never record IME text or password values.

The owner clarified that Back should dismiss the keyboard when open and otherwise navigate Chromium history. A diagnostic-only UI/supervisor pair was built and installed with reversible backups. It emits fixed IME/Back stage names and suppresses raw browser IME fields. Cold boot and user interaction are pending.

Live diagnostic boot `5f2cc38f-40d4-4106-a613-0395db5599eb` received 28 Chromium IME requests across two browser sessions. The owner confirmed Back navigation works and chose the original Hisense keyboard. The existing stock-settings handoff restored HisenseUI in 20.6 seconds and returned on the physical Home key, with the launcher first frame 832 ms later. The model now opts into `stockBrowserHandoff`, which reuses stock restoration and starts app16 via a one-shot UID-311 model client without acquiring launcher ownership. Build and deployment were verified; the keyboard and automatic launch require the owner's next cold-boot test.
The previous diagnostic runtime later reported `broker-failed` / `display-cleanup-failed` after the manual return and attempted an in-place launcher restart. New browser handoff runtime verification remains pending.

The first stock-browser helper hung on the APM readiness query after stock
HisenseUI was restored, with a 25-second bootstrap deadline. The revised helper
bypasses APM registration and uses only the model RPC transport. The owner
requested live reloads. On boot `cb832ce4-d744-469a-b18d-aed16a41aff4`, the
existing stop-file path restored stock successfully in 20.4 seconds, removed
its supervisor PID file, and the normal boot entrypoint rendered the new UI
approximately 32 seconds after the stop request on the same boot. The model
working notes record the reversible update procedure. The next live test
reported source `browser`, app 16 `started` and `stock-browser-active`,
with a successful helper exit. Keyboard interaction requires owner confirmation.

The owner confirmed the stock browser handoff works but sees stock Home and
reported slow opening. Repeated logs attribute roughly 20.4 seconds to the
stock respawn grace period and three seconds to browser startup. The opt-in
voluntary browser handoff now caps the explicit-launch wait at two seconds,
using the existing single-attempt claim and rollback checks. The ARM build
and byte verification passed, and the same-boot live reload rendered the
updated launcher. The next live test reached stock active in 2.384 seconds
and browser active in 5.596 seconds from the handoff request. IME
confirmation is pending.

The owner confirmed the original keyboard works with the faster handoff.
Stock JavaScript maps startup reason `61627` to app 16. A bounded temporary
bind mount over `/tmp/powerontype` (original value `61455`) during graceful
restoration did not bypass stock Home. The original value was restored,
the temporary mount and file were removed, and the launcher restarted.
The startup-reason trial is not used by the product.

Removing the browser helper's fixed two-second settle delay yielded a
successful app 16 launch in 3.998 seconds. The helper retained the initial
model observer settling window and launch policy checks. Visual transition
and keyboard confirmation are pending.

The owner reported only stock Home with the early-launch build despite the
app 16 `started` receipt. Stock startup can supersede an early app launch;
the receipt is insufficient to confirm visible browser ownership. Restored
the two-second helper settling delay and verified known-working binary via
live reload. Stock's advertised loopback diagnostic port 9666 refused
connections. Eliminating the brief stock Home flash remains unverified.

### Direct browser keyboard trial on 43A5FE (2026-12-18)

The owner confirmed that the delayed stock handoff opens Chromium with a working keyboard but visibly flashes Home. The new trial sets `stockBrowserHandoff` to false and renders a separate DirectFB keyboard for app 16. The stock keyboard bundle supplied the message format and layout reference. The launcher implements its own keys and preview. No stock files were edited.

- Arrows move with wrapping. OK selects a key. The bottom row opens symbols, inserts a space, moves the caret and accepts the edit. The lower left letter key toggles case or switches symbol pages. Back sends IME code 4 while editing. Chromium retains page history handling outside the keyboard.
- On boot `cb832ce4-d744-469a-b18d-aed16a41aff4` the launcher was live reloaded after successful supervisor recovery. The installed UI SHA-256 is `5a4f1acffb6e7271cd841a0276564cab7ed10c063161eb57a07362bf79ca58c4`. Both files passed byte-for-byte readback. The supervisor stayed unchanged. Restore staged copies of `bin/alvidaa-ui.bak-pre-native-ime` and `model-profile.json.bak-pre-native-ime` to their corresponding active names while the supervisor is stopped to recover the delayed stock handoff.
- The first native session received nine IME notifications and returned to the launcher in 276 ms without a stock handoff. Notifications alone do not prove keyboard visibility, remote focus or successful text delivery. Keep field contents out of logs.

### Keyboard focus on 43A5FE (2026-12-18)

The owner confirmed the native keyboard appears. On attempted input the virtual arrow sometimes doubled and the keyboard disappeared. The first overlay used only `RequestFocus`. The follow-up requests DirectFB keyboard and pointer grabs while visible, releases successful grabs on teardown and requests focus once more on the first loss. The window event buffer remains the only keyboard input path.

The TV's `/mslib/libdirectfb-1.4.so.0.2.0` window constructor places the two grab/release pairs in slots 40 through 43 immediately after RequestFocus. The host ABI test covers these slots. The supervisor accepts fixed diagnostic stages for acquisition (result 3 means both succeeded), first input, focus loss, browser close/cancel and reply failure. No key symbols or field contents are included. Restore both `bin/alvidaa-ui.bak-pre-ime-focus` and `bin/alvidaa-supervisor.bak-pre-ime-focus` via staged copies while stopped to revert just this trial.

### Native tile artwork on 43A5FE (2026-12-18)

The side-loaded catalog rows have no icon key. The bridge icon cache is separate
from the DirectFB asset directory. Both shortcuts and the grid can resolve
bundled artwork locally using the runtime ID, including the `tile_` prefix.
The previous SVG conversion stretched wide logos such as Max into squares.
Keeping the source aspect ratio and fitting images into a wider slot fixed
this in the native emulator. Verification used a sample catalog. The physical
TV was unreachable at its previous address during this check.

### 43A5FE icon rollout (2026-12-19)

The live catalog has 47 vendor tiles plus `tile_homeassistant` and
`tile_jellyfin`. All 49 lacked icon keys. These two local IDs differ from
the newer installer IDs in the desktop fixture. The TV launcher cache had
248 UUID-named images. Matching the images visually allowed the existing
local asset loader to cover the full catalog without network fetches.
The TV closed SSH on the long list of individual UUIDs. A short cache glob
worked. Tar warned on zero timestamps and this firmware lacked `rmdir`.
The files passed byte-for-byte readback after the move.

The on-TV baseline matched the 18:53 keyboard focus build. Relinking the
old objects reproduced the original UI exactly. Only the shell object was
substituted for the icon trial. The local ignored directory
`firmware/directfb-launcher/icons-43-live/` holds the candidate, per-ID
image mapping and converted assets. To revert, restore a staged copy of
`bin/alvidaa-ui.bak-pre-icons` while stopped. The previous shell ignores
the additional files. Remove only matching assets from the 49-file list
if reclaiming space.

### Browser-only overlay trial (2026-12-19)

The owner confirmed that keyboard focus works well in TV Browser. Keyboard support in Jellyfin and Home Assistant remains pending.

The owner confirmed the previous icon rollout. The next live test combines the
`alvidaa-ui-ime-overlay` keyboard build with the same `alvidaa-shell.cpp.o`
as the verified icon build. Relinking without that substitution reproduced
the original overlay binary byte-for-byte. The staged and installed UI
SHA-256 is `99be07a16d4bb169e049c8d8dc082ced7190cea673fc7bc90c0339e9639b2143`.
All 49 icon files passed readback. The supervisor and model profile were
unchanged. The later sideloaded app and AccuWeather changes are excluded.
The launcher reported first frame and UI ready on the same boot.

The overlay requests `kilby.sl2.messages.ui.visible` and consumes navigation
through APM as well as DirectFB. For `browser-ime-grabs`, bits 1 and 2
represent keyboard and pointer grabs, 4 means the overlay write succeeded
and 8 means the flag was already set. The first input result is 1 for
window events or 2 for APM. Confirm single-step movement, two intentional
OK presses and Back dismissal on the physical remote. To roll back, restore
a staged copy of `bin/alvidaa-ui.bak-pre-overlay43` while stopped.

### Keyboard for sideloaded tiles (2026-12-19)

The owner confirmed browser focus works. The last browser session reported
grab result 15 and input path 2 (APM), then returned cleanly in 712 ms.
Both `tile_jellyfin` and `tile_homeassistant` were launchable in the live
catalog. The next UI uses the active tile ID as the keyboard reply destination.
The previous overlay build and all 49 icon files passed readback before the
update. The new UI combines the `alvidaa-ui-ime-tiles` build with the same
verified icon shell object. The supervisor, model profile and AccuWeather
support were unchanged.

The installed `tiles43-live/native-replacement-fmtv` matched SHA-256
`c1424ec5cf130dfc437e551f8da2ce1b3bea792ed9f84ed6e42b727017d3c0d9`.
After a same-boot reload both tiles were accepted, first frame appeared,
and UI ready returned 0. Jellyfin requested the keyboard, acquired both grabs and the overlay
(result 15), received APM input (2) and closed. Text delivery and Home
Assistant still need interactive confirmation. To revert while stopped, restore a staged copy
of `bin/alvidaa-ui.bak-pre-tiles43`.

### 43A5FE P0930 Jellyfin audio keys (2026-12-19)

The owner confirmed Jellyfin playback and reported dead volume keys. The APM
app switch handler passed audio through and the ordinary launcher hotkey
queue rejected it after graphics release. The keyboard only consumes navigation.
For `tile_jellyfin`, queue physical APM volume and mute presses in the active
app generation. The session loop applies the existing bounded main sound
controls without requesting launcher focus. Drop stale presses after 400 ms
and ignore held mute repeats. CEC messages and other apps retain their prior
handling. Audio response still needs a physical remote test during playback.

### 43A5FE P0930 shared app controls (2026-12-19)

The owner confirmed volume changes in Jellyfin. No level appeared because the
Home renderer is suspended. The shared app build reads back the model level
and mute state after a step. It draws a 420×80 ghost window on layer 1 for
1.8 seconds without taking focus, grabbing input or changing UI visibility.
Channel Up and Down (DirectFB 0xf046 and 0xf047) bypass dynamic launcher
bindings. The app decides what to do with them. APM keyboard requests are
accepted for the foreground app, with replies addressed to the requesting
engine and the active ID. Standalone apps must send the IME protocol from
their own registered app name. Apps with private input systems can continue
to provide their own keyboards. The owner confirmed the volume indicator
works in Jellyfin. Physical cross-app testing remains pending.

### 43A5FE P0930 AccuWeather catalog refusal (2026-12-19)

The shared controls UI was paired with an earlier supervisor. The TV catalog
contained app 15 without a launchable flag. The supervisor must resolve the
exact AccuWeather token and store type 99 to its fixed hosted URL and config.
The older weather UI would lose the shared controls. Keep the current UI.

In the sandbox both / and /tmp appeared owned by nobody. The broker fixture
failed at cat.valid() even with umask 022. The same seven broker and browser
tests passed with the real filesystem owners. Keep the path checks intact.

### 43A5FE P0930 Bulsatcom TV (2026-12-19)

The sibling TV player uses a file URL, unlike the loopback Homebrew catalog
entry. A local FRA2 icon named for the tile ID was installed before publishing
the minimal AppInfo row. Home refreshed without a restart. The player previously
accepted digits only through KeyboardEvent.key and could queue a channel while
on the login screen. The updated player accepts legacy codes and keypad keys,
confines tuning to playback and the channel list, and cancels pending digits
on focus loss. See the 43A5FE evidence ledger for test scope and rollback.

### 43A5FE P0930 Moonlight service trial (2026-12-19)

The TV has the FFmpeg 58 libraries but no Node.js on its usual paths.
Creating a service directory directly under /APPS/alvidaa returned EPERM
because the launcher protects that directory as immutable. Left it intact.
Rebuilt the ARM client with a dedicated server/keys directory under
/APPS/tiles/moonlight. The on-TV BusyBox chpst ran the native checks and
Go service with UID/GID 19001. The BusyBox wget test exited 255 without
output. HTTP GET via BusyBox nc confirmed 200 and exact asset readback.

### 43A5FE P0930 Moonlight discovery and reconnect (2026-12-19)

The TV kept its private client identity. The old page populated an address
but required a new Load games action on every open. The client confirmed
paired status and retrieved seven apps. Sunshine did not answer the legacy
ephemeral-source DNS-SD query here. Temporarily joining the IPv4 mDNS
group on port 5353 and querying `_nvstream._tcp.local.` worked from the TV.
After restarting just Moonlight, the live WebSocket discovered the PC and
loaded the same seven apps without a pairing operation.

### 43A5FE P0930 stale standby status blocks all apps (2026-12-19)

After STR resume, the shared APM status remained `finish_suspend` for
browser and subsequently teletext. The broker refused Bulsatcom, Jellyfin,
Home Assistant and browser launches with `idleStatus=false`; all other
admission gates passed. The installed files and catalog remained present.
A clean live stop via the launcher disabled marker recovered stock ownership
in about 20 seconds (same boot, lower unchanged, recovery ok). Removing the
marker and invoking the existing boot script restored launcher first frame
and UI-ready result 0. No binary or settings changes were made. App launch
after recovery still needs confirmation. Investigate stale APM status on
STR resume before changing the admission rules.
The owner confirmed apps launched again after the live recovery.

### 43A5FE P0930 Home Assistant remote navigation (2026-12-19)

Stock webengine configs 179 and 195 both set
`Preferences.mainWindow.spatial_navigation_enabled.default` and
`spatial_navigation_enabled.override` to string values `"true"`.
The current side-loaded tile resolver supplies empty AppConfigs, including
for Home Assistant. A per-tile spatial-navigation profile is a candidate
for testing without modifying the stock browser. The browser process also
uses `--dfb:cursor`; the TV exposes /dev/uinput and an existing virtual
mouse (uinput-custom-dev). This suggests a second possible route for remote
pointer movement, but cursor delivery and click/scroll behavior still need
TV qualification. No browser settings were changed during investigation.

The HA-only trial supplies the two stock preferences via AppConfigs, keeping
the existing 1080p store engine and other tiles' empty config. Broker tests
passed (normal host ownership required for the trusted-directory checks).
The ARM ABI check passed. Installed supervisor SHA-256
`b4b9f08e0b72a2cdc0b29081fe8fa6254cbffc604d22aab355255233475b0b60`.
Same-boot reload succeeded and UI ready returned 0. Rollback: cleanly stop
the supervisor and restore `bin/alvidaa-supervisor.bak-pre-ha-spatial43`,
then remove the stop marker and run the existing boot script. Actual
dashboard focus movement awaits owner testing.

Owner testing found no change from the spatial-navigation preferences: the
D-pad only scrolls the main HA element up/down. The existing virtual mouse
device is `/dev/input/event2` on this boot, with sysfs name
`uinput-custom-dev` and REL capability mask 0x107 (X/Y, Z and wheel).
The launcher UID 311 lacks the event group, so direct open is unavailable
without a narrowly scoped supervisor-mediated mechanism. A movement-only
probe should qualify browser pointer delivery before implementing remote
mapping. No input permissions have been changed.

The owner opened HA (generation 3). Movement-only REL_X/REL_Y/SYN writes
to the existing virtual mouse succeeded, but no cursor was visible. The
browser process held event0 and event1, not event2. Stock libwebengine.so
exports `HiBrowserInputInterceptor::handleKeyForVirtualMouse`,
`moveVirtualMouse`, and `setMouseState`, suggesting that the hibrowser
engine has its own cursor path. A supervisor candidate changes only
`tile_homeassistant` from store type 99 to hibrowser type 100 and removes
the unsuccessful spatial settings. Broker and ARM ABI tests passed.
Deployment was deferred because HA was still open; the running supervisor
remained the spatial-navigation trial. No pointer click was sent.

After the owner returned Home, the HiBrowser trial was installed and the
same-boot reload succeeded (UI ready 0). Supervisor SHA-256
`5da81caee2d084b14ee29500ac9e1e931b1eecf013d06b5157de418f8a726491`.
Rollback using `bin/alvidaa-supervisor.bak-pre-ha-hibrowser43` while
the supervisor is stopped. Actual HA launch and cursor behavior await
the owner's remote test.

Owner confirmed HiBrowser loads the HA URL with a working pointer, but
displays the regular browser toolbar. Read-only inspection found stock
`style`, `headless`, and `m_pureMode` strings together in
`libwebengine.so` and messages about suppressing the UI window while
preserving the cursor. The exact option is a trial: send
`option.style="headless"` for HA only. The native browser profile and
model-service tests passed. The UI was installed live (same boot, ready 0),
SHA-256 `81a3ba869a98b1affde5bd13c0e76978b4bf9d9508b2033c57cc03d3ac34b073`.
Rollback: stop and restore `bin/alvidaa-ui.bak-pre-ha-kiosk43`.
The physical toolbar/pointer test is pending.

At the owner's request, regular browser app 16 keeps its catalogue token
`browser` but the submitted HiBrowser launch URL is now
`https://duckduckgo.com/`. HA retains the headless option and its LAN
URL. No DNS, privileged browser bridge, or OTA policy changes were made.
Both test suites passed, ARM ABI check passed, and the combined UI was
installed with same-boot ready 0. SHA-256
`8453ff0a532a29c2f813f941dbc4136c5f16a567096dc7de7146a240eeb24a00`.
Rollback: stop and restore `bin/alvidaa-ui.bak-pre-ha-kiosk-search43`
(kiosk-only trial). Loading the external search page is not verified.

Owner confirmed the nested headless trial still showed the browser toolbar.
DuckDuckGo loaded (browser log HTTP 200), but offered its default-search
setup prompt. Stock browser web UI `js/utils.js` hardcodes Google/Yandex
in `getSearchUrl`; there is no DuckDuckGo selection in that function.
The browser's native setOptions log for ordinary browser shows an empty
`style` property even though the submitted ordinary browser launch did
not include one. This indicates another APM translation step. The second
trial includes the HA headless style at both the request top level and in
option, and uses DuckDuckGo's official no-JavaScript HTML search start
page for app 16. Stock files and DNS remain unchanged. Tests and ARM ABI
passed, live reload ready 0; UI SHA-256
`20116e5da9b4c726f5afc33584a2dfd418ba570a26b30b2d9267428f10f64476`.
Rollback: stop and restore `bin/alvidaa-ui.bak-pre-ha-kiosk-search2-43`.
Actual on-screen results await owner testing.

Owner confirmed both results work as expected: HA opens in kiosk mode
with remote-controlled pointer navigation, and the regular TV Browser
opens the lightweight DuckDuckGo search page. The combined UI above is
the accepted configuration for these two features.

### 2026-12-19 Moonlight controller trial on 43A5FE

PG-9129 appeared as a Bluetooth HID touchscreen/mouse (ABS X/Y and
miscellaneous touch buttons). Standard gamepad mode is X + Home on this
controller. Moonlight previously had keyboard-only menu navigation and
started GameStream sessions with controller mask zero. The updated
loopback service forwards full Gamepad API state through the receiver's
stdin and the native client calls LiSendMultiControllerEvent, including
a cleared mask upon disconnect. The browser maps D-pad/left stick and
A to menu actions. ARM build and Go tests passed, and the TV served the
updated page after live service restart. Backups of the three changed
files are under /APPS/tiles/moonlight with suffix .pre-pad. The controller
was disconnected at deployment, so real TV browser recognition and host
input remain to be tested.

The owner confirmed left-stick menu navigation, with missing D-pad
navigation, RT acting as Escape and no audio. PG-9129 in standard mode
registered js0; a passive capture showed ABS_HAT0Y (17) events. Added
unmapped hat-axis handling and a visible raw browser mapping readout,
plus suppression of Escape when RT is detected. Changed the host launch
request's localAudioPlayMode to zero and exposed RTC audio sent-packet
and received-byte counters. The ARM receiver build and Go tests passed.
Actual audio delivery and full controller mapping await the next trial.

### 2026-12-19 — Home network and weather widgets (host implementation)

The network status contract already supplies the link state, and its serialized
worker can refresh it from the Home page without adding model-RPC calls on the
renderer. `10` and `11` also denote connected (DHCP/static); `12–15` are WPS
errors. The native UI now consumes a typed connection mode from that snapshot.
Weather is opt-in and uses a bounded plain HTTP request to an explicitly
configured LAN server. A standalone native installation has no paired HTTP
server address, and country detection cannot resolve a city. The server can
approximate the city via WAN IP or accept explicit coordinates. See
[network and weather widgets](../../../../launcher/NETWORK-WEATHER-WIDGETS.md)
for configuration and cache behavior. Hardware verification remains pending.

Owner confirmed audio after the host launch request change. Moonlight menu
navigation was still too fast. The menu now shares a 300 ms movement
interval between gamepad and keyboard input, with a 650 ms initial held
controller delay and 300 ms subsequent repeats. Keyboard arrow events are
suppressed while controller direction input is active. The audio diagnostic
overlay was removed after confirmation. JavaScript syntax passed and the
installed HTML was verified byte-for-byte over SSH. Rollback is the page
backup `/APPS/tiles/moonlight/moonlight.html.pre-slow-menu`. Reopening
Moonlight loads the new page without rebooting the TV. Controller feel
awaits owner testing.

Owner reported shoulder and trigger mappings were wrong in games. The
PG-9129 (Bluetooth VID 1949, PID 0402) HID descriptor exposes separate
simulation gas/brake axes. Passive js0 capture confirmed LB/RB buttons
6/7, LT button 8 plus axis 5, RT button 9 plus axis 4, with both axes
resting at -32767. Moonlight's standard browser mapping interpreted
buttons 6/7 as triggers and 8/9 as select/start. Added a device-specific
raw Linux BTN_GAMEPAD mapping with normalized analog triggers and retained
standard Gamepad API behavior. The diagnostic line shows translated LB,
RB, LT and RT values. JavaScript syntax and synthetic mapping checks
passed. Verified OTA host freeze, installed the HTML atomically and
confirmed the loopback HTTP response. Rollback page is
`/APPS/tiles/moonlight/moonlight.html.pre-pg9129`. Host game verification
awaits the owner reopening Moonlight.

### 43A5FE live header and gamepad (2026-12-19)

The native widget build was installed on the 43A5FE without a reboot, following
a clean stock recovery and verified same-boot launcher takeover. The initial
LAN test returned a fresh local forecast, then direct, certificate-verified
HTTPS via the TV's `libcurl.so.4` was verified with the public CA asset.
The renderer cached the current and three-day forecast with an empty LAN endpoint.
The weather setting remains opt-in.

The PG-9129 produces Linux joystick records in `/dev/input/js0`. On this
kernel, successful `JSIOCGAXMAP` and `JSIOCGBTNMAP` return 64 and 1024 bytes,
respectively. Treating nonzero as an error rejected the device. Checking for
negative results fixed admission. The captured device exposes axes 0/1 (left
stick), 16/17 (hat), BTN_SOUTH, BTN_EAST and BTN_START. The supervisor's
private pipe conveys owned navigation events; live direction events and
selection of Moonlight were verified. The gamepad regression fixture covers
the positive return values, tap/repeat behavior, ownership, disconnect and
Start mapping. The Bluetooth header was corrected to combine kernel HID
addresses and qualified audio profiles, canonicalizing duplicate addresses.
The TV's kernel inventory showed the Hisense remote and PG-9129. The original
count of four exceeded the two live input devices. Only documented audio
profile states are included from the vendor list now. Status icons now
use antialiased raster art at 256×256.

The corrected header was installed with three verified `status_*.rgba` assets.
A 1920×1080 HAL screenshot confirmed Bluetooth count 2, crisp Bluetooth/Wi-Fi
symbols and the live local forecast. Gamepad Start now maps to Home; B maps
to Back. The host parity and gamepad regression tests passed (the parity
fixture requires a restrictive umask for its native log files). Rollback
binaries are `bin/alvidaa-ui.bak-pre-sharp-icons-start43` and
`bin/alvidaa-supervisor.bak-pre-sharp-icons-start43` under the install root.

Owner requested the header count exclude the bundled remote. The 43A5FE
reports the Hisense remote as Bluetooth HID `000d:3838`; its address is
excluded from both kernel and vendor audio contributions. Regression coverage
includes a duplicate vendor record for that address and a remote-only case
that returns zero. Live logs also confirmed that physical B and Start were
forwarded as Back and Home on the preceding build.

### 2026-12-19 Moonlight Android-inspired library and settings

The Android client's preferences include resolution, frame rate, bitrate,
scaling, host audio and optimization, controller deadzone and smaller
box art. Its box art request is GameStream `/appasset` with AssetType=2
and AssetIdx=0. The TV client now fetches that artwork through its paired
native HTTPS connection and serves only app IDs from the current paired
list. The native HTTP response allocation is capped at 2 MiB, and the
loopback service limits concurrent image requests to two. The TV page
uses a remote-navigable artwork grid and persistent settings, with 1080p60
at 20 Mbps retained as default. The native receiver consumes validated
resolution, FPS, bitrate, host audio and optimization settings. 4K is
experimental. H.264 and stereo audio remain the playback transport.
The page also implements stretch, stick deadzone, face button swap,
compact tiles, controller diagnostics and a WebRTC stats overlay.

ARM receiver and service builds, Go tests and JavaScript syntax checks
passed. On the TV, the staged receiver returned real PNG artwork for
Steam Big Picture, Shadow of the Tomb Raider and Saints Row IV. The OTA
host freeze and idle launcher state were checked, and the three files
were installed with `.pre-library` backups. The service restarted on
PID 11737. Live WebSocket app listing returned seven apps and the
loopback HTTP artwork endpoint returned a 24,833-byte PNG for Steam Big
Picture. An initial HTTP probe closed its write side prematurely and
received 404 because the artwork subprocess context was canceled; keeping
the socket open returned HTTP 200. Actual on-screen rendering and stream
configuration changes await owner testing.

### 2026-12-19 Nordic Fjord day and night wallpaper

The native UI selects a matching generated sunny fjord asset during
daylight. A fresh enabled weather forecast supplies the local daylight
flag, otherwise the TV's local clock uses 07:00–19:00. The existing
minute tick refreshes the scene even when idle. A missing daytime asset
falls back to the original fjord. The host clock-transition parity test
and ARM C++ ABI check passed. The full asset-preparation integration test
was skipped because rsvg-convert was unavailable; the daytime texture
was converted with the existing Pillow converter and verified byte for
byte on the TV.

On the 43A5FE, the OTA host freeze was confirmed, the new asset was
installed, and the supervisor exited cleanly before replacing the UI
binary. The previous binary is retained as
`alvidaa-ui.bak-pre-day-fjord43`. UI readiness and same-boot recovery
were confirmed. A HAL screenshot at 20:46 confirmed the original
nighttime wallpaper and the live weather widget. The daytime
transition was exercised on the host; daytime rendering on the TV awaits
the next daylight period.

### 2026-12-19 43A5FE power-off curtain duration

The vendor model RPC property `kilby.sl2.i32.gui.curtain.ms` is a
writable integer (range 0–5000, original 1000). Stock tvmain checks
whether the duration is zero before starting the closing-curtain timer.
Setting zero via the ordinary model RPC reduced the owner's measured
remote power-off delay from 2.173 s to 0.152 s; wake stayed about 0.217 s.
The property survived standby and its new value was saved by the vendor
to the persistent kilby registry. Cold boot readback remains unmeasured.
The full analysis, original value and rollback procedure are recorded in
the 43A5FE guide (`docs/models/43A5FE/V0000.09.09F.P0930/MODDING.md`).

### 2026-12-20 43A5FE Bluetooth device management

The stock 43A5FE SDK (`hisenseUI/static/js/sdk.js`) uses the same
`device.select` and `device.delete` address-based actions for keyboard,
mouse, keyboard/mouse combo, headphones, speakers and gamepad profiles
(1–5 and 7). The bundled remote is profile 6 and remains excluded from
native device actions. Its `ko` parser supports both a flat vector of
four-field device records and a JSON array with `deviceName`, `deviceAddr`,
`deviceType` and `deviceStatus` fields. The native adapter now accepts both
formats and retains fresh-state checks and explicit numeric pairing consent.
TV Settings now offers a Bluetooth category with discovery, pairing,
connection, disconnection, forgetting and adapter state controls.

Controller and adapter RPC regression tests passed, including the gamepad
workflow and the JSON list fixture. The ARM build passed the C++ ABI check.
On the 43A5FE the OTA host freeze was confirmed, the live supervisor exited
cleanly, and the replacement UI reached first-frame and UI readiness in
the same boot. The previous binary is retained at
`/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-bluetooth-settings43`.
Physical peripheral discovery and pairing remain to be tested by the owner.

Bluetooth was moved directly below Network using a common visible category
order for rendering and selection. Controller and RPC adapter tests passed,
and the ARM ABI check and live same-boot UI readiness passed. Rollback binary:
`/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-bluetooth-order43`.

### 2026-12-20 43A5FE Home settings app order

Home settings → Apps now places effectively shown apps first in catalog
order and sorts hidden apps case-insensitively by label. The settings cursor
follows the app ID after a successful visibility change, preventing repeat
OK presses from toggling a different app. All 19 native app configuration
scenarios passed, including visibility-only-list behavior, catalog refresh
and toggle focus. The host parity test passed with umask 022 (the default
002 created group-writable log fixtures rejected by the data reader).
The wider TV settings raster smoke separately failed at its PIN submission
assertion. ARM ABI validation passed; the UI was reloaded and reached
first-frame/readiness in the same boot. Rollback binary:
`/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-app-settings-sort43`.

### 2026-12-20 43A5FE three-row native Home

The native canvas now renders favorites above the inputs row, with Apps,
TV settings and Home settings permanently below both. Horizontal navigation
pages each content row independently; the bottom row always has three tiles.
Home/input focus retains the existing Down-to-shortcuts route, and Up enters
favorites when present. Pointer hits identify their target row regardless of
current focus. The five-favorite limit was removed from preference validation,
pinning, rendering and reordering; all apps in the supported catalog can be
pinned, subject to the existing preference-file size boundary. Version-2
view checkpoints preserve the favorite index and ID while accepting old
version-1 shortcut checkpoints. Host parity (eight favorites, paging, launch,
row order, pointer navigation and view restore) and all 19 app configuration
scenarios passed. The ARM ABI check and live same-boot first-frame/readiness
passed. Rollback binary: `/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-home-rows43`.

### 2026-12-20 43A5FE Home scrolling layout

The three-row layout now opens with favorites alone when pinned apps exist.
Down animates over 300 ms to the next screen containing both the TV inputs
and permanent shortcuts. Down again moves focus within that screen; Up
reverses the route. With no favorites, Home shows the bundled screen directly.
Home returns to the first screen and numeric input shortcuts work from all
three rows. Host parity verified animation, eight favorites, paging, launch,
checkpoint restore and pointer navigation; all 19 app configuration scenarios
passed. ARM ABI validation and same-boot first-frame/readiness passed.
Rollback binary: `/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-home-scroll43`.

### 2026-12-20 43A5FE default boot app

Home settings now has Default boot app below Default boot input. Left/Right
or OK cycles Off and the visible, unlocked, launchable apps alphabetically.
The saved app ID takes priority over boot-input and auto-switch settings.
The shell schedules a cancellable three-second launch on fresh startup and
on the existing Home-owned STR wake notification. Ordinary Home and app
return do not re-arm it. The native action callback previously rejected all
nonphysical selections, including the existing automatic input action;
boot-app launch now has a dedicated local selection-token authorization
and still passes the owned-session, route and settings-quiescence checks.
The automatic input integration remains unchanged. Host native parity,
19 app configuration scenarios, token lifetime checks and ARM ABI validation
passed. The new binary reached first-frame and UI readiness in the same boot.
Physical cold boot and STR wake with a selected app remain TV test cases;
STR wake from a foreign app or source is outside the existing Home-owned
wake notification path. Rollback binary:
`/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-boot-app43`. If preferences have
been saved by the new binary, remove only the `alvidaa_boot_app` property
from an atomic copy of the preferences before restoring the old binary,
whose strict schema predates that property.

### 2026-12-20 43A5FE favorite tile hold menu

Holding OK for 650 ms on a pinned Home favorite opens an anchored Rearrange
menu. A short OK opens the app on key release. The native gesture gate returns
the original press token on a valid OK release, retaining its original expiry,
ownership, generation and one-use checks. Holding or repeated OK-down events
never launch the app. In Rearrange, Left/Right swaps neighboring favorites,
keeps focus on the moved app ID across horizontal pages, and uses the existing
atomic preferences save (including retention of unavailable saved IDs). OK or
Back finishes; catalog removal, ownership loss and view navigation dismiss the
menu. The first host compile caught misleading indentation in the changed
branches; explicit statement boundaries fixed it. Native parity covered both
hold detection paths, release activation, cancellation and cross-page moves;
all 19 app configuration scenarios, native replacement and gesture-gate tests
passed. Host GLES raster screenshots verified both menu and rearrangement
layouts. ARM ABI validation and same-boot frame/readiness passed. Physical
remote hold testing is pending. Rollback binary:
`/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-favorite-hold43`.

### 2026-12-20 43A5FE favorite tile menu actions

The owner confirmed the physical remote hold menu worked. Its three rows now
support Rearrange, Remove from favorites, and Set as default boot app (Clear
when already selected). Up/Down moves the menu focus and OK applies the row.
Removal atomically updates the existing favorite-ID list, keeps the app in
Apps, and returns to the input screen if the last favorite is removed. Boot
selection uses the existing launchable/unlocked app eligibility and the same
boot-app preference as Home settings; unpinning leaves that independent
selection intact. Host parity verified set/clear/replacement, no immediate
launch, removal through the final favorite and retained app availability.
All 19 app configuration scenarios passed; host raster preview, ARM ABI and
live same-boot frame/readiness were verified. Rollback binary:
`/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-favorite-actions43`.

### 2026-12-20 43A5FE default app startup loop

After STR wake with Bulsatcom selected, the countdown fired from `Shell::tick`.
The launch callback suspended the shell for the broker prepare handshake, but
`tick` still reported a dirty frame. The resulting draw of the suspended shell
returned DFB_FAILURE, forcing ownership loss before prepare completed. The
supervisor restarted the launcher with a fresh countdown three times and
then restored stock UI in the same boot. Stop polling immediately if the
countdown callback suspends the shell, matching the ordinary remote launch
handoff. Record the kernel boot ID in the owned UI state directory before
arming the countdown so recovery cannot replay the startup attempt. A real
STR wake can arm a fresh countdown; ordinary app return cannot.

Host parity with a callback that suspends the shell verified no redraw after
handoff, no repeat for the same boot ID, a fresh attempt on a different boot
ID, STR wake and countdown cancellation. Gesture gate and ARM ABI checks
passed. Recovered the launcher live on boot 23fbe7aa-ca01-49a9-961d-ea56df90ed42,
with the existing `tile_bulsatcom` preference preserved. The boot attempt file
matched the live boot ID and the broker reported Bulsatcom started; no
supervisor restart or session failure followed in the observation window.
Rollback binary: `/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-boot-loop43`.

### 2026-12-20 43A5FE repeated app refusal after STR

After successful Bulsatcom startup playback, standby returned the app to
Home (`native-return`, source `None`, app status `stopped`). Subsequent STR
wake left the shared APM slot at `teletext/finish_suspend`. The next Bulsatcom
request was refused solely by `idleStatus=false`; catalog, policy, source,
firmware, and direct resident-app idle queries all passed. Browser was
`failed` (already accepted as idle by the direct query), AirPlayBridge and
Plex were stopped. This reproduces the December 19 refusal affecting all
browser-backed apps. For the verified 09F profile, accept the previously
observed browser or teletext `finish_suspend` shared status when the source
is exactly `None` and the independent resident-app query reports idle.
Keep the existing baseline, ownership, active-source and launch-policy checks.

Broker regression covered both stale status IDs, an active browser source,
non-idle resident apps, an active teletext status, and an unaffected profile.
The normal-ownership host run, ARM ABI and repository checks passed. The
supervisor was replaced live with SHA-256
`34a9d0beba69123d10b1fde4f4f18381b77585ec3a00e6529f1483b35290475a` and
confirmed UI ready with the same boot ID. Rollback binary:
`/APPS/alvidaa/directfb/bin/alvidaa-supervisor.bak-pre-standby-refusal43`.

Observed two real remote standby/wake cycles after deployment. Both Bulsatcom
requests passed admission and reached the browser source (generations 1 and
2), then returned to Home cleanly (state and launcher receipts respectively).
No new launch-refused or supervisor restart event was recorded. Screen
captures were taken after the returns and confirmed Home was usable.

### 2026-12-20 43A5FE input tile hold menu

The existing favorite tile gesture and popup now cover the input row. Hold
OK for 650 ms to open Rearrange, Hide input, or Set/Clear default boot input.
Short OK dispatches the same source action on release with the original
physical gesture token. Rearrangement swaps visible neighbors in the full
saved input order, preserving hidden inputs' positions and selected identity.
Hide uses the existing Home settings visibility operation, including the
last-visible-input guard. The default input row uses the same saved preference
as Home settings; the default boot app retains its existing priority.
Host parity covered short and long presses, both Home layouts, visible
neighbor moves across a hidden input, hiding and last-input protection,
set/clear boot preference and continued app menu behavior. All 19 native
app configuration scenarios, gesture lifetime, ARM ABI and repository
checks passed.

Installed UI SHA-256
`18bad3fcbe9c518ade9850ba45a8f876f8044739020d896de6b9529b8bebf9b2`
with clean same-boot supervisor recovery and UI-ready result 0. Rollback
binary: `/APPS/alvidaa/directfb/bin/alvidaa-ui.bak-pre-input-menu43`.
Physical input-menu testing remains. Code inspection also found that the
pre-existing native automatic input dispatch rejects nonphysical Input
requests, so saving the default input preference does not establish that
native auto-switch works on wake.

### 2026-12-20 43A5FE Moonlight service lifecycle

The Moonlight tile showed the browser's internet connectivity error when
its local HTTP service was absent. Port 8870 had no listener in
`/proc/net/tcp{,6}`; the TV's netstat applet returned 255. Starting the Go
service as UID/GID 19001 restored HTTP 200 on `/moonlight.html`. The prior
installation required a manual service start after boot.

The DirectFB boot script now optionally starts BusyBox `runsv` as the same
unprivileged account when the Moonlight service bundle is installed. It
starts asynchronously and uses runsv's singleton lock. The finish script
waits five seconds between attempts. Pairing files and the existing app
registration are untouched. The installed BusyBox `svlogd` applet crashed
with signal 11 even under a direct invocation as the service account, so
lifecycle events are recorded by the run and finish scripts in a rotated
64 KiB log instead.

Live verification used the exact boot startup block twice and observed a
single service process. Sending SIGTERM while no stream was active resulted
in an automatic restart from PID 10659 to PID 10792 with HTTP 200 on the
same page. The lifecycle log recorded the termination and five-second
restart delay. The launcher remained running throughout. Cold boot remains
to be verified. The boot script rollback is
`/APPS/alvidaa/directfb/boot.sh.bak-pre-moonlight-service`; use `sv exit`
before removing the dedicated service bundle. The failed logger directory
was renamed to `log.disabled-svlogd` within that bundle. Targeted launcher
boot tests and repository checks passed.
A subsequent BusyBox `wget` check also exited on signal 11. The TCP `nc`
request returned HTTP 200 and runsv still reported PID 10792 running.
