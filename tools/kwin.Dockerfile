# Arch with the real Plasma 6 KWin, used to test KDE behaviour with no GPU or screen.
FROM archlinux:base-devel
COPY ca.crt /etc/ssl/certs/ca-certificates.crt
RUN pacman -Syu --noconfirm --needed kwin libkscreen dbus clang lld git jq python wayland libxkbcommon \
      freetype2 harfbuzz fontconfig ttf-dejavu noto-fonts-emoji systemd-libs sqlite \
      wl-clipboard wayland-utils imagemagick xdg-utils breeze-icons \
      wayland-protocols wlr-protocols plasma-wayland-protocols python-gobject noto-fonts librsvg \
 && setcap -r /usr/bin/kwin_wayland && pacman -Scc --noconfirm
# KWin paints nothing without a GPU. Sway can, in software: it is here for pictures and latency only.
RUN pacman -S --noconfirm --needed sway grim wtype hicolor-icon-theme && setcap -r /usr/bin/sway && pacman -Scc --noconfirm
ENV BLOOD_CC=clang PATH=/opt/blood:/usr/local/sbin:/usr/local/bin:/usr/bin
WORKDIR /w
