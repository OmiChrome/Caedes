#!/usr/bin/env bash
# Total memory of an app: every process whose command name or path contains NAME.
# Counts swapped-out memory too, because plain PSS looks tiny on a machine that is short of RAM.
# MB are 1,000 kB of the kernel's.
# Usage: tools/mem.sh NAME [IDLE_SECONDS]
set -euo pipefail
name=${1:?name}; secs=${2:-10}
ticks() { awk '{print $14+$15}' "/proc/$1/stat" 2>/dev/null || echo 0; }
pids=()
for d in /proc/[0-9]*; do
  p=${d#/proc/}; [ "$p" = "$$" ] && continue; [ "$p" = "$PPID" ] && continue
  [ -r "$d/smaps_rollup" ] || continue
  exe=$(readlink "$d/exe" 2>/dev/null || true); cmd=$(tr '\0' ' ' <"$d/cmdline" 2>/dev/null || true)
  case "$cmd" in *mem.sh*|*kwin-session.sh*|*dbus-run-session*|*kwin_wayland*) continue ;; esac
  case "${exe##*/}" in bash|sh|fish|zsh|awk|grep) continue ;; esac
  case "$exe $cmd" in *"$name"*) pids+=("$p") ;; esac
done
[ ${#pids[@]} -gt 0 ] || { echo "no process matching $name" >&2; exit 1; }
declare -A before; for p in "${pids[@]}"; do before[$p]=$(ticks "$p"); done
sleep "$secs"
sum=0; cpu=0
for p in "${pids[@]}"; do
  [ -r "/proc/$p/smaps_rollup" ] || continue
  read -r pss swap < <(awk '/^Pss:/{a=$2}/^SwapPss:/{s=$2}END{print a+0,s+0}' "/proc/$p/smaps_rollup")
  t=$(( $(ticks "$p") - before[$p] )); sum=$((sum + pss + swap)); cpu=$((cpu + t))
  awk -v a="$pss" -v s="$swap" -v t="$t" -v c="$(cat "/proc/$p/comm")" -v p="$p" 'BEGIN{printf "%-18s pid %-7s in RAM %6.1f MB  swapped %6.1f MB  CPU ticks %d\n",c,p,a/1000,s/1000,t}'
done
awk -v s="$sum" -v c="$cpu" -v n="$secs" 'BEGIN{printf "total memory %.1f MB, %d CPU ticks in %ss\n",s/1000,c,n}'
