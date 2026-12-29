#!/usr/bin/env bash
# Fails if a file holds an email address other than example.com and noreply ones, or a home path
# other than the generic one. Usage: tools/privacy.sh [DIR]   (default: this repository)
set -euo pipefail
cd "${1:-$(git rev-parse --show-toplevel)}"
files() { git ls-files -coz --exclude-standard | while IFS= read -r -d '' f; do [ -f "$f" ] && printf '%s\0' "$f"; done; }
mail='[A-Za-z0-9._%+-]+@([A-Za-z0-9-]+\.)+[A-Za-z]{2,}'
bad=$( { files | xargs -0 -r grep -HnIoE "$mail" -- || true; } | grep -viE '(@|\.)example\.com$|:[^:@]*noreply[^@]*@[^@]*$|@([a-z0-9-]+\.)*noreply\.[a-z.]+$' || true)
bad+=$( { files | xargs -0 -r grep -HnIoE '/home/[A-Za-z0-9._-]+' -- || true; } | grep -vE '/home/user$' | sed 's/^/ /' || true)
if [ -n "$bad" ]; then echo "FAIL: personal details found" >&2; echo "$bad" >&2; exit 1; fi
echo "ok: privacy"
