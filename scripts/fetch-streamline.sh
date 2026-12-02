#!/usr/bin/env bash
# Fetches the NVIDIA Streamline SDK files the mod needs into dependencies/streamline:
#   include/ and lib/ are committed (MIT), bin/ (the runtime DLLs, ~120 MB) is downloaded here and gitignored.
# Usage: scripts/fetch-streamline.sh [path to an already downloaded streamline-sdk-v<version>.zip]
set -euo pipefail

VERSION=2.14.16
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="$ROOT/dependencies/streamline"
ZIP="${1:-}"

[ -f "$DEST/bin/sl.interposer.dll" ] && [ -f "$DEST/include/sl.h" ] && { echo "Streamline $VERSION already present"; exit 0; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

if [ -z "$ZIP" ]; then
    ZIP="$TMP/sdk.zip"
    curl -fL -o "$ZIP" "https://github.com/NVIDIA-RTX/Streamline/releases/download/v$VERSION/streamline-sdk-v$VERSION.zip"
fi

# Only what DLSS SR, Ray Reconstruction, Frame Generation and Reflex need.
bsdtar -xf "$ZIP" -C "$TMP" include lib/x64/sl.interposer.lib license.txt \
    bin/x64/sl.interposer.dll bin/x64/sl.common.dll bin/x64/sl.dlss.dll bin/x64/sl.dlss_d.dll bin/x64/sl.dlss_g.dll \
    bin/x64/sl.reflex.dll bin/x64/sl.pcl.dll bin/x64/nvngx_dlss.dll bin/x64/nvngx_dlssd.dll bin/x64/nvngx_dlssg.dll \
    bin/x64/nvngx_dlss.license.txt bin/x64/reflex.license.txt

mkdir -p "$DEST/lib/x64" "$DEST/bin"
rm -rf "$DEST/include"
cp -r "$TMP/include" "$DEST/include"
cp "$TMP/lib/x64/sl.interposer.lib" "$DEST/lib/x64/"
cp "$TMP/license.txt" "$DEST/"
cp "$TMP"/bin/x64/* "$DEST/bin/"
echo "Streamline $VERSION ready in $DEST"
