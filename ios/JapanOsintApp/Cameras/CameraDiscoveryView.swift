import SwiftUI
import MapKit
import Combine

struct CameraDiscoveryView: View {
    let onShowOnMap: (CLLocationCoordinate2D, GeoFeature) -> Void

    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var ws: WebSocketClient
    @EnvironmentObject var saved: SavedStore
    @EnvironmentObject var registry: LayerRegistry
    @Environment(\.theme) private var theme

    @State private var events: [CameraEvent] = []
    @State private var liveIds: Set<String> = []
    @State private var feedCursor: String? = nil
    /// How many events this tab keeps in memory. The live-push path trims the
    /// oldest rows past this cap; "Load older" raises it by exactly what the
    /// page returned, so a page the user just spent a request on can never be
    /// trimmed straight back off (see `loadMore`).
    @State private var retentionCap = 2000
    /// Oldest events the cap has dropped. Surfaced in `retentionNotice` — a
    /// bounded view has to say how much of how much it is showing, and rows
    /// must not just quietly vanish off the old end.
    @State private var trimmedByCap = 0
    @State private var loadingMore = false
    @State private var triggering = false
    @State private var triggerError: String?
    @State private var loadMoreError: String?
    @State private var subscription: AnyCancellable?
    @State private var seeded = false
    /// The REST backfill threw. This — not the WebSocket — is what "offline"
    /// means on this tab.
    @State private var seedFailed = false
    @State private var selectedFeature: GeoFeature?
    @State private var searchText = ""

    @State private var mode: Mode = .list
    @State private var columns: Int = 2
    @State private var feedAvailability: FeedAvailability = .all
    @State private var selectedChannels: Set<String> = []
    @State private var showFilters: Bool = false
    @State private var cameraPosition: MapCameraPosition = CameraDiscoveryView.japanRegion

    private static let japanRegion: MapCameraPosition = .region(
        MKCoordinateRegion(
            center: CLLocationCoordinate2D(latitude: 36.2, longitude: 138.25),
            span: MKCoordinateSpan(latitudeDelta: 14, longitudeDelta: 14)
        )
    )

    enum Mode: String, CaseIterable, Identifiable {
        case list, grid, map
        var id: String { rawValue }
        var label: String { rawValue.capitalized }
    }

    enum FeedAvailability: String, FilterChoice {
        case all, has, none
        var id: String { rawValue }
        var label: String {
            switch self {
            case .all:  return "All"
            case .has:  return "Has feed"
            case .none: return "No feed"
            }
        }
    }

    var body: some View {
        Group {
            // Offline means the REST backfill FAILED — not "the push socket
            // isn't up". The discovery feed is seeded and paged over REST, so
            // a down/disabled WebSocket is irrelevant here; keying off it made
            // the tab claim the backend was unreachable while it was answering.
            if events.isEmpty && seedFailed {
                OfflineStateView(retry: { Task { await reseed() } })
            } else {
                contentView
            }
        }
        .themedScreenBackground(theme)
        // Map mode reclaims the large-title space so the map gets the full
        // viewport — the title would otherwise overlap pins on first appear.
        // List/Grid keep the standard collapsing large title.
        .navigationTitle(mode == .map ? "" : "Cameras")
        .compatInlineTitle(mode == .map)
        .searchable(
            text: $searchText,
            placement: .compatDrawer,
            prompt: "Search cameras"
        )
        .toolbar {
            ToolbarItem(placement: .compatPrimary) {
                FilterToolbarButton(isActive: filtersAreActive) {
                    showFilters = true
                }
            }
            ToolbarItem(placement: .compatPrimary) {
                Button {
                    Task { await trigger() }
                } label: {
                    if triggering {
                        ProgressView().controlSize(.mini)
                    } else {
                        Image(systemName: "play.circle.fill")
                    }
                }
                .disabled(triggering)
                .accessibilityLabel(triggering ? "Running discovery…" : "Re-run discovery")
            }
            if !events.isEmpty {
                ToolbarItem(placement: .compatPrimary) {
                    Button("Clear") { events.removeAll(); trimmedByCap = 0 }
                }
            }
        }
        .task {
            subscribe()
            await seed()
        }
        .onDisappear { subscription?.cancel() }
        .sheet(item: $selectedFeature) { feat in
            NavigationStack { featurePopup(for: feat, showsMiniMap: true) }
                .compatSheetSizing(.medium)
        }
        .sheet(isPresented: $showFilters) { filtersSheet }
    }

    // MARK: - Content dispatch

    @ViewBuilder
    private var contentView: some View {
        switch mode {
        case .list: listView
        case .grid: gridView
        case .map:  mapWithPicker
        }
    }

    private var modePicker: some View {
        Picker("Mode", selection: $mode) {
            ForEach(Mode.allCases) { m in
                Text(m.label).tag(m)
            }
        }
        .pickerStyle(.segmented)
        .padding(.horizontal)
        .padding(.top, Space.sm)
        .padding(.bottom, Space.sm)
    }

    private var columnsPicker: some View {
        HStack(spacing: Space.sm) {
            Text("Columns")
                .font(.caption)
                .foregroundStyle(theme.textMuted)
            Picker("Columns", selection: $columns) {
                Text("2").tag(2)
                Text("3").tag(3)
            }
            .pickerStyle(.segmented)
            .frame(maxWidth: 120)
        }
        .frame(maxWidth: .infinity)   // centered under the mode picker
        .padding(.horizontal)
        .padding(.bottom, Space.sm)
    }

    private var gridColumns: [GridItem] {
        Array(repeating: GridItem(.flexible(), spacing: 10), count: columns)
    }

    // MARK: - List

    private var listView: some View {
        ScrollView {
            LazyVStack(spacing: Space.sm) {
                modePicker
                CameraVisualSearchPanel()
                if events.isEmpty {
                    emptyState
                } else if filteredEvents.isEmpty {
                    noMatchView
                }
                ForEach(filteredEvents.reversed()) { ev in
                    listCard(ev)
                }
                feedFooter
            }
            .padding(.horizontal)
            .padding(.bottom)
        }
    }

    // MARK: - Grid

    private var gridView: some View {
        ScrollView {
            VStack(spacing: 0) {
                modePicker
                columnsPicker
                if events.isEmpty {
                    emptyState.padding(.top, 40)
                } else if filteredEvents.isEmpty {
                    noMatchView.padding(.top, 40)
                } else {
                    LazyVGrid(columns: gridColumns, spacing: 10) {
                        ForEach(filteredEvents.reversed()) { ev in
                            gridCard(ev)
                        }
                    }
                    .padding(.horizontal)
                    .padding(.bottom, 10)
                    feedFooter
                }
            }
        }
    }

    /// What this tab is actually showing, said out loud: how many events are
    /// on screen out of how many are loaded, how many the retention cap has
    /// dropped, and whether the server still has older pages. The window is
    /// allowed to be bounded; it is not allowed to be bounded silently.
    private var retentionNotice: String {
        var parts: [String] = []
        let shown = filteredEvents.count
        if shown != events.count { parts.append("\(shown) shown") }
        parts.append("\(events.count) loaded")
        if trimmedByCap > 0 {
            parts.append("\(trimmedByCap) oldest dropped at the \(retentionCap)-row cap")
        }
        if feedCursor != nil { parts.append("more history available") }
        return parts.joined(separator: " · ")
    }

    @ViewBuilder
    private var feedFooter: some View {
        if !events.isEmpty {
            Text(retentionNotice)
                .font(.caption2)
                .foregroundStyle(theme.textMuted)
                .multilineTextAlignment(.center)
                .frame(maxWidth: .infinity)
                .padding(.top, 6)
                .accessibilityLabel("Camera feed window: \(retentionNotice)")
        }
        if feedCursor != nil {
            Button {
                Task { await loadMore() }
            } label: {
                HStack(spacing: 6) {
                    if loadingMore { ProgressView().scaleEffect(0.7) }
                    Text(loadingMore ? "Loading…" : "Load older")
                        .font(.caption)
                }
                .frame(maxWidth: .infinity)
                .padding(.vertical, Space.sm)
            }
            .buttonStyle(.bordered)
            .controlSize(.small)
            .disabled(loadingMore)
            .padding(.top, Space.xs)
            if let loadMoreError {
                Text(loadMoreError)
                    .font(.caption2)
                    .foregroundStyle(theme.danger)
                    .multilineTextAlignment(.center)
                    .frame(maxWidth: .infinity)
                    .accessibilityLabel("Failed to load older cameras: \(loadMoreError)")
            }
        }
    }

    // MARK: - Map

    private var mapWithPicker: some View {
        VStack(spacing: 0) {
            modePicker
            mapView
        }
    }

    @ViewBuilder
    private var mapView: some View {
        Map(position: $cameraPosition) {
            // Pre-filtered to placeable events + a @MapContentBuilder helper so
            // the content resolves unambiguously as `some MapContent` (mirrors
            // MapTab). An inline `if let` here makes the content optional and
            // collapses Map's initializer resolution onto its no-content overload.
            ForEach(mappableEvents, id: \.id) { ev in
                cameraAnnotation(ev)
            }
        }
        .mapStyle(.standard(elevation: .realistic))
        .mapControls {
            MapPitchToggle()
            MapCompass()
        }
        .onAppear { fitToFiltered() }
        .onChange(of: filteredEvents.count) { _, _ in fitToFiltered() }
        .overlay(alignment: .center) {
            if filteredEvents.isEmpty {
                Text(events.isEmpty
                     ? "No cameras yet — tap the play icon to run discovery."
                     : "No cameras match the current filters.")
                    .font(.caption)
                    .foregroundStyle(theme.text)
                    .multilineTextAlignment(.center)
                    .padding(10)
                    .background(.regularMaterial, in: RoundedRectangle(cornerRadius: Radius.md))
                    .padding(.horizontal, Space.xxl)
            }
        }
    }

    /// Fit camera to the currently visible (filtered) cameras. Falls back to
    /// the Japan-wide region whenever the filter result is empty so the
    /// previous zoom doesn't get stuck on a stale subset.
    private func fitToFiltered() {
        let coords: [(Double, Double)] = filteredEvents.compactMap { ev in
            guard let lat = ev.lat, let lon = ev.lon else { return nil }
            return (lat, lon)
        }
        guard !coords.isEmpty else {
            cameraPosition = CameraDiscoveryView.japanRegion
            return
        }
        let lats = coords.map(\.0)
        let lons = coords.map(\.1)
        guard let minLat = lats.min(), let maxLat = lats.max(),
              let minLon = lons.min(), let maxLon = lons.max() else { return }
        let center = CLLocationCoordinate2D(
            latitude: (minLat + maxLat) / 2,
            longitude: (minLon + maxLon) / 2
        )
        let span = MKCoordinateSpan(
            latitudeDelta: max(0.05, (maxLat - minLat) * 1.4),
            longitudeDelta: max(0.05, (maxLon - minLon) * 1.4)
        )
        cameraPosition = .region(MKCoordinateRegion(center: center, span: span))
    }

    // MARK: - Cards

    private func listCard(_ ev: CameraEvent) -> some View {
        let isLive = liveIds.contains(ev.id)
        return VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 6) {
                if isLive {
                    Text("NEW")
                        .font(.caption2.bold())
                        .padding(.horizontal, 6).padding(.vertical, 2)
                        .background(theme.success, in: Capsule())
                        .foregroundStyle(.white)
                } else if let kind = ev.kind, kind != "historical" {
                    Text(kind.uppercased())
                        .font(.caption2.bold())
                        .padding(.horizontal, 6).padding(.vertical, 2)
                        .background(badgeColor(kind), in: Capsule())
                        .foregroundStyle(.white)
                }
                Text(ev.title ?? ev.id)
                    .font(.subheadline.bold())
                    .lineLimit(1)
                Spacer()
                if let ts = ev.timestamp {
                    Text(ts).font(.caption2).foregroundStyle(theme.textMuted)
                }
            }

            CameraFeedView(
                directSnapshotURLString: ev.snapshot_url,
                pageURLString: ev.url,
                youtubeID: ev.propString("youtube_id"),
                hlsURLString: ev.propString("hls_url"),
                discoveryChannel: ev.firstDiscoveryChannel,
                cameraUID: ev.id,
                originalPageURLString: ev.propString("original_page_url"),
                style: .compact,
                showsHeader: false
            )

            if let url = ev.url {
                Text(url)
                    .font(.system(.caption2, design: .monospaced))
                    .foregroundStyle(theme.textMuted)
                    .lineLimit(1)
            }

            HStack(spacing: Space.lg) {
                if let lat = ev.lat, let lon = ev.lon {
                    Text(String(format: "%.4f, %.4f", lat, lon))
                        .font(.system(.caption2, design: .monospaced))
                        .foregroundStyle(theme.textMuted)
                    Spacer()
                    iconButton(
                        systemName: saved.contains(id: savedId(ev)) ? "star.fill" : "star",
                        tint: saved.contains(id: savedId(ev)) ? theme.warning : theme.textMuted,
                        accessibility: saved.contains(id: savedId(ev)) ? "Remove from saved" : "Save"
                    ) {
                        toggleSaved(ev)
                    }
                    iconButton(
                        systemName: "mappin.and.ellipse",
                        tint: theme.textMuted,
                        accessibility: "Show on map"
                    ) {
                        onShowOnMap(
                            CLLocationCoordinate2D(latitude: lat, longitude: lon),
                            feature(from: ev)
                        )
                    }
                } else {
                    Spacer()
                    iconButton(
                        systemName: saved.contains(id: savedId(ev)) ? "star.fill" : "star",
                        tint: saved.contains(id: savedId(ev)) ? theme.warning : theme.textMuted,
                        accessibility: saved.contains(id: savedId(ev)) ? "Remove from saved" : "Save"
                    ) {
                        toggleSaved(ev)
                    }
                }
            }
        }
        .padding(10)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
        .contentShape(RoundedRectangle(cornerRadius: Radius.md))
        .onTapGesture {
            Haptics.selection()
            selectedFeature = feature(from: ev)
        }
    }

    /// Compact thumbnail-first card for grid mode. Wraps `CameraFeedView` so
    /// the same resolver runs (live YouTube / image / snapshot fallback) but
    /// without the inline metadata footer the list card carries.
    private func gridCard(_ ev: CameraEvent) -> some View {
        VStack(alignment: .leading, spacing: 0) {
            CameraFeedView(
                directSnapshotURLString: ev.snapshot_url,
                pageURLString: ev.url,
                youtubeID: ev.propString("youtube_id"),
                hlsURLString: ev.propString("hls_url"),
                discoveryChannel: ev.firstDiscoveryChannel,
                cameraUID: ev.id,
                originalPageURLString: ev.propString("original_page_url"),
                style: .compact,
                showsHeader: false
            )
            VStack(alignment: .leading, spacing: 2) {
                Text(ev.title ?? ev.id)
                    .font(.caption.bold())
                    .foregroundStyle(theme.text)
                    .lineLimit(2, reservesSpace: true)
                if let ch = ev.firstDiscoveryChannel {
                    Text(ch)
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                        .lineLimit(1)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(Space.sm)
        }
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
        .contentShape(RoundedRectangle(cornerRadius: Radius.md))
        .onTapGesture {
            Haptics.selection()
            selectedFeature = feature(from: ev)
        }
    }

    private var emptyState: some View {
        OfflineStateView(
            kind: .empty,
            title: "No cameras stored yet.",
            message: "Tap “Re-run discovery” to scan now.",
            systemImage: "video.slash"
        )
    }

    private var noMatchView: some View {
        // HIG-native "no results" state; themed to match the palette.
        ContentUnavailableView {
            Label("No matches", systemImage: "line.3.horizontal.decrease.circle")
                .foregroundStyle(theme.text)
        } description: {
            Text(searchText.isEmpty
                 ? "No cameras match the current filters."
                 : "No cameras match \"\(searchText)\"")
                .foregroundStyle(theme.textMuted)
        }
    }

    private func iconButton(
        systemName: String,
        tint: Color,
        accessibility: String,
        action: @escaping () -> Void
    ) -> some View {
        Button(action: action) {
            Image(systemName: systemName)
                .font(.body)
                .frame(width: 28, height: 28)
                .foregroundStyle(tint)
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(accessibility)
    }

    // MARK: - Filtering

    private var filtersAreActive: Bool {
        !selectedChannels.isEmpty || feedAvailability != .all
    }

    /// Filtered events that actually carry a coordinate — the only ones the map
    /// can place. Keeps the map ForEach content unconditional (see `mapView`).
    private var mappableEvents: [CameraEvent] {
        filteredEvents.filter { $0.lat != nil && $0.lon != nil }
    }

    /// One camera pin. Extracted as `@MapContentBuilder` so its return type is
    /// concretely `some MapContent` — the same shape MapTab uses.
    @MapContentBuilder
    private func cameraAnnotation(_ ev: CameraEvent) -> some MapContent {
        // Fully qualified: the app defines its own `Annotation` (the analyst
        // note DTO in Models+Roadmap), which shadows MapKit's here and makes the
        // content fail to conform to MapContent.
        MapKit.Annotation(
            ev.title ?? ev.id,
            coordinate: CLLocationCoordinate2D(latitude: ev.lat ?? 0,
                                               longitude: ev.lon ?? 0),
            anchor: .bottom
        ) {
            Button {
                selectedFeature = feature(from: ev)
            } label: {
                mapPinView(
                    symbol: registry.symbol(for: "cameras"),
                    color: registry.color(for: "cameras")
                )
            }
            // The pin glyph is `.accessibilityHidden` (it is the same camera
            // symbol on every pin), so the button needs its own name.
            .accessibilityLabel(ev.title ?? ev.id)
            .accessibilityHint("Double tap to open this camera")
        }
    }

    /// Apply search + source-channel + feed-availability filters. Search hay
    /// includes channel + title + URL so users can pivot from the filter
    /// chips back to a free-text query without losing matches.
    private var filteredEvents: [CameraEvent] {
        let q = searchText.trimmingCharacters(in: .whitespaces).lowercased()
        return events.filter { ev in
            if !selectedChannels.isEmpty {
                guard let ch = ev.firstDiscoveryChannel,
                      selectedChannels.contains(ch) else { return false }
            }
            switch feedAvailability {
            case .all:  break
            case .has:  if !eventHasFeed(ev) { return false }
            case .none: if eventHasFeed(ev)  { return false }
            }
            if !q.isEmpty {
                let hay = [ev.title, ev.url, ev.id, ev.kind, ev.snapshot_url, ev.firstDiscoveryChannel]
                    .compactMap { $0 }
                    .joined(separator: " ")
                    .lowercased()
                if !hay.contains(q) { return false }
            }
            return true
        }
    }

    /// Mirrors `CameraFeedView`'s render decision so the "Has feed" filter
    /// agrees with what the cards will actually show. Calls the same resolver
    /// the view uses; `.linkOnly` is the only mode that produces the "No
    /// in-app feed" card.
    ///
    /// The eight embed-blocked discovery channels (skylinewebcams, earthcam,
    /// webcamtaxi, …) now land in `.linkOnly` rather than pointing at a
    /// backend snapshot route that does not exist, so they correctly count as
    /// "No feed" here instead of claiming a feed that never rendered.
    private func eventHasFeed(_ ev: CameraEvent) -> Bool {
        let m = CameraFeedResolver.resolve(
            directHint: ev.snapshot_url,
            pageHint: ev.url,
            youtubeID: ev.propString("youtube_id"),
            hlsHint: ev.propString("hls_url"),
            discoveryChannel: ev.firstDiscoveryChannel,
            cameraUID: ev.id
        )
        if case .linkOnly = m { return false }
        return true
    }

    private var availableChannels: [(channel: String, count: Int)] {
        var counts: [String: Int] = [:]
        for ev in events {
            guard let ch = ev.firstDiscoveryChannel else { continue }
            counts[ch, default: 0] += 1
        }
        return counts.map { ($0.key, $0.value) }
            .sorted { $0.count == $1.count ? $0.channel < $1.channel : $0.count > $1.count }
    }

    private func toggleChannel(_ ch: String) {
        if selectedChannels.contains(ch) {
            selectedChannels.remove(ch)
        } else {
            selectedChannels.insert(ch)
        }
    }

    // MARK: - Filters sheet

    private var filtersSheet: some View {
        FilterSheet(
            isActive: filtersAreActive,
            onReset: {
                selectedChannels.removeAll()
                feedAvailability = .all
            },
            onDone: { showFilters = false }
        ) {
            FilterSegmentedSection(title: "Feed availability", selection: $feedAvailability)
            FilterMultiSelectSection(
                title: "Camera source",
                items: availableChannels.map(\.channel),
                emptyText: "No sources yet",
                label: { $0 },
                count: { ch in availableChannels.first { $0.channel == ch }?.count ?? 0 },
                isSelected: { selectedChannels.contains($0) },
                toggle: { toggleChannel($0) }
            )
        }
    }

    // MARK: - Feature / saved bridges (unchanged)

    /// Build a synthetic GeoFeature from a CameraEvent so the existing
    /// `featurePopup(for:)` dispatcher can render the same CameraPopup the
    /// map uses.
    private func feature(from ev: CameraEvent) -> GeoFeature {
        var props: [String: AnyCodable] = ev.properties ?? [:]
        if props["name"] == nil, let t = ev.title              { props["name"] = AnyCodable(t) }
        if props["snapshot_url"] == nil, let s = ev.snapshot_url { props["snapshot_url"] = AnyCodable(s) }
        if props["url"] == nil, let u = ev.url                 { props["url"] = AnyCodable(u) }
        if props["timestamp"] == nil, let ts = ev.timestamp    { props["timestamp"] = AnyCodable(ts) }
        let coord = (ev.lat != nil && ev.lon != nil)
            ? CLLocationCoordinate2D(latitude: ev.lat!, longitude: ev.lon!)
            : CLLocationCoordinate2D(latitude: 0, longitude: 0)
        return GeoFeature(
            id: ev.id,
            layerId: "camera-discovery",
            geometry: .point(coord),
            properties: props
        )
    }

    private func savedId(_ ev: CameraEvent) -> String {
        "camera-discovery|\(ev.id)"
    }

    private func toggleSaved(_ ev: CameraEvent) {
        let id = savedId(ev)
        if saved.contains(id: id) {
            saved.remove(id: id)
            return
        }
        guard let lat = ev.lat, let lon = ev.lon else { return }
        var props: [String: AnyCodable] = [:]
        if let t = ev.title         { props["title"] = AnyCodable(t) }
        if let s = ev.snapshot_url  { props["snapshot_url"] = AnyCodable(s) }
        if let u = ev.url           { props["url"] = AnyCodable(u) }
        if let ts = ev.timestamp    { props["timestamp"] = AnyCodable(ts) }
        let item = SavedItem(
            id: id,
            layerId: "camera-discovery",
            displayName: ev.title ?? ev.id,
            lat: lat, lon: lon,
            imageURL: ev.snapshot_url,
            properties: props,
            savedAt: Date()
        )
        saved.add(item)
    }

    private func badgeColor(_ kind: String) -> Color {
        switch kind.lowercased() {
        case "new":     return theme.success
        case "updated": return theme.warning
        default:        return theme.accent
        }
    }

    // MARK: - WS + REST seed (unchanged)

    private func subscribe() {
        subscription = ws.cameras.sink { ev in
            Task { @MainActor in
                events.removeAll { $0.id == ev.id }
                events.append(ev)
                // Mark the camera as "live" for this session so the NEW
                // badge survives even if the user reorders / filters.
                liveIds.insert(ev.id)
                if events.count > retentionCap {
                    let drop = events.count - retentionCap
                    events.removeFirst(drop)
                    trimmedByCap += drop
                }
            }
        }
    }

    /// Backfill from the discovery-feed endpoint. Pulls historical events
    /// (record_type IN ('camera','camera-discovery') across every channel),
    /// not just the dedup'd fused set — so the tab opens populated with
    /// thousands of past discoveries instead of just the most recent sweep.
    private func seed() async {
        guard !seeded else { return }
        seeded = true
        do {
            let result = try await apiClient.api
                .cameraDiscoveryFeed(limit: 1000)
            await MainActor.run {
                // Live events that landed before the seed finished take
                // precedence — dedup the backfill against them by id.
                let already = Set(events.map(\.id))
                let merged = result.events.filter { !already.contains($0.id) } + events
                let trimmed = merged.suffix(retentionCap)
                trimmedByCap += merged.count - trimmed.count
                events = Array(trimmed)
                feedCursor = result.cursor
                seedFailed = false
            }
        } catch {
            seeded = false
            seedFailed = true
        }
    }

    /// Retry entry point for `OfflineStateView` — re-runs the REST backfill
    /// that failed, rather than kicking off a discovery run.
    private func reseed() async {
        seeded = false
        await seed()
    }

    /// Page older history when the user scrolls past the seeded window.
    private func loadMore() async {
        guard !loadingMore, let cursor = feedCursor else { return }
        loadingMore = true
        defer { loadingMore = false }
        do {
            let result = try await apiClient.api
                .cameraDiscoveryFeed(limit: 1000, cursor: cursor)
            await MainActor.run {
                let already = Set(events.map(\.id))
                let older = result.events.filter { !already.contains($0.id) }
                // This used to be `(older + events).suffix(2000)`. `suffix`
                // keeps the NEWEST rows, and `older` is prepended — so once
                // `events` had reached the cap, every page the user asked for
                // was fetched and then sliced straight back off, while
                // `feedCursor` still advanced. The button stayed tappable and
                // each press spent a request for nothing. History the user
                // explicitly paged for is now never trimmed: raise the cap by
                // exactly what this page added, so the cap keeps bounding
                // live push growth and stops eating what it just paid for.
                retentionCap += older.count
                events = older + events
                feedCursor = result.cursor
                loadMoreError = nil
            }
        } catch {
            // Keep the cursor so the button stays tappable for a retry, but
            // tell the user why the last page didn't load.
            await MainActor.run { loadMoreError = error.localizedDescription }
            Haptics.error()
        }
    }

    private func trigger() async {
        triggering = true
        defer { triggering = false }
        do {
            try await apiClient.api.triggerCameraDiscovery()
            triggerError = nil
        } catch {
            triggerError = error.localizedDescription
        }
    }
}

// MARK: - Visual search
//
// "Search cameras by what they show" — GET /api/cameras/visual-search
// (native/core/visualsearchapi.h). A sentence ("snow on the road",
// "冠水した道路") is matched against whole camera frames by the server's
// vision index; one row per camera. Public-infrastructure cameras only — the
// server applies the policy; nothing here matches people or faces.
//
// Thumbnails come from the OPERATOR-GATED raw still route, fetched as bytes
// and drawn only with a real image signature (CameraStillFrameView's
// helpers), so a 401/403 shows its reason in place of an image. A camera that
// matched on its weekly reference frame has no still: it says so, and has no
// "find similar" action.

enum VisualSearchPhase {
    case idle
    case loading
    case loaded(VisualSearchEnvelope)
    case failed(String)

    var isLoading: Bool {
        if case .loading = self { return true }
        return false
    }
}

enum VisualSearchText {
    /// The server's reason, as a sentence; a 503 says WHY search is down.
    static func message(_ error: Error) -> String {
        guard let apiError = error as? APIError,
              case let .http(code, body) = apiError else {
            return "Search failed — \(error.localizedDescription)"
        }
        struct E: Decodable { let error: String?; let reason: String? }
        let e = try? JSONDecoder().decode(E.self, from: Data(body.utf8))
        let reason = e?.reason ?? ""
        switch code {
        case 401: return "Sign in to search cameras."
        case 403: return reason.isEmpty ? "Not allowed (403)." : "Not allowed: \(reason)"
        case 503:
            return reason.isEmpty ? "Visual search is unavailable on this server (503)."
                                  : "Visual search is unavailable: \(reason)"
        default:
            if !reason.isEmpty { return "\(reason) (\(e?.error ?? "HTTP \(code)"))" }
            return "Search failed (HTTP \(code)\(e?.error.map { ": \($0)" } ?? ""))."
        }
    }

    /// "N of M cameras indexed", and whether the candidate pool ran out first.
    static func coverage(_ meta: VisualSearchMeta?) -> String {
        guard let meta else { return "" }
        var parts: [String] = []
        if let note = meta.cameras?.note { parts.append(note) }
        if meta.candidates?.exhausted == false {
            if let n = meta.candidates?.examined {
                parts.append("best of the \(n) nearest frames examined — more may match")
            } else {
                parts.append("not every nearby frame was examined — more may match")
            }
        }
        return parts.joined(separator: " · ")
    }
}

struct CameraVisualSearchPanel: View {
    @EnvironmentObject private var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var query = ""
    @State private var phase: VisualSearchPhase = .idle
    /// The still hit being pivoted on ("find similar cameras").
    @State private var similarTo: VisualSearchHit?

    private var trimmed: String { query.trimmingCharacters(in: .whitespacesAndNewlines) }

    var body: some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            HStack(spacing: 6) {
                Image(systemName: "photo.on.rectangle.angled")
                    .foregroundStyle(theme.textMuted)
                    .accessibilityHidden(true)
                TextField("Search cameras by what they show", text: $query)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit { Task { await run() } }
                    .accessibilityLabel("Search cameras by what they show")
                Button("Search") { Task { await run() } }
                    .font(.caption)
                    .disabled(trimmed.isEmpty || phase.isLoading)
            }
            Text("Whole-frame scene matching over public-infrastructure cameras; no person or face matching.")
                .font(.caption2)
                .foregroundStyle(theme.textMuted)
            if let hit = similarTo, let sid = hit.still?.id {
                CameraSimilarList(stillId: sid,
                                  label: hit.name ?? hit.camera_id,
                                  onClose: { similarTo = nil },
                                  onSimilar: { similarTo = $0 })
                    .id(sid)
            } else {
                VisualSearchResults(phase: phase, onSimilar: { similarTo = $0 })
            }
        }
        .padding(10)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
    }

    private func run() async {
        let q = trimmed
        guard !q.isEmpty else { return }
        similarTo = nil
        phase = .loading
        do {
            phase = .loaded(try await apiClient.api.cameraVisualSearch(q))
        } catch {
            phase = .failed(VisualSearchText.message(error))
        }
    }
}

struct VisualSearchResults: View {
    let phase: VisualSearchPhase
    var onSimilar: ((VisualSearchHit) -> Void)? = nil

    @Environment(\.theme) private var theme

    var body: some View {
        switch phase {
        case .idle:
            EmptyView()
        case .loading:
            ProgressView().frame(maxWidth: .infinity)
        case .failed(let why):
            Text(why)
                .font(.caption)
                .foregroundStyle(theme.warning)
                .accessibilityLabel("Visual search failed: \(why)")
        case .loaded(let env):
            VStack(alignment: .leading, spacing: 6) {
                let note = VisualSearchText.coverage(env.meta)
                if !note.isEmpty {
                    Text(note).font(.caption2).foregroundStyle(theme.textMuted)
                }
                if env.data.isEmpty {
                    Text("No indexed camera matches.")
                        .font(.caption)
                        .foregroundStyle(theme.textMuted)
                }
                ForEach(env.data) { hit in
                    VisualSearchRow(hit: hit, onSimilar: onSimilar)
                }
            }
        }
    }
}

struct VisualSearchRow: View {
    let hit: VisualSearchHit
    var onSimilar: ((VisualSearchHit) -> Void)? = nil

    @Environment(\.theme) private var theme

    var body: some View {
        HStack(alignment: .top, spacing: Space.sm) {
            VisualSearchThumb(hit: hit)
            VStack(alignment: .leading, spacing: 2) {
                Text((hit.name ?? hit.camera_id) + (hit.view.map { " · \($0)" } ?? ""))
                    .font(.caption.bold())
                    .foregroundStyle(theme.text)
                    .lineLimit(1)
                Text(detail)
                    .font(.caption2.monospaced())
                    .foregroundStyle(theme.textMuted)
                    .lineLimit(2)
                if let onSimilar = onSimilar, hit.still != nil {
                    Button("Find similar cameras") { onSimilar(hit) }
                        .font(.caption2)
                }
            }
            Spacer(minLength: 0)
        }
    }

    private var detail: String {
        var parts: [String] = []
        if let c = hit.cosine { parts.append(String(format: "cos %.3f", c)) }
        let n = hit.frames_matched ?? 1
        parts.append("\(n) frame\(n == 1 ? "" : "s")")
        if let at = hit.still?.captured_at ?? hit.frame?.captured_at { parts.append("\(at) UTC") }
        if hit.frame?.kind == "refframe" { parts.append("reference frame") }
        return parts.joined(separator: " · ")
    }
}

/// The matching still's bytes, from the operator-gated raw route.
struct VisualSearchThumb: View {
    let hit: VisualSearchHit

    @EnvironmentObject private var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var image: Image?
    @State private var note: String?

    var body: some View {
        RoundedRectangle(cornerRadius: Radius.sm)
            .fill(theme.surface)
            .frame(width: 88, height: 56)
            .overlay {
                if let image {
                    image.resizable().scaledToFill()
                } else if hit.still == nil {
                    caption("reference frame — no still")
                } else if let note {
                    caption(note)
                } else {
                    ProgressView().controlSize(.mini)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: Radius.sm))
            .task(id: hit.still?.id) { await load() }
    }

    private func caption(_ s: String) -> some View {
        Text(s)
            .font(.system(size: 8))
            .foregroundStyle(theme.textMuted)
            .multilineTextAlignment(.center)
            .padding(2)
    }

    private func load() async {
        image = nil
        note = nil
        guard let sid = hit.still?.id else { return }
        do {
            let data = try await apiClient.api.cameraStillRaw(sid)
            guard CameraStillFrameView.isImage(data),
                  let img = CameraStillFrameView.decode(data) else {
                note = "not a recognisable image"
                return
            }
            image = img
        } catch let APIError.http(code, body) {
            note = CameraStillFrameView.message(code: code, body: body)
        } catch {
            note = error.localizedDescription
        }
    }
}

/// Cameras whose frames look like one still (POST .../by-image). Used by the
/// panel above and by an opened frame in `CameraStillsSection`.
struct CameraSimilarList: View {
    let stillId: String
    let label: String
    var onClose: (() -> Void)? = nil
    var onSimilar: ((VisualSearchHit) -> Void)? = nil

    @EnvironmentObject private var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var phase: VisualSearchPhase = .loading

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text("Cameras that look like \(label)")
                    .font(.caption)
                    .foregroundStyle(theme.textMuted)
                Spacer()
                if let onClose = onClose {
                    Button(action: onClose) {
                        Image(systemName: "xmark").font(.caption)
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel("Close similar cameras")
                }
            }
            VisualSearchResults(phase: phase, onSimilar: onSimilar)
        }
        .task(id: stillId) {
            phase = .loading
            do {
                phase = .loaded(try await apiClient.api.cameraVisualSearchSimilar(toStill: stillId))
            } catch {
                phase = .failed(VisualSearchText.message(error))
            }
        }
    }
}
