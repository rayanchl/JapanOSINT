import SwiftUI

/// Per-source cache TTLs (`/api/admin/collector-ttls[/:key]`, operator-gated).
/// The key is a registered source id; the TTL is whole milliseconds inside the
/// cache's own clamp, which the server states in `meta` and enforces (an
/// out-of-range value is a 400, never a clamp). Every save and reset is
/// audited by the server. Mirrors the web client's CollectorTtlsTab.
struct CollectorTtlsView: View {
    @EnvironmentObject var auth: AuthSession
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var rows: [CollectorTtlRow] = []
    @State private var meta: CollectorTtlMeta?
    @State private var loading = false
    @State private var loaded = false
    @State private var loadError: String?

    @State private var newKey = ""
    @State private var newTtl = ""
    @State private var adding = false
    @State private var addError: String?

    private var api: API { apiClient.api }

    private static let forbiddenHint =
        "The server refused this account (platform-operator allowlist)"

    var body: some View {
        Group {
            if auth.isPlatformAdmin { content } else { denied }
        }
        .navigationTitle("Collector TTLs")
        .compatInlineTitle()
        .themedScreenBackground(theme)
        .task { await load() }
    }

    private var denied: some View {
        ContentUnavailableView(
            "Operator access only",
            systemImage: "lock.shield",
            description: Text("Collector TTLs are restricted to the platform operator account.")
        )
    }

    private var minMs: Int { meta?.minTtlMs ?? 60_000 }
    private var maxMs: Int { meta?.maxTtlMs ?? 86_400_000 }
    private var defaultMs: Int { meta?.defaultTtlMs ?? 900_000 }

    private var addInvalid: String? {
        newTtl.isEmpty ? nil : CollectorTtlRules.validate(newTtl, min: minMs, max: maxMs)
    }

    private var appliesNote: String {
        guard let a = meta?.applies, !a.isEmpty else { return "" }
        return "Applies to " + a + "."
    }

    private var canAdd: Bool {
        !newKey.trimmingCharacters(in: .whitespaces).isEmpty
            && !newTtl.isEmpty && addInvalid == nil && !adding
    }

    private var content: some View {
        List {
            Section {
                TextField("Source id", text: $newKey)
                    .compatNoAutocap()
                    .autocorrectionDisabled()
                    .font(.system(.body, design: .monospaced))
                TextField("TTL (ms)", text: $newTtl)
                    .compatKeyboardNumber()
                    .font(.system(.body, design: .monospaced))
                Button {
                    Task { await add() }
                } label: {
                    HStack {
                        if adding { ProgressView().controlSize(.small) }
                        Text(adding ? "Setting…" : "Set TTL")
                    }
                }
                .disabled(!canAdd)
                if let addInvalid {
                    Text(addInvalid).font(.caption).foregroundStyle(theme.danger)
                }
                if let addError {
                    Text(addError).font(.caption).foregroundStyle(theme.danger)
                        .textSelection(.enabled)
                }
            } header: {
                Text("Set a source's cache TTL")
            } footer: {
                Text("The key is a registered source id. Allowed: \(CollectorTtlRules.human(minMs)) to \(CollectorTtlRules.human(maxMs)) (the cache's own clamp); without a row a source uses \(CollectorTtlRules.human(defaultMs)). \(appliesNote)")
                    .font(.caption2)
            }

            Section {
                if let loadError {
                    Text(loadError).font(.caption).foregroundStyle(theme.danger)
                        .textSelection(.enabled)
                }
                if loading && !loaded {
                    ProgressView().frame(maxWidth: .infinity)
                } else if loaded && rows.isEmpty && loadError == nil {
                    Text("No stored TTLs — every source uses the \(CollectorTtlRules.human(defaultMs)) default.")
                        .font(.caption).foregroundStyle(theme.textMuted)
                }
                ForEach(rows) { row in
                    CollectorTtlRowView(row: row, minMs: minMs, maxMs: maxMs,
                                        defaultMs: defaultMs,
                                        forbiddenHint: Self.forbiddenHint) { updated in
                        apply(key: row.key, updated: updated)
                    }
                }
            } header: {
                HStack {
                    // The list is not paged: the server returns every stored row.
                    Text("Stored TTLs · \(rows.count)")
                    Spacer()
                    Button {
                        Task { await load() }
                    } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    .accessibilityLabel("Reload")
                }
            }
        }
        .refreshable { await load() }
    }

    private func apply(key: String, updated: CollectorTtlRow?) {
        if let updated {
            if let i = rows.firstIndex(where: { $0.key == key }) { rows[i] = updated }
        } else {
            rows.removeAll { $0.key == key }
        }
    }

    private func load() async {
        loading = true
        defer { loading = false; loaded = true }
        do {
            let env = try await api.collectorTtls()
            rows = env.data
            meta = env.meta
            loadError = nil
        } catch {
            loadError = API.adminErrorMessage(error, forbiddenHint: Self.forbiddenHint)
        }
    }

    private func add() async {
        let key = newKey.trimmingCharacters(in: .whitespaces)
        guard let ms = Int(newTtl) else { return }
        adding = true
        addError = nil
        defer { adding = false }
        do {
            let r = try await api.collectorTtlSet(key: key, ttlMs: ms)
            rows.removeAll { $0.key == r.data.key }
            rows.append(r.data)
            rows.sort { $0.key < $1.key }
            newKey = ""
            newTtl = ""
        } catch {
            addError = API.adminErrorMessage(error, forbiddenHint: Self.forbiddenHint)
        }
    }
}

/// Validation and formatting shared with the web client's `validateTtl` and
/// `humanMs`.
enum CollectorTtlRules {
    /// nil when `raw` is a whole number inside [min, max], else the reason.
    static func validate(_ raw: String, min: Int, max: Int) -> String? {
        let t = raw.trimmingCharacters(in: .whitespaces)
        if t.isEmpty { return "Enter a number of milliseconds" }
        guard let v = Int(t) else { return "Enter a whole number of milliseconds" }
        if v < min || v > max { return "Must be between \(min) and \(max) ms" }
        return nil
    }

    static func human(_ ms: Int) -> String {
        if ms % 3_600_000 == 0 { return "\(ms / 3_600_000) h" }
        if ms % 60_000 == 0 { return "\(ms / 60_000) min" }
        return String(format: "%.1f s", Double(ms) / 1000.0)
    }
}

/// One stored TTL: editable value, save and reset.
private struct CollectorTtlRowView: View {
    let row: CollectorTtlRow
    let minMs: Int
    let maxMs: Int
    let defaultMs: Int
    let forbiddenHint: String
    /// New row after a save, nil after a reset.
    let onChanged: (CollectorTtlRow?) -> Void

    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var draft = ""
    @State private var busy: String?
    @State private var errorText: String?

    private var api: API { apiClient.api }

    private var invalid: String? {
        CollectorTtlRules.validate(draft, min: minMs, max: maxMs)
    }
    private var dirty: Bool { invalid == nil && Int(draft) != row.ttlMs }

    var body: some View {
        VStack(alignment: .leading, spacing: Space.xs) {
            HStack(spacing: Space.xs) {
                Text(row.key)
                    .font(.system(.footnote, design: .monospaced))
                    .foregroundStyle(theme.text)
                    .textSelection(.enabled)
                Text(row.source)
                    .font(.caption2)
                    .foregroundStyle(row.source == "user" ? theme.accent : theme.textMuted)
                Spacer(minLength: 0)
            }
            if row.registered == false {
                Text("Not registered: no registered source has this id; the readers still answer it for that id.")
                    .font(.caption2).foregroundStyle(theme.warning)
            }
            if row.inRange == false {
                Text("Outside the cache clamp: the cache stores the clamped value, not this one.")
                    .font(.caption2).foregroundStyle(theme.warning)
            }
            Text("\(CollectorTtlRules.human(row.ttlMs))\(row.updatedBy.map { " · by \($0)" } ?? "")")
                .font(.caption2).foregroundStyle(theme.textMuted)
            HStack(spacing: Space.sm) {
                TextField("ms", text: $draft)
                    .compatKeyboardNumber()
                    .font(.system(.body, design: .monospaced))
                    .textFieldStyle(.roundedBorder)
                    .frame(maxWidth: 160)
                Text("ms").font(.caption).foregroundStyle(theme.textMuted)
                Spacer(minLength: 0)
                Button("Save") { Task { await save() } }
                    .buttonStyle(.borderless)
                    .disabled(!dirty || busy != nil || row.registered == false)
                Button("Reset") { Task { await reset() } }
                    .buttonStyle(.borderless)
                    .disabled(busy != nil)
            }
            if let invalid, draft != String(row.ttlMs) {
                Text(invalid).font(.caption).foregroundStyle(theme.danger)
            }
            if busy != nil { ProgressView().controlSize(.small) }
            if let errorText {
                Text(errorText).font(.caption).foregroundStyle(theme.danger)
                    .textSelection(.enabled)
            }
        }
        .padding(.vertical, 2)
        .onAppear { draft = String(row.ttlMs) }
        .onChange(of: row.ttlMs) { _, new in draft = String(new) }
    }

    private func save() async {
        guard let ms = Int(draft) else { return }
        busy = "save"
        errorText = nil
        defer { busy = nil }
        do {
            let r = try await api.collectorTtlSet(key: row.key, ttlMs: ms)
            onChanged(r.data)
        } catch {
            errorText = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
        }
    }

    private func reset() async {
        busy = "reset"
        errorText = nil
        defer { busy = nil }
        do {
            try await api.collectorTtlReset(key: row.key)
            onChanged(nil)
        } catch {
            errorText = API.adminErrorMessage(error, forbiddenHint: forbiddenHint)
        }
    }
}
