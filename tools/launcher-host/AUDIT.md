# Audit: alvidaa native Home (tvOS variant)

## What this repo does:

`tools/launcher-host/native-tvos.js` is a single-file, ES5-only Vue-style component that renders a tvOS-shaped Home (app band at the bottom, input chip line under it, network pill, clock) inside the TV's own "cobalt" JS engine, replacing only the `/Launcher` route component of the stock vendor bundle. `build-native-tvos.cjs` concatenates the pinned stock bundle + `native-platform.js` (the SDK adapter) + the Home + `native-entry.js` (the route wrapper) into one self-contained `app.js`; `native-install.cjs` pushes that file to the TV and restarts the engine. `native-tvos.test.cjs` runs the component in a sandbox against a stub SDK: **61 tests, all pass** (I ran them).

**Load assumed:** one 55M650ME (`V0000.09.09C.P0930`), one owner, 1920×1080, the vendor engine's key map (HOME 36, SOURCE 505, ALLAPP 615, MENU_SRC 409, INFO 410, ENTER 13, BACK 8, arrows 37–40), remote key auto-repeat, and a file bridge at root 8 = `/var` (so `local/alvidaa_cast.flags` = `/var/local/…`).

---

## Must fix

### 1. `native-tvos.js:1541` (with `:437-438`, `:1358`) — a held OK button can uninstall an app the owner never chose

**What this is:** The app menu opened by a long press treats an ENTER key-down as a fresh press whenever the event carries no `repeat` flag, so it fires the highlighted menu item.

**Problem:** The "the same key is coming down again" fallback at `:437-438` only works while `_pressApp` is set, and the hold timer clears `_pressApp` at `:1358` the moment it opens the menu — after that only the engine's flag protects the menu. On a build whose key events carry no repeat flag (one this repo explicitly supports — see the test at `native-tvos.test.cjs:1228`), holding OK on an app for 1.3 s opens the menu and the next auto-repeat activates item 0; for an app that is last in the order item 0 is `Uninstall`, and the repeat after that confirms it. I reproduced it in a scratch harness: `removeApp` was called with the app id and the toast read `Removing Netflix`, with no owner input beyond the hold.

**Fix:** Remember that the menu was opened by a hold and ignore ENTER until the key comes back up — e.g. set `this._menuHeld = true` in `openMenu` (`:1341`), clear it in `closeMenu` (`:1345`) and in the key-up handler, and make `:1541` read `if (!repeat && !this._menuHeld) this.activateMenu();`. That deletes the need for a flag check in two places instead of adding one.

**If we skip it:** On a no-repeat engine, one long press on the last app in the order silently deletes that app — and the vendor call is already sent by the time the owner can react.

### 2. `native-tvos.js:775` (with `:701`, `:717`, `:735`) — one throw in the 1-second tick silently freezes the clock, the network poll and the toast

**What this is:** `tick()` runs straight from a `setInterval` with no error guard, and `readNetwork()`'s three catch blocks dereference `error.message` on whatever was thrown.

**Problem:** If the vendor network module throws a null/undefined (a native binding can), the catch block itself throws `TypeError: Cannot read properties of null (reading 'message')` — I confirmed that exact error in the sandbox. The exception escapes the interval callback, so the clock stops updating, the network indicator freezes, the cast switch is never polled again, and a toast already on screen never expires (nothing else clears it). The same hole means `start()` can throw at `:775`'s call to `readNetwork()` before `root.AlvidaaNativeActive = this` is set, leaving the Home half-started.

**Fix:** Wrap the body of `tick()` in `try { … } catch (_) { }` and change the three catches to `problem = (error && error.message) || String(error);`.

**If we skip it:** A single malformed answer from the network module leaves the TV showing a frozen clock and a stuck message with no way to recover except leaving the Home and coming back.

---

## Should fix

### 3. `native-tvos.js:398-403` (with `:1661-1668`) — the band does not re-align when the TV's app list changes under the owner

**What this is:** When the platform delivers a new app list, the Home clamps the focus index but never re-pans the band to the line that index now sits on.

**Problem:** `vm.clamp()` at `:403` fixes `rowIndex`, but `bandPan` is only ever moved by `move()` (`:1668`) and `snapPan()`. I reproduced it: with the band on line 1 (`bandPan` 173) and the list shrinking to one app, `clamp()` moved `rowIndex` to 1, `bandOffset()` became −7, and `bandPan` stayed 173 — so the focused plate is drawn 180 px above the band slot, floating over the wallpaper instead of sitting in the row. The Home stays wrong until the owner presses a key.

**Fix:** After `vm.clamp()` in the platform callback, call `vm.snapPan()` (or `vm.panTo(vm.bandOffset())`) — one line, and it reuses the existing snap helper.

**If we skip it:** After an uninstall, or after any TV-side app change while the owner is on a lower band line, the Home renders the wrong row with the focus floating in the wrong place.

### 4. `build-native-tvos.cjs:21` (with `native-install.cjs:695-700`) — the tvOS builder drops the art the installer reports as shipped

**What this is:** `build(stockFile, output, expect, options)` ignores its fourth argument; the sibling lane-3 builders bake `AlvidaaNativeInputArt` and `AlvidaaNativeAppColours` from it.

**Problem:** The installer reads the TV's config, prints `input art: N from config` and the app-colour summary, and hands both maps to the builder — and the tvOS builder throws them away. I built both bundles with identical options: the alvidaa bundle contains `AlvidaaNativeInputArt` and `AlvidaaNativeAppColours`, the tvOS bundle contains neither, and `native-tvos.js` has no code that reads either global. The operator sees the art reported as baked; the Home shows the generic silhouette and its own hardcoded brand table.

**Fix:** Either copy the six lines of `build-native-alvidaa.cjs:31-48` into the tvOS builder (and read the two globals in `native-tvos.js`), or make `install()` skip the input-art and app-colour steps for the `tvos` variant instead of reporting them.

**If we skip it:** The install log lies about what is on the TV, and every tvOS install pays for an SSH config read whose result is thrown away.

### 5. `native-tvos.js:75` — a fixed three-HDMI whitelist makes a fourth port unreachable

**What this is:** `KEPT_PORTS = { hdmi1: 1, hdmi2: 1, hdmi3: 1, avs: 1 }` is a closed list, and `filterInputs` (`:522`) drops everything else.

**Problem:** On a TV that reports four HDMI ports — the 65U8HAU in this repo's own findings reports `HDMI1`–`HDMI4` — HDMI4 is dropped from the band, from the input manager shelf and from the input line, and there is no path to it anywhere in the Home. The owner asked for "only hdmi and SV port", which a pattern expresses exactly; the fixed list silently loses a port the TV reports.

**Fix:** Replace the map with a test like `/^hdmi[0-9]+$/i.test(id) || id === "avs"` (keeping the tuner and the share entries out), which is also shorter than the map.

**If we skip it:** Any TV with a fourth HDMI port has one input the owner can never select — and the variant is `verified` on one model only, so `--force` installs on other models are exactly where this bites.

### 6. `native-platform.js:45-47` — the cold-start retry budget gives up after ~16 seconds and never re-reads

**What this is:** The adapter retries only while the list is empty or a read failed, and only six times, with delays summing to 15.75 s.

**Problem:** If the Home mounts before the app/inputs services answer and they answer later than that budget, `retrying` goes false, no timer is armed, and the list stays empty until an event happens to fire — the Home shows "The TV reports no apps" / "The TV reports no inputs" on a TV that has both, until the owner finds the `Refresh apps & inputs` item in the settings pane. The events bound at `:8-14` are the usual safety net, but `init-finished` and `launcher/show` can both have fired before the Home subscribes.

**Fix:** Keep the retry alive while the list is empty — e.g. raise the delay list and let `retrying` be true whenever `waiting`, without the `attempt < delays.length` ceiling — or re-arm one slow retry (30 s) after the budget is spent.

**If we skip it:** On a slow or rebooting TV the Home opens empty and says the TV reports no apps, which reads as a broken install rather than a slow boot.

### 7. `native-tvos.test.cjs` — the risky branches are the untested ones

**What this is:** The 61 tests cover the happy path and several deliberate regressions well, but the branches where the Home talks to the TV outside a normal key press are not covered.

**Problem:** Four specific branches are untested: (a) the live cast switch — the file changes while the Home is up, which is the whole point of the feature; the test at `:1043` only covers the file already being ON at start, and I had to inject a clock to verify the live path works at all; (b) the menu under an auto-repeat **without** a repeat flag — the test at `:1244` uses `repeat = 1`, so the branch that actually deletes an app (finding 1) has no test; (c) the tick throwing — the test at `:638` only covers a thrown `Error`, not the null case in finding 2; (d) the band pan after the app list changes (finding 3) — no test.

**Fix:** Add four small cases to the existing harness: mutate the cast file and advance five ticks with an injected `Date`; press ENTER twice with `repeat` undefined after the hold fires; make the stub network module throw `null`; shrink `v.apps` after a `DOWN` and assert `bandPan === bandOffset()`.

**If we skip it:** Each of the four findings above can come back silently — they are all invisible to the current suite, which is why they were not caught.

---

## Nice to have

### 8. `AGENTS.md:48` and `variants.json:22` — the repo's own map describes a Home that no longer exists

**What this is:** `variants.json` says the tvOS Home has "a working menu bar (Home | Apps | Inputs | Settings)", and `AGENTS.md` says "the app row on top (half-size plates, scrolling sideways, ending in the *All Apps* and *Settings* doors)".

**Problem:** The shipped Home has no menu bar (removed 2026-12-09), no All Apps door (removed 2026-12-11), the band sits at the bottom, and it moves vertically, not sideways. An operator reading either file before installing expects a different UI, and `variants.json` is what `native-install.cjs` lists variants from.

**Fix:** Rewrite the two lines to match the shipped shape: app band at the bottom, vertical pan, All Apps opened by the ALLAPP key, Settings as the last plate, inputs as a chip line under the band.

**If we skip it:** The next agent (or the owner) plans against a UI that is not on the TV.

### 9. `native-tvos.js:159`, `:208`, `:219` — the same helper set is carried by both lane-3 Home variants

**What this is:** `brand()`, `iconUrl()`, `signalOf()`, the app-name cleaning, the source naming and the tween engine are written out again in `native-alvidaa.js` (3275 lines) alongside this file (2387 lines).

**Problem:** Both bundles ship two copies of the same allowlists and colour tables, and they can drift — the alvidaa variant has the per-app colour and per-input art features this one lacks, which is how finding 4 went unnoticed.

**Fix:** Move the shared helpers into `native-platform.js`, which is already a part of every variant build (`variants.json` lists it in all eight), and have both Homes call them; that deletes code from both bundles rather than adding a layer.

**If we skip it:** Every fix to an allowlist or a brand table has to be made twice, and the two Homes keep drifting apart.

---

**Verdict:** The Home is well built and unusually well tested for the happy path (61 passing tests, ES5-clean, no dead code in the file — every method and helper has at least one call site), but two real defects can damage a TV session: a held OK can uninstall an app (finding 1), and one bad answer from the network module can silently freeze the Home's clock and leave a stuck message (finding 2). Fix 1, 2, 3 and 7 before the next install.

**Lean:** −120 lines, −0 dependencies possible (finding 9's shared-helper move; finding 4's "skip the art steps for this variant" option deletes rather than adds).

**Not checked:** I could not reach the TV or run `fake-tv.cjs` against this build, so every engine behaviour is inferred from the repo's findings and from the stub harness — in particular whether the target firmware sets `repeat` on auto-repeat key-downs (finding 1 fires only where it does not). I did not read `root-channel.cjs`'s `su`/`writeFile` internals or the `switch-home-*.sh` scripts beyond their call sites in `native-install.cjs`, and did not audit `native-alvidaa.js` or `deskbox-home.js` line by line (only grepped them for the shared helpers). I did not verify how the engine's CSS resolves the root-relative `url("/…")` branch of the icon allowlist (`:208`) on real hardware, and I left the private `firmware/` tree unread.
