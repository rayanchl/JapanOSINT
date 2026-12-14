import SwiftUI

struct LayersTab: View {
    @EnvironmentObject var settings: AppSettings
    @EnvironmentObject var registry: LayerRegistry
    @Environment(\.theme) private var theme

    @State private var searchText = ""
    @State private var collapsed: Set<String> = []

    @State private var showFilters = false
    @State private var selectedCategories: Set<String> = []
    @State private var activity: ActivityChoice = .all
    /// Country scope off: list every country's layers.
    @State private var showAllCountries = false

    enum ActivityChoice: String, FilterChoice {
        case all, active, inactive
        var id: String { rawValue }
        var label: String { rawValue.capitalized }
    }

    var body: some View {
        NavigationStack {
            List {
                Section {
                    HStack {
                        Button("All on") {
                            Haptics.tap(.medium)
                            settings.enableAll(scopedLayers.map(\.id))
                        }
                        .buttonStyle(.bordered)
                        Button("All off", role: .destructive) {
                            Haptics.tap(.medium)
                            settings.disableAll()
                        }
                        .buttonStyle(.bordered)
                        Spacer()
                        Text("\(settings.activeLayerIds.count) active")
                            .font(.caption.monospacedDigit())
                            .foregroundStyle(theme.textMuted)
                    }
                }

                // Country scope: the country under the Map tab's centre and
                // its land + maritime neighbours; global layers always show.
                Section {
                    Toggle("Show all countries", isOn: $showAllCountries)
                } header: {
                    HStack {
                        Image(systemName: "globe")
                            .accessibilityHidden(true)
                        Text(countryHeader)
                        Spacer()
                        if !showAllCountries, outOfScopeCount > 0 {
                            Text("\(outOfScopeCount) hidden")
                                .font(.caption2.monospacedDigit())
                                .foregroundStyle(theme.textMuted)
                        }
                    }
                }

                if !activeLayers.isEmpty {
                    Section("Active (\(activeLayers.count))") {
                        ForEach(activeLayers) { layer in
                            LayerRow(layer: layer)
                        }
                    }
                }

                // Enabled layers outside the country scope: still drawn on
                // the map, so still listed — never silently dropped.
                if !activeElsewhere.isEmpty {
                    Section("Active elsewhere (\(activeElsewhere.count))") {
                        ForEach(activeElsewhere) { layer in
                            LayerRow(layer: layer)
                        }
                    }
                }

                // Client-side map overlays (not server layers): rain radar,
                // GFS wind, Himawari clouds, camera previews.
                Section {
                    WorldOverlayToggles()
                } header: {
                    Text("Map overlays")
                } footer: {
                    Text("Drawn by the app from public weather tiles and the engine's wind grid. Long-press the map for a region dossier.")
                }

                if registry.isLoading && registry.layers.isEmpty {
                    Section { ProgressView("Loading layers…") }
                } else if let err = registry.lastError, registry.layers.isEmpty {
                    Section {
                        Text(err)
                            .font(.caption)
                            .foregroundStyle(theme.danger)
                    }
                }

                ForEach(grouped, id: \.category) { group in
                    Section {
                        if !collapsed.contains(group.category) {
                            ForEach(group.layers) { layer in
                                LayerRow(layer: layer)
                            }
                            // Pin the WebSocket-driven live vehicles toggle
                            // inside Transport so it sits next to the
                            // train/subway/bus layers it complements.
                            // The server sends the category lowercase
                            // ("transport"); compare without regard to case.
                            if group.category.lowercased() == "transport" {
                                LiveVehiclesRow()
                            }
                        }
                    } header: {
                        Button {
                            toggleCollapse(group.category)
                        } label: {
                            HStack {
                                Image(systemName: collapsed.contains(group.category)
                                      ? "chevron.right" : "chevron.down")
                                    .accessibilityHidden(true)   // state is the button's value
                                Text(group.category)
                                    .font(.subheadline.bold())
                                Spacer()
                                Text("\(group.layers.count)")
                                    .font(.caption2.monospacedDigit())
                                    .foregroundStyle(theme.textMuted)
                            }
                            .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)
                        .accessibilityLabel("\(group.category), \(group.layers.count) layers")
                        .accessibilityValue(collapsed.contains(group.category) ? "Collapsed" : "Expanded")
                        .accessibilityHint("Double tap to \(collapsed.contains(group.category) ? "expand" : "collapse")")
                    }
                }
            }
            .compatInsetGroupedListStyle()
            .themedScreenBackground(theme)
            .searchable(text: $searchText, prompt: "Search layers")
            .navigationTitle("Layers (\(filteredLayers.count))")
            .toolbar {
                ToolbarItem(placement: .compatPrimary) {
                    FilterToolbarButton(isActive: filtersAreActive) {
                        showFilters = true
                    }
                }
            }
            .sheet(isPresented: $showFilters) { filtersSheet }
            .refreshable {
                await registry.reload(baseURL: settings.backendBaseURL)
            }
        }
    }

    // MARK: - Filtering

    private var filtersAreActive: Bool {
        !selectedCategories.isEmpty || activity != .all
    }

    private var availableCategories: [String] {
        var counts: [String: Int] = [:]
        for l in registry.layers { counts[l.categoryLabel, default: 0] += 1 }
        return counts.keys.sorted {
            counts[$0]! == counts[$1]! ? $0 < $1 : counts[$0]! > counts[$1]!
        }
    }

    private func toggleCategory(_ c: String) {
        if selectedCategories.contains(c) { selectedCategories.remove(c) }
        else { selectedCategories.insert(c) }
    }

    private var filtersSheet: some View {
        FilterSheet(
            isActive: filtersAreActive,
            onReset: {
                selectedCategories.removeAll()
                activity = .all
            },
            onDone: { showFilters = false }
        ) {
            FilterSegmentedSection(title: "Activity", selection: $activity)
            FilterMultiSelectSection(
                title: "Category",
                items: availableCategories,
                emptyText: "No layers loaded",
                label: { $0 },
                count: { c in registry.layers.filter { $0.categoryLabel == c }.count },
                isSelected: { selectedCategories.contains($0) },
                toggle: { toggleCategory($0) }
            )
        }
    }

    /// Visible layers come straight from `registry.layers` — the server-side
    /// `STRIP_LAYER_IDS` filter (routes/layers.js) already removed every
    /// ingredient, rollup, and UX-merge id, so iOS doesn't filter again.
    private var filteredLayers: [LayerDef] {
        let q = searchText.trimmingCharacters(in: .whitespaces).lowercased()
        return registry.layers.filter { layer in
            if !selectedCategories.isEmpty,
               !selectedCategories.contains(layer.categoryLabel) { return false }
            switch activity {
            case .all:      break
            case .active:   if !settings.activeLayerIds.contains(layer.id) { return false }
            case .inactive: if settings.activeLayerIds.contains(layer.id)  { return false }
            }
            if !q.isEmpty {
                let hit = layer.name.lowercased().contains(q)
                    || layer.id.lowercased().contains(q)
                    || (layer.category ?? "").lowercased().contains(q)
                if !hit { return false }
            }
            return true
        }
    }

    /// Active layers shown above the category breakdown for quick access.
    /// Honors the search filter so it stays in sync with the rest of the list.
    private var activeLayers: [LayerDef] {
        scopedLayers
            .filter { settings.activeLayerIds.contains($0.id) }
            .sorted { $0.name < $1.name }
    }

    // MARK: - Country scope

    /// nil = list everything (toggle on, or the active country unknown).
    private var scope: Set<String>? {
        showAllCountries ? nil : registry.activeScope
    }

    /// `filteredLayers` limited to the active country, its neighbours and
    /// global layers (`LayerDef.isInScope`, same rule as the site).
    private var scopedLayers: [LayerDef] {
        let s = scope
        return filteredLayers.filter { $0.isInScope(s) }
    }

    private var outOfScopeCount: Int {
        let s = scope
        return filteredLayers.filter { !$0.isInScope(s) }.count
    }

    /// Enabled layers outside the scope — listed in their own section.
    private var activeElsewhere: [LayerDef] {
        let s = scope
        return filteredLayers
            .filter { settings.activeLayerIds.contains($0.id) && !$0.isInScope(s) }
            .sorted { $0.name < $1.name }
    }

    private var countryHeader: String {
        if registry.activeCountryError != nil {
            return "Country not obtained — showing every layer"
        }
        return registry.activeCountry?.label ?? "Open the Map to set the country"
    }

    /// Sections in the server's order: a category sits where `/api/layers`
    /// first mentions it (`registry.categoryOrder`, the taxonomy order of
    /// `core/layers.def`). No category name is listed here — a hardcoded order
    /// only ever covered the names someone remembered to add, and sent every
    /// other server category to an alphabetical tail. A category the registry
    /// has no position for (it cannot happen for a label taken from the same
    /// response) sorts last, alphabetically, so the output stays deterministic.
    private var grouped: [(category: String, layers: [LayerDef])] {
        var rank: [String: Int] = [:]
        for (i, c) in registry.categoryOrder.enumerated() where rank[c] == nil {
            rank[c] = i
        }
        return Dictionary(grouping: scopedLayers, by: \.categoryLabel)
            .map { (category: $0.key, layers: $0.value.sorted { $0.name < $1.name }) }
            .sorted { lhs, rhs in
                let lr = rank[lhs.category] ?? Int.max
                let rr = rank[rhs.category] ?? Int.max
                if lr != rr { return lr < rr }
                return lhs.category < rhs.category
            }
    }

    private func toggleCollapse(_ cat: String) {
        if collapsed.contains(cat) { collapsed.remove(cat) }
        else { collapsed.insert(cat) }
    }
}

struct LayerRow: View {
    let layer: LayerDef
    @EnvironmentObject var settings: AppSettings
    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var registry: LayerRegistry
    @EnvironmentObject var nav: MapNavigation
    @EnvironmentObject var stats: FeatureStats
    @EnvironmentObject var playback: PlaybackState
    @Environment(\.theme) private var theme

    // Camera-discovery trigger state, only used when this row hosts the
    // `cameras` layer.
    @State private var triggering = false
    @State private var triggerError: String?
    @State private var lastTriggered: Date?

    @State private var isExpanded = false
    @State private var chevronToken: Int = 0

    var isActive: Bool { settings.activeLayerIds.contains(layer.id) }
    var hostsCameraDiscovery: Bool { layer.id == "cameras" }
    var followers: [String] { settings.followers(of: layer.id) }
    var hasFollowers: Bool { !followers.isEmpty }
    var hasLivePositionsToggle: Bool {
        layer.id == "unified-trains" || layer.id == "unified-subways" || layer.id == "unified-buses"
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            header
            if isExpanded {
                expandedBody
            }
        }
        .padding(.vertical, 2)
        // No animation on expand: prevents the header (icon/title/switch)
        // from jittering as SwiftUI interpolates the row's height during
        // the expanded body's appearance.
        .animation(nil, value: isExpanded)
    }

    /// Single-line compact header: icon · name · source/feature counts ·
    /// dropdown chevron · activation toggle. Always-on chevron lets the
    /// user inspect any layer (sources list, etc.) without having to
    /// activate it first.
    private var header: some View {
        HStack(spacing: 10) {
            Image(systemName: registry.symbol(for: layer.id))
                .font(.title3)
                .foregroundStyle(registry.color(for: layer.id))
                .frame(width: 28, height: 28)
                .accessibilityHidden(true)   // the layer name follows

            HStack(spacing: 4) {
                Text(registry.displayName(for: layer))
                    .font(.subheadline)
                    .lineLimit(1)
                if let n = layer.sources?.count, n > 0 {
                    Text("·").font(.caption2).foregroundStyle(theme.textMuted)
                    Text("\(n)")
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
                if let count = stats.count(for: layer.id) {
                    Text("·").font(.caption2).foregroundStyle(theme.textMuted)
                    Text(stats.serverBoundNote(for: layer.id) ?? "\(count.formatted())")
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                } else if let n = layer.recordsGeocoded {
                    // Not fetched yet: show the server's own measured count
                    // of geocoded rows (nil from the server = not measured,
                    // and then nothing is shown — never a made-up 0).
                    Text("·").font(.caption2).foregroundStyle(theme.textMuted)
                    Text("\(n.formatted())")
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
                // v2 taxonomy badge: the declared modality. Absent when the
                // server sent null — an undeclared layer shows no badge
                // rather than a guessed one.
                if let m = layer.renderModality.label {
                    Label(m, systemImage: layer.renderModality.symbol)
                        .font(.caption2.weight(.medium))
                        .labelStyle(.titleAndIcon)
                        .foregroundStyle(theme.textMuted)
                        .padding(.horizontal, 6)
                        .padding(.vertical, 2)
                        .background(theme.surfaceElevated, in: Capsule())
                        .accessibilityLabel(
                            layer.dataType.map { "\(m), \($0)" } ?? m)
                }
                if layer.isLiveOnly && playback.isReplaying {
                    Text("Live only · hidden")
                        .font(.caption2.weight(.medium))
                        .foregroundStyle(theme.textMuted)
                        .padding(.horizontal, 6)
                        .padding(.vertical, 2)
                        .background(theme.surfaceElevated, in: Capsule())
                }
            }
            Spacer()
            chevronIndicator
            Toggle("", isOn: Binding(
                get: { isActive },
                set: { _ in settings.toggleLayer(layer.id) }
            ))
            .labelsHidden()
            // `.labelsHidden()` strips the label from VoiceOver too, so without
            // this the switch announces itself as an unnamed "switch button".
            .accessibilityLabel("Show \(registry.displayName(for: layer)) on the map")
        }
        .contentShape(Rectangle())
        .onTapGesture {
            isExpanded.toggle()
            chevronToken += 1
        }
    }

    /// Static chevron — fades out then in (via SF Symbol replace transition)
    /// when `chevronToken` changes. Token is bumped explicitly on tap so the
    /// animation runs only here, not on the rest of the row.
    private var chevronIndicator: some View {
        Image(systemName: isExpanded ? "chevron.up" : "chevron.down")
            .font(.caption.weight(.semibold))
            .foregroundStyle(theme.textMuted)
            .frame(width: 24, height: 24)
            .contentTransition(.symbolEffect(.replace))
            .animation(.easeInOut(duration: 0.2), value: chevronToken)
            // The row's disclosure lives on an `.onTapGesture`, which VoiceOver
            // cannot reach. Publishing the chevron as a button with an action
            // makes expanding a layer possible without sighted tapping.
            .accessibilityLabel(isExpanded ? "Hide layer details" : "Show layer details")
            .accessibilityAddTraits(.isButton)
            .accessibilityAction {
                isExpanded.toggle()
                chevronToken += 1
            }
    }

    /// Order: sources first (always useful, even when layer is off), then
    /// active-only sections (features, then opacity at the bottom).
    @ViewBuilder
    private var expandedBody: some View {
        VStack(alignment: .leading, spacing: 12) {
            if let sources = layer.sources, !sources.isEmpty {
                sourcesSection(sources)
            }
            if isActive && (hasFollowers || hostsCameraDiscovery || hasLivePositionsToggle) {
                featuresSection
            }
            if isActive {
                opacitySection
            }
        }
        .padding(.top, 4)
        // Skip the implicit fade/scale that would otherwise animate the
        // Slider's thumb position from left edge → real value during expand.
        .transition(.identity)
    }

    // MARK: - Sections

    private var opacitySection: some View {
        VStack(alignment: .leading, spacing: 4) {
            sectionLabel("OPACITY")
            HStack(spacing: 6) {
                Image(systemName: "circle.lefthalf.filled")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .accessibilityHidden(true)   // decorative slider affordance
                Slider(
                    value: Binding(
                        get: { settings.opacity(for: layer.id) },
                        set: { settings.setOpacity($0, for: layer.id) }
                    ),
                    in: 0...1
                )
                .accessibilityLabel("Layer opacity")
                .accessibilityValue("\(Int(settings.opacity(for: layer.id) * 100)) percent")
                Text("\(Int(settings.opacity(for: layer.id) * 100))%")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .monospacedDigit()
                    .frame(width: 36, alignment: .trailing)
            }
        }
    }

    private var featuresSection: some View {
        VStack(alignment: .leading, spacing: 6) {
            sectionLabel("FEATURES")
            ForEach(followers, id: \.self) { followerId in
                Toggle(isOn: Binding(
                    get: { settings.followerEnabled(followerId) },
                    set: { _ in settings.toggleFollowerOptOut(followerId, parentId: layer.id) }
                )) {
                    HStack(spacing: 6) {
                        Image(systemName: registry.symbol(for: followerId))
                            .font(.caption)
                            .foregroundStyle(theme.accent)
                            .frame(width: 18)
                            .accessibilityHidden(true)   // toggle title follows
                        Text("Show \(LayerRegistry.displayName(forId: followerId).lowercased())")
                            .font(.caption)
                    }
                }
                .toggleStyle(.themedCheckbox)
            }
            switch layer.id {
            case "unified-trains":
                livePositionsToggle(
                    isOn: $settings.liveTrainsEnabled,
                    symbol: "tram.fill",
                    title: "Show train live positions"
                )
            case "unified-subways":
                livePositionsToggle(
                    isOn: $settings.liveSubwaysEnabled,
                    symbol: "tram.fill",
                    title: "Show subway live positions"
                )
            case "unified-buses":
                livePositionsToggle(
                    isOn: $settings.liveBusesEnabled,
                    symbol: "bus.fill",
                    title: "Show bus live positions"
                )
            default:
                EmptyView()
            }
            if hostsCameraDiscovery {
                cameraDiscoverySection
            }
        }
    }

    @ViewBuilder
    private func livePositionsToggle(
        isOn: Binding<Bool>,
        symbol: String,
        title: String
    ) -> some View {
        Toggle(isOn: isOn) {
            HStack(spacing: 6) {
                Image(systemName: symbol)
                    .font(.caption)
                    .foregroundStyle(theme.accent)
                    .frame(width: 18)
                    .accessibilityHidden(true)   // toggle title follows
                Text(title).font(.caption)
            }
        }
        .toggleStyle(.themedCheckbox)
    }

    private func sourcesSection(_ sources: [LayerSourceRef]) -> some View {
        let bySource = stats.sources(for: layer.id) ?? [:]
        return VStack(alignment: .leading, spacing: 6) {
            sectionLabel("SOURCES (\(sources.count))")
            VStack(spacing: 1) {
                ForEach(sources) { src in
                    Button {
                        nav.showSource(src.id)
                    } label: {
                        HStack(spacing: 6) {
                            Text(src.name ?? src.id)
                                .font(.caption)
                                .foregroundStyle(theme.text)
                                .lineLimit(1)
                            Spacer()
                            if let n = bySource[src.id] {
                                Text("\(n.formatted())")
                                    .font(.caption2.monospacedDigit().bold())
                                    .foregroundStyle(theme.text)
                                    .padding(.horizontal, 5)
                                    .padding(.vertical, 1)
                                    .background(registry.color(for: layer.id).opacity(0.18),
                                                in: Capsule())
                            }
                            if let t = src.type {
                                Text(t)
                                    .font(.caption2)
                                    .foregroundStyle(theme.textMuted)
                            }
                            if src.free == false {
                                Image(systemName: "key.fill")
                                    .font(.caption2)
                                    .foregroundStyle(theme.warning)
                                    // The key glyph is the ONLY thing marking a
                                    // paid/keyed source, so it needs a label.
                                    .accessibilityLabel("Requires an API key")
                            }
                            Image(systemName: "chevron.right")
                                .font(.caption2)
                                .foregroundStyle(theme.textMuted)
                                .accessibilityHidden(true)   // navigation affordance
                        }
                        .padding(.vertical, 6)
                        .padding(.horizontal, 8)
                        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: 6))
                    }
                    .buttonStyle(.plain)
                }
            }
        }
    }

    private func sectionLabel(_ text: String) -> some View {
        Text(text)
            .font(.caption2.weight(.semibold))
            .foregroundStyle(theme.textMuted)
            .tracking(0.5)
    }

    /// Inline trigger for `/api/data/cameras/trigger`. Only rendered under the
    /// `cameras` layer when active so users have a single camera-related row.
    private var cameraDiscoverySection: some View {
        VStack(alignment: .leading, spacing: 4) {
            if let last = lastTriggered {
                HStack {
                    Spacer()
                    Text("ran \(relative(last))")
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                }
            }
            HStack {
                Button {
                    Task { await runDiscovery() }
                } label: {
                    HStack(spacing: 4) {
                        if triggering {
                            ProgressView().controlSize(.mini)
                        } else {
                            Image(systemName: "arrow.triangle.2.circlepath")
                                .accessibilityHidden(true)   // button title follows
                        }
                        Text(triggering ? "Discovering…" : "Run discovery")
                    }
                    .font(.subheadline.weight(.medium))
                }
                .buttonStyle(.borderedProminent)
                .controlSize(.small)
                .disabled(triggering)
                Spacer()
            }
            if let err = triggerError {
                Text(err)
                    .font(.caption2)
                    .foregroundStyle(theme.danger)
                    .lineLimit(2)
            }
        }
        .padding(.top, 2)
    }

    private func runDiscovery() async {
        triggering = true
        triggerError = nil
        defer { triggering = false }
        do {
            try await apiClient.api.triggerCameraDiscovery()
            lastTriggered = Date()
        } catch {
            triggerError = error.localizedDescription
        }
    }

    private func relative(_ d: Date) -> String {
        let f = RelativeDateTimeFormatter()
        f.unitsStyle = .abbreviated
        return f.localizedString(for: d, relativeTo: Date())
    }
}

/// Virtual layer row that drives the WebSocket-fed live vehicle annotations.
/// Lives in the same list as backend-defined layers so users have one mental
/// model for "what's on the map."
struct LiveVehiclesRow: View {
    @EnvironmentObject var settings: AppSettings
    @EnvironmentObject var ws: WebSocketClient
    @Environment(\.theme) private var theme

    var body: some View {
        HStack(spacing: 10) {
            ZStack {
                Circle()
                    .fill(theme.accentAlt.opacity(settings.liveCarriagesEnabled ? 0.85 : 0.25))
                    .frame(width: 28, height: 28)
                // Tram icon since this controls carriages (trains / subways /
                // buses) only — planes ride the unified-flights layer toggle
                // now and ships have no live source.
                Image(systemName: "tram.fill")
                    .font(.caption)
                    .foregroundStyle(.white)
                    .accessibilityHidden(true)   // "Live carriages" label follows
            }

            VStack(alignment: .leading, spacing: 1) {
                Text("Live carriages")
                    .font(.subheadline)
                // Not-connected is muted rather than red: the realtime channel
                // is an enhancement, and `WebSocketClient.statusLabel` says
                // which of "off / idle / connecting / unavailable" it is
                // instead of the blanket "offline" this used to claim.
                HStack(spacing: 4) {
                    Circle()
                        .fill(ws.isConnected ? theme.success : theme.textMuted)
                        .frame(width: 6, height: 6)
                    Text(ws.statusLabel)
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                }
            }
            Spacer()
            Toggle("", isOn: $settings.liveCarriagesEnabled)
                .labelsHidden()
        }
        .padding(.vertical, 2)
    }
}
