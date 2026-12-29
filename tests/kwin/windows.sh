#!/usr/bin/env bash
# The window list of the real KWin in the real program: its order, switching to a window, also a minimised one
# and one on another desktop, moving, closing, and titles that mean harm.
. "$(dirname "$0")/lib.sh"
trap 'kill $(jobs -p) 2>/dev/null || true' EXIT
manager=(org.kde.KWin /VirtualDesktopManager org.kde.KWin.VirtualDesktopManager)
current() { busctl --user get-property "${manager[@]}" current | cut -d'"' -f2; }
kwin_does() { gdbus call --session --dest org.kde.kglobalaccel --object-path /component/kwin --method org.kde.kglobalaccel.Component.invokeShortcut "$1" >/dev/null; sleep 0.3; }
open_list() { "$bin" windows; expect shown 1; expect screen windows; }
find_it() { open_list; key ctrl+u; typed "$1"; expect count 1; get item; }
switch() { find_it "$1" >/dev/null; key return; expect shown 0; sleep 0.2; }
front() { open_list; key ctrl+u; expect query ""; expect item "$1"; "$bin" hide; expect shown 0; }

"$bin" serve 2>"$log" & pid=$!; for _ in $(seq 100); do "$bin" state >/dev/null 2>&1 && break; sleep 0.02; done
for w in red blue green; do out/test/window app.$w >"$HOME/$w" & sleep 0.4; done
open_list; expect status "3 windows"; expect count 3; shot windows
red=$(find_it red) blue=$(find_it blue) green=$(find_it green)
[[ $red == win:* && $red != "$blue" && $blue != "$green" ]] || fail "ids: $red $blue $green"
front "$green"
switch red; front "$red"
kwin_does "Window Minimize"; switch red; front "$red"

# To another desktop, and there after it.
busctl --user call "${manager[@]}" createDesktop us 1 Second >/dev/null; one=$(current)
find_it green >/dev/null; key ctrl+b down down; expect menu "Move to Second"; key return; expect menu ""; sleep 0.2; "$bin" hide
[ "$(current)" = "$one" ] || fail "moving a window changed the desktop"
switch green; [ "$(current)" != "$one" ] || fail "did not go to the window's desktop"
open_list; key ctrl+u; typed "Desktop 1"; expect item "space:$one"; key return; expect shown 0; sleep 0.2; [ "$(current)" = "$one" ] || fail "did not go back"

# KWin closes the window that has the focus, so this also tells that switching gave it the focus.
switch blue; kwin_does "Window Close"; grep -q close "$HOME/blue" || fail "blue did not have the focus"
find_it red >/dev/null; key ctrl+d; expect count 0; sleep 0.3; grep -q close "$HOME/red" || fail "red was not asked to close"; "$bin" hide

TITLE=$'evil\n\e[31mtitle\u202e' out/test/window app.one >/dev/null & sleep 0.3
TITLE=$(printf 'ü%.0s' $(seq 1500)) out/test/window app.two >/dev/null & sleep 0.3
find_it "evil [31mtitle" >/dev/null; shot windows-hostile; find_it app.two >/dev/null
"$bin" quit; wait $pid
echo "ok $name"
