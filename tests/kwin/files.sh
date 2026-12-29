#!/usr/bin/env bash
# In the whole program: the index is made by itself, files are found, opened, copied and remembered.
. "$(dirname "$0")/lib.sh"
mkdir -p "$HOME/Documents/2026" "$HOME/Pictures" "$HOME/.secret" "$HOME/bin"
echo x >"$HOME/Documents/2026/quarterly report 100%.txt"; echo x >"$HOME/Pictures/harbour.png"; echo x >"$HOME/.secret/quarterly hidden.txt"
printf '#!/bin/sh\necho "$@" >>"%s/opened"\n' "$HOME" >"$HOME/bin/xdg-open"; chmod +x "$HOME/bin/xdg-open"
PATH=$HOME/bin:$PATH start serve
index() { ls -A "$XDG_CACHE_HOME/caedes" 2>/dev/null | grep -q '^files$\|index'; }
report="file:$HOME/Documents/2026/quarterly report 100%.txt"
"$bin" show; expect shown 1
for _ in $(seq 150); do pgrep -P "$pid" >/dev/null || break; sleep 0.02; done; ls -lA "$XDG_CACHE_HOME/caedes" >&2
# Root search shows files from three letters on.
typed qua; expect item "$report"; expect count 2; shot home-files; key escape
# The screen of its own, its chips, and a file made since, once the index is old.
"$bin" files; expect screen files; typed report; expect item "$report"; expect count 1; shot files
key tab; expect count 0; key tab; expect count 1; key tab; expect count 0; key ctrl+u; typed harb; expect item "file:$HOME/Pictures/harbour.png"; key tab
key ctrl+u; typed report; expect item "$report"
key return; expect shown 0
for _ in $(seq 100); do [ -s "$HOME/opened" ] && break; sleep 0.02; done
[ "$(cat "$HOME/opened")" = "file://$HOME/Documents/2026/quarterly%20report%20100%25.txt" ] || fail "opened '$(cat "$HOME/opened")'"
# Without a search, what was opened here before.
"$bin" files; expect query ""; expect item "$report"; shot files-before
# Copied as a file, for a file manager.
key ctrl+b; for _ in $(seq 8); do case $(get menu) in *"Copy File"*) break;; esac; key down; sleep 0.05; done; case $(get menu) in *"Copy File"*) ;; *) fail "no action to copy the file";; esac
key return; expect shown 0; wl-paste -l | grep -qx text/uri-list || fail "not offered as a file: $(wl-paste -l | xargs)"
[ "$(wl-paste -t text/uri-list | tr -d '\r\n')" = "file://$HOME/Documents/2026/quarterly%20report%20100%25.txt" ] || fail "copied '$(wl-paste -t text/uri-list)'"
[ -z "$(find "$XDG_CACHE_HOME/caedes" "$XDG_DATA_HOME/caedes" -type f -name '*file*' -perm /077)" ] || fail "others may read what files there are"
"$bin" quit; wait $pid
echo "ok $name"
