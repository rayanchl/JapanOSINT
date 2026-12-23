import SwiftUI

/// The Search tab's query bar (spec §2.2 / §5.3): one fat bar, its buttons
/// inside it. Replaces the system `.searchable` drawer, which cannot hold the
/// buttons or take these sizes. Everything the drawer did stays: submit on
/// return, the same prompt, no autocorrection, and the parent keeps the
/// debounce / suggestion / hand-off logic bound to `text`.
///
///   [magnifier] field ……………… [review rounds] [Investigate]
///
/// 58 pt tall (52 on a compact phone), radius 16, 4 pt orange focus ring.
struct SearchQueryBar: View {
    @Binding var text: String
    var focused: FocusState<Bool>.Binding
    @Binding var reviewRounds: Bool
    /// True from submit until the run is registered: the button shows its
    /// spinner and "Starting…".
    var busy: Bool
    var prompt: LocalizedStringKey
    var onSubmit: () -> Void
    /// Hardware-keyboard navigation of the suggestion card. Each returns true
    /// when it used the key.
    var onMove: (Int) -> Bool = { _ in false }
    var onTab: () -> Bool = { false }
    var onEscape: () -> Bool = { false }

    @Environment(\.searchSkin) private var skinOpt
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var barWidth: CGFloat = 0
    @State private var showReviewInfo = false

    private var skin: SearchSkin { skinOpt ?? .dark }
    /// A phone narrower than 390 pt (bar width after the 16 pt margins).
    private var compact: Bool { barWidth > 0 && barWidth < 358 }
    private var barHeight: CGFloat { compact ? 52 : 58 }
    private var radius: CGFloat { compact ? 14 : 16 }
    private var square: CGFloat { compact ? 40 : 44 }
    private var isFocused: Bool { focused.wrappedValue }
    private var canSubmit: Bool { !text.trimmingCharacters(in: .whitespaces).isEmpty && !busy }

    var body: some View {
        HStack(spacing: 0) {
            Image(systemName: "magnifyingglass")
                .font(.system(size: 17, weight: .regular))
                .foregroundStyle(skin.textMuted)
                .padding(.leading, compact ? 14 : 20)
                .padding(.trailing, compact ? 8 : 10)
                .frame(maxHeight: .infinity)
                .contentShape(Rectangle())
                .onTapGesture { focused.wrappedValue = true }
                .accessibilityHidden(true)

            TextField("Search", text: $text, prompt: Text(prompt).foregroundStyle(skin.textMuted))
                .font(.body)
                .foregroundStyle(skin.text)
                .tint(skin.fill)
                .focused(focused)
                .submitLabel(.search)
                .autocorrectionDisabled()
                .compatNoAutocap()
                .onSubmit(onSubmit)
                .onKeyPress(.upArrow) { onMove(-1) ? .handled : .ignored }
                .onKeyPress(.downArrow) { onMove(1) ? .handled : .ignored }
                .onKeyPress(.tab) { onTab() ? .handled : .ignored }
                .onKeyPress(.escape) { onEscape() ? .handled : .ignored }
                .frame(maxHeight: .infinity)

            HStack(spacing: 6) {
                reviewSquare
                investigateButton
            }
            .padding(.trailing, 6)
        }
        .frame(height: barHeight)
        .frame(maxWidth: 1000)
        .background(RoundedRectangle(cornerRadius: radius, style: .continuous).fill(skin.panel))
        .overlay(
            RoundedRectangle(cornerRadius: radius, style: .continuous)
                .strokeBorder(isFocused ? skin.ringBorder : skin.border, lineWidth: 1)
        )
        // The 4 pt translucent ring sits OUTSIDE the 1 pt border.
        .overlay(
            RoundedRectangle(cornerRadius: radius + 4, style: .continuous)
                .strokeBorder(skin.ring, lineWidth: 4)
                .padding(-4)
                .opacity(isFocused ? 1 : 0)
                .allowsHitTesting(false)
        )
        .shadow(color: .black.opacity(0.05), radius: 1, y: 1)
        .animation(SearchMotion.quick, value: isFocused)
        .onGeometryChange(for: CGFloat.self) { $0.size.width } action: { barWidth = $0 }
    }

    // MARK: Review rounds

    /// 44 pt square: tap toggles, press-and-hold explains. Filled with a white
    /// glyph and a green dot while on.
    private var reviewSquare: some View {
        RoundedRectangle(cornerRadius: 8, style: .continuous)
            .fill(reviewRounds ? skin.fillStrong : Color.clear)
            .overlay(
                RoundedRectangle(cornerRadius: 8, style: .continuous)
                    .strokeBorder(reviewRounds ? Color.clear : skin.border, lineWidth: 1)
            )
            .overlay(
                Image(systemName: "checklist")
                    .font(.system(size: compact ? 16 : 18, weight: .regular))
                    .foregroundStyle(reviewRounds ? skin.onFill : skin.textMuted)
            )
            .overlay(alignment: .topTrailing) {
                if reviewRounds {
                    Circle()
                        .fill(Color(hex: "22C55E"))
                        .frame(width: 12, height: 12)
                        .overlay(Circle().strokeBorder(skin.panel, lineWidth: 2))
                        .offset(x: 6, y: -4)
                        .transition(.scale(scale: 0.5).combined(with: .opacity))
                        .accessibilityHidden(true)
                }
            }
            .frame(width: square, height: square)
            .contentShape(Rectangle())
            .onTapGesture { toggleReview() }
            .onLongPressGesture(minimumDuration: 0.4) { showReviewInfo = true }
            .animation(SearchMotion.quick, value: reviewRounds)
            .popover(isPresented: $showReviewInfo, arrowEdge: .top) { reviewInfo }
            .accessibilityElement(children: .ignore)
            .accessibilityAddTraits(.isButton)
            .accessibilityLabel("Review rounds")
            .accessibilityValue(reviewRounds ? Text("On") : Text("Off"))
            .accessibilityHint("Pause after each follow-up round to review the discovered entities")
            .accessibilityAction { toggleReview() }
            .accessibilityAction(named: "Explain") { showReviewInfo = true }
            .help("Review entities between rounds")
    }

    private var reviewInfo: some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            Text("Review rounds")
                .font(.caption.weight(.semibold))
                .padding(.horizontal, Space.sm).padding(.vertical, 3)
                .foregroundStyle(Color(hex: "7E22CE"))
                .background(Color(hex: "F3E8FF"), in: Capsule())
            Text("Pause after each follow-up round to review the discovered entities, then continue with the ones worth a query.")
                .font(.caption)
                .foregroundStyle(skin.text)
                .fixedSize(horizontal: false, vertical: true)
            Button {
                toggleReview()
                showReviewInfo = false
            } label: {
                Text(reviewRounds ? "Turn off" : "Turn on")
                    .font(.subheadline.weight(.semibold))
                    .frame(maxWidth: .infinity, minHeight: 36)
                    .foregroundStyle(skin.onFill)
                    .background(skin.fillStrong, in: RoundedRectangle(cornerRadius: 8, style: .continuous))
            }
            .buttonStyle(.plain)
        }
        .padding(Space.lg)
        .frame(width: 280)
        .background(skin.elevated)
        .searchPopoverAdaptation()
    }

    private func toggleReview() {
        reviewRounds.toggle()
    }

    // MARK: Investigate

    private var investigateButton: some View {
        Button(action: onSubmit) {
            HStack(spacing: 8) {
                if busy {
                    ProgressView()
                        .controlSize(.small)
                        .tint(skin.onFill)
                        .frame(width: 16, height: 16)
                        .transition(.opacity.combined(with: .scale(scale: 0.6)))
                }
                Text(busy ? "Starting…" : "Investigate")
                    .font(.subheadline.weight(.semibold))
                    .lineLimit(1)
                    .contentTransition(.opacity)
            }
            .padding(.horizontal, compact ? 14 : 20)
            .frame(minWidth: compact ? 0 : 96)
            .frame(height: square)
        }
        .buttonStyle(InvestigateButtonStyle(skin: skin, enabled: canSubmit || busy, reduceMotion: reduceMotion))
        .disabled(!canSubmit)
        .animation(SearchMotion.quick, value: busy)
        .accessibilityLabel(busy ? Text("Starting…") : Text("Investigate"))
    }
}

/// Solid primary fill, white semibold label, deeper on press with a 0.97
/// scale. Disabled: the muted grey pair from the spec.
private struct InvestigateButtonStyle: ButtonStyle {
    let skin: SearchSkin
    let enabled: Bool
    let reduceMotion: Bool

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .foregroundStyle(enabled ? skin.onFill : skin.disabledText)
            .background(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .fill(enabled ? (configuration.isPressed ? skin.fillStrongPressed : skin.fillStrong)
                                  : skin.disabledFill)
            )
            .overlay(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .strokeBorder(enabled || !skin.isDark ? Color.clear : skin.border, lineWidth: 1)
            )
            .scaleEffect(configuration.isPressed && !reduceMotion ? 0.97 : 1)
            .animation(SearchMotion.quick, value: configuration.isPressed)
    }
}

private extension View {
    /// A popover on iPhone too, not a full-height sheet for a small card.
    @ViewBuilder
    func searchPopoverAdaptation() -> some View {
        #if os(iOS)
        presentationCompactAdaptation(.popover)
        #else
        self
        #endif
    }
}
