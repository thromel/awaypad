// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

import SwiftUI

/// Original vector artwork. Keep the backdrop and controller static so an idle
/// dashboard never needs a display link.
struct ConsoleArt: View {
    var body: some View {
        GeometryReader { geometry in
            let width = geometry.size.width
            let height = geometry.size.height
            let span = min(width * 0.53, height * 1.38)
            ZStack {
                LinearGradient(colors: [Color(red: 0.039, green: 0.069, blue: 0.175),
                                        Color(red: 0.074, green: 0.16, blue: 0.34),
                                        Color(red: 0.07, green: 0.39, blue: 0.47)],
                               startPoint: .bottomLeading, endPoint: .topTrailing)
                RadialGradient(colors: [Color.mint.opacity(0.65), Color.cyan.opacity(0.22), .clear],
                               center: UnitPoint(x: 0.82, y: 0.38), startRadius: 1, endRadius: span * 0.76)
                Canvas { context, size in
                    context.translateBy(x: width * 0.77, y: height * 0.5)
                    context.rotate(by: .degrees(-31))
                    for i in 0..<12 {
                        let r = span * (0.34 + 0.044 * Double(i))
                        let bounds = CGRect(x: -r, y: -r * 0.72, width: r * 2, height: r * 1.44)
                        context.stroke(Path(ellipseIn: bounds),
                                       with: .color(Color.white.opacity(0.23 - 0.016 * Double(i))), lineWidth: 0.85)
                    }
                }
                GamepadArt()
                    .frame(width: span * 0.82, height: span * 0.54)
                    .rotationEffect(.degrees(-13))
                    .shadow(color: .black.opacity(0.36), radius: 14, x: -2, y: 19)
                    .position(x: width * 0.755, y: height * 0.52)
                LinearGradient(stops: [.init(color: Color(red: 0.04, green: 0.075, blue: 0.18), location: 0),
                                       .init(color: Color(red: 0.04, green: 0.075, blue: 0.18).opacity(0.58), location: 0.38),
                                       .init(color: .clear, location: 0.58)],
                               startPoint: .leading, endPoint: .trailing)
            }
        }.accessibilityHidden(true).allowsHitTesting(false)
    }
}

private struct GamepadArt: View {
    var body: some View {
        Canvas { context, size in
            context.scaleBy(x: size.width / 300, y: size.height / 198)
            func point(_ x: Double, _ y: Double) -> CGPoint { CGPoint(x: x, y: y) }
            func shade(_ a: Color, _ b: Color, _ start: CGPoint, _ end: CGPoint) -> GraphicsContext.Shading {
                .linearGradient(Gradient(colors: [a, b]), startPoint: start, endPoint: end)
            }
            let navy = Color(red: 0.04, green: 0.075, blue: 0.16)
            let blue = Color(red: 0.19, green: 0.28, blue: 0.45)
            let edge = Color(red: 0.44, green: 0.60, blue: 0.78)
            let ice = Color(red: 0.89, green: 0.96, blue: 1.0)
            let mint = Color(red: 0.38, green: 1, blue: 0.86)
            var body = Path()
            body.move(to: point(74, 22))
            body.addCurve(to: point(25, 65), control1: point(48, 22), control2: point(32, 37))
            body.addCurve(to: point(8, 163), control1: point(15, 103), control2: point(5, 132))
            body.addCurve(to: point(51, 177), control1: point(10, 185), control2: point(29, 198))
            body.addLine(to: point(88, 138))
            body.addQuadCurve(to: point(112, 132), control: point(97, 131))
            body.addLine(to: point(188, 132))
            body.addQuadCurve(to: point(212, 138), control: point(203, 131))
            body.addLine(to: point(249, 177))
            body.addCurve(to: point(292, 163), control1: point(271, 198), control2: point(290, 185))
            body.addCurve(to: point(275, 65), control1: point(295, 132), control2: point(285, 103))
            body.addCurve(to: point(226, 22), control1: point(268, 37), control2: point(252, 22))
            body.closeSubpath()
            for x in [45.0, 206.0] {
                let trigger = Path(roundedRect: CGRect(x: x, y: 13, width: 49, height: 24), cornerRadius: 10)
                context.fill(trigger, with: shade(blue, navy, point(x, 13), point(x, 23)))
            }
            context.fill(body.offsetBy(dx: 0, dy: 7), with: .color(navy))
            context.fill(body, with: shade(.white, edge, point(110, 26), point(147, 205)))
            context.stroke(body, with: .color(ice.opacity(0.9)), lineWidth: 1.5)
            var inset = Path()
            inset.move(to: point(87, 24))
            inset.addLine(to: point(213, 24))
            inset.addCurve(to: point(227, 127), control1: point(199, 72), control2: point(185, 74))
            inset.addLine(to: point(216, 142))
            inset.addQuadCurve(to: point(84, 142), control: point(150, 127))
            inset.addLine(to: point(73, 127))
            inset.addCurve(to: point(87, 24), control1: point(115, 74), control2: point(101, 72))
            context.fill(inset, with: shade(blue, navy, point(110, 28), point(140, 130)))
            let pad = CGRect(x: 104, y: 31, width: 92, height: 43)
            context.fill(Path(roundedRect: pad.offsetBy(dx: 0, dy: 3), cornerRadius: 12), with: .color(mint))
            context.fill(Path(roundedRect: pad, cornerRadius: 12), with: shade(edge, blue, point(120, 30), point(140, 66)))
            func dot(_ x: Double, _ y: Double, _ r: Double, _ top: Color, _ bottom: Color) {
                let circle = Path(ellipseIn: CGRect(x: x-r, y: y-r, width: r*2, height: r*2))
                context.fill(circle.offsetBy(dx: 0, dy: 2.5), with: .color(.black.opacity(0.45)))
                context.fill(circle, with: shade(top, bottom, point(x-r, y-r), point(x+r, y+r)))
            }
            dot(150, 104, 6, mint, .teal)
            for x in [101.0, 199.0] {
                dot(x, 111, 28, blue, navy)
                dot(x, 110, 23, .black, navy)
                dot(x, 107, 18, edge, navy)
                dot(x, 106, 14, blue, navy)
            }
            for (dx, dy) in [(0.0, -15.0), (15, 0), (0, 15), (-15, 0)] {
                dot(239+dx, 68+dy, 9.2, blue, navy)
                dot(239+dx, 67+dy, 3, ice, mint)
            }
            for rect in [CGRect(x: 40, y: 61, width: 42, height: 14), CGRect(x: 54, y: 47, width: 14, height: 42)] {
                let bar = Path(roundedRect: rect, cornerRadius: 3)
                context.fill(bar, with: .color(navy))
            }
        }
    }
}
