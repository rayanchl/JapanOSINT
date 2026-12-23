import Foundation

// Operator-tool routes for the iOS admin dashboard: pagination survey, audit
// log / chain verification, Prometheus metrics text and the server
// capability JSON objects.

extension API {
    // ── Prometheus text (/api/metrics) ─────────────────────────────────────

    /// `/api/metrics` answers Prometheus text, not JSON. This reads it over the
    /// same authenticated request path and returns `{metric: value}`.
    func metrics() async throws -> [String: Double] {
        let data = try await request(try makeURL("/api/metrics"))
        let text = String(decoding: data, as: UTF8.self)
        return API.parsePrometheusMetrics(text)
    }

    static func parsePrometheusMetrics(_ text: String) -> [String: Double] {
        var out: [String: Double] = [:]
        for raw in text.split(separator: "\n") {
            let line = raw.trimmingCharacters(in: .whitespaces)
            if line.isEmpty || line.hasPrefix("#") { continue }
            let parts = line.split(whereSeparator: { $0 == " " || $0 == "\t" })
            guard parts.count >= 2, let v = Double(parts[1]) else { continue }
            out[String(parts[0])] = v
        }
        return out
    }

    // ── Pagination survey (/api/admin/pagination) ──────────────────────────

    func paginationJobs() async throws -> PaginationJobsEnvelope {
        try await get("/api/admin/pagination/jobs")
    }

    /// POST /api/admin/pagination/probe — nil/0 asks for the whole survey by
    /// name (?all=1); a positive limit probes the first N candidates.
    func startPaginationProbe(limit: Int?) async throws -> PaginationStartResult {
        var q: [URLQueryItem] = []
        if let limit, limit > 0 {
            q.append(URLQueryItem(name: "limit", value: String(limit)))
        } else {
            q.append(URLQueryItem(name: "all", value: "1"))
        }
        let url = try makeURL("/api/admin/pagination/probe", query: q)
        let data = try await request(url, method: "POST", body: Data("{}".utf8), timeout: 15)
        do { return try JSONDecoder().decode(PaginationStartResult.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    func cancelPaginationJob(_ id: String) async throws -> OkResult {
        let url = try makeURL("/api/admin/pagination/jobs/\(API.pathEscape(id))")
        let data = try await request(url, method: "DELETE", timeout: 15)
        do { return try JSONDecoder().decode(OkResult.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    // ── Audit log (/api/audit) ─────────────────────────────────────────────

    /// `scope == "platform"` reads the operator chain (needs the operator
    /// allowlist); nil/workspace reads the active workspace chain.
    func auditList(scope: String? = nil, limit: Int = 100, offset: Int = 0) async throws -> AuditListEnvelope {
        var q = [
            URLQueryItem(name: "limit", value: String(limit)),
            URLQueryItem(name: "offset", value: String(offset)),
        ]
        if scope == "platform" { q.append(URLQueryItem(name: "scope", value: "platform")) }
        return try await get("/api/audit", query: q)
    }

    func auditVerify(scope: String? = nil) async throws -> AuditVerify {
        let q: [URLQueryItem] = scope == "platform"
            ? [URLQueryItem(name: "scope", value: "platform")] : []
        return try await get("/api/audit/verify", query: q)
    }

    // ── Server status / capabilities ───────────────────────────────────────

    func healthBody() async throws -> ServerHealthBody {
        let data = try await health()
        do { return try JSONDecoder().decode(ServerHealthBody.self, from: data) }
        catch { throw APIError.decoding(error) }
    }

    /// Any JSON object route (capabilities answers nested objects, arrays and
    /// booleans). Decoded to AdminJSON so the view can format it structurally.
    func jsonObject(_ path: String) async throws -> [String: AdminJSON] {
        try await get(path)
    }
}
