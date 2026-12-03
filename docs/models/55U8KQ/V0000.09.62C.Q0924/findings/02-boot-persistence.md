# 02 — Boot persistence (2026-12-03)

Root SSH came back without operator action after two boots on the same day.
This file records the marker lines and the timings taken from `/proc`.

## What the vendor service manager gives

`tv.vidaa.jsservice.basic` is on the writable app area, and its service
manager starts every service listed with `autoStart` in that package's
`serviceList.json`. The stock list names `ipchandler`, `tvinfo` and `hiutils`
(autostart, kept alive) and `fetcher` (neither). The install added one entry,
`re_sshd`, with `autoStart` set and `isKeepAlive` clear, in a two-file service
directory next to the stock ones, and kept a copy of the stock list.

The service runs as uid 314, which is the uid that can reach the superwatch
socket. Root is not kept: it is fetched again at boot by re-running the
package install.

## What the service does

On start it looks for the SSH port in `LISTEN` state in `/proc/net/tcp`. If
the listener is there it does nothing. If not, it sends the uninstall and
then the install command to the superwatch socket, waits, and looks again,
up to a fixed number of attempts. It appends one line per step to a marker
file under `/APPS`, which is how the boots below were read afterwards.

On neither boot did the install reply arrive within the service's 15-second
wait on the socket. The install completed all the same, and the listener
check saw the result. The 55U61KEVS record's marker shows `install=[91:0]`,
so that record did not time out.

## Boot 1 (verified)

Started with the vendor `/sbin/reboot`. Marker lines with the date dropped
and seconds since the service start added:

```
06:55:41  module loaded
06:55:41  re_sshd start pid=2860 uid=314
06:55:58  attempt 1 uninstall=[90:0] install=[TIMEOUT]      +17 s
06:56:03  ARMED: dropbear up                                +22 s
```

Root SSH worked afterwards. The first attempt had used BusyBox's own
`reboot` applet, which returned without rebooting (uptime kept running).

## Boot 2 (verified)

A later boot the same day. The marker shows the same sequence (date dropped):
the uninstall reply came about 23 s after the service start here, slower than
the 17 s interval on boot 1. The cause of that difference was not identified.

```
06:55:47  module loaded
06:55:47  re_sshd start pid=2893 uid=314
07:21:12  attempt 1 uninstall=[90:0] install=[TIMEOUT]
07:21:17  ARMED: dropbear up
```

Timings for this boot come from `/proc`, read 39 minutes into it:

| Reading | Value | Meaning |
| --- | --- | --- |
| `date -u` minus `/proc/uptime` | 07:20:43Z | boot time |
| service process, `starttime` in `/proc/<pid>/stat` | 635 ticks | started 6.4 s after boot |
| dropbear process, `starttime` | 1,230 ticks | started 12.3 s after boot |
| last marker line, `ARMED: dropbear up` | 07:21:17Z | about 35 s after boot |

The uninstall reply, the service's fixed 15-second wait for the install
reply, and a 5-second pause account for the difference between 12.3 s and
35 s: SSH is usable from about 12 s after boot, and the service only confirms
it later.

The owner did not record how this boot was started (the `reboot` command or a
power cycle), so the result is persistence across two boots, not a claim
about a mains cycle.

## The marker's clock is wrong early in boot (verified)

The first two lines of boot 2 are stamped `06:55:47`, yet `/proc` places that
start at 07:20:49Z. The marker clock jumped forward about 25 minutes within the first half
minute of boot 2, and was correct by the time the third line was written.
The source of that step was not identified. The 65U6KE report describes the
same jump.

Two consequences:

- Marker timestamps from different boots cannot be compared with each other
  or with wall-clock time. Use `/proc/uptime` and `starttime`.
- A marker timestamp that is earlier than the line above it is a clock jump,
  not an out-of-order write.

## Which reboot works

| Command | Result |
| --- | --- |
| BusyBox `reboot` applet | returns, nothing happens |
| `/sbin/reboot` (a symlink to `halt`) | real reboot |
| `/usr/local/bin/reboot` | present on this build, not tried |

## Re-arm without a reboot, and if the service fails

The package and the FaaS helper both live in the app area and survive a
reboot, so uninstall then install can be sent again from a page in the TV
browser at any time. The `postinst` stops the old daemon and starts a new
one, and removes its own firewall rule before adding it. That
delete-before-add is installer behavior. After two boots and one manual
install, one IPv4 `ACCEPT` for tcp/8008 was at the top of the captured
`FIREWALL_IN_EULAON` prefix. The listing was cut off before the chain
policy, so it does not show whether a later rule for 8008 exists.

## Residual state

The service directory, the `serviceList.json` entry and the marker file stay
until teardown. The teardown order is in [MODDING.md](../MODDING.md#teardown):
restore the stock list first, so the service cannot re-arm after the next
boot.
