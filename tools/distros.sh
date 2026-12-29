#!/usr/bin/env bash
# Opens the panel of dist/Caedes-x86_64.AppImage on other distributions, in headless Sway, all side by side.
# Pictures go to out/distros. Usage: tools/distros.sh [IMAGE...]
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
[ $# -gt 0 ] || set -- ubuntu:24.04 debian:13 fedora:latest opensuse/tumbleweed:latest
mkdir -p out/distros
one() {
  local base=$1 name ctx image; name=$(tr ':/' '--' <<<"$base"); ctx=$(mktemp -d)
  cp /etc/ssl/certs/ca-certificates.crt "$ctx/ca.crt"
  cat >"$ctx/Dockerfile" <<D
FROM $base
COPY ca.crt /tmp/ca.crt
RUN set -e; for f in /etc/ssl/certs/ca-certificates.crt /etc/pki/tls/certs/ca-bundle.crt /etc/ssl/ca-bundle.pem; do mkdir -p "\$(dirname \$f)"; cp --remove-destination /tmp/ca.crt \$f; done; \\
 if command -v apt-get; then apt-get update -q && DEBIAN_FRONTEND=noninteractive apt-get install -qy --no-install-recommends sway grim wtype dbus fonts-noto-core procps; \\
 elif command -v dnf; then dnf install -qy sway grim wtype dbus-daemon google-noto-sans-fonts procps-ng libcap; \\
 else zypper -nq install --no-recommends sway grim wtype dbus-1-daemon google-noto-sans-fonts procps tar gzip; fi; \\
 ! command -v setcap || setcap -r /usr/bin/sway || true
D
  image=caedes-distro-$name:$(sha256sum "$ctx/Dockerfile" | cut -c1-12)
  docker image inspect "$image" >/dev/null 2>&1 || docker build -q --network host --build-arg HTTP_PROXY --build-arg HTTPS_PROXY \
    --build-arg http_proxy --build-arg https_proxy -t "$image" "$ctx" >"out/distros/$name.build" 2>&1 || { echo "FAIL $base: no image, see out/distros/$name.build"; return 1; }
  timeout 100 docker run --rm --network none -v "$PWD:/w:ro" -v "$PWD/out/distros:/o" -w /w -e NAME="$name" "$image" tools/sway-session.sh bash -c '
    export HOME; HOME=$(mktemp -d); mkdir -p $HOME/.local/share/applications; cd $HOME
    printf "[Desktop Entry]\nType=Application\nName=Sample Editor\nExec=true\n" >$HOME/.local/share/applications/sample.desktop
    /w/dist/Caedes-x86_64.AppImage --appimage-extract >/dev/null; app=$HOME/squashfs-root/AppRun
    $app serve & for i in $(seq 100); do $app state >/dev/null 2>&1 && break; sleep 0.05; done
    # wtype brings its own keyboard. As on a real desktop, that is there before the panel and stays while it is up.
    wtype -s 1500 sample -s 3000 & sleep 0.5; $app show; sleep 2; $app state | tee /tmp/state; sleep 0.3; grim /o/$NAME.png; $app quit; wait
    grep -qx shown=1 /tmp/state && grep -qx query=sample /tmp/state && grep -qx item=app:sample.desktop /tmp/state' >"out/distros/$name.log" 2>&1 || { tail -30 "out/distros/$name.log"; echo "FAIL $base"; return 1; }
  echo "ok $base"
}
pids=(); bad=0
for i in "$@"; do one "$i" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || bad=1; done
[ $bad = 0 ] && echo "ok distros"
