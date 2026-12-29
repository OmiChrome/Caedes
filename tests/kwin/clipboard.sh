#!/usr/bin/env bash
# In the whole program: copies are remembered, found, previewed, pasted, pinned, deleted and paused.
. "$(dirname "$0")/lib.sh"
start serve
clip=$XDG_DATA_HOME/caedes/clipboard
"$bin" clipboard; expect screen clipboard; expect count 0; shot clipboard-empty; key escape; key escape; "$bin" hide; expect shown 0
copy() { wl-copy "$@"; sleep 0.25; }
magick -size 640x400 gradient:'#2b5876-#4e4376' "$HOME/harbour.png"
printf 'Meeting moved to Thursday at 10:00.\nPlease bring the printed plans.' | copy
printf 'https://example.com/plans' | copy
printf 'file:///tmp/plans%%20final.pdf\r\n' | copy -t text/uri-list
copy -t image/png <"$HOME/harbour.png"
"$bin" clipboard; expect count 4; expect at 0; for _ in $(seq 100); do ls "$clip" | grep -q '^picture-' && break; sleep 0.02; done
sleep 0.2; shot clipboard-image; ls -lA "$clip" >&2
key down; key down; key down; shot clipboard-text
# The chips narrow it, a search finds inside a text.
key tab; expect count 1; key tab; expect count 1; key tab; expect count 1; key tab; expect count 1; key tab; expect count 4
typed printed; expect count 1; shot clipboard-search
key ctrl+Return; expect shown 0; [ "$(wl-paste -n)" = $'Meeting moved to Thursday at 10:00.\nPlease bring the printed plans.' ] || fail "copied '$(wl-paste -n)'"
for _ in $(seq 100); do ls "$clip" | grep -q '^picture-' || break; sleep 0.02; done; ! ls "$clip" | grep '^picture-' || fail "previews were left"
# A copied picture goes out as it came in.
"$bin" clipboard; expect count 4; key tab; key tab; expect count 1; key ctrl+Return; expect shown 0; wl-paste -t image/png | cmp - "$HOME/harbour.png" || fail "the picture changed"
# Ctrl+V in the search takes the newest text.
"$bin" clipboard; expect query ""; key ctrl+v; expect query "https://example.com/plans"; expect count 1
key ctrl+shift+p; expect count 1
# Pausing: nothing new is kept, and the screen says so.
key ctrl+u; expect count 4; key ctrl+b; for _ in $(seq 8); do case $(get menu) in *"Remember Nothing"*) break;; esac; key down; sleep 0.05; done
key return; for _ in $(seq 100); do grep -q 'pause = true' "$XDG_CONFIG_HOME/caedes/config.toml" 2>/dev/null && break; sleep 0.02; done; grep -q 'pause = true' "$XDG_CONFIG_HOME/caedes/config.toml" || fail "not paused"
printf 'said while paused' | copy; expect count 4; ! grep -rq 'said while paused' "$clip" || fail "kept a copy while paused"
sed -i 's/pause = true/pause = false/' "$XDG_CONFIG_HOME/caedes/config.toml"; sleep 0.5
printf 'after the pause' | copy; expect count 5
typed after; expect count 1; key ctrl+d; expect count 0; ! grep -raq 'after the pause' "$clip" || fail "a deleted text is on the disk"
[ -z "$(find "$clip" -type f -perm /077)" ] || fail "others may read the history"
! grep -q 'printed plans\|example.com' "$log" || fail "a copy is in the log"
"$bin" quit; wait $pid
echo "ok $name"
