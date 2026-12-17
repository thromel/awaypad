// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#if AWAYPAD_STANDALONE
import SwiftUI

// Only use the public counters. Never pass session metadata to this view.
struct PlayReadout: Equatable {
    let rate: String
    let bitrate: String
    let gaps: Int
    let silence: String

    init(_ metrics: [String:Any]) {
        func value(_ key: String) -> Double? {
            guard let n = (metrics[key] as? NSNumber)?.doubleValue, n.isFinite, n >= 0 else { return nil }
            return n
        }
        let ready = metrics["rateReady"] as? Bool == true
        rate = ready ? value("fps").map { String(format:"%.0f", $0) } ?? "–" : "–"
        bitrate = ready ? value("mbps").map { String(format:"%.1f", $0) } ?? "–" : "–"
        gaps = max(0,(metrics["gaps"] as? NSNumber)?.intValue ?? 0)
        silence = value("unfilledMs").map { String(format:"%.0f", $0) } ?? "–"
    }
}

struct PlayOverlay: View, Equatable {
    let stats: PlayReadout?
    let layout: Int?

    var body: some View {
        VStack(alignment: .trailing, spacing: 6) {
            if let stats {
                HStack(spacing: 12) {
                    Text("\(stats.rate) fps").foregroundStyle(.mint)
                    Text("\(stats.bitrate) Mbps")
                    Rectangle().fill(.white.opacity(0.28)).frame(width: 1, height: 13)
                    Label("\(stats.gaps) gaps", systemImage: "film")
                        .accessibilityLabel("Video gaps over 50 milliseconds: \(stats.gaps)")
                    Label("\(stats.silence) ms", systemImage: "waveform")
                        .accessibilityLabel("Unfilled audio: \(stats.silence) milliseconds")
                }
                .labelStyle(.titleAndIcon)
                .monospacedDigit()
                .padding(.horizontal, 12).padding(.vertical, 8)
                .background(.black.opacity(0.78), in: Capsule())
            }
            if let layout {
                HStack(spacing: 9) {
                    Image(systemName: layout == 3 ? "car.fill" : "keyboard").foregroundStyle(.mint)
                    switch layout {
                    case 3: Text("Driving  ·  W accelerate  ·  S brake  ·  A/D steer")
                    case 2: Text("On foot  ·  WASD move  ·  Pointer aim")
                    case 1: Text("Keyboard  ·  WASD move  ·  IJKL aim")
                    default: Text("Original bindings")
                    }
                }
                .padding(.horizontal, 12).padding(.vertical, 8)
                .background(.black.opacity(0.78), in: Capsule())
            }
        }
        .font(.system(size: 12, weight: .semibold, design: .rounded))
        .foregroundStyle(.white).fixedSize()
        .allowsHitTesting(false)
    }
}

// A subview stays inside the video window during Spaces and full-screen
// transitions. It must never intercept a pointer drag or become first responder.
@MainActor final class PlayOverlayHost: NSHostingView<PlayOverlay> {
    override func hitTest(_ point: NSPoint) -> NSView? { nil }
    override var acceptsFirstResponder: Bool { false }
}
#endif
