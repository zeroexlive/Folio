#!/bin/sh
set -eu
pid=${1:-$(pgrep -n -x folio)}
awk '/^[0-9a-f]+-[0-9a-f]+ / {n=$6; if(n=="")n="[anonymous]"} /^Rss:/ {r[n]+=$2} /^Pss:/ {p[n]+=$2} END {for(n in r)printf "%10.2f %10.2f %s\n",r[n]/1024,p[n]/1024,n}' "/proc/$pid/smaps" | sort -nr
