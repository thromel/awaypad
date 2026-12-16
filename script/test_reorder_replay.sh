#!/bin/bash
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
# Rebuild from local sources, independently of the application build.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
scratch="$(mktemp -d)"
trap 'if [[ -f "$scratch/replay" ]]; then unlink "$scratch/replay"; fi; rmdir "$scratch"' EXIT
(
    cd "$root"
    "${CC:-cc}" -std=gnu11 -O2 -pthread -Ilib/include \
        -Ithird-party/jerasure/include -Ithird-party/gf-complete/include \
        test/reorderreplay.c lib/src/{reorderqueue,frameprocessor,fec,log,packetstats,thread,time}.c \
        third-party/jerasure/src/{galois,jerasure,reed_sol,cauchy,liberation}.c \
        third-party/gf-complete/src/{gf,gf_wgen,gf_w4,gf_w8,gf_w16,gf_w32,gf_w64,gf_w128,gf_rand,gf_general,gf_cpu}.c \
        -o "$scratch/replay"
)
"$scratch/replay" "$@"
