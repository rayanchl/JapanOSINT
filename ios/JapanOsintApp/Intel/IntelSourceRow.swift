import SwiftUI

/// Level-1 row: one source. Icon + name + (category · last-fetched · count)
/// + a leading-edge Run button that fires the collector on demand.
struct IntelSourceRow: View {
    let source: IntelSource
    /// Fires after a successful manual Run so the parent can refresh.
    var onRunComplete: (() -> Void)? = nil
    /// An entity pivot only answers for an entity, so running it from here
    /// would do nothing; its Run button says where to run it instead.
    var needsEntity: Bool = false

    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var registry: LayerRegistry
    @Environment(\.theme) private var theme

    @State private var running = false
    @State private var runError: String?

    var body: some View {
        HStack(spacing: 10) {
            // Breach sources get a distinctive lock glyph + danger tint; every
            // other source keeps its registry-hashed icon/color.
            Image(systemName: source.category == "breach"
                  ? "lock.trianglebadge.exclamationmark"
                  : registry.symbol(for: source.id))
                // "Breach" is a finding; a hashed registry glyph is decoration.
                .accessibilityLabel(source.category == "breach" ? "Breach source" : "")
                .accessibilityHidden(source.category != "breach")
                .font(.title3)
                .foregroundStyle(source.category == "breach"
                                 ? theme.danger
                                 : registry.color(for: source.id))
                .frame(width: 28, height: 28)

            VStack(alignment: .leading, spacing: 2) {
                Text(source.name)
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(theme.text)
                    .lineLimit(1)
                HStack(spacing: 6) {
                    if let cat = source.category {
                        Text(cat).font(.caption2).foregroundStyle(theme.textMuted)
                        Text("·").font(.caption2).foregroundStyle(theme.textMuted)
                    }
                    Text(relativeTime(source.last_fetched ?? source.last_published))
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                    Text("·").font(.caption2).foregroundStyle(theme.textMuted)
                    Text("\(knownCount(source.item_count)) items")
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                        .monospacedDigit()
                }
                if let runError {
                    Text(runError)
                        .font(.caption2)
                        .foregroundStyle(theme.danger)
                        .lineLimit(1)
                }
            }

            Spacer(minLength: 4)

            // Run button — independent hit-target so tapping it does NOT
            // trigger the parent NavigationLink's row-tap.
            Button {
                Task { await runNow() }
            } label: {
                if running {
                    ProgressView().controlSize(.mini)
                } else {
                    Image(systemName: "play.fill")
                        .font(.subheadline.weight(.bold))
                        .foregroundStyle(theme.accent)
                        .frame(width: 32, height: 32)
                        .background(theme.accent.opacity(0.12), in: Circle())
                        .accessibilityLabel("Run this collector")
                }
            }
            .frame(minWidth: 44, minHeight: 44)
            .contentShape(Rectangle())
            .buttonStyle(.plain)
            .disabled(running)
            .accessibilityLabel(running ? "Running…" : "Run \(source.name)")
        }
        .padding(.vertical, 2)
    }

    private func runNow() async {
        if needsEntity {
            runError = "Entity pivot: open it under Sources and run it with an entity"
            return
        }
        running = true
        runError = nil
        defer { running = false }
        do {
            _ = try await apiClient.api.intelRunSource(source.id)
            onRunComplete?()
        } catch {
            runError = API.runFailureMessage(error)
        }
    }
}

// `relativeTime` / `isoToDate` moved to Shared/DateFormatting.swift so the
// dashboard and scheduler screens stop shadowing them with private clones.
