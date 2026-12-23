import SwiftUI

// The Search screens' warm skin (docs/search-ui-osintsaas-spec.md §5.1): a
// paper/umber palette with one terra-cotta accent, scoped to the Search tab
// and the screens it pushes. Meaning colours (success / warning / danger, the
// outcome and provenance tones, entity-type hues) are NOT part of the skin:
// they carry the data / empty / not-obtained distinctions and keep the app's
// values.

struct SearchSkin: Equatable {
    /// The app's one orange, the same as the web client's --accent: amber
    /// #FFB347 on dark, #C47000 on light. Search defines no orange of its own.
    var fill: Color { isDark ? Color(hex: "FFB347") : Color(hex: "C47000") }
    /// A filled control (Investigate, a switched-on square) is the accent
    /// with a DARK label: white on amber is under 2:1, #1A1207 is 6:1+.
    var fillStrong: Color { fill }
    var fillStrongPressed: Color { fill.opacity(0.85) }
    let onFill = Color(hex: "1A1207")
    var deep: Color { fill }
    /// Focus ring: the accent at 20 %, drawn 4 pt outside the bar.
    var ring: Color { fill.opacity(0.20) }

    let bg: Color
    let card: Color
    let strip: Color
    let elevated: Color
    let panel: Color
    let border: Color
    let text: Color
    let textMuted: Color
    let codeBg: Color
    let codeFg: Color
    let ringBorder: Color
    /// Result block behind each payload (white / #1a1a1a).
    let resultBg: Color
    /// Suggestion row picked by the keyboard or the pointer.
    let selectedRow: Color
    /// The 2 pt frame while the model is being asked.
    let thinkingFrame: [Color]
    /// The "Asking the model" banner.
    let thinkingBanner: [Color]
    let thinkingText: Color
    let thinkingTextSoft: Color
    /// Disabled primary button.
    let disabledFill: Color
    let disabledText: Color
    let isDark: Bool

    static func resolve(_ s: ColorScheme) -> SearchSkin { s == .dark ? .dark : .light }

    /// Accent used AS TEXT: the accent itself (#C47000 is 4.5:1+ on white).
    var textAccent: Color { fill }

    static let dark = SearchSkin(
        bg: Color(hex: "151210"), card: Color(hex: "151210"), strip: Color(hex: "171310"),
        elevated: Color(hex: "1F1B18"), panel: Color(hex: "2A231E"), border: Color(hex: "3D332A"),
        text: Color(hex: "F4F2F1"), textMuted: Color(hex: "B9B3AC"),
        codeBg: Color(hex: "1F1F1F"), codeFg: Color(hex: "FFB347"), ringBorder: Color(hex: "FFB347"),
        resultBg: Color(hex: "1A1A1A"),
        selectedRow: Color(hex: "FFB347").opacity(0.16),
        thinkingFrame: [Color(hex: "5D5048"), Color(hex: "7A6858")],
        thinkingBanner: [Color(hex: "FFB347").opacity(0.14), Color(hex: "FFB347").opacity(0.08)],
        thinkingText: Color(hex: "FFB347"), thinkingTextSoft: Color(hex: "FFB347").opacity(0.8),
        disabledFill: Color(hex: "2A231E"), disabledText: Color(hex: "6B5D52"),
        isDark: true)

    static let light = SearchSkin(
        bg: Color(hex: "FDFDFB"), card: .white, strip: Color(hex: "F9FAFB"),
        elevated: .white, panel: Color(hex: "F9FAFB"), border: Color(hex: "E5E7EB"),
        text: Color(hex: "3D3929"), textMuted: Color(hex: "847A62"),
        codeBg: Color(hex: "F8F3EF"), codeFg: Color(hex: "C47000"), ringBorder: Color(hex: "C47000"),
        resultBg: .white,
        selectedRow: Color(hex: "C47000").opacity(0.10),
        thinkingFrame: [Color(hex: "F0EBE8"), Color(hex: "F5F0ED")],
        thinkingBanner: [Color(hex: "C47000").opacity(0.10), Color(hex: "C47000").opacity(0.05)],
        thinkingText: Color(hex: "C47000"), thinkingTextSoft: Color(hex: "C47000").opacity(0.8),
        disabledFill: Color(hex: "E5E7EB"), disabledText: Color(hex: "9CA3AF"),
        isDark: false)

    /// The app theme with the skin's accent and surfaces, for everything on
    /// the Search screens that reads `theme` (loaders, skeletons, tiles).
    /// Meaning colours and the font design come from `base` unchanged.
    func themed(_ base: ThemePalette) -> ThemePalette {
        ThemePalette(
            accent: fill,
            accentAlt: base.accentAlt,
            surface: bg,
            surfaceElevated: card,
            text: text,
            textMuted: textMuted,
            success: base.success,
            warning: base.warning,
            danger: base.danger,
            monospaceAll: base.monospaceAll
        )
    }

    // MARK: Type

    /// Serif headings: New York, falling back to Hiragino Mincho for Japanese.
    static let sectionTitle = Font.system(.title3, design: .serif).weight(.semibold)
    static let queryTitle = Font.system(.title3, design: .serif).weight(.bold)
    static let blockTitle = Font.system(.subheadline, design: .serif).weight(.medium)
    static let emptyTitle = Font.system(.headline, design: .serif).weight(.semibold)
}

private struct SearchSkinKey: EnvironmentKey {
    /// nil outside the Search screens, so shared views (the code block) keep
    /// their app look everywhere else.
    static let defaultValue: SearchSkin? = nil
}

extension EnvironmentValues {
    var searchSkin: SearchSkin? {
        get { self[SearchSkinKey.self] }
        set { self[SearchSkinKey.self] = newValue }
    }
}

// MARK: - Motion

/// The spec's §5.2 curves. Every one degrades to a short opacity ease under
/// Reduce Motion.
enum SearchMotion {
    /// framer's default spring for x / y (stiffness 500, damping 25): one
    /// small overshoot.
    static func drop(_ reduce: Bool) -> Animation {
        reduce ? .easeOut(duration: 0.15) : .interpolatingSpring(mass: 1, stiffness: 500, damping: 25)
    }
    /// framer's default opacity ease.
    static func fade(_ reduce: Bool) -> Animation {
        reduce ? .easeOut(duration: 0.15) : .timingCurve(0.25, 0.1, 0.35, 1, duration: 0.3)
    }
    /// Suggestion rows: the drop spring, 50 ms apart (capped at ten rows).
    static func row(_ i: Int, reduce: Bool) -> Animation {
        reduce ? .easeOut(duration: 0.15)
               : .interpolatingSpring(mass: 1, stiffness: 500, damping: 25).delay(Double(min(i, 10)) * 0.05)
    }
    /// Tailwind `transition-*`: 150 ms.
    static let quick = Animation.easeOut(duration: 0.15)
}

/// `animate-pulse`: opacity 1 ↔ 0.5 on a 2 s period while `active`. Off under
/// Reduce Motion, and settles back to full opacity when the work ends.
struct SearchPulse: ViewModifier {
    var active: Bool
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var dim = false

    func body(content: Content) -> some View {
        content
            .opacity(active && dim && !reduceMotion ? 0.5 : 1)
            .onAppear { restart() }
            .onChange(of: active) { _, _ in restart() }
    }

    private func restart() {
        guard active, !reduceMotion else {
            withAnimation(.easeOut(duration: 0.2)) { dim = false }
            return
        }
        dim = false
        withAnimation(.easeInOut(duration: 1).repeatForever(autoreverses: true)) { dim = true }
    }
}

extension View {
    func searchPulse(_ active: Bool) -> some View { modifier(SearchPulse(active: active)) }
}

// MARK: - Centred flow

/// Wrapping layout whose lines are centred (the example badges under the bar).
struct CenteredFlowLayout: Layout {
    var spacing: CGFloat = 6

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let maxW = proposal.width ?? .infinity
        let lines = Self.lines(subviews, maxWidth: maxW, spacing: spacing)
        let h = lines.reduce(CGFloat(0)) { $0 + $1.height } + spacing * CGFloat(max(0, lines.count - 1))
        let w = lines.map(\.width).max() ?? 0
        return CGSize(width: maxW == .infinity ? w : maxW, height: h)
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        var y = bounds.minY
        for line in Self.lines(subviews, maxWidth: bounds.width, spacing: spacing) {
            var x = bounds.minX + max(0, (bounds.width - line.width) / 2)
            for i in line.indices {
                let s = subviews[i].sizeThatFits(.unspecified)
                subviews[i].place(at: CGPoint(x: x, y: y), proposal: ProposedViewSize(s))
                x += s.width + spacing
            }
            y += line.height + spacing
        }
    }

    private struct Line {
        var indices: [Int] = []
        var width: CGFloat = 0
        var height: CGFloat = 0
    }

    private static func lines(_ subviews: Subviews, maxWidth: CGFloat, spacing: CGFloat) -> [Line] {
        var out: [Line] = []
        var cur = Line()
        for i in subviews.indices {
            let s = subviews[i].sizeThatFits(.unspecified)
            let add = cur.indices.isEmpty ? s.width : cur.width + spacing + s.width
            if !cur.indices.isEmpty && add > maxWidth {
                out.append(cur)
                cur = Line()
                cur.indices = [i]; cur.width = s.width; cur.height = s.height
            } else {
                cur.indices.append(i); cur.width = add; cur.height = max(cur.height, s.height)
            }
        }
        if !cur.indices.isEmpty { out.append(cur) }
        return out
    }
}
