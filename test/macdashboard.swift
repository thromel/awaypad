// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
// No engine is linked to this executable. All console data is synthetic.
import AppKit
import SwiftUI

@main
struct DashboardTests {
    @MainActor
    static func main() throws {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        if let icon = NSImage(contentsOfFile: "gui/awaypad.icns") { NSApp.applicationIconImage = icon }
        let output = CommandLine.arguments.dropFirst().first.map { URL(fileURLWithPath: $0) }
        try checkExport()
        #if AWAYPAD_STANDALONE
        let stats = PlayReadout(["fps":59.95,"mbps":19.75,"gaps":2,"unfilledMs":12.2,"rateReady":true])
        let overlay = PlayOverlay(stats:stats,layout:3)
        let badge = PlayOverlayHost(rootView:overlay)
        precondition(!badge.acceptsFirstResponder && badge.hitTest(.zero) == nil)
        precondition(badge.fittingSize.width < 500)
        try render(overlay, .darkAqua, 510, 110, "PlayOverlay", output)
        #endif
        let model = DashboardModel(preview: false)
        checkMenus(model)
        model.loadPreview()
        precondition(model.consoles.isEmpty && model.route == "legacy")
        var actions = [(String, [String: Any])]()
        model.forward = { actions.append(($0, $1)) }
        let room = ["index": 3, "name": "Living Room", "registered": true] as [String: Any]
        let studio = ["index": 5, "name": "Studio", "registered": true] as [String: Any]
        var state: [String: Any] = ["route": "library", "hosts": [room, studio], "revision": 15,
                                    "signedIn": true, "preferences": ["profileToken": "sample"]]
        let decoded = try JSONSerialization.jsonObject(with: JSONSerialization.data(withJSONObject: state))
        model.apply(decoded as! [String: Any])
        precondition(model.selected?.id == 3)
        model.navigate("next")
        model.navigate("activate")
        precondition(actions.last?.0 == "connect" && actions.last?.1["index"] as? Int == 5)
        precondition(actions.last?.1["revision"] as? Int == 15)
        var sleeping = studio
        sleeping["standby"] = true
        sleeping["index"] = 7
        state["hosts"] = [room, sleeping]
        model.apply(state)
        precondition(model.selected?.id == 7 && model.selected?.standby == true)
        let old = model.selected!
        state["hosts"] = [room]
        state["revision"] = 16
        model.apply(state)
        model.perform("connect", on: old)
        precondition(actions.count == 1 && model.selected?.name == "Living Room")
        model.refresh()
        precondition(actions.last?.0 == "refresh")
        state["route"] = "auto"
        state["busy"] = true
        model.apply(state)
        model.navigate("activate")
        model.refresh()
        precondition(actions.count == 2)
        model.navigate("cancel")
        precondition(actions.last?.0 == "cancel")
        state["route"] = "stream"
        state["session"] = true
        model.apply(state)
        model.apply(["metrics": ["fps": 60.0]])
        precondition(model.sessionActive && model.route == "stream" && !model.showsDashboard)
        model.apply(["report": ["fps": 59.5, "frames": 120.0]])
        model.apply(state)
        precondition(model.report["frames"] == 120 && model.report["fps"] == 59.5)
        model.apply(["report": [String: Double]()])
        precondition(model.report.isEmpty)
        model.navigate("activate")
        precondition(actions.count == 3)

        let preview = DashboardModel(preview: true)
        preview.loadPreview()
        precondition(preview.codec == "HEVC" && preview.bitrate == "20 Mbps")
        try render(Dashboard(model: preview), .aqua, 1000, 680, "Home", output)
        try render(Dashboard(model: preview), .darkAqua, 1000, 680, "Home-Dark", output)
        try render(Dashboard(model: preview), .aqua, 660, 520, "Compact", output)
        try render(AwayPadPreferences(model: preview), .aqua, 610, 560, "Settings", output)
        try render(StreamHUDView(model: preview, onDismiss: {}), .darkAqua, 720, 146, "Controls", output)
        try render(FrameDetails(model: preview), .darkAqua, 610, 560, "Timings", output)
        preview.selection = .performance
        try render(Dashboard(model: preview), .darkAqua, 900, 650, "Performance", output)
        preview.selection = .controls
        try render(Dashboard(model: preview), .aqua, 900, 650, "Keyboard", output)
        preview.route = "auto"
        try render(Dashboard(model: preview), .aqua, 820, 540, "Connection", output)
        preview.apply(["route": "library", "preferences": preview.preferences])
        try render(Dashboard(model: preview), .aqua, 900, 610, "Welcome", output)
        let sampleFields = ConsoleSetup.sample("advanced")["fields"] as! [[String: Any]]
        let options = sampleFields.compactMap(AdvancedOption.init)
        let preset = AdvancedPreset(options: options)
        let encoded = String(decoding: preset.data, as: UTF8.self)
        precondition(!encoded.contains("decoder") && !encoded.contains("streamerMode"))
        let roundTrip = try AdvancedPreset.changes(preset.data, options: options)
        precondition(roundTrip.isEmpty)
        let invalid = Data(#"{"awayPadPreset":1,"values":{"psnAccountId":1}}"#.utf8)
        precondition((try? AdvancedPreset.changes(invalid, options: options)) == nil)
        #if AWAYPAD_STANDALONE
        let bitrate = options.first { $0.id == "bitrate" }!
        precondition(bitrate.data["max"] as? Double == 100000 && bitrate.data["min"] as? Double == 0)
        for bad in [999999.0, -1, 1500, 2000.5] {
            let invalid = try JSONSerialization.data(withJSONObject:["awayPadPreset":1, "values":["bitrate":bad]])
            precondition((try? AdvancedPreset.changes(invalid, options: options)) == nil)
        }
        let changed = Data(#"{"awayPadPreset":1,"values":{"vsync":true}}"#.utf8)
        let review = try AdvancedPreset.changes(changed, options: options)
        precondition(review.count == 1 && review["vsync"] as? Bool == true)
        #else
        let outOfRange = Data(#"{"awayPadPreset":1,"values":{"displayTargetPeak":999999}}"#.utf8)
        precondition((try? AdvancedPreset.changes(outOfRange, options: options)) == nil)
        let changed = Data(#"{"awayPadPreset":1,"values":{"vSyncEnabled":false}}"#.utf8)
        let review = try AdvancedPreset.changes(changed, options: options)
        precondition(review.count == 1 && review["vSyncEnabled"] as? Bool == false)
        #endif
        let form = ConsoleSetup(ConsoleSetup.sample("signIn"), preview: true)
        form.dispatch = { _ in preconditionFailure("Offline setup must never contact the backend") }
        form.submit("browser")
        precondition(!form.busy && !form.message.isEmpty)
        precondition(ConsoleSetup.digits("0000", count: 4) && !ConsoleSetup.digits("123x", count: 4))
        let real = ConsoleSetup(["page": "signIn", "id": 91], preview: false)
        var submitted = 0
        real.dispatch = { data in
            precondition(data["op"] as? String == "browser" && data["id"] as? Int == 91)
            submitted += 1
        }
        real.submit("browser")
        real.submit("browser")
        real.status(["id": 90, "busy": false])
        precondition(submitted == 1 && real.busy)
        real.status(["id": 91, "busy": false])
        precondition(!real.busy)
        for page in ["signIn", "manual", "pair", "pin", "rename", "profiles", "advanced"] {
            let fixture = ConsoleSetup(ConsoleSetup.sample(page), preview: true)
            if fixture.advanced || page == "profiles" {
                try render(AdvancedSettings(setup: fixture), .darkAqua, 850, 610, page, output)
            } else {
                try render(ConsoleSetupView(setup: fixture), .aqua, 565, 540, page, output)
            }
        }
        print("Native dashboard actions, setup isolation, stale rows and offline layouts passed.")
    }

    @MainActor
    static func checkMenus(_ model: DashboardModel) {
        let old = NSApp.mainMenu
        defer { NSApp.mainMenu = old }
        let bar = NSMenu()
        let app = NSMenu()
        let root = NSMenuItem()
        root.submenu = app
        bar.addItem(root)
        let quit = app.addItem(withTitle: "Quit", action: nil, keyEquivalent: "q")
        NSApp.mainMenu = bar
        let parent = NSView()
        let menus = NativeMenus(model: model, parent: parent)
        menus.install()
        menus.install()
        precondition(bar.items.filter { $0.submenu?.title == "Library" }.count == 1)
        let edit = bar.items.first { $0.submenu?.title == "Edit" }!.submenu!
        precondition(edit.items.contains { $0.action == #selector(NSText.paste(_:)) && $0.keyEquivalent == "v" })
        let stream = bar.items.first { $0.submenu?.title == "Stream" }!.submenu!
        let disconnect = stream.items.first { $0.representedObject as? String == "confirmDisconnect" }!
        precondition(disconnect.keyEquivalent == "d")
        precondition(disconnect.keyEquivalentModifierMask == [.command, .shift])
        precondition(!menus.validateMenuItem(disconnect))
        #if AWAYPAD_STANDALONE
        for (command, key) in [("switchLayout","g"),("toggleStats","s")] {
            let shortcut = stream.items.first { $0.representedObject as? String == command }!
            precondition(shortcut.keyEquivalent == key && shortcut.keyEquivalentModifierMask == [.shift,.command])
            precondition(!menus.validateMenuItem(shortcut))
        }
        #endif
        menus.uninstall()
        precondition(bar.items == [root] && app.items == [quit])
    }

    static func checkExport() throws {
        let manager = FileManager.default
        let folder = manager.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try manager.createDirectory(at: folder, withIntermediateDirectories: false,
                                    attributes: [.posixPermissions: 0o700])
        defer { try? manager.removeItem(at: folder) }
        let file = folder.appendingPathComponent("test.csv")
        let link = folder.appendingPathComponent("link.csv")
        precondition(!writeFrameTimings("", to: file, replacing: false))
        precondition(writeFrameTimings("first", to: file, replacing: false))
        let attributes = try manager.attributesOfItem(atPath: file.path)
        precondition(attributes[.posixPermissions] as? Int == 0o600)
        precondition(!writeFrameTimings("second", to: file, replacing: false))
        let first = try String(contentsOf: file, encoding: .utf8)
        precondition(first == "first")
        try manager.createSymbolicLink(at: link, withDestinationURL: file)
        precondition(!writeFrameTimings("second", to: link, replacing: true))
        precondition(writeFrameTimings("second", to: file, replacing: true))
        let second = try String(contentsOf: file, encoding: .utf8)
        precondition(second == "second")
        let items = try manager.contentsOfDirectory(atPath: folder.path)
        precondition(items.sorted() == ["link.csv", "test.csv"])
    }

    @MainActor
    static func render<V: View>(_ view: V, _ appearance: NSAppearance.Name, _ width: CGFloat, _ height: CGFloat,
                                _ name: String, _ output: URL?) throws {
        let rect = NSRect(x: 0, y: 0, width: width, height: height)
        let window = NSWindow(contentRect: rect, styleMask: [.titled], backing: .buffered, defer: false)
        window.isReleasedWhenClosed = false
        window.appearance = NSAppearance(named: appearance)
        let host = NSHostingView(rootView: view.frame(width: width, height: height))
        host.sizingOptions = []
        host.frame = rect
        window.contentView = host
        host.layoutSubtreeIfNeeded()
        RunLoop.main.run(until: Date(timeIntervalSinceNow: 0.07))
        precondition(host.bounds.size == rect.size)
        let rep = host.bitmapImageRepForCachingDisplay(in: rect)!
        host.cacheDisplay(in: rect, to: rep)
        if let output {
            let png = rep.representation(using: .png, properties: [:])!
            try png.write(to: output.appendingPathComponent("\(name).png"))
        }
        window.close()
    }
}
