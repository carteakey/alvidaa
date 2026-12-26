#!/bin/sh
# Start the vidaa-adblocker filter on the TV, and the updater that keeps
# its policy fresh.
#
# This is the rc.local entry, as a file of its own:
#
#   if [ -x /var/local/vidaa-adblocker-service.sh ]; then
#       /var/local/vidaa-adblocker-service.sh &
#   fi
#
# It is idempotent: the filter is started only when no live one holds the
# pidfile, so the boot entry and a supervisor can both call it without
# ever running two resolvers on port 53.
#
# The resolver's pidfile is written only after it has bound, so a filter
# that failed to start leaves no pid behind - and the check below would
# not be fooled by one.
#
# v2 (2026-12-15): the updater.
#   - vidaa-adblocker-update fetches the upstream list on the TV itself:
#     on the first boot (no list yet) and then whenever the list on disk
#     is more than 24 h old.  The TV has no HTTPS client of its own, so
#     the updater is a separate static binary with TLS in it.
#   - it runs as its own process, guarded by its own pidfile, so the
#     loop that calls this script every 30 s does not start a second one.
#   - a missing updater is not an error: the filter works with the list
#     that is on the disk.
umask 022
BASE=/var/local
# The system directory holds the files that do NOT change: the binaries,
# the curated policy, the allowlist and the shipped default list.  The
# freeze makes it read-only.
DIR=$BASE/vidaa-adblocker
# The data partition holds everything that DOES change: the merged policy
# the updater writes, the logs and the pidfiles.  An update may wipe it,
# so it is created here - and the default list covers the gap.
DATA=/data/vidaa-adblocker
BIN=$DIR/vidaa-adblocker
PIDFILE=$DATA/vidaa-adblocker.pid
LOG=$DATA/vidaa-adblocker.log
UPDATER=$DIR/vidaa-adblocker-update
UPIDFILE=$DATA/vidaa-adblocker-update.pid
ULOG=$DATA/update.log
DEFAULT=$DIR/default-blocklist.txt
BLOCKLIST=$DATA/blocklist.txt
export PATH=$BASE/bin:$PATH

# the data partition can be wiped by an update
mkdir -p $DATA 2>/dev/null

# no filter, no binary, nothing to do
[ -x $BIN ] || exit 0

# --- the resolver: the filter has to be first in line ---
# The TV's DHCP client rewrites /var/local/etc/resolv.conf at every boot,
# so the pin has to be re-applied on every boot: without it the filter
# answers to nobody after a reboot, and the policy stops applying.
#
# The vendor resolvers stay as fallbacks, so a filter that does not come
# up leaves the TV with DNS.
#
# The file is written atomically (temp file + mv): a power cut must not
# leave a half-written resolver file behind - the TV would have no
# resolver at all.
RESOLV=$BASE/etc/resolv.conf
if [ -f $RESOLV ]; then
  if ! head -n 1 $RESOLV 2>/dev/null | grep -q '^nameserver 127\.0\.0\.1'; then
    TMP=$RESOLV.tmp.$$
    {
      echo "nameserver 127.0.0.1"
      grep -v '^nameserver 127\.0\.0\.1' $RESOLV 2>/dev/null
    } > $TMP
    mv $TMP $RESOLV
  fi
fi

# --- the updater: the policy stays fresh without a push ---
# It comes first, because the filter's own liveness check below exits
# when the filter is already running - and the updater has to be there
# in that case too.
#
# The pidfile is written by this script, so the guard is the same shape
# as the filter's: a pid that is alive and whose cmdline starts with
# the updater's path.  The updater has no pidfile of its own.
if [ -x $UPDATER ]; then
  UPID=$(cat $UPIDFILE 2>/dev/null)
  UALIVE=0
  if [ -n "$UPID" ] && [ -d "/proc/$UPID" ]; then
    UCL=$(cat "/proc/$UPID/cmdline" 2>/dev/null)
    case "$UCL" in
      "$UPDATER"*) UALIVE=1 ;;
    esac
  fi
  if [ $UALIVE -eq 0 ]; then
    # The TV has no root store, so the updater needs to be told where the
    # roots are - without the bundle every certificate is "signed by an
    # unknown authority" and the refresh fails.
    CAFLAG=
    [ -f $DIR/ca-bundle.crt ] && CAFLAG="--ca-file $DIR/ca-bundle.crt"
    # The updater writes its own log file; stderr goes to the filter's
    # log as well, so a start-up failure is visible there.
    # The list on the disk is in force from the first second of the
    # boot.  The updater tries to refresh it when it starts and again
    # every --retry-interval seconds until a fetch works, so a boot
    # before the network is up does not freeze the list.
    setsid "$UPDATER" --out $BLOCKLIST --ours $DIR/policy.txt \
      --allow $DIR/allowlist.txt --default $DEFAULT \
      --retry-interval 300 --timeout 30 \
      $CAFLAG --log $ULOG >> $LOG 2>&1 < /dev/null &
    echo $! > $UPIDFILE
  fi
fi

# Is a live filter already running?  Same rule as the daemon's: the
# pidfile names a pid, the cmdline says whether that pid is the filter.
# The pidfile is read once - a test and a read would be two moments, and
# the file can vanish between them.
# The cmdline has to START with the binary's path: a loose "does it
# mention vidaa-adblocker" match also matches this very script
# (/bin/sh /var/local/vidaa-adblocker-service.sh), so a pid that the
# kernel handed to one of these shells after a reboot would look like a
# live filter - and the resolver would never come up.
DPID=$(cat $PIDFILE 2>/dev/null)
if [ -n "$DPID" ] && [ -d "/proc/$DPID" ]; then
  CL=$(cat "/proc/$DPID/cmdline" 2>/dev/null)
  case "$CL" in
    "$BIN"*) exit 0 ;;
  esac
fi

# The pidfile is NOT deleted before the launch.  The filter writes it
# only after it has bound port 53, and it overwrites whatever was there,
# so a stale pidfile is harmless: the check above ignores a pid that is
# not a live filter.  Deleting it first would open a window in which two
# filters race for the port - and the loser would leave no pid behind,
# so the supervisor would start another one every cycle.
# --ipv4-only: the TV has no IPv6 route, so an AAAA record is a promise
# the network cannot keep - the video player waits for a connection that
# never comes.
# If the merged policy is gone - an update wiped the data partition -
# the shipped default list takes its place until the updater writes the
# real one.  The copy is atomic: a power cut must not leave a
# half-written policy behind.
if [ ! -s $BLOCKLIST ] && [ -s $DEFAULT ]; then
  if cp -f $DEFAULT $BLOCKLIST.tmp 2>/dev/null; then
    mv -f $BLOCKLIST.tmp $BLOCKLIST 2>/dev/null &&
      echo "the default list is in force until the updater refreshes it" >> $LOG
  fi
fi

"$BIN" --listen 127.0.0.1 --port 53 --blocklist $BLOCKLIST \
  --default-blocklist $DEFAULT --ipv4-only --pidfile $PIDFILE \
  --log $LOG >> $LOG 2>&1 &
