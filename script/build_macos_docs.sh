#!/bin/bash
# Stage only AwayPad's Mac guide and its linked resources for GitHub Pages.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
scratch="$(mktemp -d "$PWD/build/macos-docs.XXXXXXXX")"
trap 'rm -rf "$scratch"' EXIT
cp -R script/macos-docs/. "$scratch/"
mkdir -p "$scratch/docs/images" "$scratch/docs/source"

# GitHub reads the originals in docs/. The landing page and Mac guides share one site.
for page in macos-{swiftui,native,frame-study,reorder-replay,packaging,notices}.md; do
    sed -e 's|(../COPYING)|(source/COPYING.txt)|g' \
        -e 's|(../AUTHORS.md)|(source/AUTHORS.md.txt)|g' \
        -e 's|(../LICENSES/|(source/|g' \
        -e 's|(../script/prepare_moltenvk.py)|(source/prepare_moltenvk.py.txt)|g' \
        -e 's|(../scripts/macos-sign.sh)|(source/macos-sign.sh.txt)|g' \
        "docs/$page" > "$scratch/docs/$page"
done
# Ship the referenced license texts and scripts as inert, readable copies.
for file in COPYING AUTHORS.md LICENSES/AGPL-3.0-only-OpenSSL.txt script/prepare_moltenvk.py scripts/macos-sign.sh; do
    name="$(basename "$file" .txt)"
    cat "$file" > "$scratch/docs/source/$name.txt"
done
cp docs/images/awaypad.{svg,png} "$scratch/docs/images/"
python3 -m mkdocs build --strict -f "$scratch/mkdocs.yml" -d "$PWD/build/macos-docs"
touch build/macos-docs/.nojekyll
