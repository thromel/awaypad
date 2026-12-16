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

The build downloads the pinned Khronos MoltenVK v1.4.2 archive, checks its SHA-256 and stages the ARM64 driver for the Vulkan fallback. No existing copy of Chiaki is required. See [Mac packaging](macos-packaging.md) for offline inputs, relocation checks and local disk images.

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

## Play without a controller

To try the controls offline, run this from your build directory's parent. The preview loads the default bindings, skips profile setup and makes no connection.

```sh
open -n "$(cat build/packaged-path)" --args --input-preview
```

To choose a layout before auto-connect, quit Chiaki and open the offline settings window.

```sh
open -n "$(cat build/packaged-path)" --args --laptop-settings
```

You can also open **Settings → Keys → Laptop controls and preview**, or press **⌘⇧L** during a stream. Click the preview to try the sticks and buttons. Press Tab to leave it. Changes apply only when you choose **Save**. The preview captures Return and Escape as controller buttons while focused.

| Layout | Controls |
| --- | --- |
| Original bindings | Uses your saved key map and keyboard enable setting. This remains the default. |
| Keyboard | WASD moves the left stick. IJKL moves the right stick. Hold Shift for half speed. |
| Keyboard + pointer camera | Adds right-stick motion from the mouse or trackpad inside the window. IJKL takes priority. The camera recenters after 45 ms without motion or when the pointer leaves. |

**Experimental controls.** Check stick movement in the offline preview. During a remote test, menu navigation worked but the game did not respond to a pointer sweep. Keep your original profile available.

Both laptop layouts enable keyboard input and show any keys they override before saving. Opposite directions cancel until one is released. Other bindings remain available. With the default map, Return is Cross, Backspace is Circle, the arrows are the D-pad, 1 and 4 are L2 and R2, T clicks the touchpad, and O opens Options. With Mouse Touchpad enabled, left dragging still swipes and a secondary click presses the pad. The pointer stays free and can reach the window edge. Use IJKL for a continuous turn.

## Inspect frame timing

On macOS, open **Settings → Audio/Wifi → Frame Diagnostics** or the **Frame diagnostics** tab in the laptop settings window. Enable **Record frame timings in memory**, save and start a direct 60 fps PS5 stream over PSN. This option starts off. Enable **Show Stream Stats During Gameplay** under Audio/Wifi for live Metal fps, the 95th percentile display interval and the latest gap over 50 ms.

Press **⌘⇧L** and open **Frame diagnostics** to inspect or export the latest 4,096 frames. The current history is also available after disconnect in the same app until the next session, profile switch, disabling recording while idle or quitting. Export before reconnecting. Opening a menu interrupts native presentation, so the next sample starts a new segment.

- **Export timing CSV** saves relative microseconds, local frame and segment numbers, recovery flags, outcomes and gap stages. There are no network addresses, console identifiers, account data, key presses or video in the export. Empty timestamps mean unavailable.
- **received_us** is the first valid video datagram observed by the app for that frame, timed as the receive call returns. **packet_us** is the first packet delivered to the video receiver after transport reordering. The difference can include parsing, decryption, scheduling and reorder delay. The decoder output timestamp includes consumer scheduling.
- **max_video_gap_us** covers gaps between video packets. **max_media_gap_us** also includes audio. A long video gap with audio still arriving narrows the search. If both stall, **max_receive_wait_us** shows how long the longest successful receive took, including thread scheduling. These are app observations. They cannot tell whether packets were held by the console, the network or macOS.
- **frames_lost** counts losses reported before decoding. **decoder_discarded** counts decoder output replaced or discarded before delivery. The summary separates these from queue discards, Metal drops, zero presentation timestamps and duplicate display timestamps. Only distinct display times contribute to fps.
- Compare planned and actual release times with queue arrival to separate intentional delay from a late wakeup. Only native Metal supplies GPU and display timestamps. The fallback renderer gets its own outcome. A zero presentation timestamp counts as skipped.
- A label marks the first stage where a long interval was observed. Missing frames, incomplete timings or overlapping delays can produce **unknown**. None of these intervals measure button-to-screen latency.

**Predict recurring gaps** stays enabled by default. It can briefly hold frames for up to 50 ms. Switch it off before the next connection to compare immediate release while keeping Metal eligible. For a fair comparison, use the same stream settings, display, VSync and video preset. Confirm **Metal** in the overlay on both runs.

For a controlled run, follow the [frame study guide](macos-frame-study.md). The comparison is optional and never writes a playback preference.

## Connect or disconnect

When opening a saved PS5, watch the connection message for sign-in, console lookup, network setup and the first video frame. An empty result, disabled Remote Play and a name mismatch have different remedies. **Retry** checks again without deleting a registration. If sign-in is requested, complete it personally in the PSN sign-in flow.

Open the stream menu with **⌘O** and choose **Disconnect** to end Remote Play and leave the console awake. After the Mac wakes with a previously active PSN session, Chiaki waits for networking before attempting the same console up to three times. Cancelling stops the retry sequence.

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

Neither benchmark measures controller-to-screen latency.

### Remote playback over PSN

On the same Mac, a remote 1080p60 HEVC session with a 20 Mbps target showed why a fast renderer alone cannot prevent every pause.

| Measured during play | Prediction enabled | Immediate release |
| --- | ---: | ---: |
| Distinct presentations per second | 58.84 | 58.50 |
| Pauses above 50 ms per minute | 6.10 | 8.77 |
| Decoder output to display, median | 10.47 ms | 11.44 ms |
| Decoder output to display, 95th percentile | 31.89 ms | 18.52 ms |
| Received video bitrate | 8.88 Mbps | 9.22 Mbps |

Both modes used Metal. The [frame study](macos-frame-study.md) alternated the two policies in three complete pairs on one connection, with about 7½ minutes of visible playback per mode. A display lock interrupted the fourth pair. Scene complexity and network conditions varied.

Prediction reduced long pauses in this sample. The slowest frames took longer to reach the display. Of 112 pauses above 50 ms, 69 coincided with a gap in incoming media and a receive call lasting over 50 ms. Those measurements cannot distinguish the console, the network and local scheduling. The [packet replay](macos-reorder-replay.md) tests how much a different reorder deadline could help once traffic resumes.

## Compare or roll back

Switch off **Native Metal video** in Settings for the current launch to compare renderers. For a one-launch test, quit the app and use an environment variable.

| Variable | Effect |
| --- | --- |
| `CHIAKI_DISABLE_HIGH_REFRESH=1` | Skip the display refresh request. |
| `CHIAKI_DISABLE_NATIVE_METAL=1` | Keep the composited renderer. |
| `CHIAKI_DISABLE_GAP_PREDICTION=1` | Release immediately while retaining the bounded PSN queue and Metal handoff. |
| `CHIAKI_DISABLE_GAP_PACING=1` | Bypass the PSN pacing queue and its native Metal handoff. |

To test without the refresh request, run this command.

```sh
open --env CHIAKI_DISABLE_HIGH_REFRESH=1 "$(cat build/packaged-path)"
```

To return to your previous build, quit the test app and open your original installation. Keep your settings and registration in place.
