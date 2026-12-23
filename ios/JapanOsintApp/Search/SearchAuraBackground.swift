import SwiftUI

/// The Search screens' background: a warm top-lit fade that runs edge to edge,
/// under the status bar and the (transparent) navigation bar, and dissolves
/// into the surface about two thirds of the way down. Always on.
///
/// Two layers (spec §2.8):
///   - a warm band: peach → apricot → clear in light mode, umber → brown-black
///     → clear in dark mode;
///   - over it, a terra-cotta glow (#da7756) whose strength G is low at idle
///     and rises while a run is in flight (light 0.06 → 0.20, dark 0.14 →
///     0.40).
/// The idle and running glows are two stacked layers whose OPACITY cross-fades
/// over 1.4 s, because a gradient stop's colour is not animatable.
///
/// MOVEMENT: a slow 48 s breath (the glow stretches 6 % downward and back).
/// Reduce Motion freezes the breath; the idle ↔ running fade still happens.
struct SearchAuraBackground: View {
    /// 0 = idle, 1 = a run is in flight.
    var intensity: Double

    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.colorScheme) private var colorScheme

    /// Clock origin, measured from first appearance so the `sin` argument stays
    /// small. `@State` so a parent rebuild doesn't reset the phase.
    @State private var epoch = Date()

    private static let glowColor = Color(red: 218 / 255, green: 119 / 255, blue: 86 / 255)

    var body: some View {
        let dark = colorScheme == .dark
        let idleG = dark ? 0.14 : 0.06
        let runG = dark ? 0.40 : 0.20
        TimelineView(.animation(minimumInterval: 1.0 / 30.0, paused: reduceMotion)) { ctx in
            let t: TimeInterval = reduceMotion ? 0 : ctx.date.timeIntervalSince(epoch)
            // 0…1 over a ~48 s period.
            let breath = reduceMotion ? 0 : 0.5 - 0.5 * cos(t * 2 * .pi / 48)
            ZStack {
                band(dark: dark)
                glow(idleG)
                glow(runG)
                    .opacity(intensity)
            }
            .scaleEffect(x: 1, y: 1 + 0.06 * breath, anchor: .top)
        }
        .animation(.easeInOut(duration: 1.4), value: intensity)
        .ignoresSafeArea()
        .allowsHitTesting(false)
        .accessibilityHidden(true)
    }

    private static let darkBand: [Gradient.Stop] = [
        Gradient.Stop(color: Color(hex: "2D1F16"), location: 0.00),
        Gradient.Stop(color: Color(hex: "251A14"), location: 0.24),
        Gradient.Stop(color: Color(hex: "1C1410"), location: 0.44),
        Gradient.Stop(color: Color(hex: "1C1410").opacity(0), location: 0.64),
    ]

    private static let lightBand: [Gradient.Stop] = [
        Gradient.Stop(color: Color(hex: "FED7AA"), location: 0.00),
        Gradient.Stop(color: Color(hex: "FFEDD5"), location: 0.24),
        Gradient.Stop(color: Color(hex: "FFF7ED"), location: 0.44),
        Gradient.Stop(color: Color(hex: "FFF7ED").opacity(0), location: 0.64),
    ]

    private func band(dark: Bool) -> some View {
        LinearGradient(stops: dark ? Self.darkBand : Self.lightBand,
                       startPoint: .top, endPoint: .bottom)
    }

    private func glow(_ g: Double) -> some View {
        LinearGradient(
            stops: [
                .init(color: Self.glowColor.opacity(g), location: 0.00),
                .init(color: Self.glowColor.opacity(g * 0.35), location: 0.30),
                .init(color: Self.glowColor.opacity(0), location: 0.62),
            ],
            startPoint: .top,
            endPoint: .bottom
        )
    }
}
