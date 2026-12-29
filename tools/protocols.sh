#!/usr/bin/env bash
# Generates the Wayland protocol code into pkg/*/protocols, which git ignores. Run it before building,
# where wayland-protocols, wlr-protocols and plasma-wayland-protocols are installed.
set -euo pipefail
cd "$(dirname "$0")/.."
make() { # FOLDER XML...
  local out=pkg/$1/protocols xml name; shift; mkdir -p "$out"
  for xml in "$@"; do
    name=$(basename "$xml" .xml)
    wayland-scanner client-header "/usr/share/$xml" "$out/$name.h"
    wayland-scanner private-code "/usr/share/$xml" "$out/$name.c"
  done
}
w=wayland-protocols
make caedes_shell $w/stable/{xdg-shell/xdg-shell,viewporter/viewporter,presentation-time/presentation-time,tablet/tablet-v2}.xml \
  $w/staging/{cursor-shape/cursor-shape-v1,ext-background-effect/ext-background-effect-v1,ext-data-control/ext-data-control-v1,fractional-scale/fractional-scale-v1,single-pixel-buffer/single-pixel-buffer-v1,xdg-activation/xdg-activation-v1}.xml \
  $w/unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml \
  wlr-protocols/unstable/wlr-layer-shell-unstable-v1.xml plasma-wayland-protocols/fake-input.xml
make caedes_desktop plasma-wayland-protocols/plasma-window-management.xml
