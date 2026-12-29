#!/usr/bin/env bash
# In the whole program: windows, settings pages, emoji and snippets, found, used and pasted.
. "$(dirname "$0")/lib.sh"
mkdir -p "$XDG_DATA_HOME/applications" "$XDG_CONFIG_HOME/caedes" "$HOME/bin"
app() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=true\nCategories=%s;\n' "$2" "$3" >"$XDG_DATA_HOME/applications/$1.desktop"; }
app editor "Test Editor" Utility; app console "Test Console" TerminalEmulator
printf '[Desktop Entry]\nType=Application\nNoDisplay=true\nName=Sound\nIcon=audio-card\nExec=systemsettings kcm_sound\n' >"$XDG_DATA_HOME/applications/kcm_sound.desktop"
printf '#!/bin/sh\necho "$@" >>"%s/opened"\n' "$HOME" >"$HOME/bin/systemsettings"; chmod +x "$HOME/bin/systemsettings"
printf '# my own words\n[[snippets]]\nname = "Signature"\ntext = "Kind regards,\\nYour name"\nkeyword = "sig"\n' >"$XDG_CONFIG_HOME/caedes/snippets.toml"
PATH=$HOME/bin:$PATH start serve
out/test/window editor >"$HOME/editor" & e=$!; sleep 0.4
got() { local i; for i in $(seq 100); do grep -qF "PASTE $2 <$3" "$HOME/$1" && return; sleep 0.02; done; cat "$HOME/$1"; fail "$1 did not get '$3' with $2"; }

# Emoji: pasted into the window the user came from.
"$bin" emoji; expect screen emoji; expect shown 1; typed rocket; expect status Rocket; expect primary "Paste to Test Editor"; shot emoji-search
key return; expect shown 0; got editor Ctrl+V "🚀"
# Used once, it comes first.
"$bin" emoji; expect item emoji:🚀; shot emoji; key escape; expect screen home; "$bin" hide
# A skin tone stays chosen.
# Keys pressed before the panel is there go to the window behind it.
"$bin" emoji; expect shown 1; expect screen emoji; typed "thumbs up"; expect item emoji:👍; key ctrl+b; key down down down down; key return; sleep 0.2
grep -q '^tone = ' "$XDG_CONFIG_HOME/caedes/config.toml" || fail "the tone was not saved"
key return; expect shown 0; sleep 0.2
grep -q "PASTE Ctrl+V <👍." "$HOME/editor" || fail "no toned emoji"

# Snippets: from root search by keyword, into a terminal with Shift.
out/test/window console >"$HOME/console" & c=$!; sleep 0.4
# Reopened soon, the panel shows the last screen: Escape clears its search, then leads home.
home() { "$bin" show; expect shown 1; for _ in 1 2 3; do [ "$(get screen)/$(get query)" = home/ ] && return; key escape; sleep 0.05; done; expect screen home; expect query ""; }
home; typed sig; expect item snip:Signature; expect primary "Paste to Test Console"; shot home-snippet
key return; expect shown 0; got console Ctrl+Shift+V "Kind regards,"
# The screen: preview, a new one through the form, kept in the file beside what was there.
"$bin" snippets; expect screen snippets; expect item snip:Signature; shot snippets
key ctrl+shift+n; expect form "New snippet"; shot snippet-form
key return; typed Greeting; key return; key down; key return; typed "Hello from {date}"; key return; shot snippet-typed
# To the Save button, wherever it stands.
for _ in $(seq 6); do [ "$(get item)" = save ] && break; key down; sleep 0.05; done; expect item save; key return; expect form ""
grep -q '^# my own words$' "$XDG_CONFIG_HOME/caedes/snippets.toml" || fail "a comment is gone"
grep -q 'Greeting' "$XDG_CONFIG_HOME/caedes/snippets.toml" || fail "the new snippet is not in the file"
[ "$(stat -c %a "$XDG_CONFIG_HOME/caedes/snippets.toml")" = 600 ] || fail "others may read the snippets"
typed greet; expect item snip:Greeting; key return; expect shown 0; got console Ctrl+Shift+V "Hello from 20"

# Windows: found by typing and switched to; closed; the screen with its desktops.
home; typed editor; for _ in $(seq 8); do case $(get item) in win:*) break;; esac; key down; sleep 0.05; done
case $(get item) in win:*) ;; *) fail "the window is not found";; esac
shot home-windows; key return; expect shown 0
"$bin" emoji; expect primary "Paste to Test Editor"; "$bin" hide
"$bin" windows; expect screen windows; expect count 2; shot windows; key ctrl+d; expect count 1; expect shown 1
for _ in $(seq 100); do kill -0 $e 2>/dev/null && kill -0 $c 2>/dev/null || break; sleep 0.02; done
kill -0 $e 2>/dev/null && kill -0 $c 2>/dev/null && fail "no window was closed"
"$bin" hide

# A settings page.
home; typed sound; expect item page:kcm_sound; shot home-settings-page; key return; expect shown 0
for _ in $(seq 100); do [ -s "$HOME/opened" ] && break; sleep 0.02; done; [ "$(cat "$HOME/opened")" = kcm_sound ] || fail "opened '$(cat "$HOME/opened")'"
"$bin" quit; wait $pid; kill $e $c 2>/dev/null || true
echo "ok $name"
