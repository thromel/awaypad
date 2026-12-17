// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import AppKit

// Shortcuts are temporary. Only an explicit Apply changes the saved profile.
struct PlaySession {
    private(set) var layout: Int?
    private(set) var stats: Bool?
    private var hintUntil = 0.0

    mutating func switchLayout(from current: Int, saved: Int, restore: Bool, now: Double) -> Int {
        let next = restore ? saved : (current == 3 ? 2 : 3)
        layout = next == saved ? nil : next
        hintUntil = now + 2
        return next
    }

    mutating func appliedLayout() {
        layout = nil
        hintUntil = 0
    }

    mutating func toggleStats(saved: Bool) {
        stats = !(stats ?? saved)
    }

    mutating func appliedStats() { stats = nil }

    func overlay(_ metrics: Row, savedStats: Bool, activeLayout: Int, now: Double) -> PlayOverlay? {
        let visible = stats ?? savedStats
        let hint = now < hintUntil
        guard visible || hint else { return nil }
        return PlayOverlay(stats: visible ? PlayReadout(metrics) : nil, layout: hint ? activeLayout : nil)
    }
}

extension VideoSurface {
    func showOverlay(_ content: PlayOverlay?) {
        guard let content else {
            overlay?.removeFromSuperview()
            overlay = nil
            return
        }
        if let overlay {
            if overlay.rootView != content { overlay.rootView = content }
            return
        }
        let host = PlayOverlayHost(rootView: content)
        host.translatesAutoresizingMaskIntoConstraints = false
        host.sizingOptions = [.intrinsicContentSize]
        addSubview(host, positioned: .above, relativeTo: nil)
        NSLayoutConstraint.activate([
            host.topAnchor.constraint(equalTo: safeAreaLayoutGuide.topAnchor, constant: 14),
            host.trailingAnchor.constraint(equalTo: safeAreaLayoutGuide.trailingAnchor, constant: -14)
        ])
        overlay = host
    }
}
