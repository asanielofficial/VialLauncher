#!/bin/bash
# Usage: installer/macos/build_pkg.sh <VialLauncher.app> <version>   (writes VialLauncher-macos.pkg here)
set -euo pipefail
work="$(mktemp -d)"
mkdir "$work/root"
ditto "$1" "$work/root/VialLauncher.app"
# Without this the installer may "relocate" onto another copy of the app instead of /Applications.
pkgbuild --analyze --root "$work/root" "$work/components.plist"
plutil -replace 0.BundleIsRelocatable -bool NO "$work/components.plist"
pkgbuild --root "$work/root" --component-plist "$work/components.plist" --identifier com.vialfx.viallauncher \
  --version "$2" --install-location /Applications VialLauncher-macos.pkg
rm -rf "$work"
