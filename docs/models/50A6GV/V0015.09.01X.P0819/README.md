# 50A6GV — V0015.09.01X.P0819

- **Model:** 50A6GV
- **Firmware:** V0015.09.01X.P0819
- **SoC:** MTK9602
- **Region:** US (country code MEX)
- **VIDAA OS:** U09.01
- **Browser:** Chromium 111 "odin"
- **Reported by:** gh:JavToscano

Root chain replay of the [50A51HUV reference](../../50A51HUV/09.01O.P0813/README.md)
on a **third MTK9602 board family** — a Mexican-market 50A6GV, two build
letters/numbers newer than the reference (P0813 → P0819, O → X). The bridge,
traversal and boot-hook primitives reproduced unchanged; the divergences below
are new information, mostly in the cross-compile toolchain rather than the
TV itself. Claims are marked **verified** (done on this unit) or **untested**.

## Result

Pairing, launcher install (remote-controlled via `/api/open`), file-bridge
traversal/write, boot hook, and key-only root SSH: all working, following the
reference method unchanged. No read-only partition was touched; the kill
switch and hook removal were exercised (see EVIDENCE.md) and the unit was
handed back without the launcher server or hook left running.

## Chain (all verified on-device)

1. **Fingerprint** — SSDP `M-SEARCH ssdp:all` finds the MediaRenderer; the
   device descriptor's `modelDescription` leaks `transport_protocol=3290`,
   `brand=his`, `vidaa_support=1`. A LAN-served `fingerprint-full.html`
   census in the TV browser reads `Hisense_GetChipSetName()` → `MTK9602`,
   `Hisense_GetFirmWareVersion()` → the firmware string above,
   `Hisense_GetOSVersion()` → `U09.01`.
2. **Pairing** — VIDAA companion-app certificate (from
   `com.universal.remote.multi` v1's `res/raw/client_mobile_android.p12`,
   `openssl pkcs12 -legacy`), `modern` credential profile, on-screen PIN.
   Divergence 1 below governs the MAC format `server/pair.py` needs.
3. **File-bridge census (read-only)** — a minimal page using
   `HiUtils_createRequest("fileRead", …)` confirmed the errno leak
   (`open("/APPS//etc/passwd") → ENOENT`) and then the traversal:
   `../etc/passwd`, `../proc/mounts`, `../etc/inittab` all read cleanly from
   a page loaded via `/api/open` (no physical remote needed). This ran
   *before* any write, to confirm the chain applied to this exact firmware
   build before risking a write.
4. **Boot hook** — `fileWrite ../var/local/otaTest.sh` (mode 6, the
   mode-indexed `/APPS/` base) using the maintained `launcher/hookinstall.html`
   (hook v14), readback-verified immediately after the write. The hook fired
   on the next **full power cycle** (standby does not re-run `rc.local`,
   matching the reference).
5. **tvtools + dropbear** — static `busybox` 1.38 (musl, built from source,
   not the Debian build the reference used) and dropbear 2026.94, both
   cross-compiled for `arm-linux-musleabihf` with `zig cc` on macOS, applying
   the reference's three-lock dropbear patch set (shells check, pubkey perms,
   `get_user_shell` → `/bin/sh`) unchanged. Fetched at boot over bash
   `/dev/tcp` from a LAN TCP server. Key-only dropbear on 2222 (`-D` on a
   writable roothome, this reporter's own key — **never reuse the sample key
   baked into `launcher/hookinstall.html` in the repo**, generate your own
   and edit the two placeholders before running it). Telnetd on 2323 as the
   documented bootstrap/backup (unauthenticated — see SECURITY.md; this
   reporter's unit keeps it disabled after verification).

## Divergences from the reference (P0819/50A6GV)

1. **Pairing identity format.** Same as every other 09.01-generation unit in
   this repo: the Wi-Fi MAC must be **coloned** (`AA:BB:CC:DD:EE:FF`); the
   bare 12-hex form (as printed by the SSDP descriptor's `macWifi=`) is
   rejected with `rc=135` on all four credential profiles. Confirmed by
   probing both forms before pairing succeeded.
2. **`zig cc` cross-compile of busybox from source needs three fixes** not
   needed for the reference's prebuilt/Debian-built busybox:
   - `networking/tc.c` fails to compile against musl's `linux/rtnetlink.h`
     (`TCA_CBQ_*` undeclared) — disable `CONFIG_TC` (`tc` is not needed by
     the hook or dropbear).
   - `libbb/hash_md5_sha.c` references `sha1_process_block64_shaNI`, an
     x86 SHA-NI intrinsic path that should not be reachable on an ARM
     target — disable `CONFIG_SHA1_HWACCEL` / `CONFIG_SHA256_HWACCEL`.
   - `zig`'s bundled `lld` rejects `-Wl,--warn-common` and bare `-Wl,-Map,…`
     (`error: unsupported linker arg`) — both are only used by
     `scripts/trylink`'s informational/individual-applet paths; stripping
     them from `INFO_OPTS()` (and the unused `CONFIG_FEATURE_INDIVIDUAL`
     shared-lib loop, if that codepath is kept) is sufficient. Output
     binary is a statically-linked `ARM ELF32 EABI5` executable, matching
     what the TV's `/proc/version` reports (`armv7l`).
3. **No `ui_service` MQTT quirks observed beyond the documented ones** — not
   a divergence, listed to save the next reporter a re-check: `gettvstate`
   responded normally, `state` topic SUBACK succeeded (unlike the 32A35HUV
   P0814 report).

## Not attempted on this unit

- Native Home (lane 3) / DirectFB native launcher (lane 4) install.
- Any Home-UI DOM/CSS modification (the 32A35HUV CSS-canary and
  menu-chunk findings were not re-tested here).
- `euladpp_untar`, `identity_gate`, `devtools_forge` — not probed.
- eMMC partition backup/dump.
- Ad/telemetry `iptables` blocking (`tools/vidaa-adblocker`).

## Teardown (exercised on this unit before returning it to stock root state)

```
touch /var/local/hook.off          # arms the kill switch
rm -f /var/local/otaTest.sh        # remove the hook
rm -rf /var/local/tvtools /var/local/roothome
# reboot — the next OTA accepted will also revert all of the above
```

## Reproduces with

Reference guide: [50A51HUV / 09.01O.P0813](../../50A51HUV/09.01O.P0813/README.md)
— same steps, apply divergences 1-2 above. Scripts used unmodified from the
repo root: `server/pair.py`, `server/vidaa_server.py`,
`launcher/fingerprint-full.html`, `launcher/hookinstall.html` (edit the two
placeholders — fetch host and SSH public key — before use, see divergence
above and SECURITY.md).
