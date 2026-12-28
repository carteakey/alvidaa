# alvidaa findings — UI internals and the endpoint map

> Split from the original FINDINGS.md lab notebook. Canonical record; the blog and STORY.md draw from these.

## 13. UI internals & the endpoint map (Oct 30)

All 12 partition images captured (byte-verified). p41 `/APPS` walked:

- **R2's canary is live on channelA**: `index.html` (650 B) = the stock
  webpack loader + a red `alvidaa` badge div, with the original preserved as
  `index.html.alvidaa-bak` — the canary-edit path validated on the real UI.
- **The stock home is a thin shell**: `app.js` is 3.8 KB; `sdk.js` (883 KB)
  carries the platform logic. `process.env.json`: `BRAND: HIS, AREA: NA,
  PLAT: 9602, REPORT: false`. `hisenseUI` version `9.00.01.25.080417`.
- **The complete vidaahub.com service map** (~30 subdomains) lives in
  `sdk.js`: home-ui, recommend-ui, layout-ui{,-eu}, search-ui, topic-ui,
  detail-ui, member-ui, odinstore-vidaa, sport-vidaa, tvmodules-vidaa,
  pay-vidaa, msg, web, voice/vidaa-voice/iot-voice, ota-tv, file-ul,
  file-dl-test (promovod), device-ecom, oauth-auth, geo-bas,
  vidaa-base-auth{,-eu}. Plus `voiceservice-eu.hismarttv.com`.
- **`static/config/brand/` = ~50 three-letter brand configs** (his, lwe,
  jvc, phi, pan, tel, …) — theming only; the cloud map is brand-independent.
  `static/presetData/basicNationalInfo` = an image blob with national flags
  + info JSON (the "network-fed" national content).
- **Kill-list tiers drafted** in `firmware/ENDPOINTS.md` (gitignored):
  ALLOW = ota-tv/auth/geo-bas/icon-CDN; BLOCK = recommend/home/layout/
  topic/sport/promovod; LOG-first = store/pay/msg/voice/uploads.
- **Telemetry upload domain is runtime-resolved**:
  `hi_logreport_service` uses `getDomain`/`getDomainForUpload` against
  `vidaahub.com`; its API surface: `uploadFunctionSwitch`,
  `uploadGeneralFieldLog`, `uploadStoredSelfDefinedLogFile`,
  `uploadTvBacktrace`, `uploadOemOtaFailedFile`. Confirm the exact host
  from the `TVOUT` wiretap before blocking.
- `/data` (p27) = per-app silos (YTTV, amazon, netflix, vudu, airplay, QDA,
  webui) — third-party app state; keep images private.

## DoH evasion — the layer that beats DNS blocking

`/APPS/domain/domain_list.json` ships `dohServers: ["dns.google/dns-query"]` + `dohDomains: ["vidaahub.com"]` — vidaahub lookups bypass the LAN resolver via DoH by design. REJECT 8.8.8.8/8.8.4.4 :443 from the TV, then the fallback resolver (AdGuard) and its domain rules bite. Tiered lists: firmware/adguard-blocklist.txt + firmware/tvfw. The map self-declares the telemetry/ad hosts (evt-na, *-jrnl-na, rsc-ads, dvcstatus-dataretrv, file-ul) and is uid-314-writable via the bridge (mode 6).

## First wiretap window (Oct 30 – Nov 2, settings OFF)

1153 kernel-log lines harvested over ~26 h. Results:

- **447 DoH bootstrap attempts to 8.8.8.8:443** — the evasion fires
  constantly even with telemetry off. Countermeasure deployed live:
  REJECT 8.8.8.8/8.8.4.4 :443 (tcp+udp) at OUTPUT → lookups fell back to
  the LAN resolver (AdGuard) immediately (verified: `nslookup` answers
  from 192.168.0.85 post-deploy).
- **Telemetry confirmed despite settings OFF** — wiretap SYN hits match
  the domain map by IP: `ter-jrnl-na` (data-tenant-fluentd, 20.170.76.123,
  14 connections — a Fluentd log collector), `dvcstatus-dataretrv`
  (20.52.196.175), `file-ul`/account (131.189.128.123, plus 131.189.69.51
  same prod-eu-c range). The "off" settings do not stop the journal
  collector.
- Monetization range: 20.113.x (rsc-ads → monetization-tenant-ads) —
  now REJECTed at OUTPUT.
- Content CDNs (98.67.x, 48.201.x, 72.144.x, 13.227.x = CloudFront,
  172.217.x = Google, 89.187.x = cdn77) — UI/content traffic, left
  unblocked; they are not the ads feed.
- Tier-1 IP blocks deployed live over the tailnet (ter-jrnl + rsc-ads
  first) — the iptables layer and AdGuard layer now overlap.
- The hourly collector (`wiretap.log`) continues; the window stays open
  for the full baseline before the deliberate ON-capture.

## The kernel backstop was silently dead at boot (2026-11-05)

The wiretap baseline above was measured against a firewall that was only
half applied. Found while building the OTA-freeze utility, by listing the
chain instead of trusting the script.

**Symptom.** `iptables -L OUTPUT -n` on a fresh boot returned an empty
chain. The policy file `/var/local/tvfw` was present and correct, and the
boot hook sources it, so nothing looked wrong.

**Cause 1 — the binary was not there yet.** The hook sources `tvfw` near
the top of the script, before `/usr/local/bin/iptables` is on the effective
path. Every `iptables` call in the file failed, and a shell script that
cannot find a command does not fail loudly enough to notice. The rules
simply never existed.

**Cause 2 — the host list resolves at boot.** Tier 1 loops over the
telemetry hostnames and calls `nslookup` at source time, which is the one
moment DNS is least reliable. Even with a working `iptables`, the second
half would have no-opped.

**Measured.** Sourcing `tvfw` by hand with the system fully up landed the
four Tier-0 DoH REJECTs (`8.8.8.8` / `8.8.4.4`, tcp+udp, :443) and nothing
else — Tier 1 still produced zero rules, confirming the DNS half fails
independently of the path half.

**Consequence for the record.** The 26-hour baseline in the section above
was taken with the kernel backstop absent. The resolver layer (AdGuard
per-client rules) and the 79 INPUT DROP rules were doing the work; the
OUTPUT backstop was not. Any claim that "the layers overlap" needs the
chain listed, not the script read.

**Fix shape** (landed with the OTA utility): the policy defers itself,
bounded-waits for `iptables` to exist, uses absolute paths, retries DNS
instead of trusting boot-time resolution, and re-applies a freeze from a
state sidecar. Acceptance is a rule *count*, not a successful source.

## `nslookup` returns `0.0.0.0` for a blocked host, and scripts rule-ify it (2026-11-05)

Found while verifying that Tier 1 actually applied. The policy resolves each
telemetry hostname and REJECTs the resulting addresses. Once AdGuard
NXDOMAIN-pins those hosts, busybox `nslookup` answers **`0.0.0.0`** rather
than failing, so the pipeline produced:

```sh
iptables -I OUTPUT 1 -d 0.0.0.0 -j REJECT
```

A rule that can never match a real destination, sitting in the chain
looking like protection. It was only visible because the acceptance test
counted rules instead of trusting "applied".

**The general trap:** any script that resolves a hostname and acts on the
answer must filter `0.0.0.0` and `::` explicitly. A resolver that returns a
null address for a blocked name is indistinguishable from a resolver that
returned a real one unless you check.

**Second-order trap, and the reason this is written down:** once the
resolver blocks everything, "Tier 1 added zero rules" becomes the *correct*
outcome — but it was a *bug* an hour earlier. A status line that prints
only the count cannot distinguish "the resolver is doing the work" from
"the loop silently failed again". Report which case it is, not just the
number.

## The layered status, measured live (2026-11-06 — `alvidaa privacy status`)

Issue #15 turned the manual measurement into `alvidaa privacy status|hits|doh`
(read-only, tools/alvidaa.py). First live run caught the layered design
doing exactly what it was built to catch:

- **Kernel layer empty this boot.** tvfw's marker says "applied at T+6s",
  but `iptables -L OUTPUT` holds zero rules at T+47480s — the rules were
  applied and have since vanished. The vendor's late firewall re-init is
  the suspect (our INPUT ACCEPT holes for 8770/2323/2222 survived, so a
  full flush is unlikely; nobody has re-run tvfw since). Unproven which
  mechanism — the status command exists so the next boot either reproduces
  it or clears it.
- **Resolver layer carried the whole load meanwhile.** All 7 Tier-1 hosts
  NXDOMAIN-pin via AdGuard (192.168.0.85) — `0.0.0.0`/`::` answers. The
  kill-list held at DNS even with the kernel backstop gone. That is the
  design assumption holding in practice, and the reason "0 rules" needed
  the per-case wording from the section above.
- **The wiretap has been disarmed since the `.11` move.** No LOG rules in
  any chain, `dmesg` carries zero TVOUT/TVDNS lines, and every one of the
  1198 lines in `wiretap.log` has `SRC=192.168.0.12` (the pre-move era);
  not one line exists from `.11`. The file's mtime keeps advancing while
  its size is static — mtime proves nothing; armed means LOG rules in the
  kernel, which is what the command checks.
- **Correction to the Oct 30 window record above:** the "447 DoH bootstrap
  attempts to 8.8.8.8:443" were **port 53** — plain DNS aimed straight at
  dns.google, bypassing the LAN resolver, not DoH-over-443. Tier 0 blocks
  :443 only, so the hardcoded-resolver :53 lane is a separate leak if it
  recurs. `alvidaa privacy doh` reports the two transports separately.

## Cross-model privacy status check — 43A5FE (2026-12-20)

Read-only SSH inspection of the 43A5FE / V0000.09.09F.P0930 at
192.168.0.11, with the native DirectFB launcher running:

- `ps -ef` showed `hi_logreport_service` (PID 1753) and `mdharvester`
  (PID 1810) running alongside `tvmain`. Plain `ps` omitted other users'
  processes, so it is insufficient for this check.
- `/etc/resolv.conf` specified 192.168.0.1. The on-TV adblocker directory,
  service script and `tvfw` were absent. IPv4 OUTPUT policy was ACCEPT,
  with only two TCP/443 REJECT rules for 8.8.8.8 and 8.8.4.4 (both zero
  hits); NAT OUTPUT was empty. `ip6tables` was unavailable.
- `/proc/net/udp` showed a connected socket to 8.8.8.8:53 (UID 1001).
  This confirms a direct DNS path exists despite the TCP/443 rules.
- The active `/APPS/domain/domain_list.json` declared `DomainArea: eu`,
  empty `dohServers` and `dohDomains`, and EU-suffixed journal and event
  names. These EU names are missing from the curated Tier 1 policy.
- DNS queries from the workstation to the TV's configured router resolver
  returned public addresses for `ter-jrnl{-eu,}.vidaahub.com` and
  `exc-jrnl-eu.vidaahub.com` (20.170.76.123),
  `policy-jrnl-eu.vidaahub.com` (98.67.150.220), `evt-{eu,na}.vidaahub.com`
  (4.182.131.30), `dvcstatus-dataretrv.vidaahub.com` (20.52.196.175),
  `file-ul.vidaahub.com` (131.189.128.123), `tracking-vss.vidaahub.com`
  (4.185.197.67) and `rsc-ads.vidaahub.com` (20.113.0.141).
  The TV lacks `nslookup` and `getent`, so TV-specific router filtering
  was not tested. No telemetry payload capture was performed.

The native launcher alone does not establish telemetry isolation. No
configuration changes were made during this inspection.

### 43A5FE live privacy policy (2026-12-20)

Installed a dedicated IPv4 privacy policy under `/var/local/alvidaa-privacy/`.
The existing INPUT rules (8770, 2323, 2222) and OTA freeze were preserved.
No vendor binaries, service startup configuration, firmware partitions, or
root credentials were changed.

- The stock root `ps` view hid other users; `ps -ef` and `/etc/passwd`
  identified UhisLog = UID 306 and UhisMdh = UID 338. The new
  `ALVIDAA_PRIVACY` OUTPUT chain rejects their non-loopback network traffic
  and known collector IPs. It also blocks the common hardcoded DoH IPs on
  TCP/UDP 443 and DoT on TCP/UDP 853. The owner match was proven in an
  unattached test chain first.
- Built the repository's existing dnsmasq dependency (2.91, static ARMv7
  glibc via the local Bootlin ARM runtime, with DHCP/TFTP/inotify disabled).
  Installed as `dnsmasq` alongside `dnsmasq.conf` with 52 blocked domain
  suffixes from the curated VIDAA Tier 1–3 policy, the EU domain map,
  reported ACR endpoints and the existing OTA freeze. Runs as nobody (UID
  1), loopback-only on port 15353, forwarding to the router at 192.168.0.1.
  The private NAT OUTPUT chain `ALVIDAA_DNS` redirects IPv4 TCP/UDP DNS
  (53), including queries addressed to hardcoded Google DNS, except the
  resolver's own traffic to the router. No DHCP or resolver-file change.
- Confirmed by on-TV BusyBox nslookup that `ter-jrnl-eu.vidaahub.com`,
  `evt-eu.vidaahub.com` and `ota-tv.vidaahub.com` return 0.0.0.0 and ::
  through both the router IP and Google DNS. `example.com`,
  `www.wikipedia.org` and `www.debian.org` continued to resolve; the NAT
  upstream exemption and redirect both registered packet hits. IPv6 had
  only loopback/link-local interfaces and no usable default route;
  the TV lacks ip6tables. IPv6 WAN egress remains unverified if enabled later.
- After approximately 4.5 hours of live filtering, the owner rule for UID
  306 had 4,825 rejected packets, the UID 338 rule had two rejected
  packets (the test included connection attempts to the local router),
  with 24 more packets rejected to 20.52.196.175 and 22 to
  131.189.128.123. This is kernel packet evidence, not payload inspection.
- Existing BusyBox `awk` segfaulted while extracting the hook checksum;
  checking the complete `sha256sum` output worked. The original hook was
  unchanged at that failure. Both `/var/local/otaTest.sh.pre-privacy` and
  `/var/local/otaTest.v1.bak` were subsequently verified byte-identical to
  the original (SHA256 `69e51819ace920a37620fa00fc33a12c7722c94d1d997943fc96912d484f652d`).
  Appended only the delimited `ALVIDAA_PRIVACY_V1` watchdog fragment to
  the existing hook, with syntax check and atomic replacement. The watchdog
  checks/reinstates its own chains every 30 seconds; it does not flush or
  replace vendor chains.

Rollback from the LAN shell: `/var/local/alvidaa-privacy/apply.sh stop`.
This creates the `disabled` marker, detaches/removes both dedicated chains,
terminates only the verified filter process and prevents startup at boot.
To re-enable, remove that marker and run `apply.sh` followed by `apply.sh
watch` in the background (or reboot). The pre-privacy hook backup permits
restoration if the hook has not since been changed by another session.

The filter covers the measured endpoints and telemetry users. Other
shared service accounts, new destinations, encrypted protocols outside
this policy, and viewing-recognition consent still require independent
verification before claiming zero telemetry.

First cold-boot verification: at uptime 22–32 seconds, SSH and launcher had
returned, dnsmasq and the NAT chain were active, but the vendor firewall
had detached `ALVIDAA_PRIVACY` from OUTPUT. At uptime 45 seconds the
watchdog restored the jump, and at 72 seconds the logger UID rule already
had four rejected packets. The privacy watchdog was subsequently tightened
to check both OUTPUT jumps every three seconds, with a full repair and DNS
health check every 30 seconds. This reduces the observed post-init gap.

The 43A5FE consent file at `/APPS/euladpp/current/eula_dpp_status.ini`
had `pn9_datasharing=1`. Enhanced viewing, improvement, and personalised
ads were all `-1` (no affirmative consent); the HamService/ACR process
was absent on the all-user process list. General privacy and EULA were
accepted. Set the data-sharing flag to `0` with an atomic, ownership-
preserving replacement, after byte-verifying that reversing the single
line edit regenerated the original file. Its original backup is
`/var/local/alvidaa-privacy/eula_dpp_status.ini.pre-privacy`. To reverse the
consent change independently of the network policy, restore the original
flag from this backup through the same single-line edit, preserving any
subsequent consent changes.

Second cold-boot verification: at uptime 23 seconds, both OUTPUT jumps were
attached, the launcher and unprivileged dnsmasq were running, and
`pn9_datasharing=0` persisted. Subsequent SSH handshakes stalled at the
key-exchange reply (including Curve25519), although TCP 2222, 2323 and
36669 were open and the Dropbear SSH banner was returned. This indicates
an SSH session-establishment problem despite TCP reachability; the cause
has not been established. A physical power cycle was requested for final
verification.

Final verification after another cold boot (uptime 52–67 seconds): fresh
SSH sessions succeeded, all three existing INPUT accepts were present,
both privacy jumps remained attached, and the launcher supervisor log
recorded `first-frame`. All 52 configured blocklist domains returned both
0.0.0.0 and :: when queried from the TV using the hardcoded 8.8.8.8
resolver address. Ordinary DNS to the same address still resolved.
The NAT chain had 94 UDP and one TCP redirects, plus 57 upstream
exemptions. The logger owner rule rejected 16 packets, and the specific
collector rules rejected six packets to 20.52.196.175 and 16 packets to
131.189.128.123. The previously enabled data-sharing flag persisted as
`0`. The earlier SSH handshake stall was no longer present.
