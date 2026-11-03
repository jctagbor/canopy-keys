#!/bin/bash
# Run AFTER "Build Canopy Keys (Mac).command". Produces dist/Canopy-Keys-<version>-mac.dmg
# (a DMG holding a one-click .pkg that installs the app, AU and VST3). Double-click in Finder.
set -e
cd "$(dirname "$0")"
VERSION="$(tr -d '[:space:]' < VERSION)"
bash packaging/make-mac-installer.sh "$VERSION"
echo ""
echo "Installer ready: $(pwd)/dist/Canopy-Keys-$VERSION-mac.dmg"
open dist 2>/dev/null || true
read -n 1 -s -r -p "Press any key to close."
echo
