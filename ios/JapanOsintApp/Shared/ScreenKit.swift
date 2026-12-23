import SwiftUI

// Screen kit: the shared building blocks every tab, detail and sheet uses so
// screens read as one app — and as the same app as the website. Each piece
// mirrors a web counterpart:
//
//   EntityStyle / EntityTypeChip  ↔ client/src/utils/entityVisuals.js
//   StatusTone / StatusChip       ↔ the web status pill tones
//   ScreenHeader                  ↔ the web page header (title, subtitle in the
//                                   SAME colour as the title, muted mono meta)
//   SectionHeader                 ↔ the uppercase tracked section label
//   EmptyStateView / LoadingStateView / ErrorStateView ↔ the web empty/loading/
//                                   error blocks
//
// Change a mapping here and on the web together, never one alone.

// MARK: - Entity type style

/// Label, SF Symbol and colour for one entity type. Label and glyph come from
/// `Search/EntityTypeIcons.swift` (`entityTypeLabel`, `entityIcon(for:)`) —
/// the one iOS table, which a web test checks against
/// `client/src/utils/entityVisuals.js`. The colour is the web chip's exact
/// Tailwind-400 dot colour (palette `dot` in entityVisuals.js), so a type is
/// the same hue on both platforms; types without one use `entityTint(for:)`.
/// `textColor` is what a chip's glyph and label are drawn in: the 400 dot in
/// dark mode, the family's Tailwind-700 in light mode (web `light:text-*-700`),
/// because 400-weight text on a light surface is low contrast. Fills, strokes
/// and graph nodes keep `color`.
struct EntityStyle: Equatable {
    let label: String
    let symbol: String
    let color: Color
    let textColor: Color

    init(label: String, symbol: String, color: Color, textColor: Color? = nil) {
        self.label = label
        self.symbol = symbol
        self.color = color
        self.textColor = textColor ?? color
    }

    /// Style for a raw entity type string, e.g. `"email"`, `"IP"`, `"org"`.
    init(_ type: String) {
        let key = canonicalEntityType(type)
        let dotHex = EntityStyle.dot[key]
        let color = dotHex.map { Color(hex: $0) } ?? entityTint(for: type)
        let text = dotHex.flatMap { EntityStyle.lightText[$0] }
            .map { Color.compatDynamic(light: Color(hex: $0), dark: color) }
        self.init(label: entityTypeLabel(type),
                  symbol: entityIcon(for: type),
                  color: color,
                  textColor: text)
    }

    static let fallback = EntityStyle(label: "Entity", symbol: "tag", color: Color(hex: "9ca3af"),
                                      textColor: Color.compatDynamic(light: Color(hex: "374151"),
                                                                     dark: Color(hex: "9ca3af")))

    /// Light-mode chip text: each palette family's Tailwind-700, keyed by that
    /// family's 400 dot (entityVisuals.js `light:text-*-700`).
    private static let lightText: [String: String] = [
        "60a5fa": "1d4ed8",  // blue
        "4ade80": "15803d",  // green
        "c084fc": "7e22ce",  // purple
        "facc15": "a16207",  // yellow
        "f472b6": "be185d",  // pink
        "818cf8": "4338ca",  // indigo
        "fb923c": "c2410c",  // orange
        "fb7185": "be123c",  // rose
        "fbbf24": "b45309",  // amber
        "38bdf8": "0369a1",  // sky
        "22d3ee": "0e7490",  // cyan
        "34d399": "047857",  // emerald
        "2dd4bf": "0f766e",  // teal
        "94a3b8": "334155",  // slate
        "f87171": "b91c1c",  // red
        "a78bfa": "6d28d9",  // violet
        "9ca3af": "374151",  // gray
    ]

    /// Web palette `dot` colours (entityVisuals.js `C.*.dot`) per canonical type.
    private static let dot: [String: String] = [
        "email": "60a5fa",
        "ip": "4ade80", "security": "4ade80",
        "domain": "c084fc", "url": "c084fc", "dns": "c084fc",
        "phone": "facc15",
        "username": "f472b6", "image": "f472b6",
        "person": "818cf8",
        "company": "fb923c", "package": "fb923c", "cik": "fb923c",
        "address": "fb7185", "coordinates": "fb7185", "country": "fb7185",
        "vehicle": "fbbf24", "document": "fbbf24",
        "flight": "38bdf8", "imei": "38bdf8", "imsi": "38bdf8", "serial": "38bdf8", "barcode": "38bdf8", "qr": "38bdf8",
        "vessel": "22d3ee", "container": "22d3ee",
        "crypto": "34d399", "iban": "34d399", "swift": "34d399", "credit_card": "34d399", "bank_account": "34d399",
        "asn": "2dd4bf", "mac": "2dd4bf", "subnet": "2dd4bf", "port": "2dd4bf",
        "timezone": "94a3b8", "hash": "94a3b8", "uuid": "94a3b8", "file_path": "94a3b8", "registry": "94a3b8", "date": "94a3b8", "identifier": "94a3b8",
        "cve": "f87171", "api_key": "f87171", "jwt": "f87171",
        "ssn": "a78bfa", "passport": "a78bfa", "license": "a78bfa", "national_id": "a78bfa", "tax_id": "a78bfa",
        "keyword": "9ca3af", "unknown": "9ca3af",
    ]
}

/// Entity-type chip: glyph + label in the type's colour on a tinted capsule.
/// Same metrics as a small `Pill`, so it sits on the same baseline as status
/// pills in a row.
struct EntityTypeChip: View {
    let type: String
    /// Hide the label and show only the glyph (tight rows, graph legends).
    var iconOnly: Bool = false

    var body: some View {
        let style = EntityStyle(type)
        HStack(spacing: iconOnly ? 0 : 3) {
            Image(systemName: style.symbol)
                .font(.caption2)
                .accessibilityHidden(true)   // the label (or a11y label) says it
            if !iconOnly {
                Text(style.label)
                    .font(.caption2.bold())
                    .lineLimit(1)
            }
        }
        .padding(.horizontal, Space.sm - 2)
        .padding(.vertical, 2)
        .foregroundStyle(style.textColor)
        .background(style.color.opacity(0.15), in: Capsule())
        .overlay {
            Capsule().strokeBorder(style.color.opacity(0.3), lineWidth: Stroke.hairline)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(style.label)
    }
}

// MARK: - Status tone

/// The five states any source / collector / key / service can be in, and the
/// one colour each uses everywhere (web: online = mint, degraded = amber,
/// offline = danger, pending = muted, gated = muted with a dashed border).
enum StatusTone: String, CaseIterable {
    case online, degraded, offline, pending, gated

    /// Map a server status word onto a tone. Unknown words read as pending —
    /// "we don't know yet" — never as online.
    static func from(_ raw: String?) -> StatusTone {
        switch (raw ?? "").lowercased() {
        case "online", "ok", "up", "healthy":
            return .online
        case "degraded", "partial", "stale":
            return .degraded
        case "offline", "down", "failing", "failed", "error":
            return .offline
        case "gated", "needs_key", "missing_key":
            return .gated
        default:
            return .pending
        }
    }

    var label: String {
        switch self {
        case .online:   return "Online"
        case .degraded: return "Degraded"
        case .offline:  return "Offline"
        case .pending:  return "Pending"
        case .gated:    return "Gated"
        }
    }

    var symbol: String {
        switch self {
        case .online:   return "checkmark.circle.fill"
        case .degraded: return "exclamationmark.triangle.fill"
        case .offline:  return "xmark.octagon.fill"
        case .pending:  return "clock"
        case .gated:    return "lock"
        }
    }

    func color(_ theme: ThemePalette) -> Color {
        switch self {
        case .online:   return theme.success
        case .degraded: return theme.warning
        case .offline:  return theme.danger
        case .pending:  return theme.textMuted
        case .gated:    return theme.textMuted
        }
    }

    /// The `Pill` tone for call sites that already render a `Pill`.
    var pillTone: Pill.Tone {
        switch self {
        case .online:   return .success
        case .degraded: return .warning
        case .offline:  return .danger
        case .pending:  return .neutral
        case .gated:    return .neutral
        }
    }
}

/// Status pill. Same metrics as a small `Pill`; `gated` adds the dashed border
/// the web uses so "needs a key" never reads as "offline".
struct StatusChip: View {
    let tone: StatusTone
    /// Override the default label (e.g. "3 failing").
    var text: String? = nil
    var showsIcon: Bool = true

    @Environment(\.theme) private var theme

    var body: some View {
        let color = tone.color(theme)
        HStack(spacing: 3) {
            if showsIcon {
                Image(systemName: tone.symbol)
                    .font(.caption2)
                    .accessibilityHidden(true)
            }
            Text(text ?? tone.label)
                .font(.caption2.bold())
                .lineLimit(1)
        }
        .padding(.horizontal, Space.sm - 2)
        .padding(.vertical, 2)
        .foregroundStyle(color)
        .background(color.opacity(tone == .gated ? 0.08 : 0.18), in: Capsule())
        .overlay {
            if tone == .gated {
                Capsule().strokeBorder(color.opacity(0.6),
                                       style: StrokeStyle(lineWidth: Stroke.regular, dash: [3, 2]))
            }
        }
    }
}

// MARK: - Headers

/// In-body page header for screens that show more than a navigation title can
/// carry. Title, then the subtitle in the SAME colour as the title (owner's
/// rule — the subtitle is not muted), then an optional muted monospaced meta
/// line (counts, last refresh). Tabs/segments go directly underneath.
struct ScreenHeader: View {
    let title: String
    var subtitle: String? = nil
    var meta: String? = nil

    @Environment(\.theme) private var theme

    var body: some View {
        VStack(alignment: .leading, spacing: Space.xs) {
            Text(title)
                .font(Typography.h2)
                .foregroundStyle(theme.text)
                .accessibilityAddTraits(.isHeader)
            if let subtitle, !subtitle.isEmpty {
                Text(subtitle)
                    .font(.subheadline)
                    .foregroundStyle(theme.text)
            }
            if let meta, !meta.isEmpty {
                Text(meta)
                    .font(Typography.monoSmall)
                    .foregroundStyle(theme.textMuted)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }
}

/// Section label: uppercase, tracked, small monospaced, muted. This is the idiom
/// the app already hand-rolled in a dozen places (`sectionLabel`, `header`,
/// `sectionHeader`); use this instead. Optional trailing count.
struct SectionHeader: View {
    let title: String
    var count: Int? = nil

    @Environment(\.theme) private var theme

    init(_ title: String, count: Int? = nil) {
        self.title = title
        self.count = count
    }

    var body: some View {
        HStack(spacing: Space.sm) {
            Text(title.uppercased())
                .font(Typography.display(10, weight: .semibold))
                .tracking(1.2)
                .foregroundStyle(theme.textMuted)
                .accessibilityAddTraits(.isHeader)
            if let count {
                Text("\(count)")
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(theme.textMuted)
            }
        }
    }
}

// MARK: - Empty / loading / error states

/// Full-area empty state with an optional primary action. Same
/// `ContentUnavailableView` structure and theme colours as `OfflineStateView`,
/// for the "nothing here yet — here's how to add one" case.
struct EmptyStateView: View {
    let title: String
    var message: String? = nil
    var systemImage: String = "tray"
    var actionTitle: String? = nil
    var actionSystemImage: String = "plus"
    var action: (() -> Void)? = nil

    @Environment(\.theme) private var theme

    var body: some View {
        ContentUnavailableView {
            Label {
                Text(title)
                    .foregroundStyle(theme.text)
            } icon: {
                Image(systemName: systemImage)
                    .foregroundStyle(theme.textMuted)
                    .accessibilityHidden(true)   // the title beside it says it
            }
        } description: {
            if let message {
                Text(message)
                    .foregroundStyle(theme.textMuted)
            }
        } actions: {
            if let action, let actionTitle {
                Button {
                    action()
                } label: {
                    Label(actionTitle, systemImage: actionSystemImage)
                }
                .buttonStyle(.borderedProminent)
                .controlSize(.regular)
                .tint(theme.accent)
            }
        }
    }
}

/// Full-area loading state: a centred spinner in the accent, with an optional
/// muted caption.
struct LoadingStateView: View {
    var label: String? = nil

    @Environment(\.theme) private var theme

    var body: some View {
        VStack(spacing: Space.sm) {
            ProgressView()
                .tint(theme.accent)
            if let label {
                Text(label)
                    .font(.caption)
                    .foregroundStyle(theme.textMuted)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

/// Full-area error state. A thin name over `OfflineStateView(kind: .error)` so
/// call sites read as what they mean.
struct ErrorStateView: View {
    var title: String? = nil
    var message: String? = nil
    var retry: (() -> Void)? = nil

    var body: some View {
        OfflineStateView(kind: .error, title: title, message: message, retry: retry)
    }
}

/// Inline (in-list) error/warning banner row — replaces hand-tinted
/// `.orange` labels so every inline failure uses the palette's warning tone.
struct InlineNoticeRow: View {
    let text: String
    var tone: StatusTone = .degraded

    @Environment(\.theme) private var theme

    var body: some View {
        Label(text, systemImage: tone.symbol)
            .font(.caption)
            .foregroundStyle(tone.color(theme))
    }
}

// MARK: - Motion kit (OSINTsaas search essence)

/// Tinted square holding one glyph — the OSINTsaas empty-state tile (56 pt,
/// accent at 10 %). Web: SearchPage.jsx empty state.
struct IconTile: View {
    let systemImage: String
    var size: CGFloat = 56

    @Environment(\.theme) private var theme

    var body: some View {
        RoundedRectangle(cornerRadius: Radius.md)
            .fill(theme.accent.opacity(0.1))
            .frame(width: size, height: size)
            .overlay(
                Image(systemName: systemImage)
                    .font(.system(size: size * 0.45, weight: .regular))
                    .foregroundStyle(theme.accent)
            )
            .accessibilityHidden(true)
    }
}

/// Skeleton bar: a shape-only placeholder that pulses (OSINTsaas
/// SkeletonLoader: `animate-pulse`, bar `i` fading in after i × 0.1 s).
/// Shows no text and no number — only that something is on its way.
struct SkeletonBar: View {
    var widthFraction: CGFloat = 1
    var height: CGFloat = 8
    var index: Int = 0

    @Environment(\.theme) private var theme
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var shown = false
    @State private var dim = false

    var body: some View {
        GeometryReader { geo in
            Capsule()
                .fill(theme.accent.opacity(0.18))
                .frame(width: geo.size.width * widthFraction, height: height)
                .opacity(shown ? (dim ? 0.45 : 1) : 0)
        }
        .frame(height: height)
        .accessibilityHidden(true)
        .onAppear {
            withAnimation(.easeOut(duration: 0.25).delay(Double(index) * 0.1)) { shown = true }
            guard !reduceMotion else { return }
            withAnimation(.easeInOut(duration: 1).repeatForever(autoreverses: true).delay(Double(index) * 0.1)) { dim = true }
        }
    }
}

extension AnyTransition {
    /// OSINTsaas EntityReviewPanel chip: scale 0.9 + fade, in and out.
    static var chipPop: AnyTransition { .scale(scale: 0.9).combined(with: .opacity) }
    /// A card arriving in a list (y 10, fade) and leaving by fading.
    static var cardIn: AnyTransition {
        .asymmetric(insertion: .opacity.combined(with: .offset(y: 10)), removal: .opacity)
    }
    /// SearchAutocomplete rows: slide from the leading edge with a fade.
    static var rowIn: AnyTransition {
        .asymmetric(insertion: .opacity.combined(with: .offset(x: -20)), removal: .opacity)
    }
    /// SearchAutocomplete card: drops 10 pt with a fade, and leaves the same
    /// way (animate it with `SearchMotion.drop`).
    static var dropdown: AnyTransition { .opacity.combined(with: .offset(y: -10)) }
}
