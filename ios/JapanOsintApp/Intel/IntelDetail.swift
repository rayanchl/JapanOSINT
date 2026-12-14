import SwiftUI
import CoreLocation

/// Level-3 detail: full body + properties table for a single intel item.
/// Lazy-loads via `/api/intel/items/:uid` so the row stays light.
struct IntelDetail: View {
    let uid: String
    let fallbackTitle: String
    /// The row this detail was pushed from, when there was one.
    ///
    /// `GET /api/intel/items/:uid` has no `collapse` / `lang_view` post-pass —
    /// those two run only over the LIST envelope (core/httpd.c) — so the
    /// cluster and the translation exist on the list copy of the item and
    /// nowhere else. Carrying it through is what makes `ClusterBadge` and
    /// `TranslationToggle` reachable at all; when it is nil this view behaves
    /// exactly as it did before.
    var listItem: IntelItem? = nil

    @EnvironmentObject var apiClient: APIClient
    @EnvironmentObject var nav: MapNavigation
    @Environment(\.theme) private var theme

    @State private var item: IntelItem?
    @State private var loading = true
    @State private var error: String?
    @State private var entities: [ItemEntity] = []
    /// Roadmap 27 — media assets (EXIF/OCR/pHash) for this item, fetched in
    /// `load()`; the Media section stays hidden when empty.
    @State private var media: [MediaAsset] = []
    /// The entities / media request failed. Each used to be folded into `[]`,
    /// which hid the section exactly as "this item has none" does.
    @State private var entitiesError: String?
    @State private var mediaError: String?
    @State private var revealed: RevealResult?
    @State private var revealing = false
    @State private var revealError: String?
    @State private var revealReason = ""
    /// "Add to case" — `POST /api/cases/:id/items` via `CasePickerSheet`.
    @State private var showCasePicker = false
    @State private var showShareLink = false
    @State private var pinnedNotice: String?
    /// A near-duplicate opened from the cluster badge.
    @State private var openDuplicateUID: String?

    /// Breach records carry a "breach:" uid and (when a secret exists) an
    /// operator-revealable credential. Detected off the uid + properties so we
    /// don't need a dedicated record_type field on `IntelItem`.
    private var isBreach: Bool { item?.uid.hasPrefix("breach:") ?? false }
    private var hasSecret: Bool {
        guard let v = item?.properties?["has_secret"]?.value else { return false }
        if let b = v as? Bool { return b }
        if let n = v as? NSNumber { return n.boolValue }
        return false
    }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 14) {
                header
                if loading {
                    ProgressView()
                } else if let error {
                    Text(error).font(.caption).foregroundStyle(theme.warning)
                } else if let item {
                    metaRow(item)
                    // Camera records reach the Intel tab as ordinary intel
                    // items, carrying the same feed properties the map popup
                    // reads. Without this the whole point of the record — the
                    // live picture — was only ever a `url` string in the
                    // properties table below.
                    if let fields = cameraFields(for: item) {
                        Text("Camera feed").font(.headline).foregroundStyle(theme.text)
                        CameraFeedView(
                            directSnapshotURLString: fields.directSnapshotURL,
                            pageURLString: fields.pageURL,
                            youtubeID: fields.youtubeID,
                            hlsURLString: fields.hlsURL,
                            discoveryChannel: fields.discoveryChannel,
                            cameraUID: fields.cameraUID,
                            originalPageURLString: fields.originalPageURL,
                            style: .full,
                            showsHeader: true
                        )
                        if let raw = fields.pageURL, let url = URL(string: raw) {
                            Link(destination: url) {
                                Label("Open camera page", systemImage: "safari")
                                    .frame(maxWidth: .infinity)
                            }
                            .buttonStyle(.borderedProminent)
                        }
                    }
                    // Roadmap 25 — corroboration. Only rendered when the list
                    // this was opened from asked for `?collapse=1`.
                    if let cluster = listItem?.cluster {
                        ClusterBadge(cluster: cluster,
                                     onOpenDuplicate: { dup in
                                         if let u = dup.uid { openDuplicateUID = u }
                                     })
                    }
                    if listItem?.cluster_truncated == true {
                        Text("Cluster bounded: decided from part of its candidates"
                             + (listItem?.cluster_truncated_why.map { " — \($0)" } ?? ""))
                            .font(.caption).foregroundColor(theme.warning)
                    }
                    // Roadmap 29 — original / translated / both. Replaces the
                    // plain body block when a translation came back with the
                    // list, so the machine-output banner always travels with
                    // the translated words.
                    if let t = listItem?.translation {
                        TranslationToggle(
                            originalTitle: nil,
                            originalSummary: item.summary,
                            originalBody: item.body,
                            translation: t,
                            originalLanguage: item.language,
                            showsUnavailableNote: false)
                    } else if let body = item.body, !body.isEmpty {
                        JapaneseAware(
                            text: body,
                            font: .body,
                            foregroundStyle: AnyShapeStyle(theme.text)
                        )
                    } else if let summary = item.summary, !summary.isEmpty {
                        JapaneseAware(
                            text: summary,
                            font: .body,
                            foregroundStyle: AnyShapeStyle(theme.text)
                        )
                    }
                    // Suppressed when the camera section above already renders
                    // this exact URL as "Open camera page" — collectors put the
                    // camera page in both `link` and `properties.url`.
                    if let urlStr = item.link, let url = URL(string: urlStr),
                       urlStr != cameraFields(for: item)?.pageURL {
                        Link(destination: url) {
                            Label("Open source", systemImage: "safari")
                        }
                        .buttonStyle(.borderedProminent)
                    }
                    if !entities.isEmpty { entityChips }
                    if let entitiesError {
                        Text("Entities could not be loaded — \(entitiesError)")
                            .font(.caption).foregroundStyle(theme.warning)
                    }
                    if isBreach && hasSecret { revealSection }
                    if let prov = item.provenance {
                        Text("Provenance").font(.headline).foregroundStyle(theme.text)
                        provenanceCard(prov)
                    }
                    if let props = displayProperties(for: item), !props.isEmpty {
                        Text("Properties").font(.headline).foregroundStyle(theme.text)
                        propertiesGrid(props)
                    }
                    if let coord = coordinate(from: item) {
                        Text("Location").font(.headline).foregroundStyle(theme.text)
                        CoordinateMiniMap(coordinate: coord)
                        CoordinateAddressView(coordinate: coord)
                        Button {
                            nav.showOnMap(coord, feature: mapFeature(from: item, at: coord))
                        } label: {
                            // The label — not the button — carries the width so
                            // the bordered chrome spans the column and the
                            // icon+text sit centred inside it. Widening the
                            // Button instead leaves a hit-target-sized pill
                            // pinned to the leading edge of the VStack.
                            Label("Show on map", systemImage: "map")
                                .frame(maxWidth: .infinity)
                        }
                        .buttonStyle(.bordered)
                    }

                    // Analyst enrichment surfaces (roadmap 15 / 17 / 27). Each
                    // fetches its own data and renders nothing until it has some.
                    if !media.isEmpty {
                        MediaSection(assets: media)
                    }
                    if let mediaError {
                        Text("Media could not be loaded — \(mediaError)")
                            .font(.caption).foregroundStyle(theme.warning)
                    }
                    EvidenceSection(itemUid: uid)
                    AnnotationsSection(refType: "intel_item", refId: uid)
                    if !isBreach {
                        SimilarItemsSection(uid: uid) { openDuplicateUID = $0 }
                    }
                }
            }
            .padding()
        }
        .themedScreenBackground(theme)
        .navigationTitle(item?.title ?? fallbackTitle)
        .compatInlineTitle()
        .toolbar {
            ToolbarItem(placement: .compatPrimary) {
                Menu {
                    Button { showCasePicker = true } label: {
                        Label("Add to case…", systemImage: "folder.badge.plus")
                    }
                    Button { showShareLink = true } label: {
                        Label("Share a link to this…", systemImage: "link")
                    }
                } label: {
                    Image(systemName: "ellipsis.circle")
                }
                .accessibilityLabel("Item actions")
            }
        }
        .sheet(isPresented: $showCasePicker) {
            // `intel_item` is the ref_type the server's REF_TYPES vocabulary
            // uses for these rows (breach records included — they are
            // intel_items with a "breach:" uid).
            CasePickerSheet(refType: "intel_item",
                            refId: uid,
                            label: item?.title ?? fallbackTitle,
                            onPinned: { summary in
                                pinnedNotice = "Pinned to “\(summary.name)”."
                            })
        }
        .sheet(isPresented: $showShareLink) {
            PermalinkShareSheet(
                state: permalinkState,
                contextLabel: "Intel item · \(item?.title ?? fallbackTitle)")
        }
        .navigationDestination(item: $openDuplicateUID) { dupUID in
            IntelDetail(uid: dupUID, fallbackTitle: dupUID)
        }
        .alert("Added to case",
               isPresented: Binding(get: { pinnedNotice != nil },
                                    set: { if !$0 { pinnedNotice = nil } })) {
            Button("OK", role: .cancel) { pinnedNotice = nil }
        } message: {
            Text(pinnedNotice ?? "")
        }
        .task { await load() }
    }

    /// The permalink vocabulary the server accepts is `kind`, `params`, `map`,
    /// `layers`, `time`, `entity_id`, `case_id` — anything else is dropped
    /// rather than carried, so only those keys are sent.
    private var permalinkState: [String: Any] {
        var state: [String: Any] = ["kind": "intel",
                                    "params": ["uid": uid]]
        if let c = item.flatMap({ coordinate(from: $0) }) {
            state["map"] = ["lat": c.latitude, "lon": c.longitude, "zoom": 13]
        }
        return state
    }

    private var header: some View {
        TranslatableHeader(text: item?.title ?? fallbackTitle) { EmptyView() }
    }

    private func metaRow(_ it: IntelItem) -> some View {
        HStack(spacing: Space.sm) {
            Text(relativeTime(it.published_at ?? it.fetched_at))
                .font(.caption.monospacedDigit())
                .foregroundStyle(theme.textMuted)
            Text("·").font(.caption).foregroundStyle(theme.textMuted)
            Text(it.source_id)
                .font(.caption.monospaced())
                .foregroundStyle(theme.textMuted)
            if let author = it.author {
                Text("·").font(.caption).foregroundStyle(theme.textMuted)
                Text(author)
                    .font(.caption)
                    .foregroundStyle(theme.textMuted)
                    .lineLimit(1)
            }
            Spacer(minLength: 0)
        }
    }

    /// The "full info path" for this data point: which collector emitted it,
    /// the upstream origin the collector pulls from, this datum's own link,
    /// when it was fetched/published, and license/confidence when known.
    @ViewBuilder
    private func provenanceCard(_ p: Provenance) -> some View {
        let rows: [(String, String?)] = [
            ("Collector", provCollector(p)),
            ("Method", p.collection_method),
            ("Category", p.category),
            ("Source origin", p.source_url),
            ("Item link", p.item_url),
            ("Channel", p.sub_source_id),
            ("Fetched", relativeTime(p.fetched_at)),
            ("Published", p.published_at.map { relativeTime($0) }),
            ("License", p.license),
            ("Confidence", p.confidence.map { String(format: "%.0f%%", $0 * 100) }),
        ]
        VStack(spacing: 1) {
            ForEach(rows.indices, id: \.self) { i in
                let (label, value) = rows[i]
                if let value, !value.isEmpty, value != "—" {
                    HStack(alignment: .top, spacing: Space.sm) {
                        Text(label)
                            .font(.caption.bold())
                            .foregroundStyle(theme.textMuted)
                            .frame(width: 110, alignment: .leading)
                        if (label == "Source origin" || label == "Item link"),
                           let url = URL(string: value) {
                            Link(value, destination: url)
                                .font(.caption.monospaced())
                                .foregroundStyle(theme.accentAlt)
                                .lineLimit(2)
                        } else {
                            Text(value)
                                .font(.caption.monospaced())
                                .foregroundStyle(theme.text)
                                .textSelection(.enabled)
                        }
                        Spacer(minLength: 0)
                    }
                    .padding(Space.sm)
                    .background(theme.surfaceElevated)
                }
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: Radius.md))
    }

    private func provCollector(_ p: Provenance) -> String {
        let id = p.source_id ?? "?"
        if let name = p.source_name, name != id { return "\(name)  ·  \(id)" }
        return id
    }

    // MARK: - Cameras

    /// Feed inputs when this item is a camera record, else nil. Camera
    /// collectors write to `intel_items` like every other source, so the only
    /// signal is the property bag — see `CameraFeedFields.describesCamera`.
    private func cameraFields(for item: IntelItem) -> CameraFeedFields? {
        guard let props = item.properties, CameraFeedFields.describesCamera(props) else {
            return nil
        }
        return CameraFeedFields(properties: props)
    }

    /// Properties minus the keys the camera section already renders, so the
    /// table doesn't repeat the feed URLs underneath the live picture.
    private func displayProperties(for item: IntelItem) -> [String: AnyCodable]? {
        guard let props = item.properties, !props.isEmpty else { return nil }
        guard cameraFields(for: item) != nil else { return props }
        let consumed = CameraFeedFields.consumedKeys.union(["name", "name_ja", "title"])
        return props.filter { !consumed.contains($0.key) }
    }

    private func propertiesGrid(_ properties: [String: AnyCodable]) -> some View {
        VStack(spacing: 1) {
            ForEach(properties.keys.sorted(), id: \.self) { key in
                HStack(alignment: .top, spacing: Space.sm) {
                    Text(key)
                        .font(.caption.bold())
                        .foregroundStyle(theme.textMuted)
                        .frame(width: 110, alignment: .leading)
                    JapaneseAware(
                        text: stringify(properties[key]?.value),
                        font: .caption,
                        foregroundStyle: AnyShapeStyle(theme.text)
                    )
                }
                .padding(Space.sm)
                .background(theme.surfaceElevated)
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: Radius.md))
    }

    /// Pull a map-able coordinate for this datum. The geocoded point is served
    /// top-level (`item.lat`/`item.lon`, from the `intel_items` columns); most
    /// geolocated items — e.g. OSM points whose lat/lon live in `geometry`, not
    /// `properties` — only have it there. We fall back to lat/lon embedded in
    /// the free-form `properties` (collectors emit them under interchangeable
    /// keys and as Int, Double, or String). Either way we reject out-of-range or
    /// null-island (0,0) values so a missing coordinate never renders a bogus
    /// pin in the ocean.
    private func coordinate(from item: IntelItem) -> CLLocationCoordinate2D? {
        var lat = item.lat
        var lon = item.lon
        if lat == nil || lon == nil, let props = item.properties {
            lat = lat ?? firstDouble(props, ["latitude", "lat"])
            lon = lon ?? firstDouble(props, ["longitude", "lon", "lng"])
        }
        guard let lat, let lon else { return nil }
        guard (-90...90).contains(lat), (-180...180).contains(lon) else { return nil }
        guard lat != 0 || lon != 0 else { return nil }
        return CLLocationCoordinate2D(latitude: lat, longitude: lon)
    }

    /// Synthesize a `GeoFeature` so "Show on map" can fly the main Map to this
    /// datum and present its popup — even when no intel layer is toggled on
    /// (MapNavigation presents `pendingPresent` regardless). The generic
    /// `intel` layerId routes to the default `FeaturePopup`. We pass the item's
    /// own `properties` through and surface title/link/source so the popup's
    /// name, external link, and provenance render.
    private func mapFeature(from item: IntelItem, at coord: CLLocationCoordinate2D) -> GeoFeature {
        var props = item.properties ?? [:]
        if props["title"] == nil, let t = item.title { props["title"] = AnyCodable(t) }
        if props["link"] == nil, let l = item.link { props["link"] = AnyCodable(l) }
        if props["source"] == nil { props["source"] = AnyCodable(item.source_id) }
        return GeoFeature(id: "intel|\(item.uid)", layerId: "intel",
                          geometry: .point(coord), properties: props)
    }

    private func firstDouble(_ props: [String: AnyCodable], _ keys: [String]) -> Double? {
        for key in keys {
            switch props[key]?.value {
            case let v as Double: return v
            case let v as Int:    return Double(v)
            case let v as String: if let d = Double(v) { return d }
            default:              continue
            }
        }
        return nil
    }

    private func stringify(_ value: Any?) -> String {
        switch value {
        case nil:                 return "—"
        case let v as String:     return v
        case let v as NSNumber:   return v.stringValue
        case let v as Bool:       return v ? "true" : "false"
        case let v as [Any]:      return v.map { String(describing: $0) }.joined(separator: ", ")
        case let v as [String: Any]: return "{\(v.count) keys}"
        default:                  return String(describing: value!)
        }
    }

    private func load() async {
        loading = true
        defer { loading = false }
        do {
            item = try await apiClient.api.intelItem(uid: uid)
            error = nil
        } catch let err {
            error = err.localizedDescription
            return
        }
        // Non-fatal for the item itself, but a FAILED request is named: an
        // item with no extracted entities shows no chips, and one whose
        // entities could not be fetched says so.
        do {
            entities = try await apiClient.api.itemEntities(uid: uid)
            entitiesError = nil
        } catch let err {
            entitiesError = err.localizedDescription
        }
        // Roadmap 27 — EXIF/OCR/pHash media for this item, if any. No media
        // keeps the section hidden; a failed request does not.
        do {
            media = try await apiClient.api.mediaAssets(forItem: uid)
            mediaError = nil
        } catch let err {
            mediaError = err.localizedDescription
        }
    }

    // MARK: - Entity chips (breach + normal items)

    @ViewBuilder
    private var entityChips: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("Entities").font(.headline).foregroundStyle(theme.text)
            FlowLayout(spacing: 6) {
                ForEach(entities) { e in
                    NavigationLink {
                        EntityDetailView(type: e.type.lowercased(), entityId: e.entity_id)
                    } label: {
                        HStack(spacing: Space.xs) {
                            Text(e.type)
                                .font(.caption2.weight(.semibold))
                                .foregroundStyle(theme.textMuted)
                            Text(e.label ?? e.value)
                                .font(.caption2)
                                .foregroundStyle(theme.text)
                                .lineLimit(1)
                        }
                        .padding(.horizontal, Space.sm).padding(.vertical, Space.xs)
                        .background(Capsule().fill(theme.accentAlt.opacity(0.15)))
                        .overlay(Capsule().strokeBorder(theme.accentAlt.opacity(0.3), lineWidth: 0.5))
                    }
                    .buttonStyle(.plain)
                }
            }
        }
    }

    // MARK: - Operator credential reveal (breach records)

    @ViewBuilder
    private var revealSection: some View {
        VStack(alignment: .leading, spacing: 6) {
            if let r = revealed {
                Text("Revealed credential").font(.headline).foregroundStyle(theme.text)
                if let note = r.note {
                    Text(note).font(.caption).foregroundStyle(theme.textMuted)
                }
                ForEach(r.breaches ?? []) { b in
                    HStack {
                        if let br = b.breach {
                            Text(br).font(.caption).foregroundStyle(theme.textMuted)
                        }
                        Spacer()
                        if let s = b.secret {
                            Text(s)
                                .font(.body.monospaced())
                                .textSelection(.enabled)
                                .foregroundStyle(theme.text)
                        }
                    }
                    .padding(Space.sm)
                    .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.sm))
                }
            } else {
                // The server refuses a reveal without a reason and writes it
                // into the audit chain with the requester.
                TextField("Reason for reveal (logged)", text: $revealReason)
                    .textFieldStyle(.roundedBorder)
                    .font(.caption)
                Button {
                    Task { await doReveal() }
                } label: {
                    if revealing {
                        ProgressView().controlSize(.small)
                    } else {
                        Label("Reveal credential", systemImage: "eye")
                    }
                }
                .buttonStyle(.bordered)
                .disabled(revealing || revealReason.trimmingCharacters(in: .whitespaces).isEmpty
                          || revealReason.utf8.count > 500)
                // core/breach_adapter.c refuses a reason over 500 bytes with
                // 400 `reason_too_long`; say so before sending.
                if revealReason.utf8.count > 500 {
                    Text("Reason is \(revealReason.utf8.count) bytes; the server accepts at most 500.")
                        .font(.caption2).foregroundStyle(theme.danger)
                }
                if let e = revealError {
                    Text(e).font(.caption2).foregroundStyle(theme.danger)
                }
            }
        }
    }

    private func doReveal() async {
        revealing = true
        revealError = nil
        defer { revealing = false }
        do {
            revealed = try await apiClient.api.revealItem(uid: uid, reason: revealReason)
        } catch {
            revealError = "Reveal failed — operator access required."
        }
    }
}

/// "Similar items" — the rows nearest this item's stored vector
/// (`GET /api/intel/items/:uid/similar`, core/semsearchapi.c; no embedding
/// call). States the server's "N of M"; a 409 (no vector yet) or 503 (no
/// index) is shown as the reason, never as an empty list.
private struct SimilarItemsSection: View {
    let uid: String
    let onOpen: (String) -> Void

    @EnvironmentObject private var apiClient: APIClient
    @Environment(\.theme) private var theme

    @State private var rows: [IntelItem] = []
    @State private var meta: SemanticMeta?
    @State private var loading = true
    @State private var error: String?

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text("Similar items").font(.headline).foregroundStyle(theme.text)
                Spacer()
                if let shown = meta?.shown, let total = meta?.total {
                    Text(shown < total ? "\(shown) of \(total)" : "\(total)")
                        .font(.caption.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
            }
            if loading {
                ProgressView()
            } else if let error {
                Text(error).font(.caption).foregroundStyle(theme.textMuted)
            } else if rows.isEmpty {
                Text("The index returned no other row.")
                    .font(.caption).foregroundStyle(theme.textMuted)
            } else {
                ForEach(rows) { row in
                    Button { onOpen(row.uid) } label: {
                        IntelItemRow(item: row)
                            .frame(maxWidth: .infinity, alignment: .leading)
                    }
                    .buttonStyle(.plain)
                }
            }
        }
        .task(id: uid) { await load() }
    }

    private func load() async {
        loading = true
        defer { loading = false }
        do {
            let env = try await apiClient.api.similarItems(uid: uid)
            rows = env.data
            meta = env.meta
            error = nil
        } catch let err {
            rows = []
            meta = nil
            error = SemanticErrorBody.message(err)
        }
    }
}
