// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import SwiftUI

struct Console: Identifiable, Equatable {
    let id: Int
    let name: String
    let transport: String
    let registered: Bool
    let standby: Bool
    let canWake: Bool
    let ps5: Bool

    init(_ values: [String: Any]) {
        id = values["index"] as? Int ?? -1
        ps5 = values["ps5"] as? Bool ?? true
        let label = (values["name"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        name = label.isEmpty ? (ps5 ? "PlayStation 5" : "PlayStation 4") : label
        transport = values["transport"] as? String ?? "PlayStation Network"
        registered = values["registered"] as? Bool ?? false
        standby = values["standby"] as? Bool ?? false
        canWake = values["canWake"] as? Bool ?? false
    }

    var action: String {
        if !registered { return "Pair console" }
        return standby ? "Wake and connect" : "Connect"
    }
}

enum Destination: String, CaseIterable, Identifiable {
    case consoles = "Consoles"
    case controls = "Controls"
    case performance = "Performance"
    var id: Self { self }
    var symbol: String {
        switch self {
        case .consoles: return "gamecontroller"
        case .controls: return "keyboard"
        case .performance: return "waveform.path.ecg"
        }
    }
}

@MainActor
final class DashboardModel: ObservableObject {
    @Published var preferences: [String: Any] = [:]
    @Published var metrics: [String: Any] = [:]
    @Published var report: [String: Double] = [:]
    @Published var notice = ""
    @Published var sessionActive = false
    @Published var route = "legacy"
    @Published var selection = Destination.consoles
    @Published var consoles: [Console] = []
    @Published var selectedID: Int?
    @Published var status = ""
    @Published var busy = false
    @Published var signedIn = false
    @Published var needsLogin = false
    @Published var canCancel = false
    @Published var canReconnect = false
    @Published var discovery = false
    @Published var controllers = 0
    @Published var registered = 0
    let preview: Bool
    var forward: ((String, [String: Any]) -> Void)?
    private var revision = 0

    init(preview: Bool) { self.preview = preview }

    var selected: Console? { consoles.first { $0.id == selectedID } ?? consoles.first }
    var connecting: Bool { route == "auto" || route == "psn" }
    var showsDashboard: Bool { route == "library" || connecting }
    var bitrate: String {
        let value = preferences["bitrate"] as? Int ?? 0
        return value == 0 ? "Auto" : "\((Double(value) / 1000).formatted(.number.precision(.fractionLength(0...3)))) Mbps"
    }
    var codec: String {
        switch preferences["codec"] as? Int {
        case 1: return "HEVC"
        case 2: return "HEVC HDR"
        default: return "H.264"
        }
    }

    func apply(_ data: [String: Any]) {
        if let csv = data["timingCSV"] as? String {
            if !preview { saveFrameTimings(csv: csv, model: self) }
            return
        }
        if let values = data["report"] as? [String: Double] { report = values }
        if let values = data["metrics"] as? [String: Any] {
            metrics = values
            return
        }
        guard let page = data["route"] as? String else { return }
        let newList = (data["hosts"] as? [[String: Any]] ?? []).map(Console.init)
        let values = data["preferences"] as? [String: Any] ?? [:]
        let changedProfile = preferences["profileToken"] as? String != values["profileToken"] as? String
        if newList != consoles || changedProfile {
            // Discovery can reorder rows or update a console's power state.
            // Only follow a display label if the match is unambiguous.
            let previous = changedProfile ? nil : selected
            let matches = newList.filter { $0.name == previous?.name && $0.transport == previous?.transport
                && $0.ps5 == previous?.ps5 && $0.registered == previous?.registered }
            let next = newList.first { $0 == previous } ?? (matches.count == 1 ? matches.first : newList.first)
            consoles = newList
            selectedID = next?.id
        }
        revision = data["revision"] as? Int ?? 0
        if changedProfile {
            selection = .consoles
            notice = ""
        }
        preferences = values
        status = data["psnStatus"] as? String ?? ""
        busy = data["busy"] as? Bool ?? false
        signedIn = data["signedIn"] as? Bool ?? false
        needsLogin = data["needsLogin"] as? Bool ?? false
        canCancel = data["canCancel"] as? Bool ?? false
        canReconnect = data["canReconnect"] as? Bool ?? false
        discovery = data["discovery"] as? Bool ?? false
        controllers = data["controllers"] as? Int ?? 0
        registered = data["registered"] as? Int ?? 0
        // Activity notifications during a stream need not carry frame history.
        if data["report"] == nil && (page == "library" || changedProfile || page == "psn" || page == "auto") { report = [:] }
        sessionActive = data["session"] as? Bool ?? false
        if let message = data["notice"] as? String { notice = message }
        if page != route { route = page }
    }

    func send(_ command: String, _ payload: [String: Any] = [:]) {
        forward?(command, payload)
    }

    func perform(_ command: String, on console: Console) {
        guard consoles.contains(console), !busy, !sessionActive, route == "library" else { return }
        send(command, ["index": console.id, "revision": revision])
    }

    func navigate(_ action: String) {
        guard showsDashboard else { return }
        if action == "cancel" {
            if connecting || canCancel { send("cancel") }
            else { selection = .consoles }
            return
        }
        guard !connecting else { return }
        if action == "settings" { send("settings"); return }
        guard selection == .consoles, let selected,
              let index = consoles.firstIndex(of: selected) else { return }
        if action == "activate" { perform("connect", on: selected) }
        if action == "previous" { selectedID = consoles[max(0, index - 1)].id }
        if action == "next" { selectedID = consoles[min(consoles.count - 1, index + 1)].id }
    }

    func refresh() {
        guard !busy, !sessionActive else { return }
        send(!signedIn || needsLogin ? "signIn" : "refresh")
    }

    // Only the explicit, profile-free preview entry point uses sample values.
    func loadPreview() {
        guard preview else { return }
        apply([
            "route": "library", "hosts": [["name": "Living Room", "registered": true, "index": 0]],
            "signedIn": true, "registered": 1, "discovery": true,
            "preferences": [
                "profileToken": "offline", "resolution": 1080, "fps": 60, "codec": 1,
                "bitrate": 20000, "volume": 90, "nativeMetal": true, "metalAvailable": true,
                "autoRates": ["360": 2000, "540": 6000, "720": 10000, "1080": 15000],
                "hdrAvailable": true, "directMapping": true, "prediction": true,
                "diagnostics": true, "showStats": false, "hideCursor": true,
                "keyboard": true, "mouseTouch": true, "laptopProfile": 0,
                "disconnectAction": 0, "suspendAction": 0, "backgroundController": false, "startMicUnmuted": false
            ] as [String: Any]
        ])
        report = ["frames": 1800, "presented": 1794, "fps": 59.8, "interval": 17.2, "display": 12.3,
                  "packet": 18.2, "gpu": 0.4, "gaps": 1, "waits": 1, "skipCount": 6, "repaired": 2]
        metrics = ["muted": true, "fullscreen": false, "mbps": 12.4, "fps": 59.8,
                   "loss": 0.0, "renderer": "Metal", "volume": 90]
    }
}
