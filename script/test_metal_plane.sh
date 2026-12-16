#!/bin/bash
# Exercise a real Metal layer on an unshown Qt window, without a PSN session.
set -euo pipefail
cd "$(dirname "$0")/.."
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
packages=(Qt6Core Qt6Gui libavutil)
clang++ -std=c++17 -fobjc-arc -O2 -Igui/include \
    $(pkg-config --cflags "${packages[@]}") \
    test/metalplane.mm gui/src/metalvideo.mm gui/src/macvideoplane.mm gui/src/framediagnostics.cpp \
    $(pkg-config --libs "${packages[@]}") -Wl,-rpath,"$(pkg-config --variable=libdir Qt6Core)" \
    -framework AppKit -framework CoreGraphics -framework CoreVideo -framework Metal -framework QuartzCore \
    -o "$scratch/metalplane"
"$scratch/metalplane"
