# Helpers for tests that drive the real program inside KWin. Source this first.
set -euo pipefail
bin=${CAEDES:-out/caedes}
name=$(basename "$0" .sh)
export HOME; HOME=$(mktemp -d)
export XDG_CONFIG_HOME=$HOME/.config XDG_DATA_HOME=$HOME/.local/share XDG_CACHE_HOME=$HOME/.cache
log=$HOME/caedes.log
tools/test/build.sh
# The programs of the image are none of the tests' business.
export XDG_DATA_DIRS=$HOME/share
tools/test/sample-apps.sh "$XDG_DATA_DIRS" "${APPS:-8}"
fail() { echo "FAIL $name: $*" >&2; "$bin" state >&2 || true; cat "$log" >&2 || true; exit 1; }
start() { "$bin" "$@" 2>"$log" & pid=$!; trap 'kill $pid 2>/dev/null || true' EXIT; until "$bin" state >/dev/null 2>&1; do kill -0 $pid || fail "did not start"; sleep 0.02; done; }
key() { for k in "$@"; do out/test/fakekey delay 2 key "$k"; done; }
typed() { out/test/fakekey delay 2 type "$1"; }
get() { "$bin" state | sed -n "s/^$1=//p"; }
# Entries of our own in the empty root search: commands and power actions.
own=13
# Wait up to 3 s for a line of `caedes state`.
expect() { local i v; for i in $(seq 150); do v=$(get "$1"); [ "$v" = "$2" ] && return 0; sleep 0.02; done; fail "$1 is '$v', not '$2'"; }
# Save the picture of the panel. SHOTS=dir picks another folder.
shot() { mkdir -p "${SHOTS:=out/shots}"; sleep 0.15; tools/test/shot.py "$pid" "$(get scale)" "$(get buffer)" "$SHOTS/$1.png"; }
# Kill KWin and start it again on the same socket, as after a crash. Sets `kwin`.
restart_kwin() {
  local old i; old=$(pgrep -x kwin_wayland || true); [ -z "$old" ] || kill -KILL "$old"; wait "${kwin:-}" 2>/dev/null || true
  for i in $(seq 100); do [ -n "$old" ] && [ "$(ps -o stat= -p "$old" 2>/dev/null | cut -c1)" ] && [ "$(ps -o stat= -p "$old" | cut -c1)" != Z ] || break; sleep 0.02; done
  rm -f "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"*
  kwin_wayland --virtual --width 1920 --height 1080 --no-lockscreen --socket "$WAYLAND_DISPLAY" >"$XDG_RUNTIME_DIR/kwin2.log" 2>&1 & kwin=$!
  trap 'kill $pid $kwin 2>/dev/null || true' EXIT
  for i in $(seq 200); do [ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ] && busctl --user status org.kde.kglobalaccel >/dev/null 2>&1 && return; sleep 0.05; done
  fail "KWin did not come back"
}
