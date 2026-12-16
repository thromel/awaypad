# PS5 Remote Play on Apple Silicon

[thromel’s unofficial fork](https://github.com/thromel/chiaki-ng) of [chiaki-ng](https://github.com/chiaki-ng/chiaki-ng) adds native Metal video for compatible PS5 streams, adjusts frame pacing and helps you reconnect to a renamed console over PlayStation Network (PSN).

**Build from source to try these changes.** The build below creates a separate, locally signed app and keeps your existing installation in place.

[Build the app](#build-the-app) · [Configure Metal](#configure-metal) · [Metal vs Vulkan](#metal-vs-vulkan) · [CPU, GPU and memory use](#playback-results)

## Build the app

Use a native ARM64 shell on an Apple Silicon Mac with Xcode Command Line Tools, Homebrew and Python 3.10 or newer. Clone the fork and install its dependencies, including Qt WebEngine for the packaged app.

```sh
git clone --recurse-submodules https://github.com/thromel/chiaki-ng.git
cd chiaki-ng
brew install cmake ninja pkgconf python qt@6 qtwebengine ffmpeg opus openssl@3 \
  nasm protobuf@29 speexdsp libplacebo json-c miniupnpc libevent \
  sdl2-compat sdl3 vulkan-headers vulkan-loader
```

### Prepare MoltenVK

The Vulkan fallback needs a signed ARM64-compatible `libMoltenVK.dylib` and its matching `MoltenVK_icd.json`. If you already have both in `/Applications/chiaki-ng.app/Contents/Resources/vulkan/icd.d`, skip to [Compile and package](#compile-and-package).

Otherwise, download the [MoltenVK macOS archive](https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-macos.tar) used by the [macOS build workflow](https://github.com/thromel/chiaki-ng/blob/main/.github/workflows/build-macos-arm.yml). With the archive in Downloads, run these commands from the repository root.

```sh
mkdir -p build/deps
tar -xf "$HOME/Downloads/MoltenVK-macos.tar" -C build/deps
export CHIAKI_MOLTENVK_DIR="$PWD/build/deps/MoltenVK/MoltenVK/dynamic/dylib/macOS"
```

### Compile and package

```sh
./script/build_and_run.sh --build-only
```

The script creates a Python environment in `build/local/py`, builds Release with CMake and Ninja, runs CTest and verifies the app bundle. The app keeps the upstream version number. Its minimum macOS version matches the build machine’s major and minor version.

### Test without connecting

Run the graphics tests from a logged-in Mac desktop. They exercise the Metal renderer, window layer and composited fallback without contacting a console.

```sh
./script/test_macos_metal.sh
./script/test_metal_plane.sh
./script/test_macos_playback.sh
```

## Configure Metal

Close other Chiaki instances first. **The app shares your existing preferences and registrations.** If auto-connect is enabled, opening it can wake your PS5.

```sh
open "$(cat build/packaged-path)"
```

For a remote PS5 session over PSN, use these settings. Restart the app if prompted.

| Setting | Value |
| --- | --- |
| PS5 remote stream | 60 fps, SDR |
| Renderer backend | Vulkan |
| Hardware Decoder | Auto or VideoToolbox |
| Zero-Copy | Enabled |
| Frame Delivery | Direct Mapping |
| Native Metal video | Enabled for this launch |
| Video preset | Fast, Default or High Quality |
| Display color overrides | Leave unset |

Vulkan handles the interface. Compatible frames go directly from VideoToolbox to Metal. Enable **Show Stream Stats During Gameplay** to check which renderer is active. Menus, overlays, HDR and unsupported video formats use the composited path.

On macOS 14 or later the native layer requests up to 120 Hz while visible. This gives a 60 fps stream more opportunities to display arriving frames and can use more power. The PS5 still sends at most 60 frames per second with this profile.

## Reconnect a renamed PS5

If PSN returns one PS5 and you have one registered PS5 with a different name, the app can offer a one-time identity check. Confirm only if you recognize the console. Keep the existing registration in place.

This build skips UPnP port mapping. Connections that depend on UPnP may fail. See the [upstream remote connection guide](https://chiaki-ng.github.io/chiaki-ng/setup/remoteconnection/) for general setup.

## Metal vs Vulkan

On an M5 Pro, native Metal rendered 1080p frames **8.56× faster** than the previous Vulkan renderer in an offscreen benchmark. Median render time fell from **5.955 ms to 0.696 ms** per frame.

| Output size | Previous Vulkan renderer | Native Metal | Speedup |
| --- | ---: | ---: | ---: |
| 1920 × 1080 | 5.955 ms | 0.696 ms | 8.56× |
| 3024 × 1964, scaled to fit | 7.216 ms | 1.051 ms | 6.86× |

At 60 fps, a new frame is due every 16.67 ms. Metal freed up about **5.26 ms per frame** at 1080p. It reads video directly from the VideoToolbox pixel buffer. The previous renderer used libplacebo to map and upload the frame through Vulkan and MoltenVK.

Both renderers processed the same synthetic HEVC frames using their respective high-quality filters. The filters differ, so the images can look slightly different. Each row covers 480 paired measurements after warm-up, alternating which renderer ran first. The timer ran from frame preparation through GPU completion.

## Playback results

In a separate test, both renderers averaged **59.99 fps** playing the same 1080p60 HEVC clip at 20 Mbps. Native Metal used less CPU and GPU time and had a smaller process memory footprint.

| Resource | Previous Vulkan renderer | Native Metal | Reduction |
| --- | ---: | ---: | ---: |
| CPU usage, share of one core | 9.20% | 3.87% | 58% |
| GPU time per frame | 3.086 ms | 0.394 ms | 87% |
| Process memory footprint | 244.5 MiB | 185.7 MiB | 24% |

Each renderer ran four times for 900 frames per run on the M5 Pro. The table shows the averages. Both renderers were loaded and warmed up before each run, with one active during measurement. These figures cover the standalone video replay. The full app also handles the interface, network, audio and controller input.

Over PSN, network stalls can still interrupt playback. Neither benchmark measures controller-to-screen latency.

## Compare or roll back

Switch off **Native Metal video** in Settings for the current launch to compare renderers. For a one-launch test, quit the app and use an environment variable.

| Variable | Effect |
| --- | --- |
| `CHIAKI_DISABLE_HIGH_REFRESH=1` | Skip the display refresh request. |
| `CHIAKI_DISABLE_NATIVE_METAL=1` | Keep the composited renderer. |
| `CHIAKI_DISABLE_GAP_PACING=1` | Bypass the PSN pacing queue and its native Metal handoff. |

To test without the refresh request, run this command.

```sh
open --env CHIAKI_DISABLE_HIGH_REFRESH=1 "$(cat build/packaged-path)"
```

To return to your previous build, quit the test app and open your original installation. Keep your settings and registration in place.
