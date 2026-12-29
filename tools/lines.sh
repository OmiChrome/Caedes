#!/usr/bin/env bash
# Counts our own lines: code by package, then tests. Usage: tools/lines.sh [MOST_CODE MOST_TESTS], and fails above those.
cd "$(git rev-parse --show-toplevel)"
code() { git ls-files -co --exclude-standard "$@" | grep -E '\.(blood|c|h)$' | grep -vE 'tests?\.blood$|/protocols/|emoji/table\.blood$'; }
sum() { xargs -r cat | wc -l; }
for d in pkg/*/; do printf '%6d %6d %s\n' "$(code "$d" | sum)" "$(git ls-files -co --exclude-standard "$d" | grep -E 'tests?\.blood$' | sum)" "$d"; done
c=$(code pkg | sum); t=$({ git ls-files -co --exclude-standard pkg | grep -E 'tests?\.blood$'; git ls-files -co --exclude-standard tests tools/test; } | sum)
echo "code $c, tests $t"
[ "$c" -le "${1:-$c}" ] && [ "$t" -le "${2:-$t}" ] || { echo "FAIL: too large"; exit 1; }
