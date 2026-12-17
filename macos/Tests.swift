// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import AppKit

@MainActor enum Tests {
    static func run() {
        precondition(APVideoTest())
        let base = "com.thromel.AwayPad.Test."+UUID().uuidString
        defer {
            UserDefaults.standard.removePersistentDomain(forName:base)
            UserDefaults.standard.removePersistentDomain(forName:base+"-Travel")
        }
        let profile = Profile(base:base)
        precondition(profile.save(["settings.resolution_remote_ps5":"1080p","settings.bitrate_remote_ps5":20000,
            "settings.psn_refresh_token":"sample","settings.keyboard_enabled":false]))
        let p = profile.preferences
        precondition(p.int("resolution") == 1080 && p.int("bitrate") == 20000 && !p.flag("keyboard"))
        precondition(!p.keys.contains(where:{ $0.contains("psn_") }))
        precondition(profile.edit(["bitrate":16000],expected:["bitrate":20000]))
        precondition(!profile.edit(["bitrate":18000],expected:["bitrate":20000]))
        precondition(!profile.edit(["bitrate":50],expected:["bitrate":16000]))
        precondition(!profile.edit(["psn_refresh_token":5],expected:["psn_refresh_token":"sample"]))
        precondition(profile.values.text("settings.psn_refresh_token") == "sample")
        let mac = Data(repeating:1,count:6)
        let row: Row = ["server_mac":mac,"server_nickname":"Test","target":1000100,
            "rp_key":Data(count:16),"rp_regist_key":Data(count:16)]
        precondition(profile.append("registered_hosts",row))
        precondition(!profile.append("registered_hosts",row) && profile.registrations.count == 1)
        let options = Profile.options.compactMap { AdvancedOption($0.row(profile.values)) }
        let preset = AdvancedPreset(options:options)
        precondition((try? AdvancedPreset.changes(preset.data,options:options))?.isEmpty == true)
        precondition(profile.switchTo("Travel",create:true))
        let other = Profile(base:base)
        precondition(other.name == "Travel" && other.registrations.isEmpty && !profile.save(["wrong":true]))
        precondition(other.switchTo("",create:false) && profile.registrations.count == 1)
        // Re-open the shared domain exactly as an upgrade would. A prior
        // client can leave unrelated settings alongside the pairing.
        precondition(profile.save(["settings.auto_connect_mac":mac, "settings.legacy_test":"kept",
                                   "settings.bitrate_remote_ps5":20000]))
        let upgraded = Profile(base:base)
        precondition(upgraded.registrations.first?.bytes("rp_key") == row.bytes("rp_key"))
        precondition(upgraded.registrations.first?.bytes("rp_regist_key") == row.bytes("rp_regist_key"))
        precondition(upgraded.values.bytes("settings.auto_connect_mac") == mac)
        precondition(upgraded.preferences.int("bitrate") == 20000 && !upgraded.preferences.flag("keyboard"))
        precondition(upgraded.values.text("settings.psn_refresh_token") == "sample")
        precondition(upgraded.values.text("settings.legacy_test") == "kept")
        let url = PSNClient.REDIRECT_PAGE+"?code=example&state=one"
        precondition(PSN.callback(url,state:"one") == "example" && PSN.callback(url,state:"two") == nil)
        precondition(PSN.callback(url+"&code=extra",state:"one") == nil)
        precondition(PSN.callback(url.replacingOccurrences(of:"https:",with:"http:"),state:"one") == nil)
        precondition((try? PSN.match("18446744073709551615",previous:"")) != nil)
        precondition((try? PSN.match("1",previous:"other")) == nil)
        precondition(PSN.date.date(from:PSN.date.string(from:Date())) != nil)
        precondition(Engine.address("127.0.0.1") && Engine.address("::1") && !Engine.address("https://example.com"))
        let map = Controls.layoutBindings(Profile.defaults,layout:2)
        let s = Controls.compose(keys:["W","D","4"],bindings:map,layout:2,dx:0.75,dy:0)
        precondition(s.ly < 0 && s.lx > 0 && s.rx > 0 && s.r2 == 255)
        let idle = Controls.compose(keys:[],bindings:map,layout:1,dx:0,dy:0)
        precondition(idle.buttons == 0 && idle.touchX == -1 && idle.ly == 0)
        let car = Controls.compose(keys:["W","A"],bindings:map,layout:3,dx:0,dy:0)
        precondition(car.r2 == 255 && car.l2 == 0 && car.lx == -32767 && car.ly == 0)
        let brake = Controls.compose(keys:["SHIFT","S","D"],bindings:map,layout:3,dx:0,dy:0)
        precondition(brake.r2 == 0 && brake.l2 == 128 && brake.ly == 0 && brake.lx == 16384)
        var old = Profile.defaults
        old[0] = "W"
        precondition(Controls.layoutBindings(old,layout:0) == old)
        precondition(Controls.layoutBindings(old,layout:1)[0].isEmpty)
        precondition(profile.edit(["laptopProfile":3],expected:["laptopProfile":0]))
        precondition(Profile(base:base).preferences.int("laptopProfile") == 3)
        var aim = PointerStick()
        aim.move(x:0.25,y:0,at:1)
        let slow = aim.axes(at:1,gain:100)
        precondition(slow.x > 0.24 && slow.y == 0)
        aim.move(x:0.25,y:0,at:1.002)
        aim.move(x:0,y:0,at:1.003)
        precondition(aim.axes(at:1.004,gain:100).x > slow.x)
        aim.move(x:-90,y:90,at:1.006)
        let axes = aim.axes(at:1.007,gain:200)
        precondition(axes.x < 0 && axes.y > 0 && abs(hypot(axes.x,axes.y)-1) < 0.001)
        precondition(aim.axes(at:1.052,gain:100) == .zero)
        let manual = Controls.compose(keys:["I"],bindings:map,layout:2,dx:axes.x,dy:axes.y)
        precondition(manual.ry == -32767 && manual.rx == 0)
        precondition(!profile.preferences.flag("startFullscreen"))
        precondition(profile.edit(["startFullscreen":true],expected:["startFullscreen":false]))
        precondition(Profile(base:base).preferences.flag("startFullscreen"))
        checkPlaySession()
        print("Standalone offline tests passed.")
    }
    static func checkPlaySession() {
        var session = PlaySession()
        let counters: Row = ["fps":0.0,"mbps":20.0,"gaps":3,"unfilledMs":12.0,"rateReady":true]
        precondition(session.overlay(counters,savedStats:false,activeLayout:0,now:0) == nil)
        let car = session.switchLayout(from:0,saved:0,restore:false,now:1)
        precondition(car == 3 && session.layout == 3)
        precondition(session.overlay(counters,savedStats:false,activeLayout:car,now:2)?.layout == 3)
        precondition(session.overlay(counters,savedStats:false,activeLayout:car,now:3) == nil)
        session.toggleStats(saved:false)
        let stats = session.overlay(counters,savedStats:false,activeLayout:car,now:4)?.stats
        precondition(stats?.rate == "0" && stats?.bitrate == "20.0" && stats?.gaps == 3 && stats?.silence == "12")
        precondition(PlayReadout(["fps":0.0]).rate == "–")
        let walk = session.switchLayout(from:car,saved:0,restore:false,now:5)
        precondition(walk == 2 && session.layout == 2)
        precondition(session.switchLayout(from:walk,saved:0,restore:true,now:6) == 0 && session.layout == nil)
        session.toggleStats(saved:false)
        precondition(session.overlay(counters,savedStats:false,activeLayout:0,now:9) == nil)
        session.appliedStats()
        precondition(session.overlay(counters,savedStats:true,activeLayout:0,now:9)?.stats != nil)
    }

    // Exercise menu dispatch and the actual video surface without booting
    // discovery, attaching an APRemote, or making a window visible.
    static func playUI() {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let frame = NSRect(x:0,y:0,width:760,height:480)
        let window = NSWindow(contentRect:frame,styleMask:[.titled],backing:.buffered,defer:false)
        window.isReleasedWhenClosed = false
        let surface = VideoSurface(frame:frame)
        window.contentView = surface
        let shell = NativeShell(view:surface,owner:nil,action:nil,preview:false)
        let profile = Profile(base:"com.thromel.AwayPad.Test."+UUID().uuidString)
        let engine = Engine(shell:shell,surface:surface,profile:profile)
        defer { engine.shutdown(); shell.shutdown(); window.close() }
        engine.input.install(engine)
        engine.perform("switchLayout",[:])
        precondition(engine.input.layout == 0)
        engine.route = "stream"
        engine.publish()
        shell.model.send("switchLayout")
        precondition(engine.input.layout == 3 && surface.overlay?.rootView.layout == 3)
        engine.syncSettings()
        precondition(engine.input.layout == 3 && profile.preferences.int("laptopProfile") == 0)
        shell.model.send("toggleStats")
        surface.layoutSubtreeIfNeeded()
        guard let host = surface.overlay else { preconditionFailure() }
        precondition(host.rootView.stats != nil && host.frame.width > 200 && surface.bounds.contains(host.frame))
        precondition(surface.hitTest(NSPoint(x:host.frame.midX,y:host.frame.midY)) === surface)
        engine.input.settings = true
        shell.model.send("switchLayout")
        precondition(engine.input.layout == 3)
        engine.input.settings = false
        shell.model.send("switchLayout")
        precondition(engine.input.layout == 2)
        shell.model.send("savedLayout")
        precondition(engine.input.layout == 0)
        shell.model.send("switchLayout")
        engine.receive(["ended":"Offline fixture"], APRemote())
        precondition(surface.overlay == nil && engine.remote == nil && !profile.preferences.flag("showStats"))
        precondition(engine.input.layout == 0 && engine.play.stats == nil && engine.play.layout == nil)
        print("Offline stream shortcuts, overlay placement, click-through and cleanup passed.")
    }

    static func profile() {
        let profile = Profile(), p = profile.preferences, v = profile.values
        let valid = profile.registrations.contains {
            $0.bytes("server_mac") == v.bytes("settings.auto_connect_mac") &&
            $0.bytes("rp_regist_key").count == 16 && $0.bytes("rp_key").count == 16
        }
        print("Registered auto-connect target readable:", valid)
        print("Remote PS5 1080p60 HEVC at 20 Mbps:",p.int("resolution")==1080 && p.int("fps")==60 && p.int("codec")==1 && p.int("bitrate")==20000)
        print("Account readable:",Data(base64Encoded:v.text("settings.psn_account_id"))?.count == 8)
        print("Access expiry readable:", PSN.date.date(from:v.text("settings.psn_auth_token_expiry")) != nil)
    }
}
