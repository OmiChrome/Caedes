#!/usr/bin/env bash
# A screen that is unplugged while the panel is open, an opening with no screen at all, and losing the focus.
. "$(dirname "$0")/../kwin/lib.sh"
mkdir -p "$XDG_CONFIG_HOME/caedes"; printf '[general]\nclose_on_click = false\n' >"$XDG_CONFIG_HOME/caedes/config.toml"
start serve
out() { swaymsg -t get_outputs -r | python3 -c 'import json, sys; print(*[o["name"] for o in json.load(sys.stdin)])'; }
"$bin" show; expect shown 1
swaymsg output "$(out)" unplug >/dev/null; expect shown 0
t0=$(date +%s%N); ! "$bin" show 2>/dev/null | grep -v '^error' | grep -q . || fail "said something odd"
t=$((($(date +%s%N) - t0) / 1000000)); [ $t -lt 2600 ] || fail "waited $t ms for a screen"
expect shown 0
swaymsg create_output >/dev/null; sleep 0.3
"$bin" toggle; expect shown 1; "$bin" toggle; expect shown 0
"$bin" quit; wait $pid

# Another window that takes the focus closes the panel, as it does in KWin. A keyboard must exist for that.
printf '[general]\nclose_on_click = true\n' >"$XDG_CONFIG_HOME/caedes/config.toml"
wtype -s 8000 x & w=$!; start serve; sleep 0.3
"$bin" show; expect shown 1; sleep 0.6; expect shown 1; out/test/window other >/dev/null & o=$!; expect shown 0
kill $o
# The same when the keyboard appears only while the panel is open.
kill $w; sleep 0.2; "$bin" show; expect shown 1; sleep 0.4; wtype -s 8000 x & w=$!; sleep 0.5; expect shown 1
out/test/window other >/dev/null & o=$!; expect shown 0
"$bin" quit; wait $pid; kill $w $o

# A panel that is to stay open leaves the keyboard to the other window.
printf '[general]\nclose_on_click = false\n' >"$XDG_CONFIG_HOME/caedes/config.toml"
wtype -s 8000 x & w=$!; start serve; sleep 0.3; "$bin" show; expect shown 1; sleep 0.4
out/test/window other >/dev/null & o=$!; sleep 0.6; wtype zq; sleep 0.3; expect shown 1; expect query ""
"$bin" quit; wait $pid; kill $w $o 2>/dev/null || true
echo "ok $name"
