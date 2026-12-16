#!/bin/bash
# With mkdocs-material installed, build only the fork guide for GitHub Pages.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
scratch="$(mktemp -d "$PWD/build/macos-docs.XXXXXXXX")"
trap 'rm -rf "$scratch"' EXIT
cp -R script/macos-docs/. "$scratch/"
mkdir -p "$scratch/docs/images" "$scratch/docs/source"
# Keep the source guides usable in Git and stage every linked page for MkDocs.
cp docs/macos-native.md "$scratch/docs/index.md"
cp docs/macos-{reorder-replay,notices}.md "$scratch/docs/"
sed 's|(macos-native.md#|(index.md#|g' docs/macos-frame-study.md > "$scratch/docs/macos-frame-study.md"
# Ship the referenced license texts and scripts as inert, readable copies.
for file in COPYING LICENSES/AGPL-3.0-only-OpenSSL.txt script/prepare_moltenvk.py scripts/macos-sign.sh; do
    name="$(basename "$file" .txt)"
    cat "$file" > "$scratch/docs/source/$name.txt"
done
sed -e 's|(../COPYING)|(source/COPYING.txt)|g' \
    -e 's|(../LICENSES/|(source/|g' \
    -e 's|(../script/prepare_moltenvk.py)|(source/prepare_moltenvk.py.txt)|g' \
    -e 's|(../scripts/macos-sign.sh)|(source/macos-sign.sh.txt)|g' \
    docs/macos-packaging.md > "$scratch/docs/macos-packaging.md"
cp docs/images/chiaking.svg docs/images/chiaking-logo.png "$scratch/docs/images/"
python3 -m mkdocs build --strict -f "$scratch/mkdocs.yml" -d "$PWD/build/macos-docs"
touch build/macos-docs/.nojekyll
