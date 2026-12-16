# AwayPad for macOS · SwiftUI development build

This interface is in the development branch. The published 1.10.1 Preview 1 disk image still has the earlier interface.

## Try it offline

Follow the [Mac build prerequisites](macos-native.md#build-the-app). From the repository root on an Apple Silicon Mac, run

```sh
./script/build_and_run.sh --build-only
app="$(cat build/packaged-path)"
open -n "$app" --args --native-preview
```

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
| ⇧⌘D | Confirm disconnect and leave the PS5 awake for this session |
| Escape | Dismiss stream controls or cancel a pending connection |

**Consoles** shows the connection route, pairing status and remote PS5 video target. The plus menu opens manual setup, pairing, local discovery, PSN sign-in, profiles and Advanced Settings.

**Settings** separates remote PS5 video, session behavior, controls and performance. Apply saves only the edited values. A profile switch or a conflicting change invalidates an old edit. Reopen Settings to review the current values. Video and prediction changes take effect on the next connection.

**Controls** links to the binding editor and input tester. Keyboard movement and pointer aiming remain experimental.

**Performance** summarizes the latest compatible session when frame diagnostics are enabled. Display timing covers the Mac side of the video path. Measuring the complete delay from button press to screen requires a separate test.

**Stream controls** sit above the Metal video. The panel updates once a second while visible. When timing is available, the displayed frame rate reflects the most recent two seconds of active playback. Choose More for the earlier stream menu.

To leave the console awake, choose **Stream → Disconnect and Leave Console Awake…** or use Disconnect on the new panel. Closing the game window can put the console into rest mode, depending on your Session settings.

Choose **Stream → Frame Diagnostics…** to inspect the latest timing sample. Refresh to take another snapshot. Export freezes a copy before opening the macOS save sheet. The file contains relative frame timings and counters.

## Advanced Settings

Choose **Library → Advanced Settings** or open **Settings → Advanced**. Search by a setting or category name. Changes stay in the window until you choose **Apply**. **Review** shows only the edited controls, and **Revert** clears those edits. If another window changed a value, reopen the form before saving.

- **PS5 at home**, **PS4 at home** and **PS4 away** have separate stream settings. The remote PS5 profile stays in **Settings → Video**.
- **Rendering**, **Display** and the processing sections cover decoding, the fallback renderer and libplacebo options. The Metal path uses its own scaling. Restart after changing the fallback renderer.
- **Audio**, **Network**, **Privacy** and controller sections expose the options supported by the build. Logging controls protect redaction. The app can open the local log folder.
- **Consoles** manages automatic connection, saved passcodes and hidden consoles. Saving a four-digit passcode keeps leading zeroes. **Bindings** accepts individual keyboard keys. Disconnect before editing these or switching profiles.
- **Presets** exports portable numeric and switch settings as JSON. It excludes sign-in, pairing, device names and privacy settings. The importer stages changes for review. It does not read legacy INI profile backups.

## Sign-in and pairing

For an already paired console, connect from the dashboard. There is no need to re-register after installing this build.

1. If sign-in is needed, choose **Library → Sign In to PSN** and open PlayStation sign-in in your browser. Enter passwords and verification codes only on Sony’s site.
2. Copy the full address of the final redirect page into the masked field. Keep it private. Select **Verify Sign-In**. AwayPad checks the destination, code and state from the current browser attempt. Opening a new sign-in page invalidates the previous link.
3. For a different PSN account, create or select another profile first. A failed or mismatched sign-in keeps the existing credentials.
4. For a new console, choose its **Pair Console** action. Automatic PSN pairing is offered when discovery supplies an eligible console. To pair by code, open **Library → Pair Console**, supply an address and use the eight-digit link code from the console. The optional four-digit login PIN is separate. **Add Console Manually** can associate an address with an existing pairing.

Canceling a session PIN prompt stops the connection without requesting rest mode. Choosing **Verify and Connect** for a renamed PS5 can wake it. Only use this if you recognize the change.

## Compatibility and testing

SwiftUI runs in the existing Cocoa window. Qt still owns the application loop and session lifecycle. SwiftUI presents advanced settings, pairing, sign-in, profile switching and console PINs. Qt still runs the PSN requests, the detailed laptop input tester, the earlier More menu and some session prompts. Use the classic interface for legacy full-profile INI transfers, destructive account or console management and specialist controller mapping. Full-profile imports can replace existing settings. The native UI builds by default for ARM64 macOS targets of 14 or later with Ninja or Xcode. Packaged dependencies can require a newer OS. Check the deployment floor in the packaged app.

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

An optional argument to `test_macos_dashboard.sh` names a new directory for seventeen synthetic snapshots. Check both appearances, the compact sidebar, connection and welcome screens, Settings, Controls, Performance, Frame Timings, the stream panel, Advanced Settings, Profiles, sign-in, manual addresses, pairing, PIN requests and rename confirmation.

For a live check, verify the selected remote profile before connecting. Open and dismiss the panel, check that playback continues, and confirm Disconnect. Verify that the dashboard returns, the timing report is available when enabled and the saved profile is unchanged.
