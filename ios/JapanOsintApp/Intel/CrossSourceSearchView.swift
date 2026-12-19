import SwiftUI

/// Cross-source FTS results — the body of `IntelTab` when the search bar has
/// text. Returns flat list of items, grouped visually by source via
/// the source pill on each row.
///
/// Bilingual search: when `bilingual.translated` is set, the request carries
/// both queries as `q` and `qAlt`. The server merges results and tags
/// translation-only matches with `via_translation: true`. The header chip
/// shows the user what we're also searching for.
///
/// Ranking + paging: a query is ranked by relevance (`sort=relevance`, bm25
/// with title/summary boosted) and paged with the server's keyset cursor, the
/// same way `IntelSourceItemsView` pages a single source. The first page also
/// asks for the capped total so the header can say "N of M" instead of
/// pretending the first 100 rows were the whole answer.
///
/// Semantic: the toggle above the results sends the query to
/// `/api/intel/semantic` (hybrid vector + full-text ranking) instead. That
/// answer is one bounded page — the header says "N of M" from the server's
/// meta — and a server without an embedding index says so (503), which is
/// shown as the reason, never as "no matches".
struct CrossSourceSearchView: View {
    let bilingual: BilingualQuery
    /// Full-text (false) or Semantic (true). Owned by `IntelTab` so a re-run
    /// history row / saved search can pick the mode it was recorded with, and
    /// so "Save as alert" knows which kind of rule to draft.
    @Binding var semantic: Bool

    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var items: [IntelItem] = []
    @State private var nextCursor: String?
    /// "31" / "10,000+" from page.total / page.total_gte; nil until the first
    /// page answers.
    @State private var totalLabel: String?
    @State private var loading = false
    @State private var loadingMore = false
    @State private var error: String?
    @State private var lastKey: String?

    private static let pageSize = 50

    /// Composite of (original, translated) so the search task re-fires when
    /// either side changes — e.g. when the translation resolves a beat after
    /// the user typed.
    private var taskKey: String { "\(bilingual.original)|\(bilingual.translated ?? "")|\(semantic)" }

    var body: some View {
        VStack(spacing: 0) {
            Picker("Search mode", selection: $semantic) {
                Text("Full-text").tag(false)
                Text("Semantic").tag(true)
            }
            .pickerStyle(.segmented)
            .padding(.horizontal, 14)
            .padding(.vertical, 6)
            if bilingual.hasTranslation && !semantic {
                translationBanner
            }
            content
        }
        .themedScreenBackground(theme)
        .task(id: taskKey) { await search() }
    }

    @ViewBuilder
    private var content: some View {
        if loading && items.isEmpty {
            ProgressView("Searching…")
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        } else if items.isEmpty {
            OfflineStateView(
                kind: .empty,
                title: semantic && error != nil
                    ? "Semantic search failed"
                    : "No matches for \"\(bilingual.original)\"",
                message: error,
                systemImage: "magnifyingglass"
            )
        } else {
            List {
                Section {
                    ForEach(items) { item in
                        NavigationLink(value: item) {
                            VStack(alignment: .leading, spacing: Space.xs) {
                                HStack(spacing: 6) {
                                    Text(item.source_id)
                                        .font(.caption2.monospaced())
                                        .foregroundStyle(theme.accent)
                                    if item.via_translation == true {
                                        BilingualBadge(style: .compact)
                                    }
                                    Spacer(minLength: 0)
                                }
                                IntelItemRow(item: item)
                            }
                        }
                        .simultaneousGesture(TapGesture().onEnded { commitSearch() })
                    }
                    if nextCursor != nil {
                        loadMoreRow
                    }
                } header: {
                    resultsCountHeader
                }
            }
            .compatInsetGroupedListStyle()
            .navigationDestination(for: IntelItem.self) { item in
                IntelDetail(uid: item.uid, fallbackTitle: item.title ?? item.uid)
            }
        }
    }

    /// Same affordance as `IntelSourceItemsView`: a visible "Load more" that
    /// also fires on its own when it scrolls into view, so a long result set
    /// streams in without the user having to tap for every page.
    private var loadMoreRow: some View {
        HStack {
            Spacer()
            if loadingMore { ProgressView() }
            else {
                Button("Load more") { Task { await loadMore() } }
                    .buttonStyle(.bordered)
            }
            Spacer()
        }
        .onAppear { Task { await loadMore() } }
    }

    /// "N of M results for "<query>"" — uses monospacedDigit so the count
    /// doesn't shift as more results stream in. M comes from the server's
    /// page.total / total_gte; while it is unknown we say only what we hold.
    private var resultsCountHeader: some View {
        HStack(spacing: 6) {
            Group {
                if let totalLabel {
                    Text("\(items.count) of \(totalLabel) result\(totalLabel == "1" ? "" : "s")")
                } else {
                    Text("\(items.count) result\(items.count == 1 ? "" : "s")")
                }
            }
            .font(.caption.bold().monospacedDigit())
            .foregroundStyle(theme.text)
            Text("for")
                .font(.caption)
                .foregroundStyle(theme.textMuted)
            Text("\"\(bilingual.original)\"")
                .font(.caption.monospaced())
                .foregroundStyle(theme.accent)
                .lineLimit(1)
                .truncationMode(.middle)
            Spacer(minLength: 0)
            if let error, !items.isEmpty {
                Text(error)
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .lineLimit(1)
            }
        }
        .textCase(nil)
    }

    /// "Also searching: <translated> [Apple Translated]" — surfaces the
    /// translated query to the user so they understand why extra results
    /// appeared.
    private var translationBanner: some View {
        HStack(spacing: 6) {
            Text("Also searching:")
                .font(.caption2)
                .foregroundStyle(theme.textMuted)
            Text(bilingual.translated ?? "")
                .font(.system(.caption, design: .monospaced))
                .foregroundStyle(theme.text)
                .lineLimit(1)
            BilingualBadge(style: .full)
            Spacer(minLength: 0)
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 6)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(theme.surfaceElevated.opacity(0.6))
    }

    /// Opening a result commits the search that found it (workspace history).
    private func commitSearch() {
        let q = bilingual.original.trimmingCharacters(in: .whitespaces)
        let n = totalLabel.flatMap { Int($0) } ?? items.count
        Task { await apiClient.api.recordSearch(kind: "intel",
            params: ["view": "search", "mode": semantic ? "semantic" : "fts", "q": q],
            resultCount: n) }
    }

    private func search() async {
        guard taskKey != lastKey else { return }
        lastKey = taskKey
        let trimmed = bilingual.original.trimmingCharacters(in: .whitespaces)
        if trimmed.isEmpty {
            items = []
            nextCursor = nil
            totalLabel = nil
            return
        }
        loading = true
        defer { loading = false }
        try? await Task.sleep(for: .milliseconds(250))    // debounce
        guard taskKey == lastKey else { return }
        if semantic {
            await semanticSearch(trimmed)
            return
        }
        do {
            let env = try await apiClient.api.intelItems(
                q: trimmed,
                qAlt: bilingual.translated,
                limit: Self.pageSize,
                cursor: nil,
                sort: .relevance,
                wantTotal: true
            )
            guard taskKey == lastKey else { return }      // superseded while in flight
            items = env.data
            nextCursor = env.page?.next_cursor
            totalLabel = env.page?.totalLabel
            error = nil
        } catch let err {
            error = err.localizedDescription
        }
    }

    /// One bounded page from /api/intel/semantic; no cursor (the server ranks
    /// a fixed candidate set), so the header carries its "N of M".
    private func semanticSearch(_ trimmed: String) async {
        do {
            let env = try await apiClient.api.intelSemantic(q: trimmed)
            guard taskKey == lastKey else { return }
            items = env.data
            nextCursor = nil
            totalLabel = env.meta?.total.map { $0.formatted() }
            error = nil
        } catch let err {
            guard taskKey == lastKey else { return }
            items = []
            nextCursor = nil
            totalLabel = nil
            error = SemanticErrorBody.message(err)
        }
    }

    private func loadMore() async {
        guard let cursor = nextCursor, !loading, !loadingMore else { return }
        loadingMore = true
        defer { loadingMore = false }
        let trimmed = bilingual.original.trimmingCharacters(in: .whitespaces)
        let key = taskKey
        do {
            let env = try await apiClient.api.intelItems(
                q: trimmed,
                qAlt: bilingual.translated,
                limit: Self.pageSize,
                cursor: cursor,
                sort: .relevance
            )
            guard key == taskKey else { return }           // query changed meanwhile
            items.append(contentsOf: env.data)
            nextCursor = env.page?.next_cursor
            error = nil
        } catch {
            // Keep the rows we have; say why the next page didn't come.
            self.error = "Couldn’t load more: \(error.localizedDescription)"
        }
    }
}
