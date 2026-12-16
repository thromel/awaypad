# PS5 Remote Play on Apple Silicon

[thromel’s unofficial fork](https://github.com/thromel/chiaki-ng) of [chiaki-ng](https://github.com/chiaki-ng/chiaki-ng) adds native Metal video for compatible PS5 streams, adjusts frame pacing and helps you reconnect to a renamed console over PlayStation Network (PSN).

**Build from source to try these changes.** The build below creates a separate, locally signed app and keeps your existing installation in place.

[Build the app](#build-the-app) · [Configure Metal](#configure-metal) · [Metal vs Vulkan](#metal-vs-vulkan) · [Live PS5 results](#playback-results)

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

On an M5 Pro, native Metal rendered 1080p frames **over 8.5× faster** than the previous Vulkan path in an offscreen benchmark. Median render time fell from **5.955 ms to 0.696 ms** per frame.

| Output size | Vulkan via MoltenVK | Native Metal | Speedup |
| --- | ---: | ---: | ---: |
| 1920 × 1080 | 5.955 ms | 0.696 ms | 8.56× |
| 3024 × 1964, scaled to fit | 7.216 ms | 1.051 ms | 6.86× |

The previous renderer mapped the video frame and uploaded its planes through libplacebo. [Native Metal](https://github.com/thromel/chiaki-ng/blob/b806dbd5/gui/src/metalvideo.mm) samples the VideoToolbox pixel buffer directly. The two high-quality modes use different scaling filters, so image quality can differ.

Each row compares median times for the same synthetic HEVC frames. After warm-up, the benchmark collected 480 paired measurements per output size, alternating which renderer ran first. Timing started at frame preparation and ended when the GPU finished. Speedup is the ratio of the two unrounded medians.

**What changes in a game?** At 60 fps, a new frame is due every 16.67 ms. Metal freed up about 5.26 ms of that budget at 1080p. The benchmark excludes the network, decoding, desktop compositing and display scanout. It cannot predict the change in controller latency or the frame rate you’ll see over PSN.

## Playback results

Two remote sessions on the same M5 Pro used 1080p60 HEVC with a 20 Mbps target. Both builds used Metal. The comparison counts only visible playback and excludes 200 ms at each end of each visible period.

| Measurement | [Previous Metal build](https://github.com/thromel/chiaki-ng/commit/b806dbd5) | [Pacing build](https://github.com/thromel/chiaki-ng/commit/53ac7a2f) |
| --- | ---: | ---: |
| Visible time | 103.0 s | 61.2 s |
| Presented frames per second | 56.60 | 58.44 |
| Skipped presentations | 4.82% | 1.41% |
| 95th percentile frame interval | 33.33 ms | 33.33 ms |
| Longest frame interval | 121.82 ms | 108.34 ms |

Metal reported fewer skipped presentations in the second session. A zero presentation timestamp counted as a skip. Network conditions and scenes varied between runs. **Neither session sustained 60 fps**, and these measurements cannot establish controller-to-screen latency.

The pacer can briefly hold frames for up to 50 ms before a predicted interruption. This can soften a pause at the cost of some delay near the gap. If the gap never arrives, the pacer gradually releases the held frames. Network stalls can still interrupt playback.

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
