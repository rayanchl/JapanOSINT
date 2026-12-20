import Foundation

// ─────────────────────────────────────────────────────────────────────────────
// Client for the roadmap backends. An extension in its own file so this large
// addition never collides with concurrent edits to API.swift — the only change
// there was widening the five request helpers from `private` to internal so an
// extension outside that file can reach them.
//
// Two endpoints deliberately return `Data` rather than a decoded type: report
// and export are streamed, chunked, non-JSON responses (Markdown/HTML, CSV,
// GeoJSON), and pretending otherwise would mean buffering and re-encoding a
// document the user is about to hand to a share sheet.
// ─────────────────────────────────────────────────────────────────────────────

extension API {

    private func enc(_ v: Any) throws -> Data {
        try JSONSerialization.data(withJSONObject: v)
    }

    // ── Item 14: cases ─────────────────────────────────────────────────────

    func cases(status: String? = nil, limit: Int = 50,
               cursor: String? = nil) async throws -> CasesEnvelope {
        var q = [URLQueryItem(name: "limit", value: String(limit))]
        if let status { q.append(URLQueryItem(name: "status", value: status)) }
        if let cursor { q.append(URLQueryItem(name: "cursor", value: cursor)) }
        return try await get("/api/cases", query: q)
    }

    func caseCreate(name: String, summary: String? = nil,
                    priority: Int = 0) async throws -> CaseDetail {
        var body: [String: Any] = ["name": name, "priority": priority]
        if let summary { body["summary"] = summary }
        let env: CaseEnvelope = try await post("/api/cases", body: try enc(body),
                                               timeout: 20)
        return env.data
    }

    func caseDetail(_ id: String) async throws -> CaseDetail {
        let env: CaseEnvelope = try await get("/api/cases/\(esc(id))")
        return env.data
    }

    func caseUpdate(_ id: String, fields: [String: Any]) async throws -> CaseDetail {
        let env: CaseEnvelope = try await patch("/api/cases/\(esc(id))",
                                                body: try enc(fields))
        return env.data
    }

    func caseDelete(_ id: String) async throws {
        try await delete("/api/cases/\(esc(id))")
    }

    func caseItems(_ id: String, refType: String? = nil, limit: Int = 100,
                   cursor: String? = nil) async throws -> CaseItemsEnvelope {
        var q = [URLQueryItem(name: "limit", value: String(limit))]
        if let refType { q.append(URLQueryItem(name: "ref_type", value: refType)) }
        if let cursor { q.append(URLQueryItem(name: "cursor", value: cursor)) }
        return try await get("/api/cases/\(esc(id))/items", query: q)
    }

    /// Pin something into a case. `snapshot` is optional — the server
    /// synthesizes a display copy when it is omitted, which is the normal path.
    @discardableResult
    func casePin(_ id: String, refType: String, refId: String,
                 label: String? = nil) async throws -> CaseItemRef? {
        var body: [String: Any] = ["ref_type": refType, "ref_id": refId]
        if let label { body["label"] = label }
        struct One: Decodable { let data: CaseItemRef? }
        let env: One = try await post("/api/cases/\(esc(id))/items",
                                      body: try enc(body), timeout: 20)
        return env.data
    }

    func caseUnpin(_ id: String, refType: String, refId: String) async throws {
        let url = try makeURL("/api/cases/\(esc(id))/items", query: [
            URLQueryItem(name: "ref_type", value: refType),
            URLQueryItem(name: "ref_id", value: refId)
        ])
        _ = try await request(url, method: "DELETE")
    }

    func caseActivity(_ id: String, limit: Int = 100,
                      cursor: String? = nil) async throws -> CaseActivityEnvelope {
        var q = [URLQueryItem(name: "limit", value: String(limit))]
        if let cursor { q.append(URLQueryItem(name: "cursor", value: cursor)) }
        return try await get("/api/cases/\(esc(id))/activity", query: q)
    }

    func caseComment(_ id: String, body text: String,
                     mentions: [String] = []) async throws {
        struct Ignored: Decodable {}
        let _: Ignored = try await post("/api/cases/\(esc(id))/activity",
            body: try enc(["body": text, "mentions": mentions]), timeout: 20)
    }

    func caseMembers(_ id: String) async throws -> [CaseMemberRef] {
        let env: CaseMembersEnvelope = try await get("/api/cases/\(esc(id))/members")
        return env.data
    }

    /// Replace the roster. Server-side this is analyst+ OR case lead — a case
    /// `viewer` who could rewrite the roster could promote themselves.
    @discardableResult
    func caseMembersSet(_ id: String,
                        members: [[String: Any]]) async throws -> [CaseMemberRef] {
        let env: CaseMembersEnvelope = try await put("/api/cases/\(esc(id))/members",
                                                     body: try enc(["members": members]))
        return env.data
    }

    // ── Item 16: report (streamed, non-JSON) ───────────────────────────────

    /// Returns the raw document bytes. `format` is "md" or "html" — PDF is
    /// deliberately not a server format; render the HTML on-device instead.
    func caseReport(_ id: String, format: String = "md",
                    sections: [String]? = nil) async throws -> Data {
        var body: [String: Any] = ["format": format]
        if let sections { body["sections"] = sections }
        let url = try makeURL("/api/cases/\(esc(id))/report")
        return try await request(url, method: "POST",
                                 body: try enc(body), timeout: 120)
    }

    // ── Item 7: export (streamed, non-JSON) ────────────────────────────────

    func exportRows(kind: String, format: String,
                    query: [URLQueryItem] = []) async throws -> Data {
        var q = query
        q.append(URLQueryItem(name: "format", value: format))
        let url = try makeURL("/api/export/\(esc(kind))", query: q)
        return try await request(url, timeout: 180)
    }

    // ── Item 15: annotations ───────────────────────────────────────────────

    /// Notes for one reference. `includeDeleted` asks the server for
    /// tombstones too (analyst+ only, silently downgraded for viewers) —
    /// without it, notes deleted in an earlier session simply do not come
    /// back, so the audit trail looks complete when it isn't.
    func annotations(refType: String, refId: String, caseId: String? = nil,
                     limit: Int = 100,
                     includeDeleted: Bool = true) async throws -> [Annotation] {
        var q = [URLQueryItem(name: "ref_type", value: refType),
                 URLQueryItem(name: "ref_id", value: refId),
                 URLQueryItem(name: "limit", value: String(limit))]
        if let caseId { q.append(URLQueryItem(name: "case_id", value: caseId)) }
        if includeDeleted { q.append(URLQueryItem(name: "include_deleted", value: "1")) }
        let env: AnnotationsEnvelope = try await get("/api/annotations", query: q)
        return env.data
    }

    /// Every note in a case, in one request. The server honours `case_id`
    /// without a ref pair; the per-ref call above would otherwise force one
    /// request per pinned finding.
    func caseAnnotations(caseId: String, limit: Int = 200,
                         includeDeleted: Bool = true) async throws -> [Annotation] {
        var q = [URLQueryItem(name: "case_id", value: caseId),
                 URLQueryItem(name: "limit", value: String(limit))]
        if includeDeleted { q.append(URLQueryItem(name: "include_deleted", value: "1")) }
        let env: AnnotationsEnvelope = try await get("/api/annotations", query: q)
        return env.data
    }

    @discardableResult
    func annotationCreate(refType: String, refId: String, bodyMd: String,
                          caseId: String? = nil) async throws -> Annotation {
        var body: [String: Any] = ["ref_type": refType, "ref_id": refId,
                                   "body_md": bodyMd]
        if let caseId { body["case_id"] = caseId }
        let env: AnnotationEnvelope = try await post("/api/annotations",
                                                     body: try enc(body), timeout: 20)
        return env.data
    }

    @discardableResult
    func annotationUpdate(_ id: String, bodyMd: String) async throws -> Annotation {
        let env: AnnotationEnvelope = try await patch("/api/annotations/\(esc(id))",
            body: try enc(["body_md": bodyMd]))
        return env.data
    }

    /// Soft delete — returns the tombstone, which the UI renders rather than
    /// hiding. A note that vanished silently would undermine the audit trail.
    @discardableResult
    func annotationDelete(_ id: String) async throws -> Annotation {
        let url = try makeURL("/api/annotations/\(esc(id))")
        let data = try await request(url, method: "DELETE")
        return try JSONDecoder().decode(AnnotationEnvelope.self, from: data).data
    }

    // ── Item 18: timeline ──────────────────────────────────────────────────

    func timeline(since: String? = nil, until: String? = nil,
                  bucket: String = "day", source: String? = nil,
                  caseId: String? = nil, bbox: String? = nil,
                  limit: Int = 100, cursor: String? = nil) async throws -> TimelineEnvelope {
        var q = [URLQueryItem(name: "bucket", value: bucket),
                 URLQueryItem(name: "limit", value: String(limit))]
        if let since { q.append(URLQueryItem(name: "since", value: since)) }
        if let until { q.append(URLQueryItem(name: "until", value: until)) }
        if let source { q.append(URLQueryItem(name: "source", value: source)) }
        if let caseId { q.append(URLQueryItem(name: "case_id", value: caseId)) }
        if let bbox { q.append(URLQueryItem(name: "bbox", value: bbox)) }
        if let cursor { q.append(URLQueryItem(name: "cursor", value: cursor)) }
        return try await get("/api/timeline", query: q)
    }

    // ── Item 11: alert inbox ───────────────────────────────────────────────

    /// Returns the rows AND how many exist server-side, so the inbox can say
    /// "showing 200 of 700" instead of presenting a capped page as the whole.
    /// `total` is nil when the server could not count (it sends null rather
    /// than a plausible 0) or when talking to a pre-envelope server.
    func alertInbox(unreadOnly: Bool = false,
                    limit: Int = 100) async throws -> (events: [AlertInboxEvent], total: Int?) {
        var q = [URLQueryItem(name: "limit", value: String(limit))]
        if unreadOnly { q.append(URLQueryItem(name: "unread", value: "1")) }
        let env: AlertInboxEnvelope = try await get("/api/alert-events", query: q)
        return (env.data, env.page?.total)
    }

    func alertUnreadCount() async throws -> Int {
        let c: UnreadCount = try await get("/api/alert-events/unread-count")
        return c.unread
    }

    func alertMarkRead(_ eventId: String) async throws {
        struct Ignored: Decodable {}
        let _: Ignored = try await post("/api/alert-events/\(esc(eventId))/read",
                                        timeout: 10)
    }

    func alertMarkAllRead() async throws {
        struct Ignored: Decodable {}
        let _: Ignored = try await post("/api/alert-events/read-all", timeout: 15)
    }

    // ── Item 10: rule preview ──────────────────────────────────────────────

    func alertPreview(predicate: [String: Any],
                      since: String? = nil) async throws -> AlertPreviewResult {
        var body: [String: Any] = ["predicate": predicate]
        if let since { body["since"] = since }
        return try await post("/api/alerts/preview", body: try enc(body), timeout: 30)
    }

    // ── Item 9: areas of interest ──────────────────────────────────────────

    func aois() async throws -> [AreaOfInterest] {
        let env: AOIEnvelope = try await get("/api/aoi")
        return env.data
    }

    @discardableResult
    func aoiCreate(name: String, kind: String, geometry: Any) async throws -> AreaOfInterest {
        let env: AOIOneEnvelope = try await post("/api/aoi",
            body: try enc(["name": name, "kind": kind, "geometry": geometry]),
            timeout: 20)
        return env.data
    }

    /// `PATCH /api/aoi/:id`. The server MERGES: any field left out keeps its
    /// stored value, and the merged document is re-validated as a whole (so a
    /// kind change re-checks the geometry it now claims to be). Passing only
    /// `name` therefore renames without touching the shape — which is what
    /// makes `AOIDrawOverlay`'s "saved areas … stay editable" true.
    @discardableResult
    func aoiUpdate(_ id: String, name: String? = nil, kind: String? = nil,
                   geometry: Any? = nil) async throws -> AreaOfInterest {
        var body: [String: Any] = [:]
        if let name { body["name"] = name }
        if let kind { body["kind"] = kind }
        if let geometry { body["geometry"] = geometry }
        let env: AOIOneEnvelope = try await patch("/api/aoi/\(esc(id))",
                                                  body: try enc(body))
        return env.data
    }

    func aoiDelete(_ id: String) async throws {
        try await delete("/api/aoi/\(esc(id))")
    }

    // ── Item 21: watchlists ────────────────────────────────────────────────

    func watchlists() async throws -> [Watchlist] {
        let env: WatchlistsEnvelope = try await get("/api/watchlists")
        return env.data
    }

    /// entity_ids must be non-empty — an empty watchlist is one that can never
    /// fire, which the server rejects rather than silently accepting.
    @discardableResult
    func watchlistCreate(name: String, entityIds: [String]) async throws -> Watchlist {
        struct One: Decodable { let data: Watchlist }
        let env: One = try await post("/api/watchlists",
            body: try enc(["name": name, "entity_ids": entityIds]), timeout: 20)
        return env.data
    }

    /// `PATCH /api/watchlists/:id` — rename, re-point at a different entity
    /// set, or enable/disable the rule behind it. Merging server-side: omit
    /// `entityIds` and the stored list stands. An EMPTY list is refused rather
    /// than accepted, because a watchlist with no entity term is not a narrower
    /// watchlist, it is a firehose.
    @discardableResult
    func watchlistUpdate(_ id: String, name: String? = nil,
                         entityIds: [String]? = nil,
                         enabled: Bool? = nil) async throws -> Watchlist {
        var body: [String: Any] = [:]
        if let name { body["name"] = name }
        if let entityIds { body["entity_ids"] = entityIds }
        if let enabled { body["enabled"] = enabled }
        struct One: Decodable { let data: Watchlist }
        let env: One = try await patch("/api/watchlists/\(esc(id))",
                                        body: try enc(body))
        return env.data
    }

    func watchlistDelete(_ id: String) async throws {
        try await delete("/api/watchlists/\(esc(id))")
    }

    // ── Item 23: entity breach exposure ────────────────────────────────────

    func entityBreaches(type: String, id: String,
                        limit: Int = 50) async throws -> EntityBreachesEnvelope {
        try await get("/api/entities/\(esc(type))/\(esc(id))/breaches",
                      query: [URLQueryItem(name: "limit", value: String(limit))])
    }

    // ── Item 19: entity graph ──────────────────────────────────────────────

    /// GET /api/entities/:type/:id/graph — the one client for this route.
    /// (API.swift used to carry a second, unused `entityGraph(_:_:depth:)`
    /// decoding a poorer shape with no `meta`; it was removed 2026-11-07.)
    func entityEgoGraph(type: String, id: String, depth: Int = 1,
                        relTypes: [String]? = nil, excludeHubs: Int? = nil,
                        maxNodes: Int? = nil) async throws -> EntityEgoGraph {
        var q = [URLQueryItem(name: "depth", value: String(depth))]
        if let relTypes, !relTypes.isEmpty {
            q.append(URLQueryItem(name: "rel_types", value: relTypes.joined(separator: ",")))
        }
        if let excludeHubs { q.append(URLQueryItem(name: "exclude_hubs", value: String(excludeHubs))) }
        if let maxNodes { q.append(URLQueryItem(name: "max_nodes", value: String(maxNodes))) }
        return try await get("/api/entities/\(esc(type))/\(esc(id))/graph", query: q)
    }

    // ── Item 24: breach monitors ───────────────────────────────────────────

    func breachMonitors() async throws -> [BreachMonitor] {
        let env: BreachMonitorsEnvelope = try await get("/api/breach-monitors")
        return env.data
    }

    /// The plaintext identifier is sent once and never stored server-side —
    /// only its SHA-1 is kept, and nothing echoes it back.
    @discardableResult
    func breachMonitorCreate(kind: String, value: String,
                             label: String? = nil) async throws -> BreachMonitor {
        var body: [String: Any] = ["kind": kind, "value": value]
        if let label { body["label"] = label }
        struct One: Decodable { let data: BreachMonitor }
        let env: One = try await post("/api/breach-monitors",
                                      body: try enc(body), timeout: 30)
        return env.data
    }

    func breachMonitorDelete(_ id: String) async throws {
        try await delete("/api/breach-monitors/\(esc(id))")
    }

    func breachMonitorHits(_ id: String) async throws -> [BreachMonitorHit] {
        let env: BreachMonitorHitsEnvelope =
            try await get("/api/breach-monitors/\(esc(id))/hits")
        return env.data
    }

    // ── Item 38: saved searches, history, permalinks ───────────────────────

    /// One page of the workspace's saved searches (pinned first, then newest).
    /// The server clamps `limit` to 1…200 and defaults it to 50; read
    /// `page.total` / `page.has_more` rather than assuming one page is all.
    func savedSearches(kind: String? = nil, limit: Int = 50,
                       offset: Int = 0) async throws -> OffsetPaged<SavedSearch> {
        var q: [URLQueryItem] = [URLQueryItem(name: "limit", value: String(limit)),
                                 URLQueryItem(name: "offset", value: String(offset))]
        if let kind { q.append(URLQueryItem(name: "kind", value: kind)) }
        let env: SavedSearchesEnvelope = try await get("/api/saved-searches", query: q)
        return OffsetPaged(rows: env.data, page: env.page)
    }

    @discardableResult
    func savedSearchCreate(name: String, kind: String,
                           params: [String: Any]) async throws -> SavedSearch {
        let env: SavedSearchEnvelope = try await post("/api/saved-searches",
            body: try enc(["name": name, "kind": kind, "params": params]), timeout: 20)
        return env.data
    }

    func savedSearchDelete(_ id: String) async throws {
        try await delete("/api/saved-searches/\(esc(id))")
    }

    func savedSearchRun(_ id: String) async throws {
        struct Ignored: Decodable {}
        let _: Ignored = try await post("/api/saved-searches/\(esc(id))/run", timeout: 20)
    }

    /// Convert a saved intel search into an alert rule. Only `kind == "intel"`
    /// maps cleanly; the server returns a clear 400 for other kinds rather than
    /// producing a rule that matches nothing.
    func savedSearchToAlert(_ id: String, channels: [[String: Any]]) async throws {
        struct Ignored: Decodable {}
        let _: Ignored = try await post("/api/saved-searches/\(esc(id))/to-alert",
            body: try enc(["channels": channels]), timeout: 20)
    }

    /// One page of the workspace's search history, newest first. Same paging
    /// contract as `savedSearches`.
    func searchHistory(limit: Int = 50, offset: Int = 0) async throws -> OffsetPaged<SearchHistoryEntry> {
        let env: SearchHistoryEnvelope = try await get("/api/search-history",
            query: [URLQueryItem(name: "limit", value: String(limit)),
                    URLQueryItem(name: "offset", value: String(offset))])
        return OffsetPaged(rows: env.data, page: env.page)
    }

    func searchHistoryClear() async throws {
        try await delete("/api/search-history")
    }

    /// Record a search the user COMMITTED (pressed Search, opened a result,
    /// ran a query) in the workspace's history — every ad-hoc search is
    /// recorded since 2026-10-09, never a keystroke. The server folds the same
    /// search by the same person inside 10 minutes into one row. Best-effort:
    /// a failed write never surfaces, because it must not break the search.
    func recordSearch(kind: String, params: [String: String], resultCount: Int? = nil) async {
        struct Ignored: Decodable {}
        var p: [String: String] = [:]
        for (k, v) in params where !v.trimmingCharacters(in: .whitespaces).isEmpty { p[k] = v }
        guard !p.isEmpty else { return }
        var body: [String: Any] = ["kind": kind, "params": p]
        if let n = resultCount, n >= 0 { body["result_count"] = n }
        // Fire-and-forget, but not silent: a history write that fails is
        // logged (the user sees no banner, by design, but the failure is not
        // swallowed into nothing).
        do {
            let data = try enc(body)
            let _: Ignored = try await post("/api/search-history", body: data, timeout: 10)
        } catch {
            print("[search-history] not recorded (\(kind)): \(error.localizedDescription)")
        }
    }

    func permalinkMint(_ state: [String: Any]) async throws -> String {
        let env: PermalinkTokenEnvelope = try await post("/api/permalink",
                                                         body: try enc(state), timeout: 15)
        return env.data.token
    }

    func permalinkResolve(_ token: String) async throws -> [String: AnyCodable] {
        let s: PermalinkState = try await get("/api/permalink/\(esc(token))")
        return s.data
    }

    // ── Item 17: evidence ──────────────────────────────────────────────────

    /// One page of an item's custody records. evidence.c defaults `limit` to
    /// 50 and clamps it to 200; an item re-captured more often than that has
    /// more pages, which `page.total` / `page.has_more` report.
    func evidence(forItem uid: String, limit: Int = 50,
                  offset: Int = 0) async throws -> OffsetPaged<EvidenceRecord> {
        let env: EvidenceEnvelope = try await get("/api/intel/items/\(esc(uid))/evidence",
            query: [URLQueryItem(name: "limit", value: String(limit)),
                    URLQueryItem(name: "offset", value: String(offset))])
        return OffsetPaged(rows: env.data, page: env.page)
    }

    /// Operator-gated. Returns raw captured bytes — untrusted third-party
    /// content, so never render it as markup.
    func evidenceRaw(_ id: String) async throws -> Data {
        let url = try makeURL("/api/evidence/\(esc(id))/raw")
        return try await request(url, timeout: 60)
    }

    func evidenceVerify() async throws -> EvidenceVerifyResult {
        try await get("/api/evidence/verify")
    }

    // ── Item 27: media assets ──────────────────────────────────────────────

    /// EXIF / pHash / OCR results for an item's images. `GET
    /// /api/intel/items/:uid/media` (media_list_for_item in core/media.h).
    func mediaAssets(forItem uid: String, limit: Int = 50) async throws -> [MediaAsset] {
        let env: MediaAssetsEnvelope = try await get(
            "/api/intel/items/\(esc(uid))/media",
            query: [URLQueryItem(name: "limit", value: String(limit))])
        return env.data
    }

    /// Update a saved search in place (rename / re-pin). The list endpoint
    /// exposes create/delete/run/to-alert; this fills the gap the UI needs.
    @discardableResult
    func savedSearchUpdate(_ id: String, fields: [String: Any]) async throws -> SavedSearch {
        let env: SavedSearchEnvelope = try await patch("/api/saved-searches/\(esc(id))",
                                                       body: try enc(fields))
        return env.data
    }

    // ── Item 28: camera stills ─────────────────────────────────────────────

    /// `cameraId` is an intel uid (every view of the record), a view target
    /// "<uid>#view=<suffix>", or a bare camera_uid. `esc` percent-encodes the
    /// '#' and '/' so the whole id reaches the server as one path segment.
    func cameraStills(_ cameraId: String,
                      limit: Int = 50,
                      cursor: String? = nil) async throws -> CameraStillsEnvelope {
        var q = [URLQueryItem(name: "limit", value: String(limit))]
        if let cursor { q.append(URLQueryItem(name: "cursor", value: cursor)) }
        return try await get("/api/cameras/\(esc(cameraId))/stills", query: q)
    }

    func cameraStillRaw(_ stillId: String) async throws -> Data {
        let url = try makeURL("/api/camera-stills/\(esc(stillId))/raw")
        return try await request(url, timeout: 60)
    }

    // ── Camera visual search (native/core/visualsearchapi.h) ───────────────

    /// Cameras by what their frames SHOW. A 503 carries the server's reason
    /// (no vision sidecar, index not built, a refused model change).
    func cameraVisualSearch(_ q: String, k: Int = 12) async throws -> VisualSearchEnvelope {
        try await get("/api/cameras/visual-search",
                      query: [URLQueryItem(name: "q", value: q),
                              URLQueryItem(name: "k", value: String(k))])
    }

    /// Image→image: cameras whose frames look like this still. The server
    /// uses the still's stored vector; its own camera is left out.
    func cameraVisualSearchSimilar(toStill stillId: String,
                                   k: Int = 12) async throws -> VisualSearchEnvelope {
        try await post("/api/cameras/visual-search/by-image",
                       body: try enc(["still_id": stillId, "k": k]),
                       timeout: API.userDefaultTimeout)
    }

    // ── Roadmap 17 / 28: the capture opt-ins ───────────────────────────────
    //
    // `sources.capture_evidence` and `intel_items.capture_stills` both default
    // to 0 and both capture hooks fail closed, so with no client method the two
    // features were permanently off: the evidence VIEWER was wired and could
    // only ever render an empty chain of custody. Both routes are operator-
    // gated and audited server-side (httpd.c's opgate block) — the switch here
    // adds no authority, it just makes the existing one reachable.

    /// `POST` (on) / `DELETE` (off) `/api/admin/sources/:id/capture-evidence`.
    /// Turning this on starts writing third-party content to the server's disk.
    @discardableResult
    func setSourceCaptureEvidence(_ sourceId: String,
                                  enabled: Bool) async throws -> Bool {
        struct Reply: Decodable { let ok: Bool?; let capture_evidence: Bool? }
        let url = try makeURL("/api/admin/sources/\(esc(sourceId))/capture-evidence")
        let data = try await request(url, method: enabled ? "POST" : "DELETE",
                                     timeout: 20)
        // The server's stated state, never the requested one: a reply that
        // does not say is an error, not an assumed success.
        let r: Reply
        do { r = try JSONDecoder().decode(Reply.self, from: data) }
        catch { throw APIError.decoding(error) }
        guard let on = r.capture_evidence else {
            throw APIError.http(200, "reply did not state capture_evidence")
        }
        return on
    }

    /// `POST` (on) / `DELETE` (off) `/api/admin/cameras/:uid/capture-stills`.
    /// The reply's `note` is load-bearing: frames are only PRESERVED when the
    /// `camera-stills` source is itself opted into evidence capture, so the
    /// caller must show it rather than report a bare success.
    @discardableResult
    func setCameraCaptureStills(_ cameraUID: String,
                                enabled: Bool) async throws -> (on: Bool, note: String?) {
        struct Reply: Decodable {
            let ok: Bool?; let capture_stills: Bool?; let note: String?
        }
        let url = try makeURL("/api/admin/cameras/\(esc(cameraUID))/capture-stills")
        let data = try await request(url, method: enabled ? "POST" : "DELETE",
                                     timeout: 20)
        let r: Reply
        do { r = try JSONDecoder().decode(Reply.self, from: data) }
        catch { throw APIError.decoding(error) }
        guard let on = r.capture_stills else {
            throw APIError.http(200, "reply did not state capture_stills")
        }
        return (on, r.note)
    }

    // ── Item 32: GTFS travel-time reachability ─────────────────────────────

    /// `GET /api/isochrone` — where can you actually get to from here, on the
    /// real timetable, within `maxMin` minutes.
    ///
    /// Deliberately no client-side timeout (the inherited `get()` default): a
    /// cold origin is seconds of server CPU over ~1500 timetable queries, and
    /// the server answers on a worker thread. Capping it here would abandon a
    /// request that is about to succeed — and, worse, burn one of the twelve
    /// per-minute slots for nothing.
    ///
    /// Only `lat`/`lon` are required. Every other parameter is omitted when
    /// nil so the SERVER's documented default applies; sending a client-side
    /// guess of the default would mean the UI has to be kept in sync with
    /// isochrone.h forever. All of them come back echoed (and clamped) in
    /// `meta.params`, which is what the UI displays.
    func isochrone(lat: Double,
                   lon: Double,
                   maxMin: Int? = nil,
                   bands: [Int]? = nil,
                   departAt: String? = nil,
                   maxWalkM: Int? = nil,
                   walkKmh: Double? = nil,
                   maxTransfers: Int? = nil) async throws -> Isochrone {
        var q = [URLQueryItem(name: "lat", value: String(lat)),
                 URLQueryItem(name: "lon", value: String(lon))]
        if let v = maxMin       { q.append(.init(name: "max_min", value: String(v))) }
        if let v = bands, !v.isEmpty {
            q.append(.init(name: "bands", value: v.map(String.init).joined(separator: ",")))
        }
        if let v = departAt, !v.isEmpty { q.append(.init(name: "depart_at", value: v)) }
        if let v = maxWalkM     { q.append(.init(name: "max_walk_m", value: String(v))) }
        if let v = walkKmh      { q.append(.init(name: "walk_kmh", value: String(format: "%.1f", v))) }
        if let v = maxTransfers { q.append(.init(name: "max_transfers", value: String(v))) }
        let raw: IsochroneResponse = try await get("/api/isochrone", query: q)
        return raw.decoded()
    }

    /// Seconds to wait after a 429 from `/api/isochrone`, read out of the
    /// server's `{"error":"too_many_requests","retry_after_sec":N}` body.
    /// Returns nil for any other error, so a caller can branch on "throttled"
    /// without string-matching an error message.
    static func isochroneRetryAfter(_ error: Error) -> Int? {
        guard case APIError.http(429, let body) = error,
              let data = body.data(using: .utf8),
              let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any]
        else { return nil }
        return (obj["retry_after_sec"] as? Int)
            ?? (obj["retry_after_sec"] as? NSNumber)?.intValue
    }

    // ── helpers ────────────────────────────────────────────────────────────

    /// Percent-escape a path segment. Ids here include uids like
    /// `geojson-file|fire-1` and `breach:email:ab…`, whose `|` and `:` must not
    /// reach the URL raw.
    func esc(_ s: String) -> String {
        s.addingPercentEncoding(withAllowedCharacters: .alphanumerics
            .union(CharacterSet(charactersIn: "-._~"))) ?? s
    }
}
