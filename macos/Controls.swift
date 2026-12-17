// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import GameController
import SwiftUI

@MainActor final class Controls: NSObject, ObservableObject, NSWindowDelegate {
    weak var engine: Engine?
    private var panel: NSWindow?
    private var monitor: Any?
    private var timer: Timer?
    private static var neutral: APInput {
        var state = APInput()
        state.touchX = -1
        return state
    }
    private var last = Controls.neutral
    private var keys: Set<String> = []
    private var bindings = Profile.defaults
    private var activeBindings = Profile.defaults
    private var config: Row = [:]
    private var pointer = PointerStick()
    private var down: [UInt16:String] = [:]
    private var camera: Bool { layout == 2 || layout == 3 }
    private var touch: NSPoint?
    private var hidden = false
    var sandboxedTest = false
    var canSwitch: Bool { panel == nil && !settings }
    @Published var output = APInput()
    @Published var layout = 0 {
        didSet {
            if oldValue != layout {
                activeBindings = Self.layoutBindings(bindings,layout:layout)
                clear()
            }
        }
    }
    @Published var gain = 100
    @Published var message = ""
    var settings = false { didSet { if settings != oldValue { clear() } } }
    var hud = false { didSet { if hud != oldValue { clear() } } }
    static let names: [UInt16:String] = [36:"Return",51:"Backspace",53:"Esc",123:"Left",124:"Right",125:"Down",126:"Up",
        49:"Space",114:"Ins",117:"Del",116:"PgUp",121:"PgDown",48:"Tab"]
    static func validKey(_ name: String) -> Bool {
        names.values.contains { $0.lowercased() == name.lowercased() } ||
        (name.utf8.count == 1 && name.utf8.allSatisfy { (33...126).contains($0) })
    }
    func configure(_ profile: Profile) {
        config = profile.preferences
        layout = engine?.play.layout ?? config.int("laptopProfile")
        gain = config.int("sensitivity",100)
        bindings = profile.bindings.map { $0.uppercased() }
        activeBindings = Self.layoutBindings(bindings,layout:layout)
        clear()
    }
    func install(_ owner: Engine) {
        engine = owner
        configure(owner.profile)
        monitor = NSEvent.addLocalMonitorForEvents(matching:[.keyDown,.keyUp,.flagsChanged,.mouseMoved,.leftMouseDragged,.leftMouseDown,.leftMouseUp]) { [weak self] e in
            guard let self else { return e }
            return self.handle(e)
        }
        NotificationCenter.default.addObserver(self,selector:#selector(clear),name:NSWindow.didResignKeyNotification,object:nil)
        NotificationCenter.default.addObserver(self,selector:#selector(focused),name:NSWindow.didBecomeKeyNotification,object:nil)
        for event in [Notification.Name.GCControllerDidConnect, .GCControllerDidDisconnect] {
            NotificationCenter.default.addObserver(self,selector:#selector(deviceChanged),name:event,object:nil)
        }
    }
    @objc private func focused() { sample() }
    @objc func deviceChanged() { engine?.shell.model.controllers = GCController.controllers().count; sample() }
    @objc func clear() {
        keys = []
        down.removeAll(keepingCapacity:true)
        pointer = PointerStick()
        touch = nil
        sample()
    }
    private func handle(_ event: NSEvent) -> NSEvent? {
        guard let engine,let window = engine.surface.window else { return event }
        let testing = panel?.isKeyWindow == true && event.window === panel
        if !testing && event.window === window && event.type == .keyDown && engine.route == "library" {
            if event.modifierFlags.intersection([.command,.control,.option,.shift]).isEmpty,
               let op = [36:"activate",125:"next",126:"previous"][Int(event.keyCode)] {
                engine.shell.model.navigate(op)
                return nil
            }
        }
        guard testing || (engine.route == "stream" && !engine.benchmark && !hud && !settings && panel == nil && event.window === window &&
            window.isKeyWindow && window.attachedSheet == nil) else { return event }
        if event.type == .keyDown && !testing {
            if event.keyCode == 103 {
                if !event.isARepeat { window.toggleFullScreen(nil) }
                return nil
            }
            if event.modifierFlags.contains(.command),event.charactersIgnoringModifiers?.lowercased() == "m" {
                if !event.isARepeat { engine.toggleMic() }
                return nil
            }
        }
        if event.type == .keyUp || event.type == .keyDown || event.type == .flagsChanged {
            guard testing || layout != 0 || config.flag("keyboard") else { return event }
            if event.type == .flagsChanged {
                if event.modifierFlags.contains(.shift) { keys.insert("SHIFT") } else { keys.remove("SHIFT") }
                sample()
                return event
            }
            if event.type == .keyDown && !event.modifierFlags.intersection([.command,.control,.option]).isEmpty { return event }
            // Use the key from the original press even if Shift or the
            // keyboard layout changes before AppKit delivers keyUp.
            let key = down[event.keyCode] ?? Self.key(event)
            if testing && ["TAB","ESC"].contains(key) { return event }
            if event.type == .keyDown {
                if event.isARepeat { return nil }
                down[event.keyCode] = key
                keys.insert(key)
            } else {
                down[event.keyCode] = nil
                if !down.values.contains(key) { keys.remove(key) }
            }
            sample()
            return nil
        }
        if camera {
            // A camera drag and a DualSense touch must be mutually exclusive.
            // Option-click explicitly switches a drag to the touch surface.
            if event.type == .leftMouseDown && !testing && event.modifierFlags.contains(.option)
                && config.flag("mouseTouch") {
                pointer = PointerStick()
                touch = event.locationInWindow
            } else if event.type == .leftMouseUp {
                touch = nil
            } else if event.type == .leftMouseDragged && touch != nil {
                touch = event.locationInWindow
            } else if event.type == .mouseMoved || event.type == .leftMouseDragged {
                pointer.move(x:event.deltaX,y:event.deltaY,at:CACurrentMediaTime())
            }
        } else if !testing && config.flag("mouseTouch") {
            touch = [.leftMouseDown,.leftMouseDragged].contains(event.type) ? event.locationInWindow : nil
        }
        sample()
        return event
    }
    static func key(_ event: NSEvent) -> String {
        (names[event.keyCode] ?? event.characters(byApplyingModifiers:[]) ?? event.charactersIgnoringModifiers ?? "").uppercased()
    }
    static func layoutBindings(_ bindings: [String], layout: Int) -> [String] {
        guard layout != 0 else { return bindings }
        var map = bindings
        let sticks = ["D","A","W","S","L","J","I","K"]
        // The overlay owns these keys. Keep original bindings on disk.
        for i in 0..<18 where sticks.contains(map[i]) { map[i] = "" }
        map.replaceSubrange(18...25,with:sticks)
        return map
    }
    static func compose(keys: Set<String>, bindings: [String], layout: Int, dx: Double,dy: Double) -> APInput {
        var s = neutral
        func pressed(_ i: Int) -> Bool { !bindings[i].isEmpty && keys.contains(bindings[i]) }
        for i in 0..<16 where pressed(i) { s.buttons |= 1 << i }
        s.l2 = pressed(16) ? 255 : 0
        s.r2 = pressed(17) ? 255 : 0
        let scale: Int16 = keys.contains("SHIFT") ? 16384 : 32767
        func axis(_ a: Int,_ b: Int) -> Int16 { (pressed(a) ? scale : 0) - (pressed(b) ? scale : 0) }
        s.lx = axis(18,19); s.ly = axis(21,20)
        s.rx = axis(22,23); s.ry = axis(25,24)
        if layout == 3 {
            s.ly = 0
            let throttle: UInt8 = keys.contains("SHIFT") ? 128 : 255
            if pressed(20) { s.r2 = throttle }
            if pressed(21) { s.l2 = throttle }
        }
        if (layout == 2 || layout == 3) && (dx != 0 || dy != 0) && s.rx == 0 && s.ry == 0 {
            s.rx = Int16(clamping:Int(dx*32767))
            s.ry = Int16(clamping:Int(dy*32767))
        }
        return s
    }
    func sample() {
        guard let engine else { return }
        let testing = panel?.isKeyWindow == true
        let playing = engine.route == "stream" && !engine.stopping && !engine.benchmark
        let foreground = engine.surface.window?.isKeyWindow == true
        let allow = playing && !settings && !hud && panel == nil && engine.surface.window?.attachedSheet == nil
        let hide = allow && foreground && config.flag("hideCursor")
        if hide != hidden { hidden = hide; if hide { NSCursor.hide() } else { NSCursor.unhide() } }
        let send = allow && (foreground || config.flag("backgroundController"))
        guard testing || send else {
            stopPolling()
            let idle = Self.neutral
            if playing { forward(idle, to:engine) }
            if !Self.equal(output,idle) { output = idle }
            return
        }
        let axes = pointer.axes(at:CACurrentMediaTime(),gain:gain)
        var s = Self.compose(keys:keys,bindings:activeBindings,layout:layout,dx:axes.x,dy:axes.y)
        if let touch {
            let bounds = engine.surface.bounds
            s.touchX = Int16(min(1,max(0,touch.x/max(1,bounds.width)))*1919)
            s.touchY = Int16(min(1,max(0,1-touch.y/max(1,bounds.height)))*1079)
        }
        let gamepad = GCController.controllers().first?.extendedGamepad
        // Keys are event driven. Poll only a connected controller or the
        // short tail of a pointer movement.
        if gamepad != nil || axes != .zero {
            startPolling()
        } else {
            stopPolling()
        }
        if let g = gamepad {
            let buttons: [GCControllerButtonInput?] = [g.buttonA,g.buttonB,g.buttonX,g.buttonY,
                g.dpad.left,g.dpad.right,g.dpad.up,g.dpad.down,g.leftShoulder,g.rightShoulder,
                g.leftThumbstickButton,g.rightThumbstickButton,g.buttonMenu,g.buttonOptions,
                (g as? GCDualSenseGamepad)?.touchpadButton ?? (g as? GCDualShockGamepad)?.touchpadButton,g.buttonHome]
            for (i,b) in buttons.enumerated() where b?.isPressed == true { s.buttons |= 1 << i }
            s.l2 = max(s.l2,UInt8(clamping:Int(g.leftTrigger.value*255)))
            s.r2 = max(s.r2,UInt8(clamping:Int(g.rightTrigger.value*255)))
            func axis(_ x:Float,_ old:Int16) -> Int16 { abs(x) > 0.1 ? Int16(clamping:Int(x*32767)) : old }
            s.lx = axis(g.leftThumbstick.xAxis.value,s.lx)
            s.ly = axis(-g.leftThumbstick.yAxis.value,s.ly)
            s.rx = axis(g.rightThumbstick.xAxis.value,s.rx)
            s.ry = axis(-g.rightThumbstick.yAxis.value,s.ry)
        }
        if testing && !Self.equal(output,s) { output = s }
        // The tester is isolated even while a stream is active.
        if send { forward(s, to:engine) }
        else if playing { forward(Self.neutral, to:engine) }
    }
    private func forward(_ s: APInput, to engine: Engine) {
        if !Self.equal(last,s) {
            engine.remote?.input(s)
            last = s
        }
    }
    static func equal(_ a: APInput, _ b: APInput) -> Bool {
        a.buttons == b.buttons && a.l2 == b.l2 && a.r2 == b.r2 && a.lx == b.lx && a.ly == b.ly &&
            a.rx == b.rx && a.ry == b.ry && a.touchX == b.touchX && a.touchY == b.touchY
    }
    func begin() { sample() }
    private func stopPolling() {
        timer?.invalidate()
        timer = nil
    }
    private func startPolling() {
        guard timer == nil else { return }
        let poll = Timer(timeInterval:1/120,repeats:true) { [weak self] _ in MainActor.assumeIsolated { self?.sample() } }
        timer = poll
        RunLoop.main.add(poll,forMode:.common)
    }
    func reset() {
        panel?.close()
        stopPolling()
        keys = []
        down.removeAll()
        touch = nil
        pointer = PointerStick()
        last = Self.neutral
        if hidden { NSCursor.unhide(); hidden = false }
    }
    func shutdown() {
        reset()
        if let monitor { NSEvent.removeMonitor(monitor) }
        NotificationCenter.default.removeObserver(self)
    }
    func show() {
        if let panel { panel.makeKeyAndOrderFront(nil); return }
        let panel = NSWindow(contentViewController:NSHostingController(rootView:InputPanel(controls:self)))
        self.panel = panel
        panel.acceptsMouseMovedEvents = true
        panel.title = "Keyboard and Trackpad"
        panel.delegate = self
        panel.isReleasedWhenClosed = false
        panel.collectionBehavior.insert(.fullScreenAuxiliary)
        panel.center()
        message = ""
        clear()
        panel.makeKeyAndOrderFront(nil)
        begin()
    }
    func windowWillClose(_ notification: Notification) {
        panel = nil
        if let engine { configure(engine.profile) }
        if engine?.route != "stream" { stopPolling() }
        if sandboxedTest { DispatchQueue.main.async { NSApp.terminate(nil) } }
    }
    func dismiss(_ save: Bool) {
        if save && !sandboxedTest, let engine {
            let edits: Row = ["laptopProfile":layout,"sensitivity":gain]
            let expected = config.filter { edits[$0.key] != nil }
            guard engine.profile.edit(edits,expected:expected) else { message = "Reopen to load the current settings."; return }
            engine.play.appliedLayout()
            engine.publish("Controls saved.")
        }
        panel?.close()
    }
}

struct InputPanel: View {
    @ObservedObject var controls: Controls
    var body: some View {
        let s = controls.output
        VStack(alignment:.leading,spacing:18) {
            Label("Test controls",systemImage:"gamecontroller").font(.title2.bold())
            Picker("Layout",selection:$controls.layout) {
                Text("Original").tag(0)
                Text("Keyboard").tag(1)
                Text("Keyboard + pointer").tag(2)
                Text("Driving").tag(3)
            }.pickerStyle(.segmented).labelsHidden()
            if controls.layout >= 2 {
                LabeledContent("Pointer sensitivity") {
                    Slider(value:Binding(get:{ Double(controls.gain) },set:{ controls.gain = Int($0) }),in:25...200)
                    Text("\(controls.gain)%").monospacedDigit()
                }
            }
            if controls.layout == 0 {
                Text("Edit individual keys under Advanced Settings → Bindings.")
            } else {
                Text(controls.layout == 3
                     ? "W accelerates (R2). S brakes or reverses (L2). A and D steer. Hold Shift for half strength."
                     : "WASD moves the left stick. IJKL moves the right stick. Hold Shift for finer movement.")
                if controls.layout >= 2 {
                    Text("Move the pointer or use IJKL to aim. Option-drag uses the touchpad when enabled.").foregroundStyle(.secondary)
                }
            }
            HStack(spacing:34) {
                stick("Left",s.lx,s.ly)
                stick("Right",s.rx,s.ry)
                VStack(alignment:.leading) {
                    Text("L2")
                    ProgressView(value:Double(s.l2),total:255)
                    Text("R2")
                    ProgressView(value:Double(s.r2),total:255)
                }
            }
            Text(s.buttons == 0 ? "Press a key or controller button" : (0..<16).filter { s.buttons & (1 << $0) != 0 }.map { Profile.buttons[$0] }.joined(separator:" · "))
            Divider()
            HStack {
                Text(controls.message.isEmpty ? "Test input stays on this Mac." : controls.message).foregroundStyle(.secondary)
                Spacer()
                Button(controls.sandboxedTest ? "Done" : "Cancel") { controls.dismiss(false) }.keyboardShortcut(.cancelAction)
                if !controls.sandboxedTest { Button("Apply") { controls.dismiss(true) } }
            }
        }.padding(24).frame(width:550)
    }
    func stick(_ label:String,_ x:Int16,_ y:Int16) -> some View {
        VStack {
            Circle().fill(.quaternary).frame(width:90,height:90)
                .overlay(Circle().fill(Color.accentColor).frame(width:17,height:17)
                    .offset(x:35*Double(x)/32767,y:35*Double(y)/32767))
            Text(label)
        }
    }
}
