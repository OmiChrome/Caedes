#!/usr/bin/env bash
# Runs a command in headless Sway, which paints in software. KWin without a GPU accepts windows and
# input but never paints, so whole-screen pictures and time-to-screen come from here. What counts
# as working is still decided in KWin: tools/kwin-session.sh.
set -euo pipefail
export XDG_RUNTIME_DIR; XDG_RUNTIME_DIR=$(mktemp -d); chmod 700 "$XDG_RUNTIME_DIR"
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 XDG_SESSION_TYPE=wayland
conf=$(mktemp)
echo "output HEADLESS-1 resolution 1920x1080@60Hz scale ${CAEDES_SCALE:-1.2} bg #3a3335 solid_color" >"$conf"
exec dbus-run-session -- bash -c '
  sway -c "$0" >"$XDG_RUNTIME_DIR/sway.log" 2>&1 & k=$!
  trap "kill $k 2>/dev/null || true" EXIT
  for _ in $(seq 100); do
    s=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -type s -name "wayland-*" -printf "%f\n" | head -1); [ -n "$s" ] && break; sleep 0.05
  done
  [ -n "${s:-}" ] || { cat "$XDG_RUNTIME_DIR/sway.log" >&2; exit 90; }
  export WAYLAND_DISPLAY=$s; sleep 0.3; export SWAYSOCK; SWAYSOCK=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -name "sway-ipc.*" | head -1); "$@"' "$conf" "$@"
