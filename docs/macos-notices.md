# Audit AwayPad’s dependency notices

Run this from the checkout used to [build the app](macos-packaging.md) while its build outputs, pinned MoltenVK archive and Homebrew packages are still available. The collector works offline and leaves the signed app untouched.

```sh
app="$(cat build/packaged-path)"
work="$(mktemp -d)"
out="$work/notices"
python3 -B script/collect_macos_notices.py "$app" "$out" &&
  (cd "$out" && shasum -a 256 -c SHA256SUMS && cat REVIEW.md)
```

Choose a new output directory outside Git and app bundles. Its parent must exist. Add `--cellar PATH` if the Cellar is outside `/opt/homebrew/Cellar`. The output is private to the current user.

- **REVIEW.md** lists unresolved matches, missing notices and follow-up checks. A successful run can still have open findings.
- **manifest.json** records relative file paths, source and installed SHA-256 hashes, hashed ARM64 linker UUIDs and library versions. The collector checks the bundle signature and dependencies, then requires a unique local input with a matching UUID and, where available, both dylib versions. Signing and relocation can change file hashes. A matching UUID helps identify the build. Compare hashes to verify exact bytes.
- **notices/** contains unmodified text from matching packages, the installed bundle and corresponding project or pinned archive files. The collector scans package roots and common documentation and license directories. Formula-level SPDX expressions come from matching local Homebrew records and are tracked separately from the texts.
- **SHA256SUMS** covers the report, manifest and copied files. Keep a trusted copy of the sums to compare later.

On the build tested before the AwayPad rename, all 237 ARM64 binaries matched local inputs. All eight installed notices matched their references. Of 55 matched Homebrew packages, 42 supplied notice files and 13 Qt packages supplied only SPDX metadata. Obtain the exact module notices, review Chromium third-party credits and locate FreeType’s referenced `FTL.TXT`. Review static code, assets, codec terms and corresponding source before distributing binaries. Repeat this check on each release candidate.
