#!/usr/bin/env bash
# Prepares a fresh Ubuntu or Arch machine to build Caedes. Run it as root.
# It always installs the newest Blood. Run it again to update.
set -e

# 1. System packages
if command -v pacman; then
  pacman -Syu --noconfirm --needed clang lld git curl pkgconf file
  pacman -S --noconfirm --needed wayland libxkbcommon freetype2 harfbuzz fontconfig libpng systemd-libs librsvg
  pacman -S --noconfirm --needed wayland-protocols wlr-protocols plasma-wayland-protocols
else
  export DEBIAN_FRONTEND=noninteractive
  apt-get update
  apt-get install -y clang-19 lld-19 git curl pkg-config file
  apt-get install -y libwayland-dev libxkbcommon-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev
  apt-get install -y libpng-dev libsystemd-dev librsvg2-2 fonts-dejavu-core fonts-noto-color-emoji patchelf
  ln -sf /usr/bin/clang-19 /usr/local/bin/clang
fi

# 2. The newest Blood
DOWNLOAD=https://github.com/anomalyco/blood/releases/latest/download
mkdir -p /tmp/blood-download
cd /tmp/blood-download
curl -fsSL -o SHA256SUMS.txt $DOWNLOAD/SHA256SUMS.txt
FILE=$(grep -o "blood-.*-linux-x86_64.tar.gz" SHA256SUMS.txt)
curl -fsSL -o $FILE $DOWNLOAD/$FILE
sha256sum --check --ignore-missing SHA256SUMS.txt
rm -rf /opt/blood
mkdir -p /opt/blood
tar -xzf $FILE -C /opt/blood
ln -sf /opt/blood/blood /usr/local/bin/blood

# 3. Source code to read while working. Nothing here is built or shipped.
rm -rf /opt/ref
mkdir -p /opt/ref
git clone --quiet --depth 1 https://github.com/anomalyco/blood /opt/ref/blood
git clone --quiet --depth 1 https://github.com/vicinaehq/vicinae /opt/ref/vicinae

# 4. Show what was installed
blood --version
clang --version
