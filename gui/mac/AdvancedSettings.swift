// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import SwiftUI
import UniformTypeIdentifiers

private typealias Draft<Value> = SwiftUI.State<Value>

struct AdvancedOption: Identifiable {
    let id: String
    let group: String
    let label: String
    let value: Any
    let data: [String: Any]

    init?(_ row: [String: Any]) {
        guard let key = row["key"] as? String, let group = row["group"] as? String,
              let label = row["label"] as? String, let value = row["value"] else { return nil }
        id = key
        self.group = group
        self.label = label
        self.value = value
        data = row
    }

    func matches(_ other: Any) -> Bool { (value as? NSObject)?.isEqual(other) == true }
}

struct AdvancedSettings: View {
    @ObservedObject var setup: ConsoleSetup
    @Draft private var selection: String?
    @Draft private var importing = false
    @Draft private var exporting = false
    @Draft private var reviewing = false
    @Draft private var search = ""
    @Draft private var edits: [String: Any] = [:]
    @Draft private var selectedConsole = -1
    @Draft private var pin = ""
    @Draft private var keyName = ""
    @Draft private var bindingIndex = 0
    @Draft private var profile = ""
    @Draft private var createProfile = false
    @Draft private var newName = ""

    private let options: [AdvancedOption]
    private let groups: [String]

    init(setup: ConsoleSetup) {
        self.setup = setup
        let fields = (setup.data["fields"] as? [[String: Any]] ?? []).compactMap(AdvancedOption.init)
        options = fields
        var names = [String]()
        for field in fields where !names.contains(field.group) { names.append(field.group) }
        groups = setup.advanced ? names + ["Bindings", "Consoles", "Profiles"] : ["Profiles"]
    }

    private var current: String { selection ?? groups.first ?? "" }
    private var hidden: [String] { setup.data["hidden"] as? [String] ?? [] }
    private var profiles: [String] { setup.data["profiles"] as? [String] ?? [] }
    private var bindings: [[String: Any]] { setup.data["bindings"] as? [[String: Any]] ?? [] }
    private var query: String { search.trimmingCharacters(in: .whitespacesAndNewlines) }
    private var visibleOptions: [AdvancedOption] {
        options.filter { reviewing ? edits[$0.id] != nil : query.isEmpty ? $0.group == current :
            ($0.group + " " + $0.label).localizedCaseInsensitiveContains(query) }
    }
    private var custom: Bool { !reviewing && query.isEmpty && ["Profiles", "Bindings", "Consoles"].contains(current) }
    private var requestedName: String { createProfile ? newName.trimmingCharacters(in: .whitespacesAndNewlines) : profile }

    var body: some View {
        HStack(spacing: 0) {
            if setup.advanced {
                VStack(spacing: 8) {
                    TextField("Find a setting", text: $search).textFieldStyle(.roundedBorder)
                        .padding(.horizontal, 12).padding(.top, 14)
                    ScrollView {
                        VStack(spacing: 3) {
                            ForEach(groups, id: \.self) { group in
                                Button {
                                    selection = group
                                    search = ""
                                    reviewing = false
                                } label: {
                                    Label(group, systemImage: symbol(group))
                                        .frame(maxWidth: .infinity, alignment: .leading)
                                        .padding(.vertical, 7).padding(.horizontal, 10)
                                        .background(current == group && query.isEmpty ? Color.teal.opacity(0.18) : .clear,
                                                    in: RoundedRectangle(cornerRadius: 8))
                                        .contentShape(Rectangle())
                                }.buttonStyle(.plain)
                                    .accessibilityAddTraits(current == group ? .isSelected : [])
                            }
                        }.padding(.horizontal, 10)
                    }
                    Divider()
                    Menu("Presets") {
                        Button("Import and Review…") { importing = true }
                        Button("Export Saved Settings…") { exporting = true }
                    }
                    .help("Numeric settings only. Excludes your sign-in, profile, devices and privacy choices.")
                    .disabled(!edits.isEmpty || setup.preview || setup.busy)
                    .padding(.horizontal, 14).padding(.bottom, 12)
                }.frame(width: 208)
                Divider()
            }
            VStack(spacing: 0) {
                HStack {
                    Text(reviewing ? "Review preset" : query.isEmpty ? current : "Search results").font(.title2.bold())
                    Spacer()
                    if !edits.isEmpty {
                        if !reviewing { Button("Review (\(edits.count))") { reviewing = true } }
                        Button("Revert") { edits.removeAll(); reviewing = false; setup.message = "" }
                    }
                }.padding(18)
                Divider()
                Form {
                    if custom {
                        if setup.data["streaming"] as? Bool == true {
                            Text("Disconnect before managing profiles, consoles or keyboard bindings.")
                        } else if !edits.isEmpty {
                            Text("Apply or revert your other changes before editing this section.")
                        } else if current == "Profiles" { profilePane }
                        else if current == "Bindings" { bindingPane }
                        else { consolePane }
                    } else if visibleOptions.isEmpty {
                        ContentUnavailableView.search(text: query)
                    } else {
                        ForEach(groups, id: \.self) { group in
                            let rows = visibleOptions.filter { $0.group == group }
                            if !rows.isEmpty {
                                Section {
                                    ForEach(rows) { field in option(field) }
                                    #if !AWAYPAD_STANDALONE
                                    if group == "Privacy" && query.isEmpty {
                                        Button("Open Log Folder…") { setup.submit("logs") }
                                            .disabled(setup.data["streaming"] as? Bool == true)
                                    }
                                    #endif
                                } header: {
                                    if !query.isEmpty || reviewing { Text(group) }
                                } footer: {
                                    if let hint = hint(group) { Text(hint) }
                                }
                            }
                        }
                    }
                }.formStyle(.grouped).disabled(setup.busy).id(query.isEmpty ? current : "results")
                Divider()
                SetupFooter(setup: setup, label: buttonLabel, enabled: canSubmit, action: submit)
            }
        }
        .background(Color(nsColor: .windowBackgroundColor))
        .onAppear {
            let preferred = ["consoles": "Consoles", "display": "Display", "scaling": "Scaling", "color": "Color mapping"][setup.page]
            selection = preferred ?? groups.first
            profile = setup.data["profile"] as? String ?? ""
            selectedConsole = setup.data["automatic"] as? Int ?? -1
        }
        .onChange(of: search) { _, _ in reviewing = false }
        .onChange(of: edits.count) { _, count in if count == 0 { reviewing = false } }
        .fileExporter(isPresented: $exporting, document: exporting ? AdvancedPreset(options: options) : nil,
                      contentType: .json, defaultFilename: "AwayPad Preset") { result in
            switch result {
            case .success: setup.message = "Preset saved."
            case .failure: setup.message = "Couldn’t save the preset."
            }
        }
        .fileImporter(isPresented: $importing, allowedContentTypes: [.json]) { result in
            guard case .success(let url) = result else { return }
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            do {
                guard try url.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile == true else {
                    throw AdvancedPreset.Failure.invalid
                }
                let file = try FileHandle(forReadingFrom: url)
                defer { try? file.close() }
                edits = try AdvancedPreset.changes(file.read(upToCount: 65537) ?? Data(), options: options)
                reviewing = !edits.isEmpty
                setup.message = reviewing ? "Review these edits before applying." : "This preset matches your settings."
            } catch { setup.message = "Choose a compatible AwayPad preset. Nothing was applied." }
        }
        .onChange(of: selectedConsole) { _, _ in pin = "" }
        .onChange(of: bindingIndex) { _, _ in keyName = "" }
    }

    private func symbol(_ group: String) -> String {
        switch group {
        case "Profiles": return "person.crop.circle"
        case "Bindings": return "keyboard"
        case "Consoles", "Controller": return "gamecontroller"
        case "Network": return "network"
        case "Audio": return "speaker.wave.2"
        case "Rendering", "Scaling": return "cpu"
        case "Privacy": return "eye.slash"
        case "Playback", "Display": return "display"
        default: return group.hasPrefix("PS") ? "play.tv" : "slider.horizontal.3"
        }
    }

    private func hint(_ group: String) -> String? {
        switch group {
        case "Rendering": return "The fallback renderer takes effect after restarting. Choose Custom to tune libplacebo processing. The Metal video path uses its own scaling."
        case "Privacy": return "Keep log redaction enabled when using verbose diagnostics."
        case "Network": return "These settings affect how the client handles Remote Play traffic. Changes apply on reconnect."
        case "Display": return "Enter 0 for automatic values or −1 for infinite contrast."
        case "Playback": return "Window settings apply to the next connection."
        default: return group.hasPrefix("PS") ? "Use 0 for Auto, or enter 2,000–100,000 kbps. Configure remote PS5 video in Settings → Video." : nil
        }
    }

    private func change(_ field: AdvancedOption, to value: Any) {
        if field.matches(value) { edits.removeValue(forKey: field.id) }
        else { edits[field.id] = value }
    }

    @ViewBuilder private func option(_ field: AdvancedOption) -> some View {
        let value = edits[field.id] ?? field.value
        switch field.data["kind"] as? String {
        case "switch":
            Toggle(field.label, isOn: Binding(get: { value as? Bool ?? false }, set: { change(field, to: $0) }))
        case "choice":
            let values = field.data["values"] as? [NSObject] ?? []
            let labels = field.data["titles"] as? [String] ?? []
            let index = values.firstIndex(where: { $0.isEqual(value) }) ?? -1
            Picker(field.label, selection: Binding(get: { index }, set: { i in
                if values.indices.contains(i) { change(field, to: values[i]) }
            })) {
                if index == -1 { Text("Current value").tag(-1) }
                ForEach(labels.indices, id: \.self) { i in Text(labels[i]).tag(i) }
            }
        default:
            let low = field.data["min"] as? Double ?? 0
            let high = field.data["max"] as? Double ?? 1
            let step = field.data["step"] as? Double ?? 1
            let number = Binding<Double>(get: { (value as? NSNumber)?.doubleValue ?? low }, set: {
                guard $0.isFinite else { return }
                change(field, to: $0)
            })
            LabeledContent(field.label) {
                TextField(field.label, value: number, format: .number.precision(.fractionLength(0...4)))
                    .labelsHidden().multilineTextAlignment(.trailing).frame(width: 100)
                Stepper(field.label, value: number, in: low...high, step: step).labelsHidden()
            }.help("Range \(low.formatted()) to \(high.formatted())")
        }
    }

    @ViewBuilder private var profilePane: some View {
        Section("Active profile") {
            Picker("Profile", selection: $profile) {
                Text("Default").tag("")
                ForEach(profiles, id: \.self) { name in Text(name).tag(name) }
            }.disabled(createProfile)
            Toggle("Create a new profile", isOn: $createProfile)
            if createProfile { TextField("Name", text: $newName) }
        }
        Text("Each profile keeps its own consoles and sign-in. Switching profiles can start an automatic connection and wake a console.").foregroundStyle(.secondary)
    }

    @ViewBuilder private var bindingPane: some View {
        if !bindings.isEmpty {
            Section("Keyboard") {
                Picker("Controller input", selection: $bindingIndex) {
                    ForEach(bindings.indices, id: \.self) { i in
                        Text(bindings[i]["buttonName"] as? String ?? "").tag(i)
                    }
                }
                LabeledContent("Current key", value: bindings[bindingIndex]["keyName"] as? String ?? "")
                TextField("New key", text: $keyName, prompt: Text("W, Space or Left"))
            }
            Text("Use one key without modifiers. The laptop layout can override individual bindings.").foregroundStyle(.secondary)
        }
    }

    @ViewBuilder private var consolePane: some View {
        if !hidden.isEmpty {
            Section("Hidden consoles") {
                ForEach(hidden.indices, id: \.self) { i in
                    LabeledContent(hidden[i]) {
                        Button("Show") { setup.submit("unhide", ["index": i]) }
                            .disabled(setup.data["streaming"] as? Bool == true)
                    }
                }
            }
        }
        Section("Connect on launch") {
            Picker("Console", selection: $selectedConsole) {
                Text("Off").tag(-1)
                ForEach(setup.labels.indices, id: \.self) { i in Text(setup.labels[i]).tag(i) }
            }
            if selectedConsole >= 0 {
                Text("Auto-connect can wake this console on launch.")
                SecureField("New login PIN", text: $pin, prompt: Text("Optional · 4 digits"))
                Text("Saving a PIN only changes the selected console’s PIN. It leaves the automatic connection choice unchanged.")
                    .foregroundStyle(.secondary)
            }
        }
    }

    private var buttonLabel: String {
        if !custom || !edits.isEmpty { return "Apply" }
        switch current {
        case "Profiles": return createProfile ? "Create and Switch" : "Switch Profile"
        case "Bindings": return "Save Binding"
        default: return pin.isEmpty ? "Save Auto-Connect" : "Save PIN"
        }
    }
    private var canSubmit: Bool {
        if !edits.isEmpty { return true }
        guard custom, setup.data["streaming"] as? Bool != true else { return false }
        switch current {
        case "Profiles": return (!createProfile || !requestedName.isEmpty) && requestedName != setup.data["profile"] as? String
        case "Bindings": return bindings.indices.contains(bindingIndex) && !keyName.isEmpty
        default: return pin.isEmpty ? selectedConsole != setup.data["automatic"] as? Int : ConsoleSetup.digits(pin, count: 4)
        }
    }

    private func submit() {
        guard canSubmit else { return }
        if !edits.isEmpty {
            var expected: [String: Any] = [:]
            for row in options where edits[row.id] != nil { expected[row.id] = row.value }
            setup.submit("apply", ["edits": edits, "expected": expected])
        } else if current == "Profiles" {
            setup.submit("profile", ["name": requestedName, "create": createProfile])
        } else if current == "Bindings" {
            setup.submit("binding", ["index": bindingIndex, "key": keyName,
                                     "previous": bindings[bindingIndex]["keyName"] as? String ?? ""])
        } else if pin.isEmpty {
            setup.submit("automatic", ["index": selectedConsole])
        } else {
            setup.submit("consolePin", ["index": selectedConsole, "pin": pin])
            pin = ""
        }
    }
}
