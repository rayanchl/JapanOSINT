import SwiftUI
import Combine

struct FollowPanel: View {
    @EnvironmentObject var settings: AppSettings
    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var ws: WebSocketClient
    @Environment(\.theme) private var theme

    @State private var events: [FollowEvent] = []
    @State private var paused = false
    @State private var loading = false
    @State private var primeFailed = false
    /// Why the history prime answered without data, when that is the
    /// server's own answer rather than an outage: the route is operator-only
    /// (403), and an older server answered 501 not_implemented. Either used to
    /// read as "backend offline" with a retry that could never succeed.
    @State private var historyNote: String?
    /// The seed is collector RUN history (fetch_log, `granularity: "run"`),
    /// not per-request traffic; the server's own note says so and is shown.
    @State private var granularityNote: String?
    /// Older runs exist on the server beyond the page held (`has_more`);
    /// `nextBefore` is the cursor that fetches them.
    @State private var hasMore = false
    @State private var nextBefore: String?
    @State private var loadingOlder = false
    @State private var olderError: String?
    @State private var subscription: AnyCancellable?

    private var maxEvents: Int { max(1, settings.followLogMaxEntries) }

    var body: some View {
        VStack(spacing: 0) {
            controls
            Divider()
            if let historyNote {
                Text(historyNote)
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(Space.sm)
                    .background(theme.surfaceElevated)
            }
            if let granularityNote {
                Text(granularityNote)
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(8)
                    .background(theme.surfaceElevated)
            }
            // `primeFailed` is the REST prime failing — that alone is the
            // offline signal. The realtime socket being down is not: it is an
            // enhancement over the same data, and gating on it made this claim
            // the backend was unreachable whenever /ws wasn't serving.
            if events.isEmpty && primeFailed && !loading {
                OfflineStateView(retry: { Task { await primeFromBackend() } })
            } else {
                list
            }
        }
        .themedScreenBackground(theme)
        .navigationTitle("Follow log")
        .task { await primeFromBackend(); subscribe() }
        .onDisappear { subscription?.cancel() }
    }

    private var controls: some View {
        HStack(spacing: Space.sm) {
            Spacer()
            Toggle("Pause", isOn: $paused)
                .toggleStyle(.switch)
                .labelsHidden()
                .accessibilityLabel("Pause the live follow log")
            Text("Pause").font(.caption2).foregroundStyle(theme.textMuted)
                .accessibilityHidden(true)
            Button("Clear") { events.removeAll() }
                .buttonStyle(.bordered)
            Button {
                Task { await primeFromBackend() }
            } label: { Image(systemName: "arrow.clockwise") }
                .disabled(loading)
                .accessibilityLabel("Reload follow log")
        }
        .padding(Space.sm)
    }

    private var list: some View {
        ScrollViewReader { proxy in
            ScrollView {
                LazyVStack(spacing: 1) {
                    if hasMore { olderRow }
                    ForEach(events) { ev in
                        row(ev)
                    }
                }
            }
            .onChange(of: events.count) { _, _ in
                if !paused, let last = events.last {
                    withAnimation { proxy.scrollTo(last.id, anchor: .bottom) }
                }
            }
        }
    }

    /// Says in-band that older runs exist and fetches them on request.
    private var olderRow: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text("Older runs exist on the server beyond the \(events.count) shown.")
                .font(.caption2).foregroundStyle(theme.textMuted)
            Button {
                Task { await loadOlder() }
            } label: {
                HStack(spacing: 6) {
                    if loadingOlder { ProgressView().controlSize(.small) }
                    Text(loadingOlder ? "Loading…" : "Load older runs")
                }
            }
            .buttonStyle(.bordered)
            .disabled(loadingOlder || nextBefore == nil)
            if let olderError {
                Text(olderError).font(.caption2).foregroundStyle(theme.danger)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(6)
    }

    /// Left column: the request method, or RUN for a run-history event. A
    /// missing method is never shown as "GET": the server did not record one.
    private func methodText(_ ev: FollowEvent) -> String {
        if let m = ev.method { return m }
        return ev.isRun ? "RUN" : "—"
    }

    /// Status column: the HTTP status of a request event, or the run's own
    /// fetch_log status for a run event (whose HTTP status is null).
    private func statusLabel(_ ev: FollowEvent) -> String {
        if ev.status == nil, let rs = ev.run_status { return rs }
        return statusText(ev.status)
    }

    private func statusTint(_ ev: FollowEvent) -> Color {
        if ev.status == nil, let rs = ev.run_status {
            return rs == "ok" ? theme.success : theme.danger
        }
        return statusColor(ev.status)
    }

    /// Main line: the URL of a request event; a run event has none, so its
    /// error (if any) or a plain "collector run" stands there instead.
    private func mainText(_ ev: FollowEvent) -> String {
        if let u = ev.url { return u }
        if ev.isRun { return ev.error.map { "error: \($0)" } ?? "collector run" }
        return "—"
    }

    private func row(_ ev: FollowEvent) -> some View {
        HStack(alignment: .firstTextBaseline, spacing: 6) {
            Text(methodText(ev))
                .font(.system(.caption2, design: .monospaced).bold())
                .frame(width: 44, alignment: .leading)
                .foregroundStyle(theme.accent)
            Text(statusLabel(ev))
                .font(.system(.caption2, design: .monospaced).bold())
                .frame(width: 36, alignment: .leading)
                .lineLimit(1)
                .minimumScaleFactor(0.6)
                .foregroundStyle(statusTint(ev))
            VStack(alignment: .leading, spacing: 1) {
                Text(mainText(ev))
                    .font(.system(.caption2, design: .monospaced))
                    .lineLimit(2)
                    .foregroundStyle(theme.text)
                HStack(spacing: Space.sm) {
                    if let c = ev.collector { Text(c).font(.caption2).foregroundStyle(theme.textMuted) }
                    if let n = ev.record_count {
                        Text("\(n) rec").font(.caption2.monospacedDigit()).foregroundStyle(theme.textMuted)
                    }
                    if let ms = ev.duration_ms {
                        Text("\(Int(ms))ms").font(.caption2.monospacedDigit()).foregroundStyle(theme.textMuted)
                    }
                    if let b = ev.bytes {
                        Text(byteFmt(b)).font(.caption2.monospacedDigit()).foregroundStyle(theme.textMuted)
                    }
                }
            }
            Spacer()
        }
        .padding(6)
        .background(theme.surfaceElevated)
        // Collapse the columns into one spoken phrase; otherwise VoiceOver
        // reads "GET", "200", the URL and each metric as separate elements.
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(accessibilityLabel(ev))
    }

    private func accessibilityLabel(_ ev: FollowEvent) -> String {
        var parts: [String] = [
            ev.isRun && ev.method == nil ? "collector run" : (ev.method ?? "method not recorded"),
            "status \(statusLabel(ev))",
            ev.url ?? (ev.isRun ? (ev.error.map { "error \($0)" } ?? "no URL recorded") : "no URL")
        ]
        if let c = ev.collector { parts.append("collector \(c)") }
        if let n = ev.record_count { parts.append("\(n) records") }
        if let ms = ev.duration_ms { parts.append("\(Int(ms)) milliseconds") }
        if let b = ev.bytes { parts.append(byteFmt(b)) }
        return parts.joined(separator: ", ")
    }

    private func statusText(_ s: Int?) -> String {
        guard let s else { return "—" }
        return String(s)
    }
    private func statusColor(_ s: Int?) -> Color {
        guard let s else { return theme.textMuted }
        switch s {
        case 200..<300: return theme.success
        case 300..<400: return theme.warning
        case 400..<500: return theme.warning
        case 500...:    return theme.danger
        default:        return theme.accent
        }
    }
    private func byteFmt(_ n: Int) -> String {
        ByteCountFormatter.string(fromByteCount: Int64(n), countStyle: .file)
    }

    private func subscribe() {
        subscription = ws.follow.sink { ev in
            Task { @MainActor in
                guard !paused else { return }
                events.append(ev)
                if events.count > maxEvents {
                    let dropped = Array(events.prefix(events.count - maxEvents))
                    events.removeFirst(dropped.count)
                    noteDroppedRuns(dropped)
                }
            }
        }
    }

    /// Runs trimmed off the top of the local buffer still exist on the
    /// server: move the "older" cursor so "Load older runs" fetches them
    /// again rather than skipping past them.
    private func noteDroppedRuns(_ dropped: [FollowEvent]) {
        guard let newestDropped = dropped.last(where: \.isRun) else { return }
        hasMore = true
        if let oldestHeld = events.first(where: \.isRun) {
            nextBefore = oldestHeld.event_id
        } else if let eid = newestDropped.event_id,
                  let n = Int64(eid.replacingOccurrences(of: "fetch_log:", with: "")) {
            // `before` is exclusive: one past the newest dropped run brings it back.
            nextBefore = "fetch_log:\(n + 1)"
        }
    }

    /// Applies one page's paging fields from the server.
    private func applyPaging(_ env: FollowEnvelope) {
        hasMore = env.has_more ?? false
        nextBefore = env.next_before
        if env.granularity == "run" {
            granularityNote = "History below is one row per collector run"
                + (env.note.map { " (\($0))" } ?? "")
                + "; live request events are added as they arrive."
        } else {
            granularityNote = nil
        }
    }

    private func primeFromBackend() async {
        loading = true
        defer { loading = false }
        do {
            let env = try await apiClient.api.recentFollow(limit: maxEvents)
            // The server answers newest first; the panel reads oldest at the
            // top with live events appended at the bottom.
            events = Array(env.events.reversed())
            applyPaging(env)
            olderError = nil
            primeFailed = false
            historyNote = nil
        } catch APIError.http(501, let body) {
            struct Body: Decodable { let detail: String? }
            let detail = body.data(using: .utf8)
                .flatMap { try? JSONDecoder().decode(Body.self, from: $0) }?.detail
            historyNote = "Request history is not available on this server"
                + (detail.map { " (\($0))" } ?? "")
                + ". Live events appear below while the realtime channel is connected."
            primeFailed = false
        } catch APIError.http(403, _) {
            historyNote = "Request history is a platform-operator view; this account cannot read it."
            primeFailed = false
        } catch {
            primeFailed = true
        }
    }

    /// The next older page of run history, put above what is held. The next
    /// live event trims the buffer back to its size; `noteDroppedRuns` then
    /// keeps the cursor on whatever was trimmed.
    private func loadOlder() async {
        guard let cursor = nextBefore else { return }
        loadingOlder = true
        olderError = nil
        defer { loadingOlder = false }
        do {
            let env = try await apiClient.api.recentFollow(limit: maxEvents, before: cursor)
            let known = Set(events.map(\.id))
            let older = env.events.reversed().filter { !known.contains($0.id) }
            events.insert(contentsOf: older, at: 0)
            applyPaging(env)
        } catch {
            olderError = "Could not load older runs: \(error.localizedDescription)"
        }
    }
}
