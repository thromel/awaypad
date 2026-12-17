#!/bin/bash
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
# Optional argument is a new directory for snapshots of synthetic data.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
if [[ $# == 1 ]]; then mkdir "$1"; elif [[ $# != 0 ]]; then exit 2; fi
flags=(-swift-version 5)
if [[ "${AWAYPAD_STANDALONE:-0}" == 1 ]]; then flags+=(-D AWAYPAD_STANDALONE macos/Profile.swift); fi
xcrun swiftc "${flags[@]}" -parse-as-library gui/mac/*.swift test/macdashboard.swift -o "$tmp/dashboard-test"
"$tmp/dashboard-test" "$@"
