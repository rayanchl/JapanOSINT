import SwiftUI
import MapKit
import Combine

struct MapTab: View {
    @EnvironmentObject var settings: AppSettings
    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var registry: LayerRegistry
    @EnvironmentObject var ws: WebSocketClient
    @EnvironmentObject var nav: MapNavigation
    @EnvironmentObject var stats: FeatureStats
    @EnvironmentObject var playback: PlaybackState
    @EnvironmentObject var layerCache: LayerFeatureCache
    @Environment(\.theme) private var theme

    @State private var cameraPosition: MapCameraPosition = .region(
        MKCoordinateRegion(
            center: CLLocationCoordinate2D(latitude: 36.2, longitude: 138.25),
            span: MKCoordinateSpan(latitudeDelta: 14, longitudeDelta: 14)
        )
    )
    @State private var visibleRect: MKMapRect?
    @State private var featuresByLayer: [String: [GeoFeature]] = [:]
    @State private var layerLoadState: [String: LayerLoadState] = [:]
    @State private var errorMessage: String?

    enum LayerLoadState: Equatable {
        case loading
        case cancelled  // shown as a red ✗ badge for ~10s before auto-clearing
    }
    @StateObject private var liveVehicles = LiveVehiclesStore()
    @StateObject private var searchModel = GeocodeSearchModel()

    @State private var selectedFeature: GeoFeature?
    @State private var probedCoordinate: CLLocationCoordinate2D?
    /// Pin dropped by a cross-tab "Show on map" action. Persists until
    /// replaced by another nav request — tapping it opens the feature's
    /// popup, but it does not auto-present.
    @State private var spotlightFeature: GeoFeature?

    @State private var showLayers = false
    /// Roadmap 32 — GTFS travel-time reachability. A sheet on both platforms
    /// (not the macOS inspector the other panels use): it owns its own `Map`
    /// and tap gesture, so it needs the full canvas, exactly like
    /// `AOIDrawOverlay`.
    @State private var showIsochrone = false
    @State private var lookAroundScene: MKLookAroundScene?
    @State private var lookAroundUnavailable = false
    @State private var mapMode: MapMode = .explore

    enum MapMode: String, CaseIterable, Identifiable {
        case explore, driving, transit, satellite
        var id: String { rawValue }
        var label: String { rawValue.capitalized }
        var systemImage: String {
            switch self {
            case .explore:   return "map"
            case .driving:   return "car.fill"
            case .transit:   return "tram.fill"
            case .satellite: return "globe.americas.fill"
            }
        }
    }

    /// Drives the pulsing screen-wide replay border. Flipped on a repeating
    /// `easeInOut` animation while `playback.isReplaying`; toggled off
    /// otherwise so the border collapses to its base width.
    @State private var replayPulseOn: Bool = false

    // MARK: World map features (Map/World/*)

    /// Live camera (continuous). Written here, read only by the overlay
    /// views, so per-frame updates don't re-render this whole tab.
    @State private var viewport = MapViewport()
    @State private var rainModel = RainRadarModel()
    @State private var cloudsModel = CloudsModel()
    @State private var windModel = WindModel()
    @State private var rainTiles = TileLoadStatus()
    @State private var cloudTiles = TileLoadStatus()
    /// Tile/image load counts of raster-modality server layers.
    @State private var rasterStatusBook = LayerRasterStatusBook()
    @AppStorage(WorldOverlayKeys.rainRadar)      private var rainOn = false
    @AppStorage(WorldOverlayKeys.wind)           private var windOn = false
    @AppStorage(WorldOverlayKeys.clouds)         private var cloudsOn = false
    @AppStorage(WorldOverlayKeys.cameraPreviews) private var previewsOn = false
    /// Seismic rings at a tapped earthquake's epicentre.
    @State private var quakeRipple: QuakeRipple?
    /// Long-press point for the region dossier sheet.
    @State private var dossierPoint: DossierPoint?
    @State private var showCameraWall = false
    /// Last live fix of the aircraft whose follow card is open.
    @State private var followedAircraft: FollowedAircraft?

    struct FollowedAircraft: Equatable {
        let coordinate: CLLocationCoordinate2D
        let heading: Double?
        static func == (a: FollowedAircraft, b: FollowedAircraft) -> Bool {
            a.coordinate.latitude == b.coordinate.latitude
                && a.coordinate.longitude == b.coordinate.longitude
                && a.heading == b.heading
        }
    }

    struct CameraPreviewTarget: Identifiable {
        let feature: GeoFeature
        let coordinate: CLLocationCoordinate2D
        var id: String { feature.id }
    }

    /// Camera previews start below this many degrees of longitude across
    /// the view (≈ city-district zoom).
    private static let cameraPreviewMaxLonSpan = 0.5
    private static let cameraPreviewMax = 6

    /// Live window/canvas height, used to size the search dropdown on macOS
    /// (it scrolls past a window-proportional cap). Updated from the root
    /// `GeometryReader`.
    @State private var availableHeight: CGFloat = 0

    var body: some View {
        GeometryReader { geo in
            ZStack {
                navStack
                replayBorder
            }
            .onAppear { availableHeight = geo.size.height }
            .onChange(of: geo.size.height) { _, h in availableHeight = h }
        }
    }

    /// Height cap for the search-results dropdown. iOS shows ~3 rows then
    /// scrolls; macOS scales with the window and scrolls past that.
    private var searchDropdownMaxHeight: CGFloat {
        #if os(macOS)
        // Leave headroom for the floating card + top/bottom margins; never let
        // the panel collapse below a usable size on small windows.
        return max(200, availableHeight - 240)
        #else
        // ~3 rows (each ≈ 64pt: two text lines + 20pt vertical padding).
        return 64 * 3
        #endif
    }

    private var navStack: some View {
        NavigationStack {
            mapView
                // Declare the floating top bar as a safe-area inset so the
                // built-in map controls (compass, 3D toggle) reposition
                // *below* it instead of being hidden behind.
                .safeAreaInset(edge: .top, spacing: 0) {
                    topBar
                        .padding(.horizontal)
                        .padding(.top, Space.sm)
                }
                .themedScreenBackground(theme)
                .task {
                    liveVehicles.bind(to: ws)
                    // One-shot intro after onboarding. Clear the flag first
                    // so it never replays when the tab regains focus.
                    if settings.requestMapIntro {
                        settings.requestMapIntro = false
                        introFlyIn()
                    }
                    // Only fetch layers we don't already have data for. This
                    // makes the .task idempotent — if SwiftUI re-runs it when
                    // the tab regains focus, we don't flash "loading" badges
                    // for layers that are already populated.
                    let needsLoad = settings.activeLayerIds.filter { featuresByLayer[$0] == nil }
                    if !needsLoad.isEmpty {
                        await fetchLayers(needsLoad)
                    }
                }
                .onReceive(ws.liveVehicles) { ev in
                    // Plane updates flow into the static unified-flights
                    // layer instead of the live overlay so they share one
                    // toggle (the Layers panel) and one render path (the
                    // heading-rotated pin). Carriages (train/subway/bus)
                    // continue to flow through LiveVehiclesContent.
                    guard ev.kind?.lowercased() == "plane" else { return }
                    mergePlaneEvent(ev)
                }
                .onReceive(nav.$pendingFlyTo) { coord in
                    guard let coord else { return }
                    flyTo(coord)
                    nav.pendingFlyTo = nil
                }
                .onReceive(nav.$pendingPresent) { feat in
                    guard let feat else { return }
                    spotlightFeature = feat
                    nav.pendingPresent = nil
                }
                .safeAreaInset(edge: .bottom, spacing: 0) {
                    VStack(spacing: 6) {
                        if rainOn || windOn || cloudsOn {
                            WorldWeatherPanel(
                                rain: rainOn ? rainModel : nil,
                                clouds: cloudsOn ? cloudsModel : nil,
                                wind: windOn ? windModel : nil,
                                rainTiles: rainTiles,
                                cloudTiles: cloudTiles,
                                viewport: viewport
                            )
                        }
                        if previewsOn && !cameraPreviewZoomReached {
                            Text("Camera previews appear when you zoom in to street level.")
                                .font(.caption2)
                                .foregroundStyle(theme.textMuted)
                                .padding(.horizontal, 10)
                                .padding(.vertical, Space.xs)
                                .mapBarSurface(in: Capsule())
                        }
                        TimeSliderView()
                    }
                    .padding(.horizontal, Space.md)
                    .padding(.vertical, 6)
                }
                .onChange(of: playback.isReplaying) { _, replaying in
                    withAnimation(.spring(response: 0.3, dampingFraction: 0.78)) {
                        ws.gateLiveEvents = replaying
                    }
                    // Drive the screen-wide pulse: start the repeating
                    // line-width animation on entry, snap it off on exit.
                    if replaying {
                        withAnimation(.easeInOut(duration: 1.4).repeatForever(autoreverses: true)) {
                            replayPulseOn = true
                        }
                    } else {
                        withAnimation(.easeOut(duration: 0.3)) {
                            replayPulseOn = false
                        }
                    }
                    // Re-sync now: pull a fresh snapshot whether we just entered
                    // or just exited replay so the map shows the right slice.
                    invalidateAndRefetch()
                }
                .onChange(of: playback.at) { _, _ in
                    if playback.isReplaying { invalidateAndRefetch() }
                }
                .onChange(of: playback.window) { _, _ in
                    if playback.isReplaying { invalidateAndRefetch() }
                }
                .onChange(of: settings.activeLayerIds) { old, new in
                    // Diff-aware reload: only fetch newly-added layers, drop
                    // features for removed ones. No more sledgehammer refetch
                    // of every active layer on every toggle.
                    let removed = old.subtracting(new)
                    let added   = new.subtracting(old)
                    for id in removed {
                        featuresByLayer.removeValue(forKey: id)
                        layerLoadState.removeValue(forKey: id)
                        stats.clear(layerId: id)
                    }
                    if !added.isEmpty {
                        Task { await fetchLayers(added) }
                    }
                }
                .onChange(of: settings.liveTrainsEnabled)    { _, _ in clearIfAllOff() }
                .onChange(of: settings.liveSubwaysEnabled)   { _, _ in clearIfAllOff() }
                .onChange(of: settings.liveBusesEnabled)     { _, _ in clearIfAllOff() }
                #if os(iOS)
                // iPhone/iPad: feature, layers and Look Around each present as
                // their own bottom sheet.
                .sheet(item: $selectedFeature) { feat in
                    NavigationStack {
                        popup(for: feat)
                    }
                    .compatSheetSizing(.medium)
                }
                .sheet(isPresented: $showLayers) {
                    NavigationStack { LayersTab() }
                }
                .sheet(item: $lookAroundScene) { scene in
                    LookAroundPreview(initialScene: scene)
                        .ignoresSafeArea()
                }
                #else
                // macOS: the map stays full-bleed and detail surfaces dock into
                // a right-hand inspector (the native Mac pattern) instead of
                // covering the map with a sheet.
                .inspector(isPresented: mapInspectorShown) {
                    mapInspectorContent
                        .inspectorColumnWidth(min: 320, ideal: 380, max: 520)
                }
                #endif
                .sheet(isPresented: $showIsochrone) {
                    IsochroneOverlay(initialRegion: visibleRect.map {
                        MKCoordinateRegion($0)
                    })
                }
                .sheet(item: $dossierPoint) { point in
                    RegionDossierSheet(point: point, onLocate: { flyTo($0) })
                }
                .sheet(isPresented: $showCameraWall) {
                    CameraWallSheet(onLocate: { flyTo($0) })
                }
                .onChange(of: selectedFeature) { _, feat in
                    // The aircraft follow marker belongs to its open card.
                    if feat == nil { followedAircraft = nil }
                }
                .alert("Street view not available here",
                       isPresented: $lookAroundUnavailable) {
                    Button("OK", role: .cancel) {}
                } message: {
                    Text("Apple Look Around has no imagery for this location.")
                }
                .compatNavBarHidden()
        }
    }

    #if os(macOS)
    // MARK: - macOS inspector

    /// True while any detail surface is docked. Dismissing the inspector (or
    /// the close affordance) clears every source of truth so it can't reopen
    /// onto stale content.
    private var mapInspectorShown: Binding<Bool> {
        Binding(
            get: { selectedFeature != nil || showLayers || lookAroundScene != nil },
            set: { shown in
                if !shown {
                    selectedFeature = nil
                    showLayers = false
                    lookAroundScene = nil
                }
            }
        )
    }

    /// Picks the active panel. Look Around is a drill-in from a feature, so it
    /// wins; an explicit feature selection beats the Layers panel.
    @ViewBuilder
    private var mapInspectorContent: some View {
        if let scene = lookAroundScene {
            LookAroundPreview(initialScene: scene)
        } else if let feat = selectedFeature {
            NavigationStack { popup(for: feat) }
        } else if showLayers {
            NavigationStack { LayersTab() }
        }
    }
    #endif

    // MARK: - Map canvas

    private var mapView: some View {
        MapReader { proxy in
            mapCanvas(proxy)
        }
    }

    private func mapCanvas(_ proxy: MapProxy) -> some View {
        Map(position: $cameraPosition) {
            ForEach(visibleFeatures, id: \.id) { feat in
                content(for: feat)
            }
            worldContent
            // Heatmap-modality layers (server-declared, core/layers.def)
            // render as density cells, never as one pin per record. Each
            // cell is the count of REAL records binned into it; nothing is
            // smoothed in from outside the data.
            ForEach(heatmapCells) { cell in
                MapCircle(center: cell.center, radius: cell.radius)
                    .foregroundStyle(cell.color.opacity(cell.opacity))
                    .mapOverlayLevel(level: .aboveRoads)
            }
            if settings.liveTrainsEnabled
                || settings.liveSubwaysEnabled
                || settings.liveBusesEnabled {
                LiveVehiclesContent(store: liveVehicles, theme: theme, settings: settings)
            }
            if let coord = probedCoordinate {
                MapKit.Annotation("Map center", coordinate: coord, anchor: .bottom) {
                    pin(symbol: "mappin", color: theme.accent, opacity: 1)
                }
            }
            if let spot = spotlightFeature, case .point(let c) = spot.geometry {
                // Declared after `visibleFeatures`, so MapContent ordering
                // already places this on top of the regular pins. Drawn at
                // 1.5× so the flown-to pin clearly stands out.
                MapKit.Annotation(spot.displayName, coordinate: c, anchor: .bottom) {
                    pin(
                        symbol: registry.symbol(for: spot.layerId),
                        color: registry.color(for: spot.layerId),
                        opacity: 1,
                        scale: 1.5
                    )
                    .onTapGesture { selectFeature(spot) }
                }
            }
        }
        .mapStyle(currentMapStyle)
        .mapControls {
            MapPitchToggle()
            MapCompass()
        }
        .onMapCameraChange(frequency: .onEnd) { ctx in
            // Track the rect only — used by the menu's "Reverse-geocode
            // center" item. Layer fetches are no longer viewport-driven.
            visibleRect = ctx.rect
            // The country under the centre scopes the Layers tab.
            let centre = ctx.region.center
            Task {
                await registry.updateActiveCountry(
                    lat: centre.latitude, lon: centre.longitude,
                    baseURL: settings.backendBaseURL)
            }
            // Drop the probed pin + address card as soon as the user pans
            // or zooms away from the resolved point. ε ≈ 1e-6° (~10 cm)
            // ignores micro-jitter while firing on any real gesture.
            if let probed = probedCoordinate {
                let center = ctx.rect.midCoordinate
                let dLat = abs(center.latitude  - probed.latitude)
                let dLon = abs(center.longitude - probed.longitude)
                if dLat > 1e-6 || dLon > 1e-6 {
                    probedCoordinate = nil
                }
            }
        }
        // Live camera for the raster / wind overlays (they must track the
        // gesture, not wait for it to end).
        .onMapCameraChange(frequency: .continuous) { ctx in
            viewport.rect = ctx.rect
            viewport.camera = ctx.camera
        }
        .onGeometryChange(for: CGSize.self) { $0.size } action: { size in
            viewport.size = size
        }
        .overlay {
            ZStack {
                // Raster-modality server layers (imagery the features carry),
                // under the weather overlays.
                LayerRasterOverlay(
                    proxy: proxy,
                    viewport: viewport,
                    layers: rasterLayers,
                    statusBook: rasterStatusBook
                )
                WorldMapOverlays(
                    proxy: proxy,
                    viewport: viewport,
                    rain: rainModel,
                    clouds: cloudsModel,
                    wind: windModel,
                    rainTiles: rainTiles,
                    cloudTiles: cloudTiles,
                    rainOn: rainOn,
                    cloudsOn: cloudsOn,
                    windOn: windOn
                )
            }
        }
        // Region dossier: a long-press is deliberate (a tap selects pins,
        // a drag pans), so one opens it — as the web client does on touch.
        .simultaneousGesture(
            LongPressGesture(minimumDuration: 0.6)
                .sequenced(before: DragGesture(minimumDistance: 0, coordinateSpace: .local))
                .onEnded { value in
                    guard case .second(true, let drag?) = value,
                          hypot(drag.translation.width, drag.translation.height) < 12,
                          let coord = proxy.convert(drag.location, from: .local) else { return }
                    Haptics.selection()
                    selectedFeature = nil
                    dossierPoint = DossierPoint(coordinate: coord)
                }
        )
    }

    // MARK: - World map content (camera previews, quake rings, followed aircraft)

    @MapContentBuilder
    private var worldContent: some MapContent {
        ForEach(cameraPreviewTargets) { target in
            MapKit.Annotation("Camera preview", coordinate: target.coordinate, anchor: .bottom) {
                CameraPreviewThumb(feature: target.feature)
                    // Sit above the camera's own 22 pt pin, not on it.
                    .padding(.bottom, 24)
                    .onTapGesture { selectFeature(target.feature) }
            }
            .annotationTitles(.hidden)
        }
        if let ripple = quakeRipple {
            MapKit.Annotation("Earthquake", coordinate: ripple.coordinate, anchor: .center) {
                QuakeRippleView(diameter: ripple.diameter)
            }
            .annotationTitles(.hidden)
        }
        if let plane = followedAircraft {
            MapKit.Annotation("Followed aircraft", coordinate: plane.coordinate, anchor: .center) {
                ZStack {
                    Circle()
                        .stroke(theme.accentAlt, lineWidth: 2)
                        .frame(width: 38, height: 38)
                    Image(systemName: "airplane")
                        .font(.system(size: 16, weight: .bold))
                        .foregroundStyle(theme.accentAlt)
                        .rotationEffect(.degrees((plane.heading ?? 90) - 90))
                }
                .animation(.easeInOut(duration: 1), value: plane)
                .allowsHitTesting(false)
            }
            .annotationTitles(.hidden)
        }
    }

    private var cameraPreviewZoomReached: Bool {
        guard let rect = visibleRect else { return false }
        return rect.size.width / MKMapSize.world.width * 360 < Self.cameraPreviewMaxLonSpan
    }

    /// The nearest (to the view centre) visible cameras whose feed is a still
    /// image, when zoomed in far enough. Cameras whose feed is video/embed
    /// get no thumbnail rather than a fake one.
    private var cameraPreviewTargets: [CameraPreviewTarget] {
        guard previewsOn, cameraPreviewZoomReached, let rect = visibleRect else { return [] }
        let centre = MKMapPoint(x: rect.midX, y: rect.midY)
        var candidates: [(CameraPreviewTarget, Double)] = []
        for f in visibleFeatures {
            guard case .point(let c) = f.geometry,
                  CameraPreviewSupport.isCamera(f) else { continue }
            let p = MKMapPoint(c)
            guard rect.contains(p), CameraPreviewSupport.hasStill(f) else { continue }
            candidates.append((CameraPreviewTarget(feature: f, coordinate: c), p.distance(to: centre)))
        }
        return candidates
            .sorted { $0.1 < $1.1 }
            .prefix(Self.cameraPreviewMax)
            .map { $0.0 }
    }

    /// What popups opened from this map may ask of it.
    private var mapActions: MapActions {
        MapActions(
            recentre: { coord, span in recentre(coord, spanDegrees: span) },
            viewBelow: { coord, span in
                mapMode = .satellite
                recentre(coord, spanDegrees: span)
            },
            markAircraft: { coord, heading in
                followedAircraft = coord.map { FollowedAircraft(coordinate: $0, heading: heading) }
            }
        )
    }

    /// Centre on a coordinate; `spanDegrees` nil keeps the current zoom.
    private func recentre(_ coord: CLLocationCoordinate2D, spanDegrees: Double?) {
        let span: MKCoordinateSpan
        if let d = spanDegrees {
            span = MKCoordinateSpan(latitudeDelta: d, longitudeDelta: d)
        } else if let rect = visibleRect {
            span = MKCoordinateRegion(rect).span
        } else {
            span = MKCoordinateSpan(latitudeDelta: 0.5, longitudeDelta: 0.5)
        }
        withAnimation(.easeInOut(duration: 0.6)) {
            cameraPosition = .region(MKCoordinateRegion(center: coord, span: span))
        }
    }

    /// Select a tapped map annotation with a light selection haptic, so a pin
    /// tap confirms tactilely (HIG: give touch interactions physical feedback).
    private func selectFeature(_ feature: GeoFeature) {
        Haptics.selection()
        selectedFeature = feature
        // Earthquake tap FX: rings leave the epicentre for a few seconds,
        // sized by magnitude; the popup carries the quake card.
        if let quake = QuakeInfo(feature) {
            let ripple = QuakeRipple(coordinate: quake.coordinate, diameter: quake.rippleDiameter)
            quakeRipple = ripple
            Task { @MainActor in
                try? await Task.sleep(for: .seconds(8))
                if quakeRipple == ripple { quakeRipple = nil }
            }
        }
    }

    private func clearIfAllOff() {
        if !settings.liveTrainsEnabled
            && !settings.liveSubwaysEnabled
            && !settings.liveBusesEnabled {
            liveVehicles.clear()
        }
    }

    /// Apply an incoming WS plane event to the unified-flights feature
    /// array. Match by ICAO24 (the WS event's `id`); update geometry +
    /// heading + speed in place, or append a fresh feature if this is the
    /// first time we've seen this aircraft. No-op when the layer isn't
    /// currently active — flipping the toggle on triggers a fresh REST
    /// fetch which seeds the array, and subsequent WS pushes pick up from
    /// there.
    private func mergePlaneEvent(_ ev: LiveVehicleEvent) {
        let layerId = "unified-flights"
        guard settings.activeLayerIds.contains(layerId) else { return }
        var feats = featuresByLayer[layerId] ?? []

        let updated = featureFromPlaneEvent(ev, existing: feats.first { f in
            (f.properties["icao24"]?.value as? String) == ev.id
        })
        if let idx = feats.firstIndex(where: { f in
            (f.properties["icao24"]?.value as? String) == ev.id
        }) {
            feats[idx] = updated
        } else {
            feats.append(updated)
        }
        featuresByLayer[layerId] = feats
    }

    /// Build a fresh GeoFeature from a plane WS event. Carries over any
    /// pre-existing properties from the same aircraft (so AeroDataBox
    /// schedule fields persist across position updates), then overlays
    /// the live event's `properties` blob (icao24, callsign, altitude,
    /// military_tags …) and stamps a current `heading`. Geometry comes
    /// straight from the event's lat/lon.
    private func featureFromPlaneEvent(_ ev: LiveVehicleEvent,
                                       existing: GeoFeature?) -> GeoFeature {
        var props = existing?.properties ?? [:]
        if let evProps = ev.properties {
            for (k, v) in evProps { props[k] = v }
        }
        if props["icao24"] == nil {
            props["icao24"] = AnyCodable(ev.id)
        }
        if let label = ev.label, props["callsign"] == nil {
            props["callsign"] = AnyCodable(label)
        }
        if let h = ev.heading {
            props["heading"] = AnyCodable(h)
        }
        return GeoFeature(
            id: existing?.id ?? "ADSB_LIVE_\(ev.id)",
            layerId: "unified-flights",
            geometry: .point(.init(latitude: ev.lat, longitude: ev.lon)),
            properties: props
        )
    }

    @MapContentBuilder
    private func content(for feat: GeoFeature) -> some MapContent {
        let opacity = settings.opacity(for: feat.layerId)
        // per-feature for the measured-value layers (conflict zones, country
        // risk); the layer colour for everything else
        let color = registry.color(for: feat)
        let symbol = registry.symbol(for: feat.layerId)

        switch feat.geometry {
        case .point(let c):
            // Aircraft on the unified-flights layer carry a `heading` property
            // (degrees, 0 = N) from the OpenSky live feed. Rotate the pin so
            // each plane points along its direction of progression. Anchor
            // .center (instead of .bottom) so the pin pivots around its
            // coordinate rather than swinging on its base.
            // SF Symbol `airplane` natively points east, so subtract 90° to
            // map the aviation 0°=N convention onto the glyph.
            // A plane with no stated heading gets the ordinary upright pin:
            // the old `?? 0` drew it flying due north, an invented direction.
            if feat.layerId == "unified-flights",
               let heading = (feat.properties["heading"]?.value as? Double)
                    ?? (feat.properties["heading"]?.value as? Int).map(Double.init) {
                MapKit.Annotation(feat.displayName, coordinate: c, anchor: .center) {
                    pin(symbol: symbol, color: color, opacity: opacity)
                        .rotationEffect(.degrees(heading - 90))
                        .animation(.linear(duration: 1), value: heading)
                        .onTapGesture { selectFeature(feat) }
                }
                .tag(feat.id)
            } else {
                MapKit.Annotation(feat.displayName, coordinate: c, anchor: .bottom) {
                    pin(symbol: symbol, color: color, opacity: opacity)
                        .onTapGesture { selectFeature(feat) }
                }
                .tag(feat.id)
            }

        case .multiPoint(let coords):
            ForEach(Array(coords.enumerated()), id: \.offset) { idx, c in
                MapKit.Annotation("\(feat.displayName) #\(idx + 1)", coordinate: c, anchor: .bottom) {
                    pin(symbol: symbol, color: color, opacity: opacity)
                        .onTapGesture { selectFeature(feat) }
                }
            }

        case .lineString(let coords):
            // An observed link (malware-links: payload host -> C2) is two
            // located end points; draw the geodesic between them, as the
            // site draws a great-circle arc. Other lines are drawn as stored.
            if feat.layerId == "malware-links" {
                MapPolyline(coordinates: coords, contourStyle: .geodesic)
                    .stroke(color.opacity(opacity), lineWidth: 1.5)
            } else {
                MapPolyline(coordinates: coords)
                    .stroke(color.opacity(opacity), lineWidth: 2)
            }

        case .multiLineString(let lines):
            ForEach(Array(lines.enumerated()), id: \.offset) { _, coords in
                MapPolyline(coordinates: coords)
                    .stroke(color.opacity(opacity), lineWidth: 2)
            }

        case .polygon(let rings):
            if let outer = rings.first {
                MapPolygon(coordinates: outer)
                    .foregroundStyle(color.opacity(opacity * 0.25))
                    .stroke(color.opacity(opacity), lineWidth: 1.2)
            }

        case .multiPolygon(let polys):
            ForEach(Array(polys.enumerated()), id: \.offset) { _, rings in
                if let outer = rings.first {
                    MapPolygon(coordinates: outer)
                        .foregroundStyle(color.opacity(opacity * 0.22))
                        .stroke(color.opacity(opacity), lineWidth: 1)
                }
            }
        }
    }

    private func pin(symbol: String, color: Color, opacity: Double, scale: CGFloat = 1) -> some View {
        mapPinView(symbol: symbol, color: color, opacity: opacity, scale: scale)
    }

    // MARK: - Top card (Apple-native)

    private var topBar: some View {
        VStack(spacing: Space.sm) {
            searchRow
            statusRow

            if let coord = probedCoordinate {
                reverseCard(coord)
            }
            loadingRows
            if let err = errorMessage {
                Text(err)
                    .font(.caption2)
                    .foregroundStyle(theme.danger)
                    .lineLimit(2)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 10)
        // Same color + material as the system tab bar (Map / Intel / Search …).
        // See `mapBarSurface` in Theme.swift — shared with the time-select bar.
        .mapBarSurface()
        .animation(.easeInOut(duration: 0.2), value: layerLoadState.keys.sorted())
        // Results hang BELOW the whole card (never overlapping it). The
        // `.bottom` alignment guide is remapped to the panel's top edge so the
        // overlay docks the panel's top to the card's bottom; 6pt of breathing
        // room and a high zIndex keep it clear of, and above, the map.
        .overlay(alignment: .bottom) { searchResultsPanel }
        .zIndex(1)
    }

    @ViewBuilder
    private var searchResultsPanel: some View {
        if searchModel.showResults
            && (!searchModel.hits.isEmpty || !searchModel.featureHits.isEmpty
                || searchModel.geocodeError != nil || searchModel.partialError != nil) {
            GeocodeSearchResultsDropdown(
                model: searchModel,
                maxHeight: searchDropdownMaxHeight,
                onPick: { coord in flyTo(coord) },
                onPickFeature: { feat in
                    if let coord = feat.geometry.anchor ?? feat.geometry.centroid {
                        flyTo(coord)
                    }
                    spotlightFeature = feat
                }
            )
            .padding(.top, 6)
            .alignmentGuide(.bottom) { d in d[.top] }
        }
    }

    private static let loadingRowsVisibleLimit = 5

    @ViewBuilder
    private var loadingRows: some View {
        if !layerLoadState.isEmpty {
            let allIds = layerLoadState.keys.sorted()
            let visibleIds = Array(allIds.prefix(Self.loadingRowsVisibleLimit))
            let overflow = allIds.count - visibleIds.count
            VStack(spacing: Space.xs) {
                ForEach(visibleIds, id: \.self) { id in
                    let state = layerLoadState[id] ?? .loading
                    HStack(spacing: Space.sm) {
                        Image(systemName: registry.symbol(for: id))
                            .font(.caption.weight(.semibold))
                            .foregroundStyle(registry.color(for: id))
                            .frame(width: 18)
                            .accessibilityHidden(true)   // the layer name follows
                        Text(LayerRegistry.displayName(forId: id))
                            .font(.caption)
                            .foregroundStyle(theme.text)
                            .lineLimit(1)
                        Spacer()
                        switch state {
                        case .loading:
                            ProgressView().controlSize(.mini)
                        case .cancelled:
                            Image(systemName: "xmark")
                                .font(.caption2.bold())
                                .foregroundStyle(.white)
                                .frame(width: 16, height: 16)
                                .background(theme.danger, in: Circle())
                                .accessibilityLabel("Cancelled")
                        }
                    }
                    .padding(.horizontal, Space.sm)
                    .padding(.vertical, Space.xs)
                    .background(theme.surfaceElevated, in: Capsule())
                    .transition(.asymmetric(
                        insertion: .opacity.combined(with: .scale(scale: 0.9, anchor: .top)),
                        removal: .opacity
                    ))
                }
                if overflow > 0 {
                    Text("+\(overflow) more collector\(overflow == 1 ? "" : "s") running")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .padding(.horizontal, 10)
                        .padding(.vertical, 2)
                        .transition(.opacity)
                }
            }
        }
    }

    /// Search field + inline trailing actions, all on a single row.
    private var searchRow: some View {
        HStack(spacing: Space.sm) {
            GeocodeSearchBar(
                model: searchModel,
                onSubmit: { runGeocodeSearch() },
                onChange: { text in
                    searchModel.debounce(
                        text,
                        api: { apiClient.api },
                        featureSearch: { searchActiveFeatures(matching: $0) }
                    )
                }
            )
            layersButton
            reverseGeocodeButton
            moreMenu
        }
    }

    private func runGeocodeSearch() {
        Task {
            await searchModel.runSearch(
                api: apiClient.api,
                featureSearch: { searchActiveFeatures(matching: $0) }
            )
        }
    }

    /// Local case-insensitive name match across loaded features for layers
    /// the user has currently enabled. Prefix matches outrank substring
    /// matches; the dropdown is hard-capped to keep results scannable.
    private func searchActiveFeatures(matching query: String, limit: Int = 8) -> [GeoFeature] {
        let q = query.trimmingCharacters(in: .whitespaces).lowercased()
        guard !q.isEmpty else { return [] }
        var prefixHits: [GeoFeature] = []
        var containsHits: [GeoFeature] = []
        outer: for layerId in settings.activeLayerIds {
            guard let feats = featuresByLayer[layerId] else { continue }
            for f in feats {
                let name = f.displayName.lowercased()
                if name.hasPrefix(q) {
                    prefixHits.append(f)
                } else if name.contains(q) {
                    containsHits.append(f)
                }
                if prefixHits.count >= limit { break outer }
            }
        }
        return Array((prefixHits + containsHits).prefix(limit))
    }

    private var reverseGeocodeButton: some View {
        Button {
            if let center = visibleRect?.midCoordinate {
                probedCoordinate = center
            }
        } label: {
            Image(systemName: "mappin.and.ellipse")
                .font(.body.weight(.semibold))
                .foregroundStyle(.tint)
                .frame(width: 36, height: 36)
                .mapBarSurface(in: Circle())
                .frame(minWidth: 44, minHeight: 44)
                .accessibilityLabel("Probe the map centre")
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel("Reverse-geocode center")
    }

    private var currentMapStyle: MapStyle {
        switch mapMode {
        case .explore:
            return .standard(elevation: .realistic, pointsOfInterest: .excludingAll)
        case .driving:
            return .standard(elevation: .realistic,
                             pointsOfInterest: .excludingAll,
                             showsTraffic: true)
        case .transit:
            return .standard(elevation: .realistic,
                             pointsOfInterest: .including([.publicTransport]))
        case .satellite:
            return .hybrid(elevation: .realistic, pointsOfInterest: .excludingAll)
        }
    }

    private func openLookAround() {
        let center = visibleRect?.midCoordinate
            ?? CLLocationCoordinate2D(latitude: 35.68, longitude: 139.76)
        Task { @MainActor in
            do {
                let req = MKLookAroundSceneRequest(coordinate: center)
                if let scene = try await req.scene {
                    lookAroundScene = scene
                } else {
                    lookAroundUnavailable = true
                }
            } catch {
                lookAroundUnavailable = true
            }
        }
    }

    private var layersButton: some View {
        // Clearing any selected feature first lets the Layers panel take the
        // macOS inspector (feature selection otherwise out-ranks it). No-op on
        // iOS, where the Layers button is only reachable with no feature sheet.
        Button { selectedFeature = nil; lookAroundScene = nil; showLayers = true } label: {
            HStack(spacing: Space.xs) {
                Image(systemName: "square.3.stack.3d")
                    .accessibilityHidden(true)   // named by the button below
                Text("\(settings.activeLayerIds.count)")
                    .font(.subheadline.weight(.semibold))
                    .monospacedDigit()
            }
            .foregroundStyle(.tint)
            .frame(height: 36)
            .padding(.horizontal, Space.md)
            .mapBarSurface(in: Capsule())
            .frame(minHeight: 44)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel("Layers")
        .accessibilityValue("\(settings.activeLayerIds.count) active")
    }

    private var moreMenu: some View {
        Menu {
            Picker("Map style", selection: $mapMode) {
                ForEach(MapMode.allCases) { m in
                    Label(m.label, systemImage: m.systemImage).tag(m)
                }
            }
            Divider()
            Button(action: openLookAround) {
                Label("Street view", systemImage: "binoculars.fill")
            }
            // Roadmap 32. Opens on the region currently in view, so "how far
            // can I get from here" means from what the analyst is looking at.
            Button {
                selectedFeature = nil
                lookAroundScene = nil
                showIsochrone = true
            } label: {
                Label("Travel time from…", systemImage: "figure.walk.circle")
            }
            Divider()
            Section("Overlays") {
                WorldOverlayToggles()
            }
            Button {
                selectedFeature = nil
                lookAroundScene = nil
                showCameraWall = true
            } label: {
                Label("Camera wall (\(CameraWallStore.shared.cameras.count))",
                      systemImage: "rectangle.grid.3x2")
            }
            if let center = visibleRect?.midCoordinate {
                Button {
                    selectedFeature = nil
                    dossierPoint = DossierPoint(coordinate: center)
                } label: {
                    Label("Region dossier (map centre)", systemImage: "doc.text.magnifyingglass")
                }
            }
        } label: {
            Image(systemName: "ellipsis")
                .font(.body.weight(.semibold))
                .foregroundStyle(.tint)
                .frame(width: 36, height: 36)
                .mapBarSurface(in: Circle())
                .frame(minWidth: 44, minHeight: 44)
                .contentShape(Rectangle())
        }
        .accessibilityLabel("More map options")
    }

    /// Compact status footer: WS dot + label, UTC time, feature count.
    /// Uses Apple's secondary text styling so it reads as supporting info.
    private var statusRow: some View {
        HStack(spacing: 10) {
            // This reports the realtime PUSH channel only. It is not an
            // app-connectivity indicator: every layer on this map is fetched
            // over REST and keeps working with the socket down, so the
            // non-live state is muted, not red, and never says "OFFLINE".
            HStack(spacing: Space.xs) {
                Circle()
                    .fill(ws.isConnected ? theme.success : theme.textMuted)
                    .frame(width: 6, height: 6)
                Text(ws.isConnected ? "LIVE" : "SNAPSHOT")
                    .font(.caption2.weight(.semibold))
                    .tracking(0.6)
                    .foregroundStyle(ws.isConnected ? theme.success : theme.textMuted)
            }
            .accessibilityElement(children: .combine)
            .accessibilityLabel(ws.isConnected
                                ? "Live realtime feed"
                                : "No realtime feed; showing fetched data")

            Text("·").font(.caption2).foregroundStyle(.tertiary)

            TimelineView(.periodic(from: .now, by: 1)) { ctx in
                Text(utcFormatted(ctx.date))
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .contentTransition(.numericText())
                    .animation(.snappy, value: ctx.date)
            }

            Spacer()

            let heat = heatmapRecordCount
            Text(featureCountText(heat: heat) + rasterNoteText)
                .font(.caption2)
                .foregroundStyle(.secondary)
                .monospacedDigit()
                .lineLimit(2)
                .multilineTextAlignment(.trailing)
        }
        .padding(.horizontal, Space.xs)
    }

    /// "N shown" with, when they differ, how many are loaded and how many the
    /// server holds: the server caps a layer response (`_meta.truncated`, with
    /// `records_available` stating the total) and the map thins what it draws
    /// to the per-layer limits in Settings. Nothing is dropped silently.
    private func featureCountText(heat: Int) -> String {
        let shown = visibleFeatures.count
        var loaded = 0
        var held = 0
        var truncated = false
        for id in settings.activeLayerIds {
            let n = featuresByLayer[id]?.count ?? 0
            loaded += n
            held += max(n, stats.available[id] ?? n)
            if stats.truncatedLayers.contains(id) { truncated = true }
        }
        var text = "\(shown.formatted()) shown"
        if loaded > shown {
            text += " of \(loaded.formatted()) loaded (in view, within your per-layer limit)"
        }
        if held > loaded || truncated {
            text += held > loaded
                ? " · server holds \(held.formatted())"
                : " · server response truncated"
        }
        if heat > 0 { text += " · \(heat.formatted()) in heatmap" }
        return text
    }

    private func reverseCard(_ coord: CLLocationCoordinate2D) -> some View {
        HStack(alignment: .top, spacing: 6) {
            CoordinateAddressView(coordinate: coord)
            Button { probedCoordinate = nil } label: {
                Image(systemName: "xmark.circle.fill")
                    .foregroundStyle(.secondary)
            }
            .buttonStyle(.plain)
        }
        .padding(Space.sm)
        .mapBarSurface(in: RoundedRectangle(cornerRadius: Radius.md, style: .continuous))
    }

    /// The footer clock: UTC, labelled (Shared/DateFormatting.swift).
    private func utcFormatted(_ date: Date) -> String {
        utcStamp(date, format: "HH:mm:ss")
    }

    // MARK: - Popup dispatch

    @ViewBuilder
    private func popup(for feat: GeoFeature) -> some View {
        featurePopup(for: feat, mapActions: mapActions)
    }

    // MARK: - Data flow

    private var visibleFeatures: [GeoFeature] {
        let pointCap = max(1, settings.maxFeaturesPerLayer)
        let shapeCap = max(1, settings.maxLinesPolygonsPerLayer)
        let paddedRect: MKMapRect? = visibleRect.map {
            $0.insetBy(dx: -$0.size.width * 0.25, dy: -$0.size.height * 0.25)
        }

        // Even stride-decimation to a target count.
        func decimate(_ feats: [GeoFeature], to cap: Int) -> [GeoFeature] {
            guard feats.count > cap else { return feats }
            let stride = max(1, feats.count / cap)
            return feats.enumerated()
                .compactMap { $0.offset.isMultiple(of: stride) ? $0.element : nil }
        }

        // Centroid-in-rect cull (cheap, works for any geometry kind).
        func cull(_ feats: [GeoFeature]) -> [GeoFeature] {
            guard let rect = paddedRect else { return feats }
            return feats.filter { f in
                guard let c = f.geometry.centroid else { return false }
                return rect.contains(MKMapPoint(c))
            }
        }

        var out: [GeoFeature] = []
        for id in settings.activeLayerIds {
            guard let feats = featuresByLayer[id] else { continue }
            // Heatmap layers render through `heatmapCells`; their points
            // must not ALSO appear as pins (a crime-density layer and a
            // crime-points layer are distinct by design — see layers.def).
            if registry.layer(for: id)?.renderModality == .heatmap {
                let shapesOnly = feats.filter {
                    switch $0.geometry {
                    case .point, .multiPoint: return false
                    default:                  return true
                    }
                }
                out.append(contentsOf: decimate(cull(shapesOnly), to: shapeCap))
                continue
            }

            // Split by geometry family so each gets its own cap.
            var points: [GeoFeature] = []
            var shapes: [GeoFeature] = []
            points.reserveCapacity(feats.count)
            shapes.reserveCapacity(feats.count)
            for f in feats {
                switch f.geometry {
                case .point, .multiPoint: points.append(f)
                default:                  shapes.append(f)
                }
            }

            out.append(contentsOf: decimate(cull(points), to: pointCap))
            out.append(contentsOf: decimate(cull(shapes), to: shapeCap))
        }
        return out
    }

    // MARK: - Heatmap modality

    /// One density cell of a heatmap-modality layer: the count of real point
    /// records that fell into a grid square of the current viewport.
    struct HeatCell: Identifiable {
        let id: String
        let center: CLLocationCoordinate2D
        let radius: CLLocationDistance
        let color: Color
        let opacity: Double
        let count: Int
    }

    /// Grid the viewport (~36 cells across) and bin every point/multiPoint
    /// record of each active heatmap layer into it. Cell opacity scales with
    /// count relative to the densest cell of that layer, so the picture is
    /// the data's own distribution and not a fixed palette. No cell is
    /// emitted for a square with zero records.
    private var heatmapCells: [HeatCell] {
        let rect = visibleRect ?? MKMapRect.world
        let cellsAcross = 36.0
        let cellSize = max(rect.size.width / cellsAcross, 1)
        // Radius in metres from the cell's map-point width at the viewport's
        // mid-latitude; 0.62 keeps neighbouring circles just overlapping.
        let mpm = MKMapPointsPerMeterAtLatitude(rect.midCoordinate.latitude)
        let radius = max(cellSize / max(mpm, 1e-9) * 0.62, 5)
        let padded = rect.insetBy(dx: -cellSize, dy: -cellSize)

        var out: [HeatCell] = []
        for id in settings.activeLayerIds {
            guard let layer = registry.layer(for: id),
                  layer.renderModality == .heatmap,
                  let feats = featuresByLayer[id] else { continue }
            let color = registry.color(for: id)
            let layerOpacity = settings.opacity(for: id)

            var bins: [Int: (x: Int, y: Int, n: Int)] = [:]
            func bin(_ c: CLLocationCoordinate2D) {
                let p = MKMapPoint(c)
                guard padded.contains(p) else { return }
                let gx = Int(((p.x - rect.origin.x) / cellSize).rounded(.down))
                let gy = Int(((p.y - rect.origin.y) / cellSize).rounded(.down))
                let key = gx &* 100_003 &+ gy
                bins[key, default: (gx, gy, 0)].n += 1
            }
            for f in feats {
                switch f.geometry {
                case .point(let c):        bin(c)
                case .multiPoint(let cs):  cs.forEach(bin)
                default:                   continue
                }
            }
            guard let peak = bins.values.map(\.n).max(), peak > 0 else { continue }
            for (_, b) in bins {
                let cx = rect.origin.x + (Double(b.x) + 0.5) * cellSize
                let cy = rect.origin.y + (Double(b.y) + 0.5) * cellSize
                // sqrt compresses the range so a single hot cell doesn't
                // wash every other cell out to invisibility.
                let rel = (Double(b.n) / Double(peak)).squareRoot()
                out.append(HeatCell(
                    id: "\(id)#\(b.x),\(b.y)",
                    center: MKMapPoint(x: cx, y: cy).coordinate,
                    radius: radius,
                    color: color,
                    opacity: layerOpacity * (0.18 + 0.62 * rel),
                    count: b.n
                ))
            }
        }
        return out
    }

    // MARK: - Raster modality

    /// Imagery each active raster-modality layer's features carry (tile
    /// templates or georeferenced image URLs, as the site reads them). The
    /// features themselves still draw as footprints through `visibleFeatures`.
    private var rasterLayers: [LayerRasterEntry] {
        var out: [LayerRasterEntry] = []
        for id in settings.activeLayerIds.sorted() {
            guard registry.layer(for: id)?.renderModality == .raster,
                  let feats = featuresByLayer[id] else { continue }
            out.append(LayerRasterEntry(
                sources: LayerRasterSources.resolve(layerId: id, features: feats),
                opacity: settings.opacity(for: id)
            ))
        }
        return out
    }

    /// In-band raster notices for the footer: a raster layer whose records
    /// carry no imagery URL (the site's `no_raster_url`), and failed loads.
    private var rasterNoteText: String {
        var parts: [String] = []
        for entry in rasterLayers {
            let s = entry.sources
            let name = registry.layer(for: s.layerId).map { registry.displayName(for: $0) } ?? s.layerId
            if s.isEmpty {
                if s.scanned > 0 {
                    parts.append("\(name): none of \(s.scanned.formatted()) records carries a tile template or georeferenced image URL, so no imagery is drawn; footprints shown")
                }
            } else {
                let f = rasterStatusBook.failures(for: s.statusIds)
                if f.count > 0 {
                    parts.append("\(name): \(f.count.formatted()) imagery load\(f.count == 1 ? "" : "s") failed (\(f.lastError ?? "error"))")
                }
            }
        }
        return parts.isEmpty ? "" : " · " + parts.joined(separator: " · ")
    }

    /// Records currently aggregated into heatmap cells (in-band, so the
    /// footer can state how many rows the density picture stands for).
    private var heatmapRecordCount: Int {
        heatmapCells.reduce(0) { $0 + $1.count }
    }

    /// Fetch a set of layers concurrently. Used both at cold-start (every
    /// active layer) and from the diff-aware `onChange` (only the added set).
    private func fetchLayers(_ ids: any Sequence<String>) async {
        await withTaskGroup(of: Void.self) { group in
            for id in ids {
                // Fallback when the registry doesn't have the layer (e.g.
                // server-stripped UX merges like unified-subways that
                // `AppSettings.hiddenFollowers` activates programmatically).
                // The collector is still reachable via /api/data/:id —
                // LayerDef.dataEndpoint only needs the id.
                let layer = registry.layer(for: id)
                    ?? LayerDef(id: id, name: id, category: nil, sources: nil, temporal: nil, liveOnly: nil)
                group.addTask { @MainActor in
                    await self.fetchOne(layer)
                }
            }
        }
    }

    /// Drop time-coded + liveOnly layers' caches and refetch them under the
    /// current PlaybackState. Static layers are left untouched — they look
    /// the same at every slider position so there's no point refetching.
    private func invalidateAndRefetch() {
        let ids = settings.activeLayerIds
        var toRefetch: Set<String> = []
        for id in ids {
            let layer = registry.layer(for: id)
            // No metadata → assume time-coded (default server disposition).
            // Static layers explicitly skip; liveOnly layers refetch so they
            // can return their empty-FC reply during replay.
            if layer?.isStatic == true { continue }
            featuresByLayer.removeValue(forKey: id)
            toRefetch.insert(id)
        }
        guard !toRefetch.isEmpty else { return }
        Task { await fetchLayers(toRefetch) }
    }

    private func fetchOne(_ layer: LayerDef) async {
        let id = layer.id
        // Static layers are immutable for the session — serve a prior fetch
        // straight from the in-memory cache so toggling visibility off→on
        // doesn't re-download multi-MB GeoJSON. Time-coded / liveOnly layers
        // skip the cache: their payload tracks the playback cursor.
        if layer.isStatic, let cached = layerCache.collection(for: id) {
            featuresByLayer[id] = cached.features
            stats.record(
                layerId: id,
                total: cached.features.count,
                bySource: extractBySource(cached.meta?["bySource"]?.value),
                available: extractInt(cached.meta?["records_available"]?.value),
                truncated: (cached.meta?["truncated"]?.value as? Bool) == true
            )
            errorMessage = nil
            layerLoadState.removeValue(forKey: id)
            return
        }
        layerLoadState[id] = .loading
        // Cached server responses can return in <50ms — the loading-state
        // flicker would collapse into one render cycle, hiding siblings that
        // haven't finished. Hold each row visible for ~350ms minimum.
        let startedAt = Date()
        do {
            let api = apiClient.api
            // Pass the current slider position into the layer fetch. The
            // server honours `at`+`window` for time-coded layers, ignores them
            // for static, and short-circuits to an empty FC for liveOnly.
            let fc = try await api.data(
                for: layer,
                at: playback.at,
                windowSeconds: playback.isReplaying ? playback.window.seconds : nil
            )
            featuresByLayer[id] = fc.features
            // The first page of a layer FC is capped at 10,000 features
            // server-side (core/dataapi.c LAYER_FC_DEFAULT_LIMIT) and says so
            // in `_meta`. Page the rest — up to the map's own bound — rather
            // than presenting the first 10,000 as the whole layer.
            let (full, pagingNote) = try await pageLayerRemainder(layerId: id, first: fc)
            // Retain static-layer payloads for the rest of the session so a
            // later re-activation is instant. Skipped for time-coded/live
            // layers whose data changes with the slider.
            if layer.isStatic {
                layerCache.store(full, for: id)
            }
            stats.record(
                layerId: id,
                total: full.features.count,
                bySource: extractBySource(full.meta?["bySource"]?.value),
                available: extractInt(full.meta?["records_available"]?.value),
                truncated: (full.meta?["truncated"]?.value as? Bool) == true
            )
            // A later page that failed is stated, not swallowed: the layer
            // shows what loaded and the Layers tab reads "N of M".
            errorMessage = pagingNote.map { "[\(registry.displayName(for: layer))] \($0)" }
            await holdLoadingFloor(startedAt: startedAt)
            layerLoadState.removeValue(forKey: id)
        } catch is CancellationError {
            await holdLoadingFloor(startedAt: startedAt)
            markCancelled(id)
        } catch let url as URLError where url.code == .cancelled {
            await holdLoadingFloor(startedAt: startedAt)
            markCancelled(id)
        } catch {
            errorMessage = "[\(registry.displayName(for: layer))] \(error.localizedDescription)"
            await holdLoadingFloor(startedAt: startedAt)
            layerLoadState.removeValue(forKey: id)
        }
    }

    /// The map holds at most this many features of one layer. A layer FC
    /// can hold hundreds of thousands of rows (one crime layer measured
    /// ~300 MB unbounded — dataapi.c), which no phone renders; past this bound
    /// the Layers tab states "N of M" from the server's own count instead of
    /// loading more. The bound is the VIEW's: every row stays reachable
    /// server-side by offset.
    static let layerFeatureCap = 50_000
    private static let layerPageSize = 10_000

    private func metaInt(_ meta: [String: AnyCodable]?, _ key: String) -> Int? {
        let v = meta?[key]?.value
        if let n = v as? Int { return n }
        if let d = v as? Double { return Int(d) }
        if let n = v as? NSNumber { return n.intValue }
        return nil
    }

    /// Follows `_meta.next_offset` through GET /api/layers/:id/geojson while
    /// the server reports `truncated`, publishing each page as it lands.
    /// Only a layer FC (its `_meta` names a `layer`) is paged — a source's
    /// FeatureCollection carries no such cursor. The returned collection's
    /// `_meta` is the first page's with `records_used`/`truncated` restated
    /// for everything loaded, so a cached copy reports the same "N of M".
    private func pageLayerRemainder(layerId: String,
                                    first: FeatureCollection) async throws -> (FeatureCollection, String?) {
        guard var meta = first.meta,
              (meta["truncated"]?.value as? Bool) == true,
              meta["layer"]?.value is String,
              var next = metaInt(meta, "next_offset") else { return (first, nil) }
        let available = metaInt(meta, "records_available")
        var used = metaInt(meta, "records_used") ?? first.features.count
        var features = first.features
        let api = apiClient.api
        var more = true
        var note: String?
        while more, used < Self.layerFeatureCap {
            try Task.checkCancellation()
            let want = min(Self.layerPageSize, Self.layerFeatureCap - used)
            let page: FeatureCollection
            do {
                page = try await api.layerGeoJSONPage(layerId: layerId, limit: want, offset: next)
            } catch {
                // A cancelled walk (layer toggled off) must stay a
                // cancellation — URLSession reports it as URLError.cancelled.
                if Task.isCancelled { throw error }
                note = "stopped after \(used.formatted())\(available.map { " of \($0.formatted())" } ?? "") features — the next page failed: \(error.localizedDescription)"
                break
            }
            try Task.checkCancellation()
            features.append(contentsOf: page.features)
            featuresByLayer[layerId] = features
            let got = metaInt(page.meta, "records_used") ?? page.features.count
            used += got
            if got == 0 { break }
            if (page.meta?["truncated"]?.value as? Bool) == true, let n = metaInt(page.meta, "next_offset") {
                next = n
            } else {
                more = false
            }
        }
        meta["records_used"] = AnyCodable(used)
        meta["truncated"] = AnyCodable(available.map { used < $0 } ?? more)
        return (FeatureCollection(features: features, meta: meta), note)
    }

    /// The server's declared total when the loaded part is smaller than it —
    /// nil for a complete load or an uncounted one.
    private func partialAvailable(_ meta: [String: AnyCodable]?) -> Int? {
        guard (meta?["truncated"]?.value as? Bool) == true,
              let avail = metaInt(meta, "records_available") else { return nil }
        return avail
    }

    /// Coerces the dynamic `_meta.bySource` payload (server emits it for
    /// unified-* collectors) into a `[String: Int]` ready for `FeatureStats`.
    /// Numeric fields can come through as Int or Double depending on JSON
    /// serialization; fall through with an empty dict otherwise.
    private func extractBySource(_ value: Any?) -> [String: Int]? {
        guard let dict = value as? [String: Any] else { return nil }
        var out: [String: Int] = [:]
        for (k, v) in dict {
            if let n = v as? Int       { out[k] = n }
            else if let d = v as? Double { out[k] = Int(d) }
            else if let n = v as? NSNumber { out[k] = n.intValue }
        }
        return out.isEmpty ? nil : out
    }

    /// `_meta.records_available` arrives as Int or Double.
    private func extractInt(_ value: Any?) -> Int? {
        if let n = value as? Int { return n }
        if let d = value as? Double { return Int(d) }
        return nil
    }

    private func holdLoadingFloor(startedAt: Date) async {
        let elapsed = Date().timeIntervalSince(startedAt)
        if elapsed < 0.35 {
            try? await Task.sleep(for: .milliseconds(Int((0.35 - elapsed) * 1000)))
        }
    }

    /// Show the red ✗ badge for ~10s, then clear — unless a newer fetch for
    /// the same layer takes over in the meantime (it'll set `.loading` and
    /// our staleness check below leaves it alone).
    private func markCancelled(_ id: String) {
        layerLoadState[id] = .cancelled
        Task { @MainActor in
            try? await Task.sleep(for: .seconds(10))
            if layerLoadState[id] == .cancelled {
                layerLoadState[id] = nil
            }
        }
    }

    private func flyTo(_ coord: CLLocationCoordinate2D) {
        withAnimation(.easeInOut(duration: 0.6)) {
            cameraPosition = .region(
                MKCoordinateRegion(
                    center: coord,
                    span: MKCoordinateSpan(latitudeDelta: 0.08, longitudeDelta: 0.08)
                )
            )
        }
    }

    /// One-shot post-onboarding intro. Snaps the camera out to a space-level
    /// view of the planet (no animation, so the first frame really is "from
    /// far away"), then on the next runloop tick glides down into the
    /// standard Japan region.
    private func introFlyIn() {
        let japan = CLLocationCoordinate2D(latitude: 36.2, longitude: 138.25)
        cameraPosition = .camera(
            MapCamera(centerCoordinate: japan,
                      distance: 26_000_000, heading: 0, pitch: 0)
        )
        Task { @MainActor in
            // One runloop tick so the space-level frame actually renders
            // before we start the glide down.
            try? await Task.sleep(for: .milliseconds(50))
            withAnimation(.easeInOut(duration: 2.2)) {
                cameraPosition = .region(
                    MKCoordinateRegion(
                        center: japan,
                        span: MKCoordinateSpan(latitudeDelta: 14, longitudeDelta: 14)
                    )
                )
            }
        }
    }

    /// Screen-wide pulsing border, drawn only while the time slider is in
    /// replay mode. Sits in a sibling layer above the NavigationStack with
    /// `.ignoresSafeArea()` so it traces the device's full perimeter; the
    /// rounded-rect corner radius matches the iPhone screen mask so the OS
    /// clip is invisible. `allowsHitTesting(false)` keeps map gestures
    /// unobstructed.
    @ViewBuilder
    private var replayBorder: some View {
        if playback.isReplaying {
            // Deliberately oversized corner radius: the OS clips the view
            // to the device's actual display mask, so an oversized rounded
            // rect produces a curve that "flows" further into the corners
            // rather than meeting the screen edge with a sharp transition.
            RoundedRectangle(cornerRadius: 55, style: .continuous)
                .strokeBorder(theme.accent.opacity(0.85), lineWidth: replayPulseOn ? 4 : 1.5)
                .ignoresSafeArea()
                .allowsHitTesting(false)
                .transition(.opacity)
        }
    }
}

extension MKMapRect {
    var midCoordinate: CLLocationCoordinate2D {
        MKMapPoint(x: midX, y: midY).coordinate
    }
}

// Required so SwiftUI's `.sheet(item:)` can drive presentation off
// the optional fetched scene.
extension MKLookAroundScene: @retroactive Identifiable {
    public var id: ObjectIdentifier { ObjectIdentifier(self) }
}

/// Shared marker style used on the main map and on the Saved tab's map.
/// Layer color tinted circle with the layer's SF Symbol stamped on top.
/// `scale` is applied to the circle and the glyph; default 1 (22pt circle).
@ViewBuilder
func mapPinView(symbol: String, color: Color, opacity: Double = 1, scale: CGFloat = 1) -> some View {
    let size: CGFloat = 22 * scale
    ZStack {
        Circle()
            .fill(color.opacity(opacity))
            .frame(width: size, height: size)
        // Fixed size on purpose, and not routed through `Typography`: the glyph
        // is geometrically locked to the `22 * scale` disc above it and to the
        // pin's map anchor. Growing it with Dynamic Type would spill it out of
        // the circle and make dense layers unreadable. It is already at the
        // 11 pt floor at the default `scale` of 1, and it carries no text —
        // the annotation's own title is what VoiceOver reads.
        Image(systemName: symbol)
            .font(.system(size: 11 * scale, weight: .bold))
            .foregroundStyle(.white)
            .accessibilityHidden(true)
    }
    .overlay(
        Circle().stroke(.white.opacity(0.85), lineWidth: 1)
    )
}
