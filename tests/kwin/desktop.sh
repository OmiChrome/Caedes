#!/usr/bin/env bash
# The shortcut opens and closes the panel, a conflict asks before anything is taken, Plasma's own choice is
# followed, a restarted KWin keeps it, and the tray and starting at login work.
kwin_home=$HOME
. "$(dirname "$0")/lib.sh"
conf=$XDG_CONFIG_HOME/caedes/config.toml calls=$HOME/calls icon=org.kde.StatusNotifierItem-caedes
until_ok() { local i; for i in $(seq 150); do "$@" >/dev/null 2>&1 && return; sleep 0.02; done; fail "never came: $*"; }
has() { until_ok grep -qxF -- "$1" "$conf"; }
called() { until_ok grep -qxF -- "$1" "$calls"; }
accel() { busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel "$@"; }
other_has() { [ "$(accel shortcutKeys as 4 other run "" "")" = "$1" ] || fail "the other program has $(accel shortcutKeys as 4 other run "" "")"; }
start serve; sleep 0.5
key meta+space; expect shown 1; key meta+space; expect shown 0
# It must not matter what is open or typed.
key meta+space; expect shown 1; typed web; expect query web; key meta+space; expect shown 0

# Another program has F9 and Ctrl+A. Escape leaves everything as it was; agreeing takes F9 alone.
ctrl_a="4 67108929 0 0 0"
accel doRegister as 4 other run "Other program" Run >/dev/null
accel setShortcutKeys 'asa(ai)u' 4 other run "Other program" Run 2 4 16777272 0 0 0 $ctrl_a 2 >/dev/null
"$bin" settings; expect form Settings; key return f9; expect ask "Take F9 from Other program?"; shot shortcut-taken
key escape; expect ask ""; key escape; expect screen home; "$bin" hide; expect shown 0
key f9; sleep 0.3; expect shown 0; key meta+space; expect shown 1; "$bin" hide
"$bin" settings; expect form Settings; key return f9; expect ask "Take F9 from Other program?"; key return; has 'shortcut = "F9"'
other_has "a(ai) 1 $ctrl_a"; "$bin" hide; expect shown 0; key f9; expect shown 1; key f9; expect shown 0
# Free: no question.
"$bin" settings; expect form Settings; key return ctrl+alt+k; has 'shortcut = "Ctrl+Alt+K"'; expect ask ""; "$bin" hide; expect shown 0
# Changed in Plasma's settings, with this call.
accel setForeignShortcutKeys 'asa(ai)' 4 caedes toggle "" "" 1 4 16777273 0 0 0; has 'shortcut = "F10"'
key f10; expect shown 1; key f10; expect shown 0
# Changed by hand in the file.
sed -i 's/^shortcut = .*/shortcut = "Meta+J"/' "$conf"; sleep 0.6; key meta+j; expect shown 1; key meta+j; expect shown 0
# A press that another program made up and sent straight to us.
me=$(busctl --user status $icon | sed -n 's/^UniqueName=//p')
gdbus emit --session --dest "$me" --object-path /component/caedes --signal org.kde.kglobalaccel.Component.globalShortcutPressed caedes toggle "int64 1"
sleep 0.3; expect shown 0

# The tray, with a stand-in for Plasma's, which starts later, ends, and starts again.
fake() { python3 tools/test/fake_services.py "$calls" "$@" & f=$!; called "RegisterStatusNotifierItem ('$icon',)"; }
stop_fake() { kill $f; wait $f 2>/dev/null || true; rm "$calls"; }
menu() { busctl --user call $icon /MenuBar com.canonical.dbusmenu "$@"; }
fake; stop_fake; fake
for l in Open Settings "Refresh applications" "Open config file" Quit separator; do menu GetLayout iias 0 1 0 | grep -qF "\"$l\"" || fail "the menu lacks $l"; done
[ "$(busctl --user get-property $icon /StatusNotifierItem org.kde.StatusNotifierItem IconName)" = 's "caedes"' ] || fail "no icon"
! menu Event isvu 7 clicked s "" 0 2>/dev/null || fail "took an entry that is not there"
busctl --user call $icon /StatusNotifierItem org.kde.StatusNotifierItem Activate ii 0 0; expect shown 1; menu Event isvu 1 clicked s "" 0; expect shown 0
menu EventGroup 'a(isvu)' 2 1 opened s "" 0 2 clicked s "" 0 >/dev/null; expect shown 1; expect form Settings

# In the settings: start at login, with a refusal, and the icon off and on.
! grep -q UnitFiles "$calls" || fail "changed something at start"
key down space; called "EnableUnitFiles (['caedes.service'], False, True)"; called "Reload ()"
key space; called "DisableUnitFiles (['caedes.service'], False)"; expect said ""
key down space; has 'tray = false'; until_ok bash -c "! busctl --user status $icon"
key space; has 'tray = true'; until_ok busctl --user status $icon
stop_fake; fake EnableUnitFiles "no such unit"; key up space; expect said "Starting at login can't be changed: no such unit"
"$bin" hide; stop_fake

# KWin is killed and comes back: same key, same icon, nothing to do for the user.
sleep 2 # KWin writes shortcuts to its file about a second after a change.
HOME=$kwin_home XDG_CONFIG_HOME=$kwin_home/.config XDG_DATA_HOME=$kwin_home/.local/share XDG_CACHE_HOME=$kwin_home/.cache restart_kwin; sleep 1
key meta+j; expect shown 1; key meta+j; expect shown 0
busctl --user status $icon >/dev/null || fail "the icon is gone"
sleep 0.5; tools/mem.sh "$bin" 10 | tee out/mem-desktop.txt; grep -q ', 0 CPU ticks' out/mem-desktop.txt || fail "not idle"
menu Event isvu 6 clicked s "" 0; wait $pid
echo "ok $name"
