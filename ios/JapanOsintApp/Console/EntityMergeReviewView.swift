import SwiftUI

/// Entity merge review (`/api/entities/merge-review`). The entity resolver
/// asks an LLM judge whether two entities are the same; it merges on its own
/// only when the judge says "same" AND the two share an exact identifier (a
/// 法人番号, an email, a phone number…). Every other "same" verdict waits here:
/// approving folds the two entities into one (this cannot be undone),
/// rejecting closes the pair and nothing changes. A person is never merged on
/// a name alone. Mirrors StationMergesView; the web client has the same queue.
///
/// Any workspace member may read the queue (the server scopes what it lists);
/// approve and reject are platform-operator routes, so their buttons are shown
/// to the operator only. Hiding them is presentation: the server still
/// answers 403 to anyone else.
struct EntityMergeReviewView: View {
    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var auth: AuthSession
    @Environment(\.theme) private var theme

    private static let pageSize = 50

    private static let statuses: [(value: String, label: String)] = [
        ("pending", "Pending"),
        ("approved", "Approved"),
        ("rejected", "Rejected"),
        ("all", "All"),
    ]

    @State private var status = "pending"
    @State private var rows: [EntityMergeReview] = []
    @State private var total: Int?
    /// The server's meta.has_more for the last page read; nil = not said.
    @State private var serverHasMore: Bool?
    @State private var loading = false
    @State private var loaded = false
    @State private var loadingMore = false
    @State private var errorText: String?
    @State private var moreError: String?

    private var api: API { apiClient.api }
    private var statusParam: String? { status == "all" ? nil : status }
    private var hasMore: Bool {
        let byCount = total.map { rows.count < $0 } ?? false
        return (serverHasMore ?? false) || byCount
    }

    var body: some View {
        List {
            Section {
                Picker("Status", selection: $status) {
                    ForEach(Self.statuses, id: \.value) { s in
                        Text(s.label).tag(s.value)
                    }
                }
                .pickerStyle(.segmented)
                .onChange(of: status) { _, _ in
                    Task { await load() }
                }
            } footer: {
                VStack(alignment: .leading, spacing: Space.xs) {
                    Text("Pairs the LLM judge called the same entity without a shared exact identifier to back it. Approving merges the two entities and cannot be undone; the confidence is the judge's own, for you to weigh. Two companies with different 法人番号 never reach this queue.")
                    if !auth.isPlatformAdmin {
                        Text("Read-only: approving or rejecting a pair is done by the platform operator.")
                    }
                }
                .font(.caption2)
            }

            Section {
                if let errorText {
                    Text(errorText).font(.caption).foregroundStyle(theme.danger)
                        .textSelection(.enabled)
                }
                if loading && !loaded {
                    ProgressView().frame(maxWidth: .infinity)
                } else if loaded && rows.isEmpty && errorText == nil {
                    Text("No \(status == "all" ? "" : status + " ")pairs.")
                        .font(.caption).foregroundStyle(theme.textMuted)
                }
                ForEach(rows) { r in
                    EntityMergeReviewRow(review: r, canDecide: auth.isPlatformAdmin) {
                        Task { await load() }
                    }
                }
            } header: {
                HStack {
                    Text(shownLabel)
                    Spacer()
                    Button {
                        Task { await load() }
                    } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    .accessibilityLabel("Reload")
                }
            } footer: {
                if hasMore {
                    VStack(alignment: .leading, spacing: Space.xs) {
                        Text("Showing \(rows.count) of \(total.map(String.init) ?? "an unknown number of") pairs; more remain on the server.")
                        Button {
                            Task { await more() }
                        } label: {
                            HStack {
                                if loadingMore { ProgressView().controlSize(.small) }
                                Text(loadingMore ? "Loading…" : "Load more")
                            }
                        }
                        .disabled(loadingMore)
                        if let moreError {
                            Text(moreError).foregroundStyle(theme.danger)
                        }
                    }
                    .font(.caption2)
                }
            }
        }
        .refreshable { await load() }
        .navigationTitle("Entity merges")
        .compatInlineTitle()
        .themedScreenBackground(theme)
        .task { await load() }
    }

    /// "N of M" whenever the view holds part of what exists.
    private var shownLabel: String {
        if let total { return "Pairs · \(rows.count) of \(total)" }
        return "Pairs · \(rows.count)"
    }

    private func load() async {
        loading = true
        defer { loading = false; loaded = true }
        do {
            let env = try await api.entityMergeReview(status: statusParam,
                                                      limit: Self.pageSize, offset: 0)
            rows = env.data
            total = env.meta?.total
            serverHasMore = env.meta?.has_more
            errorText = nil
            moreError = nil
        } catch {
            errorText = API.entityMergeReviewErrorMessage(error)
        }
    }

    private func more() async {
        loadingMore = true
        moreError = nil
        defer { loadingMore = false }
        do {
            let env = try await api.entityMergeReview(status: statusParam,
                                                      limit: Self.pageSize,
                                                      offset: rows.count)
            let known = Set(rows.map(\.id))
            rows.append(contentsOf: env.data.filter { !known.contains($0.id) })
            total = env.meta?.total
            serverHasMore = env.meta?.has_more
        } catch {
            moreError = API.entityMergeReviewErrorMessage(error)
        }
    }
}

/// One pair with its approve / reject buttons. After a decision the list is
/// reloaded, so what is shown is the server's state, not a local guess.
private struct EntityMergeReviewRow: View {
    let review: EntityMergeReview
    /// Platform operator only (approve/reject are `RG_OPERATOR` routes).
    let canDecide: Bool
    let onDecided: () -> Void

    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var busy: String?
    @State private var errorText: String?
    @State private var confirmApprove = false

    private var api: API { apiClient.api }
    private var r: EntityMergeReview { review }

    private var confidenceText: String {
        r.confidence.map { String(format: "%.2f", $0) } ?? "—"
    }

    private var modelText: String {
        guard let m = r.model, !m.isEmpty else { return "model unknown" }
        return m
    }

    var body: some View {
        VStack(alignment: .leading, spacing: Space.xs) {
            Text("\(r.canonicalA ?? "—")  ↔  \(r.canonicalB ?? "—")")
                .font(.subheadline.weight(.medium))
                .foregroundStyle(theme.text)
            Text("\(r.type ?? "entity") · judge conf \(confidenceText) · \(r.status)")
                .font(.caption)
                .foregroundStyle(r.status == "pending" ? theme.warning : theme.textMuted)
            if let c = r.corroboration, !c.isEmpty {
                Text("identifiers: \(c)")
                    .font(.caption2).foregroundStyle(theme.textMuted)
            }
            Text([modelText, r.createdAt].compactMap { $0 }.joined(separator: " · "))
                .font(.caption2).foregroundStyle(theme.textMuted)
            Text("\(r.entityA) · \(r.entityB)")
                .font(.system(.caption2, design: .monospaced))
                .foregroundStyle(theme.textMuted)
                .textSelection(.enabled)
            if let reason = r.reason, !reason.isEmpty {
                Text("\u{201C}\(reason)\u{201D}")
                    .font(.caption).foregroundStyle(theme.textMuted)
            }
            if let by = r.decidedBy {
                Text("decided by \(by)\(r.decidedAt.map { " · " + $0 } ?? "")")
                    .font(.caption2).foregroundStyle(theme.textMuted)
            }
            if r.status == "pending" && canDecide {
                HStack(spacing: Space.md) {
                    Button("Approve merge") { confirmApprove = true }
                        .buttonStyle(.borderless)
                        .disabled(busy != nil)
                    Button("Reject") { Task { await decide(approve: false) } }
                        .buttonStyle(.borderless)
                        .disabled(busy != nil)
                    if busy != nil { ProgressView().controlSize(.small) }
                    Spacer(minLength: 0)
                }
            }
            if let errorText {
                Text(errorText).font(.caption).foregroundStyle(theme.danger)
                    .textSelection(.enabled)
            }
        }
        .padding(.vertical, 2)
        .confirmationDialog("Merge these two entities?",
                            isPresented: $confirmApprove,
                            titleVisibility: .visible) {
            Button("Merge", role: .destructive) { Task { await decide(approve: true) } }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("\(r.canonicalA ?? r.entityA) and \(r.canonicalB ?? r.entityB) become one entity. This cannot be undone.")
        }
    }

    private func decide(approve: Bool) async {
        busy = approve ? "approve" : "reject"
        errorText = nil
        defer { busy = nil }
        do {
            try await api.entityMergeReviewDecide(entityA: r.entityA,
                                                  entityB: r.entityB,
                                                  approve: approve)
            onDecided()
        } catch {
            errorText = API.entityMergeReviewErrorMessage(error)
        }
    }
}
