#!/bin/sh
# Per-process CPU on the TV, over a window. Passive: it only reads /proc.
#
#   tv-cpu.sh [seconds]      (default 20)
#
# Prints:
#   - what each process cost in the window (percent of one core)
#   - the same, grouped by name (a service with several processes)
#   - the busiest individual threads
#   - the historical hogs: the CPU each process has used since boot
#   - the process count, the thread count, the D-state threads, the loadavg
#
# The load average on this TV is not a CPU measure: the vendor's driver
# threads sit in D state waiting on the hardware, and a D thread counts
# towards the load average while using no CPU at all.  That is why the
# loadavg was ~49 while the CPUs were nearly idle.

SEC=${1:-20}
A=/tmp/alvidaa-cpu-a
B=/tmp/alvidaa-cpu-b
C=/tmp/alvidaa-cpu-c
D=/tmp/alvidaa-cpu-d

# Every thread of every process: pid, tid, utime, stime, state.  The
# fields come out of the shell, not out of a fork per thread - a snapshot
# of 250 threads has to be quick or the window it measures is a lie.
snap() {
  for t in /proc/[0-9]*/task/[0-9]*; do
    stat=$(cat $t/stat 2>/dev/null) || continue
    rest=${stat#*) }
    set -- $rest
    # ash has no $12 (it reads it as ${1}2), so the fields are shifted
    # into place instead: after 11 shifts $1 is utime and $2 is stime.
    st=$1
    shift 11
    u=$1; s=$2
    case "$u$s" in ''|*[!0-9]*) continue ;; esac
    pid=${t#/proc/}; pid=${pid%%/*}
    echo "$pid ${t##*/} $u $s $st"
  done > $1
}

comms() {
  for p in /proc/[0-9]*; do
    c=""; read c 2>/dev/null < $p/comm
    echo "${p#/proc/} $c"
  done > $C
}

comms
snap $A
sleep $SEC
snap $B

# The delta per thread: delta, pid, tid, state.
awk 'NR==FNR{u[$1"/"$2]=$3;s[$1"/"$2]=$4;next}{k=$1"/"$2; d=($3+$4)-(u[k]+s[k]); if(d>=0) print d, $1, $2, $5}' $A $B > $D

echo "=== CPU over ${SEC}s, percent of one core ==="
awk -v sec=$SEC 'NR==FNR{c[$1]=$2;next}{p[$2]+=$1}END{for(k in p) if(p[k]>0) printf "%6.2f%%  %-22s pid %s\n", p[k]*100/(sec*100), c[k], k}' $C $D | sort -rn | head -25

echo "=== the same, grouped by name ==="
awk -v sec=$SEC 'NR==FNR{c[$1]=$2;next}{p[$2]+=$1}END{for(k in p) n[c[k]]+=p[k]; for(nm in n) printf "%6.2f%%  %s\n", n[nm]*100/(sec*100), nm}' $C $D | sort -rn | head -15

echo "=== the busiest threads ==="
awk -v sec=$SEC 'NR==FNR{c[$1]=$2;next}{if($1>0) printf "%6.2f%%  %-18s pid %s tid %s (%s)\n", $1*100/(sec*100), c[$2], $2, $3, $4}' $C $D | sort -rn | head -12

echo "=== totals ==="
awk -v sec=$SEC '{d+=$1}END{printf "all threads together: %.1f%% of one core\n", d*100/(sec*100)}' $D
awk 'NR==FNR{u[$1"/"$2]=$3;s[$1"/"$2]=$4;next}{k=$1"/"$2; d=($3+$4)-(u[k]+s[k]); if(d>0) n++}END{printf "%d threads busy\n", n}' $A $B

echo "=== the historical hogs: CPU used since boot ==="
UP=$(awk '{print $1}' /proc/uptime 2>/dev/null)
# The counters are ticks (100 a second, measured), and a process is the
# sum over its threads - so the seconds are the ticks over 100 and the
# share of a core is the ticks over the uptime.
awk -v up=$UP 'NR==FNR{c[$1]=$2;next}{t[$1]+=$3+$4}END{for(k in t) if(t[k]>50) printf "%8.1f s  %5.2f%% of a core  %-22s pid %s\n", t[k]/100, (up>0?t[k]/up:0), c[k], k}' $C $B | sort -rn | head -15

echo "=== the load average, and why ==="
echo "processes:   $(ls -d /proc/[0-9]* 2>/dev/null | wc -l)"
echo "threads:     $(ls -d /proc/[0-9]*/task/[0-9]* 2>/dev/null | wc -l)"
echo "D-state:     $(awk '{print $5}' $B | grep -c D) threads waiting on the hardware (no CPU)"
echo "loadavg:     $(cat /proc/loadavg)"
echo "uptime:      $UP s"

rm -f $A $B $C $D
