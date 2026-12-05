import SwiftUI

/// The workspace's case-report branding (`GET/PUT /api/reports/template`).
/// Any member reads it; the owner or an admin edits it (the server says which
/// in `meta.can_write` and refuses anyone else with 403). Each field's byte
/// limit is the server's `meta.limits`, so what is saved is what a report
/// prints. The logo must be https:// and is never fetched by the server.
/// Clearing every field returns the plain, unbranded report. Mirrors the web
/// ReportTemplateTab.
struct ReportTemplateView: View {
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    private struct FieldSpec: Identifiable {
        let id: String        // the server's field name
        let label: String
        let hint: String
        let multiline: Bool
    }

    private static let fields: [FieldSpec] = [
        FieldSpec(id: "classification", label: "Classification banner",
                  hint: "One line, e.g. CONFIDENTIAL // TLP:AMBER", multiline: false),
        FieldSpec(id: "header_note", label: "Header note",
                  hint: "One line under the banner", multiline: false),
        FieldSpec(id: "footer_md", label: "Footer (Markdown)",
                  hint: "Appended to the report footer as written", multiline: true),
        FieldSpec(id: "logo_url", label: "Logo URL",
                  hint: "https:// only; HTML reports only", multiline: false),
    ]

    @State private var saved: ReportTemplate?
    @State private var meta: ReportTemplateMeta?
    @State private var draft: [String: String] = [:]
    @State private var loading = false
    @State private var loaded = false
    @State private var saving = false
    @State private var loadError: String?
    @State private var saveError: String?
    @State private var savedHint: String?

    private var api: API { apiClient.api }
    private var canWrite: Bool { meta?.canWrite ?? false }

    var body: some View {
        Form {
            Section {
                if let loadError {
                    Text(loadError).font(.caption).foregroundStyle(theme.danger)
                        .textSelection(.enabled)
                }
                if loading && !loaded {
                    ProgressView().frame(maxWidth: .infinity)
                }
            } footer: {
                if loaded && loadError == nil {
                    Text("Branding printed on this workspace's case reports. \(canWrite ? "You can edit it (owner or admin)." : "Only the workspace owner or an admin can edit it; your role is \(meta?.role ?? "unknown").") Clearing every field returns the plain report.")
                        .font(.caption2)
                }
            }

            if loaded && meta != nil {
                ForEach(Self.fields) { f in
                    Section {
                        field(f)
                        if let p = problem(f) {
                            Text(p).font(.caption).foregroundStyle(theme.danger)
                        }
                    } header: {
                        Text(header(f))
                    } footer: {
                        Text(f.hint).font(.caption2)
                    }
                }

                Section {
                    if let at = saved?.updatedAt {
                        Text("Last saved \(at)").font(.caption).foregroundStyle(theme.textMuted)
                    }
                    Text(saved?.present == true ? "Branded" : "Unbranded")
                        .font(.caption).foregroundStyle(theme.textMuted)
                    if canWrite {
                        Button {
                            Task { await save() }
                        } label: {
                            HStack {
                                if saving { ProgressView().controlSize(.small) }
                                Text(saving ? "Saving…" : "Save template")
                            }
                        }
                        .disabled(!dirty || hasProblems || saving)
                    }
                    if let savedHint {
                        Label(savedHint, systemImage: "checkmark.circle.fill")
                            .font(.caption).foregroundStyle(theme.success)
                    }
                    if let saveError {
                        Text(saveError).font(.caption).foregroundStyle(theme.danger)
                            .textSelection(.enabled)
                    }
                }
            }
        }
        .compatGroupedForm()
        .themedScreenBackground(theme)
        .navigationTitle("Report template")
        .compatInlineTitle()
        .task { await load() }
        .refreshable { await load() }
    }

    @ViewBuilder
    private func field(_ f: FieldSpec) -> some View {
        let binding = Binding<String>(
            get: { draft[f.id] ?? "" },
            set: { draft[f.id] = $0 })
        if f.multiline {
            TextField(f.label, text: binding, axis: .vertical)
                .lineLimit(3...8)
                .font(.system(.body, design: .monospaced))
                .disabled(!canWrite || saving)
        } else if f.id == "logo_url" {
            TextField(f.label, text: binding)
                .compatNoAutocap()
                .autocorrectionDisabled()
                .compatKeyboardURL()
                .font(.system(.body, design: .monospaced))
                .disabled(!canWrite || saving)
        } else {
            TextField(f.label, text: binding)
                .disabled(!canWrite || saving)
        }
    }

    private func header(_ f: FieldSpec) -> String {
        if let limit = meta?.limits[f.id] {
            return "\(f.label) · \((draft[f.id] ?? "").utf8.count)/\(limit) bytes"
        }
        return f.label
    }

    /// nil when `value` is acceptable for `f` under `limit` bytes (the web's
    /// `validateTemplateField`).
    static func validate(id: String, multiline: Bool, value: String, limit: Int?) -> String? {
        let bytes = value.utf8.count
        if let limit, bytes > limit { return "At most \(limit) bytes (this is \(bytes))" }
        if !multiline, value.unicodeScalars.contains(where: { $0.value < 0x20 || $0.value == 0x7F }) {
            return "One line, no control characters"
        }
        if id == "logo_url", !value.isEmpty {
            let bad = value.unicodeScalars.contains {
                CharacterSet.whitespacesAndNewlines.contains($0) || "\"'<>".unicodeScalars.contains($0)
            }
            if bad { return "No spaces, quotes or angle brackets" }
            let prefix = "https://"
            if !value.hasPrefix(prefix) || value.count <= prefix.count || value.dropFirst(prefix.count).first == "/" {
                return "Must be an https:// URL with a host"
            }
        }
        return nil
    }

    private func problem(_ f: FieldSpec) -> String? {
        Self.validate(id: f.id, multiline: f.multiline,
                      value: draft[f.id] ?? "", limit: meta?.limits[f.id])
    }

    private var hasProblems: Bool { Self.fields.contains { problem($0) != nil } }

    private var dirty: Bool {
        guard let saved else { return false }
        return (draft["classification"] ?? "") != saved.classification
            || (draft["header_note"] ?? "") != saved.headerNote
            || (draft["footer_md"] ?? "") != saved.footerMd
            || (draft["logo_url"] ?? "") != saved.logoUrl
    }

    private func adopt(_ t: ReportTemplate) {
        saved = t
        draft = [
            "classification": t.classification,
            "header_note": t.headerNote,
            "footer_md": t.footerMd,
            "logo_url": t.logoUrl,
        ]
    }

    private func load() async {
        loading = true
        defer { loading = false; loaded = true }
        do {
            let env = try await api.reportTemplate()
            meta = env.meta
            adopt(env.data)
            loadError = nil
        } catch {
            loadError = error.localizedDescription
        }
    }

    private func save() async {
        saving = true
        saveError = nil
        savedHint = nil
        defer { saving = false }
        do {
            let env = try await api.reportTemplateSet(
                classification: draft["classification"] ?? "",
                headerNote: draft["header_note"] ?? "",
                footerMd: draft["footer_md"] ?? "",
                logoUrl: draft["logo_url"] ?? "")
            meta = env.meta
            adopt(env.data)
            savedHint = env.data.present
                ? "Report template saved."
                : "Report template cleared — reports are unbranded."
        } catch {
            saveError = API.adminErrorMessage(
                error, forbiddenHint: "The server refused: owner or admin role required")
        }
    }
}
