#!/bin/bash
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
# Read-only post-image verification. Never launch or copy the mounted app.
set -euo pipefail
umask 077
if [[ $# -lt 1 || $# -gt 2 || ! -f "$1" || "$1" != *.dmg ]]; then
    echo "Usage: $0 path/to/AwayPad.dmg [path/to/source.app]" >&2
    exit 2
fi
repo="$(cd "$(dirname "$0")/.." && pwd)"
image="$(cd "$(dirname "$1")" && pwd -P)/$(basename "$1")"
hdiutil verify -quiet "$image"
work="$(mktemp -d "${TMPDIR:-/tmp}/chiaki-image.XXXXXXXX")"
work="$(cd "$work" && pwd -P)"
volume="$work/volume"
mkdir "$volume"
cleanup() {
    # Do not recurse into a volume if unmounting fails.
    if python3 -c 'import os,sys; sys.exit(not os.path.ismount(sys.argv[1]))' "$volume"; then
        if ! hdiutil detach -quiet "$volume"; then
            echo "Could not detach the test volume at $volume" >&2
            exit 1
        fi
    fi
    rm -f "$work/source.json" "$work/mounted.json"
    [[ ! -d "$volume" ]] || rmdir "$volume"
    rmdir "$work"
}
trap cleanup EXIT
trap 'exit 1' INT TERM HUP
hdiutil attach -quiet -readonly -nobrowse -noautoopen -mountpoint "$volume" "$image"
python3 - "$volume" <<'PY'
import os, sys
path = sys.argv[1]
if not os.path.ismount(path) or not os.statvfs(path).f_flag & os.ST_RDONLY:
    sys.exit("Expected a private read-only mount")
PY
app="$volume/AwayPad.app"
if [[ -d "$volume/AwayPad Native.app" ]]; then
    [[ ! -e "$app" ]] || { echo "Ambiguous image" >&2; exit 1; }
    app="$volume/AwayPad Native.app"
fi
[[ -d "$app" && ! -L "$app" ]] || { echo "Local app missing in image" >&2; exit 1; }
python3 -B "$repo/script/inspect_macos_bundle.py" "$app" > "$work/mounted.json"
if [[ $# == 2 ]]; then
    python3 -B "$repo/script/inspect_macos_bundle.py" "$2" > "$work/source.json"
    cmp "$work/source.json" "$work/mounted.json"
    cmp "$2/Contents/Info.plist" "$app/Contents/Info.plist"
    cmp "$2/Contents/_CodeSignature/CodeResources" "$app/Contents/_CodeSignature/CodeResources"
    echo "Embedded code, metadata and resource seals match the supplied app."
fi
echo "Checked the signed app inside the read-only DMG without launching it."
