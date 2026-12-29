#!/usr/bin/env bash
# The clipboard history with owners that have secrets, faults or much data, and pictures made to hurt.
. "$(dirname "$0")/lib.sh"
start serve
clip=$XDG_DATA_HOME/caedes/clipboard; owner=out/test/clip-owner
"$bin" clipboard; expect count 0
from() { "$owner" "$@" >"$HOME/owner" & until grep -q set "$HOME/owner"; do sleep 0.01; done; }

# A password manager's copy is not even read, though its mark comes behind many formats.
from hint; sleep 0.5; ! grep -q READ "$HOME/owner" || fail "it read a password"
expect count 0; ! grep -rq made-up-secret "$HOME/.local" || fail "a password is on the disk"
from many; expect count 1
# One that never answers is given up after 2 s, one that never ends when something newer comes. Neither leaves a file.
clean() { ! ls "$clip" | grep incoming || fail "$1 left a file behind"; }
from silent; sleep 0.5; ls "$clip" | grep -q incoming || fail "it did not wait"; sleep 2; clean silent
from drip; sleep 0.5; printf 'newer' | wl-copy; expect count 2; clean drip
from png 40; sleep 1; expect count 2; clean "40 MB"
from png 20; expect count 3; [ "$(stat -c %s "$clip"/item-*)" = 20971520 ] || fail "20 MB were not stored"
typed png; expect count 1; key ctrl+d; expect count 0; [ -z "$(ls "$clip" | grep item)" ] || fail "20 MB stay on the disk"

# A long text is served from its file, also beside a slow reader, and is off the clipboard once deleted.
head -c 300000 /dev/zero | tr '\0' 'w' >"$HOME/words"; key ctrl+u; expect count 2; wl-copy <"$HOME/words"; expect count 3
typed www; expect count 1
key ctrl+Return; expect shown 0; sleep 0.2
(wl-paste -n | (sleep 0.5; cat) | cmp - "$HOME/words") & slow=$!
wl-paste -n | cmp - "$HOME/words" || fail "another text came back"; wait $slow || fail "the slow reader got another text"
"$bin" clipboard; key ctrl+u; expect count 3; typed www; expect count 1; key ctrl+d; expect count 0; sleep 0.1
! wl-paste -n >"$HOME/after" 2>/dev/null || fail "a deleted text is still on offer"; [ ! -s "$HOME/after" ] || fail "a deleted text gave bytes"
"$bin" quit; wait $pid

# Previews: as ImageMagick makes them. Both lie on black, since ours are premultiplied.
draw() { timeout 12 "$bin" worker picture "$1" "$HOME/out" "$2" "$3" 2>/dev/null; }
near() {
  draw "$1" "$2" "$3" || fail "$1 was refused"
  magick -size "$2x$3" -depth 8 "bgra:$HOME/out" -alpha off "$HOME/ours.png"
  magick "$1" -filter box -resize "$2x$3>" -background none -gravity center -extent "$2x$3" -background black -alpha remove -alpha off -depth 8 "$HOME/theirs.png"
  d=$(magick compare -metric RMSE "$HOME/ours.png" "$HOME/theirs.png" null: 2>&1 | sed 's/.*(\(.*\)).*/\1/') || true
  awk -v d="$d" 'BEGIN{exit !(d < 0.03)}' || fail "$1 at $2x$3 differs by $d"
}
cd "$HOME"; bin=$OLDPWD/$bin
magick -size 960x540 plasma:navy-orange -depth 8 a.png; magick a.png a.jpg; magick a.png a.webp; magick a.png -interlace PNG lace.png
magick -size 640x640 radial-gradient:red-transparent -depth 16 clear.png; magick a.png -colors 16 PNG8:few.png; magick -size 40x30 gradient:green-yellow small.png
for f in a.png a.jpg a.webp lace.png clear.png few.png small.png; do near $f 480 300; near $f 97 211; done
# Damaged: refused, or shown as far as it goes, but never a crash or a file left behind.
for f in small.png lace.png a.jpg a.webp; do
  for k in $(seq 12); do
    python3 -c 'import random,sys; f,k=sys.argv[1],int(sys.argv[2]); random.seed(k); b=bytearray(open(f,"rb").read()); b=b[:len(b)*k//5]
for _ in range(k*2): b[random.randrange(12,len(b))]=random.randrange(256)
open("bad","wb").write(b)' $f "$k"
    c=0; draw bad 200 200 || c=$?; [ $c -le 1 ] && [ ! -e out.new ] || fail "$f ended it with $c"
  done
done
# None takes more than 64 MB: a large one is drawn row by row, or refused.
magick -size 7680x4320 gradient:teal-pink -depth 8 large.png; magick large.png -interlace JPEG large.jpg
for f in large.png large.jpg; do
  mb=$(python3 -c 'import resource,subprocess,sys; subprocess.run(sys.argv[1:],stderr=-3); print(resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss//1024)' "$bin" worker picture $f out 480 300)
  [ "$mb" -le 64 ] || fail "$f took $mb MB"
done
draw large.png 480 300 || fail "a large PNG was refused"
ln -s a.png link; ! draw link 9 9 || fail "it followed a link"
echo "ok $name"
