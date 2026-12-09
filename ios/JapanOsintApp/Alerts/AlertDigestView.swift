import SwiftUI

// ─────────────────────────────────────────────────────────────────────────────
// Console › Alerts › Digest. GET /api/world/digest (core/world_digest.h): for
// the active country (the Map tab's centre, the same country that scopes the
// Layers tab) or the country and its neighbours, the stored rows of the alert,
// hazard, conflict and news layers inside a window — counted per layer and
// per hour/day, with the newest rows and their uids. It is computed from
// stored records and says how many ("derived from N stored records"); nothing
// is classified by keyword.
//
// No active country yet (the Map has not been opened) → an empty state that
// says so; the digest is never computed for a country nobody chose.
// ─────────────────────────────────────────────────────────────────────────────

nonisolated struct WorldDigest: Decodable, Sendable {
    let country: String
    let countryName: String?
    let scope: [String]
    let scopeMode: String
    let window: DigestWindow
    let derivedFrom: Int
    let basis: String
    let method: String?
    let sections: [DigestSection]
    let scanTruncated: Bool?
    let note: String?

    enum CodingKeys: String, CodingKey {
        case country, scope, window, basis, method, sections, note
        case countryName = "country_name"
        case scopeMode = "scope_mode"
        case derivedFrom = "derived_from"
        case scanTruncated = "scan_truncated"
    }
}

nonisolated struct DigestWindow: Decodable, Sendable {
    let from: String
    let to: String
    let hours: Int
    let bucket: String
}

nonisolated struct DigestSection: Decodable, Sendable, Identifiable {
    let id: String
    let label: String
    let count: Int
    let layers: [DigestLayer]
    let buckets: [DigestBucket]
    let items: [DigestItem]
}

nonisolated struct DigestLayer: Decodable, Sendable, Identifiable {
    let layer: String
    let name: String
    let count: Int
    let newestAt: String?
    let uids: [String]
    var id: String { layer }

    enum CodingKeys: String, CodingKey {
        case layer, name, count, uids
        case newestAt = "newest_at"
    }
}

nonisolated struct DigestBucket: Decodable, Sendable, Identifiable {
    let start: String
    let count: Int
    var id: String { start }
}

nonisolated struct DigestItem: Decodable, Sendable, Identifiable {
    let uid: String
    let sourceId: String
    let layer: String
    let title: String?
    let link: String?
    let publishedAt: String?
    var id: String { uid }

    enum CodingKeys: String, CodingKey {
        case uid, layer, title, link
        case sourceId = "source_id"
        case publishedAt = "published_at"
    }
}

struct AlertDigestView: View {
    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var registry: LayerRegistry
    @Environment(\.theme) private var theme

    @State private var neighbours = false
    @State private var week = false
    @State private var digest: WorldDigest?
    @State private var error: String?
    @State private var loading = false

    private var country: String? { registry.activeCountry?.country }

    var body: some View {
        Group {
            if country == nil {
                EmptyStateView(
                    title: "No active country",
                    message: "Open the Map to set the country under its centre. The digest is never computed for a country nobody chose.",
                    systemImage: "globe")
            } else if let error, digest == nil {
                ErrorStateView(title: "Digest unavailable", message: error) { Task { await load() } }
            } else if let d = digest {
                content(d)
            } else {
                LoadingStateView(label: "Counting stored records…")
            }
        }
        .navigationTitle("Digest")
        .task(id: "\(country ?? "")|\(neighbours)|\(week)") { await load() }
        .refreshable { await load() }
    }

    private func load() async {
        guard let country else { return }
        loading = true
        defer { loading = false }
        do {
            digest = try await apiClient.api.worldDigest(
                country: country, scope: neighbours ? "neighbours" : "country", window: week ? "7d" : "24h")
            error = nil
        } catch {
            self.error = error.localizedDescription
        }
    }

    @ViewBuilder
    private func content(_ d: WorldDigest) -> some View {
        List {
            Section {
                ScreenHeader(
                    title: d.countryName ?? d.country,
                    subtitle: d.basis,
                    meta: "\(relativeTime(d.window.from)) → \(relativeTime(d.window.to)) · \(d.scopeMode == "neighbours" ? "with \(max(0, d.scope.count - 1)) neighbours" : "country only")")
                Toggle("Include neighbours", isOn: $neighbours)
                Toggle("Last 7 days (else 24 h)", isOn: $week)
                if d.scanTruncated == true, let note = d.note {
                    InlineNoticeRow(text: note)
                }
                if let error {
                    InlineNoticeRow(text: "Refresh failed: \(error)", tone: .offline)
                }
            }
            if d.derivedFrom == 0 {
                Section {
                    Text("No stored record of these layers falls in this scope in the window. That is a count of what the engine holds, not a statement that nothing happened.")
                        .font(.caption)
                        .foregroundStyle(theme.textMuted)
                }
            }
            ForEach(d.sections) { s in
                Section {
                    bucketStrip(s.buckets)
                    ForEach(s.layers) { l in
                        HStack {
                            Text(l.name)
                                .foregroundStyle(l.count > 0 ? theme.text : theme.textMuted)
                            Spacer()
                            Text(l.newestAt.map { "\(l.count) · \(relativeTime($0))" } ?? "\(l.count)")
                                .font(Typography.monoSmall)
                                .foregroundStyle(theme.textMuted)
                        }
                        .font(.caption)
                    }
                    ForEach(s.items) { it in
                        VStack(alignment: .leading, spacing: Space.xs) {
                            if let link = it.link, let url = URL(string: link), url.scheme?.hasPrefix("http") == true {
                                Link(it.title ?? it.uid, destination: url)
                                    .font(.subheadline)
                            } else {
                                Text(it.title ?? it.uid).font(.subheadline)
                            }
                            Text("\(it.layer) · \(relativeTime(it.publishedAt))")
                                .font(.caption2)
                                .foregroundStyle(theme.textMuted)
                            Text(it.uid)
                                .font(Typography.monoSmall)
                                .foregroundStyle(theme.textMuted)
                                .textSelection(.enabled)
                                .lineLimit(1)
                        }
                    }
                } header: {
                    SectionHeader(s.label, count: s.count)
                }
            }
            if let m = d.method {
                Section {
                    Text(m).font(.caption2).foregroundStyle(theme.textMuted)
                }
            }
        }
        .themedScreenBackground(theme)
    }

    /// Records per hour/day, bars relative to the section's busiest bucket.
    private func bucketStrip(_ buckets: [DigestBucket]) -> some View {
        let peak = max(1, buckets.map(\.count).max() ?? 0)
        return HStack(alignment: .bottom, spacing: 1) {
            ForEach(buckets) { b in
                RoundedRectangle(cornerRadius: 1)
                    .fill(b.count > 0 ? theme.accent.opacity(0.75) : theme.textMuted.opacity(0.25))
                    .frame(height: max(3, 28 * CGFloat(b.count) / CGFloat(peak)))
            }
        }
        .frame(height: 28, alignment: .bottom)
        .accessibilityLabel("Records per bucket: \(buckets.map { String($0.count) }.joined(separator: ", "))")
    }
}
