#!/bin/bash
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# -gt 1 || ( $# == 1 && "$1" != "--decode-only" && "$1" != "--burst" && "$1" != "--steady" && "$1" != "--periodic" ) ]]; then exit 2; fi
tmp="$(mktemp -d)"
trap 'rm -f "$tmp"/pattern.{h264,hevc}; rmdir "$tmp"' EXIT
case "${1:-}" in
    --periodic) count=3600 ;;
    --steady) count=1200 ;;
    --burst) count=360 ;;
    *) count=1 ;;
esac
if [[ $count == 1 ]]; then
    ffmpeg -nostdin -loglevel error -f lavfi -i testsrc2=size=1920x1080:rate=60 -frames:v 1 \
        -c:v h264_videotoolbox -b:v 20M -f h264 "$tmp/pattern.h264"
fi
ffmpeg -nostdin -loglevel error -f lavfi -i testsrc2=size=1920x1080:rate=60 -frames:v "$count" \
    -c:v hevc_videotoolbox -bf 0 -b:v 20M -bsf:v hevc_metadata=aud=insert -f hevc "$tmp/pattern.hevc"
build/standalone/macos/native-video "$tmp/pattern.h264" "$tmp/pattern.hevc" "$@"
