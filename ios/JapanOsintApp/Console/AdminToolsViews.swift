import SwiftUI

// Admin panel tools that had no native iOS screen before the dashboard
// restructure: the pagination survey, the audit log / chain verification and
// the server status + formatted capability cards. Each route is gated to the
// platform operator on the server; `isPlatformAdmin` below is presentation
// only, matching the rest of the admin views.

// MARK: - Pagination survey

struct AdminPaginationView: View {
    @EnvironmentObject var auth: AuthSession
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var jobs: [PaginationJob] = []
    @State private var candidatesNow: Int?
    @State private var loading = false
    @State private var loaded = false
    @State private var errorText: String?
    @State private var limitText = ""
    @State private var busy = false
    @State private var actionError: String?
    @State private var notice: String?
    @State private var confirmAll = false
    @State private var cancelling: String?

    private let forbiddenHint = "The server refused this account (platform-operator allowlist)"
    private var api: API { apiClient.api }
    private var hasRunning: Bool { jobs.contains { $0.isRunning } }

    var body: some View {
        Group {
            if auth.isPlatformAdmin { content } else {
                EmptyStateView(
                    title: "Operator access only",
                    message: "The pagination survey is restricted to the platform operator account.",
                    systemImage: "lock.shield"
                )
            }
        }
        .navigationTitle("Pagination")
        .compatInlineTitle()
        .themedScreenBackground(theme)
        .task { await load() }
        .task(id: hasRunning) {
            guard hasRunning else { return }
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: 3_000_000_000)
                if Task.isCancelled { break }
                await load(quiet: true)
            }
        }
        .confirmationDialog(
            "Probe every candidate source?",
            isPresented: $confirmAll,
            titleVisibility: .visible
        ) {
            Button("Probe all", role: .destructive) { Task { await start(limit: nil) } }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("No limit given: this probes EVERY candidate (\(candidatesNow.map { "\($0.formatted()) now" } ?? "thousands of sources")), two outbound requests each, for minutes. Nothing is rewritten; proven sources appear under Maintenance › Awaiting review.")
        }
    }

    private var content: some View {
        List {
            Section {
                Text("Thousands of registered sources declare a page size and no offset, so the page walker fetches page 1 and stops. This job measures page 1 against page 2 for each candidate instead of guessing; sources proven to paginate become url_swap repairs for the Maintenance approval flow — it never changes a URL by itself.")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                TextField("Limit (blank = all candidates)", text: $limitText)
                    .font(.system(.body, design: .monospaced))
                    .autocorrectionDisabled()
                    #if os(iOS)
                    .keyboardType(.numberPad)
                    #endif
                    .onChange(of: limitText) { _, new in
                        let digits = String(new.filter { $0.isNumber })
                        if digits != new { limitText = digits }
                    }
                HStack {
                    Text(candidatesNow.map { "\($0.formatted()) candidates now" } ?? "candidates not loaded")
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                    Spacer()
                    if hasRunning {
                        Text("A probe is already running.")
                            .font(.caption2)
                            .foregroundStyle(theme.accent)
                    }
                }
                Button {
                    let n = Int(limitText.trimmingCharacters(in: .whitespaces)) ?? 0
                    if n > 0 { Task { await start(limit: n) } }
                    else { confirmAll = true }
                } label: {
                    HStack(spacing: 6) {
                        if busy { ProgressView().controlSize(.small) }
                        Text("Start probe")
                    }
                }
                .disabled(busy || hasRunning)
                if let notice {
                    Text(notice).font(.caption2).foregroundStyle(theme.success).textSelection(.enabled)
                }
                if let actionError {
                    Text(actionError).font(.caption).foregroundStyle(theme.danger).textSelection(.enabled)
                }
            } header: {
                Text("Pagination survey")
            }

            Section {
                if loading && !loaded {
                    ProgressView().frame(maxWidth: .infinity)
                }
                if let errorText {
                    Text(errorText).font(.caption).foregroundStyle(theme.danger).textSelection(.enabled)
                }
                if loaded && errorText == nil && jobs.isEmpty {
                    Text("No probe jobs (in-memory on the server; the list resets on restart).")
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                }
                ForEach(jobs) { job in
                    jobRow(job)
                }
            } header: {
                HStack {
                    Text("Jobs · \(jobs.count)")
                    Spacer()
                    Button { Task { await load(quiet: true) } } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    .disabled(loading)
                    .accessibilityLabel("Reload probe jobs")
                }
            }
        }
        .refreshable { await load() }
    }

    private func jobRow(_ j: PaginationJob) -> some View {
        VStack(alignment: .leading, spacing: 5) {
            HStack(spacing: Space.sm) {
                Pill(text: j.state, tone: jobTone(j.state), icon: j.isRunning ? "arrow.triangle.2.circlepath" : nil)
                Text(String(j.jobId.prefix(8)))
                    .font(.system(.caption2, design: .monospaced))
                    .foregroundStyle(theme.textMuted)
                Spacer()
                Text(elapsed(j))
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(theme.textMuted)
                if j.isRunning {
                    Button("Cancel") { Task { await cancel(j.jobId) } }
                        .buttonStyle(.bordered)
                        .controlSize(.small)
                        .disabled(cancelling != nil)
                }
            }
            Text("\(fmt(j.probed)) / \(fmt(j.candidates)) probed · \(fmt(j.paginates)) paginate · \(fmt(j.ignoresOffset)) ignore offset · \(fmt(j.alreadyComplete)) already complete · \(fmt(j.errors)) errors")
                .font(.caption2.monospacedDigit())
                .foregroundStyle(theme.textMuted)
            if let candidates = j.candidates, candidates > 0 {
                ProgressView(value: fraction(j)).tint(theme.accent)
            }
            if let msg = j.message, !msg.isEmpty {
                Text(msg).font(.caption2).foregroundStyle(theme.textMuted).textSelection(.enabled)
            }
        }
        .padding(.vertical, 2)
    }

    private func jobTone(_ state: String) -> Pill.Tone {
        switch state {
        case "running", "started", "queued": return .accent
        case "done": return .success
        case "error": return .danger
        default: return .neutral
        }
    }

    private func elapsed(_ j: PaginationJob) -> String {
        let end = j.endedAt ?? Date().timeIntervalSince1970
        let secs = max(0, Int(end - (j.startedAt ?? end)))
        return secs >= 60 ? "\(secs / 60)m \(secs % 60)s" : "\(secs)s"
    }

    private func fraction(_ j: PaginationJob) -> Double {
        guard let c = j.candidates, c > 0 else { return 0 }
        return min(1, Double(j.probed ?? 0) / Double(c))
    }

    private func fmt(_ v: Int?) -> String { v.map { $0.formatted() } ?? "—" }

    private func load(quiet: Bool = false) async {
        if !quiet { loading = true }
        defer { if !quiet { loading = false } }
        do {
            let env = try await api.paginationJobs()
            jobs = env.data
            candidatesNow = env.candidatesNow
            errorText = nil
        } catch {
            errorText = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
        }
        loaded = true
    }

    private func start(limit: Int?) async {
        busy = true
        actionError = nil
        notice = nil
        defer { busy = false }
        do {
            let r = try await api.startPaginationProbe(limit: limit)
            let id = r.jobId.map { String($0.prefix(8)) } ?? ""
            let candidates = r.candidates.map { $0.formatted() } ?? "?"
            notice = "Probe \(id) started over \(candidates) candidates" + (r.note.map { " — \($0)" } ?? "")
            await load(quiet: true)
        } catch {
            actionError = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
        }
    }

    private func cancel(_ id: String) async {
        cancelling = id
        actionError = nil
        defer { cancelling = nil }
        do {
            _ = try await api.cancelPaginationJob(id)
            notice = "Probe \(String(id.prefix(8))): cancelling"
            await load(quiet: true)
        } catch {
            actionError = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
        }
    }
}

// MARK: - Audit log

struct AdminAuditLogView: View {
    @EnvironmentObject var auth: AuthSession
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    private static let pageSize = 100
    private let forbiddenHint = "The server refused this account (the audit log requires workspace owner/admin or platform operator)"

    @State private var scope = "workspace"
    @State private var rows: [AuditEntry] = []
    @State private var loading = false
    @State private var loadingMore = false
    @State private var loaded = false
    @State private var hasMore = false
    @State private var errorText: String?
    @State private var moreError: String?
    @State private var verifying = false
    @State private var verifyResult: AuditVerify?
    @State private var verifyError: String?

    private var api: API { apiClient.api }

    var body: some View {
        Group {
            if auth.isPlatformAdmin { content } else {
                EmptyStateView(
                    title: "Operator access only",
                    message: "The audit log is restricted to the platform operator account.",
                    systemImage: "lock.shield"
                )
            }
        }
        .navigationTitle("Audit log")
        .compatInlineTitle()
        .themedScreenBackground(theme)
        .task { await load(reset: true) }
    }

    private var content: some View {
        List {
            Section {
                Picker("Chain", selection: $scope) {
                    Text("This workspace").tag("workspace")
                    Text("Platform (operators)").tag("platform")
                }
                .pickerStyle(.segmented)
                .onChange(of: scope) { _, _ in
                    rows = []
                    hasMore = false
                    loaded = false
                    verifyResult = nil
                    verifyError = nil
                    Task { await load(reset: true) }
                }
                Text(scope == "platform"
                     ? "Operator actions recorded under the platform chain. Platform operators only."
                     : "The active workspace's own chain.")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
            } header: {
                Text("Audit chain")
            }

            Section {
                Button {
                    Task { await verifyChain() }
                } label: {
                    HStack(spacing: 6) {
                        if verifying { ProgressView().controlSize(.small) }
                        Text(verifying ? "Verifying…" : "Verify the whole chain")
                    }
                }
                .disabled(verifying)
                Text("Re-hashes every audit row of \(scope == "platform" ? "the platform chain" : "this workspace") in order. Rows written without a hash cannot be verified and are counted, not skipped.")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                if let v = verifyResult { verifySummary(v) }
                if let verifyError {
                    Text(verifyError).font(.caption).foregroundStyle(theme.danger).textSelection(.enabled)
                }
            } header: {
                Text("Chain verification")
            }

            Section {
                if loading && !loaded {
                    ProgressView().frame(maxWidth: .infinity)
                }
                if let errorText {
                    Text(errorText).font(.caption).foregroundStyle(theme.danger).textSelection(.enabled)
                }
                if loaded && errorText == nil && rows.isEmpty {
                    Text(scope == "platform"
                         ? "No audit events recorded in the platform chain."
                         : "No audit events recorded for this workspace.")
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                }
                ForEach(rows) { row in
                    auditRow(row)
                }
                if hasMore {
                    Button {
                        Task { await load(reset: false) }
                    } label: {
                        HStack(spacing: 6) {
                            if loadingMore { ProgressView().controlSize(.small) }
                            Text(loadingMore ? "Loading…" : "Load more")
                        }
                    }
                    .disabled(loadingMore)
                    Text("The last page was full, so more may exist (the server reports no total).")
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                }
                if let moreError {
                    Text(moreError).font(.caption2).foregroundStyle(theme.danger).textSelection(.enabled)
                }
            } header: {
                HStack {
                    Text("Audit events · \(rows.count)")
                    Spacer()
                    Button { Task { await load(reset: true) } } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    .disabled(loading)
                    .accessibilityLabel("Reload audit events")
                }
            }
        }
        .refreshable { await load(reset: true) }
    }

    private func auditRow(_ row: AuditEntry) -> some View {
        let meta = [row.userId, row.ip].compactMap { $0 }.filter { !$0.isEmpty }.joined(separator: " · ")
        return VStack(alignment: .leading, spacing: 3) {
            HStack(spacing: Space.sm) {
                Text(row.action ?? "—")
                    .font(.system(.caption, design: .monospaced).weight(.semibold))
                    .foregroundStyle(theme.text)
                    .lineLimit(1)
                Spacer(minLength: 0)
                if let seq = row.chainSeq {
                    Text("#\(seq)")
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
            }
            if let target = row.target, !target.isEmpty {
                Text(target)
                    .font(.system(.caption2, design: .monospaced))
                    .foregroundStyle(theme.textMuted)
                    .lineLimit(2)
                    .textSelection(.enabled)
            }
            if !meta.isEmpty {
                Text(meta).font(.caption2).foregroundStyle(theme.textMuted).lineLimit(1)
            }
            HStack {
                Text(relativeTime(row.ts))
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                Spacer()
                Text(row.rowHash.map { String($0.prefix(10)) + "…" } ?? "unchained")
                    .font(.system(.caption2, design: .monospaced))
                    .foregroundStyle(theme.textMuted)
            }
        }
        .padding(.vertical, 2)
    }

    private func verifySummary(_ v: AuditVerify) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Text("Result").font(.caption).foregroundStyle(theme.text)
                Spacer()
                Pill(text: v.ok == true ? "chain intact" : "chain BROKEN",
                     tone: v.ok == true ? .success : .danger)
            }
            if let c = v.count { kvRow("Rows verified", c.formatted()) }
            if let b = v.brokenAt { kvRow("Broken at seq", String(b)) }
            if let r = v.reason, !r.isEmpty { kvRow("Reason", r) }
            kvRow("Unchained (not verifiable)", v.unchained.map { String($0) } ?? "not measured")
            if let k = v.keyed { kvRow("Keyed", k ? "yes" : "no") }
            if let note = v.integrityNote, !note.isEmpty {
                Text(note).font(.caption2).foregroundStyle(theme.textMuted)
                    .fixedSize(horizontal: false, vertical: true)
            }
            if let tip = v.tip, !tip.isEmpty {
                Text("Chain tip: \(tip)")
                    .font(.system(.caption2, design: .monospaced))
                    .foregroundStyle(theme.textMuted)
                    .textSelection(.enabled)
            }
        }
    }

    private func kvRow(_ label: String, _ value: String) -> some View {
        HStack(alignment: .top, spacing: Space.sm) {
            Text(label).font(.caption2).foregroundStyle(theme.textMuted)
            Spacer(minLength: Space.sm)
            Text(value)
                .font(.system(.caption2, design: .monospaced))
                .foregroundStyle(theme.text)
                .multilineTextAlignment(.trailing)
        }
    }

    private func load(reset: Bool) async {
        if reset { loading = true } else { loadingMore = true }
        defer {
            if reset { loading = false } else { loadingMore = false }
        }
        do {
            let env = try await api.auditList(scope: scope, limit: Self.pageSize,
                                              offset: reset ? 0 : rows.count)
            if reset {
                rows = env.data
            } else {
                let known = Set(rows.map(\.id))
                rows.append(contentsOf: env.data.filter { !known.contains($0.id) })
            }
            let count = env.page?.count ?? env.data.count
            hasMore = count >= Self.pageSize
            if reset { errorText = nil } else { moreError = nil }
        } catch {
            let msg = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
            if reset { errorText = msg } else { moreError = msg }
        }
        if reset { loaded = true }
    }

    private func verifyChain() async {
        verifying = true
        verifyError = nil
        verifyResult = nil
        defer { verifying = false }
        do {
            verifyResult = try await api.auditVerify(scope: scope)
        } catch {
            verifyError = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
        }
    }
}

// MARK: - Server status and formatted capabilities

struct AdminServerView: View {
    @EnvironmentObject var auth: AuthSession
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    private struct CapabilitySource: Identifiable {
        let id: String
        let title: String
        let path: String
    }

    private static let capabilitySources: [CapabilitySource] = [
        .init(id: "ffmpeg", title: "ffmpeg", path: "/api/admin/ffmpeg/capabilities"),
        .init(id: "media", title: "Media", path: "/api/media/capabilities"),
        .init(id: "stills", title: "Camera stills", path: "/api/camera-stills/capabilities"),
    ]

    private let forbiddenHint = "The server refused this account (platform-operator allowlist)"

    @State private var health: ServerHealthBody?
    @State private var healthError: String?
    @State private var summary: StatusSummary?
    @State private var metrics: [String: Double] = [:]
    @State private var models: LLMModelsListing?
    @State private var statusErrors: [String] = []
    @State private var capabilities: [String: [String: AdminJSON]] = [:]
    @State private var capabilityErrors: [String: String] = [:]
    @State private var loading = false

    private var api: API { apiClient.api }

    var body: some View {
        Group {
            if auth.isPlatformAdmin { content } else {
                EmptyStateView(
                    title: "Operator access only",
                    message: "Server status is restricted to the platform operator account.",
                    systemImage: "lock.shield"
                )
            }
        }
        .navigationTitle("Server")
        .compatInlineTitle()
        .themedScreenBackground(theme)
        .task { await load() }
    }

    private var content: some View {
        List {
            if let healthError {
                Section {
                    VStack(alignment: .leading, spacing: 3) {
                        Label("Health check failed", systemImage: "exclamationmark.triangle.fill")
                            .font(.caption.weight(.semibold))
                            .foregroundStyle(theme.danger)
                        Text(healthError).font(.caption2).foregroundStyle(theme.textMuted)
                            .textSelection(.enabled)
                    }
                }
            }
            if !statusErrors.isEmpty {
                Section {
                    ForEach(statusErrors, id: \.self) { err in
                        Text(err).font(.caption2).foregroundStyle(theme.warning)
                            .textSelection(.enabled)
                    }
                }
            }
            Section {
                HStack(spacing: Space.sm) {
                    Circle()
                        .fill(health != nil ? theme.success : (healthError != nil ? theme.danger : theme.textMuted))
                        .frame(width: 8, height: 8)
                        .accessibilityHidden(true)
                    Text(health.map { "Server answered \($0.status ?? "ok")" } ?? "Checking server…")
                        .font(.caption)
                        .foregroundStyle(theme.text)
                    Spacer(minLength: 0)
                    if let ts = health?.timestamp {
                        Text(utcStamp(iso: ts, format: "MM-dd HH:mm"))
                            .font(.caption2.monospacedDigit())
                            .foregroundStyle(theme.textMuted)
                    }
                }
                statusRow("Online sources", value: summary?.online,
                          detail: summary.map { "of \(fmt($0.total)) · \(fmt($0.degraded)) degraded · \(fmt($0.offline)) offline" })
                statusRow("Registered", value: metricInt("japanosint_sources_registered"),
                          detail: metrics.isEmpty ? nil : "\(fmt(metricInt("japanosint_sources_scheduled"))) scheduled · \(fmt(metricInt("japanosint_sources_pivots"))) pivots")
                statusRow("Scheduled", value: metricInt("japanosint_sources_scheduled"),
                          detail: metrics.isEmpty ? nil : "\(fmt(metricInt("japanosint_sources_pods"))) pods")
                statusRow("Runs · 1h", value: metricInt("japanosint_collector_runs_1h"),
                          detail: metrics.isEmpty ? nil : "\(fmt(metricInt("japanosint_collector_failures_1h"))) failed")
                if let models {
                    ForEach(models.roles) { role in
                        HStack(spacing: Space.sm) {
                            VStack(alignment: .leading, spacing: 1) {
                                Text(role.label)
                                    .font(.caption)
                                    .foregroundStyle(theme.text)
                                if let purpose = role.purpose, !purpose.isEmpty {
                                    Text(purpose).font(.caption2).foregroundStyle(theme.textMuted).lineLimit(2)
                                }
                            }
                            Spacer(minLength: 0)
                            if let active = role.active, !active.isEmpty {
                                Pill(text: active, tone: .success, maxWidth: 180)
                            } else {
                                Pill(text: "not running", tone: .warning)
                            }
                        }
                    }
                }
            } header: {
                HStack {
                    Text("Server status")
                    Spacer()
                    Button { Task { await load() } } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    .disabled(loading)
                    .accessibilityLabel("Reload server status")
                }
            }

            ForEach(Self.capabilitySources) { src in
                Section {
                    if let data = capabilities[src.id] {
                        StructuredValueView(value: .object(data))
                            .padding(.vertical, 4)
                    } else if let err = capabilityErrors[src.id] {
                        Text(err).font(.caption).foregroundStyle(theme.danger)
                            .textSelection(.enabled)
                    } else {
                        ProgressView().frame(maxWidth: .infinity)
                    }
                } header: {
                    HStack {
                        Text(src.title)
                        Spacer()
                        if let data = capabilities[src.id], let available = availability(data) {
                            Pill(text: available ? "available" : "unavailable",
                                 tone: available ? .success : .warning)
                        }
                    }
                }
            }
        }
        .refreshable { await load() }
    }

    private func statusRow(_ label: String, value: Int?, detail: String?) -> some View {
        HStack(alignment: .firstTextBaseline, spacing: Space.sm) {
            VStack(alignment: .leading, spacing: 1) {
                Text(label).font(.caption).foregroundStyle(theme.text)
                if let detail {
                    Text(detail).font(.caption2).foregroundStyle(theme.textMuted)
                }
            }
            Spacer(minLength: 0)
            Text(value.map { $0.formatted() } ?? "—")
                .font(Typography.display(15, weight: .semibold))
                .foregroundStyle(value == nil ? theme.textMuted : theme.text)
        }
    }

    private func availability(_ data: [String: AdminJSON]) -> Bool? {
        if case .bool(let b) = data["available"] ?? .null { return b }
        if case .bool(let b) = data["enabled"] ?? .null { return b }
        return nil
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
        var errs: [String] = []

        do {
            health = try await api.healthBody()
            healthError = nil
        } catch {
            health = nil
            healthError = error.localizedDescription
        }
        do { summary = try await api.statusSummary().summary }
        catch { errs.append("Fleet summary: \(error.localizedDescription)") }
        do { metrics = try await api.metrics() }
        catch { errs.append("Collector metrics: \(error.localizedDescription)") }
        do { models = try await api.llmModels() }
        catch { errs.append("Models: \(error.localizedDescription)") }
        statusErrors = errs

        for src in Self.capabilitySources {
            do {
                capabilities[src.id] = try await api.jsonObject(src.path)
                capabilityErrors[src.id] = nil
            } catch {
                capabilities[src.id] = nil
                capabilityErrors[src.id] = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
            }
        }
    }
}

// MARK: - Structural JSON renderer (capabilities)

private let adminFieldAcronyms: [String: String] = [
    "ffmpeg": "FFmpeg", "ocr": "OCR", "exif": "EXIF", "phash": "pHash",
    "rtsp": "RTSP", "hls": "HLS", "api": "API", "url": "URL", "urls": "URLs",
    "uuid": "UUID", "id": "ID", "ids": "IDs", "gpu": "GPU", "cpu": "CPU",
    "http": "HTTP", "https": "HTTPS", "jpeg": "JPEG", "jpg": "JPG", "png": "PNG",
    "mp4": "MP4", "webp": "WebP", "svg": "SVG", "mime": "MIME", "json": "JSON",
    "html": "HTML", "tcp": "TCP", "udp": "UDP", "ipv4": "IPv4", "ipv6": "IPv6",
]

private func adminFieldLabel(_ key: String) -> String {
    var words: [String] = []
    var current = ""
    for ch in key {
        if ch == "_" || ch == "-" || ch == " " {
            if !current.isEmpty { words.append(current); current = "" }
        } else if ch.isUppercase, !current.isEmpty {
            words.append(current)
            current = String(ch)
        } else {
            current.append(ch)
        }
    }
    if !current.isEmpty { words.append(current) }
    return words.map { word in
        if let acronym = adminFieldAcronyms[word.lowercased()] { return acronym }
        return String(word.prefix(1)).uppercased() + String(word.dropFirst())
    }.joined(separator: " ")
}

private func adminIsBlock(_ value: AdminJSON) -> Bool {
    switch value {
    case .object:
        return true
    case .array(let arr):
        return arr.contains { item in
            if case .object = item { return true }
            if case .array = item { return true }
            return false
        }
    default:
        return false
    }
}

/// Renders any decoded capability object as labels + values, pills for
/// booleans, chips for arrays and bordered sub-cards for nested objects —
/// never a raw JSON blob.
struct StructuredValueView: View {
    @Environment(\.theme) private var theme
    let value: AdminJSON

    init(value: AdminJSON) { self.value = value }

    var body: some View {
        structured(value)
    }

    @ViewBuilder
    private func structured(_ value: AdminJSON) -> some View {
        switch value {
        case .null:
            Text("—").font(.caption).foregroundStyle(theme.textMuted)
        case .bool(let b):
            Pill(text: b ? "yes" : "no", tone: b ? .success : .warning)
        case .number(let d):
            Text(d.rounded() == d ? Int(d).formatted() : String(format: "%.4g", d))
                .font(.system(.caption, design: .monospaced))
                .foregroundStyle(theme.text)
        case .string(let s):
            if s.isEmpty {
                Text("—").font(.caption).foregroundStyle(theme.textMuted)
            } else if adminLooksLikeCode(s) {
                Text(s)
                    .font(.system(.caption2, design: .monospaced))
                    .foregroundStyle(theme.text)
                    .textSelection(.enabled)
                    .fixedSize(horizontal: false, vertical: true)
            } else {
                Text(s)
                    .font(.caption)
                    .foregroundStyle(theme.text)
                    .fixedSize(horizontal: false, vertical: true)
            }
        case .array(let arr):
            if arr.isEmpty {
                Text("none").font(.caption2).foregroundStyle(theme.textMuted)
            } else if !arr.contains(where: { item in
                if case .object = item { return true }
                if case .array = item { return true }
                return false
            }) {
                LazyVGrid(columns: [GridItem(.adaptive(minimum: 64), spacing: 4, alignment: .leading)],
                          alignment: .leading, spacing: 4) {
                    ForEach(arr.indices, id: \.self) { i in
                        Text(adminChipText(arr[i]))
                            .font(.system(.caption2, design: .monospaced))
                            .foregroundStyle(theme.text)
                            .lineLimit(1)
                            .padding(.horizontal, 6)
                            .padding(.vertical, 2)
                            .background(theme.surface, in: RoundedRectangle(cornerRadius: Radius.sm))
                            .overlay(
                                RoundedRectangle(cornerRadius: Radius.sm)
                                    .strokeBorder(theme.textMuted.opacity(0.2), lineWidth: Stroke.hairline)
                            )
                    }
                }
            } else {
                VStack(alignment: .leading, spacing: 6) {
                    ForEach(arr.indices, id: \.self) { i in
                        StructuredValueView(value: arr[i])
                            .padding(6)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .background(theme.surface, in: RoundedRectangle(cornerRadius: Radius.sm))
                    }
                }
            }
        case .object(let dict):
            VStack(alignment: .leading, spacing: 6) {
                ForEach(dict.keys.sorted(), id: \.self) { key in
                    dictField(key, dict[key] ?? .null)
                }
            }
        }
    }

    @ViewBuilder
    private func dictField(_ key: String, _ value: AdminJSON) -> some View {
        if adminIsBlock(value) {
            VStack(alignment: .leading, spacing: 4) {
                Text(adminFieldLabel(key))
                    .font(.caption2.weight(.semibold))
                    .foregroundStyle(theme.textMuted)
                    .textCase(.uppercase)
                StructuredValueView(value: value)
                    .padding(6)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .background(theme.surface, in: RoundedRectangle(cornerRadius: Radius.sm))
            }
        } else {
            HStack(alignment: .top, spacing: Space.sm) {
                Text(adminFieldLabel(key))
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .frame(width: 108, alignment: .leading)
                StructuredValueView(value: value)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
    }

    private func adminLooksLikeCode(_ s: String) -> Bool {
        s.contains("/") || s.contains("\\") || s.contains("://") || s.contains("--") || s.count > 56
    }

    private func adminChipText(_ value: AdminJSON) -> String {
        switch value {
        case .bool(let b): return b ? "yes" : "no"
        case .number(let d):
            return d.rounded() == d ? Int(d).formatted() : String(format: "%.4g", d)
        case .string(let s): return s
        case .null: return "—"
        case .array, .object: return ""
        }
    }
}
