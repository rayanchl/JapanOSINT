import Foundation

// ── Operator / tenant admin models ─────────────────────────────────────────
// Collector TTLs (core/collector_ttl.c), station-merge review
// (core/station_merges.c) and the workspace report template
// (core/report_template.c). Field names are the server's, verbatim.

// MARK: Collector TTLs

/// One row of `GET /api/admin/collector-ttls` (also the `data` of
/// `GET/PUT /api/admin/collector-ttls/:key` and of a DELETE).
struct CollectorTtlRow: Decodable, Identifiable, Hashable {
    let key: String
    let ttlMs: Int
    /// "user" (a stored row) or "default".
    let source: String
    /// Epoch seconds, null for the default.
    let updatedAt: Double?
    let updatedBy: String?
    /// False when no registered source has this id.
    let registered: Bool?
    /// False when the stored value is outside the cache's own clamp.
    let inRange: Bool?

    var id: String { key }

    enum CodingKeys: String, CodingKey {
        case key
        case ttlMs = "ttl_ms"
        case source
        case updatedAt = "updated_at"
        case updatedBy = "updated_by"
        case registered
        case inRange = "in_range"
    }
}

struct CollectorTtlMeta: Decodable {
    let defaultTtlMs: Int
    let minTtlMs: Int
    let maxTtlMs: Int
    let applies: String?
    let count: Int?

    enum CodingKeys: String, CodingKey {
        case defaultTtlMs = "default_ttl_ms"
        case minTtlMs = "min_ttl_ms"
        case maxTtlMs = "max_ttl_ms"
        case applies
        case count
    }
}

/// `GET /api/admin/collector-ttls` — every stored row (not paged) + bounds.
struct CollectorTtlListEnvelope: Decodable {
    let data: [CollectorTtlRow]
    let meta: CollectorTtlMeta
}

/// `PUT /api/admin/collector-ttls/:key`.
struct CollectorTtlOneEnvelope: Decodable {
    let data: CollectorTtlRow
}

// MARK: Station merges

/// One LLM-judge verdict on a station pair.
struct StationMerge: Decodable, Identifiable, Hashable {
    let id: String
    let uidA: String?
    let uidB: String?
    let same: Bool
    let confidence: Double?
    let reason: String?
    let decidedAt: String?
    let status: String
    let model: String?
    let reviewedBy: String?
    let reviewedAt: String?
    let nameA: String?
    let nameB: String?
    let distM: Double?
    /// Will merge on the clusterer's next run (same AND approved).
    let applied: Bool

    enum CodingKeys: String, CodingKey {
        case id
        case uidA = "uid_a"
        case uidB = "uid_b"
        case same
        case confidence
        case reason
        case decidedAt = "decided_at"
        case status
        case model
        case reviewedBy = "reviewed_by"
        case reviewedAt = "reviewed_at"
        case nameA = "name_a"
        case nameB = "name_b"
        case distM = "dist_m"
        case applied
    }
}

struct StationMergePage: Decodable {
    let limit: Int
    let offset: Int
    let count: Int
    /// -1 when the server could not count.
    let total: Int
    let hasMore: Bool

    enum CodingKeys: String, CodingKey {
        case limit, offset, count, total
        case hasMore = "has_more"
    }
}

struct StationMergeCounts: Decodable {
    let pending: Int
    let approved: Int
    let rejected: Int
}

struct StationMergeMeta: Decodable {
    let status: String?
    let counts: StationMergeCounts?
    let judgeEnabled: Bool?
    let judgeBudgetPerRun: Int?
    let applies: String?

    enum CodingKeys: String, CodingKey {
        case status, counts, applies
        case judgeEnabled = "judge_enabled"
        case judgeBudgetPerRun = "judge_budget_per_run"
    }
}

/// `GET /api/admin/station-merges?status=&limit=&offset=`.
struct StationMergeListEnvelope: Decodable {
    let data: [StationMerge]
    let page: StationMergePage?
    let meta: StationMergeMeta?
}

/// `POST /api/admin/station-merges/:id/approve|reject`.
struct StationMergeDecisionEnvelope: Decodable {
    let data: StationMerge?
}

// MARK: Report template

struct ReportTemplate: Decodable {
    let classification: String
    let headerNote: String
    let footerMd: String
    let logoUrl: String
    let present: Bool
    let updatedAt: String?

    enum CodingKeys: String, CodingKey {
        case classification
        case headerNote = "header_note"
        case footerMd = "footer_md"
        case logoUrl = "logo_url"
        case present
        case updatedAt = "updated_at"
    }
}

struct ReportTemplateMeta: Decodable {
    let tenantId: String?
    let role: String?
    let canWrite: Bool
    /// Byte limit per field name (`classification`, `header_note`,
    /// `footer_md`, `logo_url`).
    let limits: [String: Int]
    let logoUrlRule: String?

    enum CodingKeys: String, CodingKey {
        case tenantId = "tenant_id"
        case role
        case canWrite = "can_write"
        case limits
        case logoUrlRule = "logo_url_rule"
    }
}

/// `GET/PUT /api/reports/template`.
struct ReportTemplateEnvelope: Decodable {
    let data: ReportTemplate
    let meta: ReportTemplateMeta
}
