# 55A56FEVS / V0000.06.12K.N1213 — launcher pairing works, self-install blocked

**Reported by:** [@Bakanda07](https://github.com/Bakanda07), gathered live with an AI
coding session (own TV, LAN-local, read-only probes before any write attempt).

> **Applies to `55A56FEVS` (FR retail), internal UPnP `modelName` `55A5FE`,
> firmware `V0000.06.12K.N1213` (VIDAA `U06.12`), Novatek `NT72671D`.** This is
> a different SoC family (Novatek, not MediaTek) and a much older VIDAA
> generation than every other guide in this tree except
> [VS1165UD1_0400](../../VS1165UD1_0400/V0000.06.10S.N1222/README.md), which
> shares the same symptom documented below. Root was **not attempted** on
> this unit — this guide only covers the no-root launcher lane (Lane 1).

## System profile

| Field | Value | Source |
| --- | --- | --- |
| Model (retail) | `55A56FEVS` | sticker |
| Internal model / `modelName` | `55A5FE` | UPnP `:3366/dd.xml` (`urn:restful-tv-org` schema, no `modelDescription`/`transport_protocol` field on this generation) |
| Firmware | `V0000.06.12K.N1213` | `Hisense_GetFirmWareVersion()` |
| VIDAA OS | `U06.12` | inferred from firmware id (not read directly) |
| SoC | Novatek `NT72671D` | `Hisense_GetChipSetName()` |
| MAC (WiFi) | decoded from UPnP `UDN` ASCII payload (`uuid:65383531-...` → hex-pairs → ASCII MAC) | same technique as the MTK9602 guides |
| `transport_protocol` | not observed — this generation's `dd.xml` doesn't carry it | n/a |

## MQTT pairing — works, legacy 2018 profile

All four credential profiles in `pair.py` were tried in order
(`modern`, `middle`, `standard`, `legacy`). The first three were rejected
with **MQTT rc=135 (Not authorized)** — same code as the "2024+ firmware"
wall, but for the opposite reason here: this firmware is *older* than the
2024 client-cert generation, not newer, so none of the dynamic-credential
profiles apply.

**What worked:** the `legacy` profile (static `hisenseservice` /
`multimqttservice` credentials) — but only once the **client TLS
certificate** was the real 2018 RemoteNOW one. A throwaway self-signed
cert failed the TLS handshake outright:

```
ssl.SSLError: [SSL: TLSV1_ALERT_UNKNOWN_CA] tlsv1 alert unknown ca
```

This firmware generation **does validate the client cert's issuer** at
the TLS layer — unlike the 09.01O.P0813 finding ("any cert completes the
handshake"), which does not hold here. The real cert is required.

- Cert source: `rcm_certchain_pem.cer` / `rcm_pem_privkey.pkcs8`, the
  public domain client cert bundle hosted at
  [`d3nd3/Hisense-mqtt-keyfiles`](https://github.com/d3nd3/Hisense-mqtt-keyfiles)
  (`hi_keys.zip`) — the same classic RemoteNOW cert referenced in
  [STORY.md](../../../project/STORY.md) (`CN=remoteclientmobile`, issuer
  `CN=RemoteCA`, valid 2018→2043). `pair.py`'s `cert_paths()` already
  expects these exact filenames as its non-2024 fallback; this repo does
  not ship them (gitignored), so they have to be sourced externally.
- With the real cert in place, `legacy` connected, the PIN dialog
  appeared on the TV, the PIN was accepted (`{"result": 1}`) — but **no
  `tokenissuance` push ever arrived**. This firmware generation's MQTT
  broker does not implement the token-exchange flow at all; the PIN
  dialog is cosmetic/compatibility-only on this build.
- **This is fine** — `vidaa_server.py` already handles "no `tokens.json`"
  by falling back to the same `legacy` static login directly, no
  `pair.py` run required. Just drop the two cert files in `server/keys/`
  and run `vidaa_server.py <tv-ip> <port>`.

## Launcher (Lane 1) — loads and is interactive

With the server running, opening `http://<server-ip>:<port>/` in the TV
browser renders the alvidaa canvas page normally (clock, tiles). Not
exercised beyond that (HDMI switching / app launch actions were not
tested on this unit yet — only confirmed the page loads and the MQTT
link is live).

## Self-install (`+ INSTALL AS APP`) — blocked, same symptom as VS1165UD1

`detectBridge()` in `launcher/index.html` checks for
`HiUtils_createRequest` and `Hisense_installApp`. **Neither exists** on
this browser — the install tile never renders. Enumerating
`window.Hisense_*` / `window.WebSDK_*` (via `fingerprint-full.html`)
shows this generation exposes `WebSDK_createFileRequest` instead (plus
`WebSDK_createLibRequest`, `WebSDK_hiSignVerify`, `WebSDK_hiSecurity`,
`WebSDK_writeTvRunLog`) — the same bridge family as
[VS1165UD1_0400](../../VS1165UD1_0400/V0000.06.10S.N1222/README.md).

**Read-only probe result:** `WebSDK_createFileRequest("fileRead", {path:
"websdk/Appinfo.json", mode: 6})` (and two alternate call shapes) all
return `{ret: true, type: "string", value: ""}` — an **empty string**,
not an error. No write was attempted.

**Origin-gating ruled out.** The VS1165UD1 report left open whether the
empty response was caused by the page's origin (served from
`http://<pc-ip>:<port>/`, not a TV-whitelisted host). We tested this
directly: stood up a local `dnsmasq` resolving only `vidaahub.com` to the
PC (TV's DNS server pointed at it manually, reverted after), served the
same probe page at `http://vidaahub.com:<port>/`, confirmed via
`document.origin` — **identical empty-string result.** This is not an
origin/CORS gate; `WebSDK_createFileRequest` on this firmware genuinely
does not return file contents for `fileRead`, regardless of the calling
origin.

**Conclusion:** self-install (Lane 1's `+ INSTALL AS APP`) is **blocked**
on this model/firmware with the bridges currently known. No write probe
was attempted (read returning an empty, not an error, string gave no
reason to believe a `fileWrite` would behave differently, and this repo
does not write blind). The practical workaround is manual: open the
server URL in the TV browser each session (bookmark it if the browser
supports bookmarks) rather than relying on the native-app tile.

## What this guide includes and leaves out

| Included | Left out |
| --- | --- |
| fingerprint, firmware, MAC decode | any filesystem write |
| MQTT pairing (cert requirement, profile that works, token-flow absence) | root, IPK, boot-hook — not attempted |
| the WebSDK empty-string symptom, confirmed origin-independent | a resolution for it — open problem |
| the vidaahub.com DNS test method (reusable for future testers) | any claim about *why* the bridge returns empty (firmware-side, unknown) |

Nothing was written to the device. No teardown needed beyond reverting
the TV's DNS setting to Automatic (done) and stopping the local
`dnsmasq`/HTTP server (done).

## Open items for a future session

- Try a `fileWrite` probe (not just `fileRead`) on `websdk/Appinfo.json`
  — the empty-string `fileRead` result doesn't prove writes are blocked
  too, only that reads are.
- Check whether `hisense://debug` (the pre-2021 hidden installer) still
  works on this very old build; it was not tried here.
- `Hisense_installApp` doesn't exist in the enumerated `Hisense_*` list
  on this unit either, ruling out the "Bananamafia era" fallback path
  from [findings/01](../../50A51HUV/09.01O.P0813/findings/01-mqtt-bridge.md#6-installing-a-web-app-as-a-native-app).

## Cross-reference

- Sibling report with the same WebSDK symptom: [VS1165UD1_0400](../../VS1165UD1_0400/V0000.06.10S.N1222/README.md)
- Cert sourcing background: [docs/project/STORY.md](../../../project/STORY.md)
- Publication policy: [DISCLOSURE.md](../../../DISCLOSURE.md)
