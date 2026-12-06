import SwiftUI

/// Operator screen for the model each llama pod runs — `GET /api/admin/models`
/// and `PUT /api/admin/models/:role?model=` (core/modelsapi.c).
///
/// Every `.gguf` file in the server's models directory is offered for the two
/// generating roles (main, suggest). Choosing one restarts that one pod: the
/// server answers 202 and the pod is unreachable until the new file has loaded
/// (minutes for a large one), so the screen polls while a switch runs. If the
/// new model does not load, the server goes back to the previous one and says
/// so. The embedding model is shown and locked — the stored vectors were made
/// by it.
///
/// Every route is behind `opgate_check`; the `isPlatformAdmin` check here is
/// presentation only (same stance as `SimilarityThresholdsView`). Pushed
/// inside Console's / RootView's stack, so no `NavigationStack`.
struct ModelPickerView: View {
    @EnvironmentObject var auth: AuthSession
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    private var api: API { apiClient.api }

    @State private var listing: LLMModelsListing?
    @State private var loading = false
    @State private var errorText: String?
    @State private var pending: PendingSwitch?
    @State private var busy = false

    private struct PendingSwitch: Identifiable {
        let role: LLMModelsListing.Role
        let file: LLMModelsListing.File
        var id: String { role.role + "/" + file.file }
    }

    private var switching: Bool { listing?.switchState?.state == "switching" }

    var body: some View {
        Group {
            if auth.isPlatformAdmin { content } else { denied }
        }
        .navigationTitle("Models")
        .compatInlineTitle()
        .themedScreenBackground(theme)
        .task { await load() }
        .refreshable { await load() }
        // While a pod reloads, ask again every few seconds. The task is
        // cancelled and restarted whenever `switching` changes.
        .task(id: switching) {
            guard switching else { return }
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: 3_000_000_000)
                if Task.isCancelled { break }
                await load(quiet: true)
            }
        }
        .confirmationDialog(
            pending.map { "Switch the \($0.role.label.lowercased())?" } ?? "",
            isPresented: Binding(get: { pending != nil },
                                 set: { if !$0 { pending = nil } }),
            titleVisibility: .visible,
            presenting: pending
        ) { p in
            Button("Switch to \(p.file.file)", role: .destructive) {
                Task { await confirm(p) }
            }
            Button("Cancel", role: .cancel) { pending = nil }
        } message: { p in
            Text("\(p.role.label) will stop and reload with \(p.file.file) (\(Self.size(p.file.sizeBytes))). Until it has loaded, everything that uses it fails; a search running now will come back degraded. If the file does not load, the server goes back to \(p.role.active ?? "the previous model").")
        }
    }

    private var denied: some View {
        ContentUnavailableView(
            "Operator access only",
            systemImage: "lock.shield",
            description: Text("The model picker is restricted to the platform operator account.")
        )
    }

    private var content: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: Space.lg) {
                Text("Which model file each llama pod runs. Every .gguf file in the server's models directory is offered. Switching restarts that one pod: it answers nothing until the new file has loaded (about two minutes for a 16 GB file). The choice is kept for the next start of the stack and written to the audit log. A model that fits entirely in the graphics card's memory generates several times faster than one that does not.")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)

                if let errorText { notice(errorText) }
                if let l = listing, !l.switchable, let why = l.reason {
                    notice("Models cannot be switched on this server: \(why).")
                }
                if let sw = listing?.switchState, sw.state == "failed" {
                    notice("Switching the \(sw.role ?? "") model to \(sw.model ?? "") failed. \(sw.detail ?? "")")
                }
                if loading && listing == nil {
                    ProgressView().frame(maxWidth: .infinity)
                } else if let l = listing, l.models.isEmpty {
                    ContentUnavailableView("No models",
                                           systemImage: "cpu",
                                           description: Text("No .gguf files in the server's models directory."))
                }
                if let l = listing {
                    ForEach(l.roles) { role in roleCard(role, in: l) }
                }
            }
            .padding(Space.lg)
            .frame(maxWidth: 720, alignment: .leading)
            .frame(maxWidth: .infinity, alignment: .top)
        }
    }

    private func notice(_ text: String) -> some View {
        HStack(alignment: .top, spacing: Space.sm) {
            Image(systemName: "exclamationmark.triangle.fill")
                .font(.caption).foregroundStyle(theme.danger)
                .accessibilityHidden(true)   // the text follows
            Text(text).font(.caption).foregroundStyle(theme.text)
                .frame(maxWidth: .infinity, alignment: .leading)
                .textSelection(.enabled)
        }
        .padding(Space.sm)
        .background(theme.danger.opacity(0.12),
                    in: RoundedRectangle(cornerRadius: Radius.sm))
    }

    @ViewBuilder
    private func roleCard(_ role: LLMModelsListing.Role, in l: LLMModelsListing) -> some View {
        let sw = l.switchState
        let loadingThis = switching && sw?.role == role.role
        VStack(alignment: .leading, spacing: Space.sm) {
            HStack(spacing: Space.sm) {
                Text(role.label)
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(theme.text)
                if !role.switchable { Pill(text: "locked", tone: .neutral) }
                Spacer(minLength: 0)
            }
            if let p = role.purpose {
                Text(p).font(.caption2).foregroundStyle(theme.textMuted)
                    .fixedSize(horizontal: false, vertical: true)
            }
            if loadingThis {
                HStack(spacing: Space.sm) {
                    ProgressView().controlSize(.small)
                    Text("Loading \(sw?.model ?? "") · \(Self.elapsed(sw?.elapsedS ?? 0))")
                        .font(.caption.monospacedDigit())
                        .foregroundStyle(theme.accent)
                }
            }
            if role.switchable {
                ForEach(l.choices(for: role)) { file in
                    fileRow(file, role: role, disabled: switching || busy)
                }
                if let sel = role.selected, let act = role.active, sel != act, !loadingThis {
                    Text("\(sel) is chosen for the next start; \(act) is what is running now.")
                        .font(.caption2).foregroundStyle(theme.warning)
                }
            } else {
                Text(role.active.map { "Running \($0)" } ?? "Not running")
                    .font(.system(.caption, design: .monospaced))
                    .foregroundStyle(theme.text)
                if let why = role.lockedReason {
                    Text("Not switchable: \(why).")
                        .font(.caption2).foregroundStyle(theme.textMuted)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(Space.md)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
    }

    private func fileRow(_ file: LLMModelsListing.File, role: LLMModelsListing.Role,
                         disabled: Bool) -> some View {
        let running = role.active == file.file
        return Button {
            Haptics.tap()
            pending = PendingSwitch(role: role, file: file)
        } label: {
            HStack(spacing: Space.sm) {
                Image(systemName: running ? "largecircle.fill.circle" : "circle")
                    .foregroundStyle(running ? theme.accent : theme.textMuted)
                    .accessibilityHidden(true)   // "running" is in the label
                VStack(alignment: .leading, spacing: 1) {
                    Text(file.file)
                        .font(.system(.caption, design: .monospaced))
                        .foregroundStyle(theme.text)
                        .lineLimit(2)
                    Text(running ? "\(Self.size(file.sizeBytes)) · running"
                                 : Self.size(file.sizeBytes))
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
                Spacer(minLength: 0)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .disabled(disabled || running)
        .accessibilityLabel("\(file.file), \(Self.size(file.sizeBytes))\(running ? ", running" : "")")
    }

    /// "15.7 GB", "986 MB" — decimal units, the same as the web panel.
    static func size(_ bytes: Double) -> String {
        guard bytes.isFinite, bytes >= 0 else { return "—" }
        if bytes >= 1e9 { return String(format: "%.1f GB", bytes / 1e9) }
        if bytes >= 1e6 { return "\(Int((bytes / 1e6).rounded())) MB" }
        return "\(Swift.max(1, Int((bytes / 1e3).rounded()))) kB"
    }

    static func elapsed(_ s: Double) -> String {
        let n = Swift.max(0, Int(s.rounded()))
        return n >= 60 ? "\(n / 60) min \(n % 60) s" : "\(n) s"
    }

    private func load(quiet: Bool = false) async {
        if !quiet { loading = true }
        defer { if !quiet { loading = false } }
        do {
            let was = switching
            let l = try await api.llmModels()
            listing = l
            errorText = nil
            if was, l.switchState?.state != "switching" {
                if l.switchState?.state == "failed" { Haptics.error() } else { Haptics.success() }
            }
        } catch {
            // A poll that fails while the pod reloads is not news; a first
            // load or a pull-to-refresh that fails is.
            if !quiet { errorText = API.thresholdErrorMessage(error) }
        }
    }

    private func confirm(_ p: PendingSwitch) async {
        pending = nil
        busy = true; errorText = nil
        defer { busy = false }
        do {
            listing = try await api.switchLLMModel(role: p.role.role, file: p.file.file)
        } catch {
            if case let APIError.http(code, _) = error, code == 409 {
                errorText = "A model is still loading — wait for it to finish."
            } else {
                errorText = API.thresholdErrorMessage(error)
            }
            Haptics.error()
        }
    }
}
