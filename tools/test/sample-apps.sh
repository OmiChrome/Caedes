#!/usr/bin/env bash
# Writes COUNT made-up applications into DIR/applications, with real Breeze icons, and links the icon
# themes there, so that tests never depend on what the image has installed.
# Usage: tools/test/sample-apps.sh DIR [COUNT]
set -euo pipefail
dir=$1; count=${2:-8}
mkdir -p "$dir/applications"; ln -sfn /usr/share/icons "$dir/icons"
app() { # id name generic icon exec [more lines]
  printf '[Desktop Entry]\nType=Application\nName=%s\nGenericName=%s\nIcon=%s\nExec=%s\n%b' "$2" "$3" "$4" "$5" "${6:-}" >"$dir/applications/$1.desktop"
}
note="$dir/note"
printf '#!/bin/sh\nprintf "%%s\\n" "$0 $*" "${XDG_ACTIVATION_TOKEN:+token}" >>"%s/started"\n' "$dir" >"$note"; chmod +x "$note"
app editor "Text Editor" "Writes text" accessories-text-editor "$note editor %U" "Actions=new;\n[Desktop Action new]\nName=New Window\nExec=$note editor --new\n"
app browser "Web Browser" "Looks at pages" internet-web-browser "$note browser %u" "Keywords=internet;www;\n"
app console "Console" "Terminal" utilities-terminal "$note console"
app files "Files" "File manager" system-file-manager "$note files"
app music "Music" "Player" elisa "$note music"
app mail "Mail" "Letters" internet-mail "$note mail"
app cafe "Café" "Drinks" kteatime "$note cafe"
app gone "Gone Program" "Not installed" applications-other "/nowhere/gone"
[ "$count" -gt 8 ] || exit 0
i=8
for f in $(find /usr/share/icons/breeze/apps/48 -name '*.svg' ! -type l | sort | head -$((count - 8))); do
  i=$((i + 1)); n=$(basename "$f" .svg)
  app "sample-$i" "Sample $i $n" "Made up" "$n" "$note $i"
done
