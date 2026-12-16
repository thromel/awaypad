// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import SwiftUI

private struct SidebarMaterial: NSViewRepresentable {
    func makeNSView(context: Context) -> NSVisualEffectView {
        let effect = NSVisualEffectView()
        effect.blendingMode = .behindWindow
        effect.material = .sidebar
        return effect
    }
    func updateNSView(_ view: NSVisualEffectView, context: Context) {}
}

struct Dashboard: View {
    @ObservedObject var model: DashboardModel
    @Environment(\.colorScheme) private var scheme

    var body: some View {
        GeometryReader { geo in
            let compact = geo.size.width < 745
            HStack(spacing: 0) {
                sidebar(compact: compact)
                    .frame(width: compact ? 66 : 200)
                    .background(SidebarMaterial())
                Divider()
                VStack(spacing: 0) {
                    topBar
                        .frame(maxWidth: 900)
                        .padding(.horizontal, geo.size.width < 900 ? 22 : 36)
                    ScrollView {
                        VStack(alignment: .leading, spacing: 20) {
                            if model.connecting {
                                ConnectionView(model: model)
                            } else {
                                switch model.selection {
                                case .consoles: ConsoleLibrary(model: model)
                                case .controls: ControlGuide(model: model)
                                case .performance: FrameReport(model: model)
                                }
                            }
                            if !model.notice.isEmpty {
                                HStack {
                                    Text(model.notice).font(.callout).foregroundStyle(.secondary)
                                    Spacer()
                                    Button("Dismiss", systemImage: "xmark") { model.notice = "" }
                                        .labelStyle(.iconOnly).buttonStyle(.borderless)
                                }
                            }
                        }
                        .frame(maxWidth: 900, alignment: .leading)
                        .padding(.horizontal, geo.size.width < 900 ? 22 : 36)
                        .padding(.bottom, 30)
                        .frame(maxWidth: .infinity)
                    }
                }
                // An opaque backing is necessary above Qt's Vulkan swapchain.
                .background(Color(nsColor: .windowBackgroundColor))
            }
        }
        .tint(scheme == .dark ? .mint : Color(red: 0, green: 0.45, blue: 0.40))
    }

    private var topBar: some View {
        HStack(spacing: 12) {
            Text(model.connecting ? "Remote Play" : model.selection.rawValue)
                .font(.system(size: 27, weight: .bold)).tracking(-0.65)
            Spacer()
            if model.selection == .consoles && !model.connecting {
                if model.busy {
                    ProgressView().controlSize(.small)
                } else if model.signedIn {
                    Button("Refresh PSN Hosts", systemImage: "arrow.clockwise") { model.refresh() }
                        .help("Refresh PSN Hosts (⌘R)").labelStyle(.iconOnly)
                }
                Menu {
                    Button("Pair console…") { model.send("pair") }
                    Button("Add console manually…") { model.send("manual") }
                    Button(model.discovery ? "Pause local discovery" : "Resume local discovery") {
                        model.send("discovery")
                    }
                    Divider()
                    Button(model.signedIn ? "Sign in again…" : "Sign in to PSN…") { model.send("signIn") }
                        .disabled(model.busy)
                    Button("Profiles…") { model.send("profiles") }
                    Button("Advanced settings…") { model.send("advanced") }
                } label: {
                    Image(systemName: "plus").frame(width: 14)
                }
                .fixedSize().accessibilityLabel("Add or manage consoles")
            }
        }
        .frame(height: 82)
    }

    private func sidebar(compact: Bool) -> some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 9) {
                Image(nsImage: NSApp.applicationIconImage)
                    .resizable().frame(width: 40, height: 40)
                if !compact {
                    Text("AwayPad").font(.system(size: 19, weight: .semibold)).tracking(-0.5)
                }
            }
            .padding(.leading, compact ? 13 : 16)
            .frame(height: 82)
            VStack(spacing: 3) {
                ForEach(Destination.allCases) { destination in
                    let selected = !model.connecting && model.selection == destination
                    Button {
                        model.selection = destination
                    } label: {
                        HStack(spacing: 9) {
                            Image(systemName: destination.symbol).frame(width: 20)
                            if !compact {
                                Text(destination.rawValue)
                                Spacer()
                            }
                        }
                        .font(.system(size: 14, weight: selected ? .semibold : .regular))
                        .frame(maxWidth: .infinity, minHeight: 36)
                        .padding(.horizontal, compact ? 0 : 11)
                        .foregroundStyle(selected ? (scheme == .dark ? Color.mint : Color(red: 0, green: 0.34, blue: 0.31)) : Color.primary)
                        .background(selected ? Color.teal.opacity(0.16) : .clear, in: RoundedRectangle(cornerRadius: 9))
                        .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel(destination.rawValue)
                    .accessibilityAddTraits(selected ? .isSelected : [])
                    .help(destination.rawValue)
                }
            }
            .padding(.horizontal, 10)
            .disabled(model.connecting)
            Spacer(minLength: 12)
            VStack(alignment: .leading, spacing: 14) {
                if model.preview {
                    Button { model.send("previewHUD") } label: {
                        Label("Preview controls", systemImage: "play.rectangle")
                    }.help("Show stream controls (⌘O)")
                }
                Button { model.send("settings") } label: {
                    Label("Settings", systemImage: "gearshape")
                }
                .disabled(model.connecting).help("Settings (⌘,)")
                Divider()
                HStack(spacing: 8) {
                    Circle().fill(model.preview ? Color.orange : model.signedIn ? Color.green : Color.secondary)
                        .frame(width: 8, height: 8)
                    if !compact {
                        Text(model.preview ? "Offline preview" : model.signedIn ? "PSN signed in" : "PSN signed out")
                            .font(.callout).foregroundStyle(.secondary)
                    }
                }
            }
            .labelStyle(SidebarLabels(compact: compact))
            .buttonStyle(.plain)
            .padding(.horizontal, compact ? 24 : 20).padding(.bottom, 23)
        }
    }
}

private struct SidebarLabels: LabelStyle {
    let compact: Bool
    func makeBody(configuration: Configuration) -> some View {
        HStack(spacing: 9) {
            configuration.icon.frame(width: 17)
            if !compact { configuration.title }
        }
    }
}

struct Surface<Content: View>: View {
    @ViewBuilder var content: () -> Content
    var body: some View {
        VStack(alignment: .leading, spacing: 15, content: content)
            .padding(18)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(.background, in: RoundedRectangle(cornerRadius: 15))
            .overlay(RoundedRectangle(cornerRadius: 15).strokeBorder(.quaternary))
    }
}

private struct ConsoleLibrary: View {
    @ObservedObject var model: DashboardModel

    var body: some View {
        if let console = model.selected {
            if model.consoles.count > 1 {
                Picker("Console", selection: $model.selectedID) {
                    ForEach(model.consoles) { item in
                        Text("\(item.name) • \(item.transport)").tag(Optional(item.id))
                    }
                }
            }
            ConsoleHero(model: model, console: console)
        } else {
            emptyLibrary
        }
        if !model.status.isEmpty || (!model.signedIn && !model.consoles.isEmpty) {
            Surface {
                HStack(spacing: 12) {
                    Image(systemName: model.busy ? "network" : "info.circle")
                        .font(.title3).foregroundStyle(.secondary)
                    Text(model.status.isEmpty ? "Sign in to play away from home." : model.status)
                        .fixedSize(horizontal: false, vertical: true)
                    Spacer()
                    if model.canCancel {
                        Button("Cancel") { model.send("cancel") }
                    } else if !model.busy {
                        Button(model.needsLogin || !model.signedIn ? "Sign in" : model.canReconnect ? "Reconnect" : "Retry") {
                            model.send(model.needsLogin || !model.signedIn ? "signIn" : "retry")
                        }
                    }
                }
            }
        }
        Surface {
            HStack {
                Text("Remote PS5 stream").font(.headline)
                Spacer()
                Button("Edit") { model.send("settings") }.buttonStyle(.link)
            }
            Divider()
            ViewThatFits(in: .horizontal) {
                HStack {
                    specs
                }.frame(minWidth: 452, maxWidth: .infinity)
                LazyVGrid(columns: [GridItem(.flexible()), GridItem(.flexible())], alignment: .leading, spacing: 16) {
                    specs
                }
            }
        }
        HStack {
            Label(model.controllers == 0 ? "No controller connected" :
                    model.controllers == 1 ? "1 controller connected" : "\(model.controllers) controllers connected",
                  systemImage: "gamecontroller")
                .foregroundStyle(.secondary)
            Spacer()
            Button("View controls") { model.selection = .controls }.buttonStyle(.link)
        }.padding(.horizontal, 4)
    }

    @ViewBuilder private var specs: some View {
        spec("Resolution", "\(model.preferences["resolution"] as? Int ?? 0)p", "display")
        spec("Frame rate", "\(model.preferences["fps"] as? Int ?? 0) fps", "film")
        spec("Codec", model.codec, "play.rectangle")
        spec("Bitrate", model.bitrate, "speedometer")
    }

    private func spec(_ title: String, _ value: String, _ symbol: String) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            Label(title, systemImage: symbol).font(.callout).foregroundStyle(.secondary)
            Text(value).font(.system(size: 16, weight: .semibold)).monospacedDigit()
        }
        .frame(minWidth: 105, maxWidth: .infinity, alignment: .leading)
        .accessibilityElement(children: .combine)
    }

    private var emptyLibrary: some View {
        VStack(alignment: .leading, spacing: 14) {
            Image(systemName: "gamecontroller").font(.system(size: 34))
            Text(model.busy ? "Finding consoles…" : model.registered > 0 ? "Your console isn’t listed" : "Add your console")
                .font(.title.bold())
            Text(model.registered > 0 ? "Your pairing is saved. Refresh PSN to look again." :
                    "Find a console on your network or sign in to PlayStation Network for remote play.")
                .foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            HStack {
                Button(model.signedIn ? "Refresh PSN Hosts" : "Sign in to PSN") { model.refresh() }
                    .buttonStyle(.borderedProminent).disabled(model.busy)
                Button("Add manually…") { model.send("manual") }
            }.controlSize(.large)
        }
        .frame(maxWidth: .infinity, minHeight: 206, alignment: .leading)
        .padding(24)
        .background(.background, in: RoundedRectangle(cornerRadius: 20))
    }
}

private struct ConsoleHero: View {
    @ObservedObject var model: DashboardModel
    let console: Console

    var body: some View {
        GeometryReader { geo in
            VStack(alignment: .leading, spacing: 0) {
                Label(console.transport, systemImage: console.transport == "PlayStation Network" ? "globe" : "network")
                    .font(.callout.weight(.medium)).foregroundStyle(Color.mint)
                Spacer(minLength: 14)
                Text(console.name)
                    .font(.system(size: min(36, geo.size.width / 18), weight: .bold))
                    .tracking(-0.85).lineLimit(2).minimumScaleFactor(0.65).help(console.name)
                Text(statusLabel).foregroundStyle(.white.opacity(0.72)).padding(.top, 5)
                Spacer(minLength: 20)
                HStack {
                    Button { model.perform("connect", on: console) } label: {
                        Label(console.action, systemImage: console.registered ? "play.fill" : "plus")
                            .font(.system(size: 14, weight: .semibold))
                            .foregroundStyle(Color(red: 0.03, green: 0.11, blue: 0.20))
                            .padding(.horizontal, 22).frame(height: 40)
                            .background(Color(red: 0.44, green: 0.98, blue: 0.84), in: Capsule())
                            .contentShape(Capsule())
                    }
                    .buttonStyle(.plain)
                    .disabled(model.busy || model.sessionActive)
                    .opacity(model.busy ? 0.55 : 1)
                    if console.canWake {
                        Button("Wake", systemImage: "power") { model.perform("wake", on: console) }
                            .labelStyle(.iconOnly).help("Wake console")
                    }
                }
            }
            .foregroundStyle(.white)
            .frame(width: geo.size.width * 0.46, alignment: .leading)
            .padding(geo.size.width < 530 ? 21 : 30)
        }
        .frame(height: 246)
        .background(ConsoleArt())
        .clipShape(RoundedRectangle(cornerRadius: 22, style: .continuous))
    }

    private var statusLabel: String {
        let kind = console.ps5 ? "PS5" : "PS4"
        return "\(kind)  ·  \(console.standby ? "Rest mode" : console.registered ? "Paired" : "Not paired")"
    }
}

private struct ConnectionView: View {
    @ObservedObject var model: DashboardModel
    var body: some View {
        VStack(spacing: 20) {
            if model.busy || model.status.isEmpty {
                ProgressView().controlSize(.large)
            } else {
                Image(systemName: "network.slash").font(.largeTitle).foregroundStyle(.secondary)
            }
            Text(model.status.isEmpty ? "Looking for your console…" : model.status)
                .font(.title2.weight(.semibold)).multilineTextAlignment(.center)
            HStack {
                if !model.busy && !model.status.isEmpty {
                    Button(model.needsLogin ? "Sign in" : model.canReconnect ? "Reconnect" : "Retry") {
                        model.send(model.needsLogin ? "signIn" : "retry")
                    }.buttonStyle(.borderedProminent)
                }
                Button(model.busy || model.status.isEmpty ? "Cancel" : "Show consoles") { model.send("cancel") }
            }.controlSize(.large)
        }
        .frame(maxWidth: .infinity, minHeight: 295)
        .padding(26)
        .background(.background, in: RoundedRectangle(cornerRadius: 20))
    }
}
