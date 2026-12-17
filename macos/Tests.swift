// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import Foundation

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
        let s = Controls.compose(keys:["W","D","4"],bindings:Profile.defaults,layout:2,dx:4,dy:0)
        precondition(s.ly < 0 && s.lx > 0 && s.rx > 0 && s.r2 == 255)
        let idle = Controls.compose(keys:[],bindings:Profile.defaults,layout:1,dx:0,dy:0)
        precondition(idle.buttons == 0 && idle.touchX == -1 && idle.ly == 0)
        print("Standalone offline tests passed.")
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
