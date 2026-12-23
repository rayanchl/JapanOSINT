import Foundation

// Admin panel tools added to the iOS dashboard: the pagination survey, the
// audit log / chain verification and the server status screens.

// ── Pagination survey (/api/admin/pagination) ───────────────────────────────

struct PaginationJob: Decodable, Identifiable, Hashable {
    let jobId: String
    let state: String
    let message: String?
    let candidates: Int?
    let probed: Int?
    let paginates: Int?
    let ignoresOffset: Int?
    let alreadyComplete: Int?
    let errors: Int?
    let startedAt: Double?
    let endedAt: Double?

    var id: String { jobId }
    var isRunning: Bool { state == "running" || state == "started" || state == "queued" }

    private enum K: String, CodingKey {
        case jobId = "job_id", state, message, candidates, probed, paginates
        case ignoresOffset = "ignores_offset", alreadyComplete = "already_complete"
        case errors, startedAt = "started_at", endedAt = "ended_at"
    }

    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        jobId = try c.decode(String.self, forKey: .jobId)
        state = try c.decodeIfPresent(String.self, forKey: .state) ?? "unknown"
        message = try c.decodeIfPresent(String.self, forKey: .message)
        candidates = try c.decodeIfPresent(Int.self, forKey: .candidates)
        probed = try c.decodeIfPresent(Int.self, forKey: .probed)
        paginates = try c.decodeIfPresent(Int.self, forKey: .paginates)
        ignoresOffset = try c.decodeIfPresent(Int.self, forKey: .ignoresOffset)
        alreadyComplete = try c.decodeIfPresent(Int.self, forKey: .alreadyComplete)
        errors = try c.decodeIfPresent(Int.self, forKey: .errors)
        startedAt = try c.decodeIfPresent(Double.self, forKey: .startedAt)
        endedAt = try c.decodeIfPresent(Double.self, forKey: .endedAt)
    }
}

struct PaginationJobsEnvelope: Decodable {
    let data: [PaginationJob]
    let candidatesNow: Int?

    private enum K: String, CodingKey { case data, candidatesNow = "candidates_now" }

    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        data = c.lossyArray(PaginationJob.self, forKey: .data)
        candidatesNow = try c.decodeIfPresent(Int.self, forKey: .candidatesNow)
    }
}

struct PaginationStartResult: Decodable {
    let jobId: String?
    let candidates: Int?
    let note: String?
    let state: String?

    private enum K: String, CodingKey {
        case jobId = "job_id", candidates, note, state
    }
}

// ── Audit log (/api/audit) ──────────────────────────────────────────────────

struct AuditEntry: Decodable, Identifiable, Hashable {
    let entryId: String?
    let userId: String?
    let action: String?
    let target: String?
    let ts: String?
    let ip: String?
    let ua: String?
    let rowHash: String?
    let chainSeq: Int?

    var id: String { entryId ?? "\(chainSeq ?? 0)-\(ts ?? "")" }

    private enum K: String, CodingKey {
        case entryId = "id", userId = "user_id", action, target, ts, ip, ua
        case rowHash = "row_hash", chainSeq = "chain_seq"
    }

    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        entryId = try c.decodeIfPresent(String.self, forKey: .entryId)
        userId = try c.decodeIfPresent(String.self, forKey: .userId)
        action = try c.decodeIfPresent(String.self, forKey: .action)
        target = try c.decodeIfPresent(String.self, forKey: .target)
        ts = try c.decodeIfPresent(String.self, forKey: .ts)
        ip = try c.decodeIfPresent(String.self, forKey: .ip)
        ua = try c.decodeIfPresent(String.self, forKey: .ua)
        rowHash = try c.decodeIfPresent(String.self, forKey: .rowHash)
        chainSeq = try c.decodeIfPresent(Int.self, forKey: .chainSeq)
    }
}

struct AuditListEnvelope: Decodable {
    let data: [AuditEntry]
    let page: OffsetPage?

    private enum K: String, CodingKey { case data, page }

    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: K.self)
        data = c.lossyArray(AuditEntry.self, forKey: .data)
        page = try c.decodeIfPresent(OffsetPage.self, forKey: .page)
    }
}

struct AuditVerify: Decodable {
    let ok: Bool?
    let count: Int?
    let brokenAt: Int?
    let brokenId: String?
    let reason: String?
    let unchained: Int?
    let tip: String?
    let keyed: Bool?
    let keyedRows: Int?
    let unkeyedRows: Int?
    let integrityNote: String?

    private enum K: String, CodingKey {
        case ok, count, brokenAt, brokenId, reason, unchained, tip, keyed
        case keyedRows = "keyed_rows", unkeyedRows = "unkeyed_rows"
        case integrityNote = "integrity_note"
    }
}

struct ServerHealthBody: Decodable {
    let status: String?
    let timestamp: String?
}

// ── Capability JSON (arbitrary nested objects/arrays/bools) ─────────────────

/// Type-safe decoding for the `/…/capabilities` answers, which mix booleans,
/// numbers, strings, arrays and nested objects. `null` stays explicit so the
/// renderer shows "—" instead of dropping the field.
indirect enum AdminJSON: Decodable {
    case null
    case bool(Bool)
    case number(Double)
    case string(String)
    case array([AdminJSON])
    case object([String: AdminJSON])

    init(from decoder: Decoder) throws {
        let c = try decoder.singleValueContainer()
        if c.decodeNil() { self = .null }
        else if let b = try? c.decode(Bool.self) { self = .bool(b) }
        else if let d = try? c.decode(Double.self) { self = .number(d) }
        else if let s = try? c.decode(String.self) { self = .string(s) }
        else if let a = try? c.decode([AdminJSON].self) { self = .array(a) }
        else if let o = try? c.decode([String: AdminJSON].self) { self = .object(o) }
        else { self = .null }
    }
}
