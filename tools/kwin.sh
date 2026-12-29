#!/usr/bin/env bash
# On the host: tools/kwin.sh COMMAND [ARGS...]  runs it in headless Plasma 6.
# tools/kwin.sh --shell COMMAND  runs it in the container without KWin.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
if ! docker info >/dev/null 2>&1; then
  (dockerd >/tmp/dockerd.log 2>&1 &)
  for _ in $(seq 30); do docker info >/dev/null 2>&1 && break; sleep 1; done
fi
image=caedes-kwin:$(sha256sum tools/kwin.Dockerfile | cut -c1-12)  # a changed Dockerfile is a new image
net=(--network host -e HTTP_PROXY -e HTTPS_PROXY -e http_proxy -e https_proxy)
if ! docker image inspect "$image" >/dev/null 2>&1; then
  ctx=$(mktemp -d); cp tools/kwin.Dockerfile "$ctx/Dockerfile"; cp /etc/ssl/certs/ca-certificates.crt "$ctx/ca.crt"
  docker build -q --network host --build-arg HTTP_PROXY --build-arg HTTPS_PROXY --build-arg http_proxy --build-arg https_proxy -t "$image" "$ctx"
fi
# tools/test/shot.py reads the panel's pixels out of the running program, which needs SYS_PTRACE.
blood=${BLOOD_DIR:-/opt/blood}
run=(docker run --rm --cap-add SYS_PTRACE "${net[@]}" -v "$PWD:/w" -v "$blood:/opt/blood:ro" -e CAEDES_SCALE -e SHOTS "$image")
if [ "${1:-}" = --shell ]; then shift; exec "${run[@]}" "$@"; fi
exec "${run[@]}" tools/kwin-session.sh "$@"
