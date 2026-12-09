import Foundation

// ── Collector TTLs, station merges, report template ────────────────────────
// Operator routes (RG_OPERATOR in core/routes.c) for the first two; the
// report template is a tenant route (any member reads, owner/admin writes).

extension API {
    // MARK: Collector TTLs

    /// Every stored per-source cache TTL plus the cache's bounds.
    func collectorTtls() async throws -> CollectorTtlListEnvelope {
        try await get("/api/admin/collector-ttls")
    }

    /// Set a source's TTL (milliseconds). Out of range is a 400, never a clamp.
    func collectorTtlSet(key: String, ttlMs: Int) async throws -> CollectorTtlOneEnvelope {
        let body = try JSONSerialization.data(withJSONObject: ["ttl_ms": ttlMs])
        return try await put("/api/admin/collector-ttls/\(API.pathEscape(key))", body: body)
    }

    /// Delete the stored row; the default applies afterwards. 404 when the key
    /// has no row.
    func collectorTtlReset(key: String) async throws {
        try await delete("/api/admin/collector-ttls/\(API.pathEscape(key))")
    }

    // MARK: Station merges

    /// One page of verdicts. `status` is pending | approved | rejected | all.
    func stationMerges(status: String, limit: Int = 100,
                       offset: Int = 0) async throws -> StationMergeListEnvelope {
        try await get("/api/admin/station-merges", query: [
            URLQueryItem(name: "status", value: status),
            URLQueryItem(name: "limit", value: String(limit)),
            URLQueryItem(name: "offset", value: String(offset)),
        ])
    }

    /// Approve or reject one verdict. `note` (max 500 bytes) goes to the audit
    /// chain; with no note the body is empty, as the web client sends it.
    func stationMergeDecide(id: String, approve: Bool,
                            note: String?) async throws -> StationMergeDecisionEnvelope {
        var body: Data? = nil
        if let note, !note.isEmpty {
            body = try JSONSerialization.data(withJSONObject: ["note": note])
        }
        let verb = approve ? "approve" : "reject"
        return try await post("/api/admin/station-merges/\(API.pathEscape(id))/\(verb)",
                              body: body)
    }

    // MARK: Report template

    func reportTemplate() async throws -> ReportTemplateEnvelope {
        try await get("/api/reports/template")
    }

    /// Owner/admin only (403 otherwise). All four fields are sent, as the web
    /// client does; an empty string clears a field.
    func reportTemplateSet(classification: String, headerNote: String,
                           footerMd: String, logoUrl: String) async throws -> ReportTemplateEnvelope {
        let obj: [String: String] = [
            "classification": classification,
            "header_note": headerNote,
            "footer_md": footerMd,
            "logo_url": logoUrl,
        ]
        let body = try JSONSerialization.data(withJSONObject: obj)
        return try await put("/api/reports/template", body: body)
    }

    /// Message for a failed admin call. A 403 names the likely cause; the
    /// server's own body is always kept.
    static func adminErrorMessage(_ error: Error, forbiddenHint: String) -> String {
        if case APIError.http(403, let body) = error {
            return "\(forbiddenHint) (HTTP 403: \(body.prefix(200)))"
        }
        return error.localizedDescription
    }
}
