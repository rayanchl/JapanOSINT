import SwiftUI

/// Operator window into the collector self-healing pipeline (detect → triage →
/// repair). Surfaces the host-wide digest from `GET /api/admin/maintenance`
/// and lets the operator act on it: approve / reject staged URL-swap fixes,
/// clear circuit-breaker quarantines, and drill into any source's full
/// pipeline via `SourcePipelineView`.
///
/// Gated to the platform operator (same as the rest of `AdminPanel`). Every
/// list is server-sourced — empty sections render an honest "nothing here"
/// rather than placeholder rows.
struct RepairWorkerView: View {
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var digest: MaintenanceDigest?
    @State private var loading = false
    @State private var errorMessage: String?
    @State private var window: RepairWindow = .day

    /// Repair/source IDs with an action in flight, so we can disable + spin.
    @State private var busyRepairs: Set<Int> = []
    @State private var busySources: Set<String> = []
    @State private var actionError: String?

    /// Rows past each list's first page, fetched on demand from
    /// GET /api/admin/maintenance/lists/:name, and the newest page block of
    /// each so "load more" resumes where the server says it stopped. Reset
    /// with every digest load (a new window is a different list).
    @State private var moreRepairs: [String: [RepairRow]] = [:]
    @State private var moreOverrides: [UrlOverrideRow] = []
    @State private var moreWorst: [RepairSourceStat] = []
    @State private var lastPage: [String: OffsetPage] = [:]
    @State private var loadingList: String?

    enum RepairWindow: Int, CaseIterable, Identifiable {
        case day = 24, threeDays = 72, week = 168
        var id: Int { rawValue }
        var label: String {
            switch self {
            case .day: return "24h"
            case .threeDays: return "3d"
            case .week: return "7d"
            }
        }
    }

    var body: some View {
        Group {
            if digest == nil && !loading && errorMessage != nil {
                OfflineStateView(retry: { Task { await load() } })
            } else {
                content
            }
        }
        .navigationTitle("Repair worker")
        .themedScreenBackground(theme)
        .task(id: window) { await load() }
    }

    private var content: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: Space.lg) {
                windowPicker
                if let actionError {
                    RepairUI.banner(actionError, color: theme.danger, theme: theme)
                }
                if let d = digest {
                    totals(d)
                    awaitingSection(d)
                    needsHumanSection(d)
                    quarantinedSection(d)
                    autoFixedSection(d)
                    classSection(d)
                    worstSourcesSection(d)
                    footer(d)
                } else if loading {
                    ProgressView().frame(maxWidth: .infinity).padding(.top, Space.xxl)
                }
            }
            .padding()
        }
        .refreshable { await load() }
    }

    // MARK: Window

    private var windowPicker: some View {
        Picker("Window", selection: $window) {
            ForEach(RepairWindow.allCases) { w in Text(w.label).tag(w) }
        }
        .pickerStyle(.segmented)
    }

    // MARK: Totals

    @ViewBuilder private func totals(_ d: MaintenanceDigest) -> some View {
        let t = d.totals
        RepairUI.sectionHeader("Last \(d.windowHours ?? window.rawValue)h", theme: theme)
        LazyVGrid(columns: [GridItem(.flexible()), GridItem(.flexible()), GridItem(.flexible())],
                  spacing: Space.sm) {
            // "Applied", not "Auto-fixed": the pod only proposes; a merged
            // row was applied by an operator. A total the server did not
            // send renders "—", not 0.
            RepairUI.statCard("Applied", t?.merged, color: theme.success, theme: theme)
            RepairUI.statCard("Awaiting", awaitingTotal(d), color: theme.warning, theme: theme)
            RepairUI.statCard("Needs human", t?.needsHuman, color: theme.accentAlt, theme: theme)
            RepairUI.statCard("Verified", t?.verified, color: theme.warning, theme: theme)
            RepairUI.statCard("Rejected", t?.rejected, color: theme.textMuted, theme: theme)
            RepairUI.statCard("Errors", t?.error, color: theme.danger, theme: theme)
        }
    }

    // MARK: Awaiting review (actionable)

    @ViewBuilder private func awaitingSection(_ d: MaintenanceDigest) -> some View {
        let apply = repairs("awaiting_apply", d.awaitingReview?.awaitingApply ?? [])
        let pr = repairs("awaiting_pr", d.awaitingReview?.awaitingPr ?? [])
        let rows = apply + pr
        RepairUI.sectionHeader("Awaiting your review", count: awaitingTotal(d), theme: theme)
        if rows.isEmpty {
            RepairUI.emptyRow("No staged fixes waiting.", theme: theme)
        } else {
            ForEach(rows) { r in
                RepairCard(row: r, theme: theme,
                           busy: busyRepairs.contains(r.id),
                           onApprove: { await approve(r) },
                           onReject:  { await reject(r) })
            }
        }
        moreFooter("awaiting_apply", label: "to apply", shown: apply.count, d)
        moreFooter("awaiting_pr", label: "awaiting a PR", shown: pr.count, d)
    }

    // MARK: Needs human

    @ViewBuilder private func needsHumanSection(_ d: MaintenanceDigest) -> some View {
        let rows = repairs("needs_human", d.needsHuman)
        if !rows.isEmpty {
            RepairUI.sectionHeader("Needs human", count: d.pages["needs_human"]?.total ?? rows.count, theme: theme)
            ForEach(rows) { r in
                RepairCard(row: r, theme: theme, busy: false, onApprove: nil, onReject: nil)
            }
            moreFooter("needs_human", label: "", shown: rows.count, d)
        }
    }

    // MARK: Quarantined (actionable)

    @ViewBuilder private func quarantinedSection(_ d: MaintenanceDigest) -> some View {
        if !d.quarantined.isEmpty {
            // Served whole by the digest (its page block's limit is null).
            RepairUI.sectionHeader("Quarantined", count: d.pages["quarantined"]?.total ?? d.quarantined.count, theme: theme)
            ForEach(d.quarantined) { q in
                QuarantineCard(row: q, theme: theme,
                               busy: busySources.contains(q.sourceId),
                               onClear: { await clearQuarantine(q.sourceId) })
            }
        }
    }

    // MARK: Recently auto-fixed

    // This section used to show `autoFixed.prefix(8)` under a header
    // counting the whole first page — eight rows presented as the list. Every
    // loaded row is shown now, with "N of total" and the rest on demand.
    @ViewBuilder private func autoFixedSection(_ d: MaintenanceDigest) -> some View {
        let rows = repairs("auto_fixed", d.autoFixed)
        let overrides = d.urlOverrides + moreOverrides
        if !rows.isEmpty {
            // The repair pod is advisory only (owner's decision 2026-12-12):
            // nothing is fixed automatically. A 'merged' row is a proposal an
            // operator applied, so it is labelled as that.
            RepairUI.sectionHeader("Recently applied by an operator", count: d.pages["auto_fixed"]?.total ?? rows.count, theme: theme)
            ForEach(rows) { r in
                RepairCard(row: r, theme: theme,
                           busy: busyRepairs.contains(r.id),
                           onApprove: nil, onReject: nil,
                           onRevert: revertAction(r))
            }
            moreFooter("auto_fixed", label: "", shown: rows.count, d)
        }
        if !overrides.isEmpty {
            DisclosureGroup {
                ForEach(overrides) { o in
                    VStack(alignment: .leading, spacing: 2) {
                        Text(o.sourceId).font(Typography.display(11, weight: .semibold))
                            .foregroundStyle(theme.text)
                        RepairUI.urlDiff(old: o.oldURL, new: o.newURL, theme: theme)
                    }
                    .padding(.vertical, 4)
                }
                moreFooter("url_overrides", label: "", shown: overrides.count, d)
            } label: {
                Text("Active URL overrides (\(d.pages["url_overrides"]?.total ?? overrides.count))")
                    .font(.caption).foregroundStyle(theme.textMuted)
            }
            .tint(theme.accent)
            .padding(.top, 2)
        }
    }

    // MARK: Success by class

    @ViewBuilder private func classSection(_ d: MaintenanceDigest) -> some View {
        if !d.successByClass.isEmpty {
            RepairUI.sectionHeader("Success by triage class", theme: theme)
            VStack(spacing: Space.sm) {
                ForEach(d.successByClass) { c in
                    HStack {
                        Text(c.klass).font(Typography.display(12, weight: .medium))
                            .foregroundStyle(theme.text)
                        Spacer()
                        if let rate = c.successRate {
                            Text("\(Int(rate * 100))%")
                                .font(Typography.display(12, weight: .semibold))
                                .foregroundStyle(rate >= 0.5 ? theme.success : theme.warning)
                        }
                        Text("\(knownCount(c.success))✓ / \(knownCount(c.fail))✗")
                            .font(.caption).foregroundStyle(theme.textMuted)
                    }
                }
            }
            .padding(Space.md)
            .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
        }
    }

    // MARK: Worst sources (navigation)

    @ViewBuilder private func worstSourcesSection(_ d: MaintenanceDigest) -> some View {
        let worst = d.worstSources + moreWorst
        if !worst.isEmpty {
            RepairUI.sectionHeader("Worst sources", count: d.pages["worst_sources"]?.total ?? worst.count, theme: theme)
            VStack(spacing: 0) {
                ForEach(worst) { s in
                    NavigationLink {
                        SourcePipelineView(sourceId: s.sourceId)
                    } label: {
                        HStack {
                            VStack(alignment: .leading, spacing: 1) {
                                Text(s.sourceId).font(Typography.display(12, weight: .medium))
                                    .foregroundStyle(theme.text)
                                Text("\(knownCount(s.success)) verified/applied · \(knownCount(s.fail)) rejected/failed")
                                    .font(.caption2).foregroundStyle(theme.textMuted)
                            }
                            Spacer()
                            Image(systemName: "chevron.right")
                                .font(.caption2).foregroundStyle(theme.textMuted)
                                .accessibilityHidden(true)   // navigation affordance
                        }
                        .padding(.vertical, Space.sm)
                    }
                    Divider().overlay(theme.textMuted.opacity(0.15))
                }
            }
            .padding(.horizontal, Space.md)
            .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
            moreFooter("worst_sources", label: "", shown: worst.count, d)
        }
    }

    // MARK: Paging the digest's lists

    private func repairs(_ name: String, _ base: [RepairRow]) -> [RepairRow] {
        base + (moreRepairs[name] ?? [])
    }

    private func awaitingTotal(_ d: MaintenanceDigest) -> Int {
        let apply = d.pages["awaiting_apply"]?.total ?? (d.awaitingReview?.awaitingApply.count ?? 0)
        let pr = d.pages["awaiting_pr"]?.total ?? (d.awaitingReview?.awaitingPr.count ?? 0)
        return apply + pr
    }

    private func currentPage(_ name: String, _ d: MaintenanceDigest) -> OffsetPage? {
        lastPage[name] ?? d.pages[name]
    }

    /// "N of total" for a list, and "Load more" while the server's page block
    /// says more remain. Nothing when the list is complete and small.
    @ViewBuilder private func moreFooter(_ name: String, label: String, shown: Int,
                                         _ d: MaintenanceDigest) -> some View {
        let pg = currentPage(name, d)
        let total = d.pages[name]?.total
        if pg?.has_more == true || (total.map { $0 > shown } ?? false) {
            HStack {
                Text("\(shown) of \(total.map(String.init) ?? "?")\(label.isEmpty ? "" : " " + label) shown")
                    .font(.caption2.monospacedDigit()).foregroundStyle(theme.textMuted)
                Spacer()
                if pg?.has_more == true {
                    Button(loadingList == name ? "Loading…" : "Load more") {
                        Task { await loadMore(name, d) }
                    }
                    .font(.caption).disabled(loadingList != nil)
                }
            }
            .padding(.vertical, 2)
        }
    }

    private func loadMore(_ name: String, _ d: MaintenanceDigest) async {
        let shown: Int
        switch name {
        case "url_overrides": shown = d.urlOverrides.count + moreOverrides.count
        case "worst_sources": shown = d.worstSources.count + moreWorst.count
        default:
            let base: [RepairRow]
            switch name {
            case "awaiting_apply": base = d.awaitingReview?.awaitingApply ?? []
            case "awaiting_pr":    base = d.awaitingReview?.awaitingPr ?? []
            case "needs_human":    base = d.needsHuman
            case "auto_fixed":     base = d.autoFixed
            case "auto_dismissed": base = d.autoDismissed
            default:               base = []
            }
            shown = repairs(name, base).count
        }
        let offset = currentPage(name, d)?.nextOffset(fallback: shown) ?? shown
        loadingList = name; defer { loadingList = nil }
        let hours = d.windowHours ?? window.rawValue
        do {
            switch name {
            case "url_overrides":
                let p = try await apiClient.api.maintenanceList(name, hours: hours, offset: offset, of: UrlOverrideRow.self)
                moreOverrides.append(contentsOf: p.rows); lastPage[name] = p.page
            case "worst_sources":
                let p = try await apiClient.api.maintenanceList(name, hours: hours, offset: offset, of: RepairSourceStat.self)
                moreWorst.append(contentsOf: p.rows); lastPage[name] = p.page
            default:
                let p = try await apiClient.api.maintenanceList(name, hours: hours, offset: offset, of: RepairRow.self)
                moreRepairs[name, default: []].append(contentsOf: p.rows); lastPage[name] = p.page
            }
        } catch {
            actionError = "Loading more \(name) failed: \(error.localizedDescription)"
        }
    }

    @ViewBuilder private func footer(_ d: MaintenanceDigest) -> some View {
        VStack(alignment: .leading, spacing: 2) {
            Text("Auto-repair runs only while the worker (LLM) is enabled on the host. Approving a fix writes a live runtime URL override; rejecting resolves the anomaly so the worker stops re-deriving it.")
            if let h = d.concurrency?.heavy?.limit, let m = d.concurrency?.mid?.limit {
                Text("Configured LLM concurrency — heavy \(h), mid \(m) (the C runtime reports no live in-flight gauge).")
            }
        }
        .font(.caption2)
        .foregroundStyle(theme.textMuted)
        .padding(.top, Space.sm)
    }

    // MARK: Data + actions

    private func load() async {
        loading = true; defer { loading = false }
        errorMessage = nil
        do {
            digest = try await apiClient.api.maintenanceDigest(hours: window.rawValue)
            moreRepairs = [:]; moreOverrides = []; moreWorst = []; lastPage = [:]
        }
        catch { if digest == nil { errorMessage = error.localizedDescription } }
    }

    /// The revert handler for a row that can be reverted, else nil. A
    /// function rather than `cond ? { await … } : nil` inline: that ternary
    /// inside a @ViewBuilder made Xcode 26.6's type checker fail with "failed to
    /// produce diagnostic" (CI, 2026-11-14).
    private func revertAction(_ r: RepairRow) -> (() async -> Void)? {
        guard r.isRevertable else { return nil }
        return { await revert(r) }
    }

    private func revert(_ r: RepairRow) async {
        busyRepairs.insert(r.id); defer { busyRepairs.remove(r.id) }
        actionError = nil
        do {
            try await apiClient.api.revertRepair(r.id)
            Haptics.tap(.medium)
            await load()
        } catch { actionError = "Revert failed: \(error.localizedDescription)"; Haptics.error() }
    }

    private func approve(_ r: RepairRow) async {
        busyRepairs.insert(r.id); defer { busyRepairs.remove(r.id) }
        actionError = nil
        do {
            try await apiClient.api.approveRepair(r.id)
            Haptics.success()
            await load()
        } catch { actionError = "Approve failed: \(error.localizedDescription)"; Haptics.error() }
    }

    private func reject(_ r: RepairRow) async {
        busyRepairs.insert(r.id); defer { busyRepairs.remove(r.id) }
        actionError = nil
        do {
            try await apiClient.api.rejectRepair(r.id)
            Haptics.tap(.medium)
            await load()
        } catch { actionError = "Reject failed: \(error.localizedDescription)"; Haptics.error() }
    }

    private func clearQuarantine(_ id: String) async {
        busySources.insert(id); defer { busySources.remove(id) }
        actionError = nil
        do {
            try await apiClient.api.unquarantineSource(id)
            Haptics.success()
            await load()
        } catch { actionError = "Clear failed: \(error.localizedDescription)"; Haptics.error() }
    }
}

// MARK: - Repair card (shared with SourcePipelineView)

/// One repair attempt with optional inline Approve/Reject. Approve carries a
/// confirmation because it rewrites a live fetch URL.
struct RepairCard: View {
    let row: RepairRow
    let theme: ThemePalette
    let busy: Bool
    let onApprove: (() async -> Void)?
    let onReject: (() async -> Void)?
    /// DELETE /api/admin/repairs/:id — only offered for an applied url_swap
    /// (`isRevertable`), behind a confirmation, because it changes where the
    /// collector fetches from again.
    var onRevert: (() async -> Void)? = nil
    @State private var confirmApprove = false
    @State private var confirmRevert = false

    var body: some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            HStack(spacing: Space.sm) {
                RepairUI.statusBadge(row.status, theme: theme)
                if let a = row.action {
                    Text(a).font(.caption2.weight(.medium))
                        .foregroundStyle(theme.textMuted)
                }
                Spacer()
                if let c = row.createdAt {
                    Text(RepairUI.shortTime(c)).font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
            }
            Text(row.sourceId).font(Typography.display(12, weight: .semibold))
                .foregroundStyle(theme.text)
            if let cls = row.triageClass {
                Text("class: \(cls)").font(.caption2).foregroundStyle(theme.textMuted)
            }
            if let swap = row.proposedSwap {
                RepairUI.urlDiff(old: swap.oldURL, new: swap.newURL, theme: theme)
                if swap.runtimeOverride == false {
                    Label("old_url isn't matchable by a runtime override — applying records the swap but may not rewrite live traffic.",
                          systemImage: "exclamationmark.triangle")
                        .font(.caption2).foregroundStyle(theme.warning)
                }
            }
            if let pr = row.prURL, let u = URL(string: pr) {
                Link(destination: u) {
                    Label("Open PR", systemImage: "arrow.up.right.square").font(.caption2)
                }.tint(theme.accent)
            }
            if row.isApprovable, onApprove != nil || onReject != nil {
                HStack(spacing: Space.sm) {
                    if onApprove != nil {
                        Button {
                            confirmApprove = true
                        } label: {
                            Label("Approve", systemImage: "checkmark.circle.fill")
                                .font(.caption.weight(.semibold))
                        }
                        .buttonStyle(.borderedProminent).tint(theme.success)
                        .disabled(busy)
                    }
                    if let onReject {
                        Button(role: .destructive) {
                            Task { await onReject() }
                        } label: {
                            Label("Reject", systemImage: "xmark.circle").font(.caption.weight(.semibold))
                        }
                        .buttonStyle(.bordered).tint(theme.danger)
                        .disabled(busy)
                    }
                    if busy { ProgressView().controlSize(.small) }
                }
                .confirmationDialog("Apply this fix?", isPresented: $confirmApprove, titleVisibility: .visible) {
                    Button("Approve & apply") { Task { await onApprove?() } }
                    Button("Cancel", role: .cancel) {}
                } message: {
                    Text("Writes a live runtime URL override for \(row.sourceId) and marks the repair merged.")
                }
            }
            if row.isRevertable, onRevert != nil {
                HStack(spacing: Space.sm) {
                    Button(role: .destructive) {
                        confirmRevert = true
                    } label: {
                        Label("Revert", systemImage: "arrow.uturn.backward.circle").font(.caption.weight(.semibold))
                    }
                    .buttonStyle(.bordered).tint(theme.danger)
                    .disabled(busy)
                    if busy { ProgressView().controlSize(.small) }
                }
                .confirmationDialog("Revert this applied fix?", isPresented: $confirmRevert, titleVisibility: .visible) {
                    Button("Revert", role: .destructive) { Task { await onRevert?() } }
                    Button("Cancel", role: .cancel) {}
                } message: {
                    Text("Removes the runtime URL override for \(row.sourceId), so it fetches its original URL again, and returns the repair to verified. The revert is audited.")
                }
            }
        }
        .padding(Space.md)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
        .overlay(RoundedRectangle(cornerRadius: Radius.md)
            .stroke(theme.textMuted.opacity(0.12), lineWidth: Stroke.hairline))
    }
}

// MARK: - Quarantine card

struct QuarantineCard: View {
    let row: QuarantineRow
    let theme: ThemePalette
    let busy: Bool
    let onClear: () async -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            HStack {
                Text(row.name ?? row.sourceId).font(Typography.display(12, weight: .semibold))
                    .foregroundStyle(theme.text)
                Spacer()
                // nil = not stated; it is not reported as EXPIRED.
                Text(row.active.map { $0 ? "ACTIVE" : "EXPIRED" } ?? "STATE NOT STATED")
                    .font(.caption2.weight(.bold))
                    .foregroundStyle((row.active ?? false) ? theme.danger : theme.textMuted)
            }
            if row.name != nil {
                Text(row.sourceId).font(.caption2).foregroundStyle(theme.textMuted)
            }
            if let reason = row.reason {
                Text(reason).font(.caption).foregroundStyle(theme.textMuted)
            }
            HStack(spacing: Space.lg) {
                if let until = row.until {
                    Text("until \(RepairUI.shortTime(until))").font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
                Spacer()
                NavigationLink { SourcePipelineView(sourceId: row.sourceId) } label: {
                    Text("Pipeline").font(.caption2)
                }.tint(theme.accent)
                Button {
                    Task { await onClear() }
                } label: {
                    if busy { ProgressView().controlSize(.small) }
                    else { Label("Clear", systemImage: "lock.open").font(.caption.weight(.semibold)) }
                }
                .buttonStyle(.bordered).tint(theme.accent).disabled(busy)
            }
        }
        .padding(Space.md)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
        .overlay(RoundedRectangle(cornerRadius: Radius.md)
            .stroke(theme.danger.opacity((row.active ?? false) ? 0.3 : 0.0), lineWidth: Stroke.hairline))
    }
}

// MARK: - Shared visual helpers

enum RepairUI {
    static func sectionHeader(_ title: String, count: Int? = nil, theme: ThemePalette) -> some View {
        HStack {
            Text(title.uppercased())
                .font(Typography.display(11, weight: .semibold)).tracking(1.1)
                .foregroundStyle(theme.textMuted)
            if let count { Text("\(count)").font(.caption2.monospacedDigit()).foregroundStyle(theme.textMuted) }
            Spacer()
        }
        .padding(.top, Space.sm)
    }

    static func statCard(_ label: String, _ value: Int?, color: Color, theme: ThemePalette) -> some View {
        VStack(spacing: 2) {
            Text(knownCount(value)).font(Typography.display(20, weight: .bold)).foregroundStyle(color)
            Text(label).font(.caption2).foregroundStyle(theme.textMuted)
                .lineLimit(1).minimumScaleFactor(0.7)
        }
        .frame(maxWidth: .infinity).padding(.vertical, Space.md)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
    }

    static func statusBadge(_ status: String, theme: ThemePalette) -> some View {
        let color: Color = {
            switch status {
            case "merged": return theme.success
            case "verified": return theme.warning
            case "rejected": return theme.textMuted
            case "needs_human": return theme.accentAlt
            case "error": return theme.danger
            default: return theme.textMuted
            }
        }()
        return Text(status.uppercased())
            .font(.caption2.weight(.bold))
            .padding(.horizontal, Space.sm).padding(.vertical, 2)
            .background(color.opacity(0.15), in: Capsule())
            .foregroundStyle(color)
    }

    static func verdictBadge(_ verdict: String, theme: ThemePalette) -> some View {
        Text(verdict.uppercased())
            .font(.caption2.weight(.bold))
            .padding(.horizontal, Space.sm).padding(.vertical, 2)
            .background(theme.danger.opacity(0.13), in: Capsule())
            .foregroundStyle(theme.danger)
    }

    static func urlDiff(old: String?, new: String?, theme: ThemePalette) -> some View {
        VStack(alignment: .leading, spacing: 2) {
            if let old {
                Text("− \(old)").font(.caption2.monospaced())
                    .foregroundStyle(theme.danger).lineLimit(2)
            }
            if let new {
                Text("+ \(new)").font(.caption2.monospaced())
                    .foregroundStyle(theme.success).lineLimit(2)
            }
        }
        .padding(Space.sm)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(theme.surface, in: RoundedRectangle(cornerRadius: Radius.sm))
    }

    static func emptyRow(_ text: String, theme: ThemePalette) -> some View {
        Text(text).font(.caption).foregroundStyle(theme.textMuted)
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(.vertical, Space.sm)
    }

    static func banner(_ text: String, color: Color, theme: ThemePalette) -> some View {
        Text(text).font(.caption)
            .foregroundStyle(color)
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(Space.sm)
            .background(color.opacity(0.1), in: RoundedRectangle(cornerRadius: Radius.sm))
    }

    /// SQLite `datetime('now')` is "YYYY-MM-DD HH:MM:SS" (UTC). Show the
    /// MM-DD HH:MM tail; ISO strings get the same trim.
    ///
    /// `nonisolated`: a pure string transform touching no main-actor state, so
    /// it can be passed unapplied to `Optional.map` from a view body without
    /// crossing an isolation boundary.
    nonisolated static func shortTime(_ s: String) -> String {
        let t = s.replacingOccurrences(of: "T", with: " ")
        let parts = t.split(separator: " ")
        guard parts.count >= 2 else { return s }
        let date = parts[0].split(separator: "-")
        let time = parts[1].prefix(5)
        if date.count == 3 { return "\(date[1])-\(date[2]) \(time)" }
        return "\(parts[0]) \(time)"
    }
}
