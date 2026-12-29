#!/usr/bin/env bash
# Builds the test-only helpers into out/test. Runs inside the KWin container.
set -euo pipefail
cd "$(dirname "$0")/../.."
o=out/test; mkdir -p "$o"
p=pkg/caedes_shell/protocols
[ "$o/clip-owner" -nt tools/test/clip-owner.c ] || clang -O1 -Wall -Wextra -I"$p" -o "$o/clip-owner" tools/test/clip-owner.c "$p/ext-data-control-v1.c" -lwayland-client
[ "$o/window" -nt tools/test/window.c ] && [ "$o/fakekey" -nt tools/test/fakekey.c ] && exit 0
wayland-scanner client-header /usr/share/plasma-wayland-protocols/fake-input.xml "$o/fake-input-client.h"
wayland-scanner private-code /usr/share/plasma-wayland-protocols/fake-input.xml "$o/fake-input-client.c"
clang -O1 -Wall -Wextra -I"$o" -o "$o/fakekey" tools/test/fakekey.c "$o/fake-input-client.c" -lwayland-client -lxkbcommon -lm
clang -std=gnu17 -O1 -Wall -Wextra -I"$p" -o "$o/window" tools/test/window.c "$p/xdg-shell.c" -lwayland-client -lxkbcommon -lm
