# 05 — Boot persistence verified (cold boot, 2026-12-22)

The native hook door measured in [02-recon-ladder.md](02-recon-ladder.md)
(`/etc/rc.d/rc.local` → `/var/local/otaTest.sh`, root) re-arms root SSH
at every boot. **No serviceList edit, no phoenix dependency, no PC, no
browser, no manual re-arm.**

## Cold-boot evidence

Pre-reboot (over root SSH):

```
boot_id=30a69a47-8557-484d-9108-85847047e9de  uptime=204140.72
```

Reboot issued, owner pressed Power (see trap below), then — with no
manual step of any kind:

```
POST-REBOOT boot_id=8977ffd7-bb9e-419d-b3cf-4fbe27225c62  uptime=28.99
Uid: 0   CapEff: 0000003fffffffff
```

Hook log (`/var/local/alvidaa-hook.log`):

```
=== hook start Tue Dec 22 21:55:34 GMT-3 2026 uptime=6.09 6.12 ===
attempt 0: dropbear (re)started pid=1032
attempt 0: firewall ACCEPT inserted
ARMED at attempt 0
=== hook end ===
```

- The hook fired **6.09 s into boot**; `FIREWALL_IN_EULAON` already
  existed at that point on this build (the late-chain retry loop was not
  needed this boot, but stays as insurance).
- dropbear pid 1032, `:1F48` LISTEN, firewall ACCEPT is rule 1, **one**
  instance (dedupe held).
- Root SSH answered at uptime ~29 s. Port probe from the host saw 8008
  open ~30 s after power-on.

## Scope of the claim

- Verified: reboot → owner Power-on → root SSH back, unattended, no
  browser/re-arm. Same shape as the 43A6K persistence claim.
- **Not claimed:** unattended reboot-and-return (the reboot powers the
  set off on this firmware — see trap), and separate mains-removal
  persistence (the hook lives on rw `/var/local` and runs on every normal
  boot, but a pull-the-plug test was not run).

## Reboot traps on this build (all measured)

| Attempt | Result |
| --- | --- |
| `/sbin/reboot` | **absent** (ENOENT) — the 55U8KQ note does not transfer |
| `/usr/local/bin/reboot` | fails: `libdirect-1.4.so.0: cannot open shared object file` (DirectFB dep; would need the vendor `LD_LIBRARY_PATH`) |
| `/bin/reboot` → `/basic/mtk_reboot` | **works, but powers the set off** — the SSH session hangs (no TCP close) until the client times out; owner presses Power to bring it back |

`busybox reboot` was not tried (the 55U8KQ record reports it a no-op on
its build; unverified here).

## Teardown (persistence)

```
rm /var/local/otaTest.sh /var/local/alvidaa-hook.log
```

After that, a reboot ends root access until the installer is
re-triggered (`tools/u7q/web/trigger-u909.html`, superwatch 54→53 — the
IPK and shim stay in place). Full state teardown:
[04-root-ssh.md](04-root-ssh.md).

## Fallback not needed

The `re_sshd` serviceList lane (structure measured present in recon)
was **not** installed — the native hook verified first try. It remains
the documented fallback if a future firmware update closes the
`rc.d/rc.local` door.