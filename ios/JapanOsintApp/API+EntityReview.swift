import Foundation

// ── Entity merge-review queue ──────────────────────────────────────────────
// `core/entity_review.{c,h}`: the entity resolver merges two entities on its
// own only when the LLM judge says "same" AND they share an exact identifier
// (法人番号, email, phone, URL…). Every other "same" verdict waits here as
// `pending` for a person; approving performs the union, rejecting closes it.
//
// Routes (served by core/httpd.c / core/routes.c):
//   GET  /api/entities/merge-review?status=&limit=&offset=
//   POST /api/entities/merge-review/approve   {"entity_a":…,"entity_b":…}
//   POST /api/entities/merge-review/reject    {"entity_a":…,"entity_b":…}
// Listing is open to any workspace member (route `RG_TENANT`): a platform
// operator sees every pair, anyone else only pairs whose entities are shared
// or their own workspace's (the server decides, not the app). Approve and
// reject are platform-operator only (`RG_OPERATOR`, core/routes.c); a 2xx
// answers `{"ok":true,"entity_a","entity_b","status":"approved"|"rejected"}`.

extension API {
    /// One page of the queue, newest first. `status` is pending | approved |
    /// rejected, or nil for all. `meta.total` always says how many match.
    func entityMergeReview(status: String?, limit: Int = 50,
                           offset: Int = 0) async throws -> EntityMergeReviewEnvelope {
        var q = [URLQueryItem(name: "limit", value: String(limit)),
                 URLQueryItem(name: "offset", value: String(offset))]
        if let status { q.append(URLQueryItem(name: "status", value: status)) }
        return try await get("/api/entities/merge-review", query: q)
    }

    /// Approve (union the two entities) or reject one pending pair. The pair
    /// may be given in either order; the server orders it. Returns the
    /// server's own record of what it did; a 2xx that does not say `ok` with
    /// the status asked for is thrown as `APIError.decoding`, never taken as
    /// done.
    @discardableResult
    func entityMergeReviewDecide(entityA: String, entityB: String,
                                 approve: Bool) async throws -> EntityMergeDecision {
        let body = try JSONSerialization.data(withJSONObject: [
            "entity_a": entityA, "entity_b": entityB,
        ])
        let verb = approve ? "approve" : "reject"
        let d: EntityMergeDecision = try await post("/api/entities/merge-review/\(verb)",
                                                    body: body, timeout: 30)
        let want = approve ? "approved" : "rejected"
        guard d.ok == true, d.status == want else {
            throw APIError.decoding(EntityMergeDecisionMismatch(
                message: "merge-review \(verb): the server answered ok=\(d.ok.map { String($0) } ?? "missing") status=\(d.status ?? "missing"), not \(want)"))
        }
        return d
    }

    /// The queue routes' refusals, named (merge_review_approve/reject return
    /// codes as the server maps them): 404 not found or not visible to this
    /// account, 409 already decided or the union was refused (the server's
    /// reason is kept), 403 not allowed.
    static func entityMergeReviewErrorMessage(_ error: Error) -> String {
        guard case let APIError.http(code, _) = error else {
            return error.localizedDescription
        }
        let server = ServerError.message(error)
        switch code {
        case 403: return "Not allowed for this account; approving or rejecting a merge is a platform-operator action (\(server))."
        case 404: return "That pair is not in the queue, or this account cannot see it."
        case 409: return "Not applied: \(server)"
        default:  return server
        }
    }
}

/// One pair the judge called "same" (`entity_merge_review` row).
struct EntityMergeReview: Decodable, Identifiable, Hashable {
    let entityA: String
    let entityB: String
    let type: String?
    let canonicalA: String?
    let canonicalB: String?
    /// The judge's own self-reported confidence; for the reviewer to weigh.
    let confidence: Double?
    let reason: String?
    /// The model that gave the verdict ("" when the server could not read it).
    let model: String?
    /// What the shared-identifier check found ("no shared identifier", or the
    /// identifier that corroborates / contradicts).
    let corroboration: String?
    let status: String
    let createdAt: String?
    let decidedAt: String?
    let decidedBy: String?

    var id: String { "\(entityA)|\(entityB)" }

    enum CodingKeys: String, CodingKey {
        case entityA = "entity_a"
        case entityB = "entity_b"
        case type
        case canonicalA = "canonical_a"
        case canonicalB = "canonical_b"
        case confidence, reason, model, corroboration, status
        case createdAt = "created_at"
        case decidedAt = "decided_at"
        case decidedBy = "decided_by"
    }
}

struct EntityMergeReviewMeta: Decodable {
    let status: String?
    let total: Int?
    let limit: Int?
    let offset: Int?
    /// Whether rows remain past the page served (entity_review.c).
    let has_more: Bool?
}

/// `POST /api/entities/merge-review/approve|reject` success body:
/// `{"ok":true,"entity_a","entity_b","status":"approved"|"rejected"}`.
/// Every field optional so a short body reaches the check in
/// `entityMergeReviewDecide` instead of failing as an opaque decode error.
struct EntityMergeDecision: Decodable {
    let ok: Bool?
    let entityA: String?
    let entityB: String?
    let status: String?

    enum CodingKeys: String, CodingKey {
        case ok, status
        case entityA = "entity_a"
        case entityB = "entity_b"
    }
}

/// A 2xx decision body that does not confirm the decision asked for.
struct EntityMergeDecisionMismatch: LocalizedError {
    let message: String
    var errorDescription: String? { message }
}

/// `GET /api/entities/merge-review`: `{"data":[…],"meta":{status,total,limit,offset}}`.
struct EntityMergeReviewEnvelope: Decodable {
    let data: [EntityMergeReview]
    let meta: EntityMergeReviewMeta?
}
