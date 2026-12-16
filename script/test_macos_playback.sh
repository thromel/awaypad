#!/bin/bash
# Run after the local arm64 Release build. Test data never leaves the Mac.
set -euo pipefail
cd "$(dirname "$0")/.."
app="${1:-$(cat build/packaged-path)}"
driver="$app/Contents/Resources/vulkan/icd.d/MoltenVK_icd.json"
test -f "$driver"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
packages=(libavcodec libavutil libavformat libplacebo vulkan)
clang++ -std=c++17 -O2 -Wl,-dead_strip -Igui/include -Ilib/include -Ibuild/lib/include \
    -I"$(brew --prefix openssl@3)/include" $(pkg-config --cflags "${packages[@]}") \
    test/macosplayback.cpp gui/src/framediagnostics.cpp build/lib/libchiaki.a build/gui/libplacebo-libav-impl.a \
    $(pkg-config --libs "${packages[@]}") -o "$scratch/playback"
ffmpeg -nostdin -loglevel error -f lavfi -i testsrc2=size=1920x1080:rate=60 \
    -frames:v 600 -c:v hevc_videotoolbox -b:v 20M -bf 0 -f hevc "$scratch/pattern.hevc"
MVK_CONFIG_LOG_LEVEL=1 VK_DRIVER_FILES="$driver" "$scratch/playback" "$scratch/pattern.hevc"
