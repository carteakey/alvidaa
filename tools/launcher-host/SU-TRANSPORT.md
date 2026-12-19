# The root channel: SSH-free host tools for a TV with no SSH server

The host-side tools in this directory (native-install.cjs, deploy-check.cjs,
verify-install.cjs, recovery-record.cjs, drift-check.cjs) all speak SSH. The
reference model had dropbear, so that worked. The **55M650ME has neither
OpenSSH nor dropbear** — no port 22, no `/usr/bin/dropbear` — so the only
root lane on that TV is `vidaa-su` (its own project now), the static
armv7 daemon the boot hook starts.

`root-channel.cjs` is that lane. It keeps the SSH call shape, so the
installer cannot tell the difference:

| Call | SSH shape | What it does |
| --- | --- | --- |
| `su(opts, command, input)` | the installer's `ssh` | run a command, return its output as a string, throw on a non-zero status |
| `writeFile(opts, path, data)` | the installer's upload | write a file onto the TV |
| `remote(opts)` | the deploy-check transport | `{ exec, readFile, connect }` |

`@sh
node native-install.cjs install tvos --model 55m650me --host 192.168.0.11 --transport su --force --no-watcher
node deploy-check.cjs --model 55m650me --host 192.168.0.11 --transport su
node native-install.cjs rollback --model 55m650me --host 192.168.0.11 --transport su --no-watcher
`@

## Two lanes, one API

Inside the transport there are two ways to reach the TV:

1. **the command lane (TCP 2324)** — the daemon's line protocol. Clean
   output, raw-byte transfers, no shell. Preferred.
2. **the shell lane (TCP 2323)** — an interactive root shell. Every command
   is echoed, and the echo redraws quadratically, so a long line costs
   seconds. Used when the command lane is not there.

The caller never has to know which one served the call: the transport tries
the command lane first and falls back.

## Why the API is synchronous

The installer is synchronous: it reads a command's output and compares the
next line against it. Node has **no synchronous socket API**, so each call
runs this same file as a one-shot worker (`node root-channel.cjs --worker ...`)
and reads its JSON answer. The worker picks the lane; the caller does not.

Two consequences worth knowing:

* **argv is capped at 128 KB per entry.** A 1.3 MB candidate bundle cannot
  travel through `spawnSync` arguments (E2BIG). The transport stages every
  bulky payload in a temp file and passes the path.
* **One process per call.** That is the price of a synchronous socket API;
  it is also what makes the call shape identical to SSH's.

## The shell lane's framing

The interactive shell prints the command it read, so the output has to be
framed:

`@sh
{ COMMAND ; } > /tmp/file 2>&1 ; echo $? > /tmp/status ; \
  printf '%s%s\n' '===BEGIN' 'token===' ; cat /tmp/file ; \
  printf '%s%s\n' '===STATUS' 'token===' ; cat /tmp/status ; \
  printf '%s%s\n' '===END' 'token===' ; rm -f /tmp/file /tmp/status
`@

The markers are printed **in two halves** on purpose: the shell's echo
contains the whole line, so a marker spelled out in one piece would be
indistinguishable from the real one.

The marker is printed with a trailing newline, and that newline belongs to
the marker — not to the command's output. Left in, it corrupts a pulled
file's checksum by one byte.

## Traps

* **A file upload on the shell lane is base64 in chunks**, one chunk per
  command (24 KB): the shell's line limit refuses a 400 KB line, and the
  quadratic echo makes it unusable anyway.
* **A command with input** (`cat > file` with data on stdin) travels as
  base64 on the shell lane and as `EXECIN` on the command lane.
* **`--no-watcher` is required on a TV with no bridge.** The installer's
  watcher step refuses to touch a missing `/var/local/alvidaa/config.json`,
  and it runs *after* the bundle has swapped — so without the flag the
  install ends in a failure with the new bundle already in place.
* **The switch script is not synced by the install.** `bootstrap` writes it;
  every later install uses the copy that is already on the TV. After editing
  `switch-home-<model>.sh` in the repo, push it by hand.
