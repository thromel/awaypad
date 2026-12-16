// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import AppKit

extension Engine {
    func openSetup(_ next: String, _ row: Row = [:]) {
        guard page.isEmpty, (remote == nil || ["advanced","pin"].contains(next)),
              task == nil || next == "advanced" else { return }
        pendingAuto = false
        setupID += 1
        page = next
        target = row
        let v = profile.values, regs = profile.registrations
        profileSnapshot = regs.map { $0.bytes("server_mac") }
        let keys = profile.bindings
        var form: Row = ["id":setupID,"page":page,"labels":regs.map { $0.text("server_nickname") },
            "hasAccount":Data(base64Encoded:v.text("settings.psn_account_id"))?.count == 8,
            "ps5":row["ps5"] as? Bool ?? true,"selectedHost":!row.text("address").isEmpty,
            "canAutoPair":row.bytes("duid").count == 32 && !row.flag("registered"),
            "streaming":remote != nil,"profile":profile.name,"profiles":profile.profiles,
            "automatic":profileSnapshot.firstIndex(of:v.bytes("settings.auto_connect_mac")) ?? -1]
        if page == "advanced" {
            form["fields"] = Profile.options.map { $0.row(v) }
            form["bindings"] = Profile.buttons.indices.map { ["buttonName":Profile.buttons[$0],"keyName":keys[$0]] }
        }
        shell.apply(["setup":form])
    }
    func finishSetup() {
        auth?.cancel()
        auth = nil
        pairing?.stop(false)
        pairing = nil
        page = ""
        state = ""
        target = [:]
        shell.apply(["closeSetup":setupID])
    }
    func message(_ text: String) { shell.apply(["setupStatus":["id":setupID,"message":text]]) }
    static func address(_ value: String) -> Bool {
        guard !value.isEmpty, value.utf8.count <= 253 else { return false }
        if value.contains(":") {
            var addr = in6_addr()
            return inet_pton(AF_INET6,value,&addr) == 1
        }
        return value.split(separator:".",omittingEmptySubsequences:false).allSatisfy {
            $0.utf8.count <= 63 && $0.first != "-" && $0.last != "-" && !$0.isEmpty &&
            $0.allSatisfy { $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "-") }
        }
    }
    func submit(_ a: Row) {
        guard !page.isEmpty,a.int("id") == setupID else { return }
        let op = a.text("op"), i = a.int("index",-1), pin = a.text("pin")
        let v = profile.values
        if op == "cancel" {
            let unlock = page == "pin"
            finishSetup()
            if unlock { stop() }
            return
        }
        guard profileSnapshot == profile.registrations.map({ $0.bytes("server_mac") }) else {
            message("The console list changed. Close and reopen this window.")
            return
        }
        let valid = profileSnapshot.indices.contains(i)
        var ok = false
        switch (page,op) {
        case ("signIn","browser"):
            state = UUID().uuidString
            guard let url = PSN.login(state:state),NSWorkspace.shared.open(url) else {
                state = ""
                message("Could not open your default browser.")
                return
            }
            message("Complete sign-in in your browser, then paste the final address here.")
            return
        case ("signIn","authorize"):
            guard let code = PSN.callback(a.text("redirect"),state:state) else {
                message("Use the final redirect from the most recent sign-in tab.")
                return
            }
            state = ""
            auth = Task {
                do {
                    try await PSN.exchange(profile,code:code)
                    guard !Task.isCancelled else { return }
                    needsLogin = false
                    finishSetup()
                    refresh()
                } catch {
                    if !Task.isCancelled { message("Could not verify the original account. Start sign-in again.") }
                }
            }
            return
        case ("pair","pair"):
            let host = target.text("address").isEmpty ? a.text("address") : target.text("address")
            guard Self.address(host),ConsoleSetup.digits(pin,count:8),[800,900,1000,1000100].contains(a.int("target")),
                  a.text("consolePin").isEmpty || ConsoleSetup.digits(a.text("consolePin"),count:4) else {
                message("Check the address and link code.")
                return
            }
            let account = a.flag("saved") ? v.text("settings.psn_account_id") : a.text("account")
            var config: Row = ["address":host,"pin":pin,"target":a.int("target")]
            if a.int("target") == 800, (1...16).contains(account.utf8.count) { config["online"] = account }
            else if let bytes = Data(base64Encoded:account), bytes.count == 8 { config["account"] = bytes }
            else { message("Check the account ID."); return }
            let worker = APRemote()
            pairing = worker
            worker.pair(config) { [weak self,weak worker] result in
                guard let self, let worker, self.pairing === worker else { return }
                self.pairing = nil
                var r = result
                r["console_pin"] = a.text("consolePin")
                guard self.profile.append("registered_hosts",r) else {
                    self.message("Pairing failed or the console already exists. Existing registrations were kept.")
                    return
                }
                if !self.addAddress(host,mac:r.bytes("server_mac")) { self.status = "Paired. Add the address manually if needed." }
                self.finishSetup()
                self.publish("Console paired.")
            }
            return
        case ("manual","add"):
            ok = (valid || i == -1) && addAddress(a.text("address"),mac:valid ? profileSnapshot[i] : Data())
        case ("pair","autoPair") where target.bytes("duid").count == 32:
            var row = target
            row["autoPair"] = true
            finishSetup()
            connect(row)
            return
        case ("rename","verify"):
            let regs = profile.registrations.filter { $0.int("target") >= 1000000 }
            guard regs.count == 1, target.flag("rename"),v.bytes("settings.verified_psn_pair").isEmpty else { break }
            let row = target.merging(regs[0]) { a,_ in a }
            finishSetup()
            connect(row)
            return
        case ("pin","unlock") where ConsoleSetup.digits(pin,count:4):
            remote?.unlock(pin)
            finishSetup()
            return
        case ("advanced","apply"):
            ok = profile.edit(a["edits"] as? Row ?? [:],expected:a["expected"] as? Row ?? [:])
            if ok { syncSettings() }
        case ("advanced","binding") where remote == nil:
            let value = a.text("key")
            guard Profile.buttons.indices.contains(i),profile.bindings[i] == a.text("previous"),
                  Controls.validKey(value) else { message("Choose a letter, number, arrow, Space or Return."); return }
            ok = profile.save([Profile.key(i):value.count == 1 ? value.uppercased() : value])
            input.configure(profile)
        case ("advanced","consolePin") where remote == nil && valid && ConsoleSetup.digits(pin,count:4):
            ok = profile.save(["registered_hosts.\(i+1).console_pin":pin])
        case ("advanced","automatic") where remote == nil && (valid || i == -1):
            ok = profile.save(["settings.auto_connect_mac":valid ? profileSnapshot[i] : Data()])
        case ("advanced","profile"),("profiles","profile"):
            guard remote == nil,task == nil,profile.switchTo(a.text("name"),create:a.flag("create")) else { break }
            finishSetup()
            profile = Profile(base:profile.base)
            psn = []
            needsLogin = false
            history = []
            report = [:]
            status = ""
            input.configure(profile)
            discover()
            if signedIn { refresh() } else { publish() }
            return
        default: break
        }
        if ok { finishSetup(); publish("Saved.") }
        else { message("Could not save. Check your entries and reopen if the profile changed.") }
    }
    func addAddress(_ address: String,mac: Data) -> Bool {
        guard Self.address(address) else { return false }
        let rows = Profile.rows("manual_hosts",profile.values)
        let id = (rows.map { $0.int("id") }.max() ?? -1) + 1
        return profile.append("manual_hosts",["host":address,"id":id,"registered":mac.count == 6,"registered_mac":mac])
    }
}
