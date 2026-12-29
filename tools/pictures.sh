#!/usr/bin/env bash
# Pictures of every screen with made-up data, at the size of those in docs/design, over a made-up blurred
# desktop, into out/pictures/MODE-GLASS. Look at them beside the design after each change of the look.
# Usage: CAEDES_SCALE=1 tools/kwin.sh tools/pictures.sh [dark|light] [off|subtle|clear]
. tests/kwin/lib.sh
mode=${1:-dark}; glass=${2:-subtle}
export SHOTS=out/pictures/$mode-$glass BACKDROP=$HOME/behind.png CAEDES_GLASS=1
magick -size 880x580 xc:'#a8b5bc' -fill '#e7c79a' -draw 'circle 655,110 655,60' -fill '#5b7a92' -draw 'polygon 0,230 250,180 520,250 880,190 880,580 0,580' \
  -fill '#c98a5c' -draw 'polygon 0,370 300,320 600,360 880,300 880,580 0,580' -fill '#1c2a36' -draw 'polygon 0,470 350,420 700,480 880,430 880,580 0,580' -blur 0x40 "$BACKDROP"
c=$XDG_CONFIG_HOME/caedes; mkdir -p "$c" "$HOME"/{Documents,Pictures,Downloads}; [ "$mode" = light ] && theme=caedes-light || theme=caedes
conf() { printf '[appearance]\ntheme = "%s"\nglass = "%s"\n%s\n[search]\naliases = [{ item = "cmd:clipboard", name = "c" }, { item = "cmd:windows", name = "w" }]\n' $theme "$glass" "${1:-}" >"$c/config.toml"; }
conf
printf '[[snippets]]\nname = "Email sign-off"\ntext = "Thanks for your time, and speak soon.\\n\\nBest,\\nYour name\\nSent {date}"\nkeyword = ";sign"\n[[snippets]]\nname = "Meeting notes"\ntext = "Notes"\n[[snippets]]\nname = "Home address"\ntext = "1 Example Street"\n' >"$c/snippets.toml"
for f in Documents/campfire-budget.ods Documents/budget-2027.md Documents/old-budget.csv Pictures/budget-chart.png; do head -c 48000 /dev/zero >"$HOME/$f"; done; mkdir "$HOME/Documents/budget"
magick -size 1920x1080 gradient:'#2f566b'-'#1f3646' -fill '#f0d3a4' -draw 'circle 1400,240 1400,130' "$HOME/p.png"
rm "$XDG_DATA_DIRS/applications/gone.desktop"
start serve
out/test/window editor >/dev/null & w=$!; sleep 0.4
printf 'Meeting moved to 4 pm, room 12' | wl-copy; sleep 0.3; printf 'https://example.com/docs' | wl-copy; sleep 0.3
wl-copy -t image/png <"$HOME/p.png"; sleep 0.3; printf 'name@example.com' | wl-copy; sleep 0.3
at() { "$bin" "$1"; expect shown 1; expect screen "$1"; key ctrl+u; sleep 0.1; }
clean() { "$bin" hide; expect shown 0; }
"$bin" show; expect shown 1; shot Main; key ctrl+k; shot Actions; key escape; typed cons; shot Search; key ctrl+u; typed s; shot Power
key ctrl+u; typed "18% of 2450"; key return; expect shown 0; "$bin" show; key ctrl+u; typed "12 ft in cm"; shot Calculator; key ctrl+u; typed "shut down"; key return; expect ask "Shut down this computer?"; shot Question; key escape; key ctrl+u
at clipboard; key ctrl+shift+p; sleep 0.3; key down; sleep 0.8; shot ClipboardA; clean
at files; typed budget; sleep 0.8; key escape; typed budget; sleep 0.3; shot Files; clean
at snippets; shot Snippets; clean; at emoji; shot Emoji; key ctrl+k; key escape; key tab; shot EmojiGroup; clean
at windows; shot Windows; clean; at settings; shot Settings; key escape; clean
conf 'compact = true'; sleep 0.5; "$bin" show; expect shown 1; key ctrl+u; shot Compact; clean
"$bin" quit; wait $pid; kill $w
echo "ok pictures"
