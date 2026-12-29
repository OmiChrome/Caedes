#!/usr/bin/env bash
# In the real program: find, start, extra actions, favourites, aliases, ranking by use,
# icons, and a list that follows what is installed.
APPS=${APPS:-200}
. "$(dirname "$0")/lib.sh"
apps=$XDG_DATA_DIRS/applications; started=$XDG_DATA_DIRS/started; conf=$XDG_CONFIG_HOME/caedes/config.toml
ran() { local i; for i in $(seq 100); do grep -qx "$XDG_DATA_DIRS/note $1" "$started" 2>/dev/null && return 0; sleep 0.02; done; fail "did not start: $1; $(cat "$started")"; }
# Without our own favourites, so that use and choice decide what comes first.
mkdir -p "${conf%/*}"; printf '[search]\nfavourites = []\n' >"$conf"
start serve
"$bin" toggle; expect shown 1; expect count $((200 + own)); shot home-first
typed web; expect item app:browser.desktop; expect primary Open
key return; expect shown 0; ran "browser"; grep -qx token "$started" || fail "no activation token"
grep -q '^browser' <(sed 's/.*app://' "$XDG_DATA_HOME/caedes/uses") || fail "not counted: $(cat "$XDG_DATA_HOME/caedes/uses")"
[ "$(stat -c %a "$XDG_DATA_HOME/caedes/uses")" = 600 ] || fail "uses are not private"

# An extra action from the desktop file.
clear() { [ -z "$(get query)" ] || { key escape; expect query ""; }; }
"$bin" toggle; expect shown 1; clear; expect item app:browser.desktop
typed text; expect item app:editor.desktop; key ctrl+b down; expect menu "New Window"; shot apps-actions; key return; expect shown 0; ran "editor --new"

# A program that is not there says so and is not counted.
"$bin" toggle; expect shown 1; clear; typed gone; expect item app:gone.desktop; key return
expect said "/nowhere/gone is not installed"; expect shown 1; shot apps-missing
! grep -q gone "$XDG_DATA_HOME/caedes/uses" || fail "counted a failure"

# Favourites and aliases, written to the settings file.
clear; typed music; expect item app:music.desktop; key ctrl+f; sleep 0.2; grep -q 'app:music.desktop' "$conf" || fail "no favourite"
clear; expect item app:music.desktop; shot apps-favourite
typed zz; key escape; typed caf; expect item app:cafe.desktop
key escape; typed files; expect item app:files.desktop
key ctrl+b down down; expect menu "Use the Search Text as Alias"; key return; sleep 0.2
grep -q 'name = "files"' "$conf" || fail "no alias: $(cat "$conf")"; shot apps-alias
key ctrl+u; expect query ""

# Real icons: every picture is found, and the worker is gone.
for i in $(seq 100); do [ -f "$XDG_CACHE_HOME/caedes/icons" ] && ! pgrep -P $pid >/dev/null && break; sleep 0.05; done
[ -z "$(pgrep -P $pid)" ] || fail "the icon worker is still there"
missing=$(head -c 65536 "$XDG_CACHE_HOME/caedes/icons" | grep -a "	-$" || true); [ -z "$missing" ] || fail "icons are missing: $missing"
sleep 0.1; shot home

# Installed and removed while Caedes runs.
printf '[Desktop Entry]\nType=Application\nName=Brand New\nExec=true\nIcon=kate\n' >"$apps/new.desktop"; expect count $((201 + own))
typed brand; expect item app:new.desktop; rm "$apps/new.desktop"; expect item find:files; key escape; expect count $((200 + own))
"$bin" hide; expect shown 0; sleep 0.3
tools/mem.sh "$bin" 5 | tee out/mem-apps-hidden.txt; "$bin" show; sleep 0.5; key down down down; tools/mem.sh "$bin" 1 | tee out/mem-apps-open.txt
"$bin" quit; wait $pid
echo "ok $name"
