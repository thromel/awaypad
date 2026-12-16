// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import SwiftUI

private typealias Local<Value> = SwiftUI.State<Value>

// One object per window. Secrets are local to the secure fields and only
// travel towards the engine on an explicit submit.
@MainActor
final class ConsoleSetup: ObservableObject {
    let id: Int
    let page: String
    let data: [String: Any]
    let preview: Bool
    var dispatch: (([String: Any]) -> Void)?
    @Published var busy = false
    @Published var message = ""

    init(_ data: [String: Any], preview: Bool) {
        self.data = data
        self.page = data["page"] as? String ?? ""
        self.id = data["id"] as? Int ?? 0
        self.preview = preview
    }
    var labels: [String] { data["labels"] as? [String] ?? [] }
    var advanced: Bool { ["advanced", "consoles", "display", "scaling", "color"].contains(page) }
    var title: String {
        switch page {
        case "manual": return "Add Console Address"
        case "pair": return "Pair Console"
        case "pin": return "Unlock Console"
        case "signIn": return "Sign In to PSN"
        case "rename": return "Verify Renamed PS5"
        case "profiles": return "Profiles"
        default: return "Advanced Settings"
        }
    }
    func submit(_ op: String, _ values: [String: Any] = [:]) {
        guard !busy || op == "cancel" else { return }
        if preview && op != "cancel" {
            message = "Offline Preview keeps your account, consoles and settings unchanged."
            return
        }
        busy = true
        message = ""
        var payload = values
        payload["id"] = id
        payload["op"] = op
        dispatch?(payload)
    }
    func status(_ data: [String: Any]) {
        guard data["id"] as? Int == id else { return }
        busy = data["busy"] as? Bool ?? false
        message = data["message"] as? String ?? ""
    }
    static func digits(_ code: String, count: Int) -> Bool {
        code.utf8.count == count && code.utf8.allSatisfy { (48...57).contains($0) }
    }
}

struct SetupFooter: View {
    @ObservedObject var setup: ConsoleSetup
    var label: String
    var enabled: Bool
    var action: () -> Void

    var body: some View {
        HStack(spacing: 12) {
            if setup.busy { ProgressView().controlSize(.small) }
            Text(setup.message.isEmpty && setup.preview ? "Offline Preview" : setup.message)
                .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            Spacer(minLength: 8)
            Button("Cancel") { setup.submit("cancel") }.keyboardShortcut(.cancelAction)
            Button(label, action: action).keyboardShortcut(.defaultAction)
                .disabled(setup.busy || !enabled)
        }
        .padding(16)
    }
}

struct ConsoleSetupView: View {
    @ObservedObject var setup: ConsoleSetup
    @Local private var address = ""
    @Local private var pin = ""
    @Local private var consolePin = ""
    @Local private var account = ""
    @Local private var redirect = ""
    @Local private var index = -1
    @Local private var target = 1000100
    @Local private var saved = false
    @Local private var opened = false
    @Local private var automatic = false

    private var selectedHost: Bool { setup.data["selectedHost"] as? Bool == true }
    private var hasAccount: Bool { setup.data["hasAccount"] as? Bool == true }
    private var savedAccount: Bool { target != 800 && saved && hasAccount }
    private var host: String { address.trimmingCharacters(in: .whitespacesAndNewlines) }
    private var symbol: String {
        switch setup.page {
        case "signIn": return "person.badge.key.fill"
        case "pin": return "lock.fill"
        case "manual": return "network"
        case "rename": return "checkmark.shield.fill"
        default: return "gamecontroller.fill"
        }
    }

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 14) {
                Image(systemName: symbol).font(.title).foregroundStyle(.teal)
                    .frame(width: 52, height: 52)
                    .background(.teal.opacity(0.12), in: RoundedRectangle(cornerRadius: 14))
                VStack(alignment: .leading, spacing: 3) {
                    Text(setup.title).font(.title2.bold())
                    Text(setup.preview ? "Sample data only. Don’t enter real credentials." :
                            setup.page == "signIn" ? "Use the account linked to your console." : "PlayStation Remote Play")
                        .foregroundStyle(.secondary)
                }
                Spacer()
            }.padding(20)
            Divider()
            Form {
                switch setup.page {
                case "signIn": signIn
                case "manual": manual
                case "pair": pairing
                case "pin":
                    Section("The console needs its four-digit login passcode.") {
                        SecureField("Login PIN", text: $pin)
                        Text("Cancel stops this connection and leaves the console awake.").foregroundStyle(.secondary)
                    }
                case "rename":
                    Section("Did you rename your PS5?") {
                        Text("PSN found one PS5 under another name. Continue only if you renamed it. AwayPad will check its hardware address before streaming. This may wake the console.")
                    }
                default: EmptyView()
                }
            }.formStyle(.grouped).disabled(setup.busy)
            Divider()
            SetupFooter(setup: setup, label: submitLabel, enabled: valid, action: submit)
        }
        .background(Color(nsColor: .windowBackgroundColor))
        .onAppear {
            target = setup.data["ps5"] as? Bool == false ? 1000 : 1000100
            saved = hasAccount
            automatic = setup.data["canAutoPair"] as? Bool == true
        }
        .onDisappear { clear() }
    }

    @ViewBuilder private var signIn: some View {
        Section {
            Button("Open PlayStation sign-in", systemImage: "safari") {
                redirect = ""
                opened = true
                setup.submit("browser")
            }.buttonStyle(.borderedProminent).controlSize(.large)
        } header: { Text("1   Sign in with your browser") }
        footer: { Text("Enter your password and verification codes only on Sony’s site.") }
        Section {
            SecureField("Final URL", text: $redirect, prompt: Text("Paste the entire address"))
                .disabled(!opened)
        } header: { Text("2   Copy the address of the final redirect page") }
        footer: {
            Text("The page may be blank. Use the most recent tab and keep this link private. Use Profiles to sign in with a different account.")
        }
    }

    @ViewBuilder private var manual: some View {
        Section("Connection") {
            TextField("Address", text: $address, prompt: Text("Hostname or IP address"))
            Picker("Console", selection: $index) {
                Text("Pair on first connection").tag(-1)
                ForEach(setup.labels.indices, id: \.self) { i in Text(setup.labels[i]).tag(i) }
            }
        }
        Text("Use this for a console reachable at a known address. PSN connections don’t require a manual address.")
            .foregroundStyle(.secondary)
    }

    @ViewBuilder private var pairing: some View {
        if setup.data["canAutoPair"] as? Bool == true {
            Section {
                Picker("Pairing", selection: $automatic) {
                    Text("Automatic via PSN").tag(true)
                    Text("Link code").tag(false)
                }.pickerStyle(.segmented)
                if automatic {
                    Text("Use your existing PSN sign-in. Automatic pairing may wake your console. For PS4, use your primary console.")
                }
            }
        }
        if !automatic {
            Section("Console") {
                if !selectedHost {
                    TextField("Address", text: $address, prompt: Text("Hostname or IP address"))
                }
                Picker("System", selection: $target) {
                    Text("PS5").tag(1000100)
                    Text("PS4 · 8.0 or later").tag(1000)
                    Text("PS4 · 7.x").tag(900)
                    Text("PS4 · earlier than 7.0").tag(800)
                }
                if hasAccount && target != 800 { Toggle("Use signed-in account", isOn: $saved) }
                if !savedAccount {
                    SecureField(target == 800 ? "PSN online ID" : "Base64 account ID", text: $account)
                }
            }
            Section {
                SecureField("Link code", text: $pin, prompt: Text("8 digits"))
                SecureField("Save login PIN", text: $consolePin, prompt: Text("Optional · 4 digits"))
            } header: { Text("Link a device") } footer: {
                Text(target == 1000100 ? "On PS5, open Settings → System → Remote Play → Link Device. Already paired? Cancel and connect from Consoles." :
                     "On PS4, open Settings → Remote Play Connection Settings → Add Device.")
            }
        }
    }

    private var submitLabel: String {
        switch setup.page {
        case "signIn": return "Verify Sign-In"
        case "manual": return "Add Address"
        case "pin": return "Unlock"
        case "rename": return "Verify and Connect"
        default: return "Pair Console"
        }
    }
    private var valid: Bool {
        switch setup.page {
        case "manual": return !host.isEmpty
        case "pair": return automatic || ((selectedHost || !host.isEmpty) && (savedAccount || !account.isEmpty)
            && ConsoleSetup.digits(pin, count: 8) && (consolePin.isEmpty || ConsoleSetup.digits(consolePin, count: 4)))
        case "pin": return ConsoleSetup.digits(pin, count: 4)
        case "signIn": return opened && !redirect.isEmpty
        case "rename": return true
        default: return false
        }
    }
    private func clear() {
        pin = ""
        consolePin = ""
        account = ""
        redirect = ""
    }
    private func submit() {
        guard valid else { return }
        defer { clear() }
        switch setup.page {
        case "manual": setup.submit("add", ["address": host, "index": index])
        case "pair" where automatic: setup.submit("autoPair")
        case "pair": setup.submit("pair", ["address": host, "pin": pin, "consolePin": consolePin,
                                            "saved": savedAccount, "account": savedAccount ? "" : account, "target": target])
        case "pin": setup.submit("unlock", ["pin": pin])
        case "signIn": setup.submit("authorize", ["redirect": redirect])
        case "rename": setup.submit("verify")
        default: break
        }
    }
}

extension ConsoleSetup {
    static func sample(_ page: String) -> [String: Any] {
        #if AWAYPAD_STANDALONE
        let previewFields = Profile.options.map { $0.row([:]) }
        #else
        let previewFields: [[String: Any]] = [
            ["key": "decoder", "group": "Rendering", "label": "Hardware decoder", "kind": "choice",
             "value": "videotoolbox", "titles": ["Software", "VideoToolbox"], "values": ["", "videotoolbox"]],
            ["key": "rendererBackend", "group": "Rendering", "label": "Fallback renderer", "kind": "choice",
             "value": 0, "titles": ["Vulkan", "OpenGL"], "values": [0, 1]],
            ["key": "directFrameMapping", "group": "Rendering", "label": "Direct frame mapping", "kind": "switch", "value": true],
            ["key": "vSyncEnabled", "group": "Rendering", "label": "Vertical sync", "kind": "switch", "value": true],
            ["key": "useZeroCopy", "group": "Rendering", "label": "Zero-copy decoding", "kind": "switch", "value": true],
            ["key": "displayTargetPeak", "group": "Display", "label": "Peak", "kind": "number",
             "min": 0.0, "max": 10000.0, "step": 10.0, "value": 0],
            ["key": "streamerMode", "group": "Privacy", "label": "Hide identifying details", "kind": "switch", "value": false]
        ]
        #endif
        return ["page": page, "id": 1, "hasAccount": true, "labels": ["Living Room"], "automatic": 0,
                "fields": previewFields, "profile": "", "profiles": ["Travel"], "bindings": [["buttonName": "Cross", "keyName": "Space"]]]
    }
}
