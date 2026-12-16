#!/bin/bash
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# -gt 1 || ( $# == 1 && "$1" != "--decode-only" ) ]]; then exit 2; fi
tmp="$(mktemp -d)"
trap 'rm -f "$tmp"/pattern.{h264,hevc}; rmdir "$tmp"' EXIT
for codec in h264 hevc; do
    ffmpeg -loglevel error -f lavfi -i testsrc2=size=1920x1080:rate=60 -frames:v 1 \
        -c:v "${codec}_videotoolbox" -b:v 20M -f "$codec" "$tmp/pattern.$codec"
done
build/standalone/macos/native-video "$tmp/pattern.h264" "$tmp/pattern.hevc" "$@"
