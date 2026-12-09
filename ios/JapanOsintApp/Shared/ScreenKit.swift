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

/// Label, SF Symbol and colour for one entity type. The table is the iOS half
/// of `entityVisual()` in `client/src/utils/entityVisuals.js`: same keys, same
/// labels, same Tailwind-400 dot colours, and the SF Symbol the web file names
/// in its `symbol` field. Lookup is case-insensitive; an unknown type keeps its
/// raw name as the label and gets the neutral fallback glyph and colour.
struct EntityStyle: Equatable {
    let label: String
    let symbol: String
    let color: Color

    init(label: String, symbol: String, color: Color) {
        self.label = label
        self.symbol = symbol
        self.color = color
    }

    /// Style for a raw entity type string, e.g. `"email"`, `"IP"`.
    init(_ type: String) {
        let key = type.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        if let known = EntityStyle.table[key] {
            self = known
        } else {
            self = EntityStyle(label: type.isEmpty ? "Entity" : type,
                               symbol: EntityStyle.fallback.symbol,
                               color: EntityStyle.fallback.color)
        }
    }

    static let fallback = EntityStyle(label: "Entity",
                                      symbol: "circle.dashed",
                                      color: Color(hex: "9ca3af"))

    private static let table: [String: EntityStyle] = [
        "email":       EntityStyle(label: "Email",     symbol: "envelope",            color: Color(hex: "60a5fa")),
        "ip":          EntityStyle(label: "IP",        symbol: "server.rack",         color: Color(hex: "4ade80")),
        "domain":      EntityStyle(label: "Domain",    symbol: "globe",               color: Color(hex: "c084fc")),
        "url":         EntityStyle(label: "URL",       symbol: "link",                color: Color(hex: "c084fc")),
        "dns":         EntityStyle(label: "DNS",       symbol: "network",             color: Color(hex: "c084fc")),
        "phone":       EntityStyle(label: "Phone",     symbol: "phone",               color: Color(hex: "facc15")),
        "username":    EntityStyle(label: "Username",  symbol: "at",                  color: Color(hex: "f472b6")),
        "person":      EntityStyle(label: "Person",    symbol: "person",              color: Color(hex: "818cf8")),
        "company":     EntityStyle(label: "Company",   symbol: "building.2",          color: Color(hex: "fb923c")),
        "address":     EntityStyle(label: "Address",   symbol: "mappin.and.ellipse",  color: Color(hex: "fb7185")),
        "coordinates": EntityStyle(label: "Coords",    symbol: "scope",               color: Color(hex: "fb7185")),
        "vehicle":     EntityStyle(label: "Vehicle",   symbol: "car",                 color: Color(hex: "fbbf24")),
        "flight":      EntityStyle(label: "Flight",    symbol: "airplane",            color: Color(hex: "38bdf8")),
        "vessel":      EntityStyle(label: "Vessel",    symbol: "ferry",               color: Color(hex: "22d3ee")),
        "container":   EntityStyle(label: "Container", symbol: "shippingbox",         color: Color(hex: "22d3ee")),
        "crypto":      EntityStyle(label: "Crypto",    symbol: "bitcoinsign.circle",  color: Color(hex: "34d399")),
        "asn":         EntityStyle(label: "ASN",       symbol: "point.3.connected.trianglepath.dotted", color: Color(hex: "2dd4bf")),
        "hash":        EntityStyle(label: "Hash",      symbol: "number",              color: Color(hex: "94a3b8")),
        "cve":         EntityStyle(label: "CVE",       symbol: "exclamationmark.shield", color: Color(hex: "f87171")),
        "keyword":     EntityStyle(label: "Keyword",   symbol: "tag",                 color: Color(hex: "9ca3af")),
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
        .foregroundStyle(style.color)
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
