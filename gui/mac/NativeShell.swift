// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import AppKit
import SwiftUI

typealias EngineAction = @convention(c) (UnsafeMutableRawPointer?, UnsafePointer<CChar>, UnsafePointer<CChar>) -> Void

// Attach only the SwiftUI content for the active route to the host window.
@MainActor
final class NativeShell: NSObject, NSWindowDelegate {
    var nativeAction: ((String, [String: Any]) -> Void)?
    let model: DashboardModel
    let hud: StreamHUD
    let menus: NativeMenus
    let hosting: NSHostingView<Dashboard>
    weak var parent: NSView?
    private var preferences: NSWindow?
    private var diagnostics: NSWindow?
    private var setupWindow: NSWindow?
    private var setup: ConsoleSetup?
    private var confirmation: NSAlert?
    private var monitor: Any?
    private var callback: EngineAction?
    private let owner: UnsafeMutableRawPointer?
    private var lastRoute = ""
    private var previewTask: Task<Void, Never>?

    init(view: NSView, owner: UnsafeMutableRawPointer?, action: EngineAction?, preview: Bool) {
        self.owner = owner
        self.callback = action
        self.parent = view
        let model = DashboardModel(preview: preview)
        self.model = model
        hud = StreamHUD(model: model)
        menus = NativeMenus(model: model, parent: view)
        hosting = NSHostingView(rootView: Dashboard(model: model))
        super.init()
        hosting.sizingOptions = []
        hosting.autoresizingMask = [.width, .height]
        model.forward = { [weak self] command, payload in self?.handle(command, payload) }
        menus.install()
        monitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            guard let self else { return event }
            return self.key(event)
        }
        if preview {
            model.loadPreview()
            present()
        }
    }

    func apply(_ values: [String: Any]) {
        if let data = values["setup"] as? [String: Any] {
            showSetup(data)
            return
        }
        if let data = values["setupStatus"] as? [String: Any] {
            setup?.status(data)
            return
        }
        if let id = values["closeSetup"] as? Int {
            if setup?.id == id { dismissSetup() }
            return
        }
        if let navigation = values["navigation"] as? String {
            guard parent?.window?.isKeyWindow == true, preferences == nil, diagnostics == nil, setup == nil,
                  confirmation == nil else { return }
            model.navigate(navigation)
            return
        }
        if values["timingCSV"] != nil && (diagnostics == nil || diagnostics?.isKeyWindow != true) {
            model.notice = "Return to Frame Timings to export a new snapshot."
            return
        }
        model.apply(values)
        if values["route"] != nil { present() }
    }

    func present() {
        guard let parent else { return }
        if model.showsDashboard {
            if hosting.superview == nil {
                hosting.frame = parent.bounds
                parent.addSubview(hosting, positioned: .above, relativeTo: nil)
            }
        } else if hosting.superview != nil {
            hosting.removeFromSuperview()
            parent.window?.makeFirstResponder(parent)
        }
        if model.route == "stream", let window = parent.window {
            hud.attach(to: window)
        } else if !model.preview {
            hud.detach()
        }
        if model.route != lastRoute {
            cancelConfirmation()
            diagnostics?.close()
            if model.route == "legacy" || model.route == "stream" || model.connecting {
                preferences?.close()
            }
            if model.route == "library" && lastRoute != "legacy" {
                model.selection = .consoles
            }
            lastRoute = model.route
        }
    }

    private func key(_ event: NSEvent) -> NSEvent? {
        guard let window = parent?.window, event.window === window, NSApp.modalWindow == nil,
              window.attachedSheet == nil else { return event }
        let flags = event.modifierFlags.intersection([.command, .control, .option, .shift])
        if flags == [.command, .shift], event.charactersIgnoringModifiers?.lowercased() == "d",
           model.route == "stream" || (model.preview && model.route == "library") {
            if !event.isARepeat { confirmDisconnect() }
            return nil
        }
        if flags == .command {
            switch event.charactersIgnoringModifiers?.lowercased() {
            case "," where model.route == "library" || model.route == "stream":
                if !event.isARepeat { handle("settings", [:]) }
                return nil
            case "o" where model.preview || model.route == "stream":
                if !event.isARepeat { toggleMenu() }
                return nil
            case "r" where model.route == "library":
                if !event.isARepeat { model.refresh() }
                return nil
            case "1", "2", "3":
                if model.route == "library", let key = event.charactersIgnoringModifiers,
                   let index = Int(key), (1...3).contains(index) {
                    model.selection = Destination.allCases[index - 1]
                    return nil
                }
            default: break
            }
        }
        if flags.isEmpty && model.preview && !model.connecting && event.keyCode == 36 {
            if !event.isARepeat { model.navigate("activate") }
            return nil
        }
        if flags.isEmpty && event.keyCode == 53 && model.connecting {
            if !event.isARepeat { model.send("cancel") }
            return nil
        }
        return event
    }

    func toggleMenu() {
        if let setupWindow { setupWindow.makeKeyAndOrderFront(nil); return }
        guard let window = parent?.window, window.attachedSheet == nil,
              model.preview || model.route == "stream" else { return }
        hud.attach(to: window)
        hud.toggle()
    }

    private func updateInputBlock() {
        let visible = preferences != nil || diagnostics != nil || confirmation != nil || setup != nil
        forward("settingsVisibility", ["visible": visible])
    }

    private func confirmDisconnect() {
        guard setupWindow == nil, let window = parent?.window, window.attachedSheet == nil, confirmation == nil,
              model.preview || (model.route == "stream" && model.sessionActive) else { return }
        hud.detach()
        let alert = NSAlert()
        alert.messageText = "Disconnect from Remote Play?"
        alert.informativeText = model.preview ? "This preview won’t contact a real console." :
            "Your console will stay awake. This overrides the close behavior for this session only."
        alert.addButton(withTitle: "Keep Playing")
        alert.addButton(withTitle: "Disconnect")
        confirmation = alert
        updateInputBlock()
        alert.beginSheetModal(for: window) { [weak self, weak alert] response in
            guard let self, let alert, self.confirmation === alert else { return }
            self.confirmation = nil
            self.updateInputBlock()
            if response == .alertSecondButtonReturn && (self.model.preview || self.model.route == "stream") {
                self.model.send("disconnect")
            }
        }
    }

    private func cancelConfirmation() {
        guard let sheet = confirmation?.window else { return }
        confirmation = nil
        sheet.sheetParent?.endSheet(sheet, returnCode: .cancel)
        updateInputBlock()
    }

    private func makePanel<Content: View>(title: String, content: Content) -> NSWindow {
        let panel = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 610, height: 560),
                             styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: false)
        panel.isReleasedWhenClosed = false
        panel.title = model.preview ? "\(title) — Offline Preview" : "AwayPad \(title)"
        panel.contentMinSize = NSSize(width: 540, height: 460)
        panel.contentView = NSHostingView(rootView: content)
        panel.delegate = self
        panel.center()
        return panel
    }

    private func showSettings() {
        if preferences == nil {
            model.notice = ""
            preferences = makePanel(title: "Settings", content: AwayPadPreferences(model: model))
            updateInputBlock()
        }
        preferences?.makeKeyAndOrderFront(nil)
    }

    private func showDiagnostics() {
        if diagnostics == nil {
            model.notice = ""
            diagnostics = makePanel(title: "Frame Timings", content: FrameDetails(model: model))
            updateInputBlock()
        }
        diagnostics?.makeKeyAndOrderFront(nil)
    }

    private func dismissSetup() {
        let window = setupWindow
        setup?.dispatch = nil
        setup = nil
        setupWindow = nil
        window?.delegate = nil
        window?.close()
        updateInputBlock()
    }

    private func showSetup(_ data: [String: Any]) {
        dismissSetup()
        hud.detach()
        let form = ConsoleSetup(data, preview: model.preview)
        setup = form
        form.dispatch = { [weak self] args in
            guard let self else { return }
            if self.model.preview { self.dismissSetup() }
            else { self.forward("setup", args) }
        }
        let window: NSWindow
        if form.advanced || form.page == "profiles" {
            window = makePanel(title: form.title, content: AdvancedSettings(setup: form))
            if form.advanced {
                window.contentMinSize = NSSize(width: 740, height: 440)
                window.setContentSize(NSSize(width: 850, height: 610))
            } else { window.setContentSize(NSSize(width: 550, height: 460)) }
        } else {
            window = makePanel(title: form.title, content: ConsoleSetupView(setup: form))
            window.contentMinSize = NSSize(width: 490, height: 320)
            let heights = ["pin": 340, "rename": 340, "manual": 400, "signIn": 480, "pair": 555]
            window.setContentSize(NSSize(width: 565, height: CGFloat(heights[form.page] ?? 500)))
        }
        window.collectionBehavior.insert(.fullScreenAuxiliary)
        window.center()
        setupWindow = window
        updateInputBlock()
        window.makeKeyAndOrderFront(nil)
    }

    func windowWillClose(_ notification: Notification) {
        guard let closed = notification.object as? NSWindow else { return }
        if closed === setupWindow {
            if let id = setup?.id { forward("setup", ["op": "cancel", "id": id]) }
            setup?.dispatch = nil
            setup = nil
            setupWindow = nil
        } else if closed === preferences { preferences = nil }
        else if closed === diagnostics { diagnostics = nil }
        else { return }
        closed.delegate = nil
        updateInputBlock()
        model.notice = ""
    }

    private func handle(_ command: String, _ payload: [String: Any]) {
        if let setupWindow, !["settingsVisibility", "hudVisibility", "closeSettings", "closeDiagnostics"].contains(command) {
            setupWindow.makeKeyAndOrderFront(nil)
            return
        }
        switch command {
        case "settings":
            forward("snapshot", [:])
            showSettings()
            return
        case "closeSettings":
            preferences?.close()
            return
        case "confirmDisconnect":
            confirmDisconnect()
            return
        case "toggleMenu":
            toggleMenu()
            return
        case "diagnostics":
            showDiagnostics()
            return
        case "closeDiagnostics":
            diagnostics?.close()
            return
        case "advanced", "pair", "manual", "signIn", "profiles":
            if let setupWindow { setupWindow.makeKeyAndOrderFront(nil); return }
            preferences?.close()
            if model.preview { showSetup(ConsoleSetup.sample(command)); return }
        case "laptop":
            preferences?.close()
        case "previewHUD":
            if model.preview { toggleMenu() }
            return
        default: break
        }
        if command == "volume" { model.metrics["volume"] = payload["value"] }
        if model.preview {
            simulate(command, payload)
        } else {
            forward(command, payload)
        }
    }

    private func forward(_ command: String, _ payload: [String: Any]) {
        if let nativeAction { nativeAction(command, payload); return }
        guard let callback, let owner, JSONSerialization.isValidJSONObject(payload),
              let data = try? JSONSerialization.data(withJSONObject: payload),
              let json = String(data: data, encoding: .utf8) else { return }
        command.withCString { name in json.withCString { callback(owner, name, $0) } }
    }

    private func simulate(_ action: String, _ payload: [String: Any]) {
        switch action {
        case "savePreferences":
            for (k, v) in payload where k != "expected" { model.preferences[k] = v }
            model.notice = "Applied to this preview only."
        case "volume": model.metrics["volume"] = payload["value"]
        case "mute": model.metrics["muted"] = !(model.metrics["muted"] as? Bool ?? true)
        case "hudVisibility": break
        case "discovery": model.discovery.toggle()
        case "cancel":
            previewTask?.cancel()
            model.route = "library"
            model.busy = false
            model.status = ""
            present()
        case "refresh", "connect":
            model.busy = true
            model.route = "psn"
            model.status = action == "refresh" ? "Looking for consoles…" : "Connecting to Living Room…"
            present()
            previewTask?.cancel()
            previewTask = Task { [weak self] in
                try? await Task.sleep(for: .seconds(1.4))
                guard !Task.isCancelled, let self else { return }
                model.busy = false
                model.status = ""
                model.route = "library"
                present()
                if action == "connect" { toggleMenu() }
            }
        case "disconnect":
            model.selection = .consoles
            model.notice = "Preview disconnected. No real console was contacted."
        case "laptop": model.selection = .controls
        default: model.notice = "Open AwayPad outside the preview to use this feature."
        }
    }

    func shutdown() {
        previewTask?.cancel()
        model.forward = nil
        nativeAction = nil
        callback = nil
        if let monitor { NSEvent.removeMonitor(monitor) }
        monitor = nil
        dismissSetup()
        menus.uninstall()
        hud.detach()
        cancelConfirmation()
        diagnostics?.close()
        preferences?.close()
        hosting.removeFromSuperview()
    }
}

@_cdecl("awaypad_create")
@MainActor
func createDashboard(_ view: UnsafeMutableRawPointer, _ owner: UnsafeMutableRawPointer?,
                     _ action: EngineAction?, _ preview: Int32) -> UnsafeMutableRawPointer? {
    let parent = Unmanaged<NSView>.fromOpaque(view).takeUnretainedValue()
    guard parent.window != nil else { return nil }
    let shell = NativeShell(view: parent, owner: owner, action: action, preview: preview != 0)
    return Unmanaged.passRetained(shell).toOpaque()
}

@_cdecl("awaypad_update")
@MainActor
func updateDashboard(_ opaque: UnsafeMutableRawPointer, _ json: UnsafePointer<CChar>) {
    let bytes = Data(bytes: json, count: strlen(json))
    guard let values = try? JSONSerialization.jsonObject(with: bytes) as? [String: Any] else { return }
    Unmanaged<NativeShell>.fromOpaque(opaque).takeUnretainedValue().apply(values)
}

@_cdecl("awaypad_menu")
@MainActor
func toggleStreamMenu(_ opaque: UnsafeMutableRawPointer) {
    Unmanaged<NativeShell>.fromOpaque(opaque).takeUnretainedValue().toggleMenu()
}

@_cdecl("awaypad_destroy")
@MainActor
func destroyDashboard(_ opaque: UnsafeMutableRawPointer) {
    Unmanaged<NativeShell>.fromOpaque(opaque).takeRetainedValue().shutdown()
}
