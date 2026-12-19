import Foundation
import CoreLocation

// ─────────────────────────────────────────────────────────────────────────────
// DTOs for the roadmap backends (items 7, 9, 11, 14–19, 21–25, 27–30, 38).
//
// Kept in their own file rather than appended to Models.swift so this large
// addition never collides with concurrent edits there. Every type mirrors an
// envelope the C backend actually emits — where the server sends `{"data":…}`
// there is a matching `…Envelope`, because the decode site should not have to
// remember which endpoints wrap and which don't.
//
// Naming follows the server's snake_case verbatim rather than being remapped
// to camelCase. That is deliberate: these structs are read next to the C
// headers that define them, and a silent rename is how a field quietly stops
// decoding when the server adds one.
// ─────────────────────────────────────────────────────────────────────────────

// ── Item 14: cases ─────────────────────────────────────────────────────────

struct CaseSummary: Codable, Identifiable, Hashable {
    let id: String
    let name: String
    let summary: String?
    let status: String            // open | closed | archived
    let priority: Int
    let created_by: String?
    let created_at: String
    let updated_at: String
    let closed_at: String?
    /// Served per-row by `GET /api/cases` (casesapi.c:563) so the list can
    /// show a pin count on first paint without opening each case.
    let item_count: Int?
    /// The signed-in user's role on this case's roster — "lead",
    /// "contributor" or "viewer" — or nil when they are not on it. Every row
    /// of `GET /api/cases` carries it, as does `GET /api/cases/:id`, so the
    /// list can offer status changes exactly where the server accepts them
    /// (`CaseAccess.canWrite`).
    let my_case_role: String?

    var isOpen: Bool { status == "open" }
}

/// A pinned reference. `snapshot_json` is a denormalized display copy taken at
/// pin time — deliberately NOT re-read live, because a report must not change
/// after the fact when a scraped source is re-fetched.
struct CaseItemRef: Codable, Identifiable, Hashable {
    let ref_type: String          // intel_item|entity|breach_item|feature|camera|search_run
    let ref_id: String
    let label: String?
    let snapshot: CaseSnapshot?
    let added_by: String?
    let added_at: String

    var id: String { "\(ref_type)|\(ref_id)" }
}

struct CaseSnapshot: Codable, Hashable {
    let origin: String?           // "server" | "client"
    let resolved: Bool?
    let captured_at: String?
    let data: [String: AnyCodable]?

    /// Best-effort display title from whatever the snapshot captured.
    var displayTitle: String? {
        for key in ["title", "name", "canonical", "value", "displayName"] {
            if let v = data?[key]?.value as? String, !v.isEmpty { return v }
        }
        return nil
    }
}

struct CaseActivityEntry: Codable, Identifiable, Hashable {
    let id: Int
    let actor_id: String?
    let kind: String              // created|updated|status_changed|item_pinned|…|comment
    let body: String?
    let target_ref: String?
    let mentions: [String]?
    let ts: String
}

struct CaseMemberRef: Codable, Identifiable, Hashable {
    let user_id: String
    let role: String              // lead | contributor | viewer
    let email: String?
    var id: String { user_id }
}

struct CaseDetail: Codable, Hashable {
    let id: String
    let name: String
    let summary: String?
    let status: String
    let priority: Int
    let created_at: String
    let updated_at: String
    let closed_at: String?
    let item_counts: [String: Int]?
    let members: [CaseMemberRef]?
    /// The signed-in user's role on this case, or nil (see `CaseSummary`).
    /// Carried into the list row a PATCH reply replaces, so a contributor's
    /// status buttons do not vanish after their first change.
    let my_case_role: String?
}

struct CasesEnvelope: Decodable { let data: [CaseSummary]; let page: PageInfo? }
struct CaseEnvelope: Decodable { let data: CaseDetail }
struct CaseItemsEnvelope: Decodable { let data: [CaseItemRef]; let page: PageInfo? }
struct CaseActivityEnvelope: Decodable { let data: [CaseActivityEntry]; let page: PageInfo? }
struct CaseMembersEnvelope: Decodable { let data: [CaseMemberRef] }

/// Keyset page token. Every list endpoint in this backend uses the same
/// base64url `{"p":sort,"u":uid}` cursor, so one shape serves all of them.
///
/// The server's field is `next_cursor` (casesapi.c:140, annotationsapi.c:386,
/// timelineapi.c:536). `cursor` is exposed as an alias because every call site
/// reads it — an earlier version only knew `cursor`, so it decoded to nil and
/// silently pinned every list to a single page.
struct PageInfo: Codable, Hashable {
    let next_cursor: String?
    let has_more: Bool?

    /// What callers actually read.
    var cursor: String? { next_cursor }
}

/// Offset page block: `page:{limit, offset, count, total, has_more}`, answered
/// by /api/saved-searches, /api/search-history and
/// /api/intel/items/:uid/evidence (savedsearchapi.c, evidence.c). `total` is a
/// COUNT(*) under the same filters as the rows, and null when that count
/// failed — never a guess. `has_more` is measured by reading one row past the
/// page. Every field is optional so an older server still decodes.
struct OffsetPage: Decodable, Hashable {
    let limit: Int?
    let offset: Int?
    let count: Int?
    let total: Int?
    let has_more: Bool?

    /// Where the next page starts: what the server says it served, not how
    /// many rows the client happens to hold.
    func nextOffset(fallback: Int) -> Int {
        if let offset, let count { return offset + count }
        return fallback
    }
}

/// One page of an offset-paged list plus its page block.
struct OffsetPaged<Row> {
    let rows: [Row]
    let page: OffsetPage?
}

// ── Item 15: annotations ───────────────────────────────────────────────────

struct Annotation: Codable, Identifiable, Hashable {
    let id: String
    let case_id: String?
    let ref_type: String
    let ref_id: String
    let body_md: String
    let author_id: String?
    let created_at: String
    let updated_at: String?
    /// Soft delete. Analyst notes are evidence — the row survives deletion and
    /// the UI renders a tombstone rather than hiding that something was here.
    let deleted_at: String?

    var isDeleted: Bool { deleted_at != nil }
}
struct AnnotationsEnvelope: Decodable { let data: [Annotation]; let page: PageInfo? }
struct AnnotationEnvelope: Decodable { let data: Annotation }

// ── Item 18: timeline ──────────────────────────────────────────────────────

struct TimelineBucket: Codable, Hashable, Identifiable {
    let t: String
    let intel: Int
    let mentions: Int
    let alerts: Int
    var id: String { t }
    var total: Int { intel + mentions + alerts }
}

struct TimelineEvent: Codable, Hashable, Identifiable {
    let key: String               // "i:"/"m:"/"a:" prefixed — unique across streams
    let kind: String              // intel | mention | alert
    let ts: String
    let uid: String?
    let title: String?
    let source_id: String?
    let lat: Double?
    let lon: Double?
    var id: String { key }

    var coordinate: CLLocationCoordinate2D? {
        guard let lat, let lon else { return nil }
        return CLLocationCoordinate2D(latitude: lat, longitude: lon)
    }
}

struct TimelinePayload: Decodable {
    let buckets: [TimelineBucket]
    let events: [TimelineEvent]
}
struct TimelineEnvelope: Decodable {
    let data: TimelinePayload
    let page: PageInfo?
    let meta: TimelineMeta?
}
struct TimelineMeta: Decodable, Hashable {
    let since: String?
    let until: String?
    let bucket: String?
    let notes: [String]?
}

// ── Item 11: alert inbox ───────────────────────────────────────────────────

struct AlertInboxEvent: Codable, Identifiable, Hashable {
    let id: String
    let rule_id: String
    let rule_name: String?
    let item_uid: String
    let matched_at: String
    let read_at: String?
    let unread: Bool
    let delivered_channels: [String]
    let item_title: String?
    let item_source_id: String?
    let item_link: String?
}
/// `/api/alert-events` answers the same envelope `/api/intel/items` does —
/// `{"data":[…],"page":{"next_cursor","limit","total"},"meta":…}` — with a
/// MEASURED `total`. It used to answer a bare `{"data":[…]}` capped at 500 with
/// no total, so a 500-row reply over a 700-row inbox looked complete. The app
/// decoded exactly that bare shape and would have kept looking complete after
/// the server started telling the truth; house rule 2 — a bounded view states
/// how much it is showing out of how much exists — is the client's obligation
/// as much as the server's. `page` is optional so a pre-envelope server still
/// decodes.
struct AlertInboxPage: Decodable {
    let next_cursor: String?
    let limit: Int?
    /// null when the server's COUNT failed — never a plausible 0.
    let total: Int?
}
struct AlertInboxEnvelope: Decodable {
    let data: [AlertInboxEvent]
    let page: AlertInboxPage?
}
struct UnreadCount: Decodable { let unread: Int }

// ── Item 10: rule preview / backtest ───────────────────────────────────────

struct AlertPreviewMatch: Codable, Identifiable, Hashable {
    let uid: String
    let title: String?
    let source_id: String?
    let published_at: String?
    var id: String { uid }
}
/// The server's shape is `{"data":[…samples…],"page":…,"meta":{"match_count":N,…}}`
/// (see `preview_envelope()` in core/alert_eval.c). An earlier version of this
/// DTO expected top-level `count`/`matches`; because both were optional the
/// decode SUCCEEDED and silently produced nil for each, so the headline number
/// never appeared and the feature looked broken rather than failing loudly.
/// The custom init maps the real envelope and keeps the convenient names.
struct AlertPreviewResult: Decodable {
    let count: Int?
    let matches: [AlertPreviewMatch]?
    let meta: AlertPreviewMeta?

    private enum CodingKeys: String, CodingKey { case data, meta }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        matches = try c.decodeIfPresent([AlertPreviewMatch].self, forKey: .data)
        meta    = try c.decodeIfPresent(AlertPreviewMeta.self, forKey: .meta)
        count   = meta?.match_count
    }
}
struct AlertPreviewMeta: Decodable, Hashable {
    let match_count: Int?
    let truncated: Bool?
    let scanned: Int?
    let since: String?
    let skipped: String?          // e.g. "semantic_index_unavailable"
    /// Present for a semantic ("Describe it in words") predicate: the
    /// threshold and KNN size the backtest used, and — when it was skipped —
    /// why the vector index could not answer.
    let semantic: AlertPreviewSemantic?
}
struct AlertPreviewSemantic: Decodable, Hashable {
    let threshold: Double?
    let k: Int?
    let window: String?
    let reason: String?
}

// ── Item 9: areas of interest ──────────────────────────────────────────────

struct AreaOfInterest: Codable, Identifiable, Hashable {
    let id: String
    let name: String
    let kind: String              // bbox | polygon | circle
    let geometry: AnyCodable?
    /// `[w, s, e, n]` — the server emits the bounding box as a single ARRAY
    /// under the key `bbox` (core/aoiapi.c:243-250), computed for EVERY kind,
    /// not as four scalars. The four `bbox_w/s/e/n` members this replaced
    /// therefore decoded to nil on every row. Null only if the stored columns
    /// are.
    let bbox: [Double]?
    let created_at: String

    /// Ring for a polygon AOI, in CLLocationCoordinate2D order.
    var polygonRing: [CLLocationCoordinate2D]? {
        guard kind == "polygon", let raw = geometry?.value as? [Any] else { return nil }
        return raw.compactMap { pt in
            guard let p = pt as? [Any], p.count >= 2,
                  let lon = (p[0] as? NSNumber)?.doubleValue,
                  let lat = (p[1] as? NSNumber)?.doubleValue else { return nil }
            return CLLocationCoordinate2D(latitude: lat, longitude: lon)
        }
    }

    var circle: (center: CLLocationCoordinate2D, radius: Double)? {
        guard kind == "circle", let d = geometry?.value as? [String: Any],
              let lat = (d["lat"] as? NSNumber)?.doubleValue,
              let lon = (d["lon"] as? NSNumber)?.doubleValue,
              let r = (d["radius_m"] as? NSNumber)?.doubleValue else { return nil }
        return (CLLocationCoordinate2D(latitude: lat, longitude: lon), r)
    }
}
struct AOIEnvelope: Decodable { let data: [AreaOfInterest] }
struct AOIOneEnvelope: Decodable { let data: AreaOfInterest }

// ── Item 21: watchlists ────────────────────────────────────────────────────

struct Watchlist: Codable, Identifiable, Hashable {
    let id: String
    let name: String
    let entity_ids: [String]?
    let rule_id: String?
    let created_at: String
}
struct WatchlistsEnvelope: Decodable { let data: [Watchlist] }

// ── Item 23: entity breach exposure ────────────────────────────────────────

struct EntityExposure: Codable, Hashable {
    let breach_count: Int
    let first_breach_date: String?
    let last_breach_date: String?
    let data_classes: [String]
}

struct EntityBreach: Codable, Identifiable, Hashable {
    let breach_id: String
    let item_uid: String?
    let name: String?
    let title: String?
    let domain: String?
    let breach_date: String?
    let pwn_count: Int?
    let data_classes: [String]
    let verified: Bool?
    let sensitive: Bool?
    var id: String { breach_id }
}
struct EntityBreachesEnvelope: Decodable {
    let data: [EntityBreach]
    let exposure: EntityExposure?
}

// ── Item 19: entity graph canvas ───────────────────────────────────────────

struct GraphNode: Codable, Identifiable, Hashable {
    let id: String
    let type: String
    let value: String
    let label: String
    let mention_count: Int
    /// See `EntityHit.identity`: "name_only" is a shared name, not one person.
    let identity: String?
}

struct GraphEdge: Codable, Hashable, Identifiable {
    let source: String
    let target: String
    let relationship: String      // co_mention | pivot_discovered | asserted
    let weight: Double
    /// Populated once the correlation pod (item 22) has scored the edge.
    let pmi: Double?
    let lift: Double?
    let co_count: Int?
    var id: String { "\(source)|\(target)|\(relationship)" }
}

/// Truncation is reported, never hidden — a canvas that silently drops half a
/// graph teaches an analyst to trust a picture that is lying to them.
struct GraphMeta: Codable, Hashable {
    let node_count: Int
    let max_nodes: Int
    let hubs_collapsed: Int
    let nodes_over_cap: Int
    let truncated: Bool
    let rel_types: String?
}

/// The entity ego-graph payload — the one `GraphCanvasView` renders. (A
/// poorer `EntityGraph` with no `meta` used to sit in Search/SearchModels.swift
/// for a client nothing called; both were removed 2026-11-07.)
struct EntityEgoGraph: Decodable {
    let nodes: [GraphNode]
    let edges: [GraphEdge]
    let meta: GraphMeta?
}

// ── Item 30: source reliability ────────────────────────────────────────────

/// `rated == false` means "no fetch history in the window" — a DIFFERENT claim
/// from a bad score, and the UI must render it as "unrated", never as zero.
struct SourceTrust: Codable, Hashable {
    let rated: Bool
    let reliability: Double?
    let grade: String?
    let successRate: Double?
    let freshness: Double?
    let anomalyRate: Double?
    let volumeStability: Double?
    let runs30d: Int?
    let anomalies30d: Int?
    let quarantined: Bool?
}

// ── Item 24: breach exposure monitors ──────────────────────────────────────

struct BreachMonitor: Codable, Identifiable, Hashable {
    let id: String
    let kind: String              // email | domain | username | phone
    let label: String?
    let rule_id: String?
    let created_at: String
    let last_checked_at: String?
    let hit_count: Int?
}
struct BreachMonitorsEnvelope: Decodable { let data: [BreachMonitor] }

/// A monitor hit is NOT shaped like an `EntityBreach`: `monitor_hits()` in
/// core/breach_monitor.c emits the catalog fields under a nested `breach`
/// object, with uid/type/has_secret/count/first_seen at the top level. Reusing
/// EntityBreach here made the decode *throw* (its `data_classes` is
/// non-optional and lives one level down), losing the whole page.
struct BreachMonitorHit: Codable, Identifiable, Hashable {
    let uid: String                 // "breach:<keyid>" — open via the intel route
    let type: String?
    let breach_id: String?
    let has_secret: Bool?
    let count: Int?
    let first_seen: String?
    let breach: BreachCatalogInfo?
    var id: String { uid }
}

struct BreachCatalogInfo: Codable, Hashable {
    let name: String?
    let title: String?
    let domain: String?
    let breach_date: String?
    let pwn_count: Int?
    let data_classes: [String]?
    let verified: Bool?
    let sensitive: Bool?
}

struct BreachMonitorHitsEnvelope: Decodable { let data: [BreachMonitorHit] }

// ── Item 38: saved searches, history, permalinks ───────────────────────────

struct SavedSearch: Codable, Identifiable, Hashable {
    let id: String
    let name: String?
    let kind: String              // intel | osint | entity | breach | map
    let params: [String: AnyCodable]?
    let pinned: Bool
    let created_at: String
    let last_run_at: String?
    let run_count: Int
    /// Saved searches are workspace-wide on read (decided 2026-10-05): every
    /// member lists every member's. `user_id` names the author; `mine` is the
    /// server's own answer to "is it the caller's". Renaming, pinning and
    /// deleting stay with the author — the server 404s anyone else.
    let user_id: String?
    let mine: Bool?
}
struct SavedSearchesEnvelope: Decodable { let data: [SavedSearch]; let page: OffsetPage? }
struct SavedSearchEnvelope: Decodable { let data: SavedSearch }

struct SearchHistoryEntry: Codable, Identifiable, Hashable {
    let id: Int
    let kind: String
    let params: [String: AnyCodable]?
    let result_count: Int?
    let ts: String
    /// Workspace-wide on read, like saved searches; clearing removes only the
    /// caller's own entries.
    let user_id: String?
    let mine: Bool?
}
struct SearchHistoryEnvelope: Decodable { let data: [SearchHistoryEntry]; let page: OffsetPage? }

/// Wrapped: `permalinkapi()` replies `{"data":{"token":…,"version":"v1",…}}`.
struct PermalinkTokenPayload: Decodable {
    let token: String
    let version: String?
}
struct PermalinkTokenEnvelope: Decodable { let data: PermalinkTokenPayload }
struct PermalinkState: Decodable { let data: [String: AnyCodable] }

// ── Item 17: evidence / chain of custody ───────────────────────────────────

struct EvidenceRecord: Codable, Identifiable, Hashable {
    let id: String
    let captured_at: String
    let source_id: String
    let request_url: String?
    let request_method: String?
    let response_status: Int?
    let content_sha256: String
    let content_bytes: Int?
    let content_type: String?
    let chain_seq: Int?
    /// False once the LRU reaper has unlinked the blob. The ROW survives on
    /// purpose — deleting it would break the hash chain and be
    /// indistinguishable from tampering — so the UI says "evicted", not "gone".
    let blob_present: Bool?
}
struct EvidenceEnvelope: Decodable { let data: [EvidenceRecord]; let page: OffsetPage? }

struct EvidenceVerifyResult: Decodable {
    let ok: Bool
    let checked: Int?
    let broken_at: Int?
    let reason: String?

    /// The server spells these `count` and `brokenAt` (core/evidence.c).
    /// Because `ok` and `reason` did match, the decode SUCCEEDED and only the
    /// two numbers silently vanished — so "N records checked" and "broken at
    /// seq N" could never render, with no error to explain why.
    private enum CodingKeys: String, CodingKey {
        case ok
        case checked   = "count"
        case broken_at = "brokenAt"
        case reason
    }
}

// ── Item 27: media assets ──────────────────────────────────────────────────

struct MediaAsset: Codable, Identifiable, Hashable {
    let id: String
    let url: String
    let sha256: String?
    let bytes: Int?
    let content_type: String?
    let width: Int?
    let height: Int?
    let exif: [String: AnyCodable]?
    let ocr_text: String?
    let analyzed_at: String?

    /// EXIF GPS, when the image carried one. This is how an item with no
    /// coordinates of its own gets on the map.
    ///
    /// The server nests this: `media_exif_to_json()` in core/media.c emits
    /// `{"gps":{"lat":…,"lon":…}}`, NOT flat `gps_lat`/`gps_lon`. An earlier
    /// version of this accessor read the flat form and therefore returned nil
    /// for every geotagged image — the feature silently did nothing. The flat
    /// form is still accepted as a fallback in case the shape ever changes.
    ///
    /// (0,0) is rejected: null island is overwhelmingly a zeroed field rather
    /// than a real fix in the Gulf of Guinea.
    var exifCoordinate: CLLocationCoordinate2D? {
        func num(_ v: Any?) -> Double? {
            if let n = v as? NSNumber { return n.doubleValue }
            if let d = v as? Double { return d }
            if let s = v as? String { return Double(s) }
            return nil
        }
        var lat: Double?, lon: Double?
        if let gps = exif?["gps"]?.value as? [String: Any] {
            lat = num(gps["lat"]); lon = num(gps["lon"])
        }
        if lat == nil { lat = num(exif?["gps_lat"]?.value) }
        if lon == nil { lon = num(exif?["gps_lon"]?.value) }
        guard let la = lat, let lo = lon,
              la.isFinite, lo.isFinite,
              la >= -90, la <= 90, lo >= -180, lo <= 180,
              !(la == 0 && lo == 0) else { return nil }
        return CLLocationCoordinate2D(latitude: la, longitude: lo)
    }
}
struct MediaAssetsEnvelope: Decodable { let data: [MediaAsset] }

// ── Item 28: camera stills ─────────────────────────────────────────────────

struct CameraStill: Codable, Identifiable, Hashable {
    let id: String
    let captured_at: String
    let sha256: String
    let bytes: Int?
    let width: Int?
    let height: Int?
    /// nil means "cannot tell" (no image decoder on the server), NOT "no
    /// change". The UI must not render nil as unchanged. The server writes a
    /// JSON BOOLEAN (true/false/null) — this was declared `Int?`, which failed
    /// the decode of the whole envelope on the first frame that had one.
    let scene_changed: Bool?
    let blob_present: Bool?
    /// 16-hex pHash string, or nil when no decoder hashed this frame.
    let phash: String?
    let ocr_text: String?
    /// The capture target this frame belongs to; `view` is nil for the
    /// record's own feed and "views/<id>" for one view of a multi-view record.
    let camera_id: String?
    let view: String?
}
struct CameraStillsEnvelope: Decodable {
    let data: [CameraStill]
    let page: CameraStillsPage?
    let meta: CameraStillsMeta?
}
struct CameraStillsPage: Decodable, Hashable {
    let limit: Int?
    let count: Int?
    /// Opaque keyset cursor for the next (older) page; nil at the end.
    let cursor: String?
}
struct CameraStillsMeta: Decodable, Hashable {
    let scene_change_available: Bool?
    let bytes_preserved: Bool?
    let camera_id: String?
    let record_uid: String?
    let capture_stills: Bool?
    let total: Int?
    let changed: Int?
    let unknown: Int?
    let blobs_present: Int?
    let oldest: String?
    let newest: String?
    let last_error: String?
    let indexable: Bool?
    let targets: [CameraStillTarget]?
    /// Can exceed `targets.count`: views beyond the per-record capture limit
    /// are counted here rather than silently dropped.
    let targets_total: Int?
}
// ── Camera visual search (native/core/visualsearchapi.h) ───────────────────

/// One camera matched by what its frames show. `still` is nil when the match
/// was the camera's weekly REFERENCE frame (frame.kind "refframe"): there is
/// no still to show or to pivot "find similar" on.
struct VisualSearchHit: Decodable, Identifiable, Hashable {
    let camera_id: String
    let item_uid: String?
    let view: String?
    let name: String?
    let lat: Double?
    let lon: Double?
    let distance: Double?
    let cosine: Double?
    let still: VisualSearchStill?
    let frame: VisualSearchFrame?
    let frames_matched: Int?
    var id: String { camera_id }
}
struct VisualSearchStill: Decodable, Hashable {
    let id: String
    let captured_at: String?
    let sha256: String?
}
struct VisualSearchFrame: Decodable, Hashable {
    let kind: String?
    let ref_id: String?
    let captured_at: String?
    let sha256: String?
    let evidence_id: String?
}
/// `meta.query` is a string for a text search and an object for an image
/// search, so it is deliberately not decoded.
struct VisualSearchEnvelope: Decodable {
    let data: [VisualSearchHit]
    let meta: VisualSearchMeta?
}
struct VisualSearchMeta: Decodable, Hashable {
    let model: String?
    let cameras: VisualSearchCameraCounts?
    let candidates: VisualSearchCandidates?
}
struct VisualSearchCameraCounts: Decodable, Hashable {
    let indexed: Int?
    let eligible: Int?
    let excluded_by_policy: Int?
    /// "N of M cameras indexed" — shown as-is.
    let note: String?
}
struct VisualSearchCandidates: Decodable, Hashable {
    let examined: Int?
    let limit: Int?
    /// false = the candidate pool ran out before k cameras were found.
    let exhausted: Bool?
}

struct CameraStillTarget: Decodable, Hashable, Identifiable {
    let camera_id: String
    let view: String?
    let kind: String?
    let fail_count: Int?
    let next_attempt_at: String?
    let last_error: String?
    var id: String { camera_id }
}

// ── Item 25 / 29: dedup + translation, as they ride on intel items ─────────

/// Attached to an intel item when `?collapse=1` folded near-duplicates.
/// The duplicate list is a FEATURE — "20 independent sources reported this"
/// is corroboration, and hiding it would throw away the signal.
struct ClusterInfo: Codable, Hashable {
    let cluster_id: String?
    let cluster_size: Int?
    let cluster_source_count: Int?
    let duplicates: [ClusterDuplicate]?
    let duplicates_truncated: Bool?
}
/// Both fields are optional because simhash.c writes `cJSON_CreateNull()` for
/// either when the underlying column is NULL — and a single null would
/// otherwise fail the decode of the WHOLE enclosing intel item, losing the
/// article to save a duplicate row.
struct ClusterDuplicate: Codable, Hashable, Identifiable {
    let source_id: String?
    let uid: String?
    var id: String { uid ?? "\(source_id ?? "?")-unknown" }
}

/// Attached when `?lang_view=` requested a translation. `machine: true` is
/// load-bearing — machine output must be labelled as such, never presented as
/// the source's own words.
struct TranslationInfo: Codable, Hashable {
    let lang: String
    let machine: Bool
    let engine: String?
    let translated_at: String?
    let title: String?
    let summary: String?
    let body: String?
}
