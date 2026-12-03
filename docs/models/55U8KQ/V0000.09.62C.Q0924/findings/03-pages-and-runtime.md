# 03 — Opening pages and runtime notes (2026-12-03)

Two things on this unit differ from the sibling guides: how the pages got
into the TV browser, and where some tools are. Everything here was observed
on the owner's unit.

## Opening a page without a second MQTT client

The project rule is one MQTT server per TV, and this TV's paired client was
Home Assistant. That client can already do what the alvidaa launcher does
when it opens a page: Home Assistant's `vidaa` integration has a `launch_app`
service, and calling it with `app: "TV Browser"` and a `url` loads that URL
in the TV's browser (app id 16 on this unit).

```
service: vidaa.launch_app
data:
  entity_id: <the TV's media player>
  app: TV Browser
  url: http://<lan-host>:<port>/<page>.html
```

Both pages of the root run, the probe page and the install page (which also
reads the installer log back), were opened this way, with the remote
untouched and no alvidaa server running. The pages were served by a plain
static HTTP server on the LAN with one POST endpoint that stored what each
page reported.

What this does not cover: the alvidaa launcher itself, pairing, and native
Home were not attempted here. Home Assistant is the only client this was
tried with.

## Stock tools (verified)

| Fact | Observation |
| --- | --- |
| Session PATH | `/usr/sbin:/usr/bin:/sbin:/bin` |
| Missing from it | `id`, `wc`, `sha256sum`, `uname`, `timeout`, `tr`, `tail` |
| No file transfer | no `scp`, no `sftp`; files were copied with `cat` over SSH |
| `iptables` | `/usr/local/bin/iptables`, not on the session PATH |
| Read `Uid` and `CapEff` from | `/proc/self/status` |

A static BusyBox placed in the app area covers the missing tools. The 65U6KE
report lists the same gaps for this build.

## Mounts (verified)

| Mount | Options |
| --- | --- |
| `/` | squashfs, read-only |
| `/var/local` | ext4, `rw,nosuid,nodev,noexec` |
| `/APPS` | ext4, read-write |
| `/OAD` | ext4, read-write; read here, never written |

## Firewall (verified)

Inbound TCP passes through the vendor chain `FIREWALL_IN_EULAON`. Its first
rules accept loopback, a packet mark, ICMP, and ports 8090 and 36669; then
follow `DROP` rules for debug ports (22, 23, 4444, 4445, 9100, 9222 and 9227
were listed before the output was cut). The install adds one IPv4 `ACCEPT`
for tcp/8008 at the top of that chain, and that is the rule the teardown
removes. The listing was cut off before the chain policy, so the stock
default and any later rule for 8008 were not recorded. The IPv6 listener on
port 8008 has no recorded `ip6tables` result.

## The host name identifies the unit (verified)

The kernel's host name is `SmartTV-` followed by twelve hex digits. It appears in `uname -a`,
`/proc/version`, and the root prompt, so those outputs identify the unit.
Redact them before posting a log. The repository's identifier check looks
for colon-separated addresses and does not catch this form.

## Stock launcher file (verified)

`/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js/app.js` is
byte-identical to the pin in the 55U61KEVS evidence: 323,596 bytes, mode
`0640`, md5 `8b1c61935b182beb9f476ee9d00e54f5`, sha256
`fbffe7293c5d4f118ab5c359da3769b891754cb96d83f6d6dc548791a8920f5e`. No
native Home was installed on this unit; the hash says only that the existing
adapters are the ones to try.

## Listeners after the install (verified)

Port 8008 on `0.0.0.0` and on IPv6 (the root lane), beside the vendor
listeners on 36669, 9009 and 9888.
