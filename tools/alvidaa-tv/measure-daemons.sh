#!/bin/sh
# Measure what masman and dlna_service cost, kill them, and watch whether
# the vendor brings them back.  One-shot, by hand, on the TV.
LOG=/var/local/alvidaa-root.log
say() { echo "$*" >> $LOG; echo "$*"; }

pid_of() {
  for p in /proc/[0-9]*; do
    c=""; read c 2>/dev/null < $p/comm
    [ "$c" = "$1" ] && { echo ${p#/proc/}; break; }
  done
}

rss_kb() {
  for l in $(cat /proc/$1/status 2>/dev/null); do :; done
  cat /proc/$1/status 2>/dev/null | sed -n "s/^VmRSS: *\([0-9]*\).*/\1/p"
}

# ticks of a pid: field 14 (utime) + field 15 (stime).  ash has no $12,
# so the fields are shifted into place.
ticks() {
  st=$(cat /proc/$1/stat 2>/dev/null) || return 1
  rest=${st#*) }; set -- $rest; shift 11
  echo $(( $1 + $2 ))
}

for name in masman dlna_service; do
  pid=$(pid_of $name)
  if [ -z "$pid" ]; then say "$name: not running"; continue; fi
  a=$(ticks $pid); r=$(rss_kb $pid)
  sleep 30
  b=$(ticks $pid)
  d=$(( b - a ))
  say "$name pid=$pid rss=${r}kB cpu=${d} ticks in 30s = $(( d / 30 ))% of a core"
done

say "=== killing both ==="
for name in masman dlna_service; do
  pid=$(pid_of $name)
  [ -n "$pid" ] && { kill $pid 2>/dev/null; say "killed $name pid=$pid"; }
done

say "=== watching for a respawn (4 minutes) ==="
i=0
while [ $i -lt 8 ]; do
  sleep 30
  m=$(pid_of masman); d=$(pid_of dlna_service)
  say "t+$(( (i+1)*30 ))s masman=${m:-down} dlna_service=${d:-down}"
  i=$(( i + 1 ))
done
say "=== done ==="