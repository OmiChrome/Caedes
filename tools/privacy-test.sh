#!/usr/bin/env bash
# Proves tools/privacy.sh catches what it should and lets sample data through.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); d=$(mktemp -d); trap 'rm -r "$d"' EXIT
git -C "$d" init -q
at=@; home=/home
printf '%s\n' "name${at}example.com" "caedes${at}users.noreply.github.com" "noreply${at}anthropic.com" "$home/user/x" >"$d/ok.txt"
"$here/privacy.sh" "$d" >/dev/null || { echo "FAIL: sample data refused"; exit 1; }
for line in "someone${at}mail.test" "example.com${at}mail.test" "$home/someone/x" "$home/user2"; do
  echo "$line" >"$d/bad.txt"
  if "$here/privacy.sh" "$d" >/dev/null 2>&1; then echo "FAIL: missed $line"; exit 1; fi
done
echo "ok: privacy self-test"
