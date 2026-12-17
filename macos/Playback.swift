// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import AppKit
import AVFoundation

extension Engine {
    @discardableResult func wake(_ row: Row) -> Bool {
        let ok = APRemote.wake(row.text("address"),key:row.bytes("rp_regist_key"),ps5:row.flag("ps5"))
        status = ok ? "Wake request sent." : "Could not wake the console."
        publish()
        return ok
    }
    func connect(_ row: Row) {
        guard remote == nil,task == nil,page.isEmpty else { return }
        if row.flag("standby") {
            guard wake(row) else { return }
            task = Task {
                try? await Task.sleep(for:.seconds(6))
                if Task.isCancelled { return }
                task = nil
                var ready = row
                ready["standby"] = false
                connect(ready)
            }
            publish()
            return
        }
        let v = profile.values, p = profile.preferences
        let internet = row["duid"] != nil
        let local = !internet && !row.flag("manual")
        var c = p.merging(row) { _,r in r }
        if internet {
            guard let account = Data(base64Encoded:v.text("settings.psn_account_id")), account.count == 8,
                  PSN.valid(v.text("settings.psn_auth_token")), !needsLogin else { openSetup("signIn"); return }
            c["access"] = v.text("settings.psn_auth_token")
            c["account"] = account
        }
        let suffix = row.flag("ps5") ? (local ? "_local_ps5" : "") : (local ? "_local_ps4" : "_remote_ps4")
        for key in ["resolution","fps","bitrate","codec"] { c[key] = p[key+suffix] ?? 0 }
        c["preset"] = ([360,540,720,1080].firstIndex(of:c.int("resolution")) ?? 2) + 1
        c["maxLoss"] = v["settings.packet_loss_reported_max"] ?? v["settings.packet_loss_max"] ?? 0.05
        let session = APRemote()
        remote = session
        connected = false
        stopping = false
        active = row
        route = "psn"
        status = row.flag("autoPair") ? "Pairing with your console…" : "Establishing Remote Play…"
        play = PlaySession()
        history = []
        report = [:]
        syncSettings()
        publish()
        activity = ProcessInfo.processInfo.beginActivity(options:[.userInitiated,.idleDisplaySleepDisabled],reason:"Remote Play")
        deadline(90)
        if telemetry {
            sampleStart = nil
            lastSample = -1
            print("AP connecting psn=\(internet) target=\(c.int("bitrate"))")
            fflush(stdout)
            c["diagnostics"] = true
        }
        c["refreshInterval"] = surface.window?.screen?.minimumRefreshInterval
        session.start(c,layer:surface.video) { [weak self,weak session] event in
            guard let self,let session,self.remote === session else { return }
            self.receive(event,session)
        }
    }
    func deadline(_ seconds: Int) {
        timeout?.cancel()
        timeout = Task {
            try? await Task.sleep(for:.seconds(seconds))
            if !Task.isCancelled { stop(); status = "Connection timed out."; publish() }
        }
    }
    func receive(_ event: Row,_ session: APRemote) {
        if let reason = event["ended"] as? String {
            timeout?.cancel()
            tick?.invalidate()
            tick = nil
            if let activity { ProcessInfo.processInfo.endActivity(activity); self.activity = nil }
            surface.showOverlay(nil)
            play = PlaySession()
            input.reset()
            mic.stop()
            timings()
            if page == "pin" { finishSetup() }
            remote = nil
            active = [:]
            connected = false
            route = "library"
            input.configure(profile)
            surface.window?.title = "AwayPad"
            if status != "Connection timed out." && !status.hasPrefix("Pairing ") {
                status = stopping ? "" : reason
            }
            stopping = false
            publish()
            if telemetry {
                print("AP ended idle=\(route == "library") intervalP95=\(report["interval"] ?? 0) displayP95=\(report["display"] ?? 0)")
                if benchmark {
                    let delays = history.dropFirst(60).map { $0[1].intValue }.sorted()
                    if !delays.isEmpty {
                        print("AP latency medianUs=\(delays[(delays.count-1)/2]) tailUs=\(delays[(delays.count-1)*95/100])")
                    }
                }
                fflush(stdout)
            }
            if benchmark {
                DispatchQueue.main.async { NSApp.terminate(nil) }
            }
            verify = false
            quit?()
            return
        }
        guard !stopping else { return }
        if let registration = event["registration"] as? Row,active.flag("autoPair") {
            status = profile.append("registered_hosts",registration) ? "Pairing complete." : "Pairing skipped. Existing registration preserved."
            publish()
        }
        if event.flag("pin") {
            let pin = active.text("console_pin")
            if !event.flag("retry"),ConsoleSetup.digits(pin,count:4) { session.unlock(pin) }
            else {
                deadline(120)
                openSetup("pin")
                if event.flag("retry") { message("Incorrect PIN. Try again.") }
            }
        }
        if event.flag("audioError") { surface.window?.title = "AwayPad · Audio output unavailable" }
        if event.flag("connected") {
            connected = true
            if telemetry { print("AP connected"); fflush(stdout) }
            if active.flag("rename") {
                let proof = PSN.fingerprint(active.bytes("duid"),active.bytes("server_mac"))
                profile.save(["settings.verified_psn_pair":proof])
            }
            deadline(45)
            status = "Connected. Waiting for video…"
            publish()
            tick = Timer.scheduledTimer(withTimeInterval:0.25,repeats:true) { [weak self] _ in
                MainActor.assumeIsolated { self?.sample() }
            }
        }
    }
    func sample() {
        guard let session = remote,!stopping else { return }
        // Follow display changes without querying AppKit on the Metal queue.
        session.updateRefreshInterval(surface.window?.screen?.minimumRefreshInterval ?? 0)
        var metrics = session.stats()
        if route != "stream",metrics.int("presented") > 0 {
            timeout?.cancel()
            route = "stream"
            status = ""
            publish()
            if !telemetry && shell.model.preferences.flag("startMicUnmuted") { toggleMic() }
            if !benchmark { input.begin() }
            if !telemetry, shell.model.preferences.flag("startFullscreen"),
               let window = surface.window, window.isKeyWindow, window.attachedSheet == nil,
               !window.styleMask.contains(.fullScreen) {
                window.toggleFullScreen(nil)
            }
        }
        if telemetry && metrics.int("presented") > 0 {
            let now = CACurrentMediaTime()
            if sampleStart == nil { sampleStart = now }
            let seconds = now - (sampleStart ?? now)
            let elapsed = Int(seconds)
            if elapsed != lastSample && (monitor || benchmark || elapsed % 5 == 0) {
                lastSample = elapsed
                let safe = ["height","hevc","frames","presented","errors","gaps","lost","repaired","audioFrames","audible","skipCount","missing","trimmed","overflow","underruns","reserve","queued","arrivalGaps","maxGapUs","concealed","unfilled",
                    "decoded","submitted","rejected","awaitingDisplay"]
                var line = "AP t=\(elapsed) " + safe.map { "\($0)=\(metrics.int($0))" }.joined(separator:" ")
                if monitor || benchmark {
                    line += " ms=\(Int(seconds*1000))"
                    for key in ["missingMs","skippedMs","mbps"] {
                        let n = (metrics[key] as? NSNumber)?.doubleValue ?? 0
                        line += " \(key)Milli=\(Int((n*1000).rounded()))"
                    }
                }
                print(line)
                fflush(stdout)
            }
            if verify && elapsed >= (benchmark ? 65 : 40) { stop(sleep:false); return }
        }
        metrics["volume"] = session.volume
        metrics["renderer"] = "Metal"
        metrics["muted"] = !mic.enabled
        metrics["fullscreen"] = surface.window?.styleMask.contains(.fullScreen) == true
        if route == "stream" && !benchmark { updateOverlay(metrics) }
        shell.apply(["metrics":metrics])
    }
    func updateOverlay(_ metrics: Row) {
        surface.showOverlay(play.overlay(metrics, savedStats:shell.model.preferences.flag("showStats"),
                                         activeLayout:input.layout, now:CACurrentMediaTime()))
    }
    func timings() {
        if let remote {
            history = remote.records()
            report = [:]
            let stats = remote.stats()
            for key in ["underruns","missingMs","concealedMs","unfilledMs","skippedMs","queued","reserve"] {
                report[key] = (stats[key] as? NSNumber)?.doubleValue
            }
            if !history.isEmpty {
                for key in ["frames","presented","gaps","fps","lost","repaired","skipCount",
                            "arrivalGaps","decoded","submitted","rejected","awaitingDisplay"] {
                    report[key] = (stats[key] as? NSNumber)?.doubleValue
                }
                report["failed"] = Double(stats.int("errors"))
                report["maxGapMs"] = Double(stats.int("maxGapUs"))/1000
                for (key,i) in [("display",1),("interval",2),("decode",3),("prepare",4),("present",5)] {
                    let values = history.compactMap { row -> Double? in
                        guard row.indices.contains(i), i != 2 || row[i].intValue > 0 else { return nil }
                        return row[i].doubleValue
                    }.sorted()
                    if !values.isEmpty { report[key] = values[(values.count-1)*95/100]/1000 }
                }
            }
        }
        shell.apply(["report":report])
    }
    func requestClose() -> Bool {
        var action = profile.preferences.int("disconnectAction")
        if action == 2 && connected {
            let alert = NSAlert()
            alert.messageText = "Disconnect from Remote Play?"
            alert.addButton(withTitle:"Leave Awake")
            alert.addButton(withTitle:"Cancel")
            alert.addButton(withTitle:"Enter Rest Mode")
            let response = alert.runModal()
            if response == .alertSecondButtonReturn { return false }
            action = response == .alertThirdButtonReturn ? 1 : 0
        }
        stop(sleep:action == 1)
        return true
    }
    func stop(sleep: Bool = false) {
        pendingAuto = false
        task?.cancel()
        task = nil
        timeout?.cancel()
        surface.showOverlay(nil)
        if let remote {
            guard !stopping else { return }
            stopping = true
            input.reset()
            mic.stop()
            status = "Disconnecting…"
            route = "psn"
            remote.stop(sleep && connected && !verify)
        } else { route = "library"; status = "" }
        publish()
    }
    func toggleMic() {
        guard let session = remote,connected,!stopping else { return }
        if mic.enabled { mic.stop(); session.microphone(false); sample(); return }
        Task {
            let permission = await AVCaptureDevice.requestAccess(for:.audio)
            guard remote === session,connected,!stopping,!mic.enabled else { return }
            if permission && mic.start(session) { session.microphone(true) }
            else { surface.window?.title = "AwayPad · Microphone unavailable" }
            sample()
        }
    }
}

final class Microphone {
    private var engine: AVAudioEngine?
    var enabled: Bool { engine != nil }
    func start(_ session: APRemote) -> Bool {
        let engine = AVAudioEngine()
        let node = engine.inputNode
        let format = node.outputFormat(forBus:0)
        guard format.sampleRate > 0,format.channelCount > 0,
              let stereo = AVAudioFormat(commonFormat:.pcmFormatInt16,sampleRate:48000,channels:2,interleaved:true),
              let converter = AVAudioConverter(from:format,to:stereo) else { return false }
        let accumulator = NSMutableData()
        node.installTap(onBus:0,bufferSize:480,format:format) { [weak session] buffer,_ in
            guard let session, let out = AVAudioPCMBuffer(pcmFormat:stereo,frameCapacity:8192) else { return }
            var used = false
            let result = converter.convert(to:out,error:nil) { _,state in
                if used { state.pointee = .noDataNow; return nil }
                used = true
                state.pointee = .haveData
                return buffer
            }
            guard result != .error,let samples = out.int16ChannelData else { return }
            accumulator.append(samples[0],length:Int(out.frameLength)*4)
            while accumulator.length >= 1920 {
                session.samples(accumulator.subdata(with:NSRange(location:0,length:1920)))
                accumulator.replaceBytes(in:NSRange(location:0,length:1920),withBytes:nil,length:0)
            }
        }
        do { try engine.start(); self.engine = engine; return true }
        catch { node.removeTap(onBus:0); return false }
    }
    func stop() { engine?.inputNode.removeTap(onBus:0); engine?.stop(); engine = nil }
}
