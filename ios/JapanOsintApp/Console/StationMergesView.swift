import SwiftUI

/// Station-merge review (`/api/admin/station-merges`, operator-gated). The
/// station clusterer asks an LLM judge about pairs its own name rule could not
/// decide and records each verdict as PENDING with the model and its reason.
/// Nothing merges until an operator approves: the clusterer applies only
/// same=1 AND status=approved, on its next run. A decision can be reversed;
/// each one is audited by the server. Mirrors the web StationMergesTab.
struct StationMergesView: View {
    @EnvironmentObject var auth: AuthSession
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    private static let pageSize = 100
    private static let forbiddenHint =
        "The server refused this account (platform-operator allowlist)"

    private static let statuses: [(value: String, label: String)] = [
        ("pending", "Pending"),
        ("approved", "Approved"),
        ("rejected", "Rejected"),
        ("all", "All"),
    ]

    @State private var status = "pending"
    @State private var rows: [StationMerge] = []
    @State private var total: Int?
    @State private var hasMore = false
    @State private var meta: StationMergeMeta?
    @State private var counts: [String: Int] = [:]
    @State private var loading = false
    @State private var loaded = false
    @State private var loadingMore = false
    @State private var errorText: String?
    @State private var moreError: String?

    private var api: API { apiClient.api }

    var body: some View {
        Group {
            if auth.isPlatformAdmin { content } else { denied }
        }
        .navigationTitle("Station merges")
        .compatInlineTitle()
        .themedScreenBackground(theme)
        .task { await load() }
    }

    private var denied: some View {
        ContentUnavailableView(
            "Operator access only",
            systemImage: "lock.shield",
            description: Text("Station-merge review is restricted to the platform operator account.")
        )
    }

    private func countText(_ key: String) -> String {
        counts[key].map(String.init) ?? "—"
    }

    private var judgeNote: String {
        if meta?.judgeEnabled == false {
            return " The judge is not running here (no LLM_BASE_URL, or JO_STATION_JUDGE_MAX=0), so no new verdicts are being recorded."
        }
        if meta?.judgeEnabled == true, let n = meta?.judgeBudgetPerRun {
            return " Up to \(n) pairs are asked per clusterer run."
        }
        return ""
    }

    private var content: some View {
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
                Text("Verdicts the LLM judge gave on station pairs the clusterer's name rule could not decide. Only an approved \"same\" verdict merges, on the clusterer's next run; the confidence is the judge's, for you to weigh. Pending \(countText("pending")) · approved \(countText("approved")) · rejected \(countText("rejected")).\(judgeNote)")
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
                    Text("No \(status == "all" ? "" : status + " ")verdicts.")
                        .font(.caption).foregroundStyle(theme.textMuted)
                }
                ForEach(rows) { m in
                    StationMergeRow(merge: m, forbiddenHint: Self.forbiddenHint) { updated in
                        decided(old: m, updated: updated)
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
                        Text("Showing \(rows.count) of \(total.map(String.init) ?? "an unknown number of") verdicts; more remain on the server.")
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
    }

    /// "N of M" whenever the view holds part of what exists.
    private var shownLabel: String {
        if let total, total >= 0 {
            return "Verdicts · \(rows.count) of \(total)"
        }
        return "Verdicts · \(rows.count)"
    }

    private func load() async {
        loading = true
        defer { loading = false; loaded = true }
        do {
            let env = try await api.stationMerges(status: status, limit: Self.pageSize, offset: 0)
            rows = env.data
            total = env.page?.total
            hasMore = env.page?.hasMore ?? false
            meta = env.meta
            if let c = env.meta?.counts {
                counts = ["pending": c.pending, "approved": c.approved, "rejected": c.rejected]
            }
            errorText = nil
            moreError = nil
        } catch {
            errorText = API.adminErrorMessage(error, forbiddenHint: Self.forbiddenHint)
        }
    }

    private func more() async {
        loadingMore = true
        moreError = nil
        defer { loadingMore = false }
        do {
            let env = try await api.stationMerges(status: status, limit: Self.pageSize,
                                                  offset: rows.count)
            let known = Set(rows.map { $0.id })
            rows.append(contentsOf: env.data.filter { !known.contains($0.id) })
            total = env.page?.total
            hasMore = env.page?.hasMore ?? false
        } catch {
            moreError = API.adminErrorMessage(error, forbiddenHint: Self.forbiddenHint)
        }
    }

    /// A decided row leaves a status-filtered list; under "all" it stays,
    /// updated. The counts follow the move so the header does not go stale.
    private func decided(old: StationMerge, updated: StationMerge) {
        if old.status != updated.status {
            if let n = counts[old.status] { counts[old.status] = max(0, n - 1) }
            if let n = counts[updated.status] { counts[updated.status] = n + 1 }
        }
        if status == "all" || updated.status == status {
            if let i = rows.firstIndex(where: { $0.id == updated.id }) { rows[i] = updated }
        } else {
            rows.removeAll { $0.id == updated.id }
            if let t = total, t > 0 { total = t - 1 }
        }
    }
}

/// One verdict with its note field and approve / reject buttons.
private struct StationMergeRow: View {
    let merge: StationMerge
    let forbiddenHint: String
    let onDecided: (StationMerge) -> Void

    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var note = ""
    @State private var busy: String?
    @State private var errorText: String?

    private var api: API { apiClient.api }
    private var m: StationMerge { merge }

    private var confidenceText: String {
        m.confidence.map { String(format: "%.2f", $0) } ?? "—"
    }

    private var detailLine: String {
        var parts: [String] = []
        if let d = m.distM { parts.append("\(Int(d.rounded())) m") }
        parts.append(m.model ?? "model unknown")
        if let at = m.decidedAt { parts.append(at) }
        return parts.joined(separator: " · ")
    }

    var body: some View {
        VStack(alignment: .leading, spacing: Space.xs) {
            Text("\(m.nameA ?? "—")  ↔  \(m.nameB ?? "—")")
                .font(.subheadline.weight(.medium))
                .foregroundStyle(theme.text)
            Text("judge: \(m.same ? "same" : "different") · conf \(confidenceText) · \(m.status)\(m.applied ? " · applied on next clusterer run" : "")")
                .font(.caption)
                .foregroundStyle(m.status == "pending" ? theme.warning : theme.textMuted)
            Text(detailLine)
                .font(.caption2).foregroundStyle(theme.textMuted)
            Text("\(m.uidA ?? "—") · \(m.uidB ?? "—")")
                .font(.system(.caption2, design: .monospaced))
                .foregroundStyle(theme.textMuted)
                .textSelection(.enabled)
            if let reason = m.reason, !reason.isEmpty {
                Text("\u{201C}\(reason)\u{201D}")
                    .font(.caption).foregroundStyle(theme.textMuted)
            }
            if let by = m.reviewedBy {
                Text("reviewed by \(by)\(m.reviewedAt.map { " · " + $0 } ?? "")")
                    .font(.caption2).foregroundStyle(theme.textMuted)
            }
            TextField("Note for the audit log (optional)", text: $note)
                .font(.caption)
                .textFieldStyle(.roundedBorder)
                .disabled(busy != nil)
            HStack(spacing: Space.md) {
                Button("Approve") { Task { await decide(approve: true) } }
                    .buttonStyle(.borderless)
                    .disabled(busy != nil || m.status == "approved")
                Button("Reject") { Task { await decide(approve: false) } }
                    .buttonStyle(.borderless)
                    .disabled(busy != nil || m.status == "rejected")
                if busy != nil { ProgressView().controlSize(.small) }
                Spacer(minLength: 0)
            }
            if let errorText {
                Text(errorText).font(.caption).foregroundStyle(theme.danger)
                    .textSelection(.enabled)
            }
        }
        .padding(.vertical, 2)
    }

    private func decide(approve: Bool) async {
        busy = approve ? "approve" : "reject"
        errorText = nil
        defer { busy = nil }
        let trimmed = note.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.utf8.count > 500 {
            errorText = "The note is longer than 500 bytes (\(trimmed.utf8.count))."
            return
        }
        do {
            let r = try await api.stationMergeDecide(id: m.id, approve: approve,
                                                     note: trimmed.isEmpty ? nil : trimmed)
            guard let updated = r.data else {
                errorText = "The server recorded the decision but did not return the row; reload to see it."
                return
            }
            onDecided(updated)
        } catch {
            errorText = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
        }
    }
}
