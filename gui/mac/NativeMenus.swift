// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import AppKit

// The host owns NSApp and its application menu. Add only our commands, so the
// standard About, Services, Hide, Quit and window shortcuts stay untouched.
@MainActor
final class NativeMenus: NSObject, NSMenuItemValidation {
    private let model: DashboardModel
    private weak var parent: NSView?
    private var installed: [NSMenuItem] = []
    private var observing = false

    init(model: DashboardModel, parent: NSView) {
        self.model = model
        self.parent = parent
    }

    func install() {
        if !observing {
            observing = true
            // The shell can be created before the host finishes installing its menu.
            for name in [NSApplication.didFinishLaunchingNotification, NSWindow.didBecomeKeyNotification] {
                NotificationCenter.default.addObserver(self, selector: #selector(attach(_:)),
                                                       name: name, object: nil)
            }
        }
        attach()
    }

    func uninstall() {
        NotificationCenter.default.removeObserver(self)
        observing = false
        removeItems()
    }

    private func removeItems() {
        for item in installed { item.menu?.removeItem(item) }
        installed.removeAll()
    }

    @objc private func attach(_ notification: Notification? = nil) {
        guard let bar = NSApp.mainMenu, let app = bar.items.first?.submenu else { return }
        guard installed.first?.menu !== app || installed.last?.menu !== bar else { return }
        removeItems()

        let settings = item("AwayPad Settings…", "settings", ",")
        let index = app.items.firstIndex(where: { $0.isSeparatorItem }).map { $0 + 1 } ?? 0
        app.insertItem(settings, at: index)
        installed.append(settings)
        if index + 1 < app.numberOfItems && app.item(at: index + 1)?.isSeparatorItem == false {
            let divider = NSMenuItem.separator()
            app.insertItem(divider, at: index + 1)
            installed.append(divider)
        }

        let library = addMenu("Library", to: bar, at: 1)
        for (index, destination) in Destination.allCases.enumerated() {
            library.addItem(item(destination.rawValue, destination.rawValue, String(index + 1)))
        }
        library.addItem(.separator())
        library.addItem(item("Refresh PSN Hosts", "refresh", "r"))
        library.addItem(item("Sign In to PSN…", "signIn"))
        library.addItem(item("Pair Console…", "pair"))
        library.addItem(item("Add Console Manually…", "manual"))
        library.addItem(item("Advanced Settings…", "advanced"))
        library.addItem(item("Profiles…", "profiles"))
        library.addItem(item("Cancel Connection", "cancel"))

        let stream = addMenu("Stream", to: bar, at: 2)
        stream.addItem(item("Toggle Stream Controls", "toggleMenu", "o"))
        stream.addItem(item("Press PS Button", "homeButton"))
        stream.addItem(item("Toggle Microphone Mute", "mute"))
        stream.addItem(item("Toggle Full Screen", "fullscreen", "f", [.control, .command]))
        stream.addItem(.separator())
        stream.addItem(item("Keyboard and Trackpad…", "laptop", "l", [.shift, .command]))
        #if AWAYPAD_STANDALONE
        stream.addItem(item("Switch Between On Foot and Driving", "switchLayout", "g", [.shift, .command]))
        stream.addItem(item("Use Saved Layout", "savedLayout"))
        stream.addItem(item("Toggle Stream Statistics", "toggleStats", "s", [.shift, .command]))
        #endif
        stream.addItem(item("Frame Diagnostics…", "diagnostics"))
        stream.addItem(.separator())
        stream.addItem(item("Disconnect and Leave Console Awake…", "confirmDisconnect", "d", [.shift, .command]))

        // AppKit routes editing commands through the first responder, including
        // the secure PSN redirect field. The shell never reads the clipboard.
        if !bar.items.contains(where: { $0.submenu?.items.contains(where: { $0.action == #selector(NSText.paste(_:)) }) == true }) {
            let edit = addMenu("Edit", to: bar, at: 2)
            edit.addItem(withTitle: "Cut", action: #selector(NSText.cut(_:)), keyEquivalent: "x")
            edit.addItem(withTitle: "Copy", action: #selector(NSText.copy(_:)), keyEquivalent: "c")
            edit.addItem(withTitle: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v")
            edit.addItem(withTitle: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a")
        }
    }

    private func addMenu(_ title: String, to bar: NSMenu, at index: Int) -> NSMenu {
        let menu = NSMenu(title: title)
        let entry = NSMenuItem(title: title, action: nil, keyEquivalent: "")
        entry.submenu = menu
        bar.insertItem(entry, at: index)
        installed.append(entry)
        return menu
    }

    private func item(_ title: String, _ command: String, _ key: String = "",
                      _ modifiers: NSEvent.ModifierFlags = .command) -> NSMenuItem {
        let item = NSMenuItem(title: title, action: #selector(performCommand(_:)), keyEquivalent: key)
        item.target = self
        item.representedObject = command
        item.keyEquivalentModifierMask = modifiers
        return item
    }

    func validateMenuItem(_ item: NSMenuItem) -> Bool {
        guard let command = item.representedObject as? String, let window = parent?.window,
              window.isKeyWindow, window.isVisible, !window.isMiniaturized,
              window.attachedSheet == nil, NSApp.modalWindow == nil else { return false }
        let library = model.route == "library" && !model.sessionActive
        let stream = model.route == "stream" && model.sessionActive
        if let destination = Destination(rawValue: command) {
            item.state = library && destination == model.selection ? .on : .off
            return library
        }
        switch command {
        case "settings", "diagnostics", "laptop": return library || stream
        case "toggleMenu", "confirmDisconnect": return stream || (model.preview && library)
        case "homeButton", "mute", "fullscreen": return stream && !model.preview
        #if AWAYPAD_STANDALONE
        case "switchLayout", "savedLayout", "toggleStats": return stream && !model.preview
        #endif
        case "refresh":
            item.title = model.signedIn && !model.needsLogin ? "Refresh PSN Hosts" : "Sign In to PSN…"
            return library && !model.busy
        case "manual", "profiles", "pair", "signIn", "advanced": return library && !model.busy
        case "cancel": return model.connecting || (library && model.canCancel)
        default: return false
        }
    }

    @objc private func performCommand(_ sender: NSMenuItem) {
        guard validateMenuItem(sender), let command = sender.representedObject as? String else { return }
        if NSApp.currentEvent?.type == .keyDown, NSApp.currentEvent?.isARepeat == true { return }
        if let destination = Destination(rawValue: command) {
            model.selection = destination
        } else if command == "refresh" {
            model.refresh()
        } else {
            model.send(command)
        }
    }
}
