#!/bin/bash
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
# Exercise a relocated copy with no user profile, discovery or PSN session.
set -euo pipefail
umask 077
repo="$(cd "$(dirname "$0")/.." && pwd)"
source_app="${1:-$(cat "$repo/build/packaged-path")}"
[[ -d "$source_app" && -x "$source_app/Contents/MacOS/chiaki" ]] || {
    echo "Expected a packaged Chiaki app" >&2
    exit 1
}
temp="$(mktemp -d "${TMPDIR:-/tmp}/chiaki-install.XXXXXXXX")"
trap 'rm -rf "$temp"' EXIT
# Give Launch Services a canonical path even when TMPDIR starts with /var.
temp="$(cd "$temp" && pwd -P)"
app="$temp/Test Applications/Chiaki Local.app"
mkdir -p "$temp/Test Applications" "$temp/home" "$temp/tmp"
ditto "$source_app" "$app"
python3 -B "$repo/script/inspect_macos_bundle.py" "$app" > "$temp/inventory.json"
# A normal launch can wake the console. --help exits before constructing
# Settings and before PSN, audio playback or the main window can be started.
env -i PATH=/usr/bin:/bin:/usr/sbin:/sbin HOME="$temp/home" CFFIXED_USER_HOME="$temp/home" \
    TMPDIR="$temp/tmp/" CHIAKI_NO_FILE_LOG=1 "$app/Contents/MacOS/chiaki" --help > "$temp/help"
grep -q -- '--input-preview' "$temp/help"
grep -q -- '--laptop-settings' "$temp/help"
echo "Relocated app launched offline and reported both laptop modes."
