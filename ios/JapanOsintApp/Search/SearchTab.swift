import SwiftUI

/// OSINT Search tab — the ported entity-pivot search. Query + 9 suggestions,
/// live SSE progress cards, completed history. Tap an entity chip to open its
/// profile; "pivot" starts a fresh investigation.
///
/// Look and motion follow docs/search-ui-osintsaas-spec.md §5: the warm
/// `SearchSkin`, one fat query bar with its buttons inside, a suggestion card
/// that drops under it, serif headings, phase-edged cards, and a warm fade that
/// runs edge to edge under a transparent navigation bar.
struct SearchTab: View {
    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var nav: MapNavigation
    @EnvironmentObject var auth: AuthSession
    /// The APP theme (this view sits above the skin override it installs).
    @Environment(\.theme) private var theme
    @Environment(\.horizontalSizeClass) private var hSize
    @Environment(\.colorScheme) private var colorScheme
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @StateObject private var store = SearchStore()

    /// "Save as alert" draft (moved from the removed Workspace › Queries
    /// screen); presented in the same `AlertEditor` the Alerts screen uses.
    @State private var alertDraft: AlertRule?

    @State private var query = ""
    @State private var suggestions: [String] = []
    /// Where each suggestion came from (`items[].source`: history / saved /
    /// service / llm), keyed by its text. Empty when the server named none.
    @State private var suggestSources: [String: String] = [:]
    @State private var suggestTask: Task<Void, Never>?
    /// Set from the last answer: true once the server shows it answers by
    /// retrieval. Until then every suggestion may be an LLM completion.
    @State private var suggestCheap = false
    /// The trimmed query `suggestions` answer ("" = none on show).
    @State private var suggestFor = ""
    /// The `suggestions` that are AI ideas (source "llm" on an expand answer).
    @State private var aiSuggestions: Set<String> = []
    /// Queries that have had their ONE expand=1 request — never a second.
    @State private var expandAsked: Set<String> = []
    @State private var expandTask: Task<Void, Never>?
    @State private var expanding = false
    /// In-band account of the list: a cut, or an expand that failed / added nothing.
    @State private var suggestNote: String?
    /// A typing pause this long (measured from the last keystroke) asks once
    /// with expand=1 for the LLM's extra ideas. Well above the 300 ms
    /// retrieval debounce, and only offered when the server answers by
    /// retrieval: otherwise every suggestion already is an LLM completion and
    /// the server ignores expand.
    private static let suggestExpandPauseNanos: UInt64 = 4_000_000_000
    /// True from the instant a query is submitted until the run is registered
    /// in `store.active` — see `auraIntensity`. Also drives the Investigate
    /// button's spinner and "Starting…".
    @State private var launching = false
    /// Opt-in: pause after each follow-up round to review the discovered
    /// entities (core/progress.h). Off = the run is exactly what it was.
    /// Driven by the Review-rounds square inside the bar.
    @State private var reviewRounds = false
    /// The bar's focus: paints its ring and opens the suggestion card.
    @FocusState private var barFocused: Bool
    /// `barFocused`, released 200 ms late, so a click on a card row (macOS
    /// may move focus first) still lands before the card closes.
    @State private var cardFocus = false
    /// Suggestion row picked with ↑ ↓ (hardware keyboard) or the pointer.
    @State private var selectedSuggestion: Int?
    /// Escape closed the card for the current text; the next keystroke reopens it.
    @State private var cardDismissed = false
    /// Cards keep their identity between Active and Completed, so the move
    /// animates as one card gliding (OSINTsaas LayoutGroup).
    @Namespace private var runSpace

    /// Input FORMATS to try (OSINTsaas "Quick Search Templates"). A tap fills
    /// the field; nothing runs until the user submits. Same list as the web.
    private static let examples = [
        "info@example.com", "8.8.8.8", "example.com", "+81 3-1234-5678",
        "Toyota Motor Corporation", "東京都千代田区丸の内",
    ]

    private var skin: SearchSkin { SearchSkin.resolve(colorScheme) }

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 14) {
                    queryBlock
                    if trimmedQuery.isEmpty {
                        exampleChips.transition(.opacity)
                    }
                    if let e = store.lastError {
                        Text(e).font(.caption).foregroundColor(theme.danger)
                    }

                    if !store.active.isEmpty {
                        listHeading("Active", symbol: "clock", count: store.active.count, pulsing: true)
                            .padding(.top, Space.sm)
                        ForEach(store.active) { item in runLink(item) }
                    }
                    if !store.completed.isEmpty {
                        listHeading("Completed", symbol: "magnifyingglass", count: store.completed.count, pulsing: false)
                            .padding(.top, Space.sm)
                        ForEach(store.completed) { item in runLink(item) }
                    }
                    if store.active.isEmpty && store.completed.isEmpty {
                        emptyState.transition(.opacity.combined(with: .offset(y: 20)))
                    }
                }
                .padding(Space.lg)
                .frame(maxWidth: 1032)
                .frame(maxWidth: .infinity)
                // Every change below is the server's (a run registered, a run
                // finished, a suggestion answer): animate it, never invent it.
                .animation(.easeOut(duration: 0.3), value: store.active.map(\.id))
                .animation(.easeOut(duration: 0.3), value: store.completed.map(\.id))
                .animation(SearchMotion.fade(reduceMotion), value: trimmedQuery.isEmpty)
            }
            .scrollDismissesKeyboard(.interactively)
            // The living background (see SearchAuraBackground). Not
            // `themedScreenBackground`, which paints a flat surface: the aura
            // needs that surface UNDER it (it composites onto it and its
            // corners fall back to it), so the two are stacked here instead.
            // Edge to edge, under the status bar and the navigation bar.
            .scrollContentBackground(.hidden)
            .background {
                ZStack {
                    skin.bg
                    SearchAuraBackground(intensity: auraIntensity)
                }
                .ignoresSafeArea()
            }
            .navigationTitle("Search")
            // No grey bar backing when content scrolls under the title: the
            // warm fade stays unbroken to the top of the screen.
            .compatClearNavBarBackground()
            .toolbar {
                // Roadmap 38 — reach the (server-synced) search history. Re-run
                // a past query straight from the row, on the surface for the
                // row's OWN kind (`MapNavigation.rerunSearch`): an osint row is
                // an investigation here, an intel row goes to the Intel search,
                // an entity row to the Entities browser where there is one.
                // Anything else is left alone rather than replayed as an LLM
                // investigation it never was.
                ToolbarItem(placement: .compatPrimary) {
                    NavigationLink {
                        SearchHistoryView(onRerun: { entry in
                            _ = nav.rerunSearch(kind: entry.kind,
                                                params: entry.params,
                                                entitiesReachable: entitiesReachable)
                        })
                    } label: {
                        Image(systemName: "clock.arrow.circlepath")
                    }
                    .accessibilityLabel("Search history")
                }
                // Turn the query being typed into a "Describe it in words"
                // alert rule. A finished or running investigation offers the
                // same from its context menu (`runLink`).
                if canCreateAlerts {
                    ToolbarItem(placement: .compatPrimary) {
                        Button {
                            alertDraft = AlertRule.draft(mode: "llm", q: "", nlQuery: trimmedQuery)
                        } label: {
                            Image(systemName: "bell.badge")
                        }
                        .disabled(trimmedQuery.isEmpty)
                        .accessibilityLabel("Save as alert")
                    }
                }
            }
            .sheet(item: $alertDraft) { rule in
                // A sheet is outside the Search skin: it keeps the app palette.
                AlertEditor(rule: rule, onSave: { _ in alertDraft = nil })
                    .environment(\.theme, theme)
                    .environment(\.searchSkin, nil)
            }
        }
        // The Search skin, scoped to this tab and the screens it pushes.
        .environment(\.searchSkin, skin)
        .environment(\.theme, skin.themed(theme))
        .tint(skin.fill)
        .onChange(of: query) { _, q in
            // Debounce: 300 ms once the server has shown it answers by
            // retrieval (history, saved searches, service index — meta.retrieval
            // in the reply), 3 s otherwise, because without an embedding server
            // every suggestion is still a full LLM completion. Cancel any
            // in-flight wait on each keystroke so a new one restarts the clock;
            // short/empty queries clear immediately.
            //
            // A keystroke also cancels any expand=1 request in flight (its
            // answer is for an older query), and the long pause below is part
            // of the same task, so it restarts with every keystroke too.
            cardDismissed = false
            suggestTask?.cancel()
            expandTask?.cancel(); expandTask = nil; expanding = false
            let trimmed = q.trimmingCharacters(in: .whitespaces)
            guard trimmed.count >= 3 else { clearSuggestions(); return }
            suggestTask = Task {
                let debounce: UInt64 = suggestCheap ? 300_000_000 : 3_000_000_000
                try? await Task.sleep(nanoseconds: debounce)
                if Task.isCancelled { return }
                let env: SuggestEnvelope
                do {
                    env = try await apiClient.api.searchSuggestEnvelope(q)
                } catch {
                    // A failed request is not "no suggestions": say so. (A
                    // keystroke cancels this task; that is not a failure.)
                    if Task.isCancelled { return }
                    clearSuggestions()
                    suggestNote = "Suggestions could not be loaded: \(error.localizedDescription)"
                    return
                }
                if Task.isCancelled { return }
                let cheap = env.meta?.retrieval != nil
                suggestCheap = cheap
                suggestions = env.suggestions
                suggestSources = Self.sources(env)
                aiSuggestions = []
                suggestNote = nil
                suggestFor = trimmed
                // The long pause: still this query once the pause has passed
                // since the last keystroke → ask the model, once (startExpand
                // refuses a query already asked).
                guard cheap, Self.suggestExpandPauseNanos > debounce else { return }
                try? await Task.sleep(nanoseconds: Self.suggestExpandPauseNanos - debounce)
                if Task.isCancelled { return }
                startExpand(trimmed)
            }
        }
        .onChange(of: suggestions) { _, _ in selectedSuggestion = nil }
        .onChange(of: barFocused) { _, focused in
            if focused {
                cardFocus = true
            } else {
                Task {
                    try? await Task.sleep(nanoseconds: 200_000_000)
                    if !barFocused { cardFocus = false }
                }
            }
        }
        // Query handed in by an App Intent / Siri / Shortcuts / the share-queue
        // drain (via IntentRouter → MapNavigation). Consume on arrival and on
        // any later hand-off while the tab is already showing.
        .onChange(of: nav.pendingSearchQuery) { _, q in consumePendingSearch(q) }
        .task { consumePendingSearch(nav.pendingSearchQuery) }
        // Streams whose run already finished are left open by the backend, so
        // they hang here forever; drop them when the tab goes away. NOT
        // `cancelAll()`: this also fires when the tab is pushed into
        // SearchRunDetailView, and that screen renders the still-running
        // stream — cancelling it would freeze the investigation the user just
        // opened.
        .onDisappear { store.cancelFinishedStreams() }
    }

    // MARK: Query bar + suggestion card

    /// The bar, with the suggestion card dropping 8 pt under it. The card
    /// floats over the content below (zIndex), so nothing reflows when it
    /// opens or closes.
    private var queryBlock: some View {
        SearchQueryBar(
            text: $query,
            focused: $barFocused,
            reviewRounds: $reviewRounds,
            busy: launching,
            prompt: "email, IP, domain, name, vessel IMO…",
            onSubmit: submitFromBar,
            onMove: moveSelection,
            onTab: tabExpand,
            onEscape: escapeCard
        )
        .frame(maxWidth: .infinity)
        .overlay(alignment: .bottom) {
            if showsSuggestCard {
                SearchSuggestCard(
                    rows: suggestRows,
                    selected: selectedSuggestion,
                    canExpand: canExpand,
                    expanding: expanding,
                    note: suggestNote,
                    onRun: { s in Task { await run(s) } },
                    onExpand: { startExpand(trimmedQuery) },
                    onHover: { i in selectedSuggestion = i }
                )
                .frame(maxWidth: 1000)
                .fixedSize(horizontal: false, vertical: true)
                // Top of the card 8 pt below the bar's bottom edge.
                .alignmentGuide(.bottom) { d in d[.top] - 8 }
                .transition(reduceMotion ? AnyTransition.opacity : AnyTransition.dropdown)
            }
        }
        .animation(SearchMotion.drop(reduceMotion), value: showsSuggestCard)
        .animation(SearchMotion.fade(reduceMotion), value: suggestions)
        .zIndex(10)
    }

    /// Open while the bar has focus and there is something to show for the
    /// query on screen: rows, the "More ideas" offer, the model being asked,
    /// or an in-band note (a cut list, a failed request).
    private var showsSuggestCard: Bool {
        cardFocus && !cardDismissed && trimmedQuery.count >= 3
            && (!suggestions.isEmpty || canExpand || expanding || suggestNote != nil)
    }

    private var suggestRows: [SuggestRow] {
        suggestions.map { s in
            SuggestRow(text: s, source: aiSuggestions.contains(s) ? "llm" : suggestSources[s])
        }
    }

    private static func sources(_ env: SuggestEnvelope) -> [String: String] {
        var out: [String: String] = [:]
        for item in env.items ?? [] {
            if let src = item.source, out[item.text] == nil { out[item.text] = src }
        }
        return out
    }

    /// Return / Investigate: a row picked with the keyboard runs that row;
    /// otherwise the typed query runs.
    private func submitFromBar() {
        if showsSuggestCard, let i = selectedSuggestion, suggestions.indices.contains(i) {
            let s = suggestions[i]
            Task { await run(s) }
        } else {
            let q = query
            guard !q.trimmingCharacters(in: .whitespaces).isEmpty else { return }
            Task { await run(q) }
        }
    }

    private func moveSelection(_ delta: Int) -> Bool {
        guard showsSuggestCard, !suggestions.isEmpty else { return false }
        let n = suggestions.count
        let next = ((selectedSuggestion ?? (delta > 0 ? -1 : n)) + delta + n) % n
        selectedSuggestion = next
        return true
    }

    private func tabExpand() -> Bool {
        guard canExpand else { return false }
        startExpand(trimmedQuery)
        return true
    }

    private func escapeCard() -> Bool {
        guard showsSuggestCard else { return false }
        cardDismissed = true
        selectedSuggestion = nil
        return true
    }

    /// Kick off a handed-in query exactly once, clearing the hand-off slot so it
    /// can't replay on the next view update.
    private func consumePendingSearch(_ q: String?) {
        guard let q, !q.trimmingCharacters(in: .whitespaces).isEmpty else { return }
        nav.pendingSearchQuery = nil
        Task { await run(q) }
    }

    // MARK: Headings, empty state, examples

    /// Serif list heading with its glyph in the accent and the count; the
    /// Active heading pulses while runs work.
    private func listHeading(_ title: LocalizedStringKey, symbol: String, count: Int, pulsing: Bool) -> some View {
        HStack(spacing: Space.sm) {
            Image(systemName: symbol)
                .font(.system(size: 18, weight: .semibold))
                .foregroundStyle(skin.fill)
                .accessibilityHidden(true)
            Text(title)
                .font(SearchSkin.sectionTitle)
                .foregroundStyle(skin.text)
            Text(verbatim: "(\(count))")
                .font(SearchSkin.sectionTitle)
                .foregroundStyle(skin.textMuted)
                .contentTransition(.numericText(value: Double(count)))
        }
        .searchPulse(pulsing)
        .accessibilityElement(children: .combine)
        .accessibilityAddTraits(.isHeader)
    }

    /// OSINTsaas ClaudeEmptyState: icon tile, title, one line.
    private var emptyState: some View {
        VStack(spacing: Space.sm) {
            IconTile(systemImage: "magnifyingglass")
                .padding(.bottom, Space.xs)
            Text("No investigations yet.")
                .font(SearchSkin.emptyTitle).foregroundStyle(skin.text)
            Text("Enter an entity in the search field to begin.")
                .font(.footnote).foregroundStyle(skin.textMuted)
                .multilineTextAlignment(.center)
        }
        .frame(maxWidth: .infinity)
        .padding(.vertical, Space.xl)
        .padding(.horizontal, Space.lg)
        .background(RoundedRectangle(cornerRadius: 12, style: .continuous).fill(skin.card))
        .overlay(RoundedRectangle(cornerRadius: 12, style: .continuous).strokeBorder(skin.border, lineWidth: 1))
        .shadow(color: .black.opacity(0.05), radius: 1, y: 1)
        .frame(maxWidth: 448)
        .frame(maxWidth: .infinity)
        .padding(.top, Space.xl)
    }

    /// Example formats, centred under the bar; a tap fills the field and runs
    /// nothing.
    private var exampleChips: some View {
        VStack(spacing: Space.sm) {
            Text("Try")
                .font(.caption)
                .foregroundStyle(skin.textMuted)
            CenteredFlowLayout(spacing: Space.sm) {
                ForEach(Self.examples, id: \.self) { ex in
                    Button { query = ex } label: {
                        Text(ex).font(.subheadline.weight(.medium)).lineLimit(1)
                            .padding(.horizontal, Space.md).padding(.vertical, Space.xs)
                            .background(skin.fill.opacity(0.1), in: Capsule())
                            .overlay(Capsule().strokeBorder(skin.fill.opacity(0.2), lineWidth: 1))
                            .foregroundStyle(skin.textAccent)
                    }
                    .buttonStyle(.plain)
                    .accessibilityHint("Fills the search field with this example")
                }
            }
        }
        .frame(maxWidth: .infinity)
        .padding(.top, Space.xs)
    }

    private func runLink(_ item: SearchStore.Run) -> some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            runNavLink(item)
            if item.snapshot?.awaiting_user_action == true, let review = item.snapshot?.review {
                EntityReviewSection(requestId: item.id, review: review, api: apiClient.api)
            }
        }
    }

    private func runNavLink(_ item: SearchStore.Run) -> some View {
        NavigationLink {
            SearchRunDetailView(id: item.id, store: store,
                                onPivot: { q in Task { await run(q) } })
        } label: {
            SearchRunCard(run: item)
        }
        .buttonStyle(.plain)
        .matchedGeometryEffect(id: item.id, in: runSpace)
        .transition(.cardIn)
        .contextMenu {
            if canCreateAlerts {
                Button {
                    alertDraft = AlertRule.draft(mode: "llm", q: "", nlQuery: item.query)
                } label: {
                    Label("Save as alert", systemImage: "bell.badge")
                }
            }
        }
    }

    /// The server refuses alert-rule creation below analyst (same test as
    /// `SavedSearchesView.canCreateAlerts`), so a viewer is not offered it.
    private var canCreateAlerts: Bool {
        switch auth.me?.tenant?.role {
        case "owner", "admin", "analyst": return true
        default: return false
        }
    }

    /// The Entities browser exists only on the sidebar layout (same test as
    /// `RootView.shell`).
    private var entitiesReachable: Bool {
        #if os(macOS)
        return true
        #else
        return hSize == .regular
        #endif
    }

    /// How lit the background is. A run in flight drives it to full; otherwise
    /// it idles low but never off, so the tab still breathes.
    ///
    /// `launching` covers the gap between the user hitting return and the
    /// server's first progress frame landing in `store.active` — a second or
    /// two of network on a cold call. Without it the tab sits inert at exactly
    /// the moment the user is waiting for a sign that anything happened.
    private var auraIntensity: Double {
        (launching || !store.active.isEmpty) ? 1.0 : 0.0
    }

    private var trimmedQuery: String { query.trimmingCharacters(in: .whitespaces) }

    /// "More ideas" is offered for the query on show, when the server answers
    /// by retrieval, and only until that query has had its one expand request.
    private var canExpand: Bool {
        suggestCheap && !suggestFor.isEmpty && suggestFor == trimmedQuery
            && !expandAsked.contains(suggestFor) && !expanding
    }

    private func clearSuggestions() {
        suggestions = []
        suggestSources = [:]
        aiSuggestions = []
        suggestFor = ""
        suggestNote = nil
        selectedSuggestion = nil
    }

    /// The one expand=1 request for `q` — from "More ideas", Tab or the long
    /// pause. A query already asked is refused; a keystroke cancels the Task
    /// (and with it the request), and an answer for anything but the current
    /// query is dropped. Nothing here records search history.
    private func startExpand(_ q: String) {
        guard q.count >= 3, q == suggestFor, suggestCheap, !expandAsked.contains(q) else { return }
        expandAsked.insert(q)
        expandTask?.cancel()
        expanding = true
        expandTask = Task {
            let result: Result<SuggestEnvelope, Error>
            do {
                let env = try await apiClient.api.searchSuggestExpanded(q)
                result = .success(env)
            } catch {
                result = .failure(error)
            }
            if Task.isCancelled || q != trimmedQuery { return }
            expanding = false
            expandTask = nil
            let env: SuggestEnvelope
            switch result {
            case .success(let v): env = v
            case .failure(let e):
                suggestNote = "The model could not be asked for more ideas: \(ServerError.message(e))"
                return
            }
            suggestions = env.suggestions
            suggestSources = Self.sources(env)
            aiSuggestions = Set((env.items ?? []).filter { $0.source == "llm" }.map(\.text))
            if let m = env.meta, m.truncated == true, let shown = m.shown, let total = m.candidates {
                suggestNote = "Showing \(shown) of \(total) suggestions (the list is cut at \(m.cut_at ?? shown))."
            } else if let llm = env.meta?.llm, llm != "included" {
                suggestNote = "More ideas: \(llm)."
            } else {
                suggestNote = nil
            }
        }
    }

    private func run(_ q: String) async {
        clearSuggestions()
        barFocused = false
        launching = true
        defer { launching = false }
        await store.start(q, api: apiClient.api, review: reviewRounds)
        query = ""
    }
}

private struct SearchRunCard: View {
    let run: SearchStore.Run
    /// Inside the skin override: accent = terra cotta, text = skin text.
    @Environment(\.theme) private var theme
    @Environment(\.searchSkin) private var skinOpt
    @Environment(\.horizontalSizeClass) private var hSize
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    private let cardEntityLimit = 4
    private let cardServiceLimit = 8

    private var skin: SearchSkin { skinOpt ?? .dark }
    private var regular: Bool { hSize == .regular }

    var body: some View {
        let s = run.snapshot
        let isError = s?.phase == "error"
        // A run still in `active` (not finished, not errored) is doing live
        // work — show a spinning indicator so progress reads as ongoing even
        // while the determinate bar dwells on a stage.
        let isWorking = !run.finished && !isError
        let phase = run.finished && !isError ? "completed" : (s?.phase ?? "queued")
        let pct = s?.progress_percent ?? 0
        let frac = CGFloat(max(0, min(100, pct)) / 100.0)
        VStack(alignment: .leading, spacing: Space.sm) {
            // OSINTsaas phase row: loader in a fixed 28 pt slot, phase glyph
            // and label (pulsing while the run works), percent. When the run
            // ends the loader leaves and the row closes up over its slot.
            HStack(spacing: 6) {
                if isWorking {
                    RunLoader()
                        .frame(width: 28, height: 28)
                        .transition(.opacity)
                }
                Image(systemName: searchPhaseSymbol(isError ? "error" : phase))
                    .font(.system(size: 18, weight: .semibold))
                    .foregroundStyle(isError ? theme.danger : run.finished ? theme.success : skin.fill)
                    .symbolEffect(.pulse, options: .repeating, isActive: isWorking && !reduceMotion)
                    .contentTransition(.symbolEffect(.replace))
                Text(stageLabel(s) + roundSuffix(s))
                    .font(.body.weight(.semibold))
                    .foregroundStyle(isError ? theme.danger : skin.text)
                    .lineLimit(1)
                    .id(stageLabel(s))
                    .transition(.opacity)
                    .searchPulse(isWorking)
                Spacer()
                if !run.finished {
                    // The server's progress_percent; digits roll between frames.
                    Text("\(Int(pct))%")
                        .font(.caption.monospacedDigit())
                        .foregroundColor(isError ? theme.danger : skin.textMuted)
                        .contentTransition(.numericText(value: pct))
                        .transition(.opacity)
                }
            }
            .animation(.easeOut(duration: 0.3), value: isWorking)
            .animation(.easeInOut(duration: 0.3), value: stageLabel(s))
            queryTitle(s?.query ?? run.query)
                .font(SearchSkin.queryTitle)
                .foregroundColor(skin.text)
                .lineLimit(1)
            if !run.finished {
                // 8 pt track, accent fill at the server's percent; the fill
                // eases between backend jumps instead of snapping.
                Capsule()
                    .fill(skin.isDark ? skin.panel : skin.border)
                    .frame(height: 8)
                    .overlay(alignment: .leading) {
                        GeometryReader { g in
                            Capsule()
                                .fill(isError ? theme.danger : skin.fill)
                                .frame(width: g.size.width * frac)
                        }
                    }
                    .animation(.easeInOut(duration: 0.3), value: pct)
                    .transition(.opacity)
                    .accessibilityElement()
                    .accessibilityLabel("Progress")
                    .accessibilityValue("\(Int(pct)) percent")
            }
            if s == nil && isWorking {
                // Starting: no snapshot yet. Shape only, never a number.
                VStack(alignment: .leading, spacing: 6) {
                    SkeletonBar(widthFraction: 0.66, index: 0)
                    SkeletonBar(widthFraction: 0.5, index: 1)
                    SkeletonBar(widthFraction: 0.83, index: 2)
                }
            }
            HStack {
                Spacer()
                Image(systemName: "chevron.right")
                    .font(.caption2).foregroundColor(skin.textMuted)
            }
            // Entities with their type icon, then every service with its own
            // live status mark (queued / running / done / empty / needs key /
            // failed / skipped) — the OSINTsaas card at a glance.
            let ents = Array(((s?.entities ?? []) + (s?.discovered_entities ?? [])).prefix(cardEntityLimit))
            if !ents.isEmpty {
                FlowLayout(spacing: 6) {
                    ForEach(ents) { e in
                        EntityTypePill(entity: e, discovered: e.discovered_by != nil)
                            .transition(.chipPop)
                    }
                }
                .animation(.easeOut(duration: 0.18), value: ents.map(\.id))
            }
            let svcs = s?.services ?? []
            if !svcs.isEmpty {
                FlowLayout(spacing: 8) {
                    ForEach(Array(svcs.prefix(cardServiceLimit))) { sv in
                        HStack(spacing: 3) {
                            ServiceStatusMark(status: sv.status)
                            Text(sv.displayName).font(.caption2.monospaced()).lineLimit(1)
                                .foregroundColor(skin.textMuted)
                        }
                        .accessibilityElement(children: .combine)
                    }
                    if svcs.count > cardServiceLimit {
                        Text("+\(svcs.count - cardServiceLimit)").font(.caption2).foregroundColor(skin.textMuted)
                    }
                }
            }
        }
        // 24 / 24 / 16 on regular width, 16 all round on a phone; the 4 pt
        // edge sits inside the leading padding.
        .padding(.top, regular ? Space.xl : Space.lg)
        .padding(.bottom, Space.lg)
        .padding(.horizontal, regular ? Space.xl : Space.lg)
        .padding(.leading, 2)
        .background(RoundedRectangle(cornerRadius: 12, style: .continuous).fill(skin.card))
        // Phase-coloured left edge (OSINTsaas `border-l-4` cardVariants).
        .overlay(alignment: .leading) {
            UnevenRoundedRectangle(topLeadingRadius: 12, bottomLeadingRadius: 12, style: .continuous)
                .fill(searchPhaseTint(isError ? "error" : phase, theme: theme))
                .frame(width: 4)
                .animation(.easeInOut(duration: 0.5), value: phase)
        }
        // An error card must not look like a success: it keeps a red outline.
        .overlay(
            RoundedRectangle(cornerRadius: 12, style: .continuous)
                .strokeBorder(theme.danger.opacity(isError ? 0.4 : 0), lineWidth: 1)
        )
        .shadow(color: .black.opacity(skin.isDark ? 0.35 : 0.10), radius: 12, y: 10)
        .shadow(color: .black.opacity(skin.isDark ? 0.25 : 0.06), radius: 5, y: 4)
        .animation(.easeOut(duration: 0.3), value: run.finished)
    }

    /// OSINTsaas splits "original → AI context" queries with an arrow glyph.
    private func queryTitle(_ q: String) -> Text {
        let parts = q.components(separatedBy: " → ")
        guard parts.count > 1 else { return Text(q) }
        var out = Text(parts[0])
        for p in parts.dropFirst() {
            out = out + Text("  ") + Text(Image(systemName: "arrow.right")).foregroundColor(skin.textMuted) + Text("  ") + Text(p)
        }
        return out
    }

    /// Current-stage title via the shared PipelineStage map (covers all phases,
    /// unlike the old 6-case switch).
    private func stageLabel(_ s: SearchSnapshot?) -> String {
        if s?.phase == "error" { return "Error" }
        if s?.phase == "cancelled" { return "Cancelled" }
        if let cur = pipelineStages(for: s).first(where: { $0.state == .current })?.stage {
            return cur.title
        }
        return PipelineStage.completed.title
    }
    private func roundSuffix(_ s: SearchSnapshot?) -> String {
        guard let r = s?.current_round, r > 0 else { return "" }
        return " · round \(r)/\(s?.max_rounds ?? 5)"
    }
}

struct FlowChips: View {
    let items: [String]
    /// Items shown as AI suggestions (sparkles, accent, dashed capsule).
    var marked: Set<String> = []
    let onTap: (String) -> Void
    @Environment(\.theme) private var theme
    var body: some View {
        FlowLayout(spacing: 6) {
            ForEach(Array(items.enumerated()), id: \.element) { i, s in
                let ai = marked.contains(s)
                Button { onTap(s) } label: {
                    HStack(spacing: 3) {
                        if ai { Image(systemName: "sparkles").font(.caption2) }
                        Text(s).font(.caption2).lineLimit(1)
                    }
                    .padding(.horizontal, Space.sm).padding(.vertical, Space.xs)
                    .background(Capsule().stroke(ai ? theme.accent.opacity(0.5) : theme.textMuted.opacity(0.4),
                                                 style: StrokeStyle(lineWidth: 1, dash: ai ? [3] : [])))
                    .foregroundColor(ai ? theme.accent : theme.textMuted)
                }
                .buttonStyle(.plain)   // avoid macOS default button chrome behind the chip
                .accessibilityLabel(ai ? "AI suggestion: \(s)" : s)
                // OSINTsaas SearchAutocomplete rows: slide in from x -20,
                // staggered index × 0.05 s.
                .transition(.rowIn)
                .animation(.easeOut(duration: 0.2).delay(Double(min(i, 10)) * 0.05), value: items)
            }
        }
    }
}

/// Minimal wrapping layout (iOS 16+ Layout) so chips flow to multiple lines.
struct FlowLayout: Layout {
    var spacing: CGFloat = 6
    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let maxW = proposal.width ?? .infinity
        var x: CGFloat = 0, y: CGFloat = 0, lineH: CGFloat = 0
        for v in subviews {
            let s = v.sizeThatFits(.unspecified)
            if x + s.width > maxW { x = 0; y += lineH + spacing; lineH = 0 }
            x += s.width + spacing; lineH = max(lineH, s.height)
        }
        return CGSize(width: maxW == .infinity ? x : maxW, height: y + lineH)
    }
    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        var x = bounds.minX, y = bounds.minY, lineH: CGFloat = 0
        for v in subviews {
            let s = v.sizeThatFits(.unspecified)
            if x + s.width > bounds.maxX { x = bounds.minX; y += lineH + spacing; lineH = 0 }
            v.place(at: CGPoint(x: x, y: y), proposal: ProposedViewSize(s))
            x += s.width + spacing; lineH = max(lineH, s.height)
        }
    }
}
