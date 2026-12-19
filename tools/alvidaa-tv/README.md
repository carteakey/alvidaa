# tools/alvidaa-tv

The TV-side lane for the **55M650ME** (`V0000.09.09C.P0930`, VIDAA
`U09.09`; MStar `m7332`, armv7): the supervisor loop, the timezone detector,
the casting switch and the two service launchers. Everything here runs **on
the TV**, as uid 0, out of the stock `rc.local` hook.

| File | What it does |
| --- | --- |
| `alvidaa-hardening.sh` | the supervisor loop — it re-applies the RAM-only rules (the firewall ACCEPT for the su lanes, the DoH REJECT rules, which only exist while the DNS filter is installed), re-pins the resolver **and its mode** (the apps cannot read the file otherwise), restarts the two daemons if they died, keeps the timezone file in place, syncs the clock, keeps the casting entries out of the Home, kills the log reporter and keeps the two vendor daemons off while the daemon switch says so |
| `cast-switch.sh` | the casting switch: AirPlay and screen sharing are out of the Home's input list, and `airplay on` / `screencast on` put them back |
| `daemon-switch.sh` | the daemon switch, one state per daemon: `masman` (the mass storage manager) **must be on** for any USB volume to reach the TV's media app - it serves the `fsal2` layer on 127.0.0.1:2121 that the media library's harvester scans through - and `dlna_service` (the DLNA renderer) stays off. `masman on` / `dlna off` set them one at a time; `enforce` is the loop's call |
| `tv-cpu.sh` | the meter: what each process costs over a window, the process and thread counts, the D-state threads and the load average |
| `measure-daemons.sh` | the one-shot diagnosis: what `masman` and `dlna_service` cost, then a kill and four minutes of watching for a respawn |
| `alvidaa-freeze.sh` | the freeze — it makes the project's own files read-only and immutable (`chattr +i`), so a power cut cannot damage a half-written file: the adblocker's system directory, the hardening loop and its copies, the app-network repair, and the native Home's state and stock backup. `/cache` stays writable (1777) and the boot hook and the deploy script stay writable on purpose — the freeze must not close the way back. `MODE=thaw` is the way out |
| `exfat-fuse/` | the USB stick: this kernel has no exFAT filesystem and refuses to register one at runtime (`register_filesystem()` → `-EBUSY`), so the driver is a **user-space** one — FUSE exfat 1.4.0 on libfuse 2.9.9, cross-built static for armv7. `build-exfat-fuse.sh` builds it on the host, `usb-exfat.sh` mounts/statuses/unmounts the stick on the TV (`/var/local/usb`); it writes the marker `/var/local/alvidaa/usb-exfat.want` when it mounts and takes it away when it unmounts, so the file service may mount the stick by itself but an explicit unmount stays an unmount. See the README in that folder |
| `media-exfat/` | the exFAT stick **in the TV's own Media app**: the platform never registers the volume (masman cannot mount exFAT), so the stock app shows no drive. The Media app's bundle lives in the writable operationui package, so it is patched there - five exact-match edits plus one helper, everything else stock - and the listing comes from our own `tvfiles` on 127.0.0.1:8099, because the platform file API cannot see the FUSE mount. The tile is named after the partition (`blkid`), and the eject/insert handling uses the platform's own event and wording. `tvfiles` also **follows the stick**: a FUSE mount is bound to the device node the stick had, so a mount that survived an eject reads nothing (EIO) and the player spins on it - the service drops the stale mount and makes it again on the node the kernel has now. The boot hook starts it, so the lane comes back after a reboot by itself. See the README in that folder |
| `fix-app-network.sh` | the app-facing network repair: it puts the resolver's **mode** back to 0644 (the DHCP client creates it 0640 owner `nwksrv` group `UGhisTvm`, and none of the app processes is in that group, so Chromium read an empty DNS config and every app said *Network Error — the network is not connected*), keeps the resolver and the DHCP client's saved state in step with the DNS filter, and hooks itself into the boot hook so the mode survives the next boot. Flags: `--dry-run`, `--boot`, `--adblocker=auto\|on\|off`, `--doh-block` |

The two service launchers live in the two project trees —
`tools/vidaa-su/scripts/tv-service.sh` and
`tools/vidaa-adblocker/scripts/tv-service.sh` — and are **not** copied
here: the deploy fetches them from the host under the names the lane uses
on the TV (`vidaa-su-service.sh`, `vidaa-adblocker-service.sh`), and the
pins in `deploy.sh` are the hashes of what the host serves.

The **boot hook** (`/var/local/otaTest.sh`) — the copy that runs as uid 0
from the stock `rc.local` at every boot, and that starts the two services
and the supervisor loop — is **not in this tree either**: it carries a
reverse shell, and this repo publishes no payload (see
`docs/DISCLOSURE.md`). The owner keeps his copy outside the repo. The
hook calls the two service files, and the supervisor loop calls them too,
so the boot path and the supervision cannot drift apart.

## The casting switch

The Home ships with the casting entries out of its input list. The policy
is one file, `/var/local/alvidaa_cast.flags`, which the Home reads through
the engine's own file API (`hisense.file.read("local/alvidaa_cast.flags",
8)` — root 8 is `/var`). It is read every five seconds, so the switch
needs no bundle swap and no reboot.

The vendor's side is the script:

```sh
sh /var/local/alvidaa/cast-switch.sh status
sh /var/local/alvidaa/cast-switch.sh airplay on      # AirPlay back in the Home
sh /var/local/alvidaa/cast-switch.sh airplay off
sh /var/local/alvidaa/cast-switch.sh screencast on   # Screen Sharing back in the Home
sh /var/local/alvidaa/cast-switch.sh all off         # the shipped default
```

`off` means the service is **gone**, not only hidden (the owner, 2026-12-17):
the AirPlay receiver and the bridge are killed and the loop keeps killing
them, and the screen casting sink — the process is `mi_daemon_sys.bin`,
though the vendor's APM entry is called `miracast` — is killed and stays
killed. The AirPlay bridge is APM's own (`isKeepAlive = true`,
`restore_time_when_crash = 10`) and its config is read-only under
`/usr/local`, so APM puts it back within seconds; with the vendor's marker
present it registers nothing and opens no socket, so what comes back is an
idle process. `all on` puts both back.

`airplay on` removes the vendor's own marker
(`/var/local/disable_airplay`), starts the receiver and restarts the
AirPlay bridge: the bridge is what registers the AirPlay input, and it
reads the marker when it starts — so a marker change alone changes
nothing. `enforce` is what the supervisor loop calls; it makes the TV
match the flag file and only touches the bridge when the state changed.

The DLNA renderer (content sharing) has its own vendor marker,
`/var/local/upnpstack/dlna_off`, and the loop restores it when it drifts. That marker is
**not** a disable: measured on 2026-12-11, `dlna_service` kept running with the marker in
place. The daemon switch is what keeps the renderer out.

## The daemon switch

Two vendor daemons are kept off: `masman` (the mass storage manager) and `dlna_service`
(the DLNA renderer). The vendor starts both at boot and neither has a switch we are allowed
to use, so the supervisor loop kills them while the switch says off. The policy is one
file, `/var/local/alvidaa/daemon-switch.state`, so it survives a reboot.

```sh
sh /var/local/alvidaa/daemon-switch.sh status   # the state and what is running
sh /var/local/alvidaa/daemon-switch.sh off      # keep both down (the shipped state)
sh /var/local/alvidaa/daemon-switch.sh on       # bring both back, no reboot needed
```

What they cost, measured on 2026-12-11: no CPU at all (0 ticks in 30 s each), ~6 MB of
RAM, and one extra listening socket - `0.0.0.0:2121`, the renderer, reachable from the
whole LAN. The risk to know: masman is the mass storage manager, so USB playback and the
media library can go quiet while it is off.

## The sleeping root lane

The root lane is **not open all the time**. The daemon closes a lane after
15 idle minutes - the listener is dropped, so the port is gone rather than
refusing - and the host opens it again with a token knock on UDP 2325. The
two lanes sleep on their own: the command lane going idle does not close a
shell lane that is still busy.

The supervisor loop follows the daemon's own state file,
`/var/local/vidaa-su.state`, which has **one line per lane**
(`shell awake <secs>` / `command asleep <secs>`):

* while a lane says **asleep**, the loop removes that lane's TCP ACCEPT rule
  - a rule for a closed port is a hole somebody else can use;
* while it says **awake**, the loop puts it back;
* the **UDP 2325 wake rule is always kept**, because the knock has to reach
  the daemon in order to find out that the lane is asleep.

The knock itself is a challenge and an answer: the daemon hands out a fresh
nonce and the host answers with the token's HMAC over it. Nothing in the
answer is a timestamp - the TV's clock starts at the epoch and the cloud
sets it minutes after the boot, so a knock that carried a stamp would be
refused for ever - and the nonce is good for one answer only, so a captured
knock cannot be replayed.

The daemon owns the rules for its own ports: it inserts them before it writes
"awake", so a client that knocks and connects at once is never locked out by
the loop's next pass. The measurements are in the model's guide.

## The deploy: what an update takes away, put back

A firmware update replaces the system partitions (`/config`, `/hidata`,
`/APPS`, `/openbox`). `/var/local` is **not** one of them: the vendor's
deploy script copies `/usr/local/varlocal/*` over it and removes nothing
else, so the boot hook, the root-only directory, the token and the hardening
loop all survive it. What the update does take is the launcher bundle in
`/APPS` - the native Home goes with it, and the hardening loop puts ours
back (v14).

`deploy.sh` puts the hardened build, the adblocker's updater and the
hardening loop on the TV. It is idempotent: every step looks at what is
already there and only changes what is missing or stale, because the boot
hook retries the channel every ten seconds for two hours after a boot - a
deploy that restarted a healthy daemon, or downloaded 6 MB every ten
seconds, would be a deploy that never stops working.

The host end of that channel is **not in this tree**: a reverse shell is a
payload, and this repo publishes none (see `docs/DISCLOSURE.md`). The
owner's copy opens the connection and hands the TV the deploy script, so
the script is written onto the TV through the channel itself — nothing has
to be downloaded for the deploy to start, and the TV's own `wget` cannot
be used and cannot be the reason the deploy fails.

The pins in `deploy.sh` are the sha256 of the files the host serves. Run
`scripts/update-pins.sh` after a build, and after any change to the
hardening loop or a service script - a stale pin makes the deploy refuse the
file it was written for.

### Three traps in this lane (measured 2026-12-17)

**The pin, the served copy and the copy on the TV are three things.** A
stale pin makes the deploy print `REFUSED: ... does not match the pin` and
keep the old file, so the change never lands. After `update-pins.sh` the new
file also has to be copied into `~/alvidaa-recovery` (the directory the host
serves) - the pin is computed from that directory, so the two agree only
when both steps were done.

**The reverse channel used to push a cached copy of the deploy.**
The host end read `deploy.sh` once, at startup, and wrote that copy onto the
TV on every dial-in: the TV kept running a deploy with pins from hours ago,
and every change to the deploy itself was silently undone. It reads the file
on every connection now.

**The hardening loop has to outlive the deploy that starts it.** The deploy
ends when the channel closes, and a background job that is not detached from
it dies with it - the TV was left with no loop at all: nothing re-asserted
the firewall, nothing restarted the daemon, nothing restored the Home after
an update. The deploy stops the old loop, waits for it, starts the new one
detached (`nohup setsid`, in its own subshell) and says which pid it got.

## Measuring

`tv-cpu.sh [seconds]` only reads `/proc`: it prints what each process
cost over the window as a percentage of one core, then the process and
thread counts, the number of threads in D state and the load average.

The load average on this TV is around 49 while the machine is idle —
because 48 of the threads sit in D state, waiting on the display and the
decoder. That is the load average, not CPU: the whole TV uses about 7 %
of the machine while idle.

The lane's own research notes are not published: the model guide refers to
them by number.