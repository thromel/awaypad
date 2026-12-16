#!/bin/bash
# Run from any directory. Pass a study directory or a local, already-filtered
# timing trace with "<seconds> visible 0|1" and "<seconds> pace
# <arrival_us> <due_us> <release_us> <queue_depth> <exposed>" records.
# Aggregate counts cover four paired refresh phases. No network or PSN.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
scratch="$(mktemp -d)"
trap 'rm -f "$scratch/replay" "$scratch/arrivals"; rmdir "$scratch"' EXIT
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -I"$root/gui/include" \
    "$root/test/pacingreplay.cpp" -o "$scratch/replay"
if [[ $# == 1 && -d "$1" ]]; then
    python3 "$root/script/analyze_frame_study.py" --replay "$1" > "$scratch/arrivals"
    set -- "$scratch/arrivals"
fi
"$scratch/replay" "$@"
