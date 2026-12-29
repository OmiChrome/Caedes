#!/usr/bin/env bash
# Times from a request or a key press to the picture on the screen, with 200 applications and icons.
# Run it as `tools/kwin.sh --shell tools/sway-session.sh tools/latency.sh`: KWin without a GPU never paints.
# The key time starts when Caedes reads the key. Fails above the limits.
set -euo pipefail
bin=${CAEDES:-out/caedes}
export HOME; HOME=$(mktemp -d); unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME
export XDG_DATA_DIRS=$HOME/share; tools/test/sample-apps.sh "$XDG_DATA_DIRS" 200
log=$HOME/stat.log; : >"$log"
frames() { grep -c presented_us "$log" || true; }
next() { local i; for i in $(seq 200); do [ "$(frames)" -gt "$1" ] && return; sleep 0.01; done; echo "FAIL: no frame"; exit 1; }
report() { # name first-line fail-above-ms
  grep presented_us "$log" | tail -n +"$2" | sort -k3 -n | awk -v w="$1" -v most="$3" '{a[NR]=$3/1000}
    END{i=int(NR*.95); if (i<NR*.95) i++; printf "%s: p50 %.1f, p95 %.1f, worst %.1f ms, %d samples\n", w, a[int((NR+1)/2)], a[i], a[NR], NR; exit NR < 50 || a[i] > most}' ||
    { echo "FAIL: $1 over $3 ms, or too few samples"; exit 1; }
}
CAEDES_STATS=1 "$bin" serve 2>"$log" & pid=$!; trap 'kill $pid 2>/dev/null || true' EXIT
until "$bin" state >/dev/null 2>&1; do sleep 0.02; done
# Warm: opened once, and the icons are drawn.
"$bin" toggle; for _ in $(seq 100); do [ -f "$HOME/.cache/caedes/icons" ] && break; sleep 0.05; done; sleep 0.3; "$bin" toggle; sleep 0.2
first=$(($(frames) + 1))
for _ in $(seq 60); do n=$(frames); "$bin" toggle; next "$n"; sleep "0.0$((RANDOM % 9 + 1))"; "$bin" toggle; sleep 0.05; done
report "toggle to screen" "$first" 50
n=$(frames); "$bin" show; next "$n"; sleep 0.2; first=$(($(frames) + 1))
args=(); for k in s a m p l e t x t c o n m u s i c w e b f i; do args+=("$k" -s $((RANDOM % 40 + 40)) -k BackSpace -s $((RANDOM % 40 + 40)) "$k" -s 50); done
wtype -s 200 "${args[@]}"; sleep 0.1
report "key to screen" "$first" 33
"$bin" quit; wait $pid
