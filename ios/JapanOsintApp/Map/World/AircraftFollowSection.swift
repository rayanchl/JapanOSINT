import SwiftUI
import MapKit
import CoreLocation

// ─────────────────────────────────────────────────────────────────────────────
// Aircraft follow card. Tapping an aircraft (unified-flights / flightAdsb, or
// any feature with an ICAO hex plus aircraft fields) adds this section to its
// popup: a fresh fix from /api/world/aviation/live every 10 s (15 s after a
// 503 "busy", 30 s after a 404 "no position"), a Follow toggle that keeps the
// map centred on it, the airframe registry (/aircraft) and the booked route
// (/route). Behaviour from client/src/world/features/aircraftCard.jsx.
//
// No dead reckoning between fixes: the card shows the last real fix and its age.
// ─────────────────────────────────────────────────────────────────────────────

enum AircraftDetect {
    private static let layers: Set<String> = ["unified-flights", "flightadsb", "flight-adsb", "worldaircraft"]
    private static let aircraftKeys = ["callsign", "alt_ft", "altitude_ft", "gs_kt", "ground_speed_knots",
                                       "squawk", "on_ground", "track", "true_track", "reg", "aircraft_type",
                                       "altitude", "heading"]

    static func isHex(_ s: String) -> Bool {
        s.count == 6 && s.allSatisfy { $0.isHexDigit }
    }

    /// The aircraft's ICAO 24-bit hex (lowercase), or nil when the feature is
    /// not an aircraft or carries no usable hex.
    static func hex(for feat: GeoFeature) -> String? {
        let p = feat.properties
        if p["mmsi"] != nil || p["norad_id"] != nil || p["tle_line1"] != nil { return nil }
        guard let raw = PropValue.firstString(p, ["hex", "icao24"])?
            .trimmingCharacters(in: .whitespaces).lowercased(),
              isHex(raw) else { return nil }
        if layers.contains(feat.layerId.lowercased()) { return raw }
        return aircraftKeys.contains { p[$0] != nil } ? raw : nil
    }
}

struct AircraftFollowSection: View {
    let feature: GeoFeature
    let hex: String
    var mapActions: MapActions?

    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    private enum LiveState: Equatable {
        case loading
        case live
        case noPosition
        case busy
        case failed(String)
    }
    private enum Lookup<T> {
        case loading
        case loaded(T)
        case none(String)
    }

    @State private var fix: AviationLiveFix?
    @State private var fixAt: Date?
    @State private var live: LiveState = .loading
    @State private var follow = false
    @State private var identity: Lookup<AviationAircraft> = .loading
    @State private var route: Lookup<AviationRoute> = .loading

    private var callsign: String? {
        let raw = fix?.callsign ?? PropValue.string(feature.properties["callsign"]?.value)
        let s = raw?.replacingOccurrences(of: " ", with: "") ?? ""
        return s.isEmpty ? nil : s
    }

    private var fixCoordinate: CLLocationCoordinate2D? {
        guard let lat = fix?.lat, let lon = fix?.lon else { return nil }
        return CLLocationCoordinate2D(latitude: lat, longitude: lon)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            PopupSectionHeader("Live (ICAO \(hex.uppercased()))", icon: "airplane")
            liveStatus
            if mapActions != nil {
                Toggle(isOn: $follow) {
                    Label("Follow on map", systemImage: "scope")
                }
                .disabled(fixCoordinate == nil)
                .onChange(of: follow) { _, on in
                    if on, let c = fixCoordinate { mapActions?.recentre(c, nil) }
                }
            }
            if let fix { WorldFieldGrid(rows: liveRows(fix)) }

            PopupSectionHeader("Airframe", icon: "doc.text.magnifyingglass")
            identityView

            PopupSectionHeader("Route", icon: "point.topleft.down.to.point.bottomright.curvepath")
            routeView
        }
        .task(id: hex) { await pollLoop() }
        .task(id: hex) { await loadIdentity() }
        .task(id: callsign) { await loadRoute() }
        .onDisappear { mapActions?.markAircraft(nil, nil) }
    }

    @ViewBuilder
    private var liveStatus: some View {
        switch live {
        case .loading:
            HStack(spacing: 6) {
                ProgressView().controlSize(.small)
                Text("Asking for a live fix…").font(.caption).foregroundStyle(theme.textMuted)
            }
        case .live:
            TimelineView(.periodic(from: .now, by: 1)) { ctx in
                let age = fixAt.map { ctx.date.timeIntervalSince($0) + (fix?.seen_s ?? 0) }
                HStack(spacing: 6) {
                    Circle().fill(theme.success).frame(width: 6, height: 6)
                    Text("LIVE · fix \(age.map { "\(Int($0)) s" } ?? "age unknown") old · refresh every 10 s")
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
            }
        case .noPosition:
            WorldUnavailableNote(text: "No live position for this aircraft right now (HTTP 404). Retrying every 30 s.",
                                 icon: "antenna.radiowaves.left.and.right.slash")
        case .busy:
            WorldUnavailableNote(text: "Live position service busy (HTTP 503). Retrying in 15 s.",
                                 icon: "hourglass")
        case .failed(let reason):
            WorldUnavailableNote(text: "Live position unavailable (\(reason)). Retrying.")
        }
    }

    private func liveRows(_ f: AviationLiveFix) -> [(String, String)] {
        var r: [(String, String)] = []
        r.append(("Callsign", f.callsign?.trimmingCharacters(in: .whitespaces) ?? "—"))
        r.append(("Altitude", f.alt_ft.map { "\(Int($0).formatted()) ft" } ?? "—"))
        r.append(("Ground speed", f.gs_kt.map { "\(Int($0.rounded())) kt" } ?? "—"))
        r.append(("Track", f.track.map { "\(Int($0.rounded()))°" } ?? "—"))
        if let g = f.onGround { r.append(("On ground", g ? "yes" : "no")) }
        if let c = fixCoordinate { r.append(("Position", WorldFormat.coord(c))) }
        if let s = f.source { r.append(("Source", s)) }
        return r
    }

    @ViewBuilder
    private var identityView: some View {
        switch identity {
        case .loading:
            ProgressView().controlSize(.small)
        case .none(let reason):
            WorldUnavailableNote(text: "Registry unavailable (\(reason))", icon: "info.circle")
        case .loaded(let a):
            if let photo = a.photo_url, let url = URL(string: photo) {
                AsyncImage(url: url) { phase in
                    if case .success(let img) = phase {
                        img.resizable().scaledToFit()
                            .frame(maxWidth: .infinity, maxHeight: 160)
                            .clipShape(RoundedRectangle(cornerRadius: Radius.md))
                    }
                }
            }
            let candidates: [(String, String?)] = [
                ("Registration", a.registration),
                ("Type", a.type_code),
                ("Manufacturer", a.manufacturer),
                ("Model", a.model),
                ("Owner", a.owner),
                ("Country", a.country),
            ]
            let rows: [(String, String)] = candidates.compactMap { pair -> (String, String)? in
                guard let v = pair.1, !v.isEmpty else { return nil }
                return (pair.0, v)
            }
            if rows.isEmpty {
                WorldUnavailableNote(text: "Registry has no details for this airframe.", icon: "info.circle")
            } else {
                WorldFieldGrid(rows: rows)
            }
        }
    }

    @ViewBuilder
    private var routeView: some View {
        switch route {
        case .loading:
            ProgressView().controlSize(.small)
        case .none(let reason):
            WorldUnavailableNote(text: "Route unavailable (\(reason))", icon: "info.circle")
        case .loaded(let r):
            if r.origin == nil && r.destination == nil {
                WorldUnavailableNote(text: "No booked route for \(callsign ?? "this callsign").", icon: "info.circle")
            } else {
                WorldFieldGrid(rows: routeRows(r))
            }
        }
    }

    private func routeRows(_ r: AviationRoute) -> [(String, String)] {
        var rows: [(String, String)] = [
            ("From", r.origin?.label ?? "—"),
            ("To", r.destination?.label ?? "—"),
        ]
        if let s = r.source, !s.isEmpty { rows.append(("Source", s)) }
        return rows
    }

    // MARK: - Loading

    private func pollLoop() async {
        while !Task.isCancelled {
            var wait: Double = 10
            do {
                let f = try await apiClient.api.worldAviationLive(hex: hex)
                if f.lat != nil, f.lon != nil {
                    fix = f
                    fixAt = Date()
                    live = .live
                    if let c = fixCoordinate {
                        mapActions?.markAircraft(c, f.track)
                        if follow { mapActions?.recentre(c, nil) }
                    }
                } else {
                    live = .noPosition
                    wait = 30
                }
            } catch is CancellationError {
                return
            } catch {
                switch WorldFetchError.httpStatus(error) {
                case 404: live = .noPosition; wait = 30
                case 503: live = .busy;       wait = 15
                default:  live = .failed(WorldFetchError.describe(error)); wait = 15
                }
            }
            try? await Task.sleep(for: .seconds(wait))
        }
    }

    private func loadIdentity() async {
        identity = .loading
        do {
            identity = .loaded(try await apiClient.api.worldAviationAircraft(hex: hex))
        } catch is CancellationError {
            return
        } catch {
            identity = .none(WorldFetchError.httpStatus(error) == 404
                             ? "unknown airframe, HTTP 404" : WorldFetchError.describe(error))
        }
    }

    private func loadRoute() async {
        guard let cs = callsign else {
            route = .none("no callsign")
            return
        }
        route = .loading
        do {
            route = .loaded(try await apiClient.api.worldAviationRoute(callsign: cs))
        } catch is CancellationError {
            return
        } catch {
            route = .none(WorldFetchError.describe(error))
        }
    }
}
