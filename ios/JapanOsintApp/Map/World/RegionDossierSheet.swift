import SwiftUI
import MapKit
import CoreLocation

// ─────────────────────────────────────────────────────────────────────────────
// Region dossier: long-press anywhere on the map → GET /api/world/dossier for
// that point (nearest place, country facts, Japanese admin names, and the
// nearby-feature sections the engine assembles). Behaviour from
// client/src/world/features/regionDossier.jsx + interactions/dossier.js.
//
// The endpoint may not exist on a given server yet: any failure is shown as
// "Dossier unavailable (HTTP …)" and nothing else.
// ─────────────────────────────────────────────────────────────────────────────

struct DossierPoint: Identifiable, Equatable {
    let id = UUID()
    let coordinate: CLLocationCoordinate2D

    static func == (a: DossierPoint, b: DossierPoint) -> Bool { a.id == b.id }
}

struct RegionDossierSheet: View {
    let point: DossierPoint
    var onLocate: ((CLLocationCoordinate2D) -> Void)? = nil

    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme
    @Environment(\.dismiss) private var dismiss

    private enum LoadState {
        case loading
        case loaded(RegionDossier)
        case failed(String)
    }
    @State private var state: LoadState = .loading

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 14) {
                    Text(WorldFormat.coord(point.coordinate))
                        .font(.caption.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                        .textSelection(.enabled)
                    switch state {
                    case .loading:
                        HStack(spacing: Space.sm) {
                            ProgressView()
                            Text("Building dossier…").font(.caption).foregroundStyle(theme.textMuted)
                        }
                    case .failed(let reason):
                        WorldUnavailableNote(text: "Dossier unavailable (\(reason))")
                        Button("Retry") { Task { await load() } }
                            .buttonStyle(.bordered)
                    case .loaded(let d):
                        content(d)
                    }
                    PopupSectionHeader("Address", icon: "mappin.and.ellipse")
                    CoordinateAddressView(coordinate: point.coordinate)
                }
                .padding()
            }
            .themedScreenBackground(theme)
            .navigationTitle("Region dossier")
            .compatInlineTitle()
            .toolbar {
                ToolbarItem(placement: .compatPrimary) {
                    Button("Close") { dismiss() }
                }
            }
        }
        .compatSheetSizing(.medium)
        .task(id: point.id) { await load() }
    }

    @ViewBuilder
    private func content(_ d: RegionDossier) -> some View {
        if let place = d.place {
            PopupSectionHeader("Nearest place", icon: "building.2")
            WorldFieldGrid(rows: placeRows(place))
        } else {
            WorldUnavailableNote(text: "No named place near this point.", icon: "info.circle")
        }

        if let jp = d.japan, !jp.isEmpty {
            let rows = japanRows(jp)
            if !rows.isEmpty {
                PopupSectionHeader("Japan", icon: "map")
                WorldFieldGrid(rows: rows)
            }
        }

        if let c = d.country, !c.isEmpty {
            let rows = countryRows(c)
            if !rows.isEmpty {
                PopupSectionHeader("Country", icon: "flag")
                if let flag = PropValue.string(c["flag_url"]?.value), let url = URL(string: flag) {
                    AsyncImage(url: url) { phase in
                        if case .success(let img) = phase {
                            img.resizable().scaledToFit().frame(height: 28)
                        }
                    }
                }
                WorldFieldGrid(rows: rows)
            }
        }

        ForEach(d.sections ?? []) { s in
            sectionView(s)
        }

        if let attr = d.attribution, !attr.isEmpty {
            Text(attr.joined(separator: " · "))
                .font(.caption2)
                .foregroundStyle(theme.textMuted)
        }
    }

    @ViewBuilder
    private func sectionView(_ s: DossierSection) -> some View {
        let items = s.items ?? []
        PopupSectionHeader(s.title ?? s.id, icon: "list.bullet")
        if let total = s.total, let returned = s.returned, returned < total {
            // The engine returns the nearest rows only: say so in-band.
            Text("Nearest \(returned) of \(total) within the radius")
                .font(.caption2)
                .foregroundStyle(.secondary)
        }
        if s.available == false {
            WorldUnavailableNote(text: "Source unavailable for this section.")
        } else if items.isEmpty {
            WorldUnavailableNote(
                text: "Nothing within \(s.maxKm.map { WorldFormat.distance($0) } ?? "range").",
                icon: "info.circle")
        } else {
            VStack(spacing: 1) {
                ForEach(Array(items.enumerated()), id: \.offset) { _, item in
                    itemRow(item)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: Radius.md))
        }
    }

    private func itemRow(_ item: DossierItem) -> some View {
        HStack(alignment: .top, spacing: Space.sm) {
            VStack(alignment: .leading, spacing: 2) {
                Text(item.name ?? "Unnamed")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(theme.text)
                    .lineLimit(2)
                let detail = rowDetail(item.props ?? [:])
                if !detail.isEmpty {
                    Text(detail).font(.caption2).foregroundStyle(theme.textMuted).lineLimit(1)
                }
            }
            Spacer()
            Text(WorldFormat.distance(item.distance_km))
                .font(.caption2.monospacedDigit())
                .foregroundStyle(theme.textMuted)
            if let onLocate, let lat = item.lat, let lon = item.lon {
                Button {
                    onLocate(CLLocationCoordinate2D(latitude: lat, longitude: lon))
                    dismiss()
                } label: {
                    Image(systemName: "scope")
                }
                .buttonStyle(.borderless)
                .accessibilityLabel("Show \(item.name ?? "item") on map")
            }
        }
        .padding(Space.sm)
        .background(theme.surfaceElevated)
    }

    // MARK: - Rows

    private func placeRows(_ p: DossierPlace) -> [(String, String)] {
        var r: [(String, String)] = []
        if let n = p.name { r.append(("Name", n)) }
        if let a = p.admin1 { r.append(("Region", a)) }
        if let c = p.country { r.append(("Country", c)) }
        if let pop = WorldFormat.population(p.population) { r.append(("Population", pop)) }
        if let km = p.distance_km { r.append(("Distance", WorldFormat.distance(km))) }
        return r
    }

    private func japanRows(_ jp: [String: AnyCodable]) -> [(String, String)] {
        var r: [(String, String)] = []
        if let pref = jp["prefecture"]?.value as? [String: Any] {
            let names = [PropValue.string(pref["en"]), PropValue.string(pref["ja"])].compactMap { $0 }
            if !names.isEmpty { r.append(("Prefecture", names.joined(separator: " · "))) }
        } else if let pref = PropValue.string(jp["prefecture"]?.value) {
            r.append(("Prefecture", pref))
        }
        if let muni = jp["municipality"]?.value as? [String: Any] {
            let name = PropValue.string(muni["name"])
            let code = PropValue.string(muni["code"])
            if let name { r.append(("Municipality", name + (code.map { " (\($0))" } ?? ""))) }
        } else if let muni = PropValue.string(jp["municipality"]?.value) {
            r.append(("Municipality", muni))
        }
        if let loc = PropValue.string(jp["locality"]?.value) { r.append(("Locality", loc)) }
        return r
    }

    private func countryRows(_ c: [String: AnyCodable]) -> [(String, String)] {
        func list(_ v: Any?) -> String? {
            if let a = v as? [Any] {
                let s = a.compactMap { PropValue.string($0) }.joined(separator: ", ")
                return s.isEmpty ? nil : s
            }
            return PropValue.string(v)
        }
        var r: [(String, String)] = []
        if let n = PropValue.string(c["name"]?.value) { r.append(("Name", n)) }
        if let v = PropValue.string(c["capital"]?.value) { r.append(("Capital", v)) }
        if let v = WorldFormat.population(PropValue.double(c["population"]?.value)) { r.append(("Population", v)) }
        if let a = PropValue.double(c["area"]?.value ?? c["area_km2"]?.value), a > 0 {
            r.append(("Area", "\(Int(a.rounded()).formatted()) km²"))
        }
        if let v = PropValue.string(c["continent"]?.value ?? c["region"]?.value) { r.append(("Continent", v)) }
        if let v = list(c["languages"]?.value) { r.append(("Languages", v)) }
        if let v = list(c["currencies"]?.value ?? c["currency"]?.value) { r.append(("Currency", v)) }
        return r
    }

    /// Short secondary line from an item's kept properties (web rowDetail).
    private func rowDetail(_ p: [String: AnyCodable]) -> String {
        var bits: [String] = []
        if let m = PropValue.firstDouble(p, ["mag", "magnitude"]) { bits.append(String(format: "M%.1f", m)) }
        if let t = WorldFormat.parseTime(["time", "timestamp", "acq_date"].lazy.compactMap { p[$0]?.value }.first) {
            bits.append(WorldFormat.utc(t))
        }
        for k in ["alertlevel", "alert", "severity", "category", "type", "operator", "status", "city", "country"] {
            if bits.count >= 3 { break }
            if let s = PropValue.string(p[k]?.value) { bits.append(s) }
        }
        return bits.joined(separator: " · ")
    }

    private func load() async {
        state = .loading
        do {
            let d = try await apiClient.api.worldDossier(lat: point.coordinate.latitude,
                                                        lon: point.coordinate.longitude)
            state = .loaded(d)
        } catch is CancellationError {
            return
        } catch {
            state = .failed(WorldFetchError.describe(error))
        }
    }
}
