#!/usr/bin/env bash
# The packaged service under a real `systemd --user`: `caedes quit` lasts, a crash is repaired, and a copy
# that already runs does not lead to endless restarts. Runs on the build machine itself, since systemd needs more
# than the container gives, but with its own bus, home and runtime folder. No panel is opened.
set -euo pipefail
[ -n "${IN_BUS:-}" ] || { export IN_BUS=1 HOME XDG_RUNTIME_DIR; HOME=$(mktemp -d) XDG_RUNTIME_DIR=$(mktemp -d); 
  # A private /run, where systemd finds the mark of a machine that it started.
  exec unshare --mount bash -c 'mount -t tmpfs none /run && mkdir -p /run/systemd/system && exec dbus-run-session -- "$0"' "$0"; }
unset WAYLAND_DISPLAY XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME
bin=${CAEDES:-$PWD/out/caedes}; units=$HOME/.config/systemd/user; mkdir -p "$units"
fail() { echo "FAIL service: $*"; systemctl --user status caedes.service --no-pager 2>&1 | head -20; cat "$HOME/systemd.log" | tail -5; exit 1; }
is() { systemctl --user show -P "$1" caedes.service; }
will() { local i; for i in $(seq 200); do [ "$(is "$1")" = "$2" ] && return 0; sleep 0.05; done; fail "$1 is $(is "$1"), not $2"; }
sed "s|/usr/bin/caedes|$bin|" packaging/caedes.service >"$units/caedes.service"
systemd-analyze --user verify "$units/caedes.service" 2>&1 | grep -i "caedes.service" && fail "systemd complains"
/usr/lib/systemd/systemd --user >"$HOME/systemd.log" 2>&1 & s=$!
trap 'systemctl --user exit 2>/dev/null || kill -KILL $s 2>/dev/null || true; wait $s 2>/dev/null || true' EXIT
for _ in $(seq 100); do systemctl --user show-environment >/dev/null 2>&1 && break; sleep 0.05; done
systemctl --user import-environment XDG_RUNTIME_DIR DBUS_SESSION_BUS_ADDRESS HOME

systemctl --user start caedes.service; will ActiveState active
for _ in $(seq 100); do "$bin" state >/dev/null 2>&1 && break; sleep 0.02; done
"$bin" quit; will ActiveState inactive; sleep 3; will ActiveState inactive

systemctl --user start caedes.service; will ActiveState active; sleep 0.3
kill -SEGV "$(is MainPID)"; will NRestarts 1; will ActiveState active
systemctl --user stop caedes.service; will ActiveState inactive; will Result success

"$bin" serve & other=$!
for _ in $(seq 100); do "$bin" state >/dev/null 2>&1 && break; sleep 0.02; done
systemctl --user start caedes.service; will ActiveState failed; sleep 3
[ "$(is NRestarts)" = 0 ] || fail "restarted $(is NRestarts) times beside a running copy"
"$bin" quit; wait $other
echo "ok service"
