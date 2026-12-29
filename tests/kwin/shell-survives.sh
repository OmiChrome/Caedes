#!/usr/bin/env bash
# A changed scale, a restarted KWin, a bus that is missing or ends, and a client that dribbles.
. "$(dirname "$0")/lib.sh"
ticks() { awk '{print $14 + $15}' "/proc/$pid/stat"; }
idle() { local t; t=$(ticks); sleep 1; t=$(($(ticks) - t)); [ $t -le 1 ] || fail "spins $1: $t ticks in 1 s"; }
start serve
out=$(kscreen-doctor -o 2>/dev/null | sed 's/\x1b\[[0-9;]*m//g' | awk '/^Output:/{print $3; exit}')
"$bin" toggle; expect shown 1; expect scale 144
kscreen-doctor "output.$out.scale.2" >/dev/null 2>&1; expect scale 240
typed text; expect query text; shot scale-2
kscreen-doctor "output.$out.scale.1" >/dev/null 2>&1; expect scale 120; shot scale-1

# KWin goes away while the panel is open, stays away for a second, and comes back.
kill -KILL "$(pgrep -x kwin_wayland)"; expect shown 0; idle "while KWin is away"
"$bin" toggle | grep -q "no Wayland display" || fail "no readable error without KWin"
restart_kwin; "$bin" toggle; expect shown 1; key ctrl+u; typed text; expect query text; expect item app:editor.desktop

# A client that dribbles bytes can hold up the loop for 0.2 s at most. It ends once it is cut off.
python3 - "$XDG_RUNTIME_DIR/caedes.sock" <<'P' & d=$!
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1])
try:
    for _ in range(60): s.send(b"x"); time.sleep(0.1)
except OSError: pass
P
sleep 0.05; t=$(date +%s%N); "$bin" state >/dev/null; t=$((($(date +%s%N) - t) / 1000000)); [ $t -lt 600 ] || fail "held up for $t ms"
kill $d 2>/dev/null || true; "$bin" quit; wait $pid

# Without a session bus everything else works. One that ends is found again when it is back.
export DBUS_SESSION_BUS_ADDRESS=unix:path=$HOME/bus
start serve; "$bin" show; expect shown 1; sleep 0.5; idle "without a bus"; "$bin" quit; wait $pid
bus() { dbus-daemon --session --nofork --address="$DBUS_SESSION_BUS_ADDRESS" 2>/dev/null & b=$!; for _ in $(seq 100); do [ -S "$HOME/bus" ] && return; sleep 0.02; done; }
on_bus() { for _ in $(seq 100); do busctl --user list 2>/dev/null | awk -v p="$pid" '$2 == p {found = 1} END {exit !found}' && return; sleep 0.1; done; fail "not on the bus"; }
bus; start serve; on_bus
kill $b; wait $b 2>/dev/null || true; rm -f "$HOME/bus"; sleep 0.5; idle "after the bus ended"
bus; on_bus
"$bin" quit; wait $pid; kill $b
echo "ok $name"
