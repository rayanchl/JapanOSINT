import SwiftUI

/// The Intel tab: search across every collected item (`/api/intel/items`
/// full-text, `/api/intel/semantic` semantic) — see `CrossSourceSearchView`.
///
/// The source catalogue that used to be listed here (one server-searched page
/// of `/api/sources/search`, category filter, per-source Run) was a subset of
/// Console › Sources and is no longer duplicated: "Browse sources" goes there,
/// and a source's items (`IntelSourceItemsView`) are opened from its detail.
///
/// "Save as alert" (moved from the removed Workspace › Queries screen) drafts a
/// rule from the query on screen and opens the same `AlertEditor` the Alerts
/// screen uses.
struct IntelTab: View {
    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var mapNav: MapNavigation
    @EnvironmentObject var auth: AuthSession
    @Environment(\.theme) private var theme

    @State private var searchText = ""
    /// Filled by BilingualSearchModifier — carries the original query plus
    /// Apple's translated counterpart when auto-translate is on.
    @State private var bilingual: BilingualQuery = .empty
    /// Full-text (false) or Semantic (true); the picker is in
    /// `CrossSourceSearchView`.
    @State private var semantic = false
    @State private var alertDraft: AlertRule?

    private var trimmedQuery: String {
        searchText.trimmingCharacters(in: .whitespaces)
    }

    /// The server refuses alert-rule creation below analyst (same test as
    /// `SavedSearchesView.canCreateAlerts`), so a viewer is not offered it.
    private var canCreateAlerts: Bool {
        switch auth.me?.tenant?.role {
        case "owner", "admin", "analyst": return true
        default: return false
        }
    }

    var body: some View {
        NavigationStack {
            Group {
                if searchText.isEmpty {
                    emptyState
                } else {
                    CrossSourceSearchView(bilingual: bilingual, semantic: $semantic)
                }
            }
            .themedScreenBackground(theme)
            .navigationTitle("Intel")
            .searchable(
                text: $searchText,
                placement: .compatDrawer,
                prompt: "Search across all sources"
            )
            .modifier(BilingualSearchModifier(query: searchText, bilingual: $bilingual))
            .onSubmit(of: .search) {
                let q = trimmedQuery
                let mode = semantic ? "semantic" : "fts"
                Task { await apiClient.api.recordSearch(kind: "intel",
                    params: ["view": "search", "mode": mode, "q": q]) }
            }
            .toolbar {
                ToolbarItem(placement: .compatPrimary) {
                    Button { mapNav.showSources() } label: {
                        Image(systemName: "chart.pie.fill")
                    }
                    .accessibilityLabel("Browse sources")
                }
                if canCreateAlerts {
                    ToolbarItem(placement: .compatPrimary) {
                        Button { alertDraft = makeAlertDraft() } label: {
                            Image(systemName: "bell.badge")
                        }
                        .disabled(trimmedQuery.isEmpty)
                        .accessibilityLabel("Save as alert")
                    }
                }
            }
            .sheet(item: $alertDraft) { rule in
                AlertEditor(rule: rule, onSave: { _ in alertDraft = nil })
            }
        }
        // Query handed in by a re-run history row or saved search (via
        // `MapNavigation.showIntelSearch`). Consume on arrival and on any later
        // hand-off while the tab is already showing.
        .onChange(of: mapNav.pendingIntelQuery) { _, q in consumePendingQuery(q) }
        .task { consumePendingQuery(mapNav.pendingIntelQuery) }
    }

    /// Before the user types: say what this searches, and where the source
    /// catalogue went.
    private var emptyState: some View {
        ContentUnavailableView {
            Label {
                Text("Search collected intel").foregroundStyle(theme.text)
            } icon: {
                Image(systemName: "magnifyingglass")
                    .foregroundStyle(theme.textMuted)
                    .accessibilityHidden(true)   // the label says it
            }
        } description: {
            Text("Type above to search every collected item across all sources, by keyword (Full-text) or by meaning (Semantic).")
                .foregroundStyle(theme.textMuted)
        } actions: {
            Button {
                mapNav.showSources()
            } label: {
                Label("Browse sources", systemImage: "chart.pie.fill")
            }
            .buttonStyle(.bordered)
            .tint(theme.accent)
        }
    }

    /// Put a handed-in query in the search field exactly once, clearing the
    /// hand-off slot so it can't replay on the next view update.
    private func consumePendingQuery(_ q: String?) {
        guard let q, !q.trimmingCharacters(in: .whitespaces).isEmpty else { return }
        semantic = mapNav.pendingIntelSemantic
        searchText = q
        mapNav.pendingIntelQuery = nil
        mapNav.pendingIntelSemantic = false
    }

    /// Full-text ⇒ a keyword rule on the query; Semantic ⇒ a "Describe it in
    /// words" rule matched by embedding similarity, never an FTS string
    /// guessed from the description (`AlertRule.draft`).
    private func makeAlertDraft() -> AlertRule {
        semantic
            ? AlertRule.draft(mode: "llm", q: "", nlQuery: trimmedQuery)
            : AlertRule.draft(mode: "fts", q: trimmedQuery, nlQuery: "")
    }
}
