import SwiftUI
import MapKit

/// Floating results panel for `GeocodeSearchModel`. Hosted as an overlay on
/// `MapTab.searchRow` (not on the input field) so it spans the full row width
/// — the input alone is too narrow to lay out long Japanese display names
/// without truncating to "の丸公園, 千代田区,…".
struct GeocodeSearchResultsDropdown: View {
    @ObservedObject var model: GeocodeSearchModel
    /// Hard cap on the panel's height, decided by the host: ~3 rows on iOS,
    /// window-proportional on macOS. Rows beyond the cap scroll inside.
    let maxHeight: CGFloat
    let onPick: (CLLocationCoordinate2D) -> Void
    let onPickFeature: (GeoFeature) -> Void

    @EnvironmentObject var registry: LayerRegistry
    @Environment(\.theme) private var theme

    /// Natural height of the rows, measured live. The panel renders at
    /// `min(contentHeight, maxHeight)` so it hugs the rows when there are few
    /// and clamps + scrolls when there are many — instead of collapsing to the
    /// host's height (the old overlay-on-the-search-field bug that showed a
    /// single row) or always padding out to the full cap.
    @State private var contentHeight: CGFloat = 0

    var body: some View {
        resultsList
            .frame(maxWidth: .infinity)
            .background(.regularMaterial,
                        in: RoundedRectangle(cornerRadius: 12, style: .continuous))
            .overlay(
                RoundedRectangle(cornerRadius: 12, style: .continuous)
                    .strokeBorder(Color.primary.opacity(0.08), lineWidth: 0.5)
            )
            .shadow(color: .black.opacity(0.18), radius: 12, y: 6)
            .transition(.opacity.combined(with: .move(edge: .top)))
    }

    private var resultsList: some View {
        ScrollView {
            VStack(spacing: 0) {
                if let err = model.geocodeError {
                    Text("Place search failed (\(err)) — no places were obtained.")
                        .font(.caption).foregroundStyle(.red)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .padding(.horizontal, 12).padding(.vertical, 8)
                } else if let partial = model.partialError {
                    Text(partial)
                        .font(.caption).foregroundStyle(.orange)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .padding(.horizontal, 12).padding(.vertical, 6)
                }
                if !model.featureHits.isEmpty {
                    sectionHeader("On map")
                    ForEach(Array(model.featureHits.enumerated()), id: \.element.id) { idx, tagged in
                        featureRow(tagged.feature, viaTranslation: tagged.viaTranslation)
                        if idx < model.featureHits.count - 1 { rowDivider }
                    }
                }
                if !model.hits.isEmpty {
                    if !model.featureHits.isEmpty { sectionHeader("Places") }
                    ForEach(Array(model.hits.enumerated()), id: \.element.id) { idx, hit in
                        placeRow(hit)
                        if idx < model.hits.count - 1 { rowDivider }
                    }
                }
            }
            .background(
                GeometryReader { proxy in
                    Color.clear.preference(key: DropdownContentHeightKey.self,
                                           value: proxy.size.height)
                }
            )
        }
        // Explicit height (not maxHeight) so the ScrollView can't inherit the
        // tiny host proposal and shrink to one row. Falls back to the cap until
        // the first measurement lands.
        .frame(height: contentHeight > 0 ? min(contentHeight, maxHeight) : maxHeight)
        .onPreferenceChange(DropdownContentHeightKey.self) { contentHeight = $0 }
        .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
    }

    private var rowDivider: some View {
        Divider().padding(.leading, Space.md)
    }

    private func sectionHeader(_ text: String) -> some View {
        Text(text.uppercased())
            .font(.caption2.bold())
            .foregroundStyle(theme.textMuted)
            .padding(.horizontal, Space.md)
            .padding(.vertical, 6)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(theme.surfaceElevated.opacity(0.6))
    }

    private func placeRow(_ hit: GeocodeHit) -> some View {
        Button {
            onPick(hit.coordinate)
            model.query = hit.display_name ?? model.query
            model.showResults = false
        } label: {
            VStack(alignment: .leading, spacing: Space.xs) {
                Text(hit.display_name ?? "—")
                    .font(.subheadline)
                    .foregroundStyle(theme.text)
                    .lineLimit(2)
                HStack(spacing: 6) {
                    if let s = hit.source {
                        Text(s.uppercased())
                            .font(.caption2.bold())
                            .padding(.horizontal, 5).padding(.vertical, 2)
                            .background(theme.accent.opacity(0.2), in: Capsule())
                            .foregroundStyle(theme.accent)
                    }
                    if hit.via_translation == true {
                        BilingualBadge(style: .compact)
                    }
                    if let p = hit.precision {
                        Text(p)
                            .font(.caption2)
                            .foregroundStyle(theme.textMuted)
                    }
                    Text(String(format: "%.4f, %.4f", hit.lat, hit.lon))
                        .font(.system(.caption2, design: .monospaced))
                        .foregroundStyle(theme.textMuted)
                        .lineLimit(1)
                }
            }
            .padding(.horizontal, Space.md)
            .padding(.vertical, 10)
            .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }

    private func featureRow(_ feat: GeoFeature, viaTranslation: Bool) -> some View {
        let coord = feat.geometry.anchor ?? feat.geometry.centroid
        let layerLabel = registry.layer(for: feat.layerId)?.name ?? feat.layerId
        return Button {
            onPickFeature(feat)
            model.query = feat.displayName
            model.showResults = false
        } label: {
            VStack(alignment: .leading, spacing: Space.xs) {
                Text(feat.displayName)
                    .font(.subheadline)
                    .foregroundStyle(theme.text)
                    .lineLimit(2)
                HStack(spacing: 6) {
                    Text(layerLabel.uppercased())
                        .font(.caption2.bold())
                        .padding(.horizontal, 5).padding(.vertical, 2)
                        .background(theme.accent.opacity(0.2), in: Capsule())
                        .foregroundStyle(theme.accent)
                    if viaTranslation {
                        BilingualBadge(style: .compact)
                    }
                    if let coord {
                        Text(String(format: "%.4f, %.4f", coord.latitude, coord.longitude))
                            .font(.system(.caption2, design: .monospaced))
                            .foregroundStyle(theme.textMuted)
                            .lineLimit(1)
                    }
                }
            }
            .padding(.horizontal, Space.md)
            .padding(.vertical, 10)
            .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }
}

/// Carries the natural (unclamped) height of the dropdown's rows up to the
/// panel so it can render at `min(content, cap)` and scroll past the cap.
private struct DropdownContentHeightKey: PreferenceKey {
    static let defaultValue: CGFloat = 0
    static func reduce(value: inout CGFloat, nextValue: () -> CGFloat) {
        value = max(value, nextValue())
    }
}
