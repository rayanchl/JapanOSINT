import Foundation

// ─────────────────────────────────────────────────────────────────────────────
// World map features (OSIRIS port): the engine's /api/world/* endpoints plus the
// public, key-less upstreams the map reads directly (RainViewer, JMA nowcast,
// JMA Himawari). An extension in its own file, like API+Roadmap.swift.
//
// Every engine endpoint here may not exist yet on a given server (they are
// being added in parallel). A 404 is a normal state: callers render it as
// "unavailable (HTTP 404)", never as placeholder data.
// ─────────────────────────────────────────────────────────────────────────────

extension API {

    // ── Weather: GFS wind ──────────────────────────────────────────────────

    func worldWindIndex() async throws -> WindIndex {
        try await get("/api/world/weather/wind")
    }

    func worldWindGrid(run: String, time: String) async throws -> WindGrid {
        try await get("/api/world/weather/wind", query: [
            URLQueryItem(name: "run", value: run),
            URLQueryItem(name: "time", value: time),
        ])
    }

    // ── Aviation ───────────────────────────────────────────────────────────

    func worldAviationLive(hex: String) async throws -> AviationLiveFix {
        try await get("/api/world/aviation/live", query: [URLQueryItem(name: "hex", value: hex)])
    }

    func worldAviationAircraft(hex: String) async throws -> AviationAircraft {
        try await get("/api/world/aviation/aircraft", query: [URLQueryItem(name: "hex", value: hex)])
    }

    func worldAviationRoute(callsign: String) async throws -> AviationRoute {
        try await get("/api/world/aviation/route", query: [URLQueryItem(name: "callsign", value: callsign)])
    }

    // ── Dossier ────────────────────────────────────────────────────────────

    func worldDossier(lat: Double, lon: Double) async throws -> RegionDossier {
        try await get("/api/world/dossier", query: [
            URLQueryItem(name: "lat", value: String(lat)),
            URLQueryItem(name: "lon", value: String(lon)),
        ])
    }

    func worldJmaQuake(eid: String?, at: String?, lat: Double?, lon: Double?) async throws -> JmaQuakeResponse {
        var q: [URLQueryItem] = []
        if let eid { q.append(URLQueryItem(name: "eid", value: eid)) }
        if let at { q.append(URLQueryItem(name: "at", value: at)) }
        if let lat { q.append(URLQueryItem(name: "lat", value: String(lat))) }
        if let lon { q.append(URLQueryItem(name: "lon", value: String(lon))) }
        return try await get("/api/world/dossier/jma-quake", query: q)
    }

    // ── Digest (core/world_digest.h) ───────────────────────────────────────

    /// `scope` "country" | "neighbours"; `window` "24h" | "7d".
    func worldDigest(country: String, scope: String, window: String) async throws -> WorldDigest {
        try await get("/api/world/digest", query: [
            URLQueryItem(name: "country", value: country),
            URLQueryItem(name: "scope", value: scope),
            URLQueryItem(name: "window", value: window),
            URLQueryItem(name: "per_section", value: "8"),
        ])
    }
}

// MARK: - Public upstreams (no key, no app credentials)

/// Plain GETs to public third-party hosts. Deliberately NOT routed through
/// `API.request`: the app's bearer token and tenant id must never be sent to
/// RainViewer or JMA. Non-2xx is thrown as `APIError.http` so callers can
/// state the status code.
enum PublicFetch {
    static func data(_ url: URL, timeout: TimeInterval = 20) async throws -> Data {
        var req = URLRequest(url: url)
        req.timeoutInterval = timeout
        let (data, resp) = try await API.session.data(for: req)
        guard let http = resp as? HTTPURLResponse else { throw APIError.http(-1, "no response") }
        guard (200..<300).contains(http.statusCode) else {
            throw APIError.http(http.statusCode, String(data: data, encoding: .utf8) ?? "")
        }
        return data
    }

    static func json<T: Decodable>(_ url: URL) async throws -> T {
        let body = try await PublicFetch.data(url)
        do { return try JSONDecoder().decode(T.self, from: body) }
        catch { throw APIError.decoding(error) }
    }
}

/// Short, honest reason for an "unavailable" state: "HTTP 404", "offline", ….
enum WorldFetchError {
    static func describe(_ error: Error) -> String {
        if case APIError.http(let code, _) = error {
            return code < 0 ? "no response" : "HTTP \(code)"
        }
        if case APIError.decoding = error { return "unexpected response" }
        if case APIError.badURL = error { return "bad backend URL" }
        if let u = error as? URLError {
            switch u.code {
            case .notConnectedToInternet: return "offline"
            case .timedOut:               return "timed out"
            default:                      return u.localizedDescription
            }
        }
        return error.localizedDescription
    }

    static func httpStatus(_ error: Error) -> Int? {
        if case APIError.http(let code, _) = error { return code }
        return nil
    }
}

// MARK: - Models

nonisolated struct WindIndex: Decodable, Sendable {
    let run: String?
    let times: [String]?
    let stepHours: Double?
}

/// One GFS wind frame. `u`/`v` are TENTHS of m/s, rows north→south from
/// `la1`, columns east from `lo1`, wrapping at 360°.
nonisolated struct WindGrid: Decodable, Sendable {
    let ni: Int
    let nj: Int
    let la1: Double
    let lo1: Double
    let dx: Double
    let dy: Double
    let u: [Double]
    let v: [Double]
    let run: String?
    let fh: Double?

    /// Wind at a point in m/s (bilinear), or nil off the grid / malformed grid.
    func sample(lat: Double, lon: Double) -> (u: Double, v: Double)? {
        guard ni > 1, nj > 1, dx > 0, dy > 0, u.count >= ni * nj, v.count >= ni * nj else { return nil }
        let x = ((((lon - lo1).truncatingRemainder(dividingBy: 360)) + 360).truncatingRemainder(dividingBy: 360)) / dx
        let y = (la1 - lat) / dy
        guard y >= 0, y <= Double(nj - 1) else { return nil }
        let i0 = Int(x.rounded(.down)) % ni
        let j0 = min(Int(y.rounded(.down)), nj - 2)
        let i1 = (i0 + 1) % ni
        let fx = x - x.rounded(.down)
        let fy = y - Double(j0)
        func mix(_ a: [Double]) -> Double {
            let top = a[j0 * ni + i0] * (1 - fx) + a[j0 * ni + i1] * fx
            let bot = a[(j0 + 1) * ni + i0] * (1 - fx) + a[(j0 + 1) * ni + i1] * fx
            return top * (1 - fy) + bot * fy
        }
        return (mix(u) / 10, mix(v) / 10)
    }
}

nonisolated struct AviationLiveFix: Decodable, Sendable {
    let hex: String?
    let lat: Double?
    let lon: Double?
    let alt_ft: Double?
    let gs_kt: Double?
    let track: Double?
    let callsign: String?
    let on_ground: AnyCodable?
    let seen_s: Double?
    let source: String?

    var onGround: Bool? {
        switch on_ground?.value {
        case let b as Bool:   return b
        case let i as Int:    return i != 0
        case let s as String: return ["1", "true", "yes"].contains(s.lowercased())
        default:              return nil
        }
    }
}

nonisolated struct AviationAircraft: Decodable, Sendable {
    let hex: String?
    let registration: String?
    let type_code: String?
    let manufacturer: String?
    let model: String?
    let owner: String?
    let country: String?
    let photo_url: String?
}

nonisolated struct AviationAirport: Decodable, Sendable {
    let iata: String?
    let icao: String?
    let name: String?
    let city: String?
    let country: String?
    let lat: Double?
    let lon: Double?

    var label: String {
        let code = [iata, icao].compactMap { $0 }.first { !$0.isEmpty }
        let place = [city, country].compactMap { $0 }.filter { !$0.isEmpty }.joined(separator: ", ")
        return [code, name, place.isEmpty ? nil : place].compactMap { $0 }.filter { !$0.isEmpty }
            .joined(separator: " · ")
    }
}

nonisolated struct AviationRoute: Decodable, Sendable {
    let origin: AviationAirport?
    let destination: AviationAirport?
    let source: String?
}

nonisolated struct RegionDossier: Decodable, Sendable {
    let coordinates: AnyCodable?
    let place: DossierPlace?
    let country: [String: AnyCodable]?
    let japan: [String: AnyCodable]?
    let sections: [DossierSection]?
    let attribution: [String]?
}

nonisolated struct DossierPlace: Decodable, Sendable {
    let name: String?
    let country: String?
    let admin1: String?
    let population: Double?
    let lat: Double?
    let lon: Double?
    let distance_km: Double?
}

/// Decodes both the engine's section shape (core/worldapi.c:
/// { layer, name, total, returned, items }) and the OSIRIS one
/// ({ id, title, available, maxKm, items }).
nonisolated struct DossierSection: Decodable, Sendable, Identifiable {
    let id: String
    let title: String?
    let available: Bool?
    let maxKm: Double?
    let total: Int?
    let returned: Int?
    let items: [DossierItem]?

    private enum CodingKeys: String, CodingKey {
        case id, layer, title, name, available, maxKm, total, returned, items
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        let layer = try c.decodeIfPresent(String.self, forKey: .layer)
        id = try c.decodeIfPresent(String.self, forKey: .id) ?? layer ?? UUID().uuidString
        title = try c.decodeIfPresent(String.self, forKey: .title) ?? c.decodeIfPresent(String.self, forKey: .name)
        available = try c.decodeIfPresent(Bool.self, forKey: .available)
        maxKm = try c.decodeIfPresent(Double.self, forKey: .maxKm)
        total = try c.decodeIfPresent(Int.self, forKey: .total)
        returned = try c.decodeIfPresent(Int.self, forKey: .returned)
        items = try c.decodeIfPresent([DossierItem].self, forKey: .items)
    }
}

/// Engine rows carry `title`/`uid`; OSIRIS rows carry `name`/`props`.
nonisolated struct DossierItem: Decodable, Sendable {
    let name: String?
    let lat: Double?
    let lon: Double?
    let distance_km: Double?
    let props: [String: AnyCodable]?

    private enum CodingKeys: String, CodingKey {
        case name, title, uid, lat, lon, distance_km, props
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        name = try c.decodeIfPresent(String.self, forKey: .name)
            ?? c.decodeIfPresent(String.self, forKey: .title)
            ?? c.decodeIfPresent(String.self, forKey: .uid)
        lat = try c.decodeIfPresent(Double.self, forKey: .lat)
        lon = try c.decodeIfPresent(Double.self, forKey: .lon)
        distance_km = try c.decodeIfPresent(Double.self, forKey: .distance_km)
        props = try c.decodeIfPresent([String: AnyCodable].self, forKey: .props)
    }
}

nonisolated struct JmaQuakeResponse: Decodable, Sendable {
    let event: JmaQuakeEvent?
    let stations: [JmaStation]?
    let reason: String?
}

nonisolated struct JmaQuakeEvent: Decodable, Sendable {
    let eid: String?
    let origin_time: String?
    let place: String?
    let magnitude: AnyCodable?
    let max_intensity: AnyCodable?
    let lat: Double?
    let lon: Double?
    let depth_km: Double?
    let headline: String?
}

nonisolated struct JmaStation: Decodable, Sendable {
    let name: String?
    let lat: Double?
    let lon: Double?
    let int: AnyCodable?

    var intensityKey: String {
        switch int?.value {
        case let s as String: return s
        case let i as Int:    return String(i)
        case let d as Double: return String(Int(d))
        default:              return "?"
        }
    }
}

/// Lenient number/string reading of a free-form property bag value.
nonisolated enum PropValue {
    static func double(_ v: Any?) -> Double? {
        switch v {
        case let d as Double: return d.isFinite ? d : nil
        case let i as Int:    return Double(i)
        case let n as NSNumber: return n.doubleValue
        case let s as String: return Double(s.trimmingCharacters(in: .whitespaces))
        default:              return nil
        }
    }

    static func string(_ v: Any?) -> String? {
        switch v {
        case let s as String: return s.isEmpty ? nil : s
        case let i as Int:    return String(i)
        case let d as Double: return String(d)
        case let b as Bool:   return b ? "true" : "false"
        default:              return nil
        }
    }

    static func firstDouble(_ props: [String: AnyCodable], _ keys: [String]) -> Double? {
        for k in keys { if let d = double(props[k]?.value) { return d } }
        return nil
    }

    static func firstString(_ props: [String: AnyCodable], _ keys: [String]) -> String? {
        for k in keys { if let s = string(props[k]?.value) { return s } }
        return nil
    }
}
