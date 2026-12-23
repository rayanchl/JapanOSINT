import SwiftUI
import Combine

/// Loads and caches the layer catalogue (~129 entries) from /api/layers.
/// Falls back to the last successful response cached in UserDefaults so the
/// app launches usable even when the backend is unreachable.
@MainActor
final class LayerRegistry: ObservableObject {
    @Published private(set) var layers: [LayerDef] = []
    /// Category labels in the order `/api/layers` first mentions each one —
    /// the server's own taxonomy order (`core/layers.def`). `layers` is
    /// re-sorted alphabetically for lookup and caching, which loses that
    /// order, so it is captured from the decoded array before the sort.
    @Published private(set) var categoryOrder: [String] = []
    @Published private(set) var isLoading = false
    @Published private(set) var lastError: String?

    /// The country under the Map tab's centre (GET /api/countries/at), which
    /// scopes the Layers tab. nil until first answered; `activeCountryError`
    /// is set when the request failed (the tab then hides nothing).
    @Published private(set) var activeCountry: ActiveCountry?
    @Published private(set) var activeCountryError: String?
    /// Answers memoised per 0.1° cell, so small pans cost nothing.
    private var countryMemo: [String: ActiveCountry] = [:]
    private var countryRequestSeq = 0

    /// Called by the Map tab when the camera settles.
    func updateActiveCountry(lat: Double, lon: Double, baseURL: String) async {
        guard lat.isFinite, lon.isFinite else { return }
        var l = lon
        while l > 180 { l -= 360 }
        while l < -180 { l += 360 }
        let key = "\(Int((lat * 10).rounded())):\(Int((l * 10).rounded()))"
        if let hit = countryMemo[key] {
            activeCountry = hit
            activeCountryError = nil
            return
        }
        countryRequestSeq += 1
        let mine = countryRequestSeq
        do {
            let ans = try await API(baseURL: baseURL).countryAt(lat: lat, lon: l)
            guard mine == countryRequestSeq else { return }
            countryMemo[key] = ans
            activeCountry = ans
            activeCountryError = nil
        } catch {
            guard mine == countryRequestSeq else { return }
            activeCountryError = error.localizedDescription
        }
    }

    /// The scope the Layers tab filters on; nil = unknown (hide nothing).
    var activeScope: Set<String>? {
        if activeCountryError != nil { return nil }
        return activeCountry?.scopeSet
    }

    private let cacheKey = "layerRegistryCache.v1"
    private let categoryOrderKey = "layerRegistryCategoryOrder.v1"

    init() {
        if let data = UserDefaults.standard.data(forKey: cacheKey),
           let cached = try? JSONDecoder().decode([LayerDef].self, from: data) {
            layers = cached
            // A cache written before the order was stored has none: fall back
            // to the order the cached layers are in until the first reload.
            categoryOrder = UserDefaults.standard.stringArray(forKey: categoryOrderKey)
                ?? Self.firstAppearance(of: cached)
        }
    }

    /// Each category label once, in the order it first appears.
    private static func firstAppearance(of layers: [LayerDef]) -> [String] {
        var seen = Set<String>()
        var order: [String] = []
        for l in layers where !seen.contains(l.categoryLabel) {
            seen.insert(l.categoryLabel)
            order.append(l.categoryLabel)
        }
        return order
    }

    func bootstrap(baseURL: String) async {
        await reload(baseURL: baseURL)
    }

    func reload(baseURL: String) async {
        let api = API(baseURL: baseURL)
        isLoading = true
        lastError = nil
        defer { isLoading = false }
        do {
            let received = try await api.layers()
            let order = Self.firstAppearance(of: received)
            let fresh = received.sorted { lhs, rhs in
                if lhs.categoryLabel == rhs.categoryLabel { return lhs.name < rhs.name }
                return lhs.categoryLabel < rhs.categoryLabel
            }
            layers = fresh
            categoryOrder = order
            UserDefaults.standard.set(order, forKey: categoryOrderKey)
            if let data = try? JSONEncoder().encode(fresh) {
                UserDefaults.standard.set(data, forKey: cacheKey)
            }
        } catch {
            lastError = error.localizedDescription
        }
    }

    func layer(for id: String) -> LayerDef? {
        layers.first(where: { $0.id == id })
    }

    /// Friendly display labels for layers whose backend-generated name
    /// (kebab → Title-Case) is too verbose or leaks implementation detail.
    /// Anything not in this map falls back to `LayerDef.name` unchanged.
    private static let displayNameOverrides: [String: String] = [
        "unified-trains": "Trains",
        "unified-subways": "Subways",
        "unified-buses": "Buses",
        "unified-ais-ships": "Ships",
        "unified-port-infra": "Ports",
        "unified-station-footprints": "Station Footprints",
        "unified-airports": "Airports",
        "unified-flights": "Flights",
        "transit-vehicles": "Transit (World)",
        "maritime-chokepoints": "Chokepoints",
        "unified-highway": "Expressways",
        "mlit-n05-rail-history": "Abandoned Rail",
    ]

    /// Single source of truth for what label to render in the UI.
    func displayName(for layer: LayerDef) -> String {
        Self.displayNameOverrides[layer.id] ?? layer.name
    }

    /// ID-only variant for surfaces that don't have a `LayerDef` in scope
    /// (e.g. saved cards reconstructing from a stored layer id).
    static func displayName(forId id: String) -> String {
        if let override = displayNameOverrides[id] { return override }
        return id
            .split(separator: "-")
            .map { $0.prefix(1).uppercased() + $0.dropFirst() }
            .joined(separator: " ")
    }

    var byCategory: [(category: String, layers: [LayerDef])] {
        Dictionary(grouping: layers, by: \.categoryLabel)
            .map { ($0.key, $0.value.sorted { $0.name < $1.name }) }
            .sorted { $0.category < $1.category }
    }

    // Semantic color hex strings — kept in sync with ThemePalette.cyberpunk
    // so an icon's tint reads the same regardless of which palette is active
    // (still works in light system theme, just less neon).
    private static let semanticOrange = "#ffb347"  // theme.warning
    private static let semanticGreen  = "#00ff88"  // theme.success / accentAlt
    private static let semanticRed    = "#ff3860"  // theme.danger
    private static let semanticBlue   = "#4fc3f7"  // standard layer-blue
    private static let semanticYellow = "#ffd600"
    private static let semanticBrown  = "#8d6e63"

    /// Per-layer color override. Used for layers whose meaning has an obvious
    /// color (water → blue, fire → red, vegetation → green). Anything not in
    /// this map falls back to the deterministic-hash palette below.
    private static let colorOverrides: [String: String] = [
        // User-requested explicit pins
        "rice-paddies":         semanticOrange,  // carrot
        "tea-zones":            "#2e7d32",       // matcha-leaf dark green
        "red-light-zones":      semanticRed,
        "sento-public-baths":   semanticBlue,
        "vending-machines":     semanticRed,
        "wifi-networks":        semanticBlue,
        "onsen-map":            semanticRed,     // hot water

        // Other obvious semantic pins
        "river":                semanticBlue,
        "water-infra":          semanticBlue,
        "dam-water-level":      semanticBlue,
        "ocean":                semanticBlue,
        "jma-tide":             semanticBlue,
        "jma-ocean-temp":       semanticBlue,
        "jma-ocean-wave":       semanticBlue,
        "nowphas-wave":         semanticBlue,
        "tsunami":              semanticBlue,
        "submarine-cables":     semanticBlue,
        "maritime-chokepoints": semanticOrange,
        "transit-vehicles":     semanticGreen,

        "volcano":              semanticRed,
        "fire-station-map":     semanticRed,
        "earthquake":           semanticRed,
        "jma-intensity":        semanticRed,
        "jshis-seismic":        semanticRed,
        "hi-net":               semanticRed,
        "k-net":                semanticRed,
        "warnings":             semanticRed,
        "hazard":               semanticRed,
        "hazard-map-portal":    semanticRed,
        "drone-nofly":          semanticRed,
        "yakuza-hq":            semanticRed,
        "wanted-persons":       semanticRed,
        "bird-flu-outbreaks":   semanticRed,
        "bear-encounters":      semanticBrown,
        "phone-scam-hotspots":  semanticRed,
        "crime":                semanticRed,
        "kanagawa-police":      semanticRed,
        "jpcert-alerts":        semanticRed,
        "ipa-alerts":           semanticRed,

        "national-parks":       semanticGreen,
        "sakura-front":         "#f8bbd0",  // sakura pink

        "electrical-grid":      semanticYellow,
        "energy":               semanticYellow,
        "ev-charging":          semanticYellow,
        "wind-turbines":        semanticGreen,
        "nuclear-facilities":   semanticYellow,
        "radiation":            semanticYellow,

        "weather":              semanticBlue,
        "air-quality":          semanticBlue,

        // v2 taxonomy layers (server core/layers.def)
        "police-crime-points":  semanticRed,
        "police-crime-heatmap": semanticOrange,   // density, not incidents
        "police-facilities":    semanticBlue,
        "earthquakes":          semanticRed,
        "volcanoes":            semanticRed,
        "wildfires":            semanticRed,
        "floods":               semanticBlue,
        "satellite-imagery":    semanticGreen,
        "satellite-orbits":     semanticGreen,
        "airspace-zones":       semanticBlue,
        "dns-web":              semanticBlue,
        "cyber":                semanticRed,
        "emergency":            semanticRed,
        "shipping":             semanticBlue,
        // World hazards / conflict layers (core/layers.def hazards block)
        "disaster-alerts":      semanticOrange,
        "natural-events":       semanticYellow,
        "weather-alerts":       "#ab47bc",
        "conflict-frontlines":  semanticRed,
        "conflict-zones":       "#c62828",
        "conflict-events":      "#ad1457",
        "country-risk":         "#8e24aa",
        "gdelt":                "#ff8a65",
        "satellite-ground-stations": semanticGreen,
        "world-places":         "#78909c",
        "malware-c2":           semanticRed,
        // world/scm-arcs-tv block (core/layers.def)
        "supply-chain-facilities": "#8d6e63",
        "malware-links":        "#ff1744",
        "live-tv":              "#7e57c2",
        "news-geotagged":       semanticOrange,
        "telegram-geotagged":   "#29b6f6",
        "unassigned-geocoded":  "#78909c",

        // Every remaining curated id in core/layers.def (plus public-safety),
        // so no server layer falls through to the hashed palette.
        "cameras":              "#7e57c2",
        "jp-cam-discovery":     "#7e57c2",
        "webcams":              "#7e57c2",
        "environment":          semanticGreen,
        "jp-safecast":          semanticYellow,
        "transport":            semanticGreen,
        "unified-trains":       semanticGreen,
        "unified-subways":      "#26a69a",
        "unified-buses":        "#8bc34a",
        "unified-flights":      "#42a5f5",
        "unified-airports":     "#42a5f5",
        "aviation":             "#42a5f5",
        "unified-highway":      semanticOrange,
        "traffic-incidents":    semanticOrange,
        "bike-share-stations":  "#aed581",
        "jp-transport-data":    semanticGreen,
        "unified-port-infra":   semanticBlue,
        "unified-ais-ships":    semanticBlue,
        "maritime-data":        semanticBlue,
        "telecom":              "#4dd0e1",
        "internet":             "#4dd0e1",
        "jp-peeringdb":         "#4dd0e1",
        "infrastructure":       "#90a4ae",
        "mlit-data":            "#90a4ae",
        "jp-mlit-geo":          "#90a4ae",
        "construction":         semanticBrown,
        "offshore-platforms":   semanticBrown,
        "jp-power-grid":        semanticYellow,
        "jp-power-utilities":   semanticYellow,
        "population":           "#ce93d8",
        "demographics":         "#ce93d8",
        "estat-data":           "#ce93d8",
        "resas-data":           "#ce93d8",
        "jp-estat-dashboard":   "#ce93d8",
        "health":               "#ef5350",
        "health-estimates":     "#ef5350",
        "jp-health-data":       "#ef5350",
        "economy":              semanticYellow,
        "commerce":             semanticOrange,
        "business-registrations": "#ffb74d",
        "jp-business-data":     "#ffb74d",
        "labour":               "#ffb74d",
        "finance":              "#ffd54f",
        "jp-boj-data":          "#ffd54f",
        "jp-jpx-markets":       "#ffd54f",
        "jp-finance-pivots":    "#ffd54f",
        "jp-corporate-filings": "#ffd54f",
        "defense":              "#607d8b",
        "government-data":      "#5c6bc0",
        "jp-govt-data":         "#5c6bc0",
        "jp-govt-pivots":       "#5c6bc0",
        "jp-municipal-data":    "#5c6bc0",
        "politics":             "#5c6bc0",
        "registries":           "#5c6bc0",
        "regulatory":           "#5c6bc0",
        "legal":                "#3f51b5",
        "geodata":              "#78909c",
        "jp-geo-reference":     "#78909c",
        "research":             "#66bb6a",
        "jp-cinii-research":    "#66bb6a",
        "jp-openalex":          "#66bb6a",
        "jp-weko-repos":        "#66bb6a",
        "jp-archives":          semanticBrown,
        "jp-ndl-data":          semanticBrown,
        "jp-search-cultural":   "#f06292",
        "jp-manhole-sakura":    "#f8bbd0",
        "media-news":           semanticOrange,
        "jp-local-news":        semanticOrange,
        "jp-media-feeds":       semanticOrange,
        "jp-google-trends":     "#ff9800",
        "jp-wikimedia-photos":  "#bdbdbd",
        "jp-social-media":      "#1da1f2",
        "jp-bbs-forums":        "#1da1f2",
        "technology":           "#4dd0e1",
        "jp-cyber-recon":       semanticRed,
        "jp-jpcert":            semanticRed,
        "threat-intel":         semanticRed,
        "law-enforcement":      semanticRed,
        "jp-police-data":       semanticRed,
        "investigation":        "#ab47bc",
        "disaster":             semanticOrange,
        "aid":                  "#26a69a",
        "public-safety":        semanticRed,
        "health-facilities":   semanticRed,
        "mortality-cases":     semanticRed,
        "childcare-facilities": semanticGreen,
        "public-facilities":   semanticBlue,
        "sports-recreation-facilities": semanticGreen,
        "service-requests":    semanticOrange,
        "traffic-counts":      semanticYellow,
        "footfall-counts":     semanticYellow,
        "cultural-heritage":   semanticBrown,
        "points-of-interest":  semanticBlue,
        "resource-extraction": semanticBrown,
        "space-weather":       semanticOrange,
        "association-registrations": semanticBlue,
        "safety-equipment":     semanticRed,
        "jma-weather-data":     semanticBlue,
        "jma-seismic-data":     semanticRed,
        "jma-ocean-data":       semanticBlue,
        "jma-hazard-data":      semanticRed,
        "jp-satellite-imagery": semanticGreen,
        "space-events":         "#7e57c2",
        "fireball-events":      "#ff8a65",
        "geomagnetic-observatories": "#7e57c2",
    ]

    /// Generated per-record_type catch-all layers (`rt-<record_type>`,
    /// core/miscapi.c) are uncurated: one neutral style for all of them.
    private static let rtLayerColor = "#78909c"
    private static let rtLayerSymbol = "tag.circle"

    /// A stable color per layer for icon tinting. Uses semantic overrides
    /// when defined, else a deterministic hash of the id over a fixed palette.
    func color(for layerId: String) -> Color {
        if let hex = Self.colorOverrides[layerId] { return Color(hex: hex) }
        if layerId.hasPrefix("rt-") { return Color(hex: Self.rtLayerColor) }

        let palette: [String] = [
            "#ff4444", "#4fc3f7", "#66bb6a", "#ffb74d", "#ffd600", "#ce93d8",
            "#4dd0e1", "#aed581", "#42a5f5", "#ef5350", "#78909c", "#f06292",
            "#1da1f2", "#ff9800", "#8bc34a", "#26a69a", "#7e57c2", "#bdbdbd"
        ]
        var h: UInt32 = 2_166_136_261
        for byte in layerId.utf8 {
            h ^= UInt32(byte)
            h &*= 16_777_619
        }
        return Color(hex: palette[Int(h % UInt32(palette.count))])
    }

    /// Per-feature colour for the layers whose features carry their own
    /// measured value (same ramps as the site's MapView overrides):
    ///   conflict-zones  the zone's `event_count`
    ///   country-risk    `inform_risk`, INFORM's published 0-10 score
    /// A feature without the value is grey (unmeasured), never shaded as if
    /// it had one. Every other layer keeps its layer colour.
    func color(for feature: GeoFeature) -> Color {
        func num(_ key: String) -> Double? {
            let v = feature.properties[key]?.value
            if let d = v as? Double { return d }
            if let i = v as? Int { return Double(i) }
            return nil
        }
        func ramp(_ x: Double, _ stops: [(Double, String)]) -> Color {
            var hex = stops[0].1
            for (t, h) in stops where x >= t { hex = h }
            return Color(hex: hex)
        }
        switch feature.layerId {
        case "conflict-zones":
            guard let n = num("event_count") else { return Color(hex: "#6b7280") }
            return ramp(n, [(0, "#ffcc80"), (20, "#ff7043"), (100, "#e53935"), (500, "#8e0000")])
        case "country-risk":
            guard let r = num("inform_risk") else { return Color(hex: "#6b7280") }
            return ramp(r, [(0, "#e8f5e9"), (2, "#a5d6a7"), (4, "#fff176"), (6, "#ff8a65"), (8, "#c62828")])
        default:
            return color(for: feature.layerId)
        }
    }

    /// Hand-picked SF Symbol per layer id. Keeps the substring heuristic
    /// below as a fallback for any layer that isn't explicitly mapped, so
    /// newly added layers still get a sensible icon.
    private static let symbolOverrides: [String: String] = [
        // Environment / weather / seismic
        "weather":             "cloud.sun.fill",
        "earthquake":          "waveform.path.ecg",
        "jma-intensity":       "waveform.path.ecg",
        "jma-ocean-temp":      "thermometer.medium",
        "jma-ocean-wave":      "water.waves",
        "jma-tide":            "water.waves",
        "nowphas-wave":        "water.waves",
        "hi-net":              "waveform.path.badge.plus",
        "k-net":               "waveform.path",
        "jshis-seismic":       "waveform.path.ecg",
        "volcano":             "flame.fill",
        "tsunami":             "water.waves",
        "bear-encounters":     "pawprint.fill",
        "bird-flu-outbreaks":  "bird.fill",
        "sakura-front":        "leaf.fill",
        "wdcgg-co2":           "smoke.fill",
        "air-quality":         "wind",
        "radiation":           "atom",
        "ocean":               "water.waves",
        "warnings":            "exclamationmark.triangle.fill",

        // v2 taxonomy layers (server core/layers.def). Points and heatmap
        // carry distinct icons on purpose — they are distinct layers that
        // never share sources.
        "police-crime-points":  "exclamationmark.shield.fill",
        "police-crime-heatmap": "chart.bar.fill",
        "police-facilities":    "shield.lefthalf.filled",
        "earthquakes":          "waveform.path.ecg",
        "volcanoes":            "flame.fill",
        "wildfires":            "flame.fill",
        "floods":               "water.waves",
        "satellite-orbits":     "circle.dashed",
        "airspace-zones":       "airplane.circle.fill",
        "dns-web":              "network",
        "shipping":             "ferry.fill",
        "government-data":      "building.columns.fill",
        "geodata":              "map.fill",
        "defense":              "shield.fill",
        "disaster-alerts":      "exclamationmark.triangle.fill",
        "natural-events":       "tornado",
        "weather-alerts":       "cloud.bolt.rain.fill",
        "conflict-frontlines":  "flag.2.crossed.fill",
        "conflict-zones":       "flame.fill",
        "conflict-events":      "burst.fill",
        "country-risk":         "shield.lefthalf.filled",
        // "gdelt" and "satellite-ground-stations" already have symbols below.
        "unassigned-geocoded":  "mappin.and.ellipse",

        // Safety / hazard / crime
        "hazard":              "exclamationmark.triangle.fill",
        "hazard-map-portal":   "exclamationmark.triangle.fill",
        "bosai-shelter":       "house.lodge.fill",
        "aed-map":             "heart.text.square.fill",
        "koban-map":           "shield.lefthalf.filled",
        "fire-station-map":    "flame.fill",
        "crime":               "exclamationmark.shield.fill",
        "emergency":           "cross.case.fill",
        "drone-nofly":         "airplane.circle.fill",
        "jcg-patrol":          "shield.righthalf.filled",
        "phone-scam-hotspots": "phone.badge.waveform.fill",
        "wanted-persons":      "person.fill.questionmark",
        "yakuza-hq":           "exclamationmark.shield.fill",
        "red-light-zones":     "light.beacon.max.fill",
        "kanagawa-police":     "shield.lefthalf.filled",

        // Transport
        "transport":                  "tram.fill",
        "full-transport":             "tram.fill",
        "unified-trains":             "tram.fill",
        "unified-subways":            "tram.fill",
        "unified-buses":              "bus",
        "unified-ais-ships":          "ferry.fill",
        "unified-port-infra":         "ferry.fill",
        "unified-stations":           "tram.fill",
        "unified-station-footprints": "square.dashed",
        "unified-airports":           "airplane",
        "unified-flights":            "airplane",
        "transit-vehicles":           "bus.fill",
        "maritime-chokepoints":       "scope",
        "unified-highway":            "car.2.fill",
        "highway-traffic":            "car.2.fill",
        "jartic-traffic":             "car.2.fill",
        "bus-routes":                 "bus.fill",
        "ferry-routes":               "ferry.fill",
        "lighthouse-map":             "light.beacon.max",
        "haneda-flights":             "airplane.departure",
        "narita-flights":             "airplane.departure",
        "kansai-flights":             "airplane.departure",
        "mlit-n02-stations":          "tram.fill",
        "mlit-n05-rail-history":      "tram.fill",
        "mlit-n07-bus-routes":        "bus.fill",
        "mlit-p02-airports":          "airplane",
        "mlit-p11-bus-stops":         "bus",
        "mlit-c02-ports":             "ferry.fill",
        "osm-transport-buses":        "bus",
        "osm-transport-subways":      "tram.fill",
        "osm-transport-trains":       "tram.fill",
        "osm-transport-ports":        "ferry.fill",
        "maritime":                   "ferry.fill",
        "maritime-ais":               "ferry.fill",
        "marine-traffic":             "ferry.fill",
        "vessel-finder":              "ferry.fill",
        "gtfs-jp":                    "bus.doubledecker",
        "aviation":                   "airplane",
        "flight-adsb":                "airplane",

        // Infrastructure / energy / utilities
        "infrastructure":          "wrench.and.screwdriver.fill",
        "electrical-grid":         "bolt.fill",
        "gas-network":             "flame.fill",
        "water-infra":             "drop.fill",
        "cell-towers":             "antenna.radiowaves.left.and.right",
        "5g-coverage":             "antenna.radiowaves.left.and.right",
        "nuclear-facilities":      "atom",
        "gas-stations":            "fuelpump.fill",
        "ev-charging":             "bolt.car.fill",
        "dam-water-level":         "drop.triangle.fill",
        "internet-exchanges":      "server.rack",
        "submarine-cables":        "cable.connector",
        "data-centers":            "server.rack",
        "petroleum-stockpile":     "drop.degreesign",
        "wind-turbines":           "wind",
        "amateur-radio-repeaters": "dot.radiowaves.left.and.right",
        "famous-places":           "star.fill",
        "telecom":                 "antenna.radiowaves.left.and.right",
        "energy":                  "bolt.fill",
        "parking-facilities":      "parkingsign.square.fill",
        "river":                   "drop.fill",

        // Industry
        "auto-plants":        "car.side.fill",
        "steel-mills":        "hammer.fill",
        "petrochemical":      "flask.fill",
        "refineries":         "flask.fill",
        "semiconductor-fabs": "cpu.fill",
        "shipyards":          "ferry.fill",

        // Health
        "hospital-map": "cross.case.fill",
        "pharmacy-map": "pills.fill",
        "health":       "cross.case.fill",

        // Government
        "government-buildings": "building.columns.fill",
        "city-halls":           "building.columns.fill",
        "courts-prisons":       "scale.3d",
        "embassies":            "flag.fill",
        "houjin-bangou":        "doc.text.magnifyingglass",

        // Defense
        "jsdf-bases":           "shield.fill",
        "usfj-bases":           "flag.checkered",
        "radar-sites":          "dot.radiowaves.up.forward",
        "coast-guard-stations": "ferry.fill",
        "radar":                "dot.radiowaves.up.forward",

        // Marketplace / commercial / leisure
        "classifieds":          "tag.fill",
        "real-estate":          "house.fill",
        "job-boards":           "briefcase.fill",
        "mlit-transaction":     "yensign.circle.fill",
        "convenience-stores":   "cart.fill",
        "tabelog-restaurants":  "fork.knife",
        "mercari-trending":     "bag.fill",
        "suumo-rental-density": "house.fill",
        "karaoke-chains":       "mic.fill",
        "pachinko-density":     "circle.dotted",
        "manga-net-cafes":      "book.fill",
        "themed-cafes":         "cup.and.saucer.fill",
        "vending-machines":     "cabinet.fill",
        "onsen-map":            "thermometer.variable.and.figure",
        "sento-public-baths":   "drop.fill",
        "ski-resorts":          "snowflake",
        "racetracks":           "flag.checkered",
        "stadiums":             "sportscourt.fill",

        // Tourism / culture
        "shrine-temple":    "building.columns.fill",
        "castles":          "building.fill",
        "museums":          "books.vertical.fill",
        "anime-pilgrimage": "sparkles",
        "unesco-heritage":  "globe.asia.australia.fill",
        "national-parks":   "tree.fill",

        // Cyber
        "cameras":              "video.fill",
        "shodan-iot":           "network",
        "insecam-webcams":      "video.fill",
        "wifi-networks":        "wifi",
        "censys-japan":         "network",
        "nicter-darknet":       "moon.stars.fill",
        "nicter-stats":         "chart.bar.fill",
        "tor-exit-nodes":       "globe.badge.chevron.backward",
        "google-dorking":       "magnifyingglass",
        "fofa-jp":              "magnifyingglass.circle.fill",
        "quake360-jp":          "magnifyingglass.circle.fill",
        "urlscan-jp":           "link.circle.fill",
        "wayback-jp":           "clock.arrow.circlepath",
        "github-leaks-jp":      "terminal.fill",
        "grayhat-buckets":      "externaldrive.fill",
        "ipa-alerts":           "exclamationmark.shield.fill",
        "jpcert-alerts":        "exclamationmark.shield",
        "certstream-jp":        "lock.shield.fill",
        "strava-heatmap-bases": "figure.run",
        "greynoise-jp":         "network.badge.shield.half.filled",
        "cyber":                "network",
        "malware-c2":           "server.rack",
        "supply-chain-facilities": "building.2.fill",
        "malware-links":        "point.3.connected.trianglepath.dotted",
        "live-tv":              "tv.fill",
        "world-places":         "mappin.circle",
        "news-geotagged":       "newspaper.fill",
        "telegram-geotagged":   "paperplane.fill",
        "camera-discovery":     "video.fill",

        // Social / news
        "social":            "bubble.left.and.bubble.right.fill",
        "twitter-geo":       "bubble.left.and.bubble.right.fill",
        "facebook-geo":      "bubble.left.fill",
        "chan-5ch":          "bubble.left.and.bubble.right",
        "bird-makeup-jp":    "bird.fill",
        "misskey-timeline":  "bubble.left.fill",
        "note-com-trending": "square.and.pencil",
        "hatena-bookmark":   "bookmark.fill",
        "gdelt":             "globe.americas.fill",
        "news-feed":         "newspaper.fill",

        // Statistics / economy
        "estat-census":     "person.3.fill",
        "resas-population": "person.3.fill",
        "resas-tourism":    "suitcase.fill",
        "resas-industry":   "building.2.fill",
        "population":       "person.3.fill",
        "economy":          "yensign.circle.fill",
        "edinet-filings":   "doc.text.fill",
        "landprice":        "yensign.square.fill",
        "landuse":          "map.fill",

        // Geospatial / basemap
        "basemap":          "map.fill",
        "elevation":        "mountain.2.fill",
        "geocode":          "mappin.and.ellipse",
        "google-my-maps":   "mappin.circle.fill",
        "admin-boundaries": "square.dashed.inset.filled",
        "poi":              "mappin.and.ellipse",

        // Agriculture / food
        "tea-zones":          "leaf.fill",
        "rice-paddies":       "carrot.fill",
        "wineries-craftbeer": "wineglass.fill",
        "sake-breweries":     "wineglass.fill",
        "wagyu-ranches":      "fork.knife",
        "fish-markets":       "fish.fill",

        // Misc
        "japan-post-offices": "envelope.fill",
        "manhole-covers":     "circle.grid.cross.fill",

        // Satellite
        "satellite":                 "globe.asia.australia.fill",
        "satellite-ground-stations": "dot.radiowaves.left.and.right",
        "satellite-imagery":         "photo.fill",
        "satellite-tracking":        "scope",

        // Every remaining curated id in core/layers.def (plus public-safety),
        // so no server layer is left to the substring guess below.
        "environment":            "leaf.fill",
        "jp-safecast":            "atom",
        "research":               "graduationcap.fill",
        "jp-cinii-research":      "books.vertical.fill",
        "jp-openalex":            "graduationcap.fill",
        "jp-weko-repos":          "books.vertical.fill",
        "jp-ndl-data":            "books.vertical.fill",
        "jp-archives":            "archivebox.fill",
        "jp-search-cultural":     "theatermasks.fill",
        "jp-manhole-sakura":      "circle.grid.cross.fill",
        "finance":                "chart.line.uptrend.xyaxis",
        "jp-boj-data":            "yensign.circle.fill",
        "jp-jpx-markets":         "chart.line.uptrend.xyaxis",
        "jp-finance-pivots":      "yensign.square.fill",
        "jp-corporate-filings":   "doc.text.fill",
        "business-registrations": "building.2.fill",
        "jp-business-data":       "building.2.fill",
        "commerce":               "cart.fill",
        "labour":                 "briefcase.fill",
        "construction":           "hammer.fill",
        "legal":                  "scale.3d",
        "politics":               "megaphone.fill",
        "registries":             "doc.text.magnifyingglass",
        "regulatory":             "checkmark.shield.fill",
        "jp-govt-data":           "building.columns.fill",
        "jp-govt-pivots":         "building.columns.fill",
        "jp-municipal-data":      "building.columns.fill",
        "demographics":           "person.3.fill",
        "estat-data":             "chart.bar.fill",
        "resas-data":             "chart.bar.fill",
        "jp-estat-dashboard":     "chart.bar.fill",
        "health-estimates":       "heart.text.square.fill",
        "jp-health-data":         "cross.case.fill",
        "threat-intel":           "exclamationmark.shield.fill",
        "jp-cyber-recon":         "network.badge.shield.half.filled",
        "jp-jpcert":              "exclamationmark.shield",
        "internet":               "network",
        "jp-peeringdb":           "server.rack",
        "technology":             "cpu.fill",
        "investigation":          "magnifyingglass",
        "law-enforcement":        "shield.lefthalf.filled",
        "jp-police-data":         "shield.lefthalf.filled",
        "public-safety":          "shield.checkered",
        "health-facilities":     "cross.case.fill",
        "mortality-cases":       "heart.slash.fill",
        "childcare-facilities":  "figure.2.and.child.holdinghands",
        "public-facilities":     "building.columns.fill",
        "sports-recreation-facilities": "sportscourt.fill",
        "service-requests":      "phone.bubble.left.fill",
        "traffic-counts":        "gauge",
        "footfall-counts":       "figure.walk",
        "cultural-heritage":     "crown.fill",
        "points-of-interest":    "mappin.circle.fill",
        "resource-extraction":   "hammer.fill",
        "space-weather":         "sun.max.fill",
        "association-registrations": "person.3.fill",
        "safety-equipment":       "heart.text.square.fill",
        "disaster":               "exclamationmark.triangle.fill",
        "aid":                    "shippingbox.fill",
        "media-news":             "newspaper.fill",
        "jp-local-news":          "newspaper.fill",
        "jp-media-feeds":         "newspaper.fill",
        "jp-google-trends":       "chart.line.uptrend.xyaxis",
        "jp-wikimedia-photos":    "photo.on.rectangle",
        "jp-social-media":        "bubble.left.and.bubble.right.fill",
        "jp-bbs-forums":          "bubble.left.and.bubble.right",
        "webcams":                "video.fill",
        "jp-cam-discovery":       "video.fill",
        "maritime-data":          "ferry.fill",
        "jp-transport-data":      "tram.fill",
        "bike-share-stations":    "bicycle",
        "traffic-incidents":      "car.2.fill",
        "mlit-data":              "wrench.and.screwdriver.fill",
        "jp-mlit-geo":            "map.fill",
        "jp-geo-reference":       "map.fill",
        "jp-power-grid":          "bolt.fill",
        "jp-power-utilities":     "powerplug.fill",
        "offshore-platforms":     "drop.degreesign",
        "jma-weather-data":       "cloud.sun.fill",
        "jma-seismic-data":       "waveform.path.ecg",
        "jma-ocean-data":         "water.waves",
        "jma-hazard-data":        "exclamationmark.triangle.fill",
        "jp-satellite-imagery":   "photo.fill",
        "space-events":           "sparkles",
        "fireball-events":        "sparkles",
        "geomagnetic-observatories": "dot.radiowaves.left.and.right",
    ]

    /// SF Symbol per layer. Tries the explicit map first, then falls back
    /// to substring heuristics so newly added (un-mapped) layers still get
    /// a sensible icon.
    func symbol(for layerId: String) -> String {
        if let mapped = Self.symbolOverrides[layerId] { return mapped }
        if layerId.hasPrefix("rt-") { return Self.rtLayerSymbol }

        let id = layerId.lowercased()
        // Intel-source heuristics first — these need to win over more
        // generic substring matches below (e.g. "phishing" is more specific
        // than a fallthrough to a generic icon).
        if id.contains("phish") { return "envelope.badge.fill" }
        if id.contains("cve") || id.contains("ghsa") || id.contains("vuln") || id.contains("trickest") { return "ladybug.fill" }
        if id.contains("malware") || id.contains("ioc") || id.contains("urlhaus") || id.contains("threatfox") { return "shield.lefthalf.filled" }
        if id.contains("certstream") || id.contains("crtsh") { return "lock.shield.fill" }
        if id.contains("leak") || id.contains("buckets") || id.contains("grayhat") { return "doc.text.magnifyingglass" }
        if id.contains("github") || id.contains("poc") { return "hammer.fill" }
        if id.contains("rss") || id.contains("news") || id.contains("nhk") { return "newspaper.fill" }
        if id.contains("protest") || id.contains("tmp-protest") { return "megaphone.fill" }
        if id.contains("edinet") || id.contains("filing") || id.contains("disclosure") { return "doc.richtext" }
        if id.contains("censys") || id.contains("greynoise") || id.contains("fofa") || id.contains("quake") { return "network" }

        if id.contains("earthquake") || id.contains("seismic") { return "waveform.path.ecg" }
        if id.contains("plane") || id.contains("flight") || id.contains("adsb") { return "airplane" }
        if id.contains("ship") || id.contains("ais") || id.contains("marine") || id.contains("vessel") { return "ferry" }
        if id.contains("train") || id.contains("subway") || id.contains("transit") || id.contains("station") { return "tram.fill" }
        if id.contains("bus") { return "bus" }
        if id.contains("camera") { return "video.fill" }
        if id.contains("nuclear") || id.contains("radiation") { return "atom" }
        if id.contains("weather") { return "cloud.sun.fill" }
        if id.contains("crime") || id.contains("police") || id.contains("koban") { return "shield.lefthalf.filled" }
        if id.contains("hospital") || id.contains("health") || id.contains("ndb") { return "cross.case.fill" }
        if id.contains("tower") || id.contains("cell") || id.contains("5g") { return "antenna.radiowaves.left.and.right" }
        if id.contains("food") || id.contains("restaurant") { return "fork.knife" }
        if id.contains("hotel") || id.contains("tourism") { return "bed.double.fill" }
        if id.contains("river") || id.contains("water") || id.contains("flood") { return "drop.fill" }
        if id.contains("shrine") || id.contains("temple") { return "building.columns.fill" }
        if id.contains("anime") || id.contains("pilgrimage") { return "sparkles" }
        if id.contains("yakuza") || id.contains("crime") { return "exclamationmark.triangle.fill" }
        if id.contains("tor") || id.contains("shodan") || id.contains("iot") { return "network" }
        if id.contains("real-estate") || id.contains("rent") || id.contains("land") || id.contains("price") { return "house.fill" }
        if id.contains("population") || id.contains("density") { return "person.3.fill" }
        if id.contains("satellite") || id.contains("himawari") { return "globe.asia.australia.fill" }
        if id.contains("solar") || id.contains("turbine") || id.contains("power") || id.contains("grid") || id.contains("ev") { return "bolt.fill" }
        if id.contains("data-center") || id.contains("datacenter") { return "server.rack" }
        if id.contains("twitter") || id.contains("x-geo") || id.contains("social") || id.contains("facebook") { return "bubble.left.and.bubble.right.fill" }
        if id.contains("classified") || id.contains("market") || id.contains("job") { return "tag.fill" }
        if id.contains("buildings") || id.contains("plateau") { return "building.2.fill" }
        if id.contains("shelter") || id.contains("bosai") { return "house.lodge.fill" }
        if id.contains("aed") { return "heart.text.square.fill" }
        if id.contains("jsdf") || id.contains("base") || id.contains("defense") { return "scope" }
        return "mappin.and.ellipse"
    }
}
