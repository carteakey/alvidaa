# Lane 3 native Home — preflight, trial install, and first-frame verification

**Dates:** read-only preflight 2026-11-29; stock restart test and temporary
candidate install 2026-11-30.
**Device:** Hisense 55A6NV / platform `55A60QUV`,
MTK9603, VIDAA `V0000.09.60L.Q0623` (minor version `L.Q0623.9.61.00-a20260727u`).
At the start of this follow-up, the original Hisense Home was open and the
custom Alvidaa Home app was closed.
The preflight used the existing root SSH session. The follow-up test wrote a
temporary script and captured process environment under an isolated
`/var/local/alvidaa-lane3-probe` directory, restarted stock `SystemUI`, verified
the result, and removed that directory. The vendor launcher bundle and its JS
caches were not changed; no native Home was installed.

## Findings

| Observation | Result | Evidence |
|---|---|---|
| Active operation-ui channel | `current -> CHB`; CHB is the live package directory | `/APPS/pkgs/tv.vidaa.app.operationui/current` |
| Stock launcher bundle | `/APPS/pkgs/tv.vidaa.app.operationui/CHB/apps/launcher/js/app.js`, 323,476 bytes, owner `305:909`, mode `0640` | remote `ls -l`; root shell |
| Stock bundle hashes | MD5 `45626039103fb60060618545dba6f0f5`; SHA-256 `5c9e0aeaa2eb5653cc8fda0fab7690ed0bacefd2f3801c8f61be9e99c41720d3` | read-only local capture under git-ignored `firmware/55A60QUV/...` |
| Existing profile match | Both hashes match the `65a85qevs` stock bundle in `tools/launcher-host/models.json` | local comparison; that reference is U09.60A / MTK9618, not this TV |
| Package metadata | `tv.vidaa.app.operationui`, `CodeBranch=VIDAA_UI_U961_IPK_MP_20260716`, `Version=9.61.00`, `Userid=305:909`, dual-channel package | on-TV `CHB/packageinfo.json` |
| UI engine | `/opt/hisenseUI/bin/SystemUI`; `startgui.sh` sets `PROCESS_NAME=SystemUI` and uses `secure_exec`-compatible engine path | read-only on-TV inspection |
| Cobalt JS caches | `compiled_js` and `uncompiled_js` exist under `/var/local/hisenseUI/cobalt_home/.cache/cobalt`; both are owned by `311:311` and mode `0751` | remote `ls -ld` |
| SystemUI live state at VIDAA Home | PID `958`, state sleeping, PPID 1, UID/GID `311:311`, executable `/opt/hisenseUI/bin/SystemUI`; `/proc/<pid>/environ` was readable | remote `/proc` inspection after owner returned to Hisense Home |
| SystemUI launch contract | argv is `/opt/hisenseUI/bin/SystemUI --encoded_image_cache_size_in_bytes=15MB --csp_mode=disable --url=file:///hisenseUI/index.html`; relevant environment includes `HI_UI_OPERATIONUI=/APPS/pkgs/tv.vidaa.app.operationui/current`, `HI_UI_HOME=/opt/pkgs/tv.vidaa.app.ui`, `HOME=/var/local/hisenseUI/cobalt_home`, `DB_HOME=/var/tvservice`, `MALLOC_ARENA_MAX=1` | read-only selected-field extraction from `/proc/31175/cmdline` and `/proc/31175/environ` after the restart test |
| App list contract | Stock launcher calls `app-service.getAppList({sceneCode:"launcher"})`; the service exports `getAppList` | captured launcher and app-service bundles |
| App detail/launch contract | Stock launcher requests `getAppInfo({appId,url,checkRange:1})`; the bundle uses `MP.start` with launcher recommendation command and app record fields | captured launcher and app-service bundles |
| Inputs contract | Stock code reads `all-inputs.getAllInputsData()` and invokes `changeSourceTo(sourceId,"launcher")` | captured launcher and all-inputs bundles |
| Settings contract | Stock launcher calls `setting.open("settings")` | captured launcher bundle |
| Native entry hints | Stock bundle references `_V_SDK_.vre` and contains the `/Launcher` route | captured launcher bundle; actual route-factory binding was not runtime-probed |

## Stock-only engine restart test

The reference `switch-home-65a85qevs.sh` script's path, cache directory and
stock MD5 (`45626039103fb60060618545dba6f0f5`) matched the measured 55A60QUV
facts. A temporary copy changed only its state directory to
`/var/local/alvidaa-lane3-probe`, then ran in `dry` mode. That mode checks the
stock app MD5, captures the live SystemUI environment,
restarts SystemUI through `secure_exec`, and leaves the app bundle and JS caches
untouched. It also writes `-1000` to the new process's `oom_score_adj` (best
effort), a process setting used by the reference switch script.

Observed result:

- The temporary script returned `OK mode=dry new=31175`.
- SystemUI PID `958` stopped; PID `31175` started as `/opt/hisenseUI/bin/SystemUI`
  with UID/GID `311:311`, PPID 1 and the expected capabilities.
- The launcher MD5 remained `45626039103fb60060618545dba6f0f5`.
- Both JS cache directories kept owner/mode `311:311` / `0751`.
- The root SSH connection remained available.
- The temporary directory, including the captured environment file, was removed.
- `/bin/sh` is Bash 3.2.57 and supports the NUL-delimited environment restore
  used by the script. All switch-script utilities checked (`md5sum`, `sed`,
  `pidof`, `grep`, `cat`, `kill`, `sleep`, `cp`, `chown`, `chmod`, `mv`, `rm`,
  `mkdir`) are present. `df`, `wc`, and `tr` are absent; the restart script does
  not require them.

This confirms the stock UI can be restarted with the measured process
environment and available shell tools. It does **not** verify route replacement,
the native component, app launch, source switching or Settings.

## Temporary native Home trial

After the owner authorized a temporary replacement, the installer ran the
unverified pairing with `--force --no-watcher`. The SSH transport was pinned to
the already-confirmed TV host key. Since `/var/local/alvidaa/config.json` is
absent on the TV, the installer skipped host-side recovery-record duplication
and built without per-input art; it still included the eight built-in device
silhouettes.

Observed result:

- Installer fetched the stock launcher again and verified its MD5 before
  writing. It created `/var/local/alvidaa/native-home-55a60quv/` and stored the
  stock app.js plus the original compiled and uncompiled JS cache directories
  under `backup/`.
- It replaced the CHB launcher bundle, reset the JS caches, and restarted
  `SystemUI` from PID `31175` to PID `3702`. The new process is live with UID/GID
  `311:311`, PPID 1.
- Candidate size: 1,385,700 bytes; SHA-256
  `a018b9ee337c233c32e608ad89a474127bae814294627826890e119a1d136b1f`;
  installed MD5 `f4f7e526d1ecbae14deb26e97352abb8`.
- Installer verification passed for the candidate bundle, engine restart and
  non-uniform 1920x1080 screen capture. The capture visibly shows the Alvidaa
  Home with its Apps overlay and a 46-app count. The overlay was open in the
  captured frame; this session did not send a remote-control key, so why it was
  open at capture time is unknown.
- The only verification warning was that the TV has no local watcher config.
  The server-side watcher remains disabled in `server/config.json`; the
  external Home app was not changed.
- Free space could not be measured because the TV has no `df` command in the
  checked paths. Cache backups totaled 884 KB, and the stock app backup is
  323,476 bytes.

The owner confirmed that apps open and work normally. Every input/source tested
from the Alvidaa dock switched successfully. The Home `Settings` tile and the
Settings entry opened while using HDMI both opened the separate VIDAA system
Settings page successfully, matching stock Home behavior. The Alvidaa-specific
`Launcher` settings surface is a different menu. If the interface is unusable,
restore the stock launcher with:

```sh
node tools/launcher-host/native-install.cjs rollback --model 55a60quv --host 192.168.15.30 --no-watcher
```

The rollback uses the on-TV stock and cache backups. Keep the current-boot root
SSH service available until the native trial is accepted or rolled back.

### Owner-confirmed BACK behavior (2026-11-30)

After the owner returned from the apps row with BACK, focus landed on
`TV Channels`. This is expected: when focus is in the apps area, the component
handles BACK by moving focus to the input dock; it does not exit the replaced
Home route. The screenshot taken immediately before this report showed the
main Alvidaa screen with YouTube focused in the apps row. This transition is
consistent with the launcher design, not a failure to return to the Hisense
stock Home. BACK from the app-list overlay or a Home Settings subpage is a
separate context.

### Owner-confirmed app, input and Settings behavior (2026-11-30)

- Apps launched from Alvidaa and worked normally.
- All tested inputs/sources switched successfully from the Alvidaa dock.
- The Home `Settings` tile and Settings opened while in HDMI both opened the
  separate VIDAA system Settings page successfully, like the stock Home.
- Pressing BACK from VIDAA system Settings returned to Alvidaa successfully.

The native Home's app launch, all tested input/source switches, system
Settings entry, return from system Settings, and BACK focus transition have
been owner-verified on this exact model and firmware. A later cold boot passed
the bundle, engine and frame checks again. Root SSH re-arm also passed that
boot once; see [finding 08](./08-boot-persistent-root-ssh.md).

The three service captures are kept locally under the git-ignored `firmware/`
directory; vendor bundle contents are not committed. Their SHA-256 fingerprints
are:

| Capture | SHA-256 |
|---|---|
| `app-service.js` | `0b52fba34778f9a98e45329071d71821991aeecb353951e7a1c38f39f15a565d` |
| `all-inputs.js` | `de4d4686cc02b4326c156feb197558d3f4d11f78ad474acbfdeefcbf52840beb` |
| `apc-service.js` | `41551e7322d38e30f71ce1b10a8748607a55a6f991bcd6a59f57927155536089` |

## Compatibility assessment

The matching stock launcher hash, package branch, engine path, file ownership,
cache layout and service method names make the 65A85QEVS U09.60 implementation a
useful comparison point. In particular, the source contracts observed here
align with the `native-platform-75u8qtuk.js` adapter family. They do not establish
that every SDK behavior or process-supervision detail is identical across
MTK9618 and MTK9603.

The `55A60QUV` model profile and pairing are registered in
`tools/launcher-host/models.json` / `variants.json` and are hardware-verified
for the behaviors exercised. One later cold boot passed the native Home checks
and root SSH re-arm; further cycles remain untested. The rollback procedure
also passed during the initial test boot. See
[finding 08](./08-boot-persistent-root-ssh.md).

## Verification status and remaining evidence

1. Functional native Home behavior is owner/device verified on this model and
   firmware during the current boot: app launch, tested source switching,
   system Settings, return via BACK and focus transition to TV Channels.
2. The candidate was built from the captured stock bundle (1,385,700 bytes,
   SHA-256 `a018b9ee337c233c32e608ad89a474127bae814294627826890e119a1d136b1f`),
   passed the JavaScript parser and is installed. Its variant pairing is
   registered as verified for `55A6NV / V0000.09.60L.Q0623`.
3. The TV has `/var/local/alvidaa/native-home-55a60quv/`; it has no
   `/var/local/alvidaa/config.json` and no old probe directory. The external
   server watcher remains disabled. `/var/local` is writable ext4, but free
   space could not be measured because no `df` binary was found.
4. The variant is installed again after a successful rollback/reinstall cycle.
   The rollback test is **passed** for this boot; reboot persistence has not
   been tested and the root SSH daemon is current-boot only.

### Owner decision (2026-11-30)

The owner chose to keep the Alvidaa native Home active and update it
periodically, rather than return to the Hisense stock Home while the current
setup is working. **Rollback test status: passed (current boot).** The original
launcher and caches remain in the on-TV backup directory as a recovery path.
Root SSH remains current-boot only.

The owner re-ran the install command while the native candidate was already
active. The installer correctly selected `switch`, re-applied the same
candidate (SHA-256 unchanged), reset the generated JS caches, and restarted
`SystemUI` from PID `3702` to `13234`. Bundle, engine and content-bearing
1920x1080 frame checks passed. The watcher warning is expected because the TV
has no local bridge config; the install used `--no-watcher`.

### Rollback and reinstallation test (2026-11-30)

The user then requested an actual rollback followed by a native reinstall. A
read-only precheck confirmed the active candidate MD5, saved stock MD5, both
original cache backups and the on-TV candidate. The commands were executed in
sequence:

```sh
node tools/launcher-host/native-install.cjs rollback --model 55a60quv --host 192.168.15.30 --no-watcher
node tools/launcher-host/native-install.cjs install alvidaa-55a60quv --model 55a60quv --host 192.168.15.30 --no-watcher
```

Rollback restored the stock launcher MD5 `45626039103fb60060618545dba6f0f5`,
restored both original JS cache directories, and restarted `SystemUI` from PID
`13234` to `14392`. The installer reported PASS for stock bundle, engine and a
content-bearing 1920x1080 frame. It then detected stock mode, selected
`install`, and restored the Alvidaa candidate (MD5
`f4f7e526d1ecbae14deb26e97352abb8`) with the same SHA-256 as before. The second
restart moved `SystemUI` from PID `14392` to `14843`; bundle, engine and
content-bearing frame checks passed again. A final read-only check confirmed
the candidate is active, stock bundle and original caches remain backed up,
and root SSH is still running. Thus the rollback path is **tested and passed
for this boot**, and the Alvidaa Home is active again. At that point reboot
persistence had not yet been tested; it was later verified once as recorded in
[finding 08](./08-boot-persistent-root-ssh.md). The expected missing-watcher
warning remained because there is no TV-side bridge config and `--no-watcher`
was used.

### Candidate refresh check (2026-11-30)

The model-specific install flow was rebuilt in dry-run mode from the captured
stock launcher. The resulting candidate MD5 was
`f4f7e526d1ecbae14deb26e97352abb8`, matching both the staged candidate and the
active CHB `app.js` on the TV byte-for-byte. The read-only
`verify-install.cjs` gate passed the bundle, live `SystemUI` process (PID
`14843`) and content-bearing 1920x1080 frame checks. It reported the existing
watcher warning because `/var/local/alvidaa/config.json` is absent. No new
install or restart was needed because the generated candidate was already
active.

The first generic `native-install.cjs status` call exposed a missing `status`
mode in this model's switch script; it returned `FAIL unknown mode: status`.
This was a code omission, not a missing package or shell incompatibility. The
TV has GNU Bash 3.2.57, with `/bin/sh` pointing to Bash, and all commands used
by the mode (`md5sum`, `sed`, `cat`, `pidof`, `grep`) are present. The switch
script now handles `status` before its mutating path. The prior copy was kept
on the TV as `switch-home.sh.pre-status-fix`; after updating the script, the
generic status command reported the active bundle, stock hash, engine PID
`14843`, and unknown phase/watcher. A before/after comparison confirmed it no
longer changes `switch.done`. The earlier failed invocation did overwrite that
marker with its failure. After confirming the candidate and `SystemUI` PID were
still active, the marker was restored to the previously verified
`OK mode=install new=14843`; subsequent status checks leave it untouched.
