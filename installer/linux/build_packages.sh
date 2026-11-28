#!/bin/bash
# Usage: installer/linux/build_packages.sh <VialLauncher binary> <version> [appimagetool]
# Writes VialLauncher-linux-amd64.deb and, if appimagetool is given, VialLauncher-linux-x86_64.AppImage here.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
binary="$1"; version="$2"; tool="${3:-}"
work="$(mktemp -d)"; chmod 755 "$work"

tree() {  # lay out the files under $1/usr
  install -Dm755 "$binary" "$1/usr/bin/viallauncher"
  install -Dm644 "$here/viallauncher.desktop" "$1/usr/share/applications/viallauncher.desktop"
  install -Dm644 "$here/viallauncher.svg" "$1/usr/share/icons/hicolor/scalable/apps/viallauncher.svg"
  install -Dm644 "$here/../../LICENSE" "$1/usr/share/doc/viallauncher/copyright"
}

tree "$work/deb"
mkdir "$work/deb/DEBIAN"
cat > "$work/deb/DEBIAN/control" <<CONTROL
Package: viallauncher
Version: $version
Architecture: amd64
Maintainer: asanielofficial <https://github.com/asanielofficial>
Section: sound
Priority: optional
Depends: libc6, libstdc++6, libfreetype6, libcurl4 | libcurl4t64, libx11-6, libxext6, libxinerama1, libxrandr2, libxcursor1, tar, pkexec | policykit-1
Description: Install and update VialSynth, VialFX and VialFX-Bundle
CONTROL
dpkg-deb --root-owner-group --build "$work/deb" VialLauncher-linux-amd64.deb

if [ -n "$tool" ]; then
  tree "$work/AppDir"
  cp "$here/viallauncher.desktop" "$here/viallauncher.svg" "$work/AppDir/"
  ln -s usr/bin/viallauncher "$work/AppDir/AppRun"
  ARCH=x86_64 "$tool" --appimage-extract-and-run "$work/AppDir" VialLauncher-linux-x86_64.AppImage
fi
rm -rf "$work"
