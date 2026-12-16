# Apple Silicon development build

This fork builds a local ARM64 app from chiaki-ng. It retains the upstream version number. The build script makes a separate, ad-hoc signed bundle. It does not replace anything in Applications.

## What changes during playback

- For a remote PS5 at 60 fps, direct frame mapping can keep compatible SDR frames on the GPU from VideoToolbox to Metal. Select the Vulkan backend, automatic or VideoToolbox decoding, and a Fast, Default or High Quality preset. Leave display color overrides unset. Menus, overlays, HDR and unsupported surfaces use the composited path.
- The native layer submits frames as they arrive. On macOS 14 or later it requests a refresh rate up to 120 Hz while visible. This can use more power. It does not turn a 60 fps stream into 120 fps video.
- The pacer limits pending frames. After three recurring delivery gaps it can briefly hold frames for up to 50 ms ahead of the next predicted gap. This trades some delay near a predicted interruption for a shorter visible pause. An incorrect prediction drains gradually. Network stalls can still interrupt playback.
- When exactly one PS5 has a new PSN name and there is one registration, you can verify its identity before reusing the pairing. This build also skips UPnP port mapping. Connections that depend on UPnP may fail.

## Build

Use a native ARM64 shell with Xcode Command Line Tools, Homebrew and Python 3.9 or newer. Install the build dependencies, including Qt WebEngine for the packaged app.

```sh
git clone --recurse-submodules https://github.com/thromel/chiaki-ng.git
cd chiaki-ng
brew install cmake ninja pkgconf python qt@6 qtwebengine ffmpeg opus openssl@3 \
  nasm protobuf@29 speexdsp libplacebo json-c miniupnpc libevent \
  sdl2-compat sdl3 vulkan-headers vulkan-loader
```

The Vulkan fallback needs a signed ARM64-compatible `libMoltenVK.dylib` and its matching `MoltenVK_icd.json`. By default packaging reads these from an existing installation at `/Applications/chiaki-ng.app/Contents/Resources/vulkan/icd.d`. To build without that installation, set `CHIAKI_MOLTENVK_DIR` to a directory containing both files. See the [macOS ARM workflow](../.github/workflows/build-macos-arm.yml) for the MoltenVK archive and directory layout.

```sh
./script/build_and_run.sh --build-only
```

This creates a Python environment in `build/local/py`, builds Release with CMake and Ninja, runs CTest and verifies the packaged app. The package targets the build host’s macOS major and minor version. It is intended for local testing.

## Test without connecting

Run the extra graphics tests from a logged-in Mac desktop. They exercise the Metal renderer, layer lifecycle and composited fallback without contacting a console.

```sh
./script/test_macos_metal.sh
./script/test_metal_plane.sh
./script/test_macos_playback.sh
```

## Try the app

Close other Chiaki instances first. The app shares existing preferences and registrations. If auto-connect is enabled, launching can wake your console.

```sh
open "$(cat build/packaged-path)"
```

You can switch off native Metal for the current launch in Settings. For a one-launch comparison, pass one of these environment variables when opening the app.

| Variable | Effect |
| --- | --- |
| `CHIAKI_DISABLE_HIGH_REFRESH=1` | Skip the display refresh request. |
| `CHIAKI_DISABLE_NATIVE_METAL=1` | Keep the composited renderer. |
| `CHIAKI_DISABLE_GAP_PACING=1` | Bypass the PSN pacing queue and its native Metal handoff. |

For example, after quitting the app, run `open --env CHIAKI_DISABLE_HIGH_REFRESH=1 "$(cat build/packaged-path)"`. To go back to the previous build, quit this one and open your existing installation. Keep your saved settings and registration in place.
