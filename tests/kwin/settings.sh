#!/usr/bin/env bash
# Every tab opens, a change is saved and used at once, a hand edit reloads live, and
# a broken file is neither used nor overwritten. Memory stays flat over 100 reloads.
. "$(dirname "$0")/lib.sh"
conf=$XDG_CONFIG_HOME/caedes/config.toml
has() { local i; for i in $(seq 100); do grep -qxF "$1" "$conf" 2>/dev/null && return 0; sleep 0.02; done; fail "no line '$1' in: $(cat "$conf")"; }
start settings; expect form Settings; expect item general.shortcut; expect theme caedes
shot settings-general
key down down space; has 'tray = false'
[ "$(stat -c %a "$conf")" = 600 ] || fail "settings file is not private"
key tab; expect item appearance.theme; shot settings-appearance
key right; has 'theme = "caedes-light"'; expect theme caedes-light; shot settings-light
key left; expect theme caedes
key down space; typed "noto sans mono"; shot settings-font; key enter; has 'font = "noto sans mono"'; shot settings-mono
# Every row must change with the font, also those whose text is the same: compare with a fresh window.
"$bin" hide; "$bin" show; expect form Settings; shot settings-mono-fresh
cmp "$SHOTS/settings-mono.png" "$SHOTS/settings-mono-fresh.png" || fail "rows kept the old font"
key space ctrl+u enter; has 'font = ""'
key tab; expect item general.shortcut; shot settings-shortcuts
key enter; shot settings-capture; key ctrl+alt+k; has 'shortcut = "Ctrl+Alt+K"'
key tab; expect item open; shot settings-advanced
key tab; shot settings-about
key escape; expect screen home; key escape; expect shown 0

# A hand edit while hidden. Comments stay when Caedes writes again.
sed -i 's/^theme = .*/theme = "caedes-light" # mine/' "$conf"; expect theme caedes-light
"$bin" settings; expect form Settings; key down space; has 'start_at_login = true'; has 'theme = "caedes-light" # mine'
# A slip of the pen: nothing changes, the warning shows, and the file is left alone.
cp "$conf" "$HOME/good"; echo 'broken = [' >>"$conf"; expect warnings 1; expect theme caedes-light
sum=$(sha256sum <"$conf"); key down space; sleep 0.3
[ "$sum" = "$(sha256sum <"$conf")" ] || fail "overwrote a broken settings file"
[ -n "$(get said)" ] || fail "no message"; shot settings-refused
key tab tab tab; shot settings-warning
cp "$HOME/good" "$conf"; expect warnings 0

# A user theme, found and followed live.
mkdir -p "$XDG_CONFIG_HOME/caedes/themes"; sleep 0.4
printf '[meta]\nname = "Dusk"\nvariant = "dark"\n[colors.core]\nbackground = "#101820"\nforeground = "#e0e8f0"\naccent = "#c060c0"\n' >"$XDG_CONFIG_HOME/caedes/themes/dusk.toml"
sed -i 's/^theme = .*/theme = "dusk"/' "$conf"; expect theme dusk; expect warnings 0
"$bin" hide
# Our own memory only: shares of library pages change when another copy of Caedes ends elsewhere.
mem() { awk '/^(Pss_Anon|Pss_Shmem|SwapPss):/{s+=$2} END{print s}' "/proc/$pid/smaps_rollup"; }
flip() { for i in $(seq "$1"); do if [ $((i % 2)) = 0 ]; then t=dusk; else t=caedes; fi; sed -i "s/^theme = .*/theme = \"$t\"/" "$conf"; expect theme $t; done; }
flip 10; m0=$(mem); flip 100; m1=$(mem); echo "100 reloads: $m0 to $m1 kB"
[ $((m1 - m0)) -le 200 ] || fail "memory grew"
"$bin" quit; wait $pid
echo "ok $name"
