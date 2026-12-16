# Package AwayPad for Apple Silicon

This page covers the classic preview package. The [standalone Mac client](macos-swiftui.md) has a separate build without Qt or Vulkan.

Build a locally signed ARM64 copy of `AwayPad.app` and an optional disk image. The commands below leave your installed apps in place and keep PSN disconnected. A normal launch uses your existing chiaki-ng profile and may wake your console.

## Prepare a fresh checkout

Use a native Apple Silicon shell, Xcode Command Line Tools, Homebrew and Python 3.10 or newer. Run the following from the checkout root. Use the same source revision and its recorded submodule commits when comparing builds.

```sh
git submodule update --init --recursive
brew install cmake ninja pkgconf python qt@6 qtwebengine ffmpeg opus openssl@3 \
  nasm protobuf@29 speexdsp libplacebo json-c miniupnpc libevent \
  sdl2-compat sdl3 vulkan-headers vulkan-loader
./script/build_and_run.sh --classic --build-only
app="$(cat build/packaged-path)"
```

The script uses a build-local virtual environment, OpenSSL 3, protobuf 29, the bundled curl and the project’s UPnP-disabled build option. It compiles Release and runs CTest before staging in a new subdirectory of `build/`. Set `CMAKE_BUILD_PARALLEL_LEVEL` to lower the default ten compile jobs. The launch modes without `--build-only` can connect to PSN. They refuse to interrupt another running `chiaki` process, including AwayPad and chiaki-ng.

For a repeatable test record the source and submodule revisions, macOS and SDK versions, Homebrew versions and compiler flags. Homebrew formulas can change. This recipe does not guarantee byte-for-byte identical binaries. The bundle’s minimum macOS version is the major and minor version of the build host. Test separately on each target OS.

## Select MoltenVK

The default input is the standard [Khronos MoltenVK v1.4.2 release](https://github.com/KhronosGroup/MoltenVK/releases/tag/v1.4.2) used by the existing ARM64 CI workflow. The helper downloads `MoltenVK-macos.tar` over HTTPS to `build/deps/` on the first build and checks the [release asset SHA-256](https://api.github.com/repos/KhronosGroup/MoltenVK/releases/tags/v1.4.2) on every use. It extracts only the library, ICD manifest and license. It validates the adjacent library path, ARM64 slice, signature integrity and Vulkan loader entry points before and after thinning. The digest in [prepare_moltenvk.py](../script/prepare_moltenvk.py) pins the artifact. An ad-hoc signature by itself does not identify its publisher.

For an offline driver input, set one of the following before building.

- **Pinned archive** — Set `CHIAKI_MOLTENVK_ARCHIVE` to the downloaded standard macOS tar file. The same digest check applies. If a cached file fails verification, move it aside and retry with a fresh copy.
- **Trusted local override** — Set `CHIAKI_MOLTENVK_DIR` to a directory containing a signed `libMoltenVK.dylib` and an adjacent `MoltenVK_icd.json`. This override validates format and signature integrity but cannot verify archive provenance. Supply its corresponding license and record the origin separately.

## Verify a relocated copy

```sh
./script/test_macos_install.sh "$app"
python3 -B ./script/inspect_macos_bundle.py "$app" > "$(dirname "$app")/runtime-inventory.json"
./script/test_macos_playback.sh "$app"
./script/test_macos_metal.sh
./script/test_metal_plane.sh
```

The install check copies the app into a fresh temporary directory with spaces, verifies the bundle and runs only `--help` with a temporary home and a minimal environment. It never opens the main window. The inventory contains relative Mach-O paths, file digests and embedded library references. It checks symlinks, the WebEngine helper, the Vulkan loader, SDL, the Cocoa and QML plug-ins, and ARM64 load commands. It cannot discover every dynamically chosen plug-in or identify the license of static code. The graphics tests require a logged-in macOS desktop.

## Make a local disk image

```sh
image="$(dirname "$app")/AwayPad.dmg"
./script/package_macos_dmg.sh "$app" "$image"
./script/test_macos_dmg.sh "$image" "$app"
```

The packaging script verifies a second copy named **AwayPad.app**, creates a compressed APFS image, runs `hdiutil verify` and prints its SHA-256. It refuses to replace an existing output. The app is signed locally. The disk image itself is unsigned and intended for local testing only.

The test script mounts the image read-only at a temporary private path, verifies the embedded app signature and dependencies, compares its code inventory, metadata and resource seal with the source app and detaches the volume. It does not launch anything inside the image. Supply the exact app used to create the image, after any signing. Omit the second argument to skip comparison with a source app.

For a manual check, copy the app to a new empty directory under your home folder and run `"/path/to/AwayPad.app/Contents/MacOS/chiaki" --input-preview` to open the offline controls window. Keep your installed copy and preferences in place. Remove only the new app and disk image to undo the local test.

## Before sharing a binary

The local dependency inventory is a starting point for a release review. Keep the exact source, patches, build scripts, configuration options and third-party notices for the release artifact.

| Component | Review before distribution |
| --- | --- |
| AwayPad, chiaki-ng, Chiaki, OpenSSL and vendored source | Check [COPYING](../COPYING), the [OpenSSL permission and source terms](../LICENSES/AGPL-3.0-only-OpenSSL.txt), curl, nanopb, Jerasure, GF-Complete and cpp-steam-tools. The script copies the project and vendored notices to `Contents/Resources/Licenses`. |
| Qt, Qt WebEngine and Chromium | Review the [Qt deployment guide](https://doc.qt.io/qt-6/macos-deployment.html), [WebEngine licensing and third-party notices](https://doc.qt.io/qt-6/qtwebengine-licensing.html), all shipped modules and helper entitlements. |
| FFmpeg, codecs and libplacebo | Record the formula versions and `ffmpeg -buildconf`. Review the exact [FFmpeg configuration and license](https://ffmpeg.org/legal.html), codec libraries and applicable patent considerations. |
| Vulkan, MoltenVK, SDL, audio and network libraries | Review the bundled versions, notices, source availability and transitive dependencies including Vulkan Loader, SDL2-compat, SDL3, Opus, SpeexDSP, libevent, json-c and MiniUPnPc. Check the app icon, fonts and other assets separately. |
| macOS distribution | Review [the signing script](../scripts/macos-sign.sh), bundle identity, hardened runtime and the minimum app and helper entitlements. Follow [Apple’s notarization guidance](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution) for a Developer ID release. Verify the final signed and stapled artifact on a clean Mac before publishing. |

### Findings from a local ARM64 build

A clean build of `b458bfa9` with these packaging scripts contained 237 Mach-O files, including 79 Qt frameworks. Recheck the actual release candidate whenever the Homebrew or Qt versions change.

- The FFmpeg build enabled `--enable-gpl` and `--enable-version3`. The included libraries linked x264 and x265. Review the resulting license, source and codec obligations before distributing the package.
- The main binary linked OpenSSL 3. Qt and FFmpeg pulled in OpenSSL 4. Review both versions and their notices, and test the two sets of libraries together.
- The deployed Qt components included Chromium via WebEngine, Virtual Keyboard, Hunspell, PDF, 3D and Multimedia. Review each shipped component, including optional plug-ins. Test login, text entry, playback and controller input after any pruning.
- The eight project, vendored and MoltenVK license files included in this sample are only part of the notice inventory. Check transitive, statically linked and bundled resource dependencies separately.

A local signature check establishes bundle integrity. It does not provide Apple notarization, legal clearance or a test on a second Mac.

## Third-party notices

Run the [local notice inventory](macos-notices.md) on the exact app bundle before preparing a release. Review any gaps in the report and keep the resulting notices with the build.
