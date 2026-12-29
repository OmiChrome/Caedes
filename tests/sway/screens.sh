#!/usr/bin/env bash
# A screen that is unplugged while the panel is open, and an opening with no screen at all.
. "$(dirname "$0")/../kwin/lib.sh"
mkdir -p "$XDG_CONFIG_HOME/caedes"; printf '[general]\nclose_on_click = false\n' >"$XDG_CONFIG_HOME/caedes/config.toml"
start serve
export SWAYSOCK; SWAYSOCK=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -name 'sway-ipc.*' | head -1)
out() { swaymsg -t get_outputs -r | python3 -c 'import json, sys; print(*[o["name"] for o in json.load(sys.stdin)])'; }
"$bin" show; expect shown 1
swaymsg output "$(out)" unplug >/dev/null; expect shown 0
t0=$(date +%s%N); ! "$bin" show 2>/dev/null | grep -v '^error' | grep -q . || fail "said something odd"
t=$((($(date +%s%N) - t0) / 1000000)); [ $t -lt 2600 ] || fail "waited $t ms for a screen"
expect shown 0
swaymsg create_output >/dev/null; sleep 0.3
"$bin" toggle; expect shown 1; "$bin" toggle; expect shown 0
"$bin" quit; wait $pid
echo "ok $name"
