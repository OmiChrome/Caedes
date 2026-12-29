#!/usr/bin/env bash
# The panel opens, takes keys, shows its menu, scrolls and closes, and notices new files.
. "$(dirname "$0")/lib.sh"
start serve
expect shown 0
"$bin" toggle; expect shown 1; expect scale 144; expect count $((8 + own)); expect at 0
key up; expect at $((7 + own)); [ "$(get scroll)" -gt 0 ] || fail "did not scroll to the last item"
key down; expect at 0; expect scroll 0
typed quit; expect query quit; expect item cmd:quit; expect primary "Open Command"; shot panel
key ctrl+k; expect menu "Open Command"; key down; expect menu "Add to Favourites"; shot panel-menu
key escape; expect menu ""; key ctrl+k; typed zz; expect menu ""; key escape; key escape; expect query ""; expect count $((8 + own)); shot panel-home
[ "$(sha256sum "$SHOTS"/panel{,-menu,-home}.png | cut -c1-64 | sort -u | wc -l)" = 3 ] || fail "the picture did not change"
key escape; expect shown 0
"$bin" toggle; expect shown 1; "$bin" toggle; expect shown 0
"$bin" toggle; expect shown 1; out/test/fakekey move 20 20 click; expect shown 0

# Hiding ends the capture of a shortcut.
"$bin" settings; expect form Settings; key return; sleep 0.2; "$bin" hide; expect shown 0
"$bin" show; expect form Settings; key ctrl+j; sleep 0.3
! grep -s "Ctrl+J" "$XDG_CONFIG_HOME/caedes/config.toml" || fail "a hidden capture went on"
key escape; expect screen home

# A folder that appears, goes, comes back and moves.
apps=$XDG_DATA_HOME/applications; base=$((8 + own))
one() { mkdir -p "$apps"; printf '[Desktop Entry]\nType=Application\nName=Extra\nExec=true\n' >"$apps/extra.desktop"; }
[ ! -e "$apps" ] || fail "the test needs a missing folder"
one; expect count $((base + 1)); rm -r "$apps"; expect count "$base"
one; expect count $((base + 1)); mv "$apps" "$apps.away"; expect count "$base"
mv "$apps.away" "$apps"; expect count $((base + 1)); rm -r "$apps"; expect count "$base"
"$bin" hide

# Compact: only the search field until something is typed. A missing theme is said once, however often
# the file changes, and is used as soon as its folder and file are there.
conf=$XDG_CONFIG_HOME/caedes/config.toml; mkdir -p "${conf%/*}"
for i in 1 2 3; do printf '[appearance]\ncompact = true\ntheme = "dusk"\n[general]\nhome_after_s = %s\n' $((80 + i)) >"$conf"; sleep 0.4; done
expect warnings 1; expect theme caedes
mkdir "${conf%/*}/themes"; sleep 0.4; printf '[meta]\nname = "Dusk"\nvariant = "dark"\n[colors.core]\nbackground = "#101820"\nforeground = "#e0e8f0"\naccent = "#c060c0"\n' >"${conf%/*}/themes/dusk.toml"
expect theme dusk; expect warnings 0; sed -i '/theme/d' "$conf"; expect theme caedes
"$bin" show; expect shown 1; shot compact; small=$(get size)
# A key that moves shows the rows first, and acts on none that is not seen.
key Next; expect at 0; [ "$(get size)" != "$small" ] || fail "the rows did not open"; "$bin" hide; "$bin" show; expect size "$small"
key Down Down Down; "$bin" hide; "$bin" show; expect size "$small"; expect at 0
typed c; expect query c; shot compact-typed

"$bin" hide
# Larger text makes the panel larger, but never larger than the screen.
printf '[appearance]\ntext_percent = 150\n' >"$conf"; sleep 0.4; "$bin" show; expect shown 1
read -r w h <<<"$(get size | tr x ' ')"; [ "$w" -gt 1056 ] && [ "$h" -le 1080 ] || fail "the panel is $w x $h on a screen of 1920 x 1080"
out=$(kscreen-doctor -o 2>/dev/null | sed 's/\x1b\[[0-9;]*m//g' | awk '/^Output:/{print $3; exit}')
kscreen-doctor "output.$out.scale.2" >/dev/null 2>&1; expect scale 240; sleep 0.3
[ "$(get size | cut -dx -f2)" -le 1080 ] || fail "$(get size) does not fit a screen that changed"

# Two copies: the second says so with the code the service file knows.
rc=0; "$bin" serve 2>/dev/null || rc=$?; [ $rc = 3 ] || fail "a second copy ended with $rc"
grep -q '^RestartPreventExitStatus=3$' packaging/caedes.service || fail "the service file does not know code 3"
"$bin" quit; wait $pid
echo "ok $name"
