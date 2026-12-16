#!/bin/bash
# With mkdocs-material installed, build only the fork guide for GitHub Pages.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
scratch="$(mktemp -d "$PWD/build/macos-docs.XXXXXXXX")"
trap 'rm -rf "$scratch"' EXIT
cp -R script/macos-docs/. "$scratch/"
mkdir -p "$scratch/docs/images"
cp docs/macos-native.md "$scratch/docs/index.md"
cp docs/images/chiaking.svg docs/images/chiaking-logo.png "$scratch/docs/images/"
python3 -m mkdocs build --strict -f "$scratch/mkdocs.yml" -d "$PWD/build/macos-docs"
touch build/macos-docs/.nojekyll
