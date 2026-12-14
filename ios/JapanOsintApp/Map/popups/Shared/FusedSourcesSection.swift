import SwiftUI

/// "Reported by N sources" — the popup half of the server's entity fusion
/// (native/core/entity_fusion.h, core/fusion_keys.def). When several sources
/// report one aircraft, ship, port or camera, `/api/layers/:id/geojson` serves
/// ONE feature whose top level is one member's record and which carries every
/// member in `members`, the shared keys in `fusion_keys`, disagreements in
/// `conflicts` and the member the point came from in `position_from`. This
/// section shows each source with its own values, so a merged feature never
/// reads as if one source had said everything. Renders nothing for an
/// ordinary record. Same content as the web's popups/FusedSources.jsx.
struct FusedSourcesSection: View {
    let feature: GeoFeature
    @Environment(\.theme) private var theme
    @State private var expanded: Set<String> = []

    /// Keys of a merged feature that this section shows; popups leave them
    /// out of their own property grids (on an ordinary record they are the
    /// record's own fields and stay).
    static let fusionKeys: Set<String> = [
        "members", "sources", "fused_count", "fusion_basis", "fusion_keys",
        "position_from", "conflicts",
    ]

    /// Bookkeeping keys every member carries; they say nothing about the entity.
    private static let quietKeys: Set<String> = fusionKeys.union([
        "uid", "source_id", "sub_source_id", "record_type", "tags", "language",
        "fetched_at", "published_at",
    ])

    static func isFused(_ feature: GeoFeature) -> Bool {
        let n = (feature.properties["fused_count"]?.value as? Int)
            ?? Int((feature.properties["fused_count"]?.value as? Double) ?? 0)
        return n > 1 && (feature.properties["members"]?.value as? [Any]) != nil
    }

    private struct Member {
        let uid: String
        let sourceId: String
        let fetchedAt: String?
        let properties: [String: Any]
    }

    private var members: [Member] {
        let raw = feature.properties["members"]?.value as? [Any] ?? []
        return raw.compactMap { item -> Member? in
            guard let m = item as? [String: Any] else { return nil }
            return Member(
                uid: m["uid"] as? String ?? "",
                sourceId: m["source_id"] as? String ?? "unknown source",
                fetchedAt: (m["fetched_at"] as? String) ?? (m["published_at"] as? String),
                properties: m["properties"] as? [String: Any] ?? [:]
            )
        }
    }

    /// Sources in first-seen order, each source's records newest first.
    private var bySource: [(String, [Member])] {
        var order: [String] = []
        var map: [String: [Member]] = [:]
        for m in members {
            if map[m.sourceId] == nil { order.append(m.sourceId) }
            map[m.sourceId, default: []].append(m)
        }
        return order.map { sid in
            (sid, (map[sid] ?? []).sorted { ($0.fetchedAt ?? "") > ($1.fetchedAt ?? "") })
        }
    }

    private var basisLabel: String {
        let raw = feature.properties["fusion_basis"]?.value as? String ?? ""
        let parts = raw.split(separator: ",").map { part -> String in
            switch part {
            case "id":             return "shared identifier"
            case "url":            return "same feed URL"
            case "proximity+name": return "same name, same place"
            default:               return String(part)
            }
        }
        return parts.isEmpty ? "merged" : parts.joined(separator: " + ")
    }

    private var positionLine: String? {
        guard let p = feature.properties["position_from"]?.value as? [String: Any],
              let sid = p["source_id"] as? String else { return nil }
        var s = "Position from \(sid)"
        if let rule = p["rule"] as? String {
            s += " (\(rule)"
            if let at = p["at"] as? String { s += ", \(at)" }
            s += ")"
        }
        return s
    }

    private var conflicts: [(String, [(String, String)])] {
        guard let c = feature.properties["conflicts"]?.value as? [String: Any] else { return [] }
        return c.keys.sorted().map { key in
            let list = (c[key] as? [Any] ?? []).compactMap { item -> (String, String)? in
                guard let d = item as? [String: Any] else { return nil }
                return (d["source_id"] as? String ?? "?", Self.show(d["value"]))
            }
            return (key, list)
        }
    }

    private var sharedKeys: [String] {
        (feature.properties["fusion_keys"]?.value as? [Any] ?? []).compactMap { $0 as? String }
    }

    static func show(_ v: Any?) -> String {
        switch v {
        case nil:                    return "—"
        case let s as String:        return s
        case let b as Bool:          return b ? "true" : "false"
        case let i as Int:           return String(i)
        case let d as Double:        return String(d)
        case let a as [Any]:         return "[\(a.count) items]"
        case let o as [String: Any]: return "{\(o.count) keys}"
        default:                     return v.map { String(describing: $0) } ?? "—"
        }
    }

    var body: some View {
        if Self.isFused(feature) {
            let groups = bySource
            let total = members.count
            VStack(alignment: .leading, spacing: Space.sm) {
                PopupSectionHeader("Reported by \(groups.count) source\(groups.count == 1 ? "" : "s")",
                                   icon: "square.stack.3d.up") {
                    Pill(text: basisLabel, tone: .info, maxWidth: 180)
                }
                Text("\(total) stored records shown as one.\(positionLine.map { " " + $0 + "." } ?? "")")
                    .font(.caption)
                    .foregroundStyle(theme.textMuted)
                if !sharedKeys.isEmpty {
                    HStack(spacing: Space.xs) {
                        ForEach(Array(sharedKeys.prefix(4)), id: \.self) { k in
                            Pill(text: k, maxWidth: 160)
                        }
                        if sharedKeys.count > 4 { Pill(text: "+\(sharedKeys.count - 4)") }
                    }
                }
                if !conflicts.isEmpty {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Sources disagree on \(conflicts.count) value\(conflicts.count == 1 ? "" : "s")")
                            .font(.caption.bold())
                            .foregroundStyle(theme.warning)
                        ForEach(conflicts, id: \.0) { entry in
                            Text(entry.0).font(.caption).foregroundStyle(theme.text)
                            ForEach(Array(entry.1.enumerated()), id: \.offset) { item in
                                Text("\(item.element.0): \(item.element.1)")
                                    .font(.caption2.monospaced())
                                    .foregroundStyle(theme.textMuted)
                                    .padding(.leading, Space.sm)
                            }
                        }
                    }
                    .padding(Space.sm)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
                }
                ForEach(groups, id: \.0) { group in
                    sourceCard(group.0, group.1)
                }
            }
        }
    }

    @ViewBuilder
    private func sourceCard(_ sid: String, _ recs: [Member]) -> some View {
        let open = expanded.contains(sid)
        let latest = recs.first
        let pairs: [(String, String)] = (latest?.properties ?? [:])
            .filter { !Self.quietKeys.contains($0.key) && !($0.value is NSNull) }
            .map { ($0.key, Self.show($0.value)) }
            .filter { $0.1 != "—" && $0.1 != "nil" && !$0.1.isEmpty }
            .sorted { $0.0 < $1.0 }
        VStack(alignment: .leading, spacing: 2) {
            HStack {
                Text(sid).font(.caption.monospaced().bold()).foregroundStyle(theme.text)
                Spacer()
                Text(recs.count == 1 ? "1 record" : "\(recs.count) records")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
            }
            ForEach(Array((open ? pairs : Array(pairs.prefix(8))).enumerated()), id: \.offset) { item in
                HStack(alignment: .top, spacing: Space.sm) {
                    Text(item.element.0).font(.caption2).foregroundStyle(theme.textMuted)
                        .frame(width: 100, alignment: .leading)
                    Text(item.element.1).font(.caption2.monospaced()).foregroundStyle(theme.text)
                        .textSelection(.enabled)
                    Spacer(minLength: 0)
                }
            }
            if open && recs.count > 1 {
                ForEach(Array(recs.dropFirst().enumerated()), id: \.offset) { item in
                    Text("\(item.element.fetchedAt ?? "—") · \(item.element.uid)")
                        .font(.caption2.monospaced())
                        .foregroundStyle(theme.textMuted)
                        .lineLimit(1)
                }
            }
            if pairs.count > 8 || recs.count > 1 {
                Button(open ? "Show less" : "Show all") {
                    if open { expanded.remove(sid) } else { expanded.insert(sid) }
                }
                .font(.caption2)
            }
        }
        .padding(Space.sm)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md))
    }
}
