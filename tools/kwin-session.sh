#!/usr/bin/env bash
# Runs a command inside a private headless Plasma KWin session.
# Inside the container: tools/kwin-session.sh COMMAND [ARGS...]
set -euo pipefail
export XDG_RUNTIME_DIR; XDG_RUNTIME_DIR=$(mktemp -d); chmod 700 "$XDG_RUNTIME_DIR"
export KWIN_WAYLAND_NO_PERMISSION_CHECKS=1 KWIN_SCREENSHOT_NO_PERMISSION_CHECKS=1 XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=KDE KDE_SESSION_VERSION=6
exec dbus-run-session -- bash -c '
  kwin_wayland --virtual --width 1920 --height 1080 --no-lockscreen >"$XDG_RUNTIME_DIR/kwin.log" 2>&1 & k=$!
  trap "kill $k 2>/dev/null || true" EXIT
  for _ in $(seq 100); do
    s=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -type s -name "wayland-*" -printf "%f\n" | head -1); [ -n "$s" ] && break; sleep 0.1
  done
  [ -n "${s:-}" ] || { cat "$XDG_RUNTIME_DIR/kwin.log" >&2; exit 90; }
  export WAYLAND_DISPLAY=$s
  o=$(kscreen-doctor -o 2>/dev/null | sed "s/$(printf "\033")\[[0-9;]*m//g" | awk "/^Output:/{print \$3; exit}")
  [ -n "$o" ] && kscreen-doctor "output.$o.scale.${CAEDES_SCALE:-1.2}" >/dev/null 2>&1
  sleep 0.5; "$@"' _ "$@"
