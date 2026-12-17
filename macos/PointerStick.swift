// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import Foundation

// Estimate right-stick motion over one controller update. A high-rate
// trackpad may emit many fractional deltas before the next 8 ms packet.
struct PointerStick {
    private var vector = CGPoint.zero
    private var first = -Double.infinity
    private var last = -Double.infinity

    mutating func move(x: Double, y: Double, at time: Double) {
        guard x.isFinite, y.isFinite, x != 0 || y != 0 else { return }
        if time < last || time - first >= 1.0/120 ||
            vector.x*x + vector.y*y < 0 {
            vector = .zero
            first = time
        }
        vector.x += x
        vector.y += y
        last = time
    }

    func axes(at time: Double, gain: Int) -> CGPoint {
        let age = time-last
        let distance = hypot(vector.x,vector.y)
        guard age >= 0, age < 0.045, distance.isFinite, distance > 0 else { return .zero }
        // A small deliberate motion should clear the usual analog dead zone.
        // Preserve direction and normalize diagonals. Settle after the last
        // input instead of latching a full-strength turn for 65 ms.
        let strength = min(1,0.24 + distance*Double(gain)/1100)
        let fade = min(1,(0.045-age)/0.021)
        return CGPoint(x:vector.x/distance*strength*fade, y:vector.y/distance*strength*fade)
    }
}
