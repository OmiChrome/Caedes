#!/usr/bin/env bash
# What a review of the joined program found: where the screens meet.
. "$(dirname "$0")/lib.sh"
mkdir -p "$XDG_CONFIG_HOME/caedes"
copy() { wl-copy "$@"; sleep 0.25; }
# Our own memory only: shares of library pages change when another copy of Caedes ends elsewhere.
kb() { awk '/^(Pss_Anon|Pss_Shmem|SwapPss):/{s+=$2} END{print s}' "/proc/$pid/smaps_rollup"; }
magick -size 640x400 gradient:'#2b5876-#4e4376' "$HOME/a.png"
pic() { "$bin" state >/dev/null; shot "$1"; magick "$SHOTS/$1.png" -crop 1x1+650+280 -depth 8 txt:- | tail -1; }
start serve
# A picture stays in the preview when the list is read again.
copy -t image/png <"$HOME/a.png"; "$bin" clipboard; expect count 1; sleep 0.6; a=$(pic edge-picture)
key ctrl+shift+p; sleep 0.4; key ctrl+k; typed unpin; expect menu Unpin; key escape; expect menu ""; [ "$(pic edge-pinned)" = "$a" ] || fail "the preview went away with pinning"
printf 'some text' | copy; expect count 2; sleep 0.3; [ "$(pic edge-copied)" = "$a" ] || fail "the preview went away with a copy"
"$bin" hide
# Ctrl+V gives our own copy too.
"$bin" show; key ctrl+u; key escape; expect screen home; typed "2+3"; expect count 2; expect status Calculator; key Return; expect shown 0; [ "$(wl-paste -n)" = 5 ] || fail "copied '$(wl-paste -n)'"
"$bin" show; key ctrl+u; expect query ""; key ctrl+v; expect query 5; key ctrl+u; printf 'theirs' | copy; key ctrl+v; expect query theirs; key ctrl+u; "$bin" hide
# The whole list of snippets does not stay in memory with a form.
s=$XDG_CONFIG_HOME/caedes/snippets.toml; : >"$s"; long=$(head -c 49000 /dev/zero | tr '\0' x)
"$bin" snippets; expect screen snippets; "$bin" hide; sleep 0.5; before=$(kb)
for i in $(seq 40); do printf '[[snippets]]\nname = "Sample %s"\ntext = "%s"\n' "$i" "$long" >>"$s"; done
"$bin" snippets; expect count 40; "$bin" hide; sleep 0.5; list=$(kb); "$bin" show
expect count 40; key ctrl+e; for _ in $(seq 50); do [ -n "$(get form)" ] && break; sleep 0.02; done; [ -n "$(get form)" ] || fail "no form"; f=$(get form)
"$bin" hide; sleep 0.5; after=$(kb); echo "$name: $before kB before, $list kB after the list, $after kB hidden with a form"; [ $((after - list)) -le 500 ] || fail "$((after - list)) kB stay"
"$bin" show; expect form "$f"; key escape; expect form ""; expect count 40; "$bin" hide
"$bin" quit; wait $pid
# Without a session bus the history goes on after KWin comes back.
old=$DBUS_SESSION_BUS_ADDRESS; export DBUS_SESSION_BUS_ADDRESS=unix:path=$HOME/none; start serve; DBUS_SESSION_BUS_ADDRESS=$old
restart_kwin; sleep 0.5; "$bin" show; expect shown 1; printf 'after the restart' | copy; "$bin" clipboard; typed restart; expect count 1
"$bin" quit; wait $pid
echo "ok $name"
