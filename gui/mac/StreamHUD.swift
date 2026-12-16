// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import AppKit
import SwiftUI

// Use the property wrapper, including on Command Line Tools installations
// where the newer SwiftUI State macro plug-in is absent.
private typealias HUDState<Value> = SwiftUI.State<Value>

// A separate child surface leaves the Metal video plane in place. The game
// window keeps key status, including ownership of the Command-O shortcut.
@MainActor
private final class StreamPanel: NSPanel {
    override var canBecomeKey: Bool { false }
    override var canBecomeMain: Bool { false }
}

@MainActor
final class StreamHUD: NSObject {
    private let model: DashboardModel
    private weak var window: NSWindow?
    private var panel: StreamPanel?
    private var monitor: Any?

    init(model: DashboardModel) {
        self.model = model
    }

    func attach(to window: NSWindow) {
        guard self.window !== window else { return }
        detach()
        self.window = window
    }

    func detach() {
        dismiss()
        window = nil
    }

    func toggle() {
        if panel != nil {
            dismiss()
            return
        }
        guard let window, window.isVisible, !window.isMiniaturized else { return }

        let child = StreamPanel(contentRect: frame(in: window),
                                styleMask: [.borderless, .nonactivatingPanel],
                                backing: .buffered, defer: false)
        child.isReleasedWhenClosed = false
        child.isMovable = false
        child.isOpaque = false
        child.backgroundColor = .clear
        child.hasShadow = true
        child.collectionBehavior = [.fullScreenAuxiliary, .transient, .ignoresCycle]
        child.becomesKeyOnlyIfNeeded = true
        child.title = "AwayPad stream controls"
        let host = NSHostingView(rootView: StreamHUDView(model: model) { [weak self] in
            self?.dismiss()
        })
        host.sizingOptions = []
        child.contentView = host
        panel = child
        window.addChildWindow(child, ordered: .above)
        child.orderFront(nil)

        let center = NotificationCenter.default
        for name in [NSWindow.didResizeNotification, NSWindow.didChangeScreenNotification,
                     NSWindow.didEnterFullScreenNotification, NSWindow.didExitFullScreenNotification] {
            center.addObserver(self, selector: #selector(reposition), name: name, object: window)
        }
        for name in [NSWindow.didResignKeyNotification, NSWindow.willMiniaturizeNotification,
                     NSWindow.willCloseNotification] {
            center.addObserver(self, selector: #selector(lostFocus), name: name, object: window)
        }
        center.addObserver(self, selector: #selector(lostFocus),
                           name: NSApplication.didResignActiveNotification, object: NSApp)

        NSCursor.arrow.push()
        monitor = NSEvent.addLocalMonitorForEvents(matching: [
            .keyDown, .keyUp, .flagsChanged, .mouseMoved, .scrollWheel, .gesture, .magnify,
            .swipe, .rotate, .pressure, .leftMouseDown, .rightMouseDown, .otherMouseDown,
            .leftMouseUp, .rightMouseUp, .otherMouseUp, .leftMouseDragged, .rightMouseDragged,
            .otherMouseDragged
        ]) { [weak self] event in
            guard let self else { return event }
            return self.route(event)
        }
        model.send("hudVisibility", ["visible": true])
    }

    private func frame(in parent: NSWindow) -> NSRect {
        let area = parent.convertToScreen(parent.contentLayoutRect)
        let width = min(720, max(1, area.width - 28))
        let height = min(area.height, width >= 580 ? 146 : 210)
        let inset = min(28, max(0, (area.height - height) / 2))
        return NSRect(x: area.midX - width / 2, y: area.minY + inset,
                      width: width, height: height).integral
    }

    @objc private func reposition(_ notification: Notification) {
        if let window { panel?.setFrame(frame(in: window), display: true) }
    }

    @objc private func lostFocus(_ notification: Notification) {
        dismiss()
    }

    private func route(_ event: NSEvent) -> NSEvent? {
        guard let panel, let window else { return event }
        if event.window === panel { return event }
        guard event.window === window else { return event }
        switch event.type {
        case .keyDown, .keyUp:
            if event.type == .keyDown && event.keyCode == 53 { // Escape
                dismiss()
                return nil
            }
            if event.modifierFlags.contains(.command) || event.keyCode == 103 { // F11
                return event
            }
        case .leftMouseDown, .otherMouseDown, .rightMouseDown:
            dismiss()
        case .mouseMoved:
            NSCursor.arrow.set()
        default:
            break
        }
        return nil
    }

    private func dismiss() {
        guard let child = panel else { return }
        panel = nil
        if let monitor { NSEvent.removeMonitor(monitor) }
        monitor = nil
        NotificationCenter.default.removeObserver(self)
        child.ignoresMouseEvents = true
        child.parent?.removeChildWindow(child)
        child.orderOut(nil)
        child.contentView = nil
        child.close()
        NSCursor.pop()
        model.send("hudVisibility", ["visible": false])
    }
}

// Can also be hosted directly with a fixture model for offline previews.
@MainActor
struct StreamHUDView: View {
    @ObservedObject var model: DashboardModel
    let onDismiss: () -> Void
    @HUDState private var confirming = false
    @HUDState private var draggingVolume: Double?

    private var muted: Bool { model.metrics["muted"] as? Bool ?? true }
    private var fullscreen: Bool { model.metrics["fullscreen"] as? Bool ?? false }

    var body: some View {
        GeometryReader { geometry in
            let compact = geometry.size.width < 580
            VStack(spacing: compact ? 8 : 11) {
                HStack(spacing: 12) {
                    metrics
                    Spacer(minLength: 0)
                    if !compact { volume }
                    Button(action: onDismiss) {
                        Image(systemName: "xmark.circle.fill")
                            .font(.system(size: 20))
                            .symbolRenderingMode(.hierarchical)
                            .frame(width: 26, height: 28)
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel("Close controls")
                    .help("Close controls (Esc)")
                }
                Divider()
                if confirming {
                    confirmation(compact: compact)
                } else {
                    controls(compact: compact)
                }
                if compact { volume }
            }
            .padding(.horizontal, compact ? 12 : 16)
            .padding(.vertical, compact ? 9 : 12)
            .frame(width: geometry.size.width, height: geometry.size.height)
        }
        .tint(.mint)
        .background(.thickMaterial, in: RoundedRectangle(cornerRadius: 20, style: .continuous))
        .overlay {
            RoundedRectangle(cornerRadius: 20, style: .continuous)
                .strokeBorder(.primary.opacity(0.12))
                .allowsHitTesting(false)
        }
    }

    private func number(_ key: String) -> Double? {
        guard let value = (model.metrics[key] as? NSNumber)?.doubleValue,
              value.isFinite, value >= 0 else { return nil }
        return value
    }

    private var metrics: some View {
        HStack(spacing: 10) {
            Image(systemName: "waveform.path.ecg")
                .font(.system(size: 16, weight: .semibold))
                .foregroundStyle(.mint)
                .accessibilityHidden(true)
            if let renderer = model.metrics["renderer"] as? String, !renderer.isEmpty {
                Text(renderer).fontWeight(.semibold)
            }
            if let fps = number("fps"), fps > 0 {
                Text("\(fps, specifier: "%.0f") fps")
            }
            if let mbps = number("mbps") {
                Text("\(mbps, specifier: "%.1f") Mbps")
            }
            if let loss = number("loss"), loss <= 1 {
                Text("\(loss * 100, specifier: "%.2f")% loss")
            }
        }
        .font(.callout)
        .monospacedDigit()
        .lineLimit(1)
        .minimumScaleFactor(0.8)
    }

    @ViewBuilder private var volume: some View {
        if let value = number("volume") {
            let current = draggingVolume ?? min(value, 128)
            HStack(spacing: 7) {
                Image(systemName: current == 0 ? "speaker.slash.fill" : "speaker.wave.2.fill")
                    .frame(width: 19)
                    .accessibilityHidden(true)
                Slider(value: Binding(get: { current }, set: { newValue in
                    let rounded = newValue.rounded()
                    guard rounded != current else { return }
                    draggingVolume = rounded
                    model.send("volume", ["value": Int(rounded)])
                }), in: 0...128) { editing in
                    if !editing { draggingVolume = nil }
                }
                .frame(minWidth: 70, idealWidth: 110, maxWidth: 160)
                .accessibilityLabel("Stream volume")
                .accessibilityValue(Text("\(current / 128, format: .percent.precision(.fractionLength(0)))"))
                Text("\(current / 128, format: .percent.precision(.fractionLength(0)))")
                    .font(.caption.monospacedDigit())
                    .frame(width: 36, alignment: .trailing)
            }
        }
    }

    private func sendAndClose(_ command: String) {
        onDismiss()
        model.send(command)
    }

    @ViewBuilder private func controls(compact: Bool) -> some View {
        if compact {
            VStack(spacing: 6) {
                HStack(spacing: 6) { playback }
                HStack(spacing: 6) { options }
            }
        } else {
            HStack(spacing: 6) {
                playback
                options
            }
        }
    }

    @ViewBuilder private var playback: some View {
        control("PS button", "house.fill", active: true) { sendAndClose("homeButton") }
        control(muted ? "Unmute" : "Mute", muted ? "mic.slash.fill" : "mic.fill",
                active: !muted) { model.send("mute") }
            .help(muted ? "Unmute microphone" : "Mute microphone")
        control(fullscreen ? "Windowed" : "Full screen",
                fullscreen ? "arrow.down.right.and.arrow.up.left" : "arrow.up.left.and.arrow.down.right") {
            sendAndClose("fullscreen")
        }
        control("Diagnostics", "chart.xyaxis.line") { sendAndClose("diagnostics") }
    }

    @ViewBuilder private var options: some View {
        control("Settings", "gearshape.fill") { sendAndClose("settings") }
        #if AWAYPAD_STANDALONE
        control("Controls", "gamecontroller") { sendAndClose("laptop") }
        #else
        control("More", "ellipsis.circle") { sendAndClose("legacyMenu") }
            .help("Open additional stream controls")
        #endif
        control("Disconnect", "rectangle.portrait.and.arrow.right", destructive: true) { confirming = true }
    }

    private func confirmation(compact: Bool) -> some View {
        let layout = compact ? AnyLayout(VStackLayout(spacing: 12)) : AnyLayout(HStackLayout(spacing: 16))
        return layout {
            VStack(alignment: compact ? .center : .leading, spacing: 3) {
                Text("Disconnect from Remote Play?").font(.headline)
                Text("Your console will stay awake.").foregroundStyle(.secondary)
            }
            if !compact { Spacer() }
            HStack {
                Button("Keep playing") { confirming = false }
                Button("Disconnect", role: .destructive) { sendAndClose("disconnect") }
                    .buttonStyle(.borderedProminent)
                    .tint(.red)
            }
            .controlSize(.large)
        }
        .frame(minHeight: compact ? 96 : 58)
    }

    private func control(_ title: String, _ symbol: String, active: Bool = false, destructive: Bool = false,
                         action: @escaping () -> Void) -> some View {
        Button(action: action) {
            VStack(spacing: 5) {
                Image(systemName: symbol)
                    .font(.system(size: 17, weight: .medium))
                    .frame(height: 20)
                Text(title)
                    .font(.caption.weight(.medium))
                    .lineLimit(1)
                    .minimumScaleFactor(0.8)
            }
            .frame(maxWidth: .infinity, minHeight: 51)
            .contentShape(Rectangle())
        }
        .buttonStyle(HUDButtonStyle(active: active, destructive: destructive))
    }
}

private struct HUDButtonStyle: ButtonStyle {
    let active: Bool
    let destructive: Bool
    @Environment(\.colorScheme) private var colorScheme
    @HUDState private var hovered = false

    func makeBody(configuration: Configuration) -> some View {
        let mint: Color = colorScheme == .dark ? .mint : Color(red: 0.0, green: 0.39, blue: 0.32)
        let red: Color = colorScheme == .dark ? .red : Color(red: 0.71, green: 0.12, blue: 0.12)
        let color: Color = destructive ? red : active ? mint : .primary
        return configuration.label
            .foregroundStyle(color)
            .background(color.opacity(configuration.isPressed ? 0.20 : hovered ? 0.12 : 0.055),
                        in: RoundedRectangle(cornerRadius: 11, style: .continuous))
            .onHover { hovered = $0 }
    }
}
