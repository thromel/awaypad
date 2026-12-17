#!/bin/bash
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
# Exercise only a locally built, trusted app. No launch of the installed copy.
set -euo pipefail
umask 077
if [[ $# != 2 || ! -d "$1" || ! -d "$2" ]]; then
    echo "Usage: $0 candidate.app previous-native.app" >&2
    exit 2
fi
repo="$(cd "$(dirname "$0")/.." && pwd)"
test_app="$1"
old_app="$2"
for app in "$test_app" "$old_app"; do
    codesign --verify --strict --deep "$app"
    [[ "$(plutil -extract CFBundleIdentifier raw -o - "$app/Contents/Info.plist")" == com.thromel.AwayPad.Native ]]
done
work="$(mktemp -d "${TMPDIR:-/tmp}/AwayPad.install.XXXXXXXX")"
trap 'rm -rf "$work"' EXIT
mkdir "$work/Applications" "$work/Home"
destination="$work/Applications/AwayPad Native.app"
python3 -B "$repo/script/inspect_macos_bundle.py" "$test_app" > "$work/reference.json"
check_install() {
    python3 -B "$repo/script/inspect_macos_bundle.py" "$destination" > "$work/install.json"
    cmp "$work/reference.json" "$work/install.json"
    cmp "$test_app/Contents/_CodeSignature/CodeResources" "$destination/Contents/_CodeSignature/CodeResources"
    env -i HOME="$work/Home" CFFIXED_USER_HOME="$work/Home" PATH=/usr/bin:/bin \
        "$destination/Contents/MacOS/AwayPad" --self-test
}
ditto "$test_app" "$destination"
check_install
mv "$destination" "$work/Fresh.app"
ditto "$old_app" "$destination"
# Replace the entire bundle so obsolete libraries cannot survive the update.
ditto "$test_app" "$work/Staged.app"
mv "$destination" "$work/Previous.app"
mv "$work/Staged.app" "$destination"
check_install
mv "$destination" "$work/Updated.app"
mv "$work/Previous.app" "$destination"
codesign --verify --deep --strict "$destination"
cmp "$old_app/Contents/MacOS/AwayPad" "$destination/Contents/MacOS/AwayPad"
echo "Temporary fresh install, replacement and rollback passed."
