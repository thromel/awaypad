#!/bin/bash
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
# Build a local test image only. No mount, installation, signing account or upload.
set -euo pipefail
umask 077
if [[ $# != 2 || "$2" != *.dmg ]]; then
    echo "Usage: $0 path/to/AwayPad.app path/to/AwayPad.dmg" >&2
    exit 2
fi
repo="$(cd "$(dirname "$0")/.." && pwd)"
app="$1"
output="$2"
if [[ -e "$output" || -L "$output" ]]; then
    echo "Choose a new DMG filename. The existing path was left untouched." >&2
    exit 1
fi
name=AwayPad.app
if [[ -x "$app/Contents/MacOS/AwayPad" ]]; then
    name="AwayPad Native.app"
else
    test -x "$app/Contents/MacOS/chiaki"
fi
temp="$(mktemp -d "$(dirname "$output")/.chiaki-dmg.XXXXXXXX")"
trap 'rm -rf "$temp"' EXIT
mkdir "$temp/payload"
copy="$temp/payload/$name"
ditto "$app" "$copy"
python3 -B "$repo/script/inspect_macos_bundle.py" "$copy" > "$temp/inventory.json"
hdiutil create -quiet -fs APFS -format UDZO -volname "AwayPad" -srcfolder "$temp/payload" "$temp/local.dmg"
hdiutil verify -quiet "$temp/local.dmg"
# An exclusive hard link prevents overwriting a file created during compression.
python3 -c 'import os, sys; os.link(sys.argv[1], sys.argv[2])' "$temp/local.dmg" "$output"
echo "Verified local DMG containing the signed app. No notarization or upload performed."
shasum -a 256 "$output"
