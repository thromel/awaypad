// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import AppKit
import SwiftUI
import UniformTypeIdentifiers

struct FrameDetails: View {
    @ObservedObject var model: DashboardModel

    var body: some View {
        VStack(spacing: 0) {
            HStack {
                Label(model.sessionActive ? "Current session" : "Latest session", systemImage: "waveform.path.ecg")
                    .font(.headline)
                Spacer()
                Button("Refresh", systemImage: "arrow.clockwise") { refresh() }
                    .disabled(model.preview).keyboardShortcut("r")
            }.padding()
            Divider()
            #if AWAYPAD_STANDALONE
            if model.report["underruns"] != nil {
                GroupBox("Audio playback") {
                    VStack {
                        metric("Buffer underruns", "underruns")
                        metric("Missing input", "missingMs", " ms")
                        metric("Concealed", "concealedMs", " ms")
                        metric("Unfilled", "unfilledMs", " ms")
                        metric("Audio discarded", "skippedMs", " ms")
                        metric("Audio reserve target", "reserve", " ms")
                    }.padding(6)
                }.padding(.horizontal)
            }
            #endif
            if (model.report["frames"] ?? 0) > 0 {
                Form {
                    Section("Playback") {
                        metric("Frames sampled", "frames")
                        #if AWAYPAD_STANDALONE
                        metric("Decoded by VideoToolbox", "decoded")
                        metric("Submitted to Metal", "submitted")
                        metric("Awaiting display callback", "awaitingDisplay")
                        #endif
                        metric("Displayed on Metal", "presented")
                        metric("Distinct display rate", "fps", " fps")
                        metric("Intervals over 50 ms", "gaps")
                        #if !AWAYPAD_STANDALONE
                        metric("With a receive wait over 50 ms", "waits")
                        #endif
                    }
                    Section {
                        metric("Display interval", "interval", " ms")
                        #if AWAYPAD_STANDALONE
                        metric("Frame arrival to display", "display", " ms")
                        metric("Frame preparation and decode", "decode", " ms")
                        metric("Scheduling and Metal encoding", "prepare", " ms")
                        metric("Submission to display", "present", " ms")
                        #else
                        metric("First video packet to display", "packet", " ms")
                        metric("Queue entry to display", "display", " ms")
                        metric("Submission to GPU completion", "gpu", " ms")
                        #endif
                    } header: {
                        Text("95th percentile")
                    } footer: {
                        Text("Times are measured on this Mac. Missing stages appear as a dash.")
                    }
                    Section("Frame outcomes") {
                        #if AWAYPAD_STANDALONE
                        metric("Input gaps over 50 ms", "arrivalGaps")
                        if (model.report["arrivalGaps"] ?? 0) > 0 { metric("Longest input gap", "maxGapMs", " ms") }
                        metric("Metal callbacks without display", "rejected")
                        #endif
                        metric("Lost before decoding", "lost")
                        metric("Repaired", "repaired")
                        #if !AWAYPAD_STANDALONE
                        metric("Superseded in decoder", "superseded")
                        metric("Discarded by queue", "discarded")
                        metric("Dropped by Metal", "dropped")
                        metric("Repeated timestamps", "repeated")
                        metric("Composited fallback", "fallback")
                        metric("Interrupted", "interrupted")
                        #endif
                        metric("Skipped presentations", "skipCount")
                        metric("Failed", "failed")
                    }
                }.formStyle(.grouped)
            } else {
                ContentUnavailableView("No frame timings yet", systemImage: "chart.xyaxis.line",
                    description: Text("Enable frame recording in Settings → Performance before connecting."))
            }
            Divider()
            HStack {
                Text(model.notice.isEmpty ? "CSV includes relative video timings." : model.notice)
                    .font(.callout).foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                Spacer()
                Button("Close") { model.send("closeDiagnostics") }.keyboardShortcut(.cancelAction)
                Button("Export CSV…") { model.send("exportTimings") }
                    .disabled(model.preview || (model.report["frames"] ?? 0) <= 0)
                    .keyboardShortcut("s")
            }.padding()
        }
        .frame(minWidth: 450, idealWidth: 535, minHeight: 380, idealHeight: 570)
        .background(Color(nsColor: .windowBackgroundColor))
        .onAppear { refresh() }
    }

    private func refresh() {
        if !model.preview { model.send("refreshTimings") }
    }

    private func metric(_ label: String, _ key: String, _ suffix: String = "") -> some View {
        let value = model.report[key].map { $0.formatted(.number.precision(.fractionLength(0...2))) + suffix }
        return LabeledContent(label, value: value ?? "—").monospacedDigit()
    }
}

@MainActor
func saveFrameTimings(csv: String, model: DashboardModel) {
    guard !model.preview, (csv.hasPrefix("frame,segment,packet_us,") || csv.hasPrefix("arrival_us,decode_to_display_us,interval_us")),
          csv.split(separator: "\n", maxSplits: 1).count == 2 else {
        model.notice = "No frame timings to export."
        return
    }
    guard let window = NSApp.keyWindow, window.attachedSheet == nil else {
        model.notice = "Return to frame timings and try again."
        return
    }
    let panel = NSSavePanel()
    panel.allowedContentTypes = [.commaSeparatedText]
    panel.canCreateDirectories = true
    panel.nameFieldStringValue = "AwayPad-frames.csv"
    panel.beginSheetModal(for: window) { response in
        guard response == .OK, let url = panel.url, url.isFileURL else { return }
        // NSSavePanel prompts before approving replacement of an existing file.
        let replace = FileManager.default.fileExists(atPath: url.path)
        Task { @MainActor in
            let success = await Task.detached(priority: .utility) {
                writeFrameTimings(csv, to: url, replacing: replace)
            }.value
            model.notice = success ? "Frame timings saved." : "Couldn’t save the CSV. Try a new name or folder."
        }
    }
}

// A private sibling file makes the final move atomic. A new destination must
// remain unused between accepting the panel and committing the completed CSV.
func writeFrameTimings(_ csv: String, to url: URL, replacing: Bool) -> Bool {
    guard url.isFileURL, url.pathExtension.lowercased() == "csv", !csv.isEmpty else { return false }
    let folder = url.deletingLastPathComponent()
    var template = Array(folder.appendingPathComponent(".awaypad-frames.XXXXXX").path.utf8CString)
    let fd = mkstemp(&template)
    guard fd >= 0 else { return false }
    let file = FileHandle(fileDescriptor: fd, closeOnDealloc: true)
    let temp = String(cString: template)
    var moved = false
    defer { if !moved { unlink(temp) } }
    do {
        try file.write(contentsOf: Data(csv.utf8))
        try file.close()
        if replacing {
            var target = stat()
            guard lstat(url.path, &target) == 0 && (target.st_mode & S_IFMT) == S_IFREG else { return false }
        }
        moved = renamex_np(temp, url.path, replacing ? 0 : UInt32(RENAME_EXCL)) == 0
        return moved
    } catch {
        return false
    }
}
