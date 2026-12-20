import Foundation

// ── Paged source surfaces ──────────────────────────────────────────────────
//
// Models for the server's paged and searched source endpoints
// (core/sourceapi.c): GET /api/sources/search, /api/collectors,
// /api/sources/:id/detail, /api/sources/:id/summary, /api/sources/:id/settings,
// /api/sources/cadence and /api/status?summary=1.
//
// The wire keys are snake_case (and a few camelCase in the schedule object),
// and the app decodes with a plain JSONDecoder, so property names match the
// wire verbatim. Every field is optional: a field the server omits or sends
// as null must never fail a whole page of 50 rows.

struct SourcePageInfo: Decodable, Hashable {
    let limit: Int?
    let offset: Int?
    let count: Int?
    let total: Int?
    let has_more: Bool?
}

struct SourceFacetValue: Decodable, Hashable {
    let key: String?
    let label: String?
    let count: Int?
    var keyText: String { key ?? "" }
}

struct SourceFacetSet: Decodable, Hashable {
    let values: [SourceFacetValue]?
    let shown: Int?
    let total: Int?
}

struct SourceFacets: Decodable, Hashable {
    let groups: SourceFacetSet?
    let collectors: SourceFacetSet?
    let categories: SourceFacetSet?
    let engines: SourceFacetSet?
    let kinds: SourceFacetSet?
    let statuses: SourceFacetSet?
    let healths: SourceFacetSet?
}

/// `meta.credential` of a `?key=<NAME>` search: how many sources need that
/// credential, whatever the page shows (same figure as `page.total`).
struct SourceCredentialMeta: Decodable, Hashable {
    let name: String?
    let sources: Int?
    let shown: Int?
    let basis: String?
}

struct SourceSearchMeta: Decodable, Hashable {
    let facets: SourceFacets?
    let credential: SourceCredentialMeta?
    let registry_total: Int?
    let snapshot_at: String?
    /// Which disclosure rows `health` was read from: "shared_corpus", or
    /// "all" for an operator (sourceapi.c).
    let health_scope: String?
}

/// The server's one answer to "does this source work": `state` is one of
/// ok | failing | gated | degraded | pending, and the rest says why.
struct SourceHealthInfo: Decodable, Hashable {
    let state: String?
    let working: Bool?
    let kind: String?
    let outcome: String?
    let note: String?
    let remedy: String?
    let since: String?
    let credentials_required: [String]?
    let http_status: Int?
    let body_parsed: Bool?
}

struct SourceSearchTrust: Decodable, Hashable {
    let rated: Bool?
    let reliability: Double?
    let grade: String?
}

/// One row of GET /api/sources/search (the compact row every list shares).
/// Why a row is on a collector page that is not its home: the publisher's own
/// label (`publisher tag: covid19`). Present only on `include_also` results.
struct SourceAlsoListedRef: Decodable, Hashable {
    let collector: String?
    let basis: String?
}

struct SourceSearchRow: Decodable, Identifiable, Hashable {
    let id: String
    let name: String?
    let name_ja: String?
    let collector: String?
    let collector_label: String?
    let group: String?
    let group_label: String?
    let category: String?
    let type: String?
    let engine: String?
    /// scheduled | scheduled-pivot | pivot | internal | unreachable
    let kind: String?
    let interval: Double?
    let url: String?
    let host: String?
    let description: String?
    let layer: String?
    let item_count: Int?
    let geocoded: Int?
    let notices: Int?
    let last_fetched: String?
    let status: String?
    let health: SourceHealthInfo?
    let last_check: String?
    let last_success: String?
    let records_last_run: Int?
    let response_time_ms: Double?
    let error_message: String?
    let trust: SourceSearchTrust?
    /// Set when this row is an ALSO-listing under the searched collector.
    let also_listed: SourceAlsoListedRef?

    var displayName: String { name ?? id }

    /// An on-demand entity pivot: it only answers for an entity, so running it
    /// with none stores nothing (the server answers 422 `needs_entity`).
    var needsEntity: Bool { kind == "pivot" || kind == "scheduled-pivot" }

    var isInternal: Bool { kind == "internal" }

    /// Health state as the server reports it, else the run status.
    var healthState: String { health?.state ?? status ?? "pending" }

    var statusKind: OsintSource.StatusKind {
        switch healthState {
        case "ok", "online":        return .online
        case "degraded":            return .degraded
        case "failing", "offline":  return .offline
        case "gated":               return .gated
        case "pending":             return .pending
        default:                    return .unknown
        }
    }

    /// The Intel tab's row model, built from a search row.
    var asIntelSource: IntelSource {
        IntelSource(id: id,
                    name: name ?? id,
                    name_ja: name_ja,
                    category: category,
                    description: description,
                    url: url,
                    item_count: item_count,
                    last_fetched: last_fetched,
                    last_published: nil,
                    ttl_ms: nil,
                    parent_id: nil)
    }
}

struct SourceSearchEnvelope: Decodable {
    let data: [SourceSearchRow]?
    let page: SourcePageInfo?
    let meta: SourceSearchMeta?
}

// ── GET /api/sources/semantic ──────────────────────────────────────────────

/// One hit of the by-meaning source search. `kind` here is the service
/// index's vocabulary (pivot | scheduled | pod | manual), not the registry
/// row's.
struct SourceSemanticHit: Decodable, Identifiable, Hashable {
    let id: String
    let name: String?
    let category: String?
    let kind: String?
    let entity_types: [String]?
    let score: Double?
    let vector_rank: Int?
    let keyword_rank: Int?

    var displayName: String { (name?.isEmpty == false) ? name! : id }
}

struct SourceSemanticCoverage: Decodable, Hashable {
    let cards_searched: Int?
    let semantic_candidates: Int?
    let keyword_candidates: Int?
    let unready_kinds: [String]?
}

struct SourceSemanticEnvelope: Decodable {
    let query: String?
    let kind: String?
    let k: Int?
    let k_requested: Int?
    let k_note: String?
    let count: Int?
    let results: [SourceSemanticHit]?
    let coverage: SourceSemanticCoverage?
}

// ── Collectors (GET /api/collectors) ───────────────────────────────────────

struct CollectorStatusCounts: Decodable, Hashable {
    let online: Int?
    let degraded: Int?
    let offline: Int?
    let pending: Int?
}

/// Rows also listed under a collector (secondary; never part of its own totals).
struct CollectorAlsoListed: Decodable, Hashable {
    let sources: Int?
    let items: Int?
}

/// One collector, or one GROUP of collectors (`is_group`, `collectors` = the
/// member keys). Groups come back in `CollectorsEnvelope.groups`.
struct CollectorSummary: Decodable, Identifiable, Hashable {
    let key: String
    let label: String?
    let label_ja: String?
    let description: String?
    let parent: String?
    let is_group: Bool?
    let group: String?
    let group_label: String?
    let sources: Int?
    let scheduled: Int?
    let pivots: Int?
    let unreachable: Int?
    let items: Int?
    let notices: Int?
    let last_fetched: String?
    let status: CollectorStatusCounts?
    let categories: SourceFacetSet?
    let collectors: [String]?
    let collector_count: Int?
    let also_listed: CollectorAlsoListed?

    var id: String { key }
    var alsoListedCount: Int { also_listed?.sources ?? 0 }
    var displayName: String { (label?.isEmpty == false) ? label! : key }
    var sourceCount: Int { sources ?? 0 }
    var onlineCount: Int { status?.online ?? 0 }
    var degradedCount: Int { status?.degraded ?? 0 }
    var offlineCount: Int { status?.offline ?? 0 }
    var pendingCount: Int { status?.pending ?? 0 }
    /// The dominant category (the facet list is sorted by count).
    var topCategory: String? { categories?.values?.first?.key }

    /// Worst-of aggregate, as the old client-side `Collector` computed it.
    var aggregateStatus: OsintSource.StatusKind {
        let n = sourceCount
        if n > 0, offlineCount == n { return .offline }
        if degradedCount > 0 || offlineCount > 0 { return .degraded }
        if onlineCount > 0 { return .online }
        return .pending
    }
}

struct CollectorsMeta: Decodable, Hashable {
    let total: Int?
    let sources: Int?
    let registry_total: Int?
    let groups: Int?
}

struct CollectorsEnvelope: Decodable {
    let data: [CollectorSummary]?
    let groups: [CollectorSummary]?
    let meta: CollectorsMeta?
}

// ── GET /api/status?summary=1 ──────────────────────────────────────────────

struct StatusViewInfo: Decodable, Hashable {
    let total: Int?
    let shown: Int?
    let offset: Int?
    let limit: Int?
    let truncated: Bool?
    let note: String?
}

/// `?summary=1` answers the counters and an empty `apis` array, so this model
/// declares only the counters (`StatusEnvelope` requires `apis`).
struct StatusSummaryEnvelope: Decodable {
    let summary: StatusSummary?
    let view: StatusViewInfo?
}

// ── GET /api/sources/:id/detail ────────────────────────────────────────────

struct SourceCollectorMeta: Decodable, Hashable {
    let key: String?
    let label: String?
    let label_ja: String?
    let description: String?
    let parent: String?
}

struct SourceDetailRegistry: Decodable, Hashable {
    let id: String?
    let name: String?
    let name_ja: String?
    let collector: String?
    let collector_meta: SourceCollectorMeta?
    let category: String?
    let type: String?
    let engine: String?
    let kind: String?
    /// The DECLARED source kind: feed | pivot | pod | probe (source.h).
    let sourceKind: String?
    let interval: Double?
    let url: String?
    let host: String?
    let description: String?
    let license: String?
    let layer: String?
    let layer_id: String?
    let records_geocoded: Int?
    let free_tier: Bool?
    let curated_overlay: Bool?
    let is_entity_pivot: Bool?
}

struct SourceRunStats: Decodable, Hashable {
    let runs_30d: Int?
    let ok_30d: Int?
    let success_rate_30d: Double?
    let avg_duration_ms_30d: Double?
    let last_run_at: String?
    let records_30d: Double?
    let bytes_30d: Double?
}

struct SourceDetailSchedule: Decodable, Hashable {
    let tracked: Bool?
    let declaredInterval: Double?
    let adaptive: Bool?
    let measuredInterval: Double?
    let policyInterval: Double?
    let policy: String?
    let overrideInterval: Double?
    let cadenceBasis: String?
    let runInterval: Double?
    let effectiveInterval: Double?
    let consecutiveFailures: Int?
    let consecutiveEmpties: Int?
    let backedOff: Bool?
    let backoffUntil: String?
    let quarantined: Bool?
    let schedule_mode: String?
    let kind: String?
    let next_due: String?
    let overdue: Bool?
    let stats_30d: SourceRunStats?
}

struct SourceDetailTrust: Decodable, Hashable {
    let rated: Bool?
    let reliability: Double?
    let grade: String?
    let success_rate: Double?
    let runs_30d: Int?
    let anomalies_30d: Int?
}

struct SourceDetailStatus: Decodable, Hashable {
    let status: String?
    let health: SourceHealthInfo?
    let last_check: String?
    let last_success: String?
    let response_time_ms: Double?
    let records_last_run: Int?
    let error_message: String?
    let trust: SourceDetailTrust?
}

struct SourceDetailData: Decodable, Hashable {
    let item_count: Int?
    let geocoded: Int?
    let records_geocoded: Int?
    let notices: Int?
    let last_fetched: String?
    let awaiting_geo: Int?
    let first_fetched: String?
    let first_published: String?
    let last_published: String?
    let db_text_bytes: Double?
    /// What was stored, by shape: record types, languages and which property
    /// keys appear on the most recent records (all measured server-side).
    let record_types: SourceCountedSet?
    let languages: [SourceCountedValue]?
    let field_inventory: SourceFieldInventory?
    let bbox: SourceBBox?
    /// Which rows the shape above was measured over: "shared_corpus",
    /// "workspace_and_shared" or "all" (operator) — sourceapi.c.
    let rows_scope: String?
}

/// One counted value of a histogram. The server names the label key per
/// histogram (`record_type`, `language`, `key`).
struct SourceCountedValue: Decodable, Hashable {
    let key: String?
    let record_type: String?
    let language: String?
    let count: Int?
    var name: String { key ?? record_type ?? language ?? "—" }
}

struct SourceCountedSet: Decodable, Hashable {
    let values: [SourceCountedValue]?
    let shown: Int?
    let total: Int?
}

struct SourceFieldInventory: Decodable, Hashable {
    let sample_size: Int?
    let fields: SourceCountedSet?
}

struct SourceBBox: Decodable, Hashable {
    let min_lat: Double?
    let max_lat: Double?
    let min_lon: Double?
    let max_lon: Double?
}

/// Any JSON value, for the part of the detail whose keys depend on the
/// engine (`engine`: an hpengine row's declared request, parsing and paging;
/// a hand-written collector's note). It is shown as the server wrote it, so a
/// key the server adds appears without an app change, and a value of an
/// unexpected type cannot fail the whole page.
indirect enum SourceJSON: Decodable, Hashable {
    case null
    case bool(Bool)
    case int(Int)
    case double(Double)
    case string(String)
    case array([SourceJSON])
    case object([String: SourceJSON])

    init(from decoder: Decoder) throws {
        let c = try decoder.singleValueContainer()
        if c.decodeNil() { self = .null }
        else if let v = try? c.decode(Bool.self) { self = .bool(v) }
        else if let v = try? c.decode(Int.self) { self = .int(v) }
        else if let v = try? c.decode(Double.self) { self = .double(v) }
        else if let v = try? c.decode(String.self) { self = .string(v) }
        else if let v = try? c.decode([SourceJSON].self) { self = .array(v) }
        else if let v = try? c.decode([String: SourceJSON].self) { self = .object(v) }
        else { self = .null }
    }

    /// Scalar and list-of-scalar values as text; nil for null, empty and
    /// nested objects.
    var text: String? {
        switch self {
        case .null: return nil
        case .bool(let b): return b ? "yes" : "no"
        case .int(let i): return String(i)
        case .double(let d): return String(d)
        case .string(let s): return s.isEmpty ? nil : s
        case .array(let a):
            let parts = a.compactMap { $0.text }
            return parts.isEmpty ? nil : parts.joined(separator: " | ")
        case .object: return nil
        }
    }

    /// `label: text` lines for every value under this one, nested keys joined
    /// with dots (`request.url`), headline keys first, the rest by name.
    func lines(prefix: String = "") -> [(label: String, text: String)] {
        guard case .object(let o) = self else {
            if let t = text { return [(label: prefix, text: t)] }
            return []
        }
        let head = ["engine", "mode", "want", "kind", "uses_entity", "entity_tokens",
                    "request", "parsing", "detail_hop", "paging"]
        let keys = o.keys.sorted { a, b in
            let ia = head.firstIndex(of: a) ?? head.count
            let ib = head.firstIndex(of: b) ?? head.count
            return ia == ib ? a < b : ia < ib
        }
        var out: [(label: String, text: String)] = []
        for k in keys {
            guard let v = o[k] else { continue }
            let label = prefix.isEmpty ? k : prefix + "." + k
            if case .object = v {
                out.append(contentsOf: v.lines(prefix: label))
            } else if let t = v.text {
                out.append((label: label, text: t))
            }
        }
        return out
    }
}

/// `GET /api/sources/:id/logs?limit=&offset=` — the run history beyond the
/// detail's latest 20.
struct SourceLogsEnvelope: Decodable {
    let data: [SourceRunRow]?
    let page: SourcePageInfo?
}

struct SourceNoticeCount: Decodable, Hashable {
    let kind: String?
    let count: Int?
    let latest_at: String?
}

struct SourceNoticeLatest: Decodable, Hashable {
    let kind: String?
    let title: String?
    let fetched_at: String?
    let uid: String?
    let properties: [String: AnyCodable]?
}

struct SourceDetailNotices: Decodable, Hashable {
    let counts: [SourceNoticeCount]?
    let latest: [SourceNoticeLatest]?
}

struct SourceRunRow: Decodable, Hashable {
    let id: Int?
    let timestamp: String?
    let status: String?
    let records_fetched: Int?
    let stored: Int?
    let duration_ms: Double?
    let error: String?
    let bytes_fetched: Double?
}

struct SourceDetailRuns: Decodable, Hashable {
    let recent: [SourceRunRow]?
    let shown: Int?
    let total: Int?
}

struct SourceDetailPacing: Decodable, Hashable {
    let host: String?
    let min_gap_ms: Double?
}

/// One other collector a source is also listed under, with the publisher's
/// own label behind it (`/api/sources/:id/detail` -> `also_listed_under`).
struct SourceAlsoListedUnder: Decodable, Hashable {
    let collector: String?
    let label: String?
    let basis: String?
}

struct SourceDetailEnvelope: Decodable {
    let registry: SourceDetailRegistry?
    let also_listed_under: [SourceAlsoListedUnder]?
    let schedule: SourceDetailSchedule?
    let status: SourceDetailStatus?
    let data: SourceDetailData?
    let notices: SourceDetailNotices?
    let runs: SourceDetailRuns?
    let pacing: SourceDetailPacing?
    /// The declared mechanism: for an hpengine row its request, parsing,
    /// detail hop and paging; for anything else the engine and a note.
    let engine: SourceJSON?
    /// Newer servers also publish the layer id at the top level.
    let layer_id: String?
    let records_geocoded: Int?
}

// ── GET /api/sources/:id/summary ───────────────────────────────────────────

/// A small-model summary built only from measured facts. On any model failure
/// the server answers `error` (and the facts) instead of prose — never
/// invented text — so `summary == nil` with an `error` is a normal state.
struct SourceSummaryResponse: Decodable {
    let summary: String?
    let result_type: String?
    let caveats: [String]?
    let model: String?
    let cached: Bool?
    let generated_at: String?
    let error: String?
    let http_status: Int?
    let facts_used: Int?
}

// ── GET/PUT /api/sources/:id/settings ──────────────────────────────────────

struct SourceSettingRow: Decodable, Identifiable, Hashable {
    let key: String
    let label: String?
    let help: String?
    let unit: String?
    let lo: Double?
    let hi: Double?
    let defaultValue: Double?
    let default_basis: String?
    let value: Double?
    let enabled: Bool?
    let configured: Bool?
    let effective: Double?
    let updated_at: String?
    let updated_by: String?

    var id: String { key }

    private enum CodingKeys: String, CodingKey {
        case key, label, help, unit
        case lo = "min"
        case hi = "max"
        case defaultValue = "default"
        case default_basis, value, enabled, configured, effective, updated_at, updated_by
    }
}

struct SourceSettingsEnvelope: Decodable {
    let can_write: Bool?
    let settings: [SourceSettingRow]?
}

// ── GET /api/sources/cadence ───────────────────────────────────────────────

struct CadencePolicy: Decodable, Hashable {
    let global_interval_sec: Int?
    let min_interval_sec: Int?
    let max_interval_sec: Int?
    let realtime_max_sec: Int?
    let mode: String?
}

struct CadenceEstimate: Decodable, Hashable {
    let scheduled_rows: Int?
    let realtime_exempt_rows: Int?
    let runs_per_day_declared: Int?
    let runs_per_day_effective: Int?
    let fastest_effective_sec: Int?
    let slowest_effective_sec: Int?
}

struct CadenceEnvelope: Decodable {
    let policy: CadencePolicy?
    let source: String?
    let updated_at: String?
    let updated_by: String?
    let estimate: CadenceEstimate?
    /// From the server's own operator gate (`opgate_check`), as the settings
    /// route's `can_write`; nil from an older server = not offered.
    let can_write: Bool?
}

// ── Formatting helpers shared by the source screens ────────────────────────

enum SourceFormat {
    /// The scheduler's cadence policy for a row (`schedule.policy`). "realtime"
    /// is a row declared at or below `sched.realtime_max_sec`: a global
    /// interval does not apply to it.
    static func policy(_ mode: String?) -> String {
        switch mode ?? "" {
        case "", "declared": return "declared"
        case "global":   return "global (system-wide interval)"
        case "clamped":  return "clamped (floor/ceiling)"
        case "realtime": return "real-time (exempt from the global interval)"
        case let other: return other
        }
    }

    /// "every 6 h" / "every 90 s" / "on demand".
    static func interval(_ seconds: Double?) -> String {
        guard let s = seconds, s > 0 else { return "on demand" }
        let n = Int(s)
        if n % 86400 == 0 { return "every \(n / 86400) d" }
        if n % 3600 == 0 { return "every \(n / 3600) h" }
        if n % 60 == 0 { return "every \(n / 60) min" }
        return "every \(n) s"
    }

    /// "1,234" with the locale's grouping; "—" when not measured.
    static func count(_ n: Int?) -> String {
        guard let n else { return "—" }
        return n.formatted()
    }
}

/// Reads the explanation out of a `collector-*-notice` / fetch-failure
/// record's `properties`: why it fired and what to do about it, plus the HTTP
/// status and TLS cause the engine measured when it carries them. Nothing is
/// composed beyond what the server wrote; an empty result means the record
/// carried none of those fields.
enum NoticeText {
    static func detail(from props: [String: AnyCodable]?) -> [(label: String, text: String)] {
        guard let p = props else { return [] }
        var out: [(label: String, text: String)] = []
        func read(_ key: String) -> String? {
            guard let v = p[key]?.value else { return nil }
            if let s = v as? String { return s.isEmpty ? nil : s }
            if let i = v as? Int { return String(i) }
            if let d = v as? Double { return String(d) }
            if let b = v as? Bool { return b ? "yes" : "no" }
            return nil
        }
        for key in ["reason", "note", "error", "message", "outcome"] {
            if let t = read(key) { out.append((label: key, text: t)); break }
        }
        if let t = read("http_status") { out.append((label: "http status", text: t)) }
        if let t = read("tls_cause") { out.append((label: "tls cause", text: t)) }
        if let t = read("tls_detail") { out.append((label: "tls detail", text: t)) }
        if let t = read("remedy") { out.append((label: "remedy", text: t)) }
        return out
    }

    /// Short label for a notice record type.
    static func label(forKind rt: String?) -> String {
        guard var t = rt else { return "notice" }
        switch t {
        case "collector-status-notice":     return "needs credential"
        case "collector-truncation-notice": return "truncated"
        case "collector-fetch-failure",
             "collector-fetch-error":       return "fetch failed"
        case "collector-shape-notice":      return "unexpected shape"
        default:
            if t.hasPrefix("collector-") { t.removeFirst("collector-".count) }
            if t.hasSuffix("-notice") { t.removeLast("-notice".count) }
            return t.replacingOccurrences(of: "-", with: " ")
        }
    }
}
