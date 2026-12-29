#!/usr/bin/env bash
# Power actions, only ever against tools/test/fake_services.py: nothing happens before the user confirms,
# then exactly one call goes out, and a refusal brings the panel back to say so.
. "$(dirname "$0")/lib.sh"
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS
calls=$HOME/calls
fake() { python3 tools/test/fake_services.py "$calls" "$@" & f=$!; for _ in $(seq 100); do grep -q ready "$calls" 2>/dev/null && return; sleep 0.05; done; fail "no fake services"; }
only() { local i; for i in $(seq 100); do [ "$(grep -v "ready\|Register" "$calls")" = "$1" ] && return; sleep 0.02; done; fail "expected '$1', got: $(cat "$calls")"; }
find_it() { "$bin" show; expect shown 1; key ctrl+u; for w in $1; do typed "$w"; key space; done; expect item "$2"; }
fake; start serve
for t in "shut down|power:shut-down|logoutAndShutdown ()" "restart|power:reboot|logoutAndReboot ()" "log out|power:log-out|logout ()"; do
  IFS='|' read -r words item call <<<"$t"
  : >"$calls"; find_it "$words" "$item"
  # Enter held down opens the question and must not answer it.
  out/test/fakekey down return sleep 1200 up return; [ -n "$(get ask)" ] || fail "$item did not ask"; shot "${item/:/-}"
  key escape; expect ask ""; sleep 0.2; only ""
  key return return; expect shown 0; only "$call"
done
: >"$calls"; find_it lock power:lock; key return; expect shown 0; only "Lock ()"
sockets() { find "/proc/$pid/fd" -lname 'socket:*' | wc -l; }
: >"$calls"; before=$(sockets); find_it sleep power:suspend; key return; expect shown 0; only "Suspend (True,)"
"$bin" hide; [ "$(sockets)" -le "$before" ] || fail "the system bus stays open"
kill $f; wait $f 2>/dev/null || true; rm "$calls"; fake Suspend "not today"
find_it suspend power:suspend; key return; only "Suspend (True,)"; expect said "Can't suspend: not today"; expect shown 1; shot power-refused
"$bin" quit; wait $pid; kill $f
echo "ok $name"
