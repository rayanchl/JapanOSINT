import Foundation

// Codable mirrors of the backend's progress_tracker snapshot + entity API.
// All fields optional/tolerant — the snapshot grows across pipeline phases.

struct SearchStartResponse: Codable, Sendable {
    let request_id: String
    /// The capability for GET /api/search/stream/:id?key=<stream_key>
    /// (core/searchapi.c ~211-215). The stream route is pre-auth, and this —
    /// not the request_id, which share links carry — is what proves the
    /// reader owns the run. Optional: an older server sends none.
    let stream_key: String?
    let status: String?
    let query: String?
}

struct SuggestEnvelope: Codable, Sendable {
    let suggestions: [String]
    /// Present when the server answered from its retrieval arm (history,
    /// saved searches, service index) rather than an LLM completion.
    let meta: SuggestMeta?
    /// Where each suggestion came from (core/suggest.h), retrieval arm only.
    let items: [SuggestItem]?
}
struct SuggestMeta: Codable, Sendable {
    let retrieval: String?
    let candidates: Int?
    let shown: Int?
    let cut_at: Int?
    let truncated: Bool?
    /// "not_requested (…)", "included", or "requested, nothing usable returned".
    let llm: String?
}
struct SuggestItem: Codable, Sendable {
    let text: String
    /// "history" | "saved" | "service" | "llm" — "llm" is an AI suggestion,
    /// only ever present on an `expand=1` answer.
    let source: String?
}

struct EntityRef: Codable, Hashable, Sendable, Identifiable {
    let value: String
    let type: String
    let discovered_by: String?
    var id: String { "\(type)|\(value)" }
}

struct ServiceProgress: Codable, Hashable, Sendable, Identifiable {
    let name: String
    let status: String
    let results_count: Int?
    let status_message: String?
    /// The entity value this service was queried for (single string from the
    /// snapshot, e.g. "45.54.4.45"). Used to cross-link entities ↔ services.
    let entities: String?
    /// True when this service ran in a follow-up round (current_round > 0).
    let is_followup: Bool?
    /// The engine's own clock readings for the row's latest dispatch
    /// (core/progress.c): wall ms when it went running / left running, and the
    /// monotonic elapsed ms. nil = not measured (never estimated here).
    let started_at_ms: Double?
    let finished_at_ms: Double?
    let elapsed_ms: Double?
    /// The sources this service is asking at the snapshot instant.
    let querying: [ServiceQuerying]?
    let sources_finished: Int?
    var id: String { name }

    var isTimedRunning: Bool { status == "running" && started_at_ms != nil && finished_at_ms == nil }
    /// The source to name in "querying <source>": a platform family lists its
    /// members, so the row's own id is dropped when a member is in flight.
    var queryingSourceIDs: [String] {
        let ids = (querying ?? []).map(\.source_id)
        let inner = ids.filter { $0 != name }
        return inner.isEmpty ? ids : inner
    }

    /// User-facing label for the service queue. The internal `name`
    /// (e.g. `JP_CORPUS_LOOKUP`) is the dispatch/dedup key and never changes;
    /// this only affects what's shown. JP_CORPUS_LOOKUP is the always-on local
    /// corpus + entity-graph search, surfaced to users as "DB SEARCH".
    var displayName: String {
        name == "JP_CORPUS_LOOKUP" ? "DB SEARCH" : name
    }
}

/// One source a running service is querying (services[].querying[]).
struct ServiceQuerying: Codable, Hashable, Sendable {
    let source_id: String
    let started_at_ms: Double?
    let elapsed_ms: Double?
}

/// One entity a paused run proposes for its next round (snapshot.review).
struct ReviewEntity: Codable, Hashable, Sendable, Identifiable {
    let value: String
    let type: String
    let discovered_by: String?
    let services: [String]?
    var id: String { "\(type)|\(value.lowercased())" }
}

/// Present only while a run that opted into entity review is paused.
struct ReviewRequest: Codable, Hashable, Sendable {
    let round: Int?
    let entities: [ReviewEntity]?
    let deadline_at_ms: Double?
    let actions: [String]?
}

/// POST /api/search/:id/review's answer.
struct ReviewResponse: Codable, Sendable {
    let success: Bool?
    let action: String?
    let entities_kept: Int?
}

/// One underlying source/provider a service hit (results.services[].sources[]).
/// e.g. DB SEARCH → each matched corpus source; WEATHER_SERVICE → "open_meteo";
/// IP_GEOLOCATION → "ip-api.com". `status` is "ok" | "error" | "empty".
struct ServiceSource: Codable, Hashable, Sendable, Identifiable {
    let name: String
    let status: String?
    let records: Int?
    let detail: String?
    var id: String { name }

    enum CodingKeys: String, CodingKey { case name, status, records, detail }
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        name = (try? c.decode(String.self, forKey: .name)) ?? "?"
        status = try? c.decode(String.self, forKey: .status)
        records = try? c.decode(Int.self, forKey: .records)
        detail = try? c.decode(String.self, forKey: .detail)
    }
    init(name: String, status: String?, records: Int?, detail: String?) {
        self.name = name; self.status = status; self.records = records; self.detail = detail
    }
    var ok: Bool { (status ?? "ok") == "ok" }
}

struct ServiceResult: Codable, Hashable, Sendable, Identifiable {
    let name: String
    let entity: String?
    let success: Bool?
    let confidence: Double?
    /// The server sends `data` as an arbitrary JSON value (often a nested
    /// object), not a string. Decode tolerantly: keep a string as-is,
    /// otherwise re-serialize whatever JSON arrived so a shape change here
    /// can never throw and drop the whole snapshot.
    let data: String?
    let error: String?
    /// Underlying sources/providers this service call hit.
    let sources: [ServiceSource]?
    var id: String { "\(name)|\(entity ?? "")" }

    enum CodingKeys: String, CodingKey {
        case name, entity, success, confidence, data, error, sources
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        name = (try? c.decode(String.self, forKey: .name)) ?? ""
        entity = try? c.decode(String.self, forKey: .entity)
        success = try? c.decode(Bool.self, forKey: .success)
        confidence = try? c.decode(Double.self, forKey: .confidence)
        error = try? c.decode(String.self, forKey: .error)
        sources = try? c.decode([ServiceSource].self, forKey: .sources)
        if let s = try? c.decode(String.self, forKey: .data) {
            data = s
        } else if let raw = try? c.decode(JSONValue.self, forKey: .data) {
            data = raw.jsonString
        } else {
            data = nil
        }
    }
}

/// Minimal tolerant JSON value — lets us accept (and re-serialize) any shape
/// the backend sends for loosely-typed fields without failing the decode.
enum JSONValue: Codable, Hashable, Sendable {
    case string(String), number(Double), bool(Bool)
    case object([String: JSONValue]), array([JSONValue]), null

    init(from decoder: Decoder) throws {
        let c = try decoder.singleValueContainer()
        if c.decodeNil() { self = .null }
        else if let v = try? c.decode(Bool.self) { self = .bool(v) }
        else if let v = try? c.decode(Double.self) { self = .number(v) }
        else if let v = try? c.decode(String.self) { self = .string(v) }
        else if let v = try? c.decode([String: JSONValue].self) { self = .object(v) }
        else if let v = try? c.decode([JSONValue].self) { self = .array(v) }
        else { self = .null }
    }
    func encode(to encoder: Encoder) throws {
        var c = encoder.singleValueContainer()
        switch self {
        case .string(let v): try c.encode(v)
        case .number(let v): try c.encode(v)
        case .bool(let v):   try c.encode(v)
        case .object(let v): try c.encode(v)
        case .array(let v):  try c.encode(v)
        case .null:          try c.encodeNil()
        }
    }
    var jsonString: String {
        guard let d = try? JSONEncoder().encode(self),
              let s = String(data: d, encoding: .utf8) else { return "" }
        return s
    }
}

struct ResultsBlob: Codable, Hashable, Sendable {
    let synthesis: String?
    let services: [ServiceResult]?

    enum CodingKeys: String, CodingKey { case synthesis, services }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        synthesis = try? c.decode(String.self, forKey: .synthesis)
        // Never let a malformed service entry throw away the whole snapshot.
        services = try? c.decode([ServiceResult].self, forKey: .services)
    }
}

/// One failure or notice from a named pipeline stage.
///
/// The backend (native/core/progress.c) records these whenever an LLM call
/// returns nothing usable — analysis, each follow-up round, synthesis — and
/// whenever it falls back to a degraded path. Before this existed, a search
/// whose LLM never fired walked every phase to `completed` at 100% and was
/// indistinguishable from one that worked: the synthesis read "Investigated
/// … 0 returned data" with nothing anywhere saying *why*. That is the same
/// silent-success failure the house rules forbid on the collector side, and
/// rendering it faithfully is the client's half of the fix.
///
/// `severity` is `"error"` or `"notice"`. A notice is informational (the
/// service catalogue was bounded to fit the prompt); an error means a stage
/// produced no output and the run continued on a fallback.
struct StageError: Codable, Hashable, Sendable, Identifiable {
    let stage: String
    let code: String
    let detail: String?
    let severity: String?
    let timestamp: Double?

    var id: String { "\(stage)|\(code)|\(timestamp ?? 0)" }
    var isError: Bool { (severity ?? "error") == "error" }

    /// Human wording for the codes pipeline.c emits. Unknown codes fall back
    /// to the raw code so a new one is never hidden behind a blank.
    var headline: String {
        switch code {
        case "llm_unreachable":        return "The analysis model was unreachable"
        case "llm_timeout":            return "The analysis model timed out"
        case "llm_bad_request":        return "The analysis model rejected the request"
        case "llm_empty":              return "The analysis model returned nothing usable"
        case "no_entities_extracted":  return "No entities could be extracted"
        case "service_catalogue_bounded": return "Service catalogue was trimmed to fit"
        default:                       return code.replacingOccurrences(of: "_", with: " ")
        }
    }

    var stageLabel: String {
        switch stage {
        case "analysis":          return "Analysis"
        case "services_assigned": return "Service assignment"
        case "synthesis":         return "Synthesis"
        default:
            if stage.hasPrefix("round_") { return "Follow-up " + stage.dropFirst(6) }
            return stage.replacingOccurrences(of: "_", with: " ").capitalized
        }
    }
}

struct SearchSnapshot: Codable, Hashable, Sendable {
    let request_id: String
    let query: String?
    let phase: String?
    let progress_percent: Double?
    let gpt_thinking: String?
    let entities: [EntityRef]?
    let discovered_entities: [EntityRef]?
    let services: [ServiceProgress]?
    let current_round: Int?
    let max_rounds: Int?
    let results: ResultsBlob?
    let done: Bool?
    /// True when any stage errored and the run finished on a fallback. A
    /// degraded `completed` run must never be presented as a completed
    /// investigation — see `StageError`.
    let degraded: Bool?
    let stage_errors: [StageError]?
    /// Wall ms the snapshot was taken; elapsed figures tick from here.
    let snapshot_at_ms: Double?
    let awaiting_user_action: Bool?
    let review_enabled: Bool?
    let review: ReviewRequest?

    /// Errors only — the notices are context, not a verdict.
    var stageFailures: [StageError] { (stage_errors ?? []).filter(\.isError) }
    var isDegraded: Bool { degraded == true || !stageFailures.isEmpty }
}

struct EntityHit: Codable, Hashable, Sendable, Identifiable {
    let entity_id: String
    let type: String
    let value: String
    let mention_count: Int?
    var id: String { entity_id }
}
/// `/api/entities/search` keeps its row array under `results` and now adds a
/// `page` block with a MEASURED `total`, the same envelope the intel and
/// timeline routes use. The cap is 100; before the envelope existed, "100
/// results" and "the first 100 of 4,000" were the same reply. Optional so a
/// pre-envelope server still decodes.
struct EntitySearchPage: Codable, Sendable {
    let limit: Int?
    let total: Int?
}
struct EntitySearchEnvelope: Codable, Sendable {
    let results: [EntityHit]
    let page: EntitySearchPage?
}

struct EntityProfile: Codable, Hashable, Sendable {
    let entity_id: String
    let type: String
    let value: String
    let name_ja: String?
    let name_romaji: String?
    let aliases: [String]?
    let mention_count: Int?
    let first_seen_at: String?
    let last_seen_at: String?
}

// The old `EntityGraph` / `EntityNode` / `EntityEdge` shape lived here, fed
// by `API.entityGraph(_:_:depth:)`, which no view called. The live graph is
// `API.entityEgoGraph` → `EntityEgoGraph` (Models+Roadmap.swift), which also
// carries the `meta` that says whether the picture was truncated. Two
// decoders for one route is how a call site quietly gets the poorer one, so
// the dead copy is gone.

struct EntityMention: Codable, Hashable, Sendable, Identifiable {
    let item_uid: String
    let source_id: String?
    let surface: String?
    let field: String?
    let title: String?
    let summary: String?
    let link: String?
    let published_at: String?
    let created_at: String?
    var id: String { "\(item_uid)|\(field ?? "")" }
}
struct MentionsEnvelope: Codable, Sendable { let mentions: [EntityMention] }
