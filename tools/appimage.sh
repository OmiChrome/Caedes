#!/usr/bin/env bash
# Builds dist/Caedes-x86_64.AppImage. Run it on Ubuntu 24.04 after tools/setup.sh:
# a program built on Arch needs a newer glibc than most distributions have.
set -e
cd "$(git rev-parse --show-toplevel)"

# 1. Build the program
BLOOD_CC=clang blood build cae.app.main --release --opt z --lto full -o out/caedes-appimage

# 2. Put the files in place
APP=out/Caedes.AppDir
rm -rf out/Caedes.AppDir
mkdir -p $APP/usr/bin $APP/usr/lib dist
cp out/caedes-appimage $APP/usr/bin/caedes
cp packaging/caedes.desktop $APP/caedes.desktop
cp packaging/caedes.svg $APP/caedes.svg
cp NOTICE LICENSE $APP/

# 3. Add the libraries that not every distribution has. The others come with any Wayland desktop.
LIBS=/lib/x86_64-linux-gnu
cp -L $LIBS/libpng16.so.16 $APP/usr/lib/
cp -L $LIBS/libsystemd.so.0 $APP/usr/lib/
cp -L $LIBS/libcap.so.2 $APP/usr/lib/
cp -L $LIBS/libgcrypt.so.20 $APP/usr/lib/
cp -L $LIBS/libgpg-error.so.0 $APP/usr/lib/
cp -L $LIBS/liblz4.so.1 $APP/usr/lib/
cp -L $LIBS/liblzma.so.5 $APP/usr/lib/
cp -L $LIBS/libzstd.so.1 $APP/usr/lib/

# 4. Tell the program where they are. Never use LD_LIBRARY_PATH for this: every
#    application started from Caedes would inherit it.
patchelf --force-rpath --set-rpath '$ORIGIN/../lib' $APP/usr/bin/caedes
ln -s usr/bin/caedes $APP/AppRun

# 5. Pack it
curl -fsSL -o out/appimagetool https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage
curl -fsSL -o out/appimage-runtime https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64
chmod +x out/appimagetool
ARCH=x86_64 out/appimagetool --appimage-extract-and-run --runtime-file out/appimage-runtime $APP dist/Caedes-x86_64.AppImage
ls -l dist/Caedes-x86_64.AppImage
