#!/usr/bin/env bash
# The full gate. Extend it as features land; never remove a check to get green.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
tools/privacy.sh
tools/privacy-test.sh
tools/lines.sh 19000 3900
mkdir -p out dist
tools/kwin.sh --shell tools/protocols.sh
blood check
blood lint
blood test
tools/kwin.sh --shell blood build cae.app.main --release --opt z --lto full -o out/caedes
tools/kwin.sh --shell tools/test/build.sh
# Behaviour tests run side by side, each in its own container. Measurements below run alone.
ls tests/kwin/*.sh | grep -v /lib.sh | xargs -P "${JOBS:-3}" -I{} bash -c 'out=$(tools/kwin.sh "$1" 2>&1) || { echo "$out"; echo "FAIL: $1"; exit 1; }; grep "^ok " <<<"$out" || { echo "FAIL: $1 did not say ok"; exit 1; }' _ {}
tools/kwin.sh --shell tools/sway-session.sh tests/sway/screens.sh 2>&1 | grep "^ok "
if [ "$(id -u)" = 0 ]; then tests/service.sh; else sudo -n --preserve-env=PATH tests/service.sh; fi 2>&1 | grep "^ok "
tools/package.sh
tools/kwin.sh bash -c 'out/caedes serve & p=$!; sleep 1; out/caedes toggle; sleep 0.5; out/caedes toggle; sleep 0.5; tools/mem.sh out/caedes 3 | tee out/mem-caedes.txt; out/caedes quit; wait $p'
awk '/total memory/{found=1; if ($3 > 6 || $5 > 0) {print "FAIL: hidden panel over 6 MB, or not idle"; exit 1}} END{if (!found) {print "FAIL: caedes did not run"; exit 1}}' out/mem-caedes.txt
tools/kwin.sh tools/soak.sh ${SOAK_CYCLES:-2000} 10
tools/kwin.sh --shell tools/sway-session.sh tools/latency.sh
echo "CI OK"
