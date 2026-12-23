import Foundation
import CoreLocation

// ── Bounding box / coordinates ─────────────────────────────────────────────

struct BBox: Codable, Hashable, Sendable {
    let minLng: Double
    let minLat: Double
    let maxLng: Double
    let maxLat: Double

    /// JapanOSINT format: "minLng,minLat,maxLng,maxLat"
    var queryString: String {
        "\(minLng),\(minLat),\(maxLng),\(maxLat)"
    }
}

// ── Layers (from /api/layers) ──────────────────────────────────────────────

nonisolated struct LayerSourceRef: Codable, Hashable, Identifiable, Sendable {
    let id: String
    let name: String?
    let type: String?
    let free: Bool?
}

/// Time-coded layer columns advertised by the server. Used by the iOS
/// client only to flag features that fell back to `fetched_at` in replay.
nonisolated struct LayerTemporal: Codable, Hashable, Sendable {
    let field: String
    let fallbackField: String?
}

nonisolated struct LayerDef: Codable, Identifiable, Hashable, Sendable {
    let id: String
    let name: String
    let category: String?
    let sources: [LayerSourceRef]?

    /// v2 taxonomy (server core/layers.def): what kind of data every member
    /// carries, e.g. "crime-report", "satellite-image". nil on layers nobody
    /// has classified yet — the server sends JSON null rather than a guess.
    let dataType: String?

    /// v2 taxonomy: how the layer renders — "point" | "heatmap" | "line" |
    /// "polygon" | "raster". DECLARED server-side, never inferred; a
    /// crime-report point layer and a crime-density heatmap layer are
    /// distinct layers that never share sources. nil = mixed/undeclared.
    let modality: String?

    /// v2: "curated" (layers.def row) | "declared" (source .layer field) |
    /// "generated" (per-record_type catch-all keeping every geocoded row
    /// reachable). nil from a pre-v2 server.
    let kind: String?

    /// v2: measured count of geocoded rows this layer serves; nil when the
    /// server could not take the count (never a fabricated 0).
    let recordsGeocoded: Int?

    /// Time-slider disposition emitted by /api/layers:
    ///   `temporal` present → time-coded (slider applies)
    ///   `liveOnly == true` → no historical archive, hidden in replay
    ///   neither present     → static (always rendered, even in replay)
    let temporal: LayerTemporal?
    let liveOnly: Bool?

    /// Country scope (server core/layer_country.h): ISO 3166-1 alpha-2 codes
    /// the layer's geocoded records fall in (or that its member ids declare),
    /// largest share first. nil = the server made no claim (older server).
    let countries: [String]?
    /// Records span many countries / the high seas: listed in every scope.
    let isGlobal: Bool?
    /// "records" | "id-prefix" | "none" — where `countries` came from.
    let countriesBasis: String?

    enum CodingKeys: String, CodingKey {
        case id, name, category, sources, temporal, liveOnly, modality, kind
        case countries
        case dataType = "data_type"
        case recordsGeocoded = "records_geocoded"
        case isGlobal = "global"
        case countriesBasis = "countries_basis"
    }

    /// Same rule as the site (client/src/hooks/layerCountryScope.js):
    /// an unknown scope hides nothing; a layer the server made no claim
    /// about is never filtered; global always passes; otherwise its
    /// countries must meet the scope.
    func isInScope(_ scope: Set<String>?) -> Bool {
        guard let scope else { return true }
        if countries == nil && isGlobal == nil { return true }
        if isGlobal == true { return true }
        return (countries ?? []).contains { scope.contains($0.uppercased()) }
    }

    /// Backend convention: layer id maps to /api/data/<id> for live collector output.
    var dataEndpoint: String { "/api/data/\(id)" }

    /// Human-friendly category (falls back to "Other").
    var categoryLabel: String { category ?? "Other" }

    /// True when this layer has no historical data (vehicle positions etc.).
    /// Such layers are hidden whenever the time slider is in replay.
    var isLiveOnly: Bool { liveOnly == true }

    /// True for static reference data (boundaries, infra dumps) — rendered
    /// unchanged at every slider position.
    var isStatic: Bool { temporal == nil && liveOnly != true }

    /// The server-declared modality, typed. `.undeclared` when the server
    /// sent null (mixed / not yet classified) or a value this build does
    /// not know — both render by each feature's own geometry, which is the
    /// only honest thing to do without a declaration.
    var renderModality: LayerModality {
        LayerModality(rawValue: modality ?? "") ?? .undeclared
    }
}

/// How a layer renders on the map. Mirrors `core/layers.def`'s modality
/// column one-for-one; it is DECLARED server-side and never inferred here.
nonisolated enum LayerModality: String, Sendable {
    case point, heatmap, line, polygon, raster
    case undeclared = ""

    /// Short user-facing label for the Layers tab badge; nil = no badge.
    var label: String? {
        switch self {
        case .point:      return "Points"
        case .heatmap:    return "Heatmap"
        case .line:       return "Lines"
        case .polygon:    return "Areas"
        case .raster:     return "Raster"
        case .undeclared: return nil
        }
    }

    var symbol: String {
        switch self {
        case .point:      return "mappin"
        case .heatmap:    return "square.grid.3x3.fill"
        case .line:       return "line.diagonal"
        case .polygon:    return "pentagon"
        case .raster:     return "square.stack.3d.up"
        case .undeclared: return "questionmark.circle"
        }
    }
}

extension LayerDef {
    /// Pre-v2 construction shape, kept so local placeholder layers
    /// (SourceDashboardTab, MapTab) don't have to spell out the taxonomy
    /// fields they cannot know — nil there means exactly "undeclared".
    init(id: String, name: String, category: String?, sources: [LayerSourceRef]?,
         temporal: LayerTemporal?, liveOnly: Bool?) {
        self.init(id: id, name: name, category: category, sources: sources,
                  dataType: nil, modality: nil, kind: nil, recordsGeocoded: nil,
                  temporal: temporal, liveOnly: liveOnly,
                  countries: nil, isGlobal: nil, countriesBasis: nil)
    }
}

/// GET /api/countries/at — the country under a point (the map centre) by the
/// server's rule: inside a country; else the nearest coast within 200 nmi;
/// else none (high seas). `scope` = country ∪ neighbours ∪ its sovereign.
nonisolated struct ActiveCountry: Codable, Hashable, Sendable {
    let country: String?
    let name: String?
    let method: String
    let distanceKm: Double?
    let neighbours: [String]
    let scope: [String]

    enum CodingKeys: String, CodingKey {
        case country, name, method, neighbours, scope
        case distanceKm = "distance_km"
    }

    var scopeSet: Set<String> { Set(scope.map { $0.uppercased() }) }

    /// Header text, same wording as the site's panel.
    var label: String {
        guard let country else { return "High seas — no country within 200 nmi" }
        let n = neighbours.count
        let title = name.map { "\($0) (\(country))" } ?? country
        let how = method == "nearest" ? " · offshore" : ""
        return "\(title)\(how) · \(n) neighbour\(n == 1 ? "" : "s")"
    }
}

// ── GeoJSON ────────────────────────────────────────────────────────────────

nonisolated enum Geometry: @unchecked Sendable {
    case point(CLLocationCoordinate2D)
    case lineString([CLLocationCoordinate2D])
    case polygon([[CLLocationCoordinate2D]])      // outer ring + holes
    case multiPoint([CLLocationCoordinate2D])
    case multiLineString([[CLLocationCoordinate2D]])
    case multiPolygon([[[CLLocationCoordinate2D]]])

    /// First coordinate seen (for popup anchor / bbox center).
    var anchor: CLLocationCoordinate2D? {
        switch self {
        case .point(let c): return c
        case .lineString(let cs): return cs.first
        case .polygon(let rings): return rings.first?.first
        case .multiPoint(let cs): return cs.first
        case .multiLineString(let lines): return lines.first?.first
        case .multiPolygon(let polys): return polys.first?.first?.first
        }
    }

    /// Representative coordinate for fast point-in-rect culling.
    /// Mean-of-vertices, not signed-area centroid — sufficient for filtering.
    var centroid: CLLocationCoordinate2D? {
        func mean(_ cs: [CLLocationCoordinate2D]) -> CLLocationCoordinate2D? {
            guard !cs.isEmpty else { return nil }
            let lat = cs.reduce(0.0) { $0 + $1.latitude } / Double(cs.count)
            let lon = cs.reduce(0.0) { $0 + $1.longitude } / Double(cs.count)
            return CLLocationCoordinate2D(latitude: lat, longitude: lon)
        }
        switch self {
        case .point(let c):            return c
        case .multiPoint(let cs):      return mean(cs)
        case .lineString(let cs):      return cs.isEmpty ? nil : cs[cs.count / 2]
        case .multiLineString(let ls): return mean(ls.flatMap { $0 })
        case .polygon(let rings):      return mean(rings.first ?? [])
        case .multiPolygon(let polys): return mean(polys.first?.first ?? [])
        }
    }
}

nonisolated extension Geometry {
    init?(rawType: String, coords: Any) {
        func coord(_ a: Any) -> CLLocationCoordinate2D? {
            guard let arr = a as? [Any], arr.count >= 2,
                  let lng = (arr[0] as? NSNumber)?.doubleValue ?? (arr[0] as? Double),
                  let lat = (arr[1] as? NSNumber)?.doubleValue ?? (arr[1] as? Double),
                  lat.isFinite, lng.isFinite else { return nil }
            return CLLocationCoordinate2D(latitude: lat, longitude: lng)
        }
        func line(_ a: Any) -> [CLLocationCoordinate2D] {
            (a as? [Any] ?? []).compactMap(coord)
        }
        func poly(_ a: Any) -> [[CLLocationCoordinate2D]] {
            (a as? [Any] ?? []).map(line)
        }
        switch rawType {
        case "Point":
            guard let c = coord(coords) else { return nil }
            self = .point(c)
        case "LineString":
            self = .lineString(line(coords))
        case "Polygon":
            self = .polygon(poly(coords))
        case "MultiPoint":
            self = .multiPoint(line(coords))
        case "MultiLineString":
            self = .multiLineString(poly(coords))
        case "MultiPolygon":
            self = .multiPolygon((coords as? [Any] ?? []).map(poly))
        default:
            return nil
        }
    }
}

/// Arbitrary JSON property bag — passes through to popups verbatim.
/// `Any?` is fundamentally non-Sendable, but instances are immutable after
/// decoding and only ever cross actors as part of frozen FeatureCollection
/// payloads, so `@unchecked` is safe in practice.
nonisolated struct AnyCodable: Codable, Hashable, @unchecked Sendable {
    let value: Any?

    init(_ value: Any?) { self.value = value }

    init(from decoder: Decoder) throws {
        let c = try decoder.singleValueContainer()
        if c.decodeNil()                      { value = nil }
        else if let v = try? c.decode(Bool.self)    { value = v }
        else if let v = try? c.decode(Int.self)     { value = v }
        else if let v = try? c.decode(Double.self)  { value = v }
        else if let v = try? c.decode(String.self)  { value = v }
        else if let v = try? c.decode([AnyCodable].self) { value = v.map(\.value) }
        else if let v = try? c.decode([String: AnyCodable].self) {
            value = v.mapValues(\.value)
        } else {
            value = nil
        }
    }

    func encode(to encoder: Encoder) throws {
        var c = encoder.singleValueContainer()
        switch value {
        case nil:                try c.encodeNil()
        case let v as Bool:      try c.encode(v)
        case let v as Int:       try c.encode(v)
        case let v as Double:    try c.encode(v)
        case let v as String:    try c.encode(v)
        case let v as [Any]:     try c.encode(v.map(AnyCodable.init))
        case let v as [String: Any]: try c.encode(v.mapValues(AnyCodable.init))
        default:                 try c.encodeNil()
        }
    }

    static func == (lhs: AnyCodable, rhs: AnyCodable) -> Bool {
        String(describing: lhs.value) == String(describing: rhs.value)
    }
    func hash(into hasher: inout Hasher) {
        hasher.combine(String(describing: value))
    }
}

nonisolated struct GeoFeature: Identifiable, Equatable, Sendable {
    let id: String
    let layerId: String
    let geometry: Geometry
    let properties: [String: AnyCodable]

    static func == (lhs: GeoFeature, rhs: GeoFeature) -> Bool { lhs.id == rhs.id }

    /// Convenience accessors for common property names.
    var displayName: String {
        for k in ["name", "name_ja", "title", "label", "callsign", "id"] {
            if let v = properties[k]?.value as? String, !v.isEmpty { return v }
        }
        return layerId
    }
    var iconHint: String? {
        properties["icon"]?.value as? String
    }
    var imageURL: String? {
        for k in ["thumbnail_url", "image", "thumbnail", "snapshot_url", "photo"] {
            if let v = properties[k]?.value as? String, !v.isEmpty { return v }
        }
        return nil
    }
    var externalLink: String? {
        for k in ["url", "link", "page_url", "website"] {
            if let v = properties[k]?.value as? String, !v.isEmpty { return v }
        }
        return nil
    }
}

nonisolated struct FeatureCollection: Decodable, Sendable {
    let features: [GeoFeature]
    let meta: [String: AnyCodable]?

    enum K: String, CodingKey { case features, _meta }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: K.self)
        let raw = try c.decodeIfPresent([RawFeature].self, forKey: .features) ?? []
        // layerId is set later by the caller (we don't know it here).
        self.features = raw.compactMap { $0.toGeoFeature(layerId: "") }
        self.meta = try c.decodeIfPresent([String: AnyCodable].self, forKey: ._meta)
    }

    init(features: [GeoFeature], meta: [String: AnyCodable]? = nil) {
        self.features = features
        self.meta = meta
    }

    func tagged(layerId: String) -> FeatureCollection {
        FeatureCollection(
            features: features.map {
                GeoFeature(id: "\(layerId)|\($0.id)", layerId: layerId,
                           geometry: $0.geometry, properties: $0.properties)
            },
            meta: meta
        )
    }
}

private nonisolated struct RawFeature: Decodable {
    let id: AnyCodable?
    let geometry: RawGeometry?
    let properties: [String: AnyCodable]?

    func toGeoFeature(layerId: String) -> GeoFeature? {
        guard let geom = geometry?.parsed() else { return nil }
        let fid: String = {
            if let v = id?.value as? String { return v }
            if let v = id?.value as? Int    { return String(v) }
            if let p = properties,
               let v = p["id"]?.value as? String { return v }
            return UUID().uuidString
        }()
        return GeoFeature(id: fid, layerId: layerId,
                          geometry: geom, properties: properties ?? [:])
    }
}

private nonisolated struct RawGeometry: Decodable {
    let type: String?
    let coordinates: AnyCodable?

    func parsed() -> Geometry? {
        guard let type, let coords = coordinates?.value else { return nil }
        return Geometry(rawType: type, coords: coords)
    }
}

// ── Sources (from /api/sources and /api/status) ────────────────────────────

struct OsintSource: Codable, Identifiable, Hashable {
    let id: String
    let name: String?
    let type: String?
    let category: String?
    let status: String?           // online | degraded | offline | pending
    let url: String?
    let last_check: String?
    let last_success: String?
    let response_time_ms: Double?
    let records_count: Int?
    let error_message: String?

    var statusKind: StatusKind { StatusKind(rawValue: status ?? "") ?? .unknown }

    enum StatusKind: String {
        case online, degraded, offline, pending, gated, unknown
    }
}

struct StatusEnvelope: Decodable {
    let summary: StatusSummary?
    let apis: [StatusRow]
}

struct StatusSummary: Decodable {
    let total: Int?
    let online: Int?
    let degraded: Int?
    let offline: Int?
    let pending: Int?
    let gated: Int?
    let requiresKey: Int?
    let configured: Int?
    let missingKey: Int?
    let working: Int?
    /// Breach catalog totals. The server emits these only for platform
    /// operators (0 otherwise), so a non-zero `breachTotal` is what tells the
    /// Sources screen that `apis` carries category-"breach" rows.
    let breachTotal: Int?
    let breachMaterialized: Int?
    /// Health-driven scheduling totals (core/scheduler.c), emitted by the
    /// native server's summary so the admin dashboard can show the scheduler
    /// digest without downloading the whole source table.
    let schedBackedOff: Int?
    let schedQuarantined: Int?
    let repairQuarantined: Int?
}

/// Backend may emit `envVars` as either `["VAR_NAME", ...]` (legacy) or
/// `[{name, set, role}, ...]` (current). This decoder accepts both shapes.
struct EnvVarSpec: Decodable, Hashable {
    let name: String
    let set: Bool?
    let role: String?      // "required" | "optional" | "anyOf"

    init(from decoder: Decoder) throws {
        if let s = try? decoder.singleValueContainer().decode(String.self) {
            self.name = s; self.set = nil; self.role = nil
            return
        }
        let c = try decoder.container(keyedBy: K.self)
        self.name = try c.decode(String.self, forKey: .name)
        self.set  = try c.decodeIfPresent(Bool.self,   forKey: .set)
        self.role = try c.decodeIfPresent(String.self, forKey: .role)
    }
    private enum K: String, CodingKey { case name, set, role }
}

struct StatusRow: Decodable, Identifiable, Hashable {
    let id: String
    let name: String?
    let nameJa: String?
    let type: String?
    let category: String?
    let url: String?
    let description: String?
    let free: Bool?
    let layer: String?
    /// The collector this source belongs to — every registered source has
    /// exactly one (hpengine rows default to their table's name), so grouping
    /// on it shows EVERY source. `layer` is declared by ~1% of sources and
    /// was what the dashboard used to group on, leaving the other 99% in one
    /// "Uncategorised" bucket. Optional so cached JSON predating the field
    /// still decodes; a row without it groups under its own id.
    let collector: String?
    let collectorLabel: String?
    /// The natural-language GROUP the collector sits under (core/collectors.def,
    /// `grp_*`): the heading the dashboard sections collectors by.
    let collectorGroup: String?
    let collectorGroupLabel: String?
    /// hpengine | vjson | vrss | vgeo | vcsv | rss | socrata | native | breach
    let engine: String?
    /// scheduled | pivot | unreachable | internal | corpus
    let kind: String?
    /// Seconds between scheduled runs as the source declares them (null for a
    /// pivot), and the SYSTEM-WIDE cadence policy's interval for this row
    /// (core/cadence.h; GET /api/sources/cadence). Optional: older servers.
    let updateInterval: Double?
    let policyInterval: Double?
    /// An interval the operator set for THIS source (core/source_interval.h;
    /// PUT /api/sources/:id/interval), which outranks the policy. Optional.
    let overrideInterval: Double?
    let status: String?
    let lastCheck: String?
    let lastSuccess: String?
    let responseTimeMs: Double?
    let recordsCount: Int?
    let errorMessage: String?
    let requiresKey: Bool?
    let configured: Bool?
    let envVars: [EnvVarSpec]?
    let missingVars: [String]?
    let probeConsent: Bool?
    let gated: Bool?
    /// Reliability scoring (roadmap 30). `/api/status` emits this object on
    /// EVERY row (core/statusapi.c:229-254), including the synthesized breach
    /// catalog rows. `rated == false` means "no fetch history in the 30-day
    /// window", which is a different claim from a bad score — `TrustBadge`
    /// renders it as "unrated", never as zero. Optional so cached JSON
    /// predating the field still decodes.
    let trust: SourceTrust?
    /// The scheduler's own state for the row — sched_obj() in
    /// core/statusapi.c (271-298), emitted on every row (:422; breach rows
    /// carry tracked:false). `effectiveInterval` is the interval the scheduler
    /// is ACTUALLY keeping after the last run — the composed cadence (override,
    /// else policy over measured/declared) with failure backoff applied —
    /// which `policyInterval` above is not: that one is the policy applied to
    /// the DECLARED interval only. Optional so older payloads still decode.
    let sched: StatusSched?

    /// Gated rows take precedence over the underlying probe status — they
    /// haven't been probed and shouldn't be coloured as online/offline.
    var statusKind: OsintSource.StatusKind {
        if gated == true { return .gated }
        return OsintSource.StatusKind(rawValue: status ?? "") ?? .unknown
    }
}

/// `sched` on a /api/status row (core/statusapi.c sched_obj, 271-298):
/// tracked, declaredInterval, effectiveInterval, measuredInterval,
/// consecutiveFailures, consecutiveEmpties, backedOff, backoffUntil,
/// quarantined, repairQuarantined. Decoded field by field without throwing,
/// because the synthesized StatusRow decode would otherwise lose the WHOLE
/// row to one oddly-typed field here.
struct StatusSched: Decodable, Hashable {
    let tracked: Bool?
    let declaredInterval: Double?
    let effectiveInterval: Double?
    let measuredInterval: Double?
    let consecutiveFailures: Int?
    let consecutiveEmpties: Int?
    let backedOff: Bool?
    let backoffUntil: String?
    let quarantined: Bool?
    let repairQuarantined: Bool?
    private enum K: String, CodingKey {
        case tracked, declaredInterval, effectiveInterval, measuredInterval
        case consecutiveFailures, consecutiveEmpties, backedOff, backoffUntil
        case quarantined, repairQuarantined
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        tracked = try? c.decodeIfPresent(Bool.self, forKey: .tracked)
        declaredInterval = try? c.decodeIfPresent(Double.self, forKey: .declaredInterval)
        effectiveInterval = try? c.decodeIfPresent(Double.self, forKey: .effectiveInterval)
        measuredInterval = try? c.decodeIfPresent(Double.self, forKey: .measuredInterval)
        consecutiveFailures = (try? c.decodeIfPresent(Double.self, forKey: .consecutiveFailures)).map { Int($0) }
        consecutiveEmpties = (try? c.decodeIfPresent(Double.self, forKey: .consecutiveEmpties)).map { Int($0) }
        backedOff = try? c.decodeIfPresent(Bool.self, forKey: .backedOff)
        backoffUntil = try? c.decodeIfPresent(String.self, forKey: .backoffUntil)
        quarantined = try? c.decodeIfPresent(Bool.self, forKey: .quarantined)
        repairQuarantined = try? c.decodeIfPresent(Bool.self, forKey: .repairQuarantined)
    }
}

// ── API keys (overlay) ─────────────────────────────────────────────────────

/// Metadata for a single env-var the server reads. `set` reflects whether
/// process.env currently has a non-empty value (overlay or .env). `hasOverlay`
/// is true when the value comes from the user-edited overlay file (i.e. the
/// iOS tab has written it).
struct ApiKeyMeta: Decodable, Identifiable, Hashable {
    let name: String
    let role: String          // "required" | "anyOf" | "optional"
    let set: Bool
    let hasOverlay: Bool
    var id: String { name }
}

struct ApiKeyValue: Decodable {
    let name: String
    let value: String?
}

// ── API keys (per-tenant BYOK) ─────────────────────────────────────────────

/// One env-var's status for the active workspace. `byok` = the workspace has
/// its own encrypted key. `source`: "tenant" (own key) | "platform" (operator
/// default) | nil (gated — no key anywhere). `set` = resolvable either way.
struct TenantKeyMeta: Decodable, Identifiable, Hashable {
    let name: String
    let role: String          // "required" | "anyOf" | "optional"
    let byok: Bool
    let set: Bool
    let source: String?       // "tenant" | "platform" | nil
    var id: String { name }
}

/// `GET /api/tenant-keys`. `canManage` reflects the owner-chosen edit policy
/// resolved server-side for the caller; the client uses it to gate editing.
struct TenantKeysEnvelope: Decodable {
    let items: [TenantKeyMeta]
    let canManage: Bool
    let policy: String              // owner_only | selected_member | all_members
    let policyMemberId: String?
}

/// `PUT /api/tenant-keys/:name` response — enough to refresh one row without
/// a full reload.
struct TenantKeyWrite: Decodable {
    let name: String
    let byok: Bool
    let set: Bool
    let source: String?
}

/// `PUT /api/tenant-keys/policy` response.
struct KeyPolicyState: Decodable {
    let policy: String
    let memberId: String?
}

struct KeyPolicyMember: Decodable, Identifiable, Hashable {
    let id: String
    let email: String
    let role: String
}

/// `GET /api/tenant-keys/policy`. `members` is the roster the owner picks a
/// delegate from when policy = selected_member.
struct KeyPolicyResponse: Decodable {
    let policy: String
    let memberId: String?
    let members: [KeyPolicyMember]
}

// ── Geocoding ──────────────────────────────────────────────────────────────

struct GeocodeHit: Codable, Identifiable, Hashable {
    let lat: Double
    let lon: Double
    let display_name: String?
    let type: String?
    let source: String?
    /// True when this hit was matched only by the auto-translated alt query
    /// (qAlt), not by the user's original q. Set by the server when running
    /// in bilingual mode; nil/false for ordinary single-query results.
    let via_translation: Bool?
    /// What the point stands for, set on hits from the engine's local
    /// geocoder ("block", "town", "city", "postcode", "admin", "country");
    /// nil for the online providers.
    let precision: String?
    /// The local dataset that answered ("geonames", "mlit-isj-a", ...).
    let dataset: String?

    var id: String { "\(lat),\(lon),\(display_name ?? "")" }
    var coordinate: CLLocationCoordinate2D {
        CLLocationCoordinate2D(latitude: lat, longitude: lng)
    }
    var lng: Double { lon }
}

struct GeocodeResponse: Decodable {
    let results: [GeocodeHit]
    let provider: String?
    /// 200 with one of the two queries (original / alternate spelling) not
    /// answered by any provider: the results are from the other only. (Every
    /// provider failing is a 502, thrown by `get`.)
    let partial_error: String?
}

struct ReverseGeocodeResponse: Decodable {
    let lat: Double?
    let lon: Double?
    let display_name: String?
    let display_name_ja: String?
    let display_name_en: String?
    let source: String?
}

// ── Intel (non-spatial sources) ────────────────────────────────────────────

struct IntelSource: Codable, Identifiable, Hashable {
    let id: String
    let name: String
    let name_ja: String?
    let category: String?
    let description: String?
    let url: String?
    /// nil = the server did not state a count (a search or detail row
    /// without one). Rendered "—", never 0. Optional also decodes every
    /// cached payload written when this was a plain Int.
    let item_count: Int?
    let last_fetched: String?
    let last_published: String?
    let ttl_ms: Int?
    /// Set only on the camera discovery channels (`cam-*`, `shodan-cameras-jp`,
    /// …), whose counts the API rolls up into the `camera-discovery` row. They
    /// are real collectors with their own schedules and Run buttons, so they
    /// stay in `data`; they are just not siblings of their own parent.
    /// Optional so a cached payload written before this key existed still
    /// decodes (it comes back nil = top-level, which is what it was).
    let parent_id: String?
    // No `trust` here on purpose: only `/api/status` emits a reliability
    // object (core/statusapi.c). `/api/intel/sources` never has, so the field
    // decoded to nil on every row and the doc comment claiming otherwise was
    // actively misleading. Reliability is rendered from `StatusRow.trust`.
}

/// `POST /api/intel/sources/:id/run`. A source whose credential is not
/// configured answers 200 with `{"ran":false|true,"state":"gated",
/// "outcome":"not_obtained","needs_credential":[name],"detail"}` and no
/// `ingested`: nothing was fetched, which is not an empty result, so it must
/// never read as "0 new rows" (core/httpd.c run_gated_json). `ran` is true
/// when the run started and an upstream then refused for the missing key.
struct IntelRunResult: Decodable {
    let ran: Bool
    /// Optional: the server's fallback gated body carries no `source_id`.
    let source_id: String?
    let ingested: Int?
    let kind: String?
    let duration_ms: Int?
    let error: String?
    let state: String?
    let outcome: String?
    let needs_credential: [String]?
    let detail: String?

    var isGated: Bool { state == "gated" }

    /// "needs credential: NAME" for a gated run, nil otherwise.
    var needsCredentialNote: String? {
        guard isGated else { return nil }
        let names = (needs_credential ?? []).filter { !$0.isEmpty }
        return names.isEmpty
            ? "needs credential (not named by the server)"
            : "needs credential: " + names.joined(separator: ", ")
    }
}

struct IntelSourcesEnvelope: Decodable {
    let data: [IntelSource]
    let meta: IntelSourcesMeta?
}

struct IntelSourcesMeta: Decodable {
    let total: Int?
    let fetched_at: String?
}

struct IntelItem: Codable, Identifiable, Hashable {
    let uid: String
    let source_id: String
    let title: String?
    let summary: String?
    let body: String?
    let link: String?
    let author: String?
    let language: String?
    let published_at: String?
    let fetched_at: String?
    let tags: [String]?
    let properties: [String: AnyCodable]?
    /// Geocoded point, served top-level by the API (intelapi.c) from the
    /// `intel_items.lat/lon` columns — not inside `properties`. Optional/null
    /// for items that were never geocoded.
    let lat: Double?
    let lon: Double?
    let _excerpt: String?
    /// Per-data-point provenance assembled server-side (intelStore.rowToItem):
    /// which collector, the upstream origin URL, this datum's own link,
    /// fetch/publish times, and license/confidence when known. Always sent by
    /// the server but optional here so older cached JSON still decodes.
    let provenance: Provenance?
    /// True when this item was matched only by the auto-translated alt query
    /// (qAlt), not by the user's original q. The Intel tab renders a small
    /// "translated" badge on rows where this is true.
    let via_translation: Bool?

    /// FTS5 snippet around the matched terms (`<b>`…`</b>` marks, `…` ellipsis),
    /// present only when the request carried `q`. Show it instead of `summary`
    /// on a search row so the user sees WHY the row matched.
    let snippet: String?
    /// Positive relevance score (negated bm25), present only for
    /// `sort=relevance` / `sort=trust`. Higher is better; comparable within one
    /// query only.
    let rank: Double?
    /// Near-duplicate corroboration, present only when the request asked for
    /// `?collapse=1` (roadmap 25).
    ///
    /// The server emits these FLAT on the item (core/simhash.c writes
    /// `cluster_id`, `cluster_size`, `cluster_source_count`, `duplicates` and
    /// `duplicates_truncated` as siblings of `uid`) — there has never been a
    /// nested `cluster` object on the wire. Declaring one meant the field was
    /// permanently nil and every value the server computed and shipped was
    /// dropped at the decode seam, leaving `ClusterBadge` a view with no call
    /// sites. These stay stored-and-flat to match the wire; `cluster` below
    /// reassembles them so existing call sites read unchanged.
    ///
    /// `cluster_id` is the uid of the cluster's earliest member (simhash.c),
    /// absent for a row that has never been clustered; `collapse=1` folds the
    /// rows sharing one onto the best-ranked of them.
    let cluster_id: String?
    let cluster_size: Int?
    let cluster_source_count: Int?
    let duplicates: [ClusterDuplicate]?
    let duplicates_truncated: Bool?
    /// The cluster was decided from part of its candidates (a bound was hit,
    /// simhash.c); `cluster_truncated_why` says which. Absent otherwise.
    let cluster_truncated: Bool?
    let cluster_truncated_why: String?

    /// The five fields above as one value, or nil when the response did not
    /// carry clustering at all (no `?collapse=1`).
    var cluster: ClusterInfo? {
        guard cluster_id != nil || cluster_size != nil || duplicates != nil
        else { return nil }
        return ClusterInfo(cluster_id: cluster_id,
                           cluster_size: cluster_size,
                           cluster_source_count: cluster_source_count,
                           duplicates: duplicates,
                           duplicates_truncated: duplicates_truncated)
    }
    /// Machine translation, present only when the request asked for
    /// `?lang_view=` (roadmap 29). `machine == true` must be labelled as such
    /// in the UI — it is never the source's own words.
    let translation: TranslationInfo?
    /// Served top-level by intelapi.c from `intel_items.record_type`. Optional
    /// so older cached JSON still decodes.
    ///
    /// This field exists on the model for one reason: collectors now emit rows
    /// that are NOT findings. `collector-truncation-notice` says a bounded walk
    /// stopped short and by how much; `collector-status-notice` says a source
    /// is unconfigured (needs a credential) and fetched nothing. Both are the
    /// engine being honest about its own gaps, and both carry no observation
    /// about the world. Rendering them as ordinary intel rows — or worse,
    /// pinning a "needs credential" row on the map — turns an honest
    /// disclosure into something that reads as fabricated content.
    let record_type: String?

    var id: String { uid }

    /// True for the engine's self-disclosure rows. Every list that shows intel
    /// must either style these as notices or filter them — never present them
    /// as findings.
    ///
    /// The server's rule (core/intel.c) is every `collector-*-notice` —
    /// truncation, status, shape, … — PLUS `collector-fetch-failure` (written
    /// when a fetch was refused) and `collector-fetch-error`. Matching the
    /// kinds by name alone missed the shape and fetch-failure rows, which then
    /// rendered as findings.
    var isCollectorNotice: Bool {
        guard let rt = record_type else { return false }
        if rt == "collector-fetch-failure" || rt == "collector-fetch-error" { return true }
        return rt.hasPrefix("collector-") && rt.hasSuffix("-notice")
    }
    var isTruncationNotice: Bool { record_type == "collector-truncation-notice" }
    var isStatusNotice: Bool { record_type == "collector-status-notice" }
    var isFetchFailure: Bool {
        record_type == "collector-fetch-failure" || record_type == "collector-fetch-error"
    }

    /// Short human label for the notice kind, from the record type.
    var noticeLabel: String { NoticeText.label(forKind: record_type) }

    /// The notice's own explanation, read from `properties`: why it fired
    /// (`reason`, `note`, `error`, `message`, `outcome`) and what to do about
    /// it (`remedy`), with the HTTP status / TLS cause the engine measured when
    /// it carries them. Nothing is composed here beyond joining what the
    /// server wrote; an empty result means the row carried no such field.
    var noticeDetail: [(label: String, text: String)] {
        NoticeText.detail(from: properties)
    }

    static func == (lhs: IntelItem, rhs: IntelItem) -> Bool { lhs.uid == rhs.uid }
    func hash(into hasher: inout Hasher) { hasher.combine(uid) }
}

/// An entity mentioned in an intel item (from GET /api/intel/items/:uid/entities).
/// Carries the exact `entity_id` so chips push straight into `EntityDetailView`
/// without a re-lookup. Works for both breach records and normal intel items.
struct ItemEntity: Codable, Identifiable, Hashable {
    let entity_id: String
    let type: String
    let value: String
    let label: String?
    var id: String { entity_id }
}
struct ItemEntitiesEnvelope: Decodable { let data: [ItemEntity] }

/// Operator-gated breach-secret reveal (GET /api/intel/items/:uid/reveal).
/// Mirrors breach_index_lookup(reveal=1): per-breach decrypted secret(s), or a
/// `note` for password (hash-only) records.
struct RevealResult: Decodable {
    let found: Bool?
    let count: Int?
    let type: String?
    let note: String?
    let breaches: [RevealBreach]?
}
struct RevealBreach: Decodable, Identifiable, Hashable {
    let breach: String?
    let secret: String?
    var id: String { (breach ?? "") + "|" + (secret ?? "") }
}

// MARK: - Breach corpus (operator only)

/// One async corpus job (`POST /api/admin/breach/{fetch,ingest}`).
///
/// The server keeps these in a fixed in-memory table that is wiped on restart,
/// and single-flights one fetch and one ingest at a time — so this is a live
/// progress view, never an audit trail.
///
/// `started`/`ended` are **unix epoch seconds**, not ISO-8601 strings like the
/// rest of the API (see breach_jobs.c). Decoding them as `String` fails; using
/// them as a `TimeInterval` since 1970 is correct.
struct BreachJob: Decodable, Identifiable, Hashable {
    let jobId: String
    let kind: String            // "fetch" | "ingest"
    let sourceId: String?
    let state: String           // "started" | "running" | "done" | "error"
    let message: String?
    let rowsIn: Int?
    let rowsNew: Int?
    let started: Double?
    let ended: Double?

    var id: String { jobId }
    var isRunning: Bool { state == "running" || state == "started" || state == "queued" }
    var startedAt: Date? { started.map { Date(timeIntervalSince1970: $0) } }
    var endedAt: Date? { ended.map { Date(timeIntervalSince1970: $0) } }

    /// The staged file path, recoverable only by scraping the fetch job's
    /// message ("staged <n> bytes -> <path> (status <code>)"). The server
    /// truncates that path at 120 chars, so treat the result as a suggestion
    /// and keep the field the operator edits writable.
    var stagedPath: String? {
        guard kind == "fetch", let m = message,
              let r = m.range(of: " -> ") else { return nil }
        let tail = String(m[r.upperBound...])
        let path = (tail.components(separatedBy: " (status").first ?? tail)
            .trimmingCharacters(in: .whitespaces)
        return path.isEmpty ? nil : path
    }

    private enum CodingKeys: String, CodingKey {
        case jobId = "job_id", kind, sourceId = "source_id", state, message
        case rowsIn = "rows_in", rowsNew = "rows_new", started, ended
    }
}

struct BreachJobsEnvelope: Decodable { let jobs: [BreachJob] }

// ── Similarity thresholds (operator only) ─────────────────────────────────

/// One row of `GET /api/admin/thresholds` (core/thresholds.c). `source` is
/// where the value in force came from — "db" (a runtime override written by
/// PUT /api/admin/thresholds/:key), "env" (the key's environment variable) or
/// "default" (the compiled constant). The server owns resolution and range;
/// the client only displays them and sends what the operator chose.
struct SimilarityThreshold: Decodable, Identifiable, Hashable {
    let key: String
    let value: Double
    let source: String
    let defaultValue: Double
    let min: Double
    let max: Double
    let env: String
    let envValue: Double?
    let metric: String?
    let description: String?
    let calibration: String?
    let updatedBy: String?
    let updatedAt: String?

    var id: String { key }
    var isOverridden: Bool { source == "db" }

    private enum CodingKeys: String, CodingKey {
        case key, value, source, defaultValue = "default", min, max, env
        case envValue = "env_value", metric, description, calibration
        case updatedBy = "updated_by", updatedAt = "updated_at"
    }
}

/// `GET /api/admin/thresholds` — `{data:[…], meta:{count, order}}`.
struct SimilarityThresholdsEnvelope: Decodable {
    struct Meta: Decodable { let count: Int?; let order: String? }
    let data: [SimilarityThreshold]
    let meta: Meta?
}

/// `PUT /api/admin/thresholds/:key` — `{data:{…}}`, the row as now resolved.
struct SimilarityThresholdEnvelope: Decodable { let data: SimilarityThreshold }

/// `GET /api/admin/models` and the answer to
/// `PUT /api/admin/models/:role?model=` (core/modelsapi.c): which model file
/// each llama pod runs, every `.gguf` the server has, and the state of a
/// switch in progress.
struct LLMModelsListing: Decodable {
    struct Role: Decodable, Identifiable, Hashable {
        let role: String
        let label: String
        let purpose: String?
        /// The file the pod is running; nil when the pod was never started.
        let active: String?
        /// The file the next start will load (the operator's choice).
        let selected: String?
        let switchable: Bool
        let lockedReason: String?
        var id: String { role }
        private enum CodingKeys: String, CodingKey {
            case role, label, purpose, active, selected, switchable
            case lockedReason = "locked_reason"
        }
    }
    struct File: Decodable, Identifiable, Hashable {
        let file: String
        let sizeBytes: Double
        let usedBy: [String]
        var id: String { file }
        private enum CodingKeys: String, CodingKey {
            case file, sizeBytes = "size_bytes", usedBy = "used_by"
        }
    }
    struct Switch: Decodable, Hashable {
        /// `idle`, `switching` or `failed`.
        let state: String
        let role: String?
        let model: String?
        let elapsedS: Double?
        let detail: String?
        private enum CodingKeys: String, CodingKey {
            case state, role, model, elapsedS = "elapsed_s", detail
        }
    }
    let switchable: Bool
    let reason: String?
    let modelsDir: String?
    let roles: [Role]
    let models: [File]
    let switchState: Switch?

    private enum CodingKeys: String, CodingKey {
        case switchable, reason, modelsDir = "models_dir", roles, models
        case switchState = "switch"
    }

    /// Files a role may be switched to: every model except the embedding one.
    func choices(for role: Role) -> [File] {
        guard role.switchable else { return [] }
        return models.filter { !$0.usedBy.contains("embed") }
    }
}

/// `GET /api/admin/breach/catalog/preview` — what the seed parser produced,
/// without writing anything.
struct BreachCatalogPreview: Decodable {
    let path: String
    let format: String
    let rowsRead: Int
    let rowsParsed: Int
    let rowsSkipped: Int
    let rowsNew: Int
    let rowsExisting: Int
    let sample: [BreachCatalogRow]

    private enum CodingKeys: String, CodingKey {
        case path, format, sample
        case rowsRead = "rows_read", rowsParsed = "rows_parsed"
        case rowsSkipped = "rows_skipped", rowsNew = "rows_new"
        case rowsExisting = "rows_existing"
    }
}

struct BreachCatalogRow: Decodable, Identifiable, Hashable {
    let breachId: String
    let name: String
    let pwnCount: Int?
    let addedDate: String?
    let breachDate: String?

    var id: String { breachId }

    private enum CodingKeys: String, CodingKey {
        case breachId = "breach_id", name
        case pwnCount = "pwn_count", addedDate = "added_date", breachDate = "breach_date"
    }
}

/// `POST /api/admin/breach/catalog/load`. Only `loaded` and `format` are sent
/// for the JSON manifest path; the TSV path fills in the row counters too.
struct BreachCatalogLoadResult: Decodable {
    let loaded: Int
    let format: String?
    let rowsRead: Int?
    let rowsSkipped: Int?
    let rowsNew: Int?
    let rowsExisting: Int?

    private enum CodingKeys: String, CodingKey {
        case loaded, format
        case rowsRead = "rows_read", rowsSkipped = "rows_skipped"
        case rowsNew = "rows_new", rowsExisting = "rows_existing"
    }
}

/// Mirror of the server `provenance` block (see intelStore.buildProvenance).
/// Every field is optional/null-tolerant so a pruned source or a partial
/// collector never breaks decoding.
struct Provenance: Codable, Hashable {
    let source_id: String?
    let source_name: String?
    let source_name_ja: String?
    let category: String?
    let collection_method: String?   // "api" | "scrape" | "rss" | "dataset" | …
    let source_url: String?          // upstream origin the collector pulls from
    let item_url: String?            // this datum's own upstream link
    let sub_source_id: String?
    let fetched_at: String?
    let published_at: String?
    let license: String?
    let confidence: Double?
}

struct IntelItemsEnvelope: Decodable {
    let data: [IntelItem]
    let page: IntelPage?
}

struct IntelPage: Decodable {
    let next_cursor: String?
    let limit: Int?
    /// Exact match count, present only when the request asked `total=1` and
    /// the count came in under the server's cap (intelapi.c JO_TOTAL_CAP).
    let total: Int?
    /// Set instead of `total` when the count hit the cap: "at least this many".
    let total_gte: Int?

    /// Human "of M" for a results header: "31", "10,000+", or nil when the
    /// server was not asked to count.
    var totalLabel: String? {
        if let t = total { return t.formatted() }
        if let g = total_gte { return "\(g.formatted())+" }
        return nil
    }
}

struct IntelItemEnvelope: Decodable {
    let data: IntelItem
}

/// /api/intel/semantic and /api/intel/items/:uid/similar (core/semsearchapi.c).
/// Rows have the feed's item shape; the per-row `semantic` scores are not
/// decoded. `meta.shown` of `meta.total` is the bound the server states.
struct SemanticEnvelope: Decodable {
    let data: [IntelItem]
    let meta: SemanticMeta?
}

struct SemanticMeta: Decodable {
    let mode: String?
    let shown: Int?
    let total: Int?
    let k: Int?
    let vector_hits: Int?
    let fts_hits: Int?
}

/// The `{error, detail}` body of a refused vector query, so a view can say WHY
/// (no index, no vector yet) instead of showing an empty list.
struct SemanticErrorBody: Decodable {
    let error: String?
    let detail: String?

    static func message(_ err: Error) -> String {
        if case .http(let code, let body)? = err as? APIError,
           let d = body.data(using: .utf8),
           let e = try? JSONDecoder().decode(SemanticErrorBody.self, from: d) {
            let what = e.detail ?? e.error ?? "HTTP \(code)"
            switch code {
            case 409: return "No vector yet: \(what)"
            case 503: return "Vector search is unavailable on this server: \(what)"
            default: return what
            }
        }
        return err.localizedDescription
    }
}

// ── Alerts ─────────────────────────────────────────────────────────────────

struct AlertChannel: Codable, Hashable, Identifiable {
    enum Kind: String, Codable, CaseIterable, Identifiable {
        case email, webhook
        var id: String { rawValue }
        var label: String { self == .email ? "Email" : "Webhook" }
    }
    let type: Kind
    var target: String
    var secret: String?    // webhook only; server returns "••••" on reads
    var id: String { "\(type.rawValue):\(target)" }
}

struct AlertPredicate: Codable, Hashable {
    var q: String?
    var source_ids: [String]?
    var tags_any: [String]?
    var tags_all: [String]?
    var bbox: [Double]?              // [w, s, e, n]
    /// Spatial alternatives to `bbox` (roadmap 9). At most ONE spatial term
    /// may be present — the server rejects two, because a second shape is an
    /// authoring mistake rather than a conjunction.
    var polygon: [[Double]]?         // ring of [lon, lat]
    var circle: AlertCircle?
    /// Reference to a saved `areas_of_interest` row, so one shape can back
    /// several rules. Resolved tenant-scoped at match time.
    var aoi_id: String?
    /// Entity watchlist terms (roadmap 21).
    var entity_ids: [String]?
    var entity_types: [String]?
    /// **Not enforced by the server.** `grep record_types native/` returns
    /// nothing: the C matcher never reads this key, so a rule carrying it
    /// matches exactly as if it were absent. It is kept only so a predicate
    /// authored elsewhere round-trips through an edit unchanged — do NOT
    /// surface it as a filter control until the engine honours it, because a
    /// filter that silently does nothing is worse than a missing one.
    var record_types: [String]?
    /// Query authoring mode. `nil`/"fts" ⇒ the FTS predicate `q` matches new
    /// items; "llm" ⇒ a SEMANTIC rule ("Describe it in words"): the server
    /// embeds `nl_query` and fires on an item whose embedding is within
    /// `threshold` cosine of it, AND every other term (q, sources, tags, …)
    /// also holds. Evaluated after the server embeds each item
    /// (core/alert_sem.h), so it fires minutes after ingest, not at ingest.
    var mode: String?
    var nl_query: String?
    /// Semantic rules only: cosine in (0, 1]; nil ⇒ the server default (0.82).
    var threshold: Double?
    /// Semantic rules only: fire only when the item's novelty (1 − its
    /// similarity to the previous week's items) is at least this.
    var novelty_min: Double?
}

/// The server's in-band word on a semantic rule (`semantic` on every rule
/// response for mode "llm" + nl_query): whether it can fire and, if not, why.
struct AlertSemanticStatus: Codable, Hashable {
    var threshold: Double?
    var novelty_min: Double?
    var embedded: Bool?
    var evaluable: Bool?
    var reason: String?
    var evaluates: String?
    var model: String?
}

struct AlertCircle: Codable, Hashable {
    var lat: Double
    var lon: Double
    var radius_m: Double
}

struct AlertRule: Codable, Identifiable, Hashable {
    let id: String
    var name: String
    var enabled: Bool
    var predicate: AlertPredicate
    var channels: [AlertChannel]
    var dedup_window_sec: Int
    var storm_cap_per_hour: Int
    var muted_until: String?
    let created_at: String?
    let updated_at: String?
    /// Read-only server status for a semantic rule; nil for every other rule.
    /// Ignored by the server when echoed back on a save.
    var semantic: AlertSemanticStatus? = nil
}

struct AlertRuleEnvelope: Decodable { let data: AlertRule }
struct AlertRulesEnvelope: Decodable { let data: [AlertRule] }

struct AlertEvent: Decodable, Identifiable, Hashable {
    let id: String
    let item_uid: String
    let matched_at: String
    let delivered_channels: [String]
    let suppressed: Int
    let reason: String?
    /// Joined from intel_items server-side so the history row can show the
    /// matched item instead of a bare uid. Null when the matched row has
    /// since been pruned.
    let item_title: String?
    let item_source_id: String?
    let item_link: String?
}
struct AlertEventsEnvelope: Decodable { let data: [AlertEvent] }

// ── Test-fire (POST /api/alerts/:id/test) ──────────────────────────────────
// The endpoint really delivers now, so the reply carries a per-channel
// outcome. "The test succeeded" is not useful on its own — an operator is
// testing precisely because they want to know WHICH channel is broken and
// why, so `status`/`http_code`/`error` are surfaced rather than collapsed
// into a single bool.
struct AlertTestChannelResult: Decodable, Identifiable, Hashable {
    let channel_idx: Int
    let type: String
    let target: String
    let status: String          // ok | failed | dead | skipped
    let http_code: Int?
    let error: String?
    var id: Int { channel_idx }
    var ok: Bool { status == "ok" }
}
struct AlertTestData: Decodable, Hashable {
    let rule_id: String
    let rule_name: String?
    let event_id: String
    let results: [AlertTestChannelResult]
}
struct AlertTestResult: Decodable, Hashable {
    let ok: Bool
    let fired: Bool
    let data: AlertTestData

    /// One line an operator can act on, e.g.
    /// "webhook https://… → 502" or "all 2 channels delivered".
    var summary: String {
        let bad = data.results.filter { !$0.ok }
        if bad.isEmpty {
            let n = data.results.count
            return n == 1 ? "Channel delivered"
                          : "All \(n) channels delivered"
        }
        return bad.map { r in
            var s = "\(r.type) \(r.target) → \(r.status)"
            if let c = r.http_code { s += " (HTTP \(c))" }
            if let e = r.error, !e.isEmpty { s += ": \(e)" }
            return s
        }.joined(separator: "\n")
    }
}

// ── Identity / tenancy (GET /api/me) ───────────────────────────────────────

struct MeResponse: Decodable {
    let user: MeUser?
    let tenant: MeTenant?
    let memberships: [MeTenant]?
}
struct MeUser: Decodable, Hashable {
    let id: String
    let email: String?
    let display_name: String?
}
struct MeTenant: Decodable, Hashable, Identifiable {
    let id: String
    let slug: String
    let name: String
    let plan: String?
    let role: String?
}

// ── Workspace members & invites (GET /api/members) ──────────────────────────

/// Assignable workspace roles, mirroring the server's CHECK constraint on
/// `memberships.role`.
enum WorkspaceRole: String, Codable, CaseIterable, Identifiable {
    case owner, admin, analyst, viewer
    var id: String { rawValue }
    var label: String { rawValue.capitalized }
}

struct WorkspaceMember: Decodable, Identifiable, Hashable {
    let user_id: String
    let email: String
    let role: String
    var id: String { user_id }
}

struct WorkspaceInvite: Decodable, Identifiable, Hashable {
    let id: String
    let email: String
    let role: String
    let created_at: String?
}

struct WorkspaceMembersResponse: Decodable {
    let members: [WorkspaceMember]
    let invites: [WorkspaceInvite]
}

/// Shared shape for the member-mutation endpoints (invite / role / remove).
struct MemberActionResponse: Decodable {
    let ok: Bool?
    let status: String?      // "invited" | "added" | "already_member"
    let user_id: String?
    let role: String?
}

// ── Database explorer ──────────────────────────────────────────────────────

struct DBTable: Decodable, Identifiable, Hashable {
    var id: String { name }
    let name: String
    let row_count: Int
    let columns: [DBColumn]
}

struct DBColumn: Decodable, Hashable {
    let name: String
    let type: String
}

struct DBPage: Decodable {
    let name: String
    let columns: [DBColumn]
    let rows: [[String: AnyCodable]]
    let total: Int
    let limit: Int
    let offset: Int

    /// Completeness of the scan behind this page.
    ///
    /// `total` is always a number, even when the server could not determine it —
    /// making it optional here would fail the whole decode including `error`,
    /// which is precisely the field you need when something went wrong. So the
    /// truth rides alongside: `totalKnown == false` means `total` is a
    /// placeholder, and `complete == false` means the row scan ended early
    /// (a read error, or a WHERE clause the server could not build). Without
    /// these, a truncated read is indistinguishable from an empty table.
    ///
    /// Optional with a safe default so a response from an older server — which
    /// sends neither — still decodes and simply reads as complete.
    let complete: Bool?
    let totalKnown: Bool?
    let error: String?

    var isComplete: Bool { complete ?? true }
    var isTotalKnown: Bool { totalKnown ?? true }

    private enum CodingKeys: String, CodingKey {
        case name, columns, rows, total, limit, offset, complete, error
        case totalKnown = "total_known"
    }
}

struct SchedulerJob: Decodable, Identifiable, Hashable {
    let id: String
    let cron: String?
    let description: String?
    let last_run: String?
    let next_run: String?
}

struct SchedulerEnvelope: Decodable {
    let jobs: [SchedulerJob]
    let sources: [DBRowAny]
}

struct DBRowAny: Decodable, Identifiable, Hashable {
    let raw: [String: AnyCodable]
    var id: String {
        if let v = raw["id"]?.value as? String { return v }
        if let v = raw["id"]?.value as? Int { return String(v) }
        return UUID().uuidString
    }
    init(from decoder: Decoder) throws {
        raw = try [String: AnyCodable](from: decoder)
    }
}

// ── Follow panel events (WebSocket + GET /api/follow/recent) ───────────────

/// One follow event. Live WebSocket events are per request; the history from
/// GET /api/follow/recent is per collector RUN (fetch_log, granularity "run"):
/// those carry `run_status` and maybe `error`, and `method` / `url` / `status`
/// are null because they were never recorded, not because they were empty.
struct FollowEvent: Decodable, Identifiable, Hashable {
    let id: String
    let event_id: String?
    let phase: String?            // request | response | error
    let method: String?
    let url: String?
    let status: Int?
    let bytes: Int?
    let duration_ms: Double?
    let collector: String?
    let record_count: Int?
    let timestamp: String?
    /// fetch_log status of a run event ("ok", "error", …); nil on live events.
    let run_status: String?
    /// The run's recorded error, when it has one.
    let error: String?

    /// A run-history event rather than a per-request one.
    var isRun: Bool { run_status != nil }

    private enum CodingKeys: String, CodingKey {
        case event_id, phase, method, url, status, bytes, duration_ms, collector, record_count, timestamp
        case run_status, error
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        self.event_id     = try c.decodeIfPresent(String.self, forKey: .event_id)
        self.phase        = try c.decodeIfPresent(String.self, forKey: .phase)
        self.method       = try c.decodeIfPresent(String.self, forKey: .method)
        self.url          = try c.decodeIfPresent(String.self, forKey: .url)
        self.status       = try c.decodeIfPresent(Int.self, forKey: .status)
        self.bytes        = try c.decodeIfPresent(Int.self, forKey: .bytes)
        self.duration_ms  = try c.decodeIfPresent(Double.self, forKey: .duration_ms)
        self.collector    = try c.decodeIfPresent(String.self, forKey: .collector)
        self.record_count = try c.decodeIfPresent(Int.self, forKey: .record_count)
        self.timestamp    = try c.decodeIfPresent(String.self, forKey: .timestamp)
        self.run_status   = try c.decodeIfPresent(String.self, forKey: .run_status)
        self.error        = try c.decodeIfPresent(String.self, forKey: .error)
        self.id           = self.event_id ?? UUID().uuidString
    }
}

/// GET /api/follow/recent?limit=&before=: `{count, events, granularity:"run",
/// note, limit, has_more, next_before}`, events NEWEST first. `next_before`
/// (present only when `has_more`) is passed back as `before` for older runs.
struct FollowEnvelope: Decodable {
    let count: Int?
    let events: [FollowEvent]
    let granularity: String?
    let note: String?
    let has_more: Bool?
    let next_before: String?
}

// ── Camera discovery events ────────────────────────────────────────────────

struct CameraEvent: Decodable, Identifiable, Hashable {
    let id: String
    let kind: String?            // "new" | "updated"
    let url: String?
    let lat: Double?
    let lon: Double?
    let title: String?
    let snapshot_url: String?
    let timestamp: String?
    /// Full raw properties dict from the backend feature (camera_type,
    /// discovery_channels, operator, first_seen_at, …). Optional because
    /// older code paths may not have it; carries through to the popup so
    /// the Properties section isn't reduced to a single timestamp row.
    let properties: [String: AnyCodable]?

    static func == (lhs: CameraEvent, rhs: CameraEvent) -> Bool { lhs.id == rhs.id }
    func hash(into hasher: inout Hasher) { hasher.combine(id) }

    /// Convenience accessor for an optional string property on the underlying
    /// raw feature dict. Returns nil for missing or empty values.
    func propString(_ key: String) -> String? {
        guard let v = properties?[key]?.value as? String, !v.isEmpty else { return nil }
        return v
    }

    /// First entry from `discovery_channels` (array form) or the legacy single
    /// `discovery_channel` string. Used by the feed resolver to gate behavior.
    var firstDiscoveryChannel: String? {
        if let arr = properties?["discovery_channels"]?.value as? [Any],
           let first = arr.first as? String, !first.isEmpty {
            return first
        }
        if let s = properties?["discovery_channels"]?.value as? String, !s.isEmpty {
            return s
        }
        return propString("discovery_channel")
    }
}

extension CameraEvent {
    /// Build a CameraEvent from the WS `camera_discovered` envelope. The
    /// server wraps a GeoJSON Feature under `camera`, so we unwrap it and
    /// rename keys to match the flat struct.
    static func fromBroadcast(envelope: [String: Any]) -> CameraEvent? {
        guard let camera = envelope["camera"] as? [String: Any] else { return nil }
        return fromRawFeature(camera, kindOverride: envelope["kind"] as? String)
    }

    /// Build a CameraEvent from a typed GeoFeature returned by /api/data/cameras.
    /// `kind` is nil for REST-seeded cameras (no new/updated badge).
    static func fromFeature(_ f: GeoFeature) -> CameraEvent? {
        let p = f.properties
        func str(_ k: String) -> String? {
            guard let v = p[k]?.value as? String, !v.isEmpty else { return nil }
            return v
        }
        guard let id = (p["camera_uid"]?.value as? String), !id.isEmpty else { return nil }
        let coord = f.geometry.anchor
        return CameraEvent(
            id: id,
            kind: nil,
            url: str("url"),
            lat: coord?.latitude,
            lon: coord?.longitude,
            title: str("name") ?? str("title"),
            snapshot_url: str("thumbnail_url") ?? str("snapshot_url"),
            timestamp: str("last_seen_at") ?? str("timestamp"),
            properties: f.properties
        )
    }

    /// Shared flattener over the raw JSON Feature dict (used by the WS path
    /// where we don't have a typed GeoFeature handy).
    private static func fromRawFeature(_ feature: [String: Any], kindOverride: String?) -> CameraEvent? {
        let properties = (feature["properties"] as? [String: Any]) ?? [:]
        guard let id = (properties["camera_uid"] as? String), !id.isEmpty else { return nil }

        var lat: Double?
        var lon: Double?
        if let geom = feature["geometry"] as? [String: Any],
           let coords = geom["coordinates"] as? [Any], coords.count >= 2 {
            lon = (coords[0] as? NSNumber)?.doubleValue ?? (coords[0] as? Double)
            lat = (coords[1] as? NSNumber)?.doubleValue ?? (coords[1] as? Double)
        }

        func str(_ k: String) -> String? {
            guard let v = properties[k] as? String, !v.isEmpty else { return nil }
            return v
        }

        // Re-encode then decode the raw properties dict via AnyCodable so the
        // dynamic [String:Any] payload becomes [String:AnyCodable] without
        // having to handcraft per-type bridging.
        let typedProps: [String: AnyCodable]? = {
            guard let data = try? JSONSerialization.data(withJSONObject: properties) else { return nil }
            return try? JSONDecoder().decode([String: AnyCodable].self, from: data)
        }()

        return CameraEvent(
            id: id,
            kind: kindOverride,
            url: str("url"),
            lat: lat,
            lon: lon,
            title: str("name") ?? str("title"),
            snapshot_url: str("thumbnail_url") ?? str("snapshot_url"),
            timestamp: str("last_seen_at") ?? str("timestamp"),
            properties: typedProps
        )
    }
}

// MARK: - Repair worker / self-healing maintenance
//
// Mirrors the C backend's detect→triage→repair pipeline. The host-wide digest
// (`GET /api/admin/maintenance`) and the per-source drill-down
// (`GET /api/admin/maintenance/source/:id`) share the `RepairRow`/`AnomalyRow`
// shapes. All lists are server-sourced — empty arrays mean "nothing to show",
// never a placeholder.

/// Host-wide repair digest over a trailing window.
struct MaintenanceDigest: Decodable {
    let generatedAt: String?
    let windowHours: Int?
    let totals: RepairTotals?
    let successByClass: [RepairClassStat]
    let worstSources: [RepairSourceStat]
    let quarantined: [QuarantineRow]
    let urlOverrides: [UrlOverrideRow]
    let autoFixed: [RepairRow]
    let awaitingReview: AwaitingReview?
    let autoDismissed: [RepairRow]
    let needsHuman: [RepairRow]
    let concurrency: ConcurrencySnapshot?
    /// How much of each list the digest served: list name → {limit, offset,
    /// count, total, has_more} (maintenanceapi.c ml_page/ml_embed, digest
    /// ~384-386). The repair lists are a first page of 50, url_overrides of
    /// 100, quarantined whole (limit null); the rest is
    /// GET /api/admin/maintenance/lists/:name. Empty from an older server.
    let pages: [String: OffsetPage]

    private enum K: String, CodingKey {
        case generatedAt = "generated_at", windowHours = "window_hours", totals
        case successByClass = "success_by_class", worstSources = "worst_sources"
        case quarantined, urlOverrides = "url_overrides", autoFixed = "auto_fixed"
        case awaitingReview = "awaiting_review", autoDismissed = "auto_dismissed"
        case needsHuman = "needs_human", concurrency, pages
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        generatedAt = try c.decodeIfPresent(String.self, forKey: .generatedAt)
        windowHours = try c.decodeIfPresent(Int.self, forKey: .windowHours)
        totals = try c.decodeIfPresent(RepairTotals.self, forKey: .totals)
        successByClass = c.lossyArray(RepairClassStat.self, forKey: .successByClass)
        worstSources = c.lossyArray(RepairSourceStat.self, forKey: .worstSources)
        quarantined = c.lossyArray(QuarantineRow.self, forKey: .quarantined)
        urlOverrides = c.lossyArray(UrlOverrideRow.self, forKey: .urlOverrides)
        autoFixed = c.lossyArray(RepairRow.self, forKey: .autoFixed)
        awaitingReview = try c.decodeIfPresent(AwaitingReview.self, forKey: .awaitingReview)
        autoDismissed = c.lossyArray(RepairRow.self, forKey: .autoDismissed)
        needsHuman = c.lossyArray(RepairRow.self, forKey: .needsHuman)
        concurrency = try c.decodeIfPresent(ConcurrencySnapshot.self, forKey: .concurrency)
        pages = (try? c.decodeIfPresent([String: OffsetPage].self, forKey: .pages)) ?? [:]
    }
}

struct RepairTotals: Decodable {
    let verified: Int?
    let merged: Int?
    let rejected: Int?
    let needsHuman: Int?
    let error: Int?
    private enum K: String, CodingKey {
        case verified, merged, rejected, needsHuman = "needs_human", error
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        verified = try c.decodeIfPresent(Int.self, forKey: .verified)
        merged = try c.decodeIfPresent(Int.self, forKey: .merged)
        rejected = try c.decodeIfPresent(Int.self, forKey: .rejected)
        needsHuman = try c.decodeIfPresent(Int.self, forKey: .needsHuman)
        error = try c.decodeIfPresent(Int.self, forKey: .error)
    }
}

struct RepairClassStat: Decodable, Identifiable {
    let klass: String
    let success: Int?
    let fail: Int?
    let needsHuman: Int?
    let successRate: Double?
    var id: String { klass }
    private enum K: String, CodingKey {
        case klass = "class", success, fail, needsHuman = "needs_human", successRate = "success_rate"
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        klass = (try? c.decode(String.self, forKey: .klass)) ?? "?"
        success = try c.decodeIfPresent(Int.self, forKey: .success)
        fail = try c.decodeIfPresent(Int.self, forKey: .fail)
        needsHuman = try c.decodeIfPresent(Int.self, forKey: .needsHuman)
        successRate = try c.decodeIfPresent(Double.self, forKey: .successRate)
    }
}

struct RepairSourceStat: Decodable, Identifiable {
    let sourceId: String
    let success: Int?
    let fail: Int?
    let successRate: Double?
    var id: String { sourceId }
    private enum K: String, CodingKey {
        case sourceId = "source_id", success, fail, successRate = "success_rate"
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        sourceId = try c.decode(String.self, forKey: .sourceId)
        success = try c.decodeIfPresent(Int.self, forKey: .success)
        fail = try c.decodeIfPresent(Int.self, forKey: .fail)
        successRate = try c.decodeIfPresent(Double.self, forKey: .successRate)
    }
}

struct QuarantineRow: Decodable, Identifiable {
    let sourceId: String
    let name: String?
    let category: String?
    let since: String?
    let until: String?
    let active: Bool?
    let reason: String?
    var id: String { sourceId }
    private enum K: String, CodingKey {
        case sourceId = "source_id", name, category, since, until, active, reason
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        sourceId = try c.decode(String.self, forKey: .sourceId)
        name = try c.decodeIfPresent(String.self, forKey: .name)
        category = try c.decodeIfPresent(String.self, forKey: .category)
        since = try c.decodeIfPresent(String.self, forKey: .since)
        until = try c.decodeIfPresent(String.self, forKey: .until)
        active = try c.decodeIfPresent(Bool.self, forKey: .active)
        reason = try c.decodeIfPresent(String.self, forKey: .reason)
    }
}

struct UrlOverrideRow: Decodable, Identifiable {
    let sourceId: String
    let oldURL: String?
    let newURL: String?
    let anomalyId: Int?
    let createdAt: String?
    var id: String { sourceId + (createdAt ?? "") }
    private enum K: String, CodingKey {
        case sourceId = "source_id", oldURL = "old_url", newURL = "new_url"
        case anomalyId = "anomaly_id", createdAt = "created_at"
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        sourceId = try c.decode(String.self, forKey: .sourceId)
        oldURL = try c.decodeIfPresent(String.self, forKey: .oldURL)
        newURL = try c.decodeIfPresent(String.self, forKey: .newURL)
        anomalyId = try c.decodeIfPresent(Int.self, forKey: .anomalyId)
        createdAt = try c.decodeIfPresent(String.self, forKey: .createdAt)
    }
}

struct AwaitingReview: Decodable {
    let awaitingPr: [RepairRow]
    let awaitingApply: [RepairRow]
    private enum K: String, CodingKey { case awaitingPr = "awaiting_pr", awaitingApply = "awaiting_apply" }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        awaitingPr = c.lossyArray(RepairRow.self, forKey: .awaitingPr)
        awaitingApply = c.lossyArray(RepairRow.self, forKey: .awaitingApply)
    }
    /// Everything that needs a human decision, regardless of PR-vs-apply split.
    var all: [RepairRow] { awaitingApply + awaitingPr }
}

/// Configured LLM concurrency limits. The C runtime has no shared in-flight
/// gauge, so `inflight`/`waiting` are always 0 — surface as "configured", not
/// live counts.
struct ConcurrencySnapshot: Decodable {
    let heavy: ConcurrencyGauge?
    let mid: ConcurrencyGauge?
}
struct ConcurrencyGauge: Decodable {
    let limit: Int?
    let inflight: Int?
    let waiting: Int?
}

/// One repair attempt. The digest omits `patch`/`gate`/`model`; the per-source
/// detail includes them. `patch` is a JSON string carrying the URL swap.
struct RepairRow: Decodable, Identifiable {
    let id: Int
    let anomalyId: Int?
    let sourceId: String
    let status: String
    let action: String?
    let triageClass: String?
    let prURL: String?
    let createdAt: String?
    let patch: String?
    let gate: String?
    let model: String?

    private enum K: String, CodingKey {
        case id, anomalyId = "anomaly_id", sourceId = "source_id", status, action
        case triageClass = "triage_class", prURL = "pr_url", createdAt = "created_at"
        case patch, gate, model
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        id = try c.decode(Int.self, forKey: .id)
        anomalyId = try c.decodeIfPresent(Int.self, forKey: .anomalyId)
        sourceId = try c.decode(String.self, forKey: .sourceId)
        status = (try? c.decode(String.self, forKey: .status)) ?? "?"
        action = try c.decodeIfPresent(String.self, forKey: .action)
        triageClass = try c.decodeIfPresent(String.self, forKey: .triageClass)
        prURL = try c.decodeIfPresent(String.self, forKey: .prURL)
        createdAt = try c.decodeIfPresent(String.self, forKey: .createdAt)
        patch = try c.decodeIfPresent(String.self, forKey: .patch)
        gate = try c.decodeIfPresent(String.self, forKey: .gate)
        model = try c.decodeIfPresent(String.self, forKey: .model)
    }

    /// A `verified` `url_swap` is the one staged proposition an operator can
    /// approve to apply live.
    var isApprovable: Bool { status == "verified" && action == "url_swap" }

    /// An APPLIED url_swap — the one shape DELETE /api/admin/repairs/:id
    /// undoes (maintenance_repair_revert answers 409 not_revertable for any
    /// other status/action, maintenanceapi.c:660).
    var isRevertable: Bool { status == "merged" && action == "url_swap" }

    /// Parsed `patch` payload (old/new URL + whether a runtime override would
    /// actually rewrite traffic).
    var proposedSwap: RepairPatch? {
        guard let patch, let data = patch.data(using: .utf8) else { return nil }
        return try? JSONDecoder().decode(RepairPatch.self, from: data)
    }
}

struct RepairPatch: Decodable {
    let oldURL: String?
    let newURL: String?
    let runtimeOverride: Bool?
    private enum K: String, CodingKey {
        case oldURL = "old_url", newURL = "new_url", runtimeOverride = "runtime_override"
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        oldURL = try c.decodeIfPresent(String.self, forKey: .oldURL)
        newURL = try c.decodeIfPresent(String.self, forKey: .newURL)
        runtimeOverride = try c.decodeIfPresent(Bool.self, forKey: .runtimeOverride)
    }
}

// MARK: Per-source pipeline (`/api/admin/maintenance/source/:id`)

struct SourcePipeline: Decodable {
    let generatedAt: String?
    let source: PipelineSource
    let fetchLog: [FetchRun]
    let anomalies: [AnomalyRow]
    let repairs: [RepairRow]
    /// fetch_log (30), anomalies (20) and repairs (30) are first pages; this
    /// says how many of each exist (maintenanceapi.c, source detail ~446-449).
    /// The rest is GET /api/admin/maintenance/source/:id/<list>.
    let pages: [String: OffsetPage]
    private enum K: String, CodingKey {
        case generatedAt = "generated_at", source, fetchLog = "fetch_log", anomalies, repairs, pages
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        generatedAt = try c.decodeIfPresent(String.self, forKey: .generatedAt)
        source = try c.decode(PipelineSource.self, forKey: .source)
        fetchLog = c.lossyArray(FetchRun.self, forKey: .fetchLog)
        anomalies = c.lossyArray(AnomalyRow.self, forKey: .anomalies)
        repairs = c.lossyArray(RepairRow.self, forKey: .repairs)
        pages = (try? c.decodeIfPresent([String: OffsetPage].self, forKey: .pages)) ?? [:]
    }
}

/// One page of a maintenance list: {data, page:{limit, offset, count, total,
/// has_more}, meta} — maintenance_list() (maintenanceapi.c:289-322), behind
/// GET /api/admin/maintenance/lists/:name and
/// GET /api/admin/maintenance/source/:id/{fetch_log,anomalies,repairs}.
struct MaintenanceListEnvelope<Row: Decodable>: Decodable {
    let rows: [Row]
    let page: OffsetPage?
    private enum K: String, CodingKey { case data, page }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        rows = c.lossyArray(Row.self, forKey: .data)
        page = try? c.decodeIfPresent(OffsetPage.self, forKey: .page)
    }
}

struct PipelineSource: Decodable {
    let id: String
    let name: String?
    let category: String?
    let type: String?
    let url: String?
    let status: String?
    let lastCheck: String?
    let lastSuccess: String?
    let responseTimeMs: Int?
    let recordsCount: Int?
    let errorMessage: String?
    let quarantine: QuarantineState?
    private enum K: String, CodingKey {
        case id, name, category, type, url, status
        case lastCheck = "last_check", lastSuccess = "last_success"
        case responseTimeMs = "response_time_ms", recordsCount = "records_count"
        case errorMessage = "error_message", quarantine
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        id = try c.decode(String.self, forKey: .id)
        name = try c.decodeIfPresent(String.self, forKey: .name)
        category = try c.decodeIfPresent(String.self, forKey: .category)
        type = try c.decodeIfPresent(String.self, forKey: .type)
        url = try c.decodeIfPresent(String.self, forKey: .url)
        status = try c.decodeIfPresent(String.self, forKey: .status)
        lastCheck = try c.decodeIfPresent(String.self, forKey: .lastCheck)
        lastSuccess = try c.decodeIfPresent(String.self, forKey: .lastSuccess)
        responseTimeMs = try c.decodeIfPresent(Int.self, forKey: .responseTimeMs)
        recordsCount = try c.decodeIfPresent(Int.self, forKey: .recordsCount)
        errorMessage = try c.decodeIfPresent(String.self, forKey: .errorMessage)
        quarantine = try c.decodeIfPresent(QuarantineState.self, forKey: .quarantine)
    }
}

struct QuarantineState: Decodable {
    let at: String?
    let until: String?
    let reason: String?
    let active: Bool?
}

struct FetchRun: Decodable, Identifiable {
    let id: Int?
    let timestamp: String?
    let status: String?
    let recordsFetched: Int?
    let durationMs: Int?
    let error: String?
    private enum K: String, CodingKey {
        case id, timestamp, status, recordsFetched = "records_fetched", durationMs = "duration_ms", error
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        id = try c.decodeIfPresent(Int.self, forKey: .id)
        timestamp = try c.decodeIfPresent(String.self, forKey: .timestamp)
        status = try c.decodeIfPresent(String.self, forKey: .status)
        recordsFetched = try c.decodeIfPresent(Int.self, forKey: .recordsFetched)
        durationMs = try c.decodeIfPresent(Int.self, forKey: .durationMs)
        error = try c.decodeIfPresent(String.self, forKey: .error)
    }
    var ok: Bool { (status ?? "").lowercased() == "ok" }
}

struct AnomalyRow: Decodable, Identifiable {
    let id: Int
    let fetchLogId: Int?
    let verdict: String?
    let reason: String?
    let evidence: String?
    let escalationLevel: Int?
    let createdAt: String?
    let resolvedAt: String?
    let resolution: String?
    let triageClass: String?
    let triageConfidence: Double?
    let triageEvidence: String?
    let triageSuggestedFix: String?
    let triagedAt: String?
    let triageModel: String?
    private enum K: String, CodingKey {
        case id, fetchLogId = "fetch_log_id", verdict, reason, evidence
        case escalationLevel = "escalation_level", createdAt = "created_at"
        case resolvedAt = "resolved_at", resolution
        case triageClass = "triage_class", triageConfidence = "triage_confidence"
        case triageEvidence = "triage_evidence", triageSuggestedFix = "triage_suggested_fix"
        case triagedAt = "triaged_at", triageModel = "triage_model"
    }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        id = try c.decode(Int.self, forKey: .id)
        fetchLogId = try c.decodeIfPresent(Int.self, forKey: .fetchLogId)
        verdict = try c.decodeIfPresent(String.self, forKey: .verdict)
        reason = try c.decodeIfPresent(String.self, forKey: .reason)
        evidence = try c.decodeIfPresent(String.self, forKey: .evidence)
        escalationLevel = try c.decodeIfPresent(Int.self, forKey: .escalationLevel)
        createdAt = try c.decodeIfPresent(String.self, forKey: .createdAt)
        resolvedAt = try c.decodeIfPresent(String.self, forKey: .resolvedAt)
        resolution = try c.decodeIfPresent(String.self, forKey: .resolution)
        triageClass = try c.decodeIfPresent(String.self, forKey: .triageClass)
        triageConfidence = try c.decodeIfPresent(Double.self, forKey: .triageConfidence)
        triageEvidence = try c.decodeIfPresent(String.self, forKey: .triageEvidence)
        triageSuggestedFix = try c.decodeIfPresent(String.self, forKey: .triageSuggestedFix)
        triagedAt = try c.decodeIfPresent(String.self, forKey: .triagedAt)
        triageModel = try c.decodeIfPresent(String.self, forKey: .triageModel)
    }
    var isOpen: Bool { (resolvedAt ?? "").isEmpty }
    var isTriaged: Bool { !(triagedAt ?? "").isEmpty }
}

/// Generic `{ok:true,…}` action response. Extra keys (new_url, status, …) are
/// surfaced when present and ignored otherwise.
struct OkResult: Decodable {
    let ok: Bool?
    let status: String?
    let newURL: String?
    private enum K: String, CodingKey { case ok, status, newURL = "new_url" }
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        ok = try c.decodeIfPresent(Bool.self, forKey: .ok)
        status = try c.decodeIfPresent(String.self, forKey: .status)
        newURL = try c.decodeIfPresent(String.self, forKey: .newURL)
    }
}

// ── lossy list decoding ──────────────────────────────────────────────────
//
// `(try? c.decode([T].self, …)) ?? []` threw the WHOLE list away when one
// element failed to decode, so a single row the server shaped differently
// read as "nothing here" — the per-source pipeline showed no repairs at all
// because each repair row lacked one field. Decode element by element and
// drop only the element that fails.
private struct LossyElement<T: Decodable>: Decodable {
    let value: T?
    init(from d: Decoder) throws { value = try? T(from: d) }
}

extension KeyedDecodingContainer {
    func lossyArray<T: Decodable>(_ type: T.Type, forKey key: Key) -> [T] {
        ((try? decode([LossyElement<T>].self, forKey: key)) ?? []).compactMap(\.value)
    }
}
