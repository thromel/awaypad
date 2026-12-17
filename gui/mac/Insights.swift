// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import SwiftUI

struct ControlGuide: View {
    @ObservedObject var model: DashboardModel

    var body: some View {
        let layout = model.preferences["laptopProfile"] as? Int ?? 0
        Surface {
            Label(layout == 0 ? "Original bindings" : layout == 1 ? "Keyboard" : layout == 3 ? "Driving" : "Keyboard and pointer",
                  systemImage: "keyboard").font(.headline)
            Text("Test the sticks, triggers and buttons before connecting. Keyboard movement and pointer aiming are experimental. Keep a controller nearby.")
                .fixedSize(horizontal: false, vertical: true).foregroundStyle(.secondary)
            Button("Choose layout and test controls…") { model.send("laptop") }
                .buttonStyle(.borderedProminent).controlSize(.large).disabled(model.preview)
        }
        Surface {
            Text("Shortcuts").font(.headline)
            shortcut("Refresh PSN Hosts", "⌘R")
            shortcut("Settings", "⌘,")
            shortcut("Stream controls", "⌘O")
            shortcut("Disconnect and leave console awake", "⇧⌘D")
            shortcut("Laptop controls during play", "⇧⌘L")
            shortcut("Mute or unmute microphone", "⌘M")
            #if AWAYPAD_STANDALONE
            shortcut("Switch between on foot and driving", "⇧⌘G")
            shortcut("Show or hide stream statistics", "⇧⌘S")
            #endif
            shortcut("Toggle full screen", "⌃⌘F or F11")
        }
        if model.preview {
            Button("Preview stream controls") { model.send("previewHUD") }
        }
    }

    private func shortcut(_ action: String, _ keys: String) -> some View {
        HStack {
            Text(action)
            Spacer()
            Text(keys).font(.body.monospaced().weight(.medium)).padding(.vertical, 4).padding(.horizontal, 9)
                .background(.quaternary, in: RoundedRectangle(cornerRadius: 6))
        }.accessibilityElement(children: .combine)
    }
}

struct FrameReport: View {
    @ObservedObject var model: DashboardModel
    var body: some View {
        let recording = model.preferences["diagnostics"] as? Bool == true
        Surface {
            HStack {
                Label("Frame diagnostics", systemImage: "waveform.path.ecg").font(.headline)
                Spacer()
                Button("Settings") { model.send("settings") }.buttonStyle(.link)
            }
            Text(recording ? "Recording is enabled for the next compatible stream. The latest 4,096 frames stay in memory until you reconnect or quit." :
                    "Turn on frame diagnostics before connecting to review playback timing after a session.")
                .fixedSize(horizontal: false, vertical: true).foregroundStyle(.secondary)
            Divider()
            LabeledContent("Native Metal video", value: model.preferences["metalAvailable"] as? Bool != true ? "Unavailable" : model.preferences["nativeMetal"] as? Bool == true ? "Enabled when compatible" : "Off")
            LabeledContent("Frame delivery", value: model.preferences["prediction"] as? Bool == true ? "Predict recurring gaps" : "Immediate")
        }
        #if AWAYPAD_STANDALONE
        if model.report["underruns"] != nil {
            Surface {
                Label("Audio playback", systemImage: "waveform").font(.headline)
                metric("Buffer underruns", "underruns")
                metric("Missing input", "missingMs", " ms")
                metric("Concealed", "concealedMs", " ms")
                metric("Unfilled", "unfilledMs", " ms")
                metric("Audio discarded", "skippedMs", " ms")
                metric("Audio reserve target", "reserve", " ms")
            }
        }
        #endif
        if model.report["frames"] == nil {
            Surface {
                Label("No frame history yet", systemImage: "chart.xyaxis.line").font(.headline)
                Text("Enable recording before connecting. Export your timings before reconnecting.")
                    .foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
        } else {
            Surface {
                Text("Latest session").font(.headline)
                metric("Frames sampled", "frames")
                if (model.report["fps"] ?? 0) > 0 {
                    metric("Displayed frame rate", "fps", " fps")
                    metric("Display interval · 95th percentile", "interval", " ms")
                    #if AWAYPAD_STANDALONE
                    metric("Frame arrival to display · 95th percentile", "display", " ms")
                    metric("Input gaps over 50 ms", "arrivalGaps")
                    if (model.report["arrivalGaps"] ?? 0) > 0 { metric("Longest input gap", "maxGapMs", " ms") }
                    #else
                    metric("Queue entry to display · 95th percentile", "display", " ms")
                    #endif
                    metric("Long pauses over 50 ms", "gaps")
                    if model.report["waits"] != nil { metric("With a receive wait over 50 ms", "waits") }
                }
                metric("Frames repaired", "repaired")
                metric("Frames lost", "lost")
            }
        }
        Button("View frame timings…") { model.send("diagnostics") }
            .buttonStyle(.borderedProminent)
    }

    private func metric(_ title: String, _ key: String, _ unit: String = "") -> some View {
        let value = model.report[key] ?? 0
        return LabeledContent(title, value: value.formatted(.number.precision(.fractionLength(0...2))) + unit)
            .monospacedDigit()
    }
}
