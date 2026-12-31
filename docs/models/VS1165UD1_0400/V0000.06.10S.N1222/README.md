# Toshiba / Vestel VS1165UD1_0400 — V0000.06.10S.N1222

## Device information

| Field | Observed value |
| --- | --- |
| Manufacturer | Toshiba / Vestel |
| Internal model (VIDAA DevKit) | `VS1165UD1_0400` |
| VIDAA version | `U06.10` |
| Firmware (DevKit) | `V0000.06.10S.N1222` (release) |
| Platform (DevKit) | `MT9602_EU_A` |
| Chipset | MediaTek MT9602 |
| Browser | Chromium 88, ARMv7 Linux user agent |
| RemoteNow transport protocol | `2140` |

The internal model, platform, and firmware were read directly from the VIDAA DevKit information screen. The retail model was not established.

## Additional research

Following the initial unsuccessful rooting attempts, persistent root access and an experimental native Alvidaa launcher were successfully demonstrated on this model.

Further research contributed by [@PureBreadBagel](https://github.com/PureBreadBagel):

| Research | Description |
| --- | --- |
| [Root research](findings/01-ROOT-RESEARCH.md) | Persistent root access and SSH integration |
| [Hardware and firmware](findings/02-Hardware-and-firmware.md) | CPU, GPU, memory, storage, RNG and firmware limitations |
| [Alvidaa launcher](findings/ALVIDAA-LAUNCHER.md) | Native Lane 4 compatibility, persistent startup and automatic recovery |

**Evidence status:** Community reported.

### CPU identification

![CPU architecture and instruction extensions](evidence/cpu-identification.png)

### Supervisor status

![Experimental Alvidaa supervisor status](evidence/supervisor-status-redacted.png)

This status snapshot shows the experimental supervisor's reported state at the time of capture; it is not by itself evidence of a successful cold boot.

## Initial preflight (historical)

The following observations predate the successful root and native launcher follow-up below.

### MQTT pairing

RemoteNow pairing completed using `vidaa-control`. This does not imply the alvidaa launcher or home-watcher paths work; those were not tested.

### Browser filesystem preflight — unsuccessful

- A local HTTP page was served to the TV browser through `http://vidaahub.com` using temporary local DNS redirection.
- The browser exposed `WebSDK_createFileRequest`.
- Direct JavaScript file-read probes, including a `../proc/version` path, returned an empty string (`""`).
- The alvidaa **recon v8** page completed its checks but reported `empty response from WebSDK_createFileRequest` for all of its file-read attempts, including `/proc/uptime`, startup scripts, package metadata, and `/var/local/otaTest.log`.
- The diagnostic displayed `[marker] missing`, but the read failure means this is not reliable evidence of the hook's presence or absence.
- **No filesystem write, root-hook installation, root-shell execution, or persistence test was performed.** The documented browser traversal/boot-hook method was not shown to work on this device. The empty responses alone do not identify the underlying restriction.

### IPK prerequisite exploration — inconclusive

- A read-only page in the **normal TV browser** reported that `vowOS`, `vowOS.service`, and `vowOS.service.syncExecute` were not exposed as JavaScript globals.
- A browser WebSocket connection to `wss://localhost:9888` failed or was rejected, without a reason being identified.
- Navigating the browser to `http://localhost:9009/` produced a white page; this does **not** demonstrate that the relevant package-service endpoint is available or unavailable.
- VIDAA DevKit could be installed from the TV interface, but it required authorisation for application development; no developer application was run.
- **No IPK package was transferred or installed.** The IPK root method remains untested.

## Initial preflight status / limits (historical)

Root access was **not achieved during initial testing**, but this device was **not proven unrootable**. Only the observed browser-based filesystem preflight failed; other chains are untested or inconclusive. The TV was not flashed or modified by a root payload.

## Evidence

The following photographs were captured during initial owner testing. Images are stored in the `evidence/` directory and linked using relative paths.

### alvidaa recon v8 — browser filesystem tests

The diagnostic completed, but its file reads returned `empty response from WebSDK_createFileRequest`. These results do not establish the cause of the failure or demonstrate that all root methods are blocked.

![alvidaa recon v8 showing empty file-read responses](evidence/alvidaarecon.png)

### IPK method — browser prerequisite check

In the normal TV browser, `vowOS.service.syncExecute` was not exposed and the WebSocket attempt to `wss://localhost:9888` failed or was rejected. No IPK installation was attempted.

![VIDAA IPK read-only prerequisite check results](evidence/vidaaIPKmethod.png)

### VIDAA DevKit — device identifiers

The DevKit information screen confirms `VS1165UD1_0400`, platform `MT9602_EU_A`, VIDAA `U06.10`, and firmware `V0000.06.10S.N1222`.

![VIDAA DevKit showing model, platform, and firmware](evidence/vidaaDevkit_stripped.png)

## What this guide includes and leaves out

This guide documents the Toshiba VS1165UD1_0400 running firmware V0000.06.10S.N1222, including the initial failed preflight and subsequent owner-reported root and experimental Lane 4 results.

Included:
- Confirmed TV hardware and firmware information.
- MQTT pairing results.
- Unsuccessful browser filesystem tests.
- Inconclusive IPK prerequisite tests.
- Screenshots of the initial diagnostic results.
- Owner-reported persistent root, downstream Lane 4 and recovery observations; limitations and follow-up teardown.

Not included:
- A working root exploit.
- Root installation instructions.
- Unverified filesystem write methods.
- Vendor binaries or private credentials.

The initial preflight did not achieve root. Persistent root was subsequently achieved by the owner (method withheld); see the follow-up below.

## Initial preflight teardown (historical)

No root payload, IPK package, or boot hook was installed.

To restore the testing environment:
1. Stop the temporary HTTP and DNS servers on the PC.
2. Restore the TV's DNS configuration to Automatic.
3. Remove DevKit through the TV's app management interface if removal is supported and desired.

No firmware was flashed or modified during testing.

## Follow-up: persistent root and experimental Lane 4 (2026-12-29)

**Status: community reported by [@PureBreadBagel](https://github.com/PureBreadBagel), on the same owner-operated TV.** The root and native launcher results below supersede the initial preflight status, not the historical failed browser tests. The retail model and country remain unconfirmed. This is an experimental downstream port, not a claim that the current upstream release works unchanged on U6.10.

| Claim | Evidence label | Owner observation |
| --- | --- | --- |
| Persistent root SSH | community reported | Non-interactive SSH on port 2222 reports all four UID and GID values as 0; access survived cold reboot. Public-key authentication is used; the interactive PTY path was not working. |
| Platform | community reported | ARMv7 userspace, MTK9602 family; the native launcher is built for the device ABI. |
| Persistent native launcher (Lane 4) | community reported | Experimental Toshiba U6 profile, supervisor and UI start on cold boot; startup traces report stock-owner stop, ownership granted and first frame. |
| Boot integration | community reported | Existing owner-managed post-root startup hook in writable storage launches supporting services and the launcher; stock restoration and integrity checks are retained. |
| Runtime-directory fix | community reported | A startup failure reported an existing/uncreatable PID-shaped staging directory. A unique-directory allocation patch built for ARM and booted successfully; repeated Return to VIDAA regression coverage remains outstanding. The original failure did not record errno. 
| Upstream release compatibility / other models | untested | The downstream changes have not been ported or tested against current upstream; no general U6 compatibility claim. |

### Architecture and scope

The owner obtained persistent root through a firmware-specific route; the exact method is withheld in this public report pending review under the repository publication policy. The earlier failed browser reads and inconclusive IPK prerequisites do not establish that all root paths were closed. Once root was available, the experimental native launcher was installed in writable storage, using a supervisor to coordinate stock UI ownership, native app hand-off and recovery. The persistent startup path, stock interlock and unique staging-directory fix are candidates for separate post-root product PRs. 

### Teardown and recovery (follow-up)

The experimental installation retains stock VIDAA as its recovery target and keeps backups of the original startup hooks, launcher binaries and integrity manifest. The owner has verified restoration to stock after launcher failure; the full uninstall procedure has not been requalified against the final combined setup. To revert the downstream additions, use the matching installation's rollback procedure, restore its saved hooks and binaries, and cold-boot into stock. Do not replace stock firmware, delete root-access files, or remove unrelated firewall rules as part of launcher teardown. This report does not provide a root-removal procedure or assert that a full factory restore has been tested.

### Open items

- Port the Toshiba profile, supervisor interlock and unique staging-directory changes to current upstream as separate product changes, with emulator and hardware regression tests.
- Repeat intentional Return to VIDAA, cold boot, fallback and uninstall tests.
- Review the root method privately with maintainers under the publication policy; no new executable exploit or persistence payload is included in this report.
