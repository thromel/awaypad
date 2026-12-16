#!/bin/bash
# Offline Metal test after the local ARM64 build. No app, window or account.
set -euo pipefail
cd "$(dirname "$0")/.."
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
packages=(libavcodec libavutil libavformat)
clang++ -std=c++17 -fobjc-arc -O2 -Wl,-dead_strip -Igui/include -Ilib/include -Ibuild/lib/include \
    -I"$(brew --prefix openssl@3)/include" $(pkg-config --cflags "${packages[@]}") \
    test/macosmetal.mm gui/src/metalvideo.mm build/lib/libchiaki.a \
    $(pkg-config --libs "${packages[@]}") -framework Foundation -framework Metal \
    -framework CoreVideo -framework CoreMedia -framework CoreGraphics -framework QuartzCore \
    -o "$scratch/metal"
# Pin matrix, transfer and chroma location for the CPU reference. Use the same
# encoded values in the full-range fixture to catch a hard-coded range.
ffmpeg -nostdin -loglevel error -f lavfi -i testsrc2=size=1920x1080:rate=60 \
    -frames:v 600 -c:v hevc_videotoolbox -b:v 20M -bf 0 \
    -bsf:v hevc_metadata=colour_primaries=1:transfer_characteristics=1:matrix_coefficients=1:chroma_sample_loc_type=1:video_full_range_flag=0 \
    -f hevc "$scratch/video.hevc"
ffmpeg -nostdin -loglevel error -i "$scratch/video.hevc" -frames:v 1 -c:v copy \
    -bsf:v hevc_metadata=video_full_range_flag=1 -f hevc "$scratch/full.hevc"
"$scratch/metal" "$scratch/video.hevc" "$scratch/full.hevc"
