#!/bin/bash
# Stage a separate local build. This script never launches or installs an app.
set -euo pipefail
umask 022
repo="$(cd "$(dirname "$0")/.." && pwd)"
build="$repo/build"
src="$build/gui/chiaki.app"
prefix="$(brew --prefix)"
qt="$prefix/opt/qt@6/bin"
steam="$build/third-party/cpp-steam-tools"
test -x "$src/Contents/MacOS/chiaki"
test -x "$qt/macdeployqt"
lipo -verify_arch arm64 "$src/Contents/MacOS/chiaki"
stage="$(mktemp -d "$build/package.XXXXXXXX")"
printf 'Staging in %s\n' "$stage"
app="$stage/AwayPad.app"
contents="$app/Contents"
frameworks="$contents/Frameworks"
resources="$contents/Resources"
ditto "$src" "$app"
# Refuse to package stale build metadata under a new name.
test "$(plutil -extract CFBundleIdentifier raw "$contents/Info.plist")" = com.thromel.AwayPad
test "$(plutil -extract CFBundleDisplayName raw "$contents/Info.plist")" = AwayPad
cmp "$repo/gui/awaypad.icns" "$resources/awaypad.icns"
# Incremental CMake bundles can retain the pre-rename icon. Only clean the
# newly staged copy, leaving both the input bundle and installed apps alone.
if [[ -f "$resources/chiaking.icns" ]]; then
    unlink "$resources/chiaking.icns"
fi
# Homebrew dependencies can require the build host's minor version.
minimum="$(sw_vers -productVersion | cut -d. -f1,2)"
plutil -replace LSMinimumSystemVersion -string "$minimum" "$contents/Info.plist"
plutil -lint "$contents/Info.plist"

# Scan WebEngine imports without leaving generated files in the source tree.
ditto "$repo/gui/src/qml" "$stage/qml"
cp "$repo/scripts/qtwebengine_import.qml" "$stage/qml/"
deploy_qt() {
    "$qt/macdeployqt" "$app" -no-codesign -no-strip -qmldir="$stage/qml" \
        -qmlimport="$("$qt/qtpaths" --query QT_INSTALL_QML)" \
        -libpath="$prefix/lib" -libpath="$steam"
}
deploy_qt
python3 "$repo/script/prepare_moltenvk.py" "$build/deps" "$resources"
deploy_qt

# Include project and source-submodule notices. A redistributable build
# also needs a review of every bundled framework and transitive dependency.
notices="$resources/Licenses"
mkdir -p "$notices"
cp "$repo/COPYING" "$notices/Chiaki.txt"
cp "$repo/AUTHORS.md" "$notices/AUTHORS.txt"
cp "$repo/LICENSES/AGPL-3.0-only-OpenSSL.txt" "$notices/"
cp "$repo/third-party/curl/COPYING" "$notices/curl.txt"
cp "$repo/third-party/nanopb/LICENSE.txt" "$notices/nanopb.txt"
cp "$repo/third-party/jerasure/License.txt" "$notices/jerasure.txt"
cp "$repo/third-party/gf-complete/License.txt" "$notices/gf-complete.txt"
cp "$repo/third-party/cpp-steam-tools/LICENSE" "$notices/cpp-steam-tools.txt"
helper="$frameworks/QtWebEngineCore.framework/Versions/A/Helpers/QtWebEngineProcess.app"
test -x "$helper/Contents/MacOS/QtWebEngineProcess"
test -f "$resources/qml/QtWebEngine/qmldir"
test -f "$contents/PlugIns/platforms/libqcocoa.dylib"
if [[ ! -e "$helper/Contents/Frameworks" && ! -L "$helper/Contents/Frameworks" ]]; then
    ln -s ../../../../../../../Frameworks "$helper/Contents/Frameworks"
fi
test "$helper/Contents/Frameworks" -ef "$frameworks"

# SDL2-compat opens SDL3 at runtime, so it is invisible to macdeployqt.
# @executable_path/libSDL3.dylib is one of its explicit search locations.
cp -L "$prefix/opt/sdl3/lib/libSDL3.dylib" "$contents/MacOS/libSDL3.dylib"
chmod u+w "$contents/MacOS/libSDL3.dylib"
install_name_tool -id @executable_path/libSDL3.dylib "$contents/MacOS/libSDL3.dylib"
for lib in "$prefix/opt/sdl2-compat/lib/libSDL2-2.0.0.dylib" \
           "$prefix/opt/vulkan-loader/lib/libvulkan.1.dylib" "$steam/libcpp-steam-tools.dylib"; do
    [[ -f "$frameworks/$(basename "$lib")" ]] || cp -L "$lib" "$frameworks/"
done
[[ -e "$frameworks/vulkan" ]] || ln -s libvulkan.1.dylib "$frameworks/vulkan"

# Relocate residual Homebrew and build-tree references. Check all ARM64 load
# commands, including those of QML plugins and the embedded WebEngine helper.
python3 - "$contents" "$prefix" "$steam" <<'PY'
import os, re, shutil, subprocess, sys
from pathlib import Path
# /tmp and /var are symlinks on macOS. Compare canonical locations on both sides.
contents, brew, steam = (Path(arg).resolve() for arg in sys.argv[1:])
frameworks = contents / 'Frameworks'
executables = {'chiaki', 'QtWebEngineProcess'}
system = ('/System/', '/usr/lib/')
pending = []
for p in contents.rglob('*'):
    if p.is_symlink():
        if not p.resolve().is_relative_to(contents) or os.path.isabs(os.readlink(p)):
            sys.exit(f'External symlink: {p}')
        continue
    if p.is_dir():
        p.chmod(p.stat().st_mode | 0o700)
    elif p.is_file():
        with p.open('rb') as f:
            if f.read(4) in (b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe', b'\xca\xfe\xba\xbf'):
                pending.append(p)

def load_commands(p):
    info = subprocess.check_output(['otool', '-arch', 'arm64', '-l', str(p)], text=True)
    if "Load command 0" not in info:
        sys.exit(f'Missing ARM64 Mach-O slice: {p}')
    return re.findall(r'^\s*cmd (LC_\w+)\n\s*cmdsize \d+\n\s*(?:name|path) (.+) \(offset \d+\)', info, re.M)

def embedded_path(ref):
    match = re.search(r'([^/]+\.framework/.+)$', ref)
    dest = frameworks / (match.group(1) if match else Path(ref).name)
    if not dest.resolve().is_relative_to(frameworks):
        sys.exit(f'Invalid embedded dependency: {ref}')
    if not dest.is_file():
        if match:
            sys.exit(f'Missing deployed framework: {ref}')
        for candidate in (Path(ref), brew / 'lib' / dest.name, steam / dest.name):
            if candidate.is_absolute() and candidate.is_file():
                shutil.copy2(candidate, dest)
                pending.append(dest)
                break
        else:
            sys.exit(f'Cannot resolve dependency: {ref}')
    return '@executable_path/../Frameworks/' + str(dest.relative_to(frameworks))

for p in pending:
    p.chmod(p.stat().st_mode | 0o600)
    ops = []
    commands = load_commands(p)
    for cmd, ref in commands:
        if cmd == 'LC_ID_DYLIB':
            if ref.startswith('/'):
                ops += ['-id', '@rpath/' + str(p.relative_to(frameworks) if frameworks in p.parents else p.name)]
        elif cmd == 'LC_RPATH':
            if ref.startswith('/') and not ref.startswith(system):
                ops += ['-delete_rpath', ref]
        elif cmd.endswith('_DYLIB') and not ref.startswith(system):
            if ref.startswith('@loader_path/') and (p.parent / ref[13:]).is_file():
                continue
            if ref.startswith('@executable_path/') and (contents / 'MacOS' / ref[17:]).is_file():
                continue
            if ref.startswith('@rpath/') and (frameworks / ref[7:]).is_file():
                continue
            new = embedded_path(ref)
            if ref != new:
                ops += ['-change', ref, new]
    if p.name in executables and ('LC_RPATH', '@executable_path/../Frameworks') not in commands:
        ops += ['-add_rpath', '@executable_path/../Frameworks']
    if ops:
        subprocess.run(['install_name_tool', *ops, str(p)], check=True)
print(f'Checked {len(pending)} ARM64 Mach-O files.')
PY

# Follow scripts/macos-sign.sh in dependency order, using local ad-hoc signing.
sign_local() {
    codesign --force --timestamp=none --sign - "$@"
}
while IFS= read -r -d '' lib; do
    sign_local "$lib"
done < <(find "$contents" -type f \( -name '*.dylib' -o -name '*.so' \) -print0)
sign_local --entitlements "$repo/scripts/macos/QtWebEngineProcess.entitlements" "$helper"
for fw in "$frameworks"/*.framework; do
    sign_local "$fw"
done
sign_local --entitlements "$repo/gui/entitlements.xml" "$app"
codesign --verify --deep --strict --verbose=1 "$app"
printf '%s\n' "$app" > "$stage/packaged-path"
mv -f "$stage/packaged-path" "$build/packaged-path"
printf 'Verified bundle %s\n' "$app"
