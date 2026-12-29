#!/usr/bin/env bash
# Copying reaches other programs and leaves no descriptors behind. The paste keys reach the window the
# user came from every time, also a real Qt text field.
. "$(dirname "$0")/lib.sh"
mkdir -p "$XDG_DATA_HOME/applications" "$XDG_CONFIG_HOME/caedes"
printf '[Desktop Entry]\nType=Application\nName=Console\nExec=true\nCategories=TerminalEmulator;\n' >"$XDG_DATA_HOME/applications/console.desktop"
for i in $(seq 10 49); do printf '[[snippets]]\nname = "Text %s"\ntext = "item %s;"\n' "$i" "$i"; done >"$XDG_CONFIG_HOME/caedes/snippets.toml"
start serve
files() { ls "/proc/$pid/fd" | wc -l; }
copy() { "$bin" show; key ctrl+u; typed quit; expect item cmd:quit; key ctrl+shift+c; expect shown 0; }
copy; [ "$(wl-paste -n)" = "Quit Caedes" ] || fail "clipboard holds '$(wl-paste -n)'"
# The icon worker's descriptor is only there while it runs: count without it.
for _ in $(seq 150); do pgrep -P "$pid" >/dev/null || break; sleep 0.02; done
copy; n=$(files)
for _ in $(seq 20); do copy; wl-paste -n | head -c 0; done
# A program that stops reading early.
python3 -c 'import subprocess
for _ in range(20):
    p = subprocess.Popen(["wl-paste", "-n"], stdout=subprocess.PIPE); p.stdout.close(); p.wait()'
kill -0 "$pid" || fail "ended by a reader"
[ "$(files)" = "$n" ] || fail "descriptors grew from $n to $(files)"
printf other | wl-copy; [ "$(wl-paste -n)" = other ] || fail "another program could not copy"

# Paste the texts numbered $1 to $2. The program reads the clipboard only after the keys: give it 0.1 s.
paste() { local i; for i in $(seq "$1" "$2"); do "$bin" snippets; expect screen snippets; key ctrl+u; typed "text $i"; expect item "snip:Text $i"; key return; expect shown 0; sleep 0.1; done; sleep 0.3; }
arrived() { grep -aoE "PASTE Ctrl\+${2:-}V <item [0-9]+;>" "$HOME/$1" | sort -u | wc -l; }
out/test/window target >"$HOME/target" & t=$!; sleep 0.5
paste 10 49; [ "$(arrived target)" = 40 ] || fail "only $(arrived target) of 40 arrived"
# Shift held by hand while a row is clicked: wait for its release, never send another chord than meant.
: >"$HOME/target"; "$bin" snippets; key ctrl+u; expect count 40
out/test/fakekey down shift move 600 450 click sleep 700 up shift; expect shown 0; sleep 0.3
[ "$(arrived target Shift\\+)" = 0 ] || fail "a held Shift changed the chord"
[ "$(arrived target)" = 1 ] || fail "nothing arrived after Shift was let go"
kill $t; wait $t 2>/dev/null || true
out/test/window console >"$HOME/console" & t=$!; sleep 0.5
paste 10 19; [ "$(arrived console Shift\\+)" = 10 ] || fail "only $(arrived console Shift\\+) of 10 arrived in a terminal"
kill $t; wait $t 2>/dev/null || true
QT_QUICK_BACKEND=software QT_QPA_PLATFORM=wayland QT_FORCE_STDERR_LOGGING=1 qml6 tools/test/paste-edit.qml >"$HOME/qt" 2>&1 & t=$!; sleep 2
paste 10 49; n=$(tail -1 "$HOME/qt" | grep -o 'item [0-9]*;' | sort -u | wc -l)
[ "$n" = 40 ] || { tail -3 "$HOME/qt"; fail "the Qt text field got $n of 40"; }
kill $t; "$bin" quit; wait $pid
echo "ok $name"
