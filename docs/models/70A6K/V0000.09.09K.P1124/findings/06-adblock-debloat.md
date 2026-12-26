# 06 — On-TV ad/telemetry blocking + vendor debloat (2026-12-22)

Owner-approved plan: network layer **plus** reversible vendor-file edits
(the 55M650ME shape). Everything below is on rw partitions; every edited
vendor file has a pristine backup and a self-restoring hook.

## A1 — the unit's ad/telemetry surface (read-only over root SSH)

- `/APPS/domain/domain_list.json` (4087 b, `ReleaseDate 2026-12-10`,
  `DomainArea "la"`): the BRA/LA map. **`dohServers` and `dohDomains` are
  empty strings** — same as the 55M650ME: no vendor DoH lane on this
  build, the system resolver is authoritative. The DoH REJECT backstop
  stays anyway (the map is re-fetched at runtime).
- Telemetry endpoints in the map: `rsc-ads`, `rsc-mntz`, `ter-jrnl-la`,
  `exc-jrnl-la`, `policy-jrnl-la`, `evt-la`, `dvcstatus-dataretrv`,
  `file-ul`, `recommend-ui-la`, `abtest-tv` (+ sponsored-content feeds
  `home-ui-la`, `layout-ui-la`, `topic-ui-la`).
- **The live log-service policy uses the SUFFIX-LESS hosts** — the
  55M650ME lesson reproduces exactly on this unit:
  `/APPS/varlocal/logservice/xml/report_policy_xml_file.xml` (21653 b)
  carries `serAddress https://ter-jrnl.vidaahub.com/json/bin/na/ter/terminal`
  and `excAddress https://exc-jrnl.vidaahub.com/...`, with `excStatus 1`,
  `serStatus 1`, per-event `eventStatus 1` list, `keepAlive 300`.
  `report_obtained_policy_xml_file.xml` is the byte-identical fetched copy.
- `/etc/resolv.conf` → symlink to `/var/local/etc/resolv.conf` (lane W
  shape): vendor ISP resolvers (v4 + v6), rewritten by DHCP at boot.
- `/var/local`: 222 MB free. busybox has `md5sum`, `diff`, `ps`, `kill` —
  **no `cmp` applet** (trap below). `nslookup` is a busybox applet without
  a symlink — call `busybox nslookup`.

## A2 — policy adaptation for the -la family (repo change)

The curated policy and allowlist covered -na/-sa/-eu but **not -la**:
`tools/vidaa-adblocker/policy/adguard-blocklist.txt` gained the four -la
telemetry sinks + four -la ad/feed hosts (8 new rules, 44 → 52), and
`allowlist.txt` gained the 20 -la service mirrors measured from this
unit's own map (auth, geo/time, voice, messaging, store, UI config,
`traffic-ui` following the -sa precedent). Merged policy:
**230 837 hosts, 5 344 335 bytes** (hagezi pro @ 69abb8a7 + ipanalytics
vendor list, both sha256-pinned, minus the allowlist). Sanity-checked:
every ad/telemetry host (incl. suffix-less jrnl) blocked; every -la
service + YouTube path allowed.

## A3 — build

`rustup` installed user-local by the owner (no sudo; the auto reviewer
refused the `curl | sh` installer — the owner ran it). `build.sh`
(self-contained musl via rust-lld): **473 476 bytes**, static ARM EABI5,
stripped, sha256 `849775b7…`.

## A4 — deployed shape

```
/var/local/vidaa-adblocker/vidaa-adblocker      binary (755)
/var/local/vidaa-adblocker/blocklist.txt        merged policy (md5-verified on TV)
/var/local/vidaa-adblocker-service.sh           canonical tv-service.sh (idempotent)
/var/local/alvidaa/debloat/                     edited copies (self-restore source)
/var/local/alvidaa/backup/                      pristine .orig backups:
    domain_list.json.orig (UhisApp 644 preserved)
    report_policy_xml_file.xml.orig (UhisLog 600 preserved)
    report_obtained_policy_xml_file.xml.orig
/var/local/otaTest.v1.bak                       hook v1 rolling backup
/var/local/alvidaa/resolv.conf.vendor           vendor resolver snapshot
```

**Vendor edits (minimal, byte-level):**
- `domain_list.json`: the 10 ad/telemetry endpoint values → `""`; keys,
  formatting and the `md5` field untouched (the stamp will mismatch — the
  map is re-fetched at runtime; the hook re-applies the edit on drift).
- both policy XMLs: `<excStatus>1</excStatus>` → `0` and
  `<serStatus>1</serStatus>` → `0` (the two active reporting channels off
  at the source); everything else byte-identical (same length).

**Hook v2** (`/var/local/otaTest.sh`, replaces v1, backup kept):
1. v1 root re-arm loop (dropbear 8008 + firewall ACCEPT), unchanged;
2. `vidaa-adblocker-service.sh` (idempotent pidfile/cmdline check);
3. resolver pin **only while the filter holds 127.0.0.1:53**
   (`/proc/net/udp` check) — `nameserver 127.0.0.1` + AdGuard **default**
   fallbacks (94.140.14.14/15.15 — never the family pair, which breaks
   YouTube), `options timeout:2 attempts:2`;
4. debloat self-restore (md5 compare, re-apply on drift);
5. DoH `:853` REJECT backstop (the `:443` pair lives in ALV_BLOCK from
   the root postinst);
6. a 10-minute watchdog (10 s beats) re-pins/re-applies against late DHCP
   rewrites and vendor re-fetches;
7. **kill-switch: non-empty `/var/local/hook.off` disarms everything.**

**Trap found and fixed:** the first v2 used `busybox cmp -s` — this
build's busybox has **no cmp applet**; the compare always failed and the
watchdog re-applied the debloat every 10 s (log spam + needless writes).
Fixed to an md5sum comparison; old watchdog killed before the script was
replaced (never overwrite a running shell script).

## A5 — verification

Live (pre-reboot): filter pid 3665; `www.youtube.com` → real addresses;
`vidaa-base-auth-la` → real (CNAME to the account service);
`rsc-ads` / `ter-jrnl` (suffix-less) / `evt-la` / `recommend-ui-la` →
`0.0.0.0`. The filter log showed live Netflix telemetry being blocked
(`ichnaea.netflix.com`, `customerevents.netflix.com`, `nrdp.logs.netflix.com`).
**Owner confirmed YouTube/Netflix/streaming load normally.**

Cold boot (with the launcher, [07](07-launcher-directfb.md)): new boot_id
`0845e34d…`; hook fired at uptime **5.95 s**, dropbear pid 998, firewall
re-inserted, `ARMED attempt 0`, resolver pinned; filter pid 1060;
`rsc-ads`/`evt-la` → 0.0.0.0 (A + AAAA), YouTube real; debloat md5
identical to the edited copy. No manual step.

## Teardown (this layer)

```sh
# filter
kill "$(cat /var/local/vidaa-adblocker/vidaa-adblocker.pid)"
rm -rf /var/local/vidaa-adblocker /var/local/vidaa-adblocker-service.sh
# resolver: restore the vendor snapshot (or let DHCP rewrite it)
cp /var/local/alvidaa/resolv.conf.vendor /var/local/etc/resolv.conf
# vendor files: restore the pristine backups
cp -p /var/local/alvidaa/backup/domain_list.json.orig /APPS/domain/domain_list.json
cp -p /var/local/alvidaa/backup/report_policy_xml_file.xml.orig /APPS/varlocal/logservice/xml/report_policy_xml_file.xml
cp -p /var/local/alvidaa/backup/report_obtained_policy_xml_file.xml.orig /APPS/varlocal/logservice/xml/report_obtained_policy_xml_file.xml
# hook: remove layer 2-5 (or restore v1: cp /var/local/otaTest.v1.bak /var/local/otaTest.sh)
# DoH 853 rules: iptables -D OUTPUT -d 8.8.8.8 -p tcp --dport 853 -j REJECT (and 8.8.4.4)
```

A reboot with the hook removed restores stock DNS and reporting.