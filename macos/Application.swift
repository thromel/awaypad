// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import AppKit
import Metal
import GameController
import SwiftUI

final class VideoSurface: NSView {
    let video = CAMetalLayer()
    var overlay: PlayOverlayHost?
    override var acceptsFirstResponder: Bool { true }
    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        video.device = MTLCreateSystemDefaultDevice()
        video.pixelFormat = .bgra8Unorm
        video.colorspace = CGColorSpace(name: CGColorSpace.sRGB)
        video.maximumDrawableCount = 3
        video.isOpaque = true
        video.backgroundColor = NSColor.black.cgColor
        layer?.addSublayer(video)
    }
    required init?(coder: NSCoder) { nil }
    override func viewDidChangeBackingProperties() { super.viewDidChangeBackingProperties(); needsLayout = true }
    override func layout() {
        super.layout()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        video.frame = bounds
        video.contentsScale = window?.backingScaleFactor ?? 1
        video.drawableSize = convertToBacking(bounds).size
        CATransaction.commit()
    }
}

@main @MainActor final class Application: NSObject, NSApplicationDelegate, NSWindowDelegate {
    var window: NSWindow!
    var shell: NativeShell!
    var engine: Engine?
    var waiting = false
    static func main() {
        let args = CommandLine.arguments
        if args.contains("--help") { print("AwayPad Native [--native-preview | --test-controls | --test-play-ui | --self-test | --profile-check | --monitor-session | --benchmark-session]"); return }
        guard APRemote.initializeCore() else { exit(1) }
        if args.contains("--test-play-ui") { Tests.playUI(); return }
        if args.contains("--self-test") { Tests.run(); return }
        if args.contains("--profile-check") { Tests.profile(); return }
        let app = NSApplication.shared
        let delegate = Application()
        app.setActivationPolicy(.regular)
        app.delegate = delegate
        withExtendedLifetime(delegate) { app.run() }
    }
    func applicationDidFinishLaunching(_ notification: Notification) {
        let args = CommandLine.arguments
        let tester = args.contains("--test-controls")
        let preview = args.contains("--native-preview") || tester
        let menu = NSMenu()
        let app = NSMenu(title:"AwayPad")
        let root = NSMenuItem()
        root.submenu = app
        menu.addItem(root)
        app.addItem(withTitle:"About AwayPad",action:#selector(NSApplication.orderFrontStandardAboutPanel(_:)),keyEquivalent:"")
        app.addItem(.separator())
        app.addItem(withTitle:"Hide AwayPad",action:#selector(NSApplication.hide(_:)),keyEquivalent:"h")
        app.addItem(withTitle:"Quit AwayPad",action:#selector(NSApplication.terminate(_:)),keyEquivalent:"q")
        NSApp.mainMenu = menu
        let rect = NSRect(x:0,y:0,width:1080,height:680)
        window = NSWindow(contentRect:rect,styleMask:[.titled,.closable,.resizable,.miniaturizable],backing:.buffered,defer:false)
        window.title = preview ? "AwayPad — Offline Preview" : "AwayPad"
        window.isReleasedWhenClosed = false
        window.contentMinSize = NSSize(width:760,height:480)
        window.acceptsMouseMovedEvents = true
        window.collectionBehavior = [.fullScreenPrimary]
        let surface = VideoSurface(frame:rect)
        window.contentView = surface
        window.delegate = self
        window.center()
        shell = NativeShell(view:surface,owner:nil,action:nil,preview:preview)
        if tester {
            // Never boot discovery, PSN, saved profiles or the streaming engine.
            let test = Engine(shell:shell,surface:surface,profile:Profile(base:"com.thromel.AwayPad.Test."+UUID().uuidString))
            engine = test
            shell.nativeAction = nil
            test.input.sandboxedTest = true
            test.input.install(test)
            test.input.layout = 2
            NSApp.activate(ignoringOtherApps:true)
            test.input.show()
            return
        }
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps:true)
        if preview { return }
        engine = Engine(shell: shell, surface: surface)
        engine?.quit = { [weak self] in
            if self?.waiting == true { NSApp.reply(toApplicationShouldTerminate:true) }
        }
        engine?.boot()
        if engine?.telemetry == true {
            print("AP started")
            fflush(stdout)
        }
        NSWorkspace.shared.notificationCenter.addObserver(self,selector:#selector(sleeping),
            name:NSWorkspace.willSleepNotification,object:nil)
    }
    @objc func sleeping() { engine?.stop(sleep:engine?.profile.preferences.int("suspendAction") == 1) }
    func windowShouldClose(_ sender: NSWindow) -> Bool {
        if let engine, engine.remote != nil { _ = engine.requestClose(); return false }
        NSApp.terminate(nil)
        return false
    }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard let engine, engine.remote != nil else { return .terminateNow }
        guard !waiting else { return .terminateLater }
        waiting = engine.requestClose()
        return waiting ? .terminateLater : .terminateCancel
    }
    func applicationWillTerminate(_ notification: Notification) {
        engine?.shutdown()
        shell?.shutdown()
    }
}

@MainActor final class Engine {
    let shell: NativeShell
    let surface: VideoSurface
    var profile: Profile
    var remote, discovery, pairing: APRemote?
    var lan: [Row] = [], psn: [Row] = [], hosts: [Row] = []
    var revision = 0, setupID = 0, psnTotal = 0
    var page = "", status = "", state = "", route = "library"
    var target: Row = [:], active: Row = [:]
    var pendingAuto = false, needsLogin = false, connected = false, stopping = false
    var task: Task<Void,Never>?, timeout: Task<Void,Never>?, auth: Task<Void,Never>?
    var tick: Timer?
    var quit: (() -> Void)?
    // Monitoring is a normal, user-ended session, even if both flags were supplied.
    let monitor = CommandLine.arguments.contains("--monitor-session")
    let benchmark = CommandLine.arguments.contains("--benchmark-session") && !CommandLine.arguments.contains("--monitor-session")
    var verify = !CommandLine.arguments.contains("--monitor-session") &&
        (CommandLine.arguments.contains("--verify-session") || CommandLine.arguments.contains("--benchmark-session"))
    var telemetry: Bool { verify || monitor }
    var sampleStart: Double?, lastSample = -1
    var history: [[NSNumber]] = []
    var report: [String:Double] = [:]
    let input = Controls()
    var play = PlaySession()
    let mic = Microphone()
    var activity: NSObjectProtocol?
    var profileSnapshot: [Data] = []

    init(shell: NativeShell, surface: VideoSurface, profile: Profile = Profile()) {
        self.shell = shell
        self.surface = surface
        self.profile = profile
        shell.nativeAction = { [weak self] command, args in self?.perform(command,args) }
    }
    func boot() {
        input.install(self)
        let v = profile.values
        pendingAuto = v.bytes("settings.auto_connect_mac").count == 6
        discover()
        if signedIn { refresh() } else { publish() }
    }
    var signedIn: Bool {
        let v = profile.values
        return !v.text("settings.psn_auth_token").isEmpty || !v.text("settings.psn_refresh_token").isEmpty
    }
    func discover() {
        discovery?.stop(false)
        discovery = nil
        lan = []
        if profile.values["settings.auto_discovery"] as? Bool == false { return }
        let d = APRemote()
        discovery = d
        if !d.discover({ [weak self, weak d] data in
            guard let self, let d, self.discovery === d else { return }
            self.lan = data["hosts"] as? [Row] ?? []
            if self.remote == nil { self.publish(); self.autoConnect() }
        }) { discovery = nil; status = "Local discovery is unavailable." }
    }
    func publish(_ notice: String = "") {
        let v = profile.values, registrations = profile.registrations
        let ps5 = registrations.filter { $0.int("target") >= 1000000 }
        hosts.removeAll()
        func add(_ item: Row, _ reg: Row?, _ transport: String) {
            var row = item
            if let reg {
                row.merge(reg) { a,_ in a }
                row["name"] = reg.text("server_nickname")
                row["ps5"] = reg.int("target") >= 1000000
            }
            row["registered"] = reg != nil
            row["transport"] = transport
            row["index"] = hosts.count
            row["canWake"] = reg != nil && item.flag("standby")
            hosts.append(row)
        }
        let hidden = Profile.rows("hidden_hosts",v).map { $0.bytes("server_mac").hex }
        for item in lan where !hidden.contains(item.text("mac")) {
            add(item,registrations.first { $0.bytes("server_mac").hex == item.text("mac") },"Local network")
        }
        for item in Profile.rows("manual_hosts",v) {
            add(["address":item.text("host"),"name":item.text("host"),"ps5":true,"manual":true],
                registrations.first { item.flag("registered") && $0.bytes("server_mac") == item.bytes("registered_mac") },"Manual")
        }
        for var item in psn {
            item["ps5"] = true
            let matches = ps5.filter { $0.text("server_nickname") == item.text("name") }
            var reg = matches.count == 1 ? matches.first : nil
            if reg == nil, ps5.count == 1, psn.count == 1, psnTotal == 1 {
                let proof = PSN.fingerprint(item.bytes("duid"),ps5[0].bytes("server_mac"))
                let saved = v.bytes("settings.verified_psn_pair")
                if saved == proof { reg = ps5[0] }
                else if saved.isEmpty { item["rename"] = true }
            }
            add(item,reg,"PlayStation Network")
        }
        if signedIn, let first = registrations.first(where: { $0.int("target") < 1000000 }) {
            add(["duid":Data(repeating:65,count:32),"ps5":false],first,"PlayStation Network")
        }
        revision += 1
        var p = profile.preferences
        p["metalActive"] = route == "stream"
        let safe = hosts.map { $0.filter { ["index","name","ps5","registered","transport","standby","canWake"].contains($0.key) } }
        shell.apply(["hosts":safe,"revision":revision,"route":route,"preferences":p,"psnStatus":status,
            "notice":notice,"signedIn":signedIn,"needsLogin":needsLogin,"busy":task != nil || (remote != nil && route != "stream"),
            "canCancel":task != nil || remote != nil,"registered":registrations.count,"discovery":discovery != nil,
            "controllers":GCController.controllers().count,"session":route == "stream","report":report])
    }
    func autoConnect() {
        guard pendingAuto, task == nil, remote == nil, page.isEmpty else { return }
        let mac = profile.values.bytes("settings.auto_connect_mac")
        guard mac.count == 6, let row = hosts.first(where: { $0.bytes("server_mac") == mac && !$0.flag("manual") && (!telemetry || $0["duid"] != nil) }) else { return }
        pendingAuto = false
        connect(row)
    }
    func refresh() {
        guard task == nil,remote == nil,page.isEmpty else { return }
        status = "Looking for consoles…"
        task = Task {
            do {
                let data = try await PSN.list(profile)
                guard !Task.isCancelled else { return }
                psnTotal = data.int("count")
                psn = data["devices"] as? [Row] ?? []
                if telemetry { print("AP discovery enabled=\(psn.count)"); fflush(stdout) }
                needsLogin = false
                status = psn.isEmpty ? (data.int("count") > 0 ? "Remote Play is disabled." : "PSN returned no PS5 consoles.") : ""
            } catch {
                guard !Task.isCancelled else { return }
                if telemetry { print("AP discovery failed"); fflush(stdout) }
                if case PSN.Failure.signIn = error { needsLogin = true }
                status = needsLogin ? "PSN sign-in required." : "PSN refresh failed. Check your connection and retry."
                pendingAuto = false
            }
            task = nil
            publish()
            autoConnect()
            // Keep the current pairing available. Only the user opens sign-in.
        }
        publish()
    }
    func perform(_ command: String, _ a: Row) {
        switch command {
        case "snapshot": publish()
        case "refresh","retry": pendingAuto = false; refresh()
        case "cancel","disconnect": stop()
        case "settingsVisibility": input.settings = a.flag("visible")
        case "hudVisibility": input.hud = a.flag("visible")
        case "fullscreen": surface.window?.toggleFullScreen(nil)
        case "switchLayout", "savedLayout":
            guard route == "stream", !stopping, !benchmark, input.canSwitch else { return }
            input.layout = play.switchLayout(from:input.layout, saved:shell.model.preferences.int("laptopProfile"),
                                             restore:command == "savedLayout", now:CACurrentMediaTime())
            updateOverlay(shell.model.metrics)
        case "toggleStats":
            guard route == "stream", !stopping, !benchmark else { return }
            play.toggleStats(saved:shell.model.preferences.flag("showStats"))
            updateOverlay(shell.model.metrics)
        case "homeButton": remote?.home()
        case "mute": toggleMic()
        case "volume": remote?.volume = Int32(clamping:a.int("value"))
        case "refreshTimings": timings()
        case "exportTimings":
            timings()
            let lines = history.map { $0.map(\.stringValue).joined(separator:",") }
            shell.apply(["timingCSV":"arrival_us,decode_to_display_us,interval_us,decode_us,prepare_us,present_us\n"+lines.joined(separator:"\n")+"\n"])
        case "connect","wake":
            let i = a.int("index",-1)
            guard hosts.indices.contains(i), revision == a.int("revision"),remote == nil,task == nil else { return }
            pendingAuto = false
            let row = hosts[i]
            if command == "wake" { wake(row) }
            else if row.flag("registered") { connect(row) }
            else { openSetup(row.flag("rename") ? "rename" : "pair",row) }
        case "discovery":
            if profile.save(["settings.auto_discovery":discovery == nil]) { discover(); publish() }
        case "advanced","profiles","pair","signIn","manual": openSetup(command)
        case "setup": submit(a)
        case "savePreferences":
            let edits = a.filter { !["profileToken","expected"].contains($0.key) }
            let ok = a.text("profileToken") == profile.token && profile.edit(edits,expected:a["expected"] as? Row ?? [:])
            if ok {
                if edits["showStats"] != nil { play.appliedStats() }
                if edits["laptopProfile"] != nil { play.appliedLayout() }
                syncSettings()
            }
            publish(ok ? "Settings saved." : "Settings changed. Reopen Settings and try again.")
        case "laptop": input.show()
        default: break
        }
    }
    func syncSettings() {
        let p = profile.preferences
        input.configure(profile)
        remote?.volume = Int32(p.int("volume"))
        surface.video.displaySyncEnabled = p.flag("vsync")
    }
    func shutdown() {
        task?.cancel()
        auth?.cancel()
        timeout?.cancel()
        tick?.invalidate()
        pairing?.stop(false)
        discovery?.stop(false)
        surface.showOverlay(nil)
        input.shutdown()
        mic.stop()
    }
}
