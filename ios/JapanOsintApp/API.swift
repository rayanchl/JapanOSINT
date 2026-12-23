import Foundation

enum APIError: LocalizedError {
    case badURL
    case http(Int, String)
    case decoding(Error)

    var errorDescription: String? {
        switch self {
        case .badURL: return "Bad backend URL"
        case .http(let code, let body): return "HTTP \(code): \(body.prefix(200))"
        case .decoding(let e): return "Decoding error: \(e.localizedDescription)"
        }
    }
}

struct API: Sendable {
    let baseURL: String

    /// Re-read every call so the user-chosen value in Settings takes effect
    /// without restart. Falls back to 25s when no value has been written yet.
    /// Marked `nonisolated` so the API's `nonisolated` `data(for:)` path can
    /// reference it as a default-argument expression without crossing actors.
    nonisolated static var userDefaultTimeout: TimeInterval {
        let raw = UserDefaults.standard.integer(forKey: "apiDefaultTimeoutSeconds")
        return raw > 0 ? TimeInterval(raw) : 25
    }

    /// Longest a manual collector run may keep the connection open. Big
    /// sources really take this long (a 945-page CKAN walk at 1.5 s a page is
    /// ~25 min), and the server keeps running them after we stop listening.
    nonisolated static let runTimeout: TimeInterval = 30 * 60

    /// Dedicated session so we control the resource ceiling. `URLSession.shared`
    /// defaults `timeoutIntervalForResource` to 7 days, which would let a
    /// stalled server hang a request effectively forever. Ordinary calls are
    /// bounded to 120 s for the whole request leg (30 s idle, and every call
    /// site may pass its own shorter per-request timeout).
    ///
    /// `waitsForConnectivity` is OFF on purpose: with it on, an offline
    /// request waited out the 120 s resource ceiling before failing, so the
    /// offline state appeared two minutes late. Offline now fails fast.
    nonisolated static let session: URLSession = {
        let cfg = URLSessionConfiguration.default
        cfg.timeoutIntervalForRequest = 30
        cfg.timeoutIntervalForResource = 120
        cfg.waitsForConnectivity = false
        return URLSession(configuration: cfg)
    }()

    /// Separate session for manual collector runs (`longRunning: true`). The
    /// resource ceiling is a property of the SESSION, not of one request, so a
    /// 30-minute run cannot share `session`'s 120 s one.
    nonisolated static let longSession: URLSession = {
        let cfg = URLSessionConfiguration.default
        cfg.timeoutIntervalForRequest = API.runTimeout
        cfg.timeoutIntervalForResource = API.runTimeout
        cfg.waitsForConnectivity = false
        return URLSession(configuration: cfg)
    }()

    /// Percent-encodes one path segment. Ids and uids carry `|`, `:` and
    /// spaces, which a URL string cannot hold raw (`URLComponents(string:)`
    /// returns nil for them).
    nonisolated static func pathEscape(_ s: String) -> String {
        s.addingPercentEncoding(
            withAllowedCharacters: .alphanumerics.union(CharacterSet(charactersIn: "-._~"))) ?? s
    }

    nonisolated func makeURL(_ path: String, query: [URLQueryItem] = []) throws -> URL {
        let trimmed = baseURL.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        guard var comps = URLComponents(string: trimmed + path) else {
            throw APIError.badURL
        }
        if !query.isEmpty { comps.queryItems = query }
        guard let url = comps.url else { throw APIError.badURL }
        return url
    }

    /// `timeout: nil` means "no per-call override": the request gets the
    /// ordinary 120 s ceiling, NOT unbounded. A call that really can run
    /// longer (a manual collector run) passes `longRunning: true`, which uses
    /// `longSession` and its 30-minute ceiling.
    func request(_ url: URL, method: String = "GET",
                         body: Data? = nil, timeout: TimeInterval? = API.userDefaultTimeout,
                         longRunning: Bool = false) async throws -> Data {
        do {
            return try await send(url, method: method, body: body, timeout: timeout, longRunning: longRunning)
        } catch APIError.http(401, let detail) {
            // Access token expired mid-session. Refresh once (against
            // Supabase directly — not via API, so no recursion). All
            // concurrent 401s coalesce onto ONE shared refresh task so we
            // don't burn Supabase's single-use rotating refresh token.
            let refreshed = await AuthTokenBox.shared.coalescedRefresh()
            guard refreshed else { throw APIError.http(401, detail) }
            // Only auto-replay idempotent reads. Replaying a POST/PUT/PATCH/
            // DELETE could double-create a rule, double-trigger a collector,
            // etc. — surface the auth error and let the caller decide.
            guard method == "GET" else { throw APIError.http(401, detail) }
            return try await send(url, method: method, body: body, timeout: timeout, longRunning: longRunning)
        }
    }

    /// Whether an outgoing request may carry the Supabase bearer and tenant id.
    ///
    /// https always may. Plain http may only when the destination is somewhere
    /// the user is already trusting at the network layer: loopback, an RFC1918
    /// / CGNAT / link-local address, or a `.local` mDNS name — which is what
    /// the LAN development setup uses. Anything else public over http does not.
    ///
    /// This deliberately still permits the `.local` default: an mDNS name has
    /// no authentication and can be answered by any device on the same Wi-Fi,
    /// but forbidding it here would break the working development loop while
    /// only half-addressing that; the real fix is to stop shipping a baked-in
    /// LAN default at all.
    nonisolated static func mayCarryCredentials(_ url: URL) -> Bool {
        let scheme = (url.scheme ?? "").lowercased()
        if scheme == "https" { return true }
        guard scheme == "http", let host = url.host?.lowercased() else { return false }
        if host == "localhost" || host == "127.0.0.1" || host == "::1" { return true }
        if host.hasSuffix(".local") { return true }
        let p = host.split(separator: ".").compactMap { Int($0) }
        guard p.count == 4, p.allSatisfy({ $0 >= 0 && $0 <= 255 }) else { return false }
        if p[0] == 10 { return true }                             // 10/8
        if p[0] == 192 && p[1] == 168 { return true }             // 192.168/16
        if p[0] == 172 && (16...31).contains(p[1]) { return true } // 172.16/12
        if p[0] == 169 && p[1] == 254 { return true }             // link-local
        if p[0] == 100 && (64...127).contains(p[1]) { return true } // CGNAT
        return false
    }

    private func send(_ url: URL, method: String,
                      body: Data?, timeout: TimeInterval?, longRunning: Bool = false) async throws -> Data {
        var req = URLRequest(url: url)
        if longRunning {
            req.timeoutInterval = API.runTimeout
        } else if let timeout {
            req.timeoutInterval = timeout
        } else {
            // No per-call override: the session's 120 s resource ceiling is
            // the real cap, so lift the idle budget to match it.
            req.timeoutInterval = 120
        }
        req.httpMethod = method
        if body != nil { req.setValue("application/json", forHTTPHeaderField: "Content-Type") }
        // Stamp Supabase bearer + active tenant when present. Absent in
        // legacy single-tenant mode — the server ignores both there.
        //
        // Not unconditionally, though: the backend base URL is user-editable
        // (Connect field, onboarding) and was accepted as any string at all, so
        // a typo or a hostile value could send a live Supabase access token and
        // the tenant id to an arbitrary host in cleartext. Over https, or on a
        // local network the user chose, that is their call. Over plain http to
        // a PUBLIC host it is a credential leak with no upside, so the headers
        // are withheld and the request goes out unauthenticated — the server
        // then answers 401 and the failure is visible, rather than the token
        // being spent silently.
        if API.mayCarryCredentials(url) {
            if let token = AuthTokenBox.shared.accessToken, !token.isEmpty {
                req.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
            }
            if let tid = AuthTokenBox.shared.tenantId, !tid.isEmpty {
                req.setValue(tid, forHTTPHeaderField: "X-Tenant-Id")
            }
        }
        req.httpBody = body
        let (data, resp) = try await (longRunning ? API.longSession : API.session).data(for: req)
        guard let http = resp as? HTTPURLResponse else { throw APIError.http(-1, "no response") }
        guard (200..<300).contains(http.statusCode) else {
            throw APIError.http(http.statusCode, String(data: data, encoding: .utf8) ?? "")
        }
        return data
    }

    func get<T: Decodable>(_ path: String, query: [URLQueryItem] = []) async throws -> T {
        let url = try makeURL(path, query: query)
        let data = try await request(url)
        do { return try JSONDecoder().decode(T.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    /// POST helper. With no `timeout` the request gets the ordinary 120 s
    /// ceiling. A call that can legitimately run for many minutes passes
    /// `longRunning: true` (30-minute ceiling, see `longSession`).
    func post<T: Decodable>(_ path: String, query: [URLQueryItem] = [],
                                     body: Data? = nil, timeout: TimeInterval? = nil,
                                     longRunning: Bool = false) async throws -> T {
        let url = try makeURL(path, query: query)
        let data = try await request(url, method: "POST", body: body ?? Data(), timeout: timeout,
                                     longRunning: longRunning)
        do { return try JSONDecoder().decode(T.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    /// PUT helper. Mirrors `post()` but uses the user-default timeout since
    /// PUTs in this app go to lightweight metadata endpoints (api-keys store,
    /// future preferences) rather than long-running collector triggers.
    func put<T: Decodable>(_ path: String, body: Data,
                                    timeout: TimeInterval? = API.userDefaultTimeout) async throws -> T {
        let url = try makeURL(path)
        let data = try await request(url, method: "PUT", body: body, timeout: timeout)
        do { return try JSONDecoder().decode(T.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    /// PATCH helper. Same shape as `put()` — used by alert-rule edits.
    func patch<T: Decodable>(_ path: String, body: Data,
                                      timeout: TimeInterval? = API.userDefaultTimeout) async throws -> T {
        let url = try makeURL(path)
        let data = try await request(url, method: "PATCH", body: body, timeout: timeout)
        do { return try JSONDecoder().decode(T.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    /// DELETE helper — body-less, no response expected (204).
    func delete(_ path: String) async throws {
        let url = try makeURL(path)
        _ = try await request(url, method: "DELETE")
    }

    // ── Identity / tenancy ─────────────────────────────────────────────────
    /// Resolved user + active tenant + memberships. Drives onboarding.
    func me() async throws -> MeResponse {
        try await get("/api/me")
    }

    // ── Layers / Sources / Status ──────────────────────────────────────────
    func health() async throws -> Data {
        try await request(try makeURL("/api/health"))
    }
    func layers() async throws -> [LayerDef] {
        try await get("/api/layers")
    }
    /// The country under a point + its neighbours (core/countrygeo.h).
    func countryAt(lat: Double, lon: Double) async throws -> ActiveCountry {
        try await get("/api/countries/at", query: [
            URLQueryItem(name: "lat", value: String(format: "%.4f", lat)),
            URLQueryItem(name: "lon", value: String(format: "%.4f", lon)),
        ])
    }
    /// Set whether a source is cron-scheduled for the map (`map_cron`) or
    /// only grabbed live from the search tab (`search_only`). Both modes
    /// still write intel_items shown everywhere. Returns the updated row.
    func setSourceSchedule(_ id: String, mode: String) async throws -> DBRowAny {
        let body = try JSONSerialization.data(withJSONObject: ["mode": mode])
        return try await put("/api/sources/\(API.pathEscape(id))/schedule", body: body)
    }
    // The full `/api/status` and `/api/sources` dumps (every registered
    // source, tens of MB) are deliberately NOT wrapped here any more: use
    // `statusSummary()`, `collectorTree()` and `searchSources(...)` in
    // API+Sources.swift.

    /// One-shot manual probe for a keyed source. Server uses the configured
    /// API key as the auth header so the request actually reaches the API
    /// instead of returning 401/403. Result is the refreshed StatusRow.
    ///
    /// The probe route answers `{id, probedAt, probeRequestUrl, …, reachable}`,
    /// not a status row, so decoding it AS one nil'd every other field — the
    /// row lost its name, status, collector and `requiresKey`, and the Ping
    /// controls vanished after one tap. Re-read the row the server serves.
    func probeSource(_ id: String) async throws -> StatusRow {
        // The probe route answers `{ok, …}`, not a row: read the row after.
        struct Ignored: Decodable {}
        let _: Ignored = try await post("/api/status/\(API.pathEscape(id))/probe")
        return try await statusRow(id)
    }

    /// Persist whether the scheduler is allowed to auto-probe a keyed
    /// source. `allow:false` puts the row back into the gated bucket.
    ///
    /// The wire key is `consent`, not `allow` — core/httpd.c rejects anything
    /// else with a 400 before touching state, so this route was inert until the
    /// two sides were reconciled.
    func setProbeConsent(_ id: String, allow: Bool) async throws -> StatusRow {
        let body = try JSONSerialization.data(withJSONObject: ["consent": allow])
        // `{ok, id, probeConsent}` — not a row; see probeSource.
        struct Ignored: Decodable {}
        let _: Ignored = try await post("/api/status/\(API.pathEscape(id))/consent", body: body)
        return try await statusRow(id)
    }

    /// Backfill for the Camera Discovery view. Returns historical discovery
    /// events flattened into the same `CameraEvent` shape the WS path emits
    /// so callers can merge both feeds into one list.
    func cameraDiscoveryFeed(limit: Int = 500, cursor: String? = nil, channel: String? = nil)
    async throws -> (events: [CameraEvent], cursor: String?) {
        var q: [URLQueryItem] = [URLQueryItem(name: "limit", value: String(limit))]
        if let cursor { q.append(URLQueryItem(name: "cursor", value: cursor)) }
        if let channel { q.append(URLQueryItem(name: "channel", value: channel)) }
        let url = try makeURL("/api/data/cameras/discovery-feed", query: q)
        let data = try await request(url)
        guard let obj = try JSONSerialization.jsonObject(with: data) as? [String: Any] else {
            throw APIError.decoding(NSError(domain: "discovery-feed", code: -1,
                                            userInfo: [NSLocalizedDescriptionKey: "bad JSON"]))
        }
        let envelopes = (obj["events"] as? [[String: Any]]) ?? []
        let events = envelopes.compactMap { CameraEvent.fromBroadcast(envelope: $0) }
        return (events, obj["cursor"] as? String)
    }

    // ── GeoJSON for one layer ──────────────────────────────────────────────
    /// `nonisolated` + detached decode keep multi-MB GeoJSON deserialisation
    /// off the MainActor so the map stays responsive during heavy fetches.
    /// No bbox: each layer is fetched once-and-forever; viewport movement
    /// no longer drives reloads.
    nonisolated func data(for layer: LayerDef,
                          at: Date? = nil,
                          windowSeconds: Int? = nil) async throws -> FeatureCollection {
        var query: [URLQueryItem] = []
        if let at {
            let f = ISO8601DateFormatter()
            f.formatOptions = [.withInternetDateTime]
            query.append(URLQueryItem(name: "at", value: f.string(from: at)))
        }
        if let w = windowSeconds {
            query.append(URLQueryItem(name: "window", value: String(w)))
        }
        let url = try makeURL(layer.dataEndpoint, query: query)
        let bytes = try await request(url, timeout: 40)
        let layerId = layer.id
        return try await Task.detached(priority: .userInitiated) {
            do {
                let raw = try JSONDecoder().decode(FeatureCollection.self, from: bytes)
                return raw.tagged(layerId: layerId)
            } catch {
                throw APIError.decoding(error)
            }
        }.value
    }

    /// GET /api/layers/:layerId/geojson?limit=&offset= — the next page of a
    /// layer's fused FeatureCollection (core/dataapi.c dataapi_layer_fc).
    /// `/api/data/<layerId>` serves the FIRST page of that same builder at its
    /// 10,000-feature default and says so in `_meta` (records_available,
    /// truncated, next_offset); this route is how the rest is reached. Same
    /// detached decode as `data(for:)`, same tagging, so features merge.
    nonisolated func layerGeoJSONPage(layerId: String, limit: Int,
                                      offset: Int) async throws -> FeatureCollection {
        let seg = layerId.addingPercentEncoding(withAllowedCharacters: .alphanumerics
            .union(CharacterSet(charactersIn: "-._~"))) ?? layerId
        let url = try makeURL("/api/layers/\(seg)/geojson", query: [
            URLQueryItem(name: "limit", value: String(limit)),
            URLQueryItem(name: "offset", value: String(offset)),
        ])
        let bytes = try await request(url, timeout: 60)
        return try await Task.detached(priority: .userInitiated) {
            do {
                let raw = try JSONDecoder().decode(FeatureCollection.self, from: bytes)
                return raw.tagged(layerId: layerId)
            } catch {
                throw APIError.decoding(error)
            }
        }.value
    }

    // ── Intel (non-spatial sources) ────────────────────────────────────────
    /// Server-side ordering of /api/intel/items. `.relevance` and `.trust`
    /// require `q` (the server answers 400 otherwise), so callers pass them
    /// only alongside a non-empty query.
    enum IntelSort: String {
        case date, relevance, trust
    }

    /// `collapse` and `langView` are the two post-passes `core/httpd.c` runs
    /// over the envelope intelapi already built:
    ///
    ///  · `collapse: true` → `?collapse=1`, roadmap 25. Near-identical reports
    ///    fold into one row and the survivor carries `cluster_*` +
    ///    `duplicates`. This is CORROBORATION data, not tidying — the caller
    ///    must render it (`ClusterBadge`), never silently drop the folded rows.
    ///  · `langView` → `?lang_view=<code>`, roadmap 29. Attaches a
    ///    `translation` object whose `machine` flag has to be shown as such.
    ///
    /// Both are off by default, so an uncollapsed/untranslated list behaves
    /// exactly as before.
    func intelItems(source: String? = nil,
                    q: String? = nil,
                    qAlt: String? = nil,
                    lang: String? = nil,
                    since: String? = nil,
                    limit: Int = 50,
                    cursor: String? = nil,
                    sort: IntelSort? = nil,
                    wantTotal: Bool = false,
                    collapse: Bool = false,
                    langView: String? = nil) async throws -> IntelItemsEnvelope {
        var qs: [URLQueryItem] = [URLQueryItem(name: "limit", value: String(limit))]
        if let source { qs.append(URLQueryItem(name: "source", value: source)) }
        if let q, !q.isEmpty { qs.append(URLQueryItem(name: "q", value: q)) }
        if let qAlt, !qAlt.isEmpty { qs.append(URLQueryItem(name: "qAlt", value: qAlt)) }
        if let lang { qs.append(URLQueryItem(name: "lang", value: lang)) }
        if let since { qs.append(URLQueryItem(name: "since", value: since)) }
        if let cursor { qs.append(URLQueryItem(name: "cursor", value: cursor)) }
        // Only send sort when it changes the default AND there is a query to
        // rank — a ranked sort without q is a 400, not a feed.
        if let sort, sort != .date, let q, !q.isEmpty {
            qs.append(URLQueryItem(name: "sort", value: sort.rawValue))
        }
        // The count is a second scan server-side; ask for it only when the
        // view will actually render "N of M".
        if wantTotal { qs.append(URLQueryItem(name: "total", value: "1")) }
        if collapse { qs.append(URLQueryItem(name: "collapse", value: "1")) }
        if let langView, !langView.isEmpty {
            qs.append(URLQueryItem(name: "lang_view", value: langView))
        }
        return try await get("/api/intel/items", query: qs)
    }
    // ── Vector search (core/semsearchapi.c) ───────────────────────────────
    /// GET /api/intel/semantic — hybrid (RRF of vector + full-text) or
    /// vector-only ranking over the embedding index. A 503 means the server
    /// has no usable index — not an empty result; `SemanticErrorBody.message`
    /// turns the body into the reason to show.
    func intelSemantic(q: String, mode: String = "hybrid", limit: Int = 50) async throws -> SemanticEnvelope {
        try await get("/api/intel/semantic", query: [
            URLQueryItem(name: "q", value: q),
            URLQueryItem(name: "mode", value: mode),
            URLQueryItem(name: "limit", value: String(limit)),
        ])
    }
    /// GET /api/intel/items/:uid/similar — the rows nearest this item's stored
    /// vector (no embedding call on the server). 409 `not_embedded` when the
    /// item has no vector yet. The uid is percent-encoded: uids carry `|` and
    /// `:`, which a URL string cannot hold raw.
    func similarItems(uid: String, k: Int = 20) async throws -> SemanticEnvelope {
        let enc = API.pathEscape(uid)
        return try await get("/api/intel/items/\(enc)/similar",
                             query: [URLQueryItem(name: "k", value: String(k))])
    }

    func intelItem(uid: String) async throws -> IntelItem {
        let env: IntelItemEnvelope = try await get("/api/intel/items/\(API.pathEscape(uid))")
        return env.data
    }
    /// Entities mentioned in an item (breach records + normal intel items).
    /// Empty array when the item has no extracted mentions.
    func itemEntities(uid: String) async throws -> [ItemEntity] {
        let env: ItemEntitiesEnvelope = try await get("/api/intel/items/\(API.pathEscape(uid))/entities")
        return env.data
    }
    /// Operator-gated: decrypt a breach record's leaked secret(s). Throws
    /// `.http(403, …)` for non-operators; the caller surfaces that inline.
    func revealItem(uid: String, reason: String) async throws -> RevealResult {
        try await get("/api/intel/items/\(API.pathEscape(uid))/reveal",
                      query: [URLQueryItem(name: "reason", value: reason)])
    }
    /// User-initiated trigger. The server runs the named collector and
    /// upserts items; the response carries the result count.
    ///
    /// Uses the 30-minute `longSession`: a big source legitimately runs for
    /// many minutes. If even that elapses, the SERVER is still running it
    /// (it holds the single-flight slot, so a second tap answers 409
    /// `run_in_flight`); callers report that with `runFailureMessage`, not as
    /// a failure of the source.
    ///
    /// `entity` is required by an entity pivot (`kind == "pivot"`): the server
    /// answers HTTP 422 `{"error":"needs_entity"}` without one, which
    /// `API.isNeedsEntity` recognises. It is ignored by every other source.
    func intelRunSource(_ id: String, entity: String? = nil) async throws -> IntelRunResult {
        var body: Data? = nil
        if let e = entity?.trimmingCharacters(in: .whitespacesAndNewlines), !e.isEmpty {
            body = try JSONSerialization.data(withJSONObject: ["entity": e])
        }
        return try await post("/api/intel/sources/\(API.pathEscape(id))/run",
                              body: body, longRunning: true)
    }

    /// True when a run was refused because a pivot needs an entity (HTTP 422).
    static func isNeedsEntity(_ error: Error) -> Bool {
        if case APIError.http(let code, let body) = error, code == 422 {
            return body.contains("needs_entity")
        }
        return false
    }

    /// The honest sentence for a failed run. A client-side timeout is NOT a
    /// failed run: the server keeps going.
    static func runFailureMessage(_ error: Error) -> String {
        if let u = error as? URLError, u.code == .timedOut {
            return "still running on the server (the app stopped waiting after 30 min) — check the source's runs later"
        }
        if isNeedsEntity(error) {
            return "this source is an entity pivot: enter an entity to look up"
        }
        if case APIError.http(let code, let body) = error, code == 409, body.contains("run_in_flight") {
            return "already running on the server"
        }
        if case APIError.http(let code, _) = error, code == 403 {
            return "not allowed: running a source needs the platform-operator role or workspace owner/admin (a pod: operator only)"
        }
        if case APIError.http(let code, _) = error, code == 429 {
            return "rate limited: too many runs in a minute, try again shortly"
        }
        if case APIError.http(let code, _) = error, code == 400,
           case APIError.http(_, let body) = error, body.contains("entity_not_accepted") {
            return "this source takes no entity: run it without one"
        }
        return "failed: \(error.localizedDescription)"
    }

    // ── Geocoding ──────────────────────────────────────────────────────────
    func geocode(query: String, queryAlt: String? = nil) async throws -> GeocodeResponse {
        var qs: [URLQueryItem] = [URLQueryItem(name: "q", value: query)]
        if let queryAlt, !queryAlt.isEmpty {
            qs.append(URLQueryItem(name: "qAlt", value: queryAlt))
        }
        return try await get("/api/geocode", query: qs)
    }
    func reverseGeocode(lat: Double, lon: Double) async throws -> ReverseGeocodeResponse {
        try await get("/api/geocode/reverse", query: [
            URLQueryItem(name: "lat", value: String(lat)),
            URLQueryItem(name: "lon", value: String(lon))
        ])
    }

    // ── Database ───────────────────────────────────────────────────────────
    func dbTables() async throws -> [DBTable] {
        try await get("/api/db/tables")
    }
    func dbRows(table: String, query: String, orderBy: String?, orderDir: String,
                limit: Int = 50, offset: Int = 0) async throws -> DBPage {
        var q: [URLQueryItem] = [
            URLQueryItem(name: "limit",  value: String(limit)),
            URLQueryItem(name: "offset", value: String(offset))
        ]
        if !query.isEmpty { q.append(URLQueryItem(name: "q", value: query)) }
        if let ob = orderBy {
            q.append(URLQueryItem(name: "orderBy",  value: ob))
            q.append(URLQueryItem(name: "orderDir", value: orderDir))
        }
        return try await get("/api/db/tables/\(table)", query: q)
    }
    func scheduler() async throws -> SchedulerEnvelope {
        try await get("/api/db/scheduler")
    }

    // ── Follow / Cameras / Triggers ────────────────────────────────────────
    /// Collector run history, newest first. `before` is the envelope's
    /// `next_before` for the next older page.
    func recentFollow(limit: Int = 200, before: String? = nil) async throws -> FollowEnvelope {
        var q = [URLQueryItem(name: "limit", value: String(limit))]
        if let before { q.append(URLQueryItem(name: "before", value: before)) }
        return try await get("/api/follow/recent", query: q)
    }
    func triggerCameraDiscovery() async throws {
        let url = try makeURL("/api/data/cameras/trigger")
        _ = try await request(url, method: "POST", body: Data("{}".utf8), timeout: 15)
    }

    // ── Platform API keys overlay (operator/admin only) ────────────────────
    // Server-wide default keys. The route is gated to owner|admin; surfaced
    // in Settings → Admin, not the user-facing API Keys tab.
    func apiKeys() async throws -> [ApiKeyMeta] {
        try await get("/api/keys")
    }

    func apiKeyValue(name: String) async throws -> ApiKeyValue {
        try await get("/api/keys/\(name)")
    }

    /// Pass an empty string to clear the overlay (server falls back to the
    /// .env-baked value if any).
    @discardableResult
    func apiKeySet(name: String, value: String) async throws -> ApiKeyMeta {
        let body = try JSONEncoder().encode(["value": value])
        return try await put("/api/keys/\(name)", body: body)
    }

    // ── Per-tenant API keys (BYOK) ─────────────────────────────────────────
    // The user-facing API Keys tab. Keys are encrypted per workspace; a
    // workspace with no key of its own falls back to the platform key.
    func tenantKeys() async throws -> TenantKeysEnvelope {
        try await get("/api/tenant-keys")
    }

    /// Reveals THIS workspace's own key only (never the platform value).
    func tenantKeyValue(name: String) async throws -> ApiKeyValue {
        try await get("/api/tenant-keys/\(name)")
    }

    /// Empty string clears the workspace key — collectors then fall back to
    /// the operator's platform key automatically.
    @discardableResult
    func tenantKeySet(name: String, value: String) async throws -> TenantKeyWrite {
        let body = try JSONEncoder().encode(["value": value])
        return try await put("/api/tenant-keys/\(name)", body: body)
    }

    /// Current key-edit policy + the member roster (for the owner picker).
    func keyPolicy() async throws -> KeyPolicyResponse {
        try await get("/api/tenant-keys/policy")
    }

    /// Owner-only. `memberId` required when `policy == "selected_member"`.
    @discardableResult
    func keyPolicySet(policy: String, memberId: String?) async throws -> KeyPolicyState {
        var obj: [String: String] = ["policy": policy]
        if let memberId { obj["memberId"] = memberId }
        let body = try JSONSerialization.data(withJSONObject: obj)
        return try await put("/api/tenant-keys/policy", body: body)
    }

    // ── Repair worker / self-healing maintenance (operator only) ────────────
    /// Host-wide detect→triage→repair digest over a trailing window (hours).
    func maintenanceDigest(hours: Int = 24) async throws -> MaintenanceDigest {
        try await get("/api/admin/maintenance",
                      query: [URLQueryItem(name: "hours", value: String(hours))])
    }

    /// Full pipeline for one source: recent fetch runs, anomalies (with
    /// triage), and repair attempts (with the proposed patch).
    func maintenanceSourceDetail(_ id: String) async throws -> SourcePipeline {
        try await get("/api/admin/maintenance/source/\(id)")
    }

    /// Apply a staged `verified` url_swap repair — writes the runtime override
    /// and activates it live. Returns the merged result (incl. new_url).
    @discardableResult
    func approveRepair(_ id: Int) async throws -> OkResult {
        try await post("/api/admin/repairs/\(id)/approve", timeout: 15)
    }
    /// Reject a staged repair and resolve its anomaly so the worker stops
    /// re-deriving it.
    @discardableResult
    func rejectRepair(_ id: Int) async throws -> OkResult {
        try await post("/api/admin/repairs/\(id)/reject", timeout: 15)
    }
    /// DELETE /api/admin/repairs/:id — undo an APPLIED url_swap: removes the
    /// runtime URL override approval installed and marks the repair verified
    /// again (maintenance_repair_revert, maintenanceapi.c:635; audited as
    /// `collector.repair.revert`, httpd.c ~3243-3256). 409 `not_revertable`
    /// for anything that is not a merged url_swap.
    @discardableResult
    func revertRepair(_ id: Int) async throws -> OkResult {
        let url = try makeURL("/api/admin/repairs/\(id)")
        let data = try await request(url, method: "DELETE", timeout: 15)
        do { return try JSONDecoder().decode(OkResult.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    /// GET /api/admin/maintenance/lists/:name?hours=&limit=&offset= — the
    /// next page of one of the digest's lists (needs_human, auto_fixed,
    /// awaiting_apply, awaiting_pr, auto_dismissed, quarantined,
    /// url_overrides, worst_sources). The server clamps `limit` to 200.
    func maintenanceList<Row: Decodable>(_ name: String, hours: Int, limit: Int = 100,
                                         offset: Int, of rowType: Row.Type) async throws -> OffsetPaged<Row> {
        let env: MaintenanceListEnvelope<Row> = try await get(
            "/api/admin/maintenance/lists/\(esc(name))",
            query: [URLQueryItem(name: "hours", value: String(hours)),
                    URLQueryItem(name: "limit", value: String(limit)),
                    URLQueryItem(name: "offset", value: String(offset))])
        return OffsetPaged(rows: env.rows, page: env.page)
    }

    /// GET /api/admin/maintenance/source/:id/{fetch_log,anomalies,repairs} —
    /// the rest of a per-source pipeline list.
    func maintenanceSourceList<Row: Decodable>(_ sourceId: String, list: String, limit: Int = 100,
                                               offset: Int, of rowType: Row.Type) async throws -> OffsetPaged<Row> {
        let env: MaintenanceListEnvelope<Row> = try await get(
            "/api/admin/maintenance/source/\(esc(sourceId))/\(list)",
            query: [URLQueryItem(name: "limit", value: String(limit)),
                    URLQueryItem(name: "offset", value: String(offset))])
        return OffsetPaged(rows: env.rows, page: env.page)
    }

    /// Lift a circuit-breaker quarantine so the source can be scheduled again.
    @discardableResult
    func unquarantineSource(_ id: String) async throws -> OkResult {
        try await post("/api/admin/sources/\(id)/unquarantine", timeout: 15)
    }
    /// Reset an anomaly's triage so the triage worker re-picks it next cycle.
    @discardableResult
    func requeueAnomaly(_ id: Int) async throws -> OkResult {
        try await post("/api/admin/anomalies/\(id)/requeue", timeout: 15)
    }

    // ── Breach corpus (operator only) ───────────────────────────────────────
    // The lifecycle the Breach corpus console drives: stage a record dataset by
    // URL (fetch) → parse the catalog seed without writing (preview) → commit it
    // (load) → ingest records → watch jobs. Everything here is behind
    // `opgate_check`; see `breachErrorMessage(_:)` for the two failures worth
    // naming rather than dumping the raw body.

    /// Parse the seed catalog and report what came out — writes nothing.
    func breachCatalogPreview(path: String? = nil, limit: Int = 50) async throws -> BreachCatalogPreview {
        var q = [URLQueryItem(name: "limit", value: String(limit))]
        if let path, !path.isEmpty { q.append(URLQueryItem(name: "path", value: path)) }
        return try await get("/api/admin/breach/catalog/preview", query: q)
    }

    /// Commit the catalog into `breach_meta`. `format` is "tsv" | "json" |
    /// "auto" (default). Long-running: no client timeout.
    @discardableResult
    func loadBreachCatalog(path: String? = nil, format: String? = nil) async throws -> BreachCatalogLoadResult {
        var body: [String: Any] = [:]
        if let path, !path.isEmpty { body["path"] = path }
        if let format, !format.isEmpty { body["format"] = format }
        return try await post("/api/admin/breach/catalog/load",
                              body: try JSONSerialization.data(withJSONObject: body))
    }

    /// Stage a remote record dataset into the server's breach directory. 202 +
    /// a job; poll `breachJobs()` for the outcome.
    func startBreachFetch(sourceId: String, url: String) async throws -> BreachJob {
        try await post("/api/admin/breach/fetch",
                       body: try JSONSerialization.data(withJSONObject: [
                           "source_id": sourceId, "url": url,
                       ]))
    }

    /// Ingest a staged dataset into the hashed breach index. `type` is
    /// email|username|phone|password, or "" to let the server auto-detect.
    func startBreachIngest(sourceId: String, path: String, type: String,
                           materialize: Bool, dryRun: Bool) async throws -> BreachJob {
        var body: [String: Any] = [
            "source_id": sourceId, "path": path,
            "materialize": materialize, "dry_run": dryRun,
        ]
        if !type.isEmpty { body["type"] = type }
        return try await post("/api/admin/breach/ingest",
                              body: try JSONSerialization.data(withJSONObject: body))
    }

    func breachJobs() async throws -> [BreachJob] {
        let env: BreachJobsEnvelope = try await get("/api/admin/breach/jobs")
        return env.jobs
    }

    /// `GET /api/admin/breach/jobs/:id` returns the SAME envelope as the list
    /// route — core/breach_jobs.c always wraps in `{"jobs":[…]}` and uses the id
    /// only as a filter. Decoding a bare `BreachJob` threw `keyNotFound` on
    /// every call (`BreachJob.jobId` is non-optional). Returns nil when the id
    /// matches nothing rather than inventing a 404.
    func breachJob(_ id: String) async throws -> BreachJob? {
        let env: BreachJobsEnvelope = try await get("/api/admin/breach/jobs/\(id)")
        return env.jobs.first
    }

    // ── Similarity thresholds (operator only) ──────────────────────────────
    // Every embedding cut-off the server judges a vector comparison against,
    // resolved runtime override > env var > default (core/thresholds.c). A
    // PUT applies on the server's next comparison — no restart — and is
    // written to the audit chain server-side.

    func similarityThresholds() async throws -> SimilarityThresholdsEnvelope {
        try await get("/api/admin/thresholds")
    }

    /// Set a runtime override. The server refuses a value outside the key's
    /// [min, max] with 400 rather than clamping it.
    func setSimilarityThreshold(_ key: String, value: Double) async throws -> SimilarityThreshold {
        let body = try JSONSerialization.data(withJSONObject: ["value": value])
        let env: SimilarityThresholdEnvelope = try await put(
            "/api/admin/thresholds/\(API.thresholdPathSegment(key))", body: body)
        return env.data
    }

    /// Remove the runtime override; the env var or the default takes over.
    func resetSimilarityThreshold(_ key: String) async throws -> SimilarityThreshold {
        let body = try JSONSerialization.data(withJSONObject: ["reset": true])
        let env: SimilarityThresholdEnvelope = try await put(
            "/api/admin/thresholds/\(API.thresholdPathSegment(key))", body: body)
        return env.data
    }

    // MARK: Model picker (core/modelsapi.c)

    /// Which model file each llama pod runs, and every `.gguf` on the server.
    func llmModels() async throws -> LLMModelsListing {
        try await get("/api/admin/models")
    }

    /// Choose `file` for `role` (`main` or `suggest`). 202: the pod is
    /// restarting on it; poll `llmModels()` until `switchState.state` leaves
    /// `switching`. The file name travels in the query, not the body.
    func switchLLMModel(role: String, file: String) async throws -> LLMModelsListing {
        let url = try makeURL("/api/admin/models/\(API.thresholdPathSegment(role))",
                              query: [URLQueryItem(name: "model", value: file)])
        let data = try await request(url, method: "PUT", body: Data("{}".utf8))
        do { return try JSONDecoder().decode(LLMModelsListing.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    /// Threshold keys are `[a-z_]`, but a path segment is escaped anyway.
    private static func thresholdPathSegment(_ s: String) -> String {
        s.addingPercentEncoding(withAllowedCharacters: .alphanumerics
            .union(CharacterSet(charactersIn: "-._~"))) ?? s
    }

    /// The thresholds routes' refusals, named: 400 carries the server's own
    /// range message, 403 is the operator allowlist.
    static func thresholdErrorMessage(_ error: Error) -> String {
        guard case let APIError.http(code, body) = error else {
            return error.localizedDescription
        }
        struct Body: Decodable { let error: String?; let detail: String? }
        let parsed = body.data(using: .utf8)
            .flatMap { try? JSONDecoder().decode(Body.self, from: $0) }
        switch code {
        case 403 where body.contains("not configured"):
            return "Operator access is not configured on the server (set PLATFORM_OPERATOR_IDS to operator user ids)."
        case 403: return "Platform operator access required."
        case 404: return "The server does not know this threshold (\(parsed?.detail ?? "unknown key"))."
        default:  return parsed?.detail ?? parsed?.error ?? (body.isEmpty ? "HTTP \(code)" : body)
        }
    }

    /// Operator-surface errors worth naming. A 409 is the server's one-job-at-a-
    /// time guard, not a failure; a 403 here almost always means
    /// PLATFORM_OPERATOR_IDS (user ids) is unset, which fails closed for everyone and is
    /// otherwise a baffling thing to hit while signed in as the operator.
    static func breachErrorMessage(_ error: Error) -> String {
        guard case let APIError.http(code, body) = error else {
            return error.localizedDescription
        }
        switch code {
        case 409: return "A breach job is already running — wait for it to finish."
        case 403 where body.contains("not configured"):
            return "Operator access is not configured on the server (set PLATFORM_OPERATOR_IDS to operator user ids)."
        case 403: return "Platform operator access required."
        default:  return body.isEmpty ? "HTTP \(code)" : body
        }
    }

    // ── Alerts ─────────────────────────────────────────────────────────────
    func alertsList() async throws -> [AlertRule] {
        let env: AlertRulesEnvelope = try await get("/api/alerts")
        return env.data
    }
    func alertCreate(_ rule: AlertRule) async throws -> AlertRule {
        let body = try JSONEncoder().encode(rule)
        let env: AlertRuleEnvelope = try await post("/api/alerts", body: body, timeout: API.userDefaultTimeout)
        return env.data
    }
    /// PATCH /api/alerts/:id.
    ///
    /// The server merges at the TOP LEVEL only (`core/alertsapi.c`, the
    /// `is_patch` branch): every key present in the body replaces the stored
    /// value wholesale, and every key absent keeps it. It then re-runs
    /// `validate_rule` on the merged object, which demands a real ≥16-character
    /// `secret` on every webhook channel in whatever array it ends up with —
    /// there is NO per-channel secret merge. Reads mask stored secrets as
    /// "••••" (12 bytes), so echoing the rule straight back is an unconditional
    /// 400 for any rule with a webhook channel.
    ///
    /// `omittingChannels` drops the `channels` key entirely, which is the only
    /// way to keep a stored webhook secret. Pass it whenever the caller did not
    /// intend to change the channel list (enable/disable toggle, renaming a
    /// rule whose channels were left untouched).
    func alertUpdate(_ rule: AlertRule,
                     omittingChannels: Bool = false) async throws -> AlertRule {
        var body = try JSONEncoder().encode(rule)
        if omittingChannels,
           var obj = try JSONSerialization.jsonObject(with: body) as? [String: Any] {
            obj.removeValue(forKey: "channels")
            body = try JSONSerialization.data(withJSONObject: obj)
        }
        let env: AlertRuleEnvelope = try await patch("/api/alerts/\(rule.id)", body: body)
        return env.data
    }
    func alertDelete(_ id: String) async throws {
        try await delete("/api/alerts/\(id)")
    }
    func alertMute(_ id: String, durationSec: Int?) async throws {
        let body = try JSONSerialization.data(
            withJSONObject: ["duration_sec": durationSec as Any? ?? "forever"]
        )
        let _: [String: Bool] = try await post("/api/alerts/\(id)/mute", body: body, timeout: 10)
    }
    func alertUnmute(_ id: String) async throws {
        let _: [String: Bool] = try await post("/api/alerts/\(id)/unmute", timeout: 10)
    }
    /// Test-fire a rule through its real channels.
    ///
    /// This used to decode `[String: Bool]` back when the server replied a
    /// bare `{"ok":true,"fired":true}` stub. The endpoint now actually
    /// delivers, and reports a per-channel outcome — so the old decode would
    /// throw on a *successful* test. Returns the outcome so the UI can say
    /// which channel failed instead of just "something went wrong".
    @discardableResult
    func alertTest(_ id: String) async throws -> AlertTestResult {
        try await post("/api/alerts/\(id)/test", timeout: 20)
    }
    func alertEvents(_ id: String, limit: Int = 100) async throws -> [AlertEvent] {
        let env: AlertEventsEnvelope = try await get(
            "/api/alerts/\(id)/events",
            query: [URLQueryItem(name: "limit", value: String(limit))]
        )
        return env.data
    }

    // ── Workspace members & invites ────────────────────────────────────────
    func membersList() async throws -> WorkspaceMembersResponse {
        try await get("/api/members")
    }
    /// Invite by email. Server adds the membership immediately if the user
    /// already exists, otherwise queues a pending invite claimed on first
    /// sign-in. Returns the raw status string ("invited" / "added" /
    /// "already_member").
    @discardableResult
    func memberInvite(email: String, role: String) async throws -> String {
        let body = try JSONSerialization.data(withJSONObject: ["email": email, "role": role])
        let r: MemberActionResponse = try await post("/api/members/invite", body: body, timeout: API.userDefaultTimeout)
        // The server's word, never a client-side "ok": a 2xx that names no
        // status is reported as exactly that.
        return r.status ?? "status not stated by the server"
    }
    func memberSetRole(userId: String, role: String) async throws {
        let body = try JSONSerialization.data(withJSONObject: ["role": role])
        let _: MemberActionResponse = try await patch("/api/members/\(userId)/role", body: body)
    }
    func memberRemove(userId: String) async throws {
        try await delete("/api/members/\(userId)")
    }
    func inviteRevoke(id: String) async throws {
        try await delete("/api/members/invite/\(id)")
    }

    // ── OSINT search + entity graph ────────────────────────────────────────
    /// `review: true` opts the run into the entity review between rounds
    /// (core/progress.h); off, the body is exactly what it always was.
    func searchAnalyze(_ query: String, review: Bool = false) async throws -> SearchStartResponse {
        var obj: [String: Any] = ["query": query]
        if review { obj["review"] = true }
        let body = try JSONSerialization.data(withJSONObject: obj)
        return try await post("/api/search/analyze", body: body, timeout: 20)
    }
    /// Answer a run paused for entity review: action continue | finish |
    /// cancel; `keep` (continue only) narrows the round to those entities.
    func searchReview(_ id: String, action: String, keep: [ReviewEntity]? = nil) async throws -> ReviewResponse {
        var obj: [String: Any] = ["action": action]
        if let keep { obj["entities"] = keep.map { ["value": $0.value, "type": $0.type] } }
        let body = try JSONSerialization.data(withJSONObject: obj)
        return try await post("/api/search/\(id)/review", body: body, timeout: 20)
    }
    /// `cheap` is true when the server answered by retrieval, so the caller
    /// may ask again sooner; an LLM-generated answer is not cheap.
    func searchSuggest(_ q: String) async throws -> (suggestions: [String], cheap: Bool) {
        let env: SuggestEnvelope = try await get(
            "/api/search/suggest", query: [URLQueryItem(name: "q", value: q)])
        return (env.suggestions, env.meta?.retrieval != nil)
    }
    /// The same request as `searchSuggest`, with the whole envelope: the
    /// suggestion card labels each row with its `items[].source`.
    func searchSuggestEnvelope(_ q: String) async throws -> SuggestEnvelope {
        try await get("/api/search/suggest", query: [URLQueryItem(name: "q", value: q)])
    }
    /// The same route with `expand=1`, which also asks the suggest LLM for
    /// extra ideas (items with source "llm", after the retrieved ones). Slow
    /// and paid: send it once per query on an explicit action or a long
    /// typing pause, never per keystroke. Cancelling the calling Task
    /// cancels the request.
    func searchSuggestExpanded(_ q: String) async throws -> SuggestEnvelope {
        try await get("/api/search/suggest", query: [
            URLQueryItem(name: "q", value: q), URLQueryItem(name: "expand", value: "1"),
        ])
    }
    func searchResults(_ id: String) async throws -> SearchSnapshot {
        try await get("/api/search/results/\(id)")
    }
    func entitySearch(_ q: String, type: String? = nil, limit: Int = 30) async throws -> [EntityHit] {
        var qi = [URLQueryItem(name: "q", value: q), URLQueryItem(name: "limit", value: String(limit))]
        if let type { qi.append(URLQueryItem(name: "type", value: type)) }
        let env: EntitySearchEnvelope = try await get("/api/entities/search", query: qi)
        return env.results
    }
    /// As `entitySearch`, with the envelope: `matchedAnyWord` says the server
    /// fell back to matching any word of the query.
    func entitySearchEnvelope(_ q: String, type: String? = nil, limit: Int = 30) async throws -> EntitySearchEnvelope {
        var qi = [URLQueryItem(name: "q", value: q), URLQueryItem(name: "limit", value: String(limit))]
        if let type { qi.append(URLQueryItem(name: "type", value: type)) }
        return try await get("/api/entities/search", query: qi)
    }
    func entity(_ type: String, _ id: String) async throws -> EntityProfile {
        // Escaped like every other entity route (API+Roadmap `esc`): an id
        // holding `/` or `?` used to request a different path.
        try await get("/api/entities/\(API.pathEscape(type))/\(API.pathEscape(id))")
    }
    func entityMentions(_ type: String, _ id: String, limit: Int = 50) async throws -> [EntityMention] {
        let env: MentionsEnvelope = try await get(
            "/api/entities/\(API.pathEscape(type))/\(API.pathEscape(id))/mentions",
            query: [URLQueryItem(name: "limit", value: String(limit))])
        return env.mentions
    }

    /// SSE URL + auth headers for the progress stream (consumed by SearchSSE
    /// via URLSession.bytes — which, unlike a browser EventSource, CAN send
    /// the bearer header; the route is also pre-auth so either works).
    ///
    /// Returns nil when `baseURL` — which the user types into Settings — is not
    /// a parseable URL. This used to force-unwrap, so a typo'd backend URL
    /// crashed the app the moment a search was started.
    ///
    /// `streamKey` is the start response's `stream_key`. The server
    /// (core/httpd.c ~2245-2262) checks ownership by the caller's tenant when a
    /// valid bearer arrives, else by `?key=`; without either the stream answers
    /// `event: error {"error":"not_found"}` — so a run whose bearer expired
    /// mid-stream still opens with the key.
    func searchStreamRequest(_ requestId: String, streamKey: String? = nil) -> URLRequest? {
        let base = baseURL.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        guard var comps = URLComponents(string: base + "/api/search/stream/\(esc(requestId))") else {
            return nil
        }
        if let streamKey, !streamKey.isEmpty {
            comps.queryItems = [URLQueryItem(name: "key", value: streamKey)]
        }
        guard let url = comps.url else { return nil }
        var req = URLRequest(url: url)
        req.timeoutInterval = 600
        req.setValue("text/event-stream", forHTTPHeaderField: "Accept")
        // The same credential-origin guard `send()` applies: never put the
        // bearer or tenant id on a plain-http request to a public host.
        if API.mayCarryCredentials(url) {
            if let token = AuthTokenBox.shared.accessToken, !token.isEmpty {
                req.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
            }
            if let tid = AuthTokenBox.shared.tenantId, !tid.isEmpty {
                req.setValue(tid, forHTTPHeaderField: "X-Tenant-Id")
            }
        }
        return req
    }
}
