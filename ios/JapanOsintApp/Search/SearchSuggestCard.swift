import SwiftUI

/// One suggestion row: its text and where the server says it came from
/// (core/suggest.h: "history" | "saved" | "service" | "llm"; nil when the
/// answer named no source).
struct SuggestRow: Identifiable, Equatable {
    let text: String
    let source: String?
    var id: String { "\(source ?? "")|\(text)" }
}

/// The floating suggestion card that drops under the query bar (spec §2.3 /
/// §5.3). Placed by the caller as an overlay under the bar. Every piece of
/// information the old chip row carried stays: the AI marking (now the row's
/// source), "More ideas", the in-band notes (a cut list, a failed request, an
/// expand that added nothing) and the expand-in-flight state.
///
/// A tap RUNS the suggestion, as the chips did (the reference fills the field
/// instead; this app's established behaviour runs it).
struct SearchSuggestCard: View {
    let rows: [SuggestRow]
    /// Row picked by the hardware keyboard or the pointer; nil = none.
    let selected: Int?
    let canExpand: Bool
    /// True only while the expand=1 request is actually in flight (rule 1:
    /// the thinking frame never stands in for progress).
    let expanding: Bool
    let note: String?
    let onRun: (String) -> Void
    let onExpand: () -> Void
    var onHover: (Int?) -> Void = { _ in }

    @Environment(\.searchSkin) private var skinOpt
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    private var skin: SearchSkin { skinOpt ?? .dark }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            if expanding {
                thinkingBanner
                    .transition(.opacity)
            }
            VStack(spacing: 0) {
                ForEach(Array(rows.enumerated()), id: \.element.id) { i, row in
                    suggestionRow(row, index: i)
                        .transition(reduceMotion ? AnyTransition.opacity : AnyTransition.rowIn)
                        .animation(SearchMotion.row(i, reduce: reduceMotion), value: rows.map(\.id))
                }
                if canExpand && !expanding {
                    moreIdeasRow
                        .transition(reduceMotion ? AnyTransition.opacity : AnyTransition.rowIn)
                        .animation(SearchMotion.row(rows.count, reduce: reduceMotion), value: canExpand)
                }
            }
            .accessibilityElement(children: .contain)
            .accessibilityLabel("Suggestions")
            if let note {
                Text(note)
                    .font(.caption)
                    .foregroundStyle(skin.textMuted)
                    .fixedSize(horizontal: false, vertical: true)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(.horizontal, Space.lg).padding(.vertical, Space.sm)
            }
            if showsFooter {
                footer
            }
        }
        .background(skin.elevated)
        .clipShape(RoundedRectangle(cornerRadius: expanding ? 12 : 14, style: .continuous))
        // Normal: 1 pt border. Model thinking: a 2 pt warm gradient frame.
        .padding(expanding ? 2 : 0)
        .background(
            RoundedRectangle(cornerRadius: 14, style: .continuous)
                .fill(LinearGradient(colors: skin.thinkingFrame, startPoint: .leading, endPoint: .trailing))
                .opacity(expanding ? 1 : 0)
        )
        .overlay(
            RoundedRectangle(cornerRadius: 14, style: .continuous)
                .strokeBorder(skin.border, lineWidth: 1)
                .opacity(expanding ? 0 : 1)
                .allowsHitTesting(false)
        )
        .shadow(color: .black.opacity(0.25), radius: 25, y: 20)
        .animation(SearchMotion.quick, value: expanding)
        .animation(SearchMotion.fade(reduceMotion), value: note)
    }

    // MARK: Rows

    private func suggestionRow(_ row: SuggestRow, index i: Int) -> some View {
        let isSelected = selected == i
        return Button { onRun(row.text) } label: {
            HStack(spacing: 12) {
                Image(systemName: icon(row.source))
                    .font(.system(size: 15, weight: .regular))
                    .foregroundStyle(iconColor(row.source))
                    .frame(width: 18)
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 2) {
                    Text(row.text)
                        .font(.subheadline.weight(.medium))
                        .foregroundStyle(skin.text)
                        .lineLimit(2)
                        .multilineTextAlignment(.leading)
                    if let sub = subLabel(row.source) {
                        sub
                            .font(.caption)
                            .foregroundStyle(skin.textMuted)
                            .lineLimit(2)
                            .multilineTextAlignment(.leading)
                    }
                }
                Spacer(minLength: Space.sm)
                if isSelected {
                    Text("Press Enter")
                        .font(.caption)
                        .foregroundStyle(skin.textMuted)
                        .transition(.opacity)
                }
            }
            .padding(.horizontal, Space.lg).padding(.vertical, Space.md)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(isSelected ? skin.selectedRow : Color.clear)
            .contentShape(Rectangle())
        }
        .buttonStyle(SuggestRowButtonStyle(hover: skin.panel))
        .onHover { inside in onHover(inside ? i : nil) }
        .animation(SearchMotion.quick, value: isSelected)
        .accessibilityLabel(row.source == "llm" ? Text("AI suggestion: \(row.text)") : Text(row.text))
        .accessibilityAddTraits(isSelected ? .isSelected : [])
    }

    private var moreIdeasRow: some View {
        Button(action: onExpand) {
            HStack(spacing: 12) {
                Image(systemName: "sparkles")
                    .font(.system(size: 15, weight: .regular))
                    .foregroundStyle(skin.fill)
                    .frame(width: 18)
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 2) {
                    Text("More ideas")
                        .font(.subheadline.weight(.medium))
                        .foregroundStyle(skin.text)
                    Text(Self.moreIdeasSub)
                        .font(.caption)
                        .foregroundStyle(skin.textMuted)
                }
                Spacer(minLength: 0)
            }
            .padding(.horizontal, Space.lg).padding(.vertical, Space.md)
            .frame(maxWidth: .infinity, alignment: .leading)
            .contentShape(Rectangle())
        }
        .buttonStyle(SuggestRowButtonStyle(hover: skin.panel))
        .accessibilityLabel("More ideas")
        .accessibilityHint("Asks the model for more search ideas")
    }

    private static var moreIdeasSub: LocalizedStringKey {
        #if os(macOS)
        return "Ask the model (Tab)"
        #else
        return "Ask the model"
        #endif
    }

    /// Shown only while the expand request is in flight.
    private var thinkingBanner: some View {
        HStack(spacing: 12) {
            RunLoader(font: .system(.title3, design: .monospaced).bold())
            VStack(alignment: .leading, spacing: 2) {
                Text("Asking the model…")
                    .font(.subheadline.weight(.medium))
                    .foregroundStyle(skin.thinkingText)
                Text("for more ideas about this query…")
                    .font(.caption)
                    .foregroundStyle(skin.thinkingTextSoft)
            }
            Image(systemName: "cpu")
                .font(.system(size: 22, weight: .regular))
                .foregroundStyle(skin.thinkingText)
                .accessibilityHidden(true)
        }
        .frame(maxWidth: .infinity)
        .padding(.horizontal, Space.lg).padding(.vertical, Space.xl)
        .background(LinearGradient(colors: skin.thinkingBanner, startPoint: .leading, endPoint: .trailing))
        .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Asking the model…")
        .accessibilityAddTraits(.updatesFrequently)
    }

    // MARK: Footer

    /// The keyboard hint belongs to a hardware keyboard: always on macOS; on
    /// iOS the footer appears only to carry the "local model" loader.
    private var showsFooter: Bool {
        #if os(macOS)
        return true
        #else
        return expanding
        #endif
    }

    private var footer: some View {
        HStack(spacing: Space.sm) {
            #if os(macOS)
            HStack(spacing: 4) {
                Text("Use")
                kbd("↑↓")
                Text("to navigate,")
                kbd("Enter")
                Text(canExpand ? "to run it, Tab for more ideas" : "to run it")
            }
            .font(.caption)
            .foregroundStyle(skin.textMuted)
            .lineLimit(1)
            #endif
            Spacer(minLength: 0)
            if expanding {
                HStack(spacing: 4) {
                    RunLoader(font: .system(.caption, design: .monospaced).bold())
                    Text("local model")
                        .font(.caption)
                        .foregroundStyle(skin.thinkingText)
                }
                .transition(.opacity)
            }
        }
        .padding(.horizontal, Space.lg).padding(.vertical, Space.sm)
        .background(skin.panel)
    }

    private func kbd(_ s: String) -> some View {
        Text(verbatim: s)
            .font(.caption2.monospaced())
            .padding(.horizontal, 6).padding(.vertical, 2)
            .background(skin.elevated, in: RoundedRectangle(cornerRadius: 4))
            .overlay(RoundedRectangle(cornerRadius: 4).strokeBorder(skin.border, lineWidth: 1))
    }

    // MARK: Source vocabulary

    private func icon(_ source: String?) -> String {
        switch source ?? "" {
        case "history": return "clock.arrow.circlepath"
        case "saved":   return "bookmark"
        case "service": return "server.rack"
        case "llm":     return "sparkles"
        default:        return "magnifyingglass"
        }
    }

    private func iconColor(_ source: String?) -> Color {
        switch source ?? "" {
        case "history": return Color(hex: "9CA3AF")
        case "saved", "service", "llm": return skin.fill
        default: return skin.textMuted
        }
    }

    private func subLabel(_ source: String?) -> Text? {
        switch source ?? "" {
        case "history": return Text("Recent search")
        case "saved":   return Text("Saved search")
        case "service": return Text("From the service index")
        case "llm":     return Text("Model suggestion: not found in history, saved searches or the service index")
        case "":        return nil
        default:        return Text(verbatim: source ?? "")
        }
    }
}

/// Row press: the panel tint, 150 ms. (Pointer hover selects the row through
/// `onHover`, which paints the selected tint.)
private struct SuggestRowButtonStyle: ButtonStyle {
    let hover: Color

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .background(configuration.isPressed ? hover : Color.clear)
            .animation(SearchMotion.quick, value: configuration.isPressed)
    }
}
