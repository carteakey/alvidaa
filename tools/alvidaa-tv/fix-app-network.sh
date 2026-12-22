#!/bin/sh
# alvidaa fix-app-network.sh - repair the app-facing network path on a
# 55M650ME (VIDAA U09.62) and leave everything else alone.
#
# THE BUG THIS REPAIRS
#   /etc/resolv.conf is a symlink to /var/local/etc/resolv.conf, and the
#   vendor's DHCP client creates that file mode 0640, owner nwksrv (2901),
#   group UGhisTvm (303).  The Chromium processes that need it run as
#   UhisUI (311, the platform UI), UhisBrowser (313, the TV Browser) and
#   UhisYoutube (321, the YouTube app) - and none of them is in group 303
#   or in nwksrv's group 2901.  Chromium therefore read an EMPTY DNS
#   config (no nameservers) and every lookup came back as
#   ERR_NAME_RESOLUTION_FAILED.  The apps then reported
#     {"type":"AppStatus","status":"network error","source":"youtube"}
#   and the platform showed "Network Error - the network is not
#   connected", while Settings still said the network was up and the
#   shell could still reach the internet (the shell tools have their own
#   resolver, and tvmain can read the file: it is in group 2901).
#   The file must be WORLD READABLE (0644).  That is the whole fix.
#   Measured 2026-12-18: with 0644 + a reboot YouTube works again.
#   See the model's guide: docs/models/55M650ME/V0000.09.62Q.Q1012/README.md
#
# WHAT IT DOES - and what it deliberately does NOT do
#   - it puts the resolver's MODE back to 0644.  That is the fix.
#   - by default it leaves the resolver's CONTENT alone: the content was
#     never the problem, and the DHCP client's own value is what works.
#     --pin=cloudflare / --pin=dhcp change it on purpose.
#   - it drops a dead "nameserver 127.0.0.1" (the filter is gone, the
#     entry stayed) from the resolver and from the DHCP client's saved
#     state - that entry times every lookup out.
#   - it clears the append-only attribute on the resolver (it made the
#     DHCP client append instead of replace, so the file grew duplicate
#     "search lan / nameserver ..." pairs).
#   - it keeps the DoH REJECT rules in step with the DNS filter.  They
#     are OFF by default: with the resolver readable the chromium apps do
#     their own lookups, and a cut DoH path is what the apps report as
#     "the network is not connected".  --doh-block turns them on.
#   - it installs a boot-time repair, because the DHCP client rewrites
#     the resolver at every boot and can put the old mode back.
#   - it leaves the DNS filter and its blocklist alone: the filter blocks
#     the Hisense/VIDAA ad and telemetry hosts (the "Hisense-VIDAA-DNS-
#     Clean-TV-Blocklist" list, which the adblocker repo carries as its
#     default list).
#
# USAGE (on the TV, as root)
#   sh fix-app-network.sh                  # repair, then verify
#   sh fix-app-network.sh --dry-run        # only show what would change
#   sh fix-app-network.sh --pin=keep|cloudflare|dhcp
#   sh fix-app-network.sh --adblocker=auto|on|off
#   sh fix-app-network.sh --doh-block      # the DoH escape block
#   sh fix-app-network.sh --boot           # the boot-time variant (quiet)
#
# It never writes to /dev/mmcblk*, /OAD, /config, /vendor, /hidata, /opt,
# /usr/local or /application, never touches the launcher's Home, never
# reboots and never stops the vidaa-su lane.  Everything it writes is
# under /var/local and is backed up first.

BASE=/var/local
RESOLV=$BASE/etc/resolv.conf
DHCP_STATE=$BASE/etc/resolv.conf.wlan0
FILTER_DIR=$BASE/vidaa-adblocker
HOOK=$BASE/otaTest.sh
REPAIR=$BASE/fix-app-network.sh
IPT=/usr/local/bin/iptables
LOG=$BASE/alvidaa-root.log
BACKUP=$BASE/backup

# chattr lives in the project's own bin directory on this box, and the
# su lane's PATH does not have it
export PATH=$BASE/bin:$PATH
CHATTR=
for c in $BASE/bin/chattr /usr/local/bin/chattr /usr/bin/chattr /bin/chattr; do
  if [ -x "$c" ]; then CHATTR=$c; break; fi
done

DRY=0
BOOT=0
ADB=auto
DOH=0
PIN=keep

for arg in "$@"; do
  case "$arg" in
    --dry-run) DRY=1 ;;
    --boot) BOOT=1 ;;
    --doh-block) DOH=1 ;;
    --pin=*) PIN=${arg#--pin=} ;;
    --adblocker=*) ADB=${arg#--adblocker=} ;;
    --adblocker) ADB=on ;;
    --help|-h)
      echo "usage: sh fix-app-network.sh [--dry-run] [--boot]"
      echo "       [--pin=keep|cloudflare|dhcp] [--adblocker=auto|on|off]"
      echo "       [--doh-block]"
      exit 0 ;;
  esac
done

say() { [ "$BOOT" = 1 ] || echo "$*"; }

# --- what is the truth on this box right now ---------------------------
filter_present=0
if [ -d "$FILTER_DIR" ] && [ -x "$FILTER_DIR/vidaa-adblocker" ]; then
  filter_present=1
fi
case "$ADB" in
  on)
    if [ "$filter_present" = 1 ]; then
      :
    else
      say "REFUSED: --adblocker=on, but $FILTER_DIR/vidaa-adblocker is not there."
      say "  A resolver that points at 127.0.0.1 with no filter behind it is dead DNS."
      exit 2
    fi
    ;;
  off) filter_present=0 ;;
esac

# --- the content -------------------------------------------------------
# keep (the default): what the DHCP client left, minus a dead filter
# entry.  The content was never the bug.
# cloudflare: the filter first when it is installed, Cloudflare always.
# dhcp: the router's own resolver, the vendor's stock shape.
RESOLV_LINES=
if [ "$PIN" = cloudflare ]; then
  RESOLV_LINES="nameserver 1.1.1.1
nameserver 1.0.0.1
options timeout:2 attempts:2"
  if [ "$filter_present" = 1 ]; then
    RESOLV_LINES="nameserver 127.0.0.1
$RESOLV_LINES"
  fi
elif [ "$PIN" = dhcp ]; then
  RESOLV_LINES="search lan"
  if [ -f "$DHCP_STATE" ]; then
    RESOLV_LINES="$RESOLV_LINES
$(grep '^nameserver ' "$DHCP_STATE" 2>/dev/null | head -2)"
  fi
  if [ "$filter_present" = 1 ]; then
    RESOLV_LINES="nameserver 127.0.0.1
$RESOLV_LINES"
  fi
else
  if [ -f "$RESOLV" ]; then
    if [ "$filter_present" = 1 ]; then
      # the filter is in use: its 127.0.0.1 entry is the point of it
      RESOLV_LINES=$(cat "$RESOLV" 2>/dev/null)
    else
      # no filter: a 127.0.0.1 entry is dead and times every lookup out
      RESOLV_LINES=$(grep -v '^nameserver 127\.0\.0\.1$' "$RESOLV" 2>/dev/null)
    fi
  fi
  if [ -z "$RESOLV_LINES" ]; then
    RESOLV_LINES="nameserver 1.1.1.1
nameserver 1.0.0.1"
  fi
fi

# --- backups ------------------------------------------------------------
if [ "$BOOT" != 1 ] && [ "$DRY" != 1 ]; then
  mkdir -p "$BACKUP" 2>/dev/null
  STAMP=$(date +%Y%m%d-%H%M%S 2>/dev/null)
  B=$BACKUP/fix-app-network-$STAMP
  mkdir -p "$B" 2>/dev/null
  [ -f "$RESOLV" ] && cp "$RESOLV" "$B/resolv.conf" 2>/dev/null
  [ -f "$DHCP_STATE" ] && cp "$DHCP_STATE" "$B/resolv.conf.wlan0" 2>/dev/null
  say "backup: $B"
fi

# --- 0. install the boot-time repair -----------------------------------
# The boot hook calls $BASE/fix-app-network.sh --boot.  When this script
# is run from another path (a pushed copy with another name), the hook
# would find nothing and the mode would not survive the next boot.
if [ "$BOOT" != 1 ] && [ "$DRY" != 1 ] && [ -f "$0" ] && [ "$0" != "$REPAIR" ]; then
  if cp "$0" "$REPAIR.tmp" 2>/dev/null; then
    chmod 755 "$REPAIR.tmp" 2>/dev/null
    mv -f "$REPAIR.tmp" "$REPAIR" 2>/dev/null &&
      say "the repair script is in place: $REPAIR"
  fi
fi

# --- 1. the resolver: content, no append-only, world readable ----------
FAIL=0
if [ -f "$RESOLV" ]; then
  CUR=$(cat "$RESOLV" 2>/dev/null)
  if [ "$CUR" != "$RESOLV_LINES" ]; then
    if [ "$DRY" = 1 ]; then
      say "would rewrite $RESOLV"
    else
      # the append-only attribute makes the write fail (or append)
      [ -n "$CHATTR" ] && "$CHATTR" -a "$RESOLV" 2>/dev/null
      if printf '%s\n' "$RESOLV_LINES" > "$RESOLV" 2>/dev/null; then
        echo "resolver written (pin=$PIN filter=$filter_present): $RESOLV" >> $LOG
      else
        say "the resolver could not be written - check that it is not immutable"
        FAIL=1
      fi
    fi
  else
    say "resolver: content already right"
  fi
  # THE FIX: Chromium has to be able to READ this file
  if [ "$DRY" = 1 ]; then
    say "would chmod 644 $RESOLV"
  else
    if chmod 644 "$RESOLV" 2>/dev/null; then
      echo "resolver mode set to 0644 (app DNS): $RESOLV" >> $LOG
    else
      say "the resolver's mode could not be changed - the apps will keep failing"
      FAIL=1
    fi
    # the append-only attribute is left off on purpose: with it the DHCP
    # client appends instead of replacing, and the file grows duplicate
    # "search lan / nameserver ..." pairs
  fi
else
  say "resolver: $RESOLV is missing - the DHCP client will create it"
  FAIL=1
fi

# --- 2. the DHCP client's saved state ----------------------------------
# The client rewrites the resolver at every boot from this file.  A dead
# "nameserver 127.0.0.1" in here comes back at every boot and every
# lookup times out on it.
#
# The file is rewritten IN PLACE: a temp file plus a rename would leave
# a root-owned file behind (the owner is nwksrv), and the client writes
# this file itself - it would lose the right to.
if [ -f "$DHCP_STATE" ]; then
  if grep -q "nameserver 127.0.0.1" "$DHCP_STATE" 2>/dev/null; then
    if [ "$DRY" = 1 ]; then
      say "would drop the dead filter entry from $DHCP_STATE"
    else
      [ -n "$CHATTR" ] && "$CHATTR" -a "$DHCP_STATE" 2>/dev/null
      if grep -v "nameserver 127.0.0.1" "$DHCP_STATE" > "$DHCP_STATE.new" 2>/dev/null; then
        if cat "$DHCP_STATE.new" > "$DHCP_STATE" 2>/dev/null; then
          rm -f "$DHCP_STATE.new" 2>/dev/null
          echo "the dead filter entry was removed from the DHCP state" >> $LOG
        else
          rm -f "$DHCP_STATE.new" 2>/dev/null
          say "the DHCP state could not be rewritten"
          FAIL=1
        fi
      else
        say "the DHCP state could not be read"
        FAIL=1
      fi
    fi
  else
    say "DHCP state: no dead filter entry"
  fi
fi

# --- 3. the DoH REJECT rules -------------------------------------------
# The block stops the TV from resolving vidaahub.com through Google's DoH
# behind the DNS filter's back.  It is OFF by default: with the resolver
# readable the chromium apps do their own lookups, and a cut DoH path
# shows up in the apps as "the network is not connected" - the exact
# symptom this script exists to remove.  Turn it on with --doh-block
# while the filter is installed and the owner wants the evasion shut.
for ip in 8.8.8.8 8.8.4.4; do
  for port in 443 853; do
    if [ "$DOH" = 1 ] && [ "$filter_present" = 1 ]; then
      if ! $IPT -C OUTPUT -p tcp -d $ip --dport $port -j REJECT 2>/dev/null; then
        if [ "$DRY" = 1 ]; then
          say "would add: $IPT -I OUTPUT 1 -p tcp -d $ip --dport $port -j REJECT"
        else
          $IPT -I OUTPUT 1 -p tcp -d $ip --dport $port -j REJECT 2>/dev/null
        fi
      fi
    else
      while $IPT -C OUTPUT -p tcp -d $ip --dport $port -j REJECT 2>/dev/null; do
        if [ "$DRY" = 1 ]; then
          say "would remove: $IPT -D OUTPUT -p tcp -d $ip --dport $port -j REJECT"
          break
        fi
        $IPT -D OUTPUT -p tcp -d $ip --dport $port -j REJECT 2>/dev/null
      done
    fi
  done
done
if [ "$DOH" = 1 ] && [ "$filter_present" = 1 ]; then
  say "DoH: the escape block is on (--doh-block)"
else
  say "DoH: the escape block is off (it needs --doh-block and the filter)"
fi

# --- 4. a stale hardening loop would undo all of this ------------------
# The loop re-pins the resolver every 30 s.  A loop that still writes
# "nameserver 127.0.0.1" without the filter puts the dead entry back.
for p in /proc/[0-9]*; do
  cl=$(cat $p/cmdline 2>/dev/null | sed 's|\0| |g')
  case "$cl" in
    *alvidaa-hardening.sh*)
      say "hardening loop running: pid $(echo $p | sed 's|/proc/||') $cl"
      if [ "$filter_present" != 1 ]; then
        say "  WARNING: the filter is gone - a loop that pins 127.0.0.1 puts the dead entry back"
      fi
      ;;
  esac
done

# --- 5. the boot-time repair ------------------------------------------
# The DHCP client rewrites the resolver at every boot.  The repair runs
# from the vendor's own hook (/var/local/otaTest.sh, which /etc/rc.d/
# rc.local starts as root) so the mode is put back after the client has
# written its file.  Deleting /var/local/otaTest.sh removes this again -
# that is the teardown path.
if [ "$BOOT" != 1 ]; then
  if [ -f "$HOOK" ]; then
    if grep -q "fix-app-network" "$HOOK" 2>/dev/null; then
      say "boot repair: already in the hook"
    else
      if [ "$DRY" = 1 ]; then
        say "would add the boot repair to $HOOK"
      else
        printf '\n# alvidaa: the resolver has to stay readable (app DNS)\n[ -x $BASE/fix-app-network.sh ] && $BASE/fix-app-network.sh --boot >> $BASE/alvidaa-root.log 2>&1\n' >> "$HOOK" 2>/dev/null &&
          say "boot repair: added to $HOOK" || say "boot repair: could not write $HOOK"
      fi
    fi
  else
    say "boot repair: no $HOOK - nothing to hook into"
  fi
fi

# --- 6. the report ------------------------------------------------------
say ""
say "== the resolver =="
ls -la "$RESOLV" 2>&1
cat "$RESOLV" 2>&1
say ""
say "== the DHCP client's saved state =="
cat "$DHCP_STATE" 2>&1
say ""
say "== iptables OUTPUT =="
$IPT -S OUTPUT 2>&1
say ""
say "== the DNS filter =="
if [ "$filter_present" = 1 ]; then
  say "installed: $FILTER_DIR"
else
  say "not installed (the resolver has no 127.0.0.1 entry)"
fi
say ""
say "Chromium reads the resolver at startup and caches it: reboot the TV"
say "once after this script so the apps pick the nameservers up."

if [ "$FAIL" != 0 ]; then
  exit 1
fi
exit 0
