<p align="center">
  <img src="docs/images/awaypad.svg" alt="" width="96" height="96">
</p>

<h1 align="center">AwayPad</h1>
<p align="center"><strong>Home console. Away game.</strong></p>
<p align="center">
  <a href="https://github.com/thromel/awaypad/releases/download/awaypad-1.10.1-preview.2/AwayPad-1.10.1-preview.2-macOS-arm64.dmg"><img src="docs/images/download-awaypad.svg" alt="Download AwayPad for Mac" width="280" height="48"></a>
</p>
<p align="center">
  <a href="https://github.com/thromel/awaypad/releases/tag/awaypad-1.10.1-preview.2">1.10.1 Preview 2</a> · Apple Silicon · macOS 27.2+ · 4.86 MiB<br>
  This preview is signed ad hoc. Apple hasn’t notarized it, so macOS may block it.
</p>
<p align="center">
  <a href="https://tanzimhromel.com/awaypad/">Overview</a> ·
  <a href="https://tanzimhromel.com/awaypad/macos-swiftui.html">Mac guide</a> ·
  <a href="https://tanzimhromel.com/awaypad/macos-native.html#metal-vs-vulkan">Benchmarks</a> ·
  <a href="docs/macos-swiftui.md#package-the-native-application">Build and package</a>
</p>

AwayPad is an open-source PS5 Remote Play client for Apple Silicon Macs. Connect to your home console over PlayStation Network, even when you’re away. It’s an independent fork of [chiaki-ng](https://github.com/chiaki-ng/chiaki-ng) built on [Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki).

- **Core Audio** can bridge short interruptions of up to 80 ms, then fade back into live audio.
- **Native Metal video** displays compatible SDR frames directly from VideoToolbox.
- **Frame diagnostics** show where a pause first appeared, from packet arrival to the screen. You can compare immediate delivery with prediction for recurring pauses.
- **PSN reconnection** can verify a renamed PS5 against your saved registration.

On an M5 Pro, median 1080p render time dropped from **5.955 ms with Vulkan to 0.696 ms with Metal** in an offscreen test. That’s an **8.56×** rendering speedup. [Remote playback results](https://tanzimhromel.com/awaypad/macos-native.html#remote-playback-over-psn) cover a separate live session. Neither test measures controller-to-screen latency.

## Build on a Mac

The default local build uses SwiftUI, AppKit, VideoToolbox, Metal, Core Audio and Game Controller. Read the [standalone Mac build guide](docs/macos-swiftui.md) for prerequisites and offline tests.

```sh
git clone --recurse-submodules https://github.com/thromel/awaypad.git
cd awaypad
./script/build_and_run.sh --build-only
```

The script runs tests and stages a locally signed `build/standalone/AwayPad Native.app`. Use `./script/build_and_run.sh --classic --build-only` to build the previous cross-platform version. Both commands leave installed apps in place. **AwayPad shares your chiaki-ng profile.** Close chiaki-ng before launching. Auto-connect can wake your PS5.

To preview the documentation locally, see [Building the documentation](docs/diy/builddocs.md).

## Credits and license

[Florian Märkl](https://git.sr.ht/~thestr4ng3r/) created [Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki). [Street Pea](https://github.com/streetpea) and the [chiaki-ng contributors](https://github.com/chiaki-ng/chiaki-ng/graphs/contributors) continued that work from Chiaki 2.1.1. [thromel](https://github.com/thromel) maintains AwayPad for Apple Silicon. See the [upstream README](https://github.com/chiaki-ng/chiaki-ng#readme) for chiaki-ng releases and community links.

Copyright © the respective Chiaki, chiaki-ng and AwayPad contributors. Distributed under the [GNU AGPL version 3](COPYING) with [additional permission for OpenSSL](LICENSES/AGPL-3.0-only-OpenSSL.txt). Third-party components retain their own licenses.

AwayPad is independent of Sony Interactive Entertainment LLC and has no official endorsement or certification.
