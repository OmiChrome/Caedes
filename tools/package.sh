#!/usr/bin/env bash
# Builds the Arch package from the working tree into dist/, installs it in the container, checks what
# it put where, and starts it in KWin. Run on the host.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
version=$(sed -n 's/^pkgver=//p' packaging/PKGBUILD)
work=out/package; rm -rf "$work"; mkdir -p "$work" dist
cp packaging/PKGBUILD packaging/caedes.install "$work/"
# Every commit makes a higher release number, so pacman can tell two builds apart.
sed -i "s/^pkgrel=.*/pkgrel=$(git rev-list --count HEAD)/" "$work/PKGBUILD"
tools/kwin.sh --shell tools/protocols.sh
# Tracked and new files, never ignored ones. Deleted files are still listed, so skip what is gone.
git ls-files -co --exclude-standard -z | while IFS= read -r -d '' f; do [ -e "$f" ] && printf '%s\0' "$f"; done \
  | tar --null -T - --transform "s,^,caedes-$version/," -czf "$work/caedes-$version.tar.gz"
tools/kwin.sh --shell bash -c '
set -euo pipefail
useradd -m build; cp -r '"$work"' /tmp/p; chown -R build /tmp/p
su build -c "cd /tmp/p && PATH=$PATH PKGDEST=/tmp/p makepkg -f --noconfirm" >/tmp/p/log 2>&1 || { tail -40 /tmp/p/log; exit 1; }
rm -f dist/caedes-*.pkg.tar.zst; cp /tmp/p/caedes-*.pkg.tar.zst dist/
pacman -U --noconfirm dist/caedes-*.pkg.tar.zst >/dev/null
pacman -Ql caedes
pacman -Ql caedes | grep -vE " /usr/(|bin/|lib/|share/)" && { echo "FAIL: files outside /usr"; exit 1; }
size=$(pacman -Qi caedes | sed -n "s/^Installed Size *: //p"); echo "installed size: $size"
bytes=$(LC_ALL=C pacman -Ql caedes | cut -d" " -f2 | while read -r f; do [ -f "$f" ] && stat -c %s "$f"; done | awk "{s+=\$1} END{print s}")
[ "$bytes" -le 10000000 ] || { echo "FAIL: over 10 MB installed"; exit 1; }
systemd-analyze verify --user /usr/lib/systemd/user/caedes.service 2>&1 | grep -i caedes.service && { echo "FAIL: service file"; exit 1; }
[ -z "$(find /etc/systemd/user /usr/lib/systemd/user -name "caedes.service" -type l)" ] || { echo "FAIL: service enabled by default"; exit 1; }
CAEDES=/usr/bin/caedes tools/kwin-session.sh tests/kwin/panel.sh
pacman -R --noconfirm caedes >/dev/null; [ ! -e /usr/bin/caedes ] || { echo "FAIL: not removed"; exit 1; }
echo "ok package"'
ls -l dist/
