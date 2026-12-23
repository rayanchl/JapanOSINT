import SwiftUI

/// The single home for every platform-operator-only surface. Every route here
/// sits behind the server's platform-operator gate; the `isPlatformAdmin`
/// check is presentation only (and the Console / sidebar row is gated the same
/// way). The landing is a dashboard: all categories as floating cards, live
/// system numbers, and compact Scheduler / Follow log digests. Selecting a
/// card pushes the real page for that category.
struct AdminPanel: View {
    @EnvironmentObject var auth: AuthSession
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var summary: StatusSummary?
    @State private var metrics: [String: Double] = [:]
    @State private var maintenance: MaintenanceDigest?
    @State private var models: LLMModelsListing?
    @State private var thresholds: [SimilarityThreshold]?
    @State private var recentFollow: FollowEnvelope?
    @State private var health: ServerHealthBody?
    @State private var healthReached = false
    @State private var loading = false
    @State private var loadErrors: [String] = []

    private var api: API { apiClient.api }

    private struct Category: Identifiable {
        let id: String
        let title: String
        let subtitle: String
        let icon: String
    }

    private static let categories: [Category] = [
        .init(id: "maintenance", title: "Maintenance", subtitle: "Self-healing pipeline & fixes", icon: "wrench.and.screwdriver.fill"),
        .init(id: "breach", title: "Breach corpus", subtitle: "Request, parse, ingest datasets", icon: "lock.trianglebadge.exclamationmark"),
        .init(id: "pagination", title: "Pagination", subtitle: "Survey paging & probe jobs", icon: "list.number"),
        .init(id: "models", title: "Models", subtitle: "Which model each llama pod runs", icon: "cpu"),
        .init(id: "thresholds", title: "Thresholds", subtitle: "Embedding cut-offs, tunable live", icon: "dial.medium"),
        .init(id: "ttls", title: "Cache TTLs", subtitle: "Per-source cache lifetime", icon: "timer"),
        .init(id: "station-merges", title: "Station merges", subtitle: "Review LLM-judged station pairs", icon: "tram.fill"),
        .init(id: "audit", title: "Audit log", subtitle: "Workspace and platform hash chains", icon: "scroll"),
        .init(id: "server", title: "Server", subtitle: "Status and technical capabilities", icon: "server.rack"),
        .init(id: "database", title: "Database", subtitle: "Browse collected tables", icon: "cylinder.split.1x2.fill"),
        .init(id: "scheduler", title: "Scheduler", subtitle: "Collection cadence", icon: "calendar.badge.clock"),
        .init(id: "source-scheduling", title: "Source scheduling", subtitle: "Interval and mode, on each source page", icon: "calendar.badge.plus"),
        .init(id: "follow", title: "Follow log", subtitle: "Live activity stream", icon: "waveform.path.ecg"),
        .init(id: "platform-keys", title: "Platform API keys", subtitle: "Server-wide default credentials", icon: "key.horizontal.fill"),
    ]

    var body: some View {
        Group {
            if auth.isPlatformAdmin {
                content
            } else {
                EmptyStateView(
                    title: "Operator access only",
                    message: "This panel is restricted to the platform operator account.",
                    systemImage: "lock.shield"
                )
            }
        }
        .navigationTitle("Admin")
        .themedScreenBackground(theme)
    }

    // MARK: - Dashboard

    private var content: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: Space.lg) {
                if !loadErrors.isEmpty { errorBanner }

                SectionHeader("Operator tools", count: Self.categories.count)
                LazyVGrid(columns: [GridItem(.adaptive(minimum: 150), spacing: Space.sm)],
                          spacing: Space.sm) {
                    ForEach(Self.categories) { category in
                        categoryCard(category)
                    }
                }

                SectionHeader("System overview")
                LazyVGrid(columns: [GridItem(.adaptive(minimum: 150), spacing: Space.sm)],
                          spacing: Space.sm) {
                    ForEach(overviewStats) { stat in
                        statCard(stat.label, value: stat.value, color: stat.color,
                                 icon: stat.icon, hint: stat.hint)
                    }
                }

                LazyVGrid(columns: [GridItem(.adaptive(minimum: 300), spacing: Space.md)],
                          spacing: Space.md) {
                    schedulerDigest
                    followDigest
                }
            }
            .padding(Space.lg)
            .frame(maxWidth: 940, alignment: .leading)
            .frame(maxWidth: .infinity, alignment: .top)
        }
        .refreshable { await load() }
        .task { await load() }
        .toolbar {
            ToolbarItem(placement: .compatPrimary) {
                Button { Task { await load() } } label: {
                    Image(systemName: "arrow.clockwise")
                }
                .disabled(loading)
                .accessibilityLabel("Reload admin overview")
            }
        }
    }

    private var errorBanner: some View {
        VStack(alignment: .leading, spacing: 3) {
            Label("Some system numbers could not be loaded", systemImage: "exclamationmark.triangle.fill")
                .font(.caption.weight(.semibold))
                .foregroundStyle(theme.warning)
            Text(loadErrors.joined(separator: "\n"))
                .font(.caption2)
                .foregroundStyle(theme.text)
                .textSelection(.enabled)
        }
        .padding(Space.sm)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(theme.warning.opacity(0.12), in: RoundedRectangle(cornerRadius: Radius.sm))
    }

    // MARK: - Category cards

    private func categoryCard(_ category: Category) -> some View {
        NavigationLink {
            destination(for: category.id)
        } label: {
            VStack(alignment: .leading, spacing: Space.sm) {
                HStack(alignment: .top, spacing: Space.xs) {
                    Image(systemName: category.icon)
                        .font(.system(size: 15, weight: .semibold))
                        .foregroundStyle(theme.accent)
                        .frame(width: 34, height: 34)
                        .background(theme.accent.opacity(0.12),
                                    in: RoundedRectangle(cornerRadius: Radius.sm))
                        .accessibilityHidden(true)
                    Spacer(minLength: 0)
                    Image(systemName: "chevron.right")
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                        .accessibilityHidden(true)
                }
                VStack(alignment: .leading, spacing: 2) {
                    Text(category.title)
                        .font(.footnote.weight(.semibold))
                        .foregroundStyle(theme.text)
                        .lineLimit(1)
                        .minimumScaleFactor(0.75)
                    Text(category.subtitle)
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                        .lineLimit(2)
                        .multilineTextAlignment(.leading)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            .padding(Space.sm + 2)
            .frame(maxWidth: .infinity, minHeight: 98, alignment: .topLeading)
            .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
            .overlay(
                RoundedRectangle(cornerRadius: Radius.md)
                    .strokeBorder(theme.textMuted.opacity(0.16), lineWidth: Stroke.hairline)
            )
            .shadow(color: .black.opacity(0.12), radius: 5, x: 0, y: 2)
        }
        .buttonStyle(.plain)
        .compatHoverHighlight(cornerRadius: Radius.md)
    }

    @ViewBuilder
    private func destination(for id: String) -> some View {
        switch id {
        case "maintenance":      RepairWorkerView()
        case "breach":           BreachCorpusView()
        case "pagination":       AdminPaginationView()
        case "models":           ModelPickerView()
        case "thresholds":       SimilarityThresholdsView()
        case "ttls":             CollectorTtlsView()
        case "station-merges":   StationMergesView()
        case "audit":            AdminAuditLogView()
        case "server":           AdminServerView()
        case "database":         DatabaseTab()
        case "scheduler":        SchedulerTab()
        case "source-scheduling": SourceDashboardTab()
        case "follow":           FollowLogTab()
        case "platform-keys":    ApiKeysView(scope: .platform)
        default:                 EmptyView()
        }
    }

    // MARK: - System overview

    private struct OverviewStat: Identifiable {
        let id: String
        let label: String
        let value: String?
        let color: Color
        let icon: String
        let hint: String?
    }

    private var overviewStats: [OverviewStat] {
        let s = summary
        let activeModels = models?.roles.filter { ($0.active?.isEmpty == false) }.count
        let roleCount = models?.roles.count
        let autoFixed = maintenance?.totals?.merged
        let needsHuman = maintenance?.totals?.needsHuman
        let awaiting = awaitingCount
        let thresholdCount = thresholds?.count
        let uncalibrated = thresholds?.filter { $0.calibration == "uncalibrated-for-bge-m3" }.count
        return [
            OverviewStat(id: "fleet", label: "Fleet online",
                         value: s.flatMap { $0.online }.map { String($0) },
                         color: theme.success, icon: "checkmark.circle.fill",
                         hint: s.map { "\(fmt($0.total)) total · \(fmt($0.degraded)) degraded · \(fmt($0.offline)) offline" }),
            OverviewStat(id: "scheduled", label: "Scheduled sources",
                         value: metricInt("japanosint_sources_scheduled").map { $0.formatted() },
                         color: theme.accent, icon: "calendar.badge.clock",
                         hint: metrics.isEmpty ? nil : "\(fmt(metricInt("japanosint_sources_pivots"))) pivots · \(fmt(metricInt("japanosint_sources_pods"))) pods"),
            OverviewStat(id: "runs", label: "Runs · last hour",
                         value: metricInt("japanosint_collector_runs_1h").map { $0.formatted() },
                         color: (metricInt("japanosint_collector_failures_1h") ?? 0) > 0 ? theme.danger : theme.text,
                         icon: "bolt.circle.fill",
                         hint: metrics.isEmpty ? nil : "\(fmt(metricInt("japanosint_collector_failures_1h"))) failed · \(fmt(metricInt("japanosint_sources_registered"))) registered"),
            OverviewStat(id: "maintenance", label: "Auto-fixed · 24h",
                         value: autoFixed.map { $0.formatted() },
                         color: theme.success, icon: "wrench.and.screwdriver.fill",
                         hint: maintenance == nil ? nil : "\(fmt(awaiting)) awaiting · \(fmt(needsHuman)) needs human"),
            OverviewStat(id: "models", label: "Models running",
                         value: activeModels.map { String($0) },
                         color: (roleCount ?? 0) > 0 && activeModels == roleCount ? theme.success : theme.accent,
                         icon: "cpu",
                         hint: roleCount.map { "of \($0) role\($0 == 1 ? "" : "s")\(models?.switchState?.state == "switching" ? " · switching…" : "")" }),
            OverviewStat(id: "thresholds", label: "Thresholds",
                         value: thresholdCount.map { String($0) },
                         color: (uncalibrated ?? 0) > 0 ? theme.warning : theme.success,
                         icon: "dial.medium",
                         hint: thresholds == nil ? nil : ((uncalibrated ?? 0) > 0
                            ? "\(uncalibrated ?? 0) without bge-m3 positive labels"
                            : "all positively calibrated")),
            OverviewStat(id: "health", label: "Server health",
                         value: health?.status?.uppercased(),
                         color: health != nil ? theme.success : (healthReached ? theme.danger : theme.textMuted),
                         icon: "waveform.path.ecg",
                         hint: health.flatMap { $0.timestamp }.map { "replied \(utcStamp(iso: $0, format: "MM-dd HH:mm"))" }
                            ?? (healthReached ? "health check failed" : nil)),
        ]
    }

    private func statCard(_ label: String, value: String?, color: Color, icon: String, hint: String? = nil) -> some View {
        let text = value ?? "—"
        return VStack(alignment: .leading, spacing: 2) {
            HStack(spacing: 4) {
                Image(systemName: icon)
                    .font(.caption2)
                    .foregroundStyle(color)
                    .accessibilityHidden(true)
                Text(label)
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .lineLimit(1)
            }
            Text(text)
                .font(Typography.display(18, weight: .semibold))
                .foregroundStyle(text == "—" ? theme.textMuted : color)
                .lineLimit(1)
                .minimumScaleFactor(0.7)
            if let hint {
                Text(hint)
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .lineLimit(2)
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
        .padding(10)
        .frame(maxWidth: .infinity, minHeight: 74, alignment: .topLeading)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
        .overlay(
            RoundedRectangle(cornerRadius: Radius.md)
                .strokeBorder(theme.textMuted.opacity(0.16), lineWidth: Stroke.hairline)
        )
    }

    // MARK: - Scheduler digest

    private var schedulerDigest: some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            HStack(alignment: .top) {
                HStack(spacing: Space.sm) {
                    Image(systemName: "calendar.badge.clock")
                        .font(.system(size: 14, weight: .semibold))
                        .foregroundStyle(theme.accent)
                        .frame(width: 30, height: 30)
                        .background(theme.accent.opacity(0.12),
                                    in: RoundedRectangle(cornerRadius: Radius.sm))
                        .accessibilityHidden(true)
                    VStack(alignment: .leading, spacing: 1) {
                        Text("Scheduler")
                            .font(.subheadline.weight(.semibold))
                            .foregroundStyle(theme.text)
                        Text("Collection cadence")
                            .font(.caption2)
                            .foregroundStyle(theme.textMuted)
                    }
                }
                Spacer(minLength: 0)
                NavigationLink {
                    SchedulerTab()
                } label: {
                    HStack(spacing: 4) {
                        Text("Open")
                        Image(systemName: "arrow.right")
                            .accessibilityHidden(true)
                    }
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(theme.accent)
                }
                .buttonStyle(.plain)
            }

            if let s = summary {
                HStack(spacing: Space.xs) {
                    miniStat("Online", s.online, theme.success)
                    miniStat("Degraded", s.degraded, theme.warning)
                    miniStat("Offline", s.offline, theme.danger)
                    miniStat("Pending", s.pending, theme.textMuted)
                }
                progressBar(online: s.online, degraded: s.degraded,
                            offline: s.offline, pending: s.pending, total: s.total)
                Text("\(fmt(s.total)) sources tracked · \(fmt(s.schedBackedOff)) backed off · \(fmt(s.schedQuarantined)) quarantined")
                    .font(.system(.caption2, design: .monospaced))
                    .foregroundStyle(theme.textMuted)
                if !metrics.isEmpty {
                    Text("\(fmt(metricInt("japanosint_sources_scheduled"))) scheduled · \(fmt(metricInt("japanosint_sources_pivots"))) pivots · \(fmt(metricInt("japanosint_sources_pods"))) pods")
                        .font(.system(.caption2, design: .monospaced))
                        .foregroundStyle(theme.textMuted)
                }
            } else if loading {
                ProgressView().frame(maxWidth: .infinity, alignment: .center).padding(.vertical, Space.md)
            } else {
                Text("Scheduler health unavailable.")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
            }
        }
        .padding(Space.md)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
        .overlay(
            RoundedRectangle(cornerRadius: Radius.md)
                .strokeBorder(theme.textMuted.opacity(0.16), lineWidth: Stroke.hairline)
        )
    }

    private func miniStat(_ label: String, _ value: Int?, _ color: Color) -> some View {
        VStack(alignment: .leading, spacing: 2) {
            Text(label.uppercased())
                .font(.caption2.weight(.semibold))
                .foregroundStyle(theme.textMuted)
                .lineLimit(1)
                .minimumScaleFactor(0.7)
            Text(fmt(value))
                .font(Typography.display(15, weight: .semibold))
                .foregroundStyle(value == nil ? theme.textMuted : color)
                .lineLimit(1)
                .minimumScaleFactor(0.7)
        }
        .padding(6)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(theme.surface, in: RoundedRectangle(cornerRadius: Radius.sm))
    }

    private func progressBar(online: Int?, degraded: Int?, offline: Int?, pending: Int?, total: Int?) -> some View {
        let t = max(total ?? 0, (online ?? 0) + (degraded ?? 0) + (offline ?? 0) + (pending ?? 0))
        func frac(_ v: Int?) -> CGFloat {
            guard t > 0, let v, v > 0 else { return 0 }
            return CGFloat(min(v, t)) / CGFloat(t)
        }
        return GeometryReader { geo in
            HStack(spacing: 0) {
                Rectangle().fill(theme.success).frame(width: geo.size.width * frac(online))
                Rectangle().fill(theme.warning).frame(width: geo.size.width * frac(degraded))
                Rectangle().fill(theme.danger).frame(width: geo.size.width * frac(offline))
                Rectangle().fill(theme.textMuted.opacity(0.55)).frame(width: geo.size.width * frac(pending))
            }
        }
        .frame(height: 8)
        .background(theme.surface, in: Capsule())
        .clipShape(Capsule())
    }

    // MARK: - Follow log digest

    private var followDigest: some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            HStack(alignment: .top) {
                HStack(spacing: Space.sm) {
                    Image(systemName: "waveform.path.ecg")
                        .font(.system(size: 14, weight: .semibold))
                        .foregroundStyle(theme.accent)
                        .frame(width: 30, height: 30)
                        .background(theme.accent.opacity(0.12),
                                    in: RoundedRectangle(cornerRadius: Radius.sm))
                        .accessibilityHidden(true)
                    VStack(alignment: .leading, spacing: 1) {
                        Text("Follow log")
                            .font(.subheadline.weight(.semibold))
                            .foregroundStyle(theme.text)
                        Text("Live activity stream")
                            .font(.caption2)
                            .foregroundStyle(theme.textMuted)
                    }
                }
                Spacer(minLength: 0)
                NavigationLink {
                    FollowLogTab()
                } label: {
                    HStack(spacing: 4) {
                        Text("Open")
                        Image(systemName: "arrow.right")
                            .accessibilityHidden(true)
                    }
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(theme.accent)
                }
                .buttonStyle(.plain)
            }

            if let env = recentFollow {
                let events = env.events
                let okCount = events.filter { ev in
                    ev.error == nil && (ev.run_status == nil || ev.run_status == "ok")
                }.count
                let errCount = events.count - okCount
                let recTotal = events.reduce(0) { $0 + ($1.record_count ?? 0) }
                if events.isEmpty {
                    Text("No collector runs recorded yet.")
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                } else {
                    HStack(spacing: Space.sm) {
                        Text("\(okCount) ok")
                            .foregroundStyle(theme.success)
                        Text("\(errCount) error\(errCount == 1 ? "" : "s")")
                            .foregroundStyle(errCount > 0 ? theme.danger : theme.textMuted)
                        Text("\(recTotal.formatted()) records")
                            .foregroundStyle(theme.textMuted)
                        Spacer(minLength: 0)
                        Text("latest \(events.count) run\(events.count == 1 ? "" : "s")\(env.has_more == true ? " · older exist" : "")")
                            .foregroundStyle(theme.textMuted)
                    }
                    .font(.system(.caption2, design: .monospaced))
                    .lineLimit(1)
                    .minimumScaleFactor(0.75)

                    VStack(spacing: 0) {
                        ForEach(events) { ev in
                            followRow(ev)
                            if ev.id != events.last?.id {
                                Divider().overlay(theme.textMuted.opacity(0.2))
                            }
                        }
                    }
                }
            } else if loading {
                ProgressView().frame(maxWidth: .infinity, alignment: .center).padding(.vertical, Space.md)
            } else {
                Text("Recent collector runs unavailable.")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
            }
        }
        .padding(Space.md)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
        .overlay(
            RoundedRectangle(cornerRadius: Radius.md)
                .strokeBorder(theme.textMuted.opacity(0.16), lineWidth: Stroke.hairline)
        )
    }

    private func followRow(_ ev: FollowEvent) -> some View {
        let failed = ev.error != nil || (ev.run_status != nil && ev.run_status != "ok")
        return VStack(alignment: .leading, spacing: 1) {
            HStack(alignment: .firstTextBaseline, spacing: 6) {
                Circle()
                    .fill(failed ? theme.danger : theme.success)
                    .frame(width: 6, height: 6)
                    .accessibilityHidden(true)
                Text(ev.collector ?? "collector")
                    .font(.system(.caption2, design: .monospaced))
                    .foregroundStyle(theme.text)
                    .lineLimit(1)
                Spacer(minLength: 0)
                Text("\(ev.record_count ?? 0) rec")
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(theme.textMuted)
                Text(relativeTime(ev.timestamp))
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
            }
            if let err = ev.error, !err.isEmpty {
                Text(err)
                    .font(.caption2)
                    .foregroundStyle(theme.danger)
                    .lineLimit(1)
                    .padding(.leading, 12)
            }
        }
        .padding(.vertical, 4)
    }

    // MARK: - Data

    private var awaitingCount: Int? {
        guard let m = maintenance else { return nil }
        let a = m.pages["awaiting_apply"]?.total
        let b = m.pages["awaiting_pr"]?.total
        if let a, let b { return a + b }
        if let a { return a }
        if let b { return b }
        return m.awaitingReview?.all.count
    }

    private func metricInt(_ key: String) -> Int? {
        metrics[key].map { Int($0.rounded()) }
    }

    private func fmt(_ v: Int?) -> String {
        v.map { $0.formatted() } ?? "—"
    }

    private func load() async {
        loading = true
        defer { loading = false }
        var errors: [String] = []

        do { summary = try await api.statusSummary().summary }
        catch { errors.append("Fleet summary: \(error.localizedDescription)") }

        do { metrics = try await api.metrics() }
        catch { errors.append("Collector metrics: \(error.localizedDescription)") }

        do { maintenance = try await api.maintenanceDigest(hours: 24) }
        catch { errors.append("Maintenance digest: \(error.localizedDescription)") }

        do { models = try await api.llmModels() }
        catch { errors.append("Models: \(error.localizedDescription)") }

        do { thresholds = try await api.similarityThresholds().data }
        catch { errors.append("Thresholds: \(error.localizedDescription)") }

        do { recentFollow = try await api.recentFollow(limit: 6) }
        catch { errors.append("Follow log: \(error.localizedDescription)") }

        do {
            health = try await api.healthBody()
            healthReached = true
        } catch {
            health = nil
            healthReached = true
            errors.append("Server health: \(error.localizedDescription)")
        }

        loadErrors = errors
    }
}
