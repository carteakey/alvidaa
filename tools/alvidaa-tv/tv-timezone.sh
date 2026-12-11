#!/bin/sh
# The TV's timezone, detected from its own public IP.
#
# Why this exists: this set ships the Myanmar-market timezone file
# (Asia/Yangon, BURT +06:30) - the TV was sold for that market - so the
# wall clock was an hour ahead of the workstation's.  NTP cannot fix that:
# NTP sets the clock, not the zone.  The zone is looked up from the public
# IP instead.  api.ipapi.is answers the keyless request with a flat JSON
# that carries exactly one field we need:
#
#     "timezone": "Asia/Kolkata",
#
# The TV has no curl and no wget, but it has openssl, so the request is a
# TLS GET by hand over s_client.  It has no json parser and does not need
# one: the field is pulled out with sed.
#
# The API is not ours to lean on.  The anonymous tier allows 30 lookups
# per address per UTC day, and a client that keeps sending past the 429
# is blocked at the firewall for a day.  So:
#   - the lookup happens only while the zone is UNKNOWN (once per boot, in
#     the worst case), never on a timer;
#   - the daily budget is counted here and stops at 25, under the cap;
#   - between two attempts there is a minute, so a TV that cannot reach the
#     API does not spend its whole budget in the first minutes of a boot.
#
# Usage:
#   tv-timezone.sh detect   look the zone up and apply it (uses the network)
#   tv-timezone.sh ensure   put the known zone in force (no network, unless
#                           the zone is still unknown - then it tries, but
#                           only within the budget)
#
# State:
#   /var/local/etc/localtime        the zone in force (what the libc reads)
#   /var/local/etc/.timezone        the zone that was detected (only a
#                                   successful lookup writes this)
#   /var/local/etc/.tz-budget       "YYYY-MM-DD <count> <epoch>" - the daily
#                                   lookup budget and the last attempt
#   /var/local/etc/localtime.factory-bak   the factory file, for teardown
#
# Teardown: the factory zone is one copy away:
#   cat /var/local/etc/localtime.factory-bak > /var/local/etc/localtime
#   rm /var/local/etc/.timezone /var/local/etc/.tz-budget
umask 022
BASE=/var/local
ETC=$BASE/etc
TZFILE=$ETC/localtime
STATE=$ETC/.timezone
BUDGET=$ETC/.tz-budget
FALLBACK=Asia/Kolkata
ZONEINFO=/usr/share/zoneinfo
API_HOST=api.ipapi.is
SSL=/usr/local/bin/openssl
LOG=$BASE/alvidaa-root.log
MAX_PER_DAY=25
MIN_GAP=60

# The zone in force: the detected one, else the fallback.
known_zone() {
  if [ -s $STATE ]; then
    head -n 1 $STATE
  else
    echo "$FALLBACK"
  fi
}

# Put a zone in force.  The zoneinfo file has to exist on the TV - the
# timezone database is part of the image - and writing over the existing
# file keeps its owner.
apply_zone() {
  zone=$1
  src=$ZONEINFO/$zone
  if [ ! -f $src ]; then
    echo "tv-timezone: no $src on this TV - keeping the zone in force" >> $LOG
    return 1
  fi
  cat $src > $TZFILE 2>>$LOG || return 1
  echo "tv-timezone: the zone in force is $zone" >> $LOG
  return 0
}

# The zone for the TV's own public IP.  The API answers with a flat JSON;
# the one field we want is pulled out with sed, and anything that does not
# look like an IANA zone name is refused rather than applied.
detect_zone() {
  body=$ETC/.tz-body
  rm -f $body
  # The keyless answer in its text format: one "key: value" per line, so the
  # zone is one sed away and no JSON parser is needed.
  # One format string, one argument: printf reuses the format for every
  # argument, so a second string would be sent as a second request.
  printf 'GET /?q=&format=text HTTP/1.1\r\nHost: %s\r\nUser-Agent: alvidaa-tz\r\nAccept: text/plain\r\nConnection: close\r\n\r\n' "$API_HOST" \
    | $SSL s_client -quiet -connect $API_HOST:443 -servername $API_HOST 2>/dev/null > $body
  # The character class keeps the zone name and drops the CR at the end of
  # the line - the answer comes back with CRLF line endings.
  zone=$(sed -n 's/^timezone:[[:space:]]*\([A-Za-z_+/-]*\).*/\1/p' $body | head -n 1)
  rm -f $body
  case "$zone" in
    */*) echo "$zone" ;;
    *) return 1 ;;
  esac
}

# Look the zone up, if the budget allows it.  The lookup is counted before
# it is made, so a failed attempt costs one as well.
maybe_detect() {
  now=$(date +%s)
  day=$(date -u +%Y-%m-%d)
  count=0
  last=0
  if [ -f $BUDGET ]; then
    bday=
    bcount=
    blast=
    read bday bcount blast < $BUDGET
    if [ "$bday" = "$day" ]; then
      count=${bcount:-0}
      last=${blast:-0}
    fi
  fi
  case "$count" in ''|*[!0-9]*) count=0 ;; esac
  case "$last" in ''|*[!0-9]*) last=0 ;; esac
  if [ "$count" -ge $MAX_PER_DAY ]; then
    echo "tv-timezone: today's lookup budget is spent - keeping $(known_zone)" >> $LOG
    return 0
  fi
  if [ $((now - last)) -lt $MIN_GAP ]; then
    return 0
  fi
  echo "$day $((count+1)) $now" > $BUDGET
  if zone=$(detect_zone); then
    apply_zone "$zone" || return 1
    echo "$zone" > $STATE
    return 0
  fi
  echo "tv-timezone: the lookup failed - keeping $(known_zone)" >> $LOG
  return 1
}

case "${1:-ensure}" in
  detect)
    maybe_detect
    ;;
  ensure)
    # No network: the supervisor runs this every 30 seconds, and the API is
    # not ours to lean on.  The zone in force is the detected one, or the
    # fallback while it is still unknown.
    zone=$(known_zone)
    if [ -f $TZFILE ] && [ -f $ZONEINFO/$zone ]; then
      A=$(md5sum $TZFILE 2>/dev/null); A=${A%% *}
      B=$(md5sum $ZONEINFO/$zone 2>/dev/null); B=${B%% *}
      if [ "$A" != "$B" ]; then
        apply_zone "$zone"
      fi
    else
      apply_zone "$FALLBACK"
    fi
    # Only while the zone is still unknown: a lookup, within the budget.
    if [ ! -s $STATE ]; then
      maybe_detect
    fi
    ;;
  *)
    echo "usage: $0 [detect|ensure]"
    exit 2
    ;;
esac
