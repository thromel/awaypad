// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import Foundation

typealias Row = [String: Any]
extension Dictionary where Key == String, Value == Any {
    func text(_ key: String) -> String { self[key] as? String ?? "" }
    func int(_ key: String, _ fallback: Int = 0) -> Int { (self[key] as? NSNumber)?.intValue ?? fallback }
    func flag(_ key: String) -> Bool { self[key] as? Bool ?? false }
    func bytes(_ key: String) -> Data { self[key] as? Data ?? Data() }
}
extension Data {
    var hex: String { map { String(format: "%02x", $0) }.joined() }
}

// Write only edited keys. Keep the original property-list types so the previous
// app remains usable. Never copy the preferences dictionary into the UI model.
final class Profile {
    static let root = "com.chiaki.Chiaki"
    let base: String
    let name: String
    let token = UUID().uuidString
    var domain: String { name.isEmpty ? base : base + "-" + name }
    var values: Row { read(domain) }
    static func read(_ domain: String) -> Row {
        CFPreferencesCopyMultiple(nil, domain as CFString, kCFPreferencesCurrentUser, kCFPreferencesAnyHost) as? Row ?? [:]
    }
    func read(_ domain: String) -> Row { Self.read(domain) }
    init(base: String = Profile.root) {
        self.base = base
        name = Self.read(base).text("settings.current_profile")
    }
    @discardableResult func save(_ changes: Row, root: Bool = false) -> Bool {
        let key = (root ? base : domain) as CFString
        guard read(base).text("settings.current_profile") == name else { return false }
        CFPreferencesSetMultiple(changes as CFDictionary, nil, key, kCFPreferencesCurrentUser, kCFPreferencesAnyHost)
        return CFPreferencesSynchronize(key, kCFPreferencesCurrentUser, kCFPreferencesAnyHost)
    }
    static func rows(_ prefix: String, _ v: Row) -> [Row] {
        (0..<min(1024, max(0,v.int(prefix + ".size")))).map { i in
            let start = "\(prefix).\(i+1)."
            var result: Row = [:]
            for (k, value) in v where k.hasPrefix(start) { result[String(k.dropFirst(start.count))] = value }
            return result
        }
    }
    var registrations: [Row] { Self.rows("registered_hosts", values) }
    var profiles: [String] { Self.rows("profiles",read(base)).map { $0.text("settings.profile_name") } }
    func switchTo(_ new: String, create: Bool) -> Bool {
        var changes: Row = ["settings.current_profile":new]
        if create {
            guard new.range(of: "^[a-zA-Z0-9 _-]{1,40}$",options: .regularExpression) != nil,
                  !profiles.contains(where: { $0.lowercased() == new.lowercased() }),
                  read(base + "-" + new).isEmpty else { return false }
            let i = profiles.count+1
            changes["profiles.size"] = i
            changes["profiles.\(i).settings.profile_name"] = new
        } else if !new.isEmpty && !profiles.contains(new) { return false }
        return save(changes,root:true)
    }
    func append(_ table: String, _ fields: Row) -> Bool {
        let v = values
        let n = v.int(table + ".size")
        guard (0..<1024).contains(n), !v.keys.contains(where: { $0.hasPrefix("\(table).\(n+1).") }) else { return false }
        if table == "registered_hosts" {
            let mac = fields.bytes("server_mac")
            guard mac.count == 6, mac.contains(where: { $0 != 0 }), fields.bytes("rp_key").count == 16,
                  fields.bytes("rp_regist_key").count == 16, !registrations.contains(where: { $0.bytes("server_mac") == mac }) else { return false }
        }
        var changes: Row = [table+".size":n+1]
        for (k,value) in fields { changes["\(table).\(n+1)."+k] = value }
        return save(changes)
    }
    static let buttons = ["Cross","Moon","Box","Pyramid","D-Pad Left","D-Pad Right","D-Pad Up","D-Pad Down",
        "L1","R1","L3","R3","Options","Share","Touchpad","PS","L2","R2","Left Stick Right","Left Stick Left",
        "Left Stick Up","Left Stick Down","Right Stick Right","Right Stick Left","Right Stick Up","Right Stick Down"]
    static let defaults = ["Return","Backspace","\\","C","Left","Right","Up","Down","2","3","5","6","O","F","T","Esc","1","4","]","[","Ins","Del","=","-","PgUp","PgDown"]
    static func key(_ i: Int) -> String { "keymap."+buttons[i].lowercased().replacingOccurrences(of:" ",with:"_") }
    var bindings: [String] {
        let data = values
        return Self.defaults.indices.map { data[Self.key($0)] as? String ?? Self.defaults[$0] }
    }

    struct Option {
        let id, path, group, label: String
        let initial: NSNumber
        let choices: [Int]
        let titles: [String]
        let range: ClosedRange<Int>?
        init(_ id: String, _ path: String, _ group: String, _ label: String, _ initial: NSNumber,
             _ choices: [Int] = [], _ titles: [String] = [], range: ClosedRange<Int>? = nil) {
            self.id = id
            self.path = "settings."+path
            self.group = group
            self.label = label
            self.initial = initial
            self.choices = choices
            self.titles = titles
            self.range = range
        }
        var toggle: Bool { choices.isEmpty && range == nil }
        func valid(_ n: NSNumber) -> Bool {
            if toggle { return CFGetTypeID(n) == CFBooleanGetTypeID() }
            guard CFGetTypeID(n) != CFBooleanGetTypeID(), n.doubleValue == Double(n.intValue) else { return false }
            if id.hasPrefix("bitrate") && (1..<2000).contains(n.intValue) { return false }
            return range?.contains(n.intValue) ?? choices.contains(n.intValue)
        }
        var storage: [String] {
            if id.hasPrefix("resolution") { return titles }
            if id.hasPrefix("codec") { return ["h264","h265"] }
            if id == "disconnectAction" { return ["nothing","sleep","ask"] }
            if id == "suspendAction" { return ["nothing","sleep"] }
            return []
        }
        func load(_ v: Row) -> NSNumber {
            if let i = storage.firstIndex(of:v.text(path)) { return NSNumber(value:choices[i]) }
            guard let n = v[path] as? NSNumber else { return initial }
            return toggle ? NSNumber(value:n.boolValue) : valid(n) ? n : initial
        }
        func row(_ v: Row) -> Row {
            var row: Row = ["key":id,"group":group,"label":label,"value":load(v),"kind":toggle ? "switch" : range == nil ? "choice" : "number",
             "step":1.0]
            // The settings stepper expects Double bounds, even for integer options.
            if let range { row["min"] = Double(range.lowerBound); row["max"] = Double(range.upperBound) }
            if !choices.isEmpty { row["values"] = choices; row["titles"] = titles }
            return row
        }
    }
    static let options: [Option] = {
        var list = [
            Option("quality","native_quality","Metal","High-quality upscaling",true),
            Option("scale","native_scale","Metal","Scale video",0,[0,1,2],["Fit","Stretch","Fill"]),
            Option("vsync","vsync","Metal","Synchronize with display",false),
            Option("prediction","gap_prediction","Metal","Predict recurring gaps",true),
            Option("showStats","show_stream_stats","Metal","Show stream statistics",false),
            Option("diagnostics","frame_diagnostics","Metal","Record frame timings",false),
            Option("idr","idr_on_fec_failure","Network","Request a keyframe after failed repair",false),
            Option("guess","port_guessing_enabled","Network","Force port guessing",false),
            Option("ports","port_guessing_count","Network","Ports to try",75,range:1...500),
            Option("sockets","port_guessing_socket_count","Network","Socket limit",250,range:1...500),
            Option("volume","audio_volume","Session","Volume",128,range:0...128),
            Option("startFullscreen","native_start_fullscreen","Session","Start streams in full screen",false),
            Option("disconnectAction","disconnect_action","Session","When closing",2,[0,1,2],["Leave awake","Rest mode","Ask"]),
            Option("suspendAction","suspend_action","Session","When sleeping",0,[0,1],["Leave awake","Rest mode"]),
            Option("keyboard","keyboard_enabled","Input","Keyboard enabled",true),
            Option("mouseTouch","mouse_touch_enabled","Input","Drag for touchpad",true),
            Option("hideCursor","hide_cursor","Input","Hide pointer",true),
            Option("laptopProfile","laptop_profile","Input","Layout",0,[0,1,2,3],["Original","Keyboard","Keyboard and pointer","Driving"]),
            Option("sensitivity","laptop_sensitivity","Input","Pointer sensitivity (%)",100,range:25...200),
            Option("backgroundController","allow_joystick_background_events","Privacy","Allow background controller input",true),
            Option("startMicUnmuted","start_mic_unmuted","Privacy","Start microphone unmuted",false)]
        for (suffix,group) in [("_remote_ps5","PS5 remote"),("_local_ps5","PS5 local"),("_local_ps4","PS4 local"),("_remote_ps4","PS4 remote")] {
            let id = suffix == "_remote_ps5" ? "" : suffix
            list += [Option("resolution"+id,"resolution"+suffix,group,"Resolution",suffix == "_local_ps5" ? 1080 : 720,
                            [360,540,720,1080],["360p","540p","720p","1080p"]),
                     Option("fps"+id,"fps"+suffix,group,"Frames per second",60,[30,60],["30","60"]),
                     Option("bitrate"+id,"bitrate"+suffix,group,"Bitrate in kbps (0 for Auto)",0,range:0...100000)]
            if suffix.hasSuffix("ps5") { list.append(Option("codec"+id,"codec"+suffix,group,"Codec",1,[0,1],["H.264","HEVC"])) }
        }
        return list
    }()
    var preferences: Row {
        let v = values
        var p: Row = ["profileToken":token,"nativeMetal":true,"metalAvailable":true,"hdrAvailable":false,
            "directMapping":true,"autoRates":["360":2000,"540":6000,"720":10000,"1080":15000]]
        for opt in Self.options { p[opt.id] = opt.load(v) }
        return p
    }
    func edit(_ changes: Row, expected: Row) -> Bool {
        let v = values
        var writes: Row = [:]
        guard !expected.isEmpty, changes.count == expected.count else { return false }
        for (id,old) in expected {
            guard let option = Self.options.first(where: { $0.id == id }), let n = changes[id] as? NSNumber,
                  option.valid(n), option.load(v).isEqual(old) else { return false }
            if let i = option.choices.firstIndex(of:n.intValue), !option.storage.isEmpty { writes[option.path] = option.storage[i] }
            else if option.toggle { writes[option.path] = n.boolValue }
            else { writes[option.path] = n.intValue }
        }
        return save(writes)
    }
}
