// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import SwiftUI

// The SwiftUI property wrapper also works with the standalone Swift toolchain.
private typealias SettingsState<Value> = SwiftUI.State<Value>

struct AwayPadPreferences: View {
    @ObservedObject var model: DashboardModel

    private enum Pane: String, CaseIterable {
        case video = "Video"
        case session = "Session"
        case controls = "Controls"
        case performance = "Performance"
    }

    // Preserve only explicit edits. Untouched controls continue to follow the
    // live stream menu and the other settings windows.
    private struct Edit {
        let previous: NSNumber
        let next: NSNumber
    }

    @SettingsState private var pane = Pane.video
    @SettingsState private var edits: [String: Edit] = [:]
    @SettingsState private var editingProfile = ""
    @SettingsState private var customRate: Int?
    @SettingsState private var showNotice = false

    private var profile: String { model.preferences["profileToken"] as? String ?? "" }
    private var current: [String: NSNumber] { model.preferences.compactMapValues { $0 as? NSNumber } }
    private var dirty: Bool { !edits.isEmpty }
    private var conflict: Bool {
        dirty && (profile != editingProfile || edits.contains { current[$0.key] != $0.value.previous })
    }

    var body: some View {
        VStack(spacing: 0) {
            Picker("Settings", selection: $pane) {
                ForEach(Pane.allCases, id: \.self) { item in
                    Text(item.rawValue).tag(item)
                }
            }
            .labelsHidden()
            .pickerStyle(.segmented)
            .padding(.horizontal, 20)
            .padding(.vertical, 14)

            if profile.isEmpty {
                ContentUnavailableView("Settings unavailable", systemImage: "gearshape")
            } else {
                Form {
                    switch pane {
                    case .video: video
                    case .session: session
                    case .controls: controls
                    case .performance: performance
                    }
                }
                .formStyle(.grouped)
                .id(pane)
            }
            Divider()
            footer
        }
        .frame(minWidth: 520, minHeight: 420)
        .background(Color(nsColor: .windowBackgroundColor))
        .onChange(of: profile) { _, _ in discard() }
        .onChange(of: current) { _, updated in
            // Acknowledge applied edits without discarding a newer change.
            edits = edits.filter { updated[$0.key] != $0.value.next }
        }
        .onDisappear { discard() }
    }

    @ViewBuilder private var video: some View {
        Section {
            Picker("Resolution", selection: number("resolution")) {
                ForEach([360, 540, 720, 1080], id: \.self) { height in
                    Text("\(String(height))p").tag(height)
                }
            }
            .pickerStyle(.segmented)
            Picker("Frame rate", selection: number("fps")) {
                Text("30 fps").tag(30)
                Text("60 fps").tag(60)
            }
            .pickerStyle(.segmented)
            Picker("Codec", selection: number("codec")) {
                Text("H.264").tag(0)
                Text("HEVC (H.265)").tag(1)
                if flag("hdrAvailable").wrappedValue {
                    Text("HEVC HDR").tag(2)
                }
            }
        } header: {
            Label("Remote PS5", systemImage: "play.tv")
        } footer: {
            Text("Video changes apply to the next remote PS5 session. Local and PS4 settings stay separate.")
        }

        Section {
            Picker("Bitrate", selection: autoRate) {
                Text("Auto · \(mbps(defaultRate))").tag(true)
                Text("Custom").tag(false)
            }
            .pickerStyle(.segmented)
            if !autoRate.wrappedValue {
                LabeledContent("Target") {
                    Slider(value: slider("bitrate", unit: 1_000), in: 2_000...100_000)
                        .accessibilityLabel("Target bitrate")
                        .accessibilityValue(mbps(value("bitrate")))
                    Text(mbps(value("bitrate")))
                        .monospacedDigit()
                        .frame(minWidth: 78, alignment: .trailing)
                    Stepper("Target bitrate", value: number("bitrate"), in: 2_000...100_000, step: 1_000)
                        .labelsHidden()
                }
            }
        } header: {
            Label("Bandwidth", systemImage: "network")
        } footer: {
            Text(autoRate.wrappedValue
                 ? "Auto picks a target from the resolution. Actual usage varies with the scene."
                 : "Higher targets can improve detail. If the connection can’t keep up, video may stutter.")
        }
    }

    @ViewBuilder private var session: some View {
        Section {
            LabeledContent("Stream volume") {
                Slider(value: slider("volume"), in: 0...128)
                    .accessibilityLabel("Stream volume")
                    .accessibilityValue(volume)
                Text(volume).monospacedDigit().frame(width: 48, alignment: .trailing)
            }
            Toggle("Start with microphone unmuted", isOn: flag("startMicUnmuted"))
        } header: {
            Label("Audio", systemImage: "speaker.wave.2")
        } footer: {
            Text("Apply updates volume during play. The microphone setting takes effect on the next connection.")
        }

        Section {
            #if AWAYPAD_STANDALONE
            Toggle("Start streams in full screen", isOn: flag("startFullscreen"))
            #endif
            Picker("When closing the game window", selection: number("disconnectAction")) {
                Text("Ask every time").tag(2)
                Text("Leave console on").tag(0)
                Text("Put console in rest mode").tag(1)
            }
            Picker("When this Mac sleeps", selection: number("suspendAction")) {
                Text("Leave console on").tag(0)
                Text("Put console in rest mode").tag(1)
            }
        } header: {
            Label("Connection", systemImage: "power")
        } footer: {
            Text("Use ⇧⌘D to disconnect and leave your console awake for this session. Manage automatic connection in Advanced.")
        }
    }

    @ViewBuilder private var controls: some View {
        Section {
            LabeledContent("Layout", value: layoutName)
            Toggle("Use keyboard as controller", isOn: flag("keyboard"))
                .disabled(value("laptopProfile") != 0)
            #if AWAYPAD_STANDALONE
            Toggle(value("laptopProfile") >= 2 ? "Option-drag to use the controller touchpad" : "Drag to use the controller touchpad", isOn: flag("mouseTouch"))
            #else
            Toggle("Drag to use the controller touchpad", isOn: flag("mouseTouch"))
            #endif
            Button("Preview and choose layout…") { model.send("laptop") }
                .disabled(dirty)
        } header: {
            Label("Keyboard and pointer", systemImage: "keyboard")
        } footer: {
            #if AWAYPAD_STANDALONE
            Text("During play, ⇧⌘G switches between on foot and driving. Choose Stream → Use Saved Layout to switch back.")
            #else
            Text(value("laptopProfile") == 0
                 ? "Your saved key bindings stay in place. Keyboard and touchpad switches apply on the next connection."
                 : "Laptop layouts always accept keyboard input. The keyboard switch only affects your original bindings.")
            #endif
        }

        Section {
            Toggle("Hide pointer during play", isOn: flag("hideCursor"))
            Toggle("Allow controller input in the background", isOn: flag("backgroundController"))
        } header: {
            Label("During play", systemImage: "gamecontroller")
        }
    }

    @ViewBuilder private var performance: some View {
        Section {
            if model.sessionActive {
                LabeledContent("Video output", value: flag("metalActive").wrappedValue
                               ? "Native Metal" : "Native Metal inactive")
            }
            #if !AWAYPAD_STANDALONE
            Toggle("Use native Metal this launch", isOn: flag("nativeMetal"))
                .disabled(!flag("metalAvailable").wrappedValue)
            #endif
            Toggle("Predict recurring gaps", isOn: flag("prediction"))
        } header: {
            Label("Frame delivery", systemImage: "display")
        } footer: {
            Text(metalHint + " Prediction can hold a frame for up to 50 ms. Changes to prediction apply on reconnect.")
        }

        Section {
            Toggle("Show stream statistics", isOn: flag("showStats"))
            Toggle("Record frame timings in memory", isOn: flag("diagnostics"))
            Button("View timings and export…") { model.send("diagnostics") }
                .disabled(dirty)
        } header: {
            Label("Diagnostics", systemImage: "waveform.path.ecg")
        } footer: {
            #if AWAYPAD_STANDALONE
            Text("⇧⌘S toggles statistics for this session. The counters show video gaps over 50 ms and unfilled audio in milliseconds. Recording starts on reconnect.")
            #else
            Text("Recording keeps recent display timings in memory. Changes apply on reconnect.")
            #endif
        }
    }

    private var footer: some View {
        VStack(alignment: .leading, spacing: 10) {
            if conflict {
                Label("Settings changed elsewhere. Revert to load the latest values.", systemImage: "exclamationmark.triangle")
            } else if showNotice && !model.notice.isEmpty {
                Text(model.notice)
            } else if dirty {
                Text("Apply or revert your edits before opening another settings window.")
                    .foregroundStyle(.secondary)
            }
            HStack {
                Button("Advanced…") { model.send("advanced") }
                    .disabled(dirty || (model.route != "library" && model.route != "stream"))
                    .help("Open advanced video, network, console and profile settings.")
                Spacer()
                if dirty {
                    Button("Revert") { discard() }
                }
                Button(dirty ? "Cancel" : "Close") {
                    discard()
                    model.send("closeSettings")
                }
                .keyboardShortcut(.cancelAction)
                Button("Apply") { save() }
                    .keyboardShortcut(.defaultAction)
                    .disabled(!dirty || conflict)
            }
        }
        .padding(.horizontal, 20)
        .padding(.vertical, 14)
    }

    private var layoutName: String {
        switch value("laptopProfile") {
        case 1: return "Keyboard"
        case 2: return "Keyboard + pointer camera"
        case 3: return "Driving"
        default: return "Original bindings"
        }
    }

    private var metalHint: String {
        #if AWAYPAD_STANDALONE
        return "VideoToolbox sends decoded frames directly to Metal."
        #else
        if !flag("metalAvailable").wrappedValue {
            return "Native Metal is unavailable with the OpenGL renderer."
        }
        if !flag("directMapping").wrappedValue {
            return "Enable direct mapping in Advanced to use native Metal and gap prediction."
        }
        return "Native Metal is available for compatible 60 fps SDR streams over PSN."
        #endif
    }

    private var defaultRate: Int {
        let rates = model.preferences["autoRates"] as? [String: NSNumber]
        return rates?[String(value("resolution"))]?.intValue ?? 0
    }

    private var autoRate: Binding<Bool> {
        Binding(get: { value("bitrate") == 0 }, set: { automatic in
            if automatic {
                customRate = value("bitrate")
                set("bitrate", 0)
            } else {
                set("bitrate", NSNumber(value: customRate ?? defaultRate))
            }
        })
    }

    private func mbps(_ rate: Int) -> String {
        (Double(rate) / 1000).formatted(.number.precision(.fractionLength(0...3))) + " Mbps"
    }

    private var volume: String {
        (Double(value("volume")) / 128).formatted(.percent.precision(.fractionLength(0)))
    }

    private func value(_ key: String) -> Int {
        (edits[key]?.next ?? model.preferences[key] as? NSNumber)?.intValue ?? 0
    }

    private func number(_ key: String) -> Binding<Int> {
        Binding(get: { value(key) }, set: { set(key, NSNumber(value: $0)) })
    }

    private func slider(_ key: String, unit: Int = 1) -> Binding<Double> {
        Binding(get: { Double(value(key)) }, set: { raw in
            let rounded = Int((raw / Double(unit)).rounded()) * unit
            set(key, NSNumber(value: rounded))
        })
    }

    private func flag(_ key: String) -> Binding<Bool> {
        Binding(get: { value(key) != 0 }, set: { set(key, NSNumber(value: $0)) })
    }

    private func set(_ key: String, _ next: NSNumber) {
        guard let saved = current[key] else { return }
        showNotice = false
        if !dirty { editingProfile = profile }
        let previous = edits[key]?.previous ?? saved
        edits[key] = saved == next ? nil : Edit(previous: previous, next: next)
    }

    private func discard() {
        edits.removeAll()
        customRate = nil
        showNotice = false
    }

    private func save() {
        guard dirty, !conflict else { return }
        var changes: [String: Any] = edits.mapValues(\.next)
        changes["profileToken"] = editingProfile
        changes["expected"] = edits.mapValues(\.previous)
        showNotice = true
        model.send("savePreferences", changes)
    }
}
