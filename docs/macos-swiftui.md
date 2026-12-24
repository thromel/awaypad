# AwayPad Native for Apple Silicon

Preview 3 (Build 8) uses a macOS application loop and the existing Chiaki C protocol library. SwiftUI and AppKit own the interface. VideoToolbox decodes H.264 or HEVC SDR into Core Video surfaces that Metal can sample directly. Game Controller and AppKit handle input. Core Audio plays decoded Opus samples. The standalone target builds without Qt, SDL, Vulkan, libplacebo or FFmpeg.

<a id="install-preview-2"></a>

## Install Preview 3

[Download AwayPad Native for Apple Silicon](https://github.com/thromel/awaypad/releases/download/awaypad-1.10.1-preview.3/AwayPad-1.10.1-preview.3-macOS-arm64.dmg) · [Release notes and checksums](https://github.com/thromel/awaypad/releases/tag/awaypad-1.10.1-preview.3)

Requires macOS 27.2 or later. This tester preview has a local signature and no Apple notarization. macOS may block it. Keep security protections enabled. If needed, follow the source build below.

Quit chiaki-ng and AwayPad. Keep a backup of your current app and profile. Open the disk image, drag **AwayPad Native** into Applications, then eject the disk. Open the app when you’re ready to connect. Auto-connect can wake your PS5. Earlier builds share the same profile, so keep them closed during play.

## Build and try it offline

Start in the repository root on an Apple Silicon Mac with Xcode Command Line Tools and Homebrew.

```sh
git submodule update --init --recursive
brew install cmake ninja pkgconf python opus openssl@3 protobuf@29 json-c miniupnpc libevent
./script/build_and_run.sh --build-only
app="$PWD/build/standalone/AwayPad Native.app"
open -n "$app" --args --native-preview
```

The script runs CTest and signs a local build. It checks the architecture and every linked library, embeds the portable dependencies and sets the minimum macOS version from the binaries. It leaves installed applications in place. The local signature is for development. This package has no Developer ID signature or notarization.

Offline Preview shows a sample console and a subset of the advanced controls. It skips the saved profile, discovery, network session and actual sign-in or pairing. Use sample data only. You can explore Settings, inspect example frame data, and press ⌘O to preview the streaming controls. Edits last only until you quit. Video and controller input need a real session.

For a real connection, quit any earlier copy and open the app normally. It shares your existing Chiaki profile. Auto-connect can wake your console.

## Get around

| Shortcut | Action |
| --- | --- |
| ⌘1, ⌘2, ⌘3 | Switch between Consoles, Controls and Performance |
| ⌘R | Refresh PSN hosts from Consoles |
| Arrow keys, Return | Choose a console and connect |
| ⌘, | Open Settings from the dashboard or stream |
| ⌘O | Show or hide the stream controls |
| ⌃⌘F | Toggle full screen while playing |
| ⇧⌘L | Open the keyboard and trackpad tester |
| ⇧⌘D | Confirm disconnect and leave the PS5 awake for this session |
| Escape | Dismiss stream controls or cancel a pending connection |

**Consoles** shows the connection route, pairing status and remote PS5 video target. The plus menu opens manual setup, pairing, local discovery, PSN sign-in, profiles and Advanced Settings.

**Settings** separates remote PS5 video, session behavior, controls and performance. Apply saves only the edited values. A profile switch or a conflicting change invalidates an old edit. Reopen Settings to review the current values. Video and prediction changes take effect on the next connection.

**Controls** links to the binding editor and input tester. Keyboard movement and pointer aiming remain experimental.

**Performance** summarizes the latest compatible session when frame diagnostics are enabled. Display timing covers the Mac side of the video path. Measuring the complete delay from button press to screen requires a separate test.

**Stream controls** sit above the Metal video. The display rate counts presentations in a recent sampling interval. Choose Controls to try keyboard, pointer or controller input locally.

To leave the console awake, choose **Stream → Disconnect and Leave Console Awake…** or use Disconnect on the new panel. Closing the game window can put the console into rest mode, depending on your Session settings.

Choose **Stream → Frame Diagnostics…** to inspect the latest timing sample. Refresh to take another snapshot. Export freezes a copy before opening the macOS save sheet. The file contains relative frame timings and counters.

## New in Preview 3

Build 8 includes the following changes since Preview 2. The keyboard and pointer layouts are experimental. Try them in the input tester before relying on them in a game.

- **Full screen.** Turn on **Settings → Session → Start streams in full screen**. The foreground window expands when video starts. The option defaults to off.
- **Switch layouts.** During play, press **⇧⌘G** to switch between Driving and the on-foot keyboard and pointer layout. The brief reminder shows the active keys. Release and press held keys again when switching. Choose **Stream → Use Saved Layout** to return to your profile. The shortcut lasts for one session. **Apply** in the tester saves the selected layout.
- **On foot.** Use WASD for the left stick and the pointer or IJKL for the right stick. Hold Shift for finer keyboard moves. In either pointer layout, Option-drag sends a controller touch when enabled.
- **Driving.** W presses R2, S presses L2, and A and D steer. Hold Shift for half strength. The game determines how the triggers behave.
- **Stream statistics.** Press **⇧⌘S** to show or hide the overlay for this stream. **Settings → Performance** sets the default. The first two numbers show recent displayed fps and measured video Mbps. The film icon counts display intervals over 50 ms since connection. The waveform shows cumulative milliseconds of missing audio left unfilled after recovery. These counters work without recording frame history.

To test controls offline, run `open -n "$app" --args --test-controls` with the local app path above. This starts an isolated tester without signing in, connecting or changing your profile. It cannot confirm how a game responds.

Starting with Build 7, AwayPad uses four Metal texture gathers for high-quality upscaling. This keeps the same 16-sample Catmull-Rom filter. The linear filter still handles native resolution and downscaling. On Apple Silicon the decoder input now scans 16 possible H.264 or HEVC start codes together. Stereo audio uses contiguous copies into the ring buffer and separate mono and stereo render loops. The audio reserve, frame deadlines, bitrate and controller settings are unchanged.

## Advanced Settings

Choose **Library → Advanced Settings** or open **Settings → Advanced**. Search by a setting or category name. Changes stay in the window until you choose **Apply**. **Review** shows only the edited controls, and **Revert** clears those edits. If another window changed a value, reopen the form before saving.

- **PS5 remote**, **PS5 local**, **PS4 remote** and **PS4 local** have separate video settings. The remote PS5 values are also in **Settings → Video**.
- **Metal** controls scaling, synchronization, frame delivery and diagnostics. **Session**, **Network**, **Input** and **Privacy** contain the settings supported by this engine.
- **Consoles** manages automatic connection and saved passcodes. Saving a four-digit passcode keeps leading zeroes. **Bindings** accepts individual keyboard keys. Disconnect before editing these or switching profiles.
- **Presets** exports portable numeric and switch settings as JSON. It excludes sign-in, pairing, device names and privacy settings. The importer stages changes for review. It does not read legacy INI profile backups.

## Sign-in and pairing

For an already paired console, connect from the dashboard. There is no need to re-register after installing this build.

1. If sign-in is needed, choose **Library → Sign In to PSN** and open PlayStation sign-in in your browser. Enter passwords and verification codes only on Sony’s site.
2. Copy the full address of the final redirect page into the masked field. Keep it private. Select **Verify Sign-In**. AwayPad checks the destination, code and state from the current browser attempt. Opening a new sign-in page invalidates the previous link.
3. For a different PSN account, create or select another profile first. A failed or mismatched sign-in keeps the existing credentials.
4. For a new console, choose its **Pair Console** action. Automatic PSN pairing is offered when discovery supplies an eligible console. To pair by code, open **Library → Pair Console**, supply an address and use the eight-digit link code from the console. The optional four-digit login PIN is separate. **Add Console Manually** can associate an address with an existing pairing.

Canceling a session PIN prompt stops the connection without requesting rest mode. Choosing **Verify and Connect** for a renamed PS5 can wake it. Only use this if you recognize the change.

## Audio and frame timing

Open **Stream → Frame Diagnostics** during playback or **Performance** after disconnecting. Audio counters work even when frame recording is disabled. Buffer underruns count occasions when Core Audio ran out of decoded samples. Missing time excludes startup. Discarded time counts ring overflow and resynchronization. These counters cannot measure speaker or Bluetooth latency.

The audio queue starts with a 20 ms target and can raise it to 50 ms after a dropout. It reduces the target by 5 ms per 15 stable seconds. The player makes small playback speed adjustments to drain late bursts, which can shift pitch slightly. When the queue empties, the player repeats a short waveform matched across both channels, fades it out over at most 80 ms and blends back into arriving samples. This can sound different from the original audio. Long outages can still be audible. This queue runs independently of the video and input paths.

Enable frame recording before a session to collect relative video times. The app holds up to 4,096 recent presentation records in memory. The CSV contains relative frame arrival time, arrival-to-display time and display interval in microseconds. Build 6 also exports decode, preparation and presentation times for each displayed frame. Timing starts when the assembled frame reaches the decoder. It excludes network travel and controller input.

## Compatibility and testing

Only the cross-platform client has the older Vulkan filters, HDR path, SDL-specific mappings, legacy INI transfers and destructive account or console management tools. Keep your earlier build if you need these features. Existing profile values for those options stay in place. Close the other client before launching. To build the earlier interface, use `./script/build_and_run.sh --classic --build-only`.

### Takion v20

Builds after Build 8 offer the PS5 Takion v20, the newer streaming protocol, and use v12 if the console declines or doesn't answer within a second. The [v20 code](../AUTHORS.md) comes from P5M for macOS. AwayPad's version passes tests against a simulated console. It has not been tested with a real PS5. If a connection fails, quit the app and force v12:

```sh
CHIAKI_TAKION_V12=1 "$PWD/build/standalone/AwayPad Native.app/Contents/MacOS/AwayPad"
```

Run offline checks after compiling.

```sh
ctest --test-dir build/standalone --output-on-failure
AWAYPAD_STANDALONE=1 ./script/test_macos_dashboard.sh
./script/test_native_video.sh
```

The last test uses FFmpeg only to generate synthetic H.264 and HEVC samples. Run it from an unlocked, visible desktop. For hardware decode checks without verifying presentation, pass `--decode-only`. The audio tests use simulated packet bursts and an offline AVAudioEngine mixer. They do not require a console, speaker or microphone.

For Build 7 and later, use `AWAYPAD_TEST_RETINA=1 ./script/test_native_video.sh --steady` to exercise high-quality scaling on a 3024 × 1964 drawable. The window itself stays small. Repeat with `--burst` for three simulated input gaps. A reported presentation comes from a successful Metal display callback. Frame arrival times start on the Mac, after network transit.

Build 8 can prepare VideoToolbox from the negotiated resolution before video arrives. The selected profile header must match byte for byte. A different profile or a late connection callback falls back to ordinary decoder setup. Compare `AWAYPAD_TEST_HEADER=1 AWAYPAD_TEST_RETINA=1 ./script/test_native_video.sh --steady` against the same command without `AWAYPAD_TEST_HEADER`. The test supplies the header before the timed sequence. It reports setup separately because a real connection can provide less time. A dedicated worker submits frames independently of the window event loop.

For 60 fps streams the renderer checks both arrival spacing and Metal submission spacing against the current display’s minimum refresh interval, capped at 12.5 ms. A catch-up frame requests presentation at its original arrival time, already in the past. This adds no queue, future presentation deadline or change to the user’s VSync choice. See the [packet replay](macos-reorder-replay.md) for the separate network changes.

The optional `./script/test_macos_metal.sh` check requires the classic build dependencies. It times offscreen rendering for both 1920 × 1080 and a 3024 × 1701 game area. The test compares the output with an independent CPU reference. GPU duration excludes the display compositor, controller and network.

A normal launch uses the saved account and can wake the console. The development flag `--verify-session` also uses real PSN auto-connect, prints aggregate counters and stops after 40 seconds of video, leaving the console awake. Use it only for an intended live test.

For a live session that stays connected, launch the development build with `--monitor-session`. This selects PSN for auto-connect and starts with the microphone muted. It overrides the timed verification flag. While streaming, the app prints aggregate frame and audio counters once a second to standard output. The normal disconnect controls remain available.

Compare successive samples using the elapsed `ms` field. `presented` counts successful display callbacks and `skipCount` includes frames that macOS does not present when the window is covered. `gaps` counts display intervals over 50 ms. `lost` and `repaired` are receiver counters. The audio totals `missingMsMilli` and `skippedMsMilli` are in thousandths of a millisecond. `mbpsMilli` is measured video throughput in thousandths of a megabit per second. Console silence can produce zero nonzero samples even while audio buffers are full.

## Measure a candidate

Use `./script/test_native_video.sh --steady` for 1,200 synthetic HEVC submissions at 60 Hz or `--burst` for 360 frames with three simulated arrival stalls. Keep the desktop unlocked and the test window visible. The timed fixtures use moving 1080p HEVC video encoded with a 20 Mbps target. They report measured encoded bitrate and exercise hardware decoding and presentation locally. They do not measure PSN throughput. Compare multiple runs because refresh phase affects presentation.

For an intentional live test, `--benchmark-session` uses the saved remote profile, disables gameplay input, samples once per second and disconnects without rest mode after 65 seconds of playback. The app then quits. Do not combine it with `--monitor-session`, which takes precedence. `arrivalGaps` counts input intervals longer than 50 ms and `maxGapUs` reports the largest such gap. `missing` counts absent source frames, including those covered by the audio recovery algorithm. `concealed` and `unfilled` split that total into synthesized output and remaining silence. A silent game can still send valid audio frames.

## Package the native application

Run these checks from the repository root after building. Choose a new image name each time. Use an earlier trusted native app for the temporary upgrade test.

```sh
app="$PWD/build/standalone/AwayPad Native.app"
image="$PWD/build/AwayPad-Native-local.dmg"
./script/package_macos_dmg.sh "$app" "$image"
./script/test_macos_dmg.sh "$image" "$app"
./script/test_native_install.sh "$app" "$HOME/Applications/AwayPad Native.app"
```

The image test mounts the disk read-only and compares the signed code, metadata and resource seals. The install test runs the identical local bundle's offline checks in a temporary location and replaces and restores an older copy there. For upgrades from AwayPad.app, install AwayPad Native.app alongside it and keep the old app closed. Both clients read the same preferences.

### Distribution signing

The default package is locally signed. A distribution build needs a Developer ID Application certificate with its private key. Re-stage with `python3 script/bundle_native.py --identity "$DEVELOPER_ID"`. This signs the nested libraries before the app, with hardened runtime and secure timestamps. Repeat the package checks, then sign the new image with `codesign --sign "$DEVELOPER_ID" --timestamp "$image"` and verify it with `codesign --verify --strict "$image"`.

For an authorized release, submit the signed image using `xcrun notarytool submit "$image" --keychain-profile "$NOTARY_PROFILE" --wait`. Only after acceptance, run `xcrun stapler staple "$image"`, `xcrun stapler validate "$image"` and `spctl --assess --type open --context context:primary-signature --verbose "$image"`. Repeat the mounted image test, compute the final checksum and test a downloaded copy on a separate Mac.

## Build 8 test notes

We compared the Build 8 candidate with development Build 7 on an M5 Pro. Both used the same locally generated 1080p60 HEVC clips and a 3024 × 1964 Metal drawable. We reversed the order of the renderers in the second trial. Neither Sony PS Remote Play nor chiaki-ng was part of this test.

| Two runs per renderer | Build 7 | Build 8 candidate |
| --- | ---: | ---: |
| Steady video at 20.15 Mbps, frames displayed | 2,388 / 2,400 | 2,398 / 2,400 |
| Steady video, median local delay by run | 19.13 / 22.31 ms | 17.94 / 18.68 ms |
| Steady video, p95 local delay by run | 19.89 / 23.04 ms | 26.10 / 19.41 ms |
| Bursts at 20.17 Mbps, frames displayed | 707 / 720 | 715 / 720 |
| Bursts, p95 frame interval by run | 25.01 / 25.01 ms | 33.33 / 33.33 ms |

Frame counts include startup. Delay runs from assembled frame arrival to display and excludes the first 500 ms. The test gave Build 8 the stream header before playback, moving 53–78 ms of decoder setup ahead of the timed clip. A PS5 may provide less lead time. The measured average of 59.95 displayed frames per second on steady input still included uneven spacing.

All three simulated 83 ms pauses remained visible in each burst run. After refinements to profile selection and timing diagnostics, the final local burst check displayed 357 of 360 frames with no decode errors. A separate [packet replay](macos-reorder-replay.md) measured 22.5% less cumulative waiting across complete frames. That percentage describes packet reordering alone. No live PS5 test or controller-to-screen latency measurement was performed for Build 8.

## Preview 2 test notes

We ran two PSN sessions on an M5 Pro with the same 1080p60 HEVC profile and 20 Mbps target. The comparison used the previous native playback code and Preview 2’s playback code. The previous build in this comparison is a development build, separate from the public Qt-based Preview 1.

| Metric | Previous native build | Preview 2 |
| --- | ---: | ---: |
| Median local display delay | 20.38 ms | 19.46 ms |
| 95th percentile display delay | 40.66 ms | 33.18 ms |
| Displayed frames per second | 59.47 | 59.63 |
| 95th percentile frame interval | 25.00 ms | 31.70 ms |
| Display gaps over 50 ms | 5 | 6 |
| Missing audio left unfilled | 428 ms | 110 ms |

Display delay starts at frame assembly and ends at presentation. It excludes controller input and network transit. We excluded the first 60 displayed frames for delay and used the full run for frame intervals. Other counters cover seconds 5–65. The sessions had different network conditions. Frame spacing was less consistent in the second run.

The PS5 was idle. Measured video traffic averaged about 0.6 Mbps, with silent audio during the comparison window. The recovery routine filled five of six interruptions completely. These counters cannot establish audible quality during gameplay. In a separate local test, moving 1080p HEVC video at 20.15 Mbps displayed 1,198 of 1,200 frames over 20 seconds with no decoder errors. The public disk image was rebuilt to remove local build paths after these tests.
