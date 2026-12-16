# AwayPad for macOS · SwiftUI development build

This interface is in the development branch. The published 1.10.1 Preview 1 disk image still has the earlier interface.

## Try it offline

Follow the [Mac build prerequisites](macos-native.md#build-the-app). From the repository root on an Apple Silicon Mac, run

```sh
./script/build_and_run.sh --build-only
app="$(cat build/packaged-path)"
open -n "$app" --args --native-preview
```

Offline Preview shows a sample console. It skips the profile, discovery, network session and account setup. You can explore Settings, inspect example frame data, and press ⌘O to preview the streaming controls. Edits last only until you quit. Video and controller input need a real session.

For a real connection, quit any earlier copy and open the app normally. It shares your existing Chiaki profile. Auto-connect can wake your console.

## Get around

| Shortcut | Action |
| --- | --- |
| ⌘1, ⌘2, ⌘3 | Switch between Consoles, Controls and Performance |
| ⌘R | Refresh PSN hosts from Consoles |
| Arrow keys, Return | Choose a console and connect |
| ⌘, | Open Settings from the dashboard or stream |
| ⌘O | Show or hide the stream controls |
| ⇧⌘D | Confirm disconnect and leave the PS5 awake for this session |
| Escape | Dismiss stream controls or cancel a pending connection |

**Consoles** shows the connection route, pairing status and remote PS5 video target. The plus menu opens manual setup, local discovery, PSN sign-in, profiles and Advanced Settings.

**Settings** separates remote PS5 video, session behavior, controls and performance. Apply saves only the edited values. A profile switch or a conflicting change invalidates an old edit. Reopen Settings to review the current values. Video and prediction changes take effect on the next connection.

**Controls** links to the binding editor and input tester. Keyboard movement and pointer aiming remain experimental.

**Performance** summarizes the latest compatible session when frame diagnostics are enabled. Display timing covers the Mac side of the video path. Measuring the complete delay from button press to screen requires a separate test.

**Stream controls** sit above the Metal video. The panel updates once a second while visible. When timing is available, the displayed frame rate reflects the most recent two seconds of active playback. Choose More for the earlier stream menu.

To leave the console awake, choose **Stream → Disconnect and Leave Console Awake…** or use Disconnect on the new panel. Closing the game window can put the console into rest mode, depending on your Session settings.

Choose **Stream → Frame Diagnostics…** to inspect the latest timing sample. Refresh to take another snapshot. Export freezes a copy before opening the macOS save sheet. The file contains relative frame timings and counters.

## Compatibility and testing

SwiftUI runs in the existing Cocoa window. Qt still owns the application loop and session lifecycle. Sign-in, pairing, advanced settings, detailed controller configuration and some prompts still use Qt. The native UI builds by default for ARM64 macOS targets of 14 or later with Ninja or Xcode. Packaged dependencies can require a newer OS. Check the deployment floor in the packaged app.

To use the earlier interface for a single launch, quit the running app and run the following command. Normal auto-connect behavior applies.

```sh
open -n --env AWAYPAD_CLASSIC_UI=1 "$app"
```

To exclude SwiftUI at build time, set the CMake option `-DAWAYPAD_NATIVE_UI=OFF`. For offline regression tests, use

```sh
ctest --test-dir build --output-on-failure
./script/test_macos_dashboard.sh
./script/test_macos_install.sh "$app"
```

An optional argument to `test_macos_dashboard.sh` names a new directory for ten synthetic snapshots. Check both appearances, the compact sidebar, connection and welcome screens, Settings, Controls, Performance, Frame Timings and the stream panel.

For a live check, verify the selected remote profile before connecting. Open and dismiss the panel, check that playback continues, and confirm Disconnect. Verify that the dashboard returns, the timing report is available when enabled and the saved profile is unchanged.
