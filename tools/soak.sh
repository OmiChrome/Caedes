#!/usr/bin/env bash
# The endurance run , with 200 applications. Run it through tools/kwin.sh.
# Usage: tools/soak.sh [CYCLES] [IDLE_SECONDS]
# Besides CYCLES openings with typing it changes the theme and the list of applications (100 times each
# in 5,000 cycles), starts programs, copies text and restarts KWin five times. In every tenth cycle another
# program copies a text or, every hundredth, a picture, and one of the screens is opened, searched and left.
# Fails if memory grows more than 1 MB between the 10% mark and the end, if descriptors leak,
# if it is above 6 MB hidden or 20 MB on any screen, or if the hidden program uses the CPU afterwards.
APPS=${APPS:-200}
. "$(dirname "$0")/../tests/kwin/lib.sh"
cycles=${1:-5000}; idle=${2:-60}; step=$((cycles / 10)); extra=$((cycles / 500))
conf=$XDG_CONFIG_HOME/caedes/config.toml; mkdir -p "${conf%/*}"; printf '[appearance]\ntheme = "caedes"\n' >"$conf"
magick -size 1200x800 plasma:fractal "$HOME/picture.png"; mkdir -p "$HOME/Documents"; for i in $(seq 500); do : >"$HOME/Documents/note $i.txt"; done
screens=(clipboard files emoji windows snippets clipboard settings)
start serve
sample() {  # kB in RAM plus swap, and open descriptors
  mem=$(awk '/^(Pss|SwapPss):/{s+=$2} END{print s}' "/proc/$pid/smaps_rollup")
  fds=$(find "/proc/$pid/fd" -mindepth 1 | wc -l)
  echo "cycle $1: $mem kB, $fds descriptors"
}
ticks() { awk '{print $14 + $15}' "/proc/$pid/stat"; }
n=$("$bin" show; sleep 0.5; get count); "$bin" hide
for i in $(seq "$cycles"); do
  "$bin" show
  [ $((i % 10)) != 0 ] || out/test/fakekey delay 0 type set key down key ctrl+b key escape key escape
  if [ $((i % 10)) = 5 ]; then
    if [ $((i % 100)) = 5 ]; then wl-copy -t image/png <"$HOME/picture.png"; else printf 'made-up note %s' "$i" | wl-copy; fi
    s=${screens[i / 10 % ${#screens[@]}]}; "$bin" "$s"; out/test/fakekey delay 0 type no key down key down key Tab key ctrl+u key ctrl+b key escape
  fi
  "$bin" hide
  [ $((i % step)) = 0 ] || continue
  # What was left on a screen does not come back to the root search.
  "$bin" show; for _ in 1 2 3; do [ "$(get screen)" = home ] || key escape; done; expect screen home; key ctrl+u; expect query ""; "$bin" hide
  for j in $(seq "$extra"); do
    for t in caedes-light caedes; do sed -i "s/^theme = .*/theme = \"$t\"/" "$conf"; expect theme $t; done
    printf '[Desktop Entry]\nType=Application\nName=Brand New %s\nExec=true\nIcon=kate\n' "$i-$j" >"$XDG_DATA_DIRS/applications/new-$i-$j.desktop"
  done
  "$bin" show; expect count $((n + extra)); rm "$XDG_DATA_DIRS"/applications/new-*; expect count "$n"; copies=$(find "$XDG_DATA_HOME/caedes/clipboard" -name "item-*" | wc -l)
  key ctrl+u; expect query ""; typed "note"; key ctrl+u; typed music; expect item app:music.desktop; key return; expect shown 0
  "$bin" show; expect query music; key ctrl+shift+c; expect shown 0; [ "$(wl-paste -n)" = Music ] || fail "copying stopped working"
  [ $((i / step % 2)) != 0 ] || { restart_kwin; sleep 1; "$bin" show; expect shown 1; "$bin" hide; }
  expect shown 0; sleep 0.3
  sample "$i"; echo "  $copies items of the clipboard history in files of their own"
  if [ "$i" = "$step" ]; then mem0=$mem; fds0=$fds; fi
done
echo "from 10% to the end: $((mem - mem0)) kB, descriptors $fds0 to $fds"
[ $((mem - mem0)) -le 1024 ] || fail "memory grew by $((mem - mem0)) kB"
[ "$fds" -le "$fds0" ] || fail "descriptors leaked"
key meta+space; expect shown 1; key meta+space; expect shown 0; sleep 1
t0=$(ticks); sleep "$idle"; t1=$(ticks); sample "idle"
echo "idle for $idle s: $((t1 - t0)) CPU ticks"
[ "$t0" = "$t1" ] || fail "uses the CPU while hidden"
[ "$mem" -le 6000 ] || fail "$mem kB while hidden"
for s in home "${screens[@]}"; do
  if [ "$s" = home ]; then "$bin" show; else "$bin" "$s"; fi; expect shown 1; typed no; sleep 0.3; sample "$s open"
  [ "$mem" -le 20000 ] || fail "$mem kB with $s open"
  "$bin" hide
done
"$bin" quit; wait "$pid"
echo "ok soak"
