import SwiftUI
import MapKit
import CoreLocation

// ─────────────────────────────────────────────────────────────────────────────
// Earthquake tap FX: seismic rings leaving the epicentre (sized by magnitude)
// and an info card (magnitude, depth, time, place; JMA station intensities
// from /api/world/dossier/jma-quake when the quake is in/near Japan).
//
// Behaviour from client/src/world/interactions/quakeMath.js + quakeFx.js
// (OSIRIS map-click-fx, MIT). Values only ever come from the feature's own
// properties or the JMA endpoint; a missing value prints "—".
// ─────────────────────────────────────────────────────────────────────────────

struct QuakeInfo {
    let coordinate: CLLocationCoordinate2D
    let magnitude: Double?
    let depthKm: Double?
    let time: Date?
    let timeRaw: String?
    let place: String?
    let maxIntensity: String?
    let eid: String?
    let magType: String?
    let tsunami: Bool

    private static let quakeLayers: Set<String> = ["earthquakes", "jma-seismic-data"]

    /// Nil unless the feature is an earthquake with a point location.
    init?(_ feat: GeoFeature) {
        let p = feat.properties
        // Moving things that happen to carry a magnitude-like field are not quakes.
        for k in ["mmsi", "icao24", "hex", "norad_id", "tle_line1"] where p[k] != nil { return nil }
        guard let coord = feat.geometry.anchor else { return nil }
        let mag = PropValue.firstDouble(p, ["mag", "magnitude", "Magnitude"])
        let layer = feat.layerId.lowercased()
        let quakeLayer = Self.quakeLayers.contains(layer) || layer.contains("quake") || layer.contains("seismic")
        let source = (PropValue.string(p["source"]?.value) ?? "").lowercased()
        let quakeShaped = mag != nil && (
            p["earthquake_id"] != nil || p["max_intensity"] != nil || p["intensity"] != nil
            || p["depth_km"] != nil || p["usgs_id"] != nil
            || ["jma", "usgs", "quake", "p2p", "wolfx"].contains { source.contains($0) }
        )
        // A seismic layer row with no magnitude (a seismometer station) is not an event.
        guard (quakeLayer && mag != nil) || quakeShaped else { return nil }

        coordinate = coord
        magnitude = mag
        depthKm = PropValue.firstDouble(p, ["depth_km", "depth", "dep"])
        let rawTime = ["time", "timestamp", "origin_time", "at"].lazy.compactMap { p[$0]?.value }.first
        time = WorldFormat.parseTime(rawTime)
        timeRaw = PropValue.string(rawTime)
        place = PropValue.firstString(p, ["place", "name", "anm", "title"])
        maxIntensity = PropValue.firstString(p, ["max_intensity", "intensity", "maxi"])
        let eidRaw = PropValue.firstString(p, ["eid", "earthquake_id"])
        eid = eidRaw.flatMap { $0.count == 14 && $0.allSatisfy(\.isNumber) ? $0 : nil }
        magType = PropValue.firstString(p, ["magType", "mag_type"])
        let ts = p["tsunami"]?.value
        tsunami = (ts as? Bool) == true || (ts as? Int) == 1 || (ts as? String) == "1"
            || (p["tsunami_warning"]?.value as? Bool) == true
    }

    /// Roughly Japan and its seas — where JMA publishes station intensities.
    var nearJapan: Bool {
        (20...50).contains(coordinate.latitude) && (120...155).contains(coordinate.longitude)
    }

    /// Ring diameter in points (web quakeMath.rippleSizePx).
    var rippleDiameter: CGFloat {
        let m = magnitude ?? 3
        return CGFloat(max(90, min(280, 30 + m * 30)))
    }

    static func depthClass(_ km: Double?) -> String? {
        guard let km else { return nil }
        if km < 70 { return "shallow" }
        if km < 300 { return "intermediate" }
        return "deep"
    }
}

/// One running ripple on the map.
struct QuakeRipple: Identifiable, Equatable {
    let id = UUID()
    let coordinate: CLLocationCoordinate2D
    let diameter: CGFloat

    static func == (a: QuakeRipple, b: QuakeRipple) -> Bool { a.id == b.id }
}

/// Three rings expanding from the centre and fading, looping until removed.
struct QuakeRippleView: View {
    let diameter: CGFloat
    var color: Color = Color(hex: "C45F30")
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var start = Date()

    var body: some View {
        Group {
            if reduceMotion {
                ZStack {
                    ForEach(1...3, id: \.self) { i in
                        Circle()
                            .stroke(color.opacity(0.7), lineWidth: 2)
                            .frame(width: diameter * CGFloat(i) / 3, height: diameter * CGFloat(i) / 3)
                    }
                }
            } else {
                TimelineView(.animation) { ctx in
                    let t = ctx.date.timeIntervalSince(start)
                    ZStack {
                        ForEach(0..<3, id: \.self) { i in
                            let phase = ((t / 2.4) + Double(i) / 3).truncatingRemainder(dividingBy: 1)
                            Circle()
                                .stroke(color.opacity(0.9 * (1 - phase)), lineWidth: 2.5)
                                .frame(width: diameter * phase, height: diameter * phase)
                        }
                        Circle().fill(color).frame(width: 8, height: 8)
                    }
                }
            }
        }
        .frame(width: diameter, height: diameter)
        .allowsHitTesting(false)
        .accessibilityHidden(true)
    }
}

/// JMA 震度 classes with the web client's muted palette.
enum ShindoScale {
    struct Class { let key: String; let label: String; let rank: Int; let color: String }
    static let classes: [Class] = [
        Class(key: "1",  label: "1",  rank: 1, color: "7F8A7C"),
        Class(key: "2",  label: "2",  rank: 2, color: "9A9C78"),
        Class(key: "3",  label: "3",  rank: 3, color: "B9AE74"),
        Class(key: "4",  label: "4",  rank: 4, color: "CB9C55"),
        Class(key: "5-", label: "5弱", rank: 5, color: "CF7F40"),
        Class(key: "5+", label: "5強", rank: 6, color: "C45F30"),
        Class(key: "6-", label: "6弱", rank: 7, color: "AA4428"),
        Class(key: "6+", label: "6強", rank: 8, color: "8C2F20"),
        Class(key: "7",  label: "7",  rank: 9, color: "701F17"),
    ]

    static func find(_ raw: String) -> Class? {
        let s = raw.trimmingCharacters(in: .whitespaces)
            .replacingOccurrences(of: "弱", with: "-")
            .replacingOccurrences(of: "強", with: "+")
        return classes.first { $0.key == s }
    }
}

/// The quake card shown at the top of the earthquake popup.
struct QuakeInfoSection: View {
    let info: QuakeInfo
    @EnvironmentObject var apiClient: APIClient
    @Environment(\.theme) private var theme

    private enum JmaState {
        case idle, loading
        case loaded(JmaQuakeResponse)
        case failed(String)
    }
    @State private var jma: JmaState = .idle

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            PopupSectionHeader("Earthquake", icon: "waveform.path.ecg")
            HStack(alignment: .firstTextBaseline, spacing: 10) {
                Text(info.magnitude.map { String(format: "M%.1f", $0) } ?? "M —")
                    .font(.system(size: 34, weight: .bold, design: .rounded))
                    .foregroundStyle(Color(hex: "C45F30"))
                VStack(alignment: .leading, spacing: 2) {
                    Text(info.place ?? "Place not given")
                        .font(.subheadline.weight(.semibold))
                        .foregroundStyle(theme.text)
                    if let t = info.time {
                        Text("\(WorldFormat.utc(t)) · \(t.formatted(.relative(presentation: .named)))")
                            .font(.caption2.monospacedDigit())
                            .foregroundStyle(theme.textMuted)
                    }
                }
            }
            WorldFieldGrid(rows: rows)
            if info.tsunami {
                Label("Tsunami flag set on this record", systemImage: "water.waves")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(theme.danger)
            }
            if info.nearJapan { jmaSection }
        }
        .task(id: info.eid ?? info.timeRaw ?? "\(info.coordinate.latitude),\(info.coordinate.longitude)") {
            guard info.nearJapan else { return }
            await loadJma()
        }
    }

    private var rows: [(String, String)] {
        var r: [(String, String)] = []
        r.append(("Magnitude", info.magnitude.map {
            String(format: "%.1f", $0) + (info.magType.map { " (\($0))" } ?? "")
        } ?? "—"))
        r.append(("Depth", info.depthKm.map { d in
            String(format: "%.0f km", d) + (QuakeInfo.depthClass(d).map { " · \($0)" } ?? "")
        } ?? "—"))
        r.append(("Time", info.time.map(WorldFormat.utc) ?? info.timeRaw ?? "—"))
        if let mi = info.maxIntensity { r.append(("Max intensity", mi)) }
        r.append(("Epicentre", WorldFormat.coord(info.coordinate)))
        return r
    }

    @ViewBuilder
    private var jmaSection: some View {
        PopupSectionHeader("JMA station intensities (震度)", icon: "sensor")
        switch jma {
        case .idle, .loading:
            HStack(spacing: 6) {
                ProgressView().controlSize(.small)
                Text("Asking JMA…").font(.caption).foregroundStyle(theme.textMuted)
            }
        case .failed(let reason):
            WorldUnavailableNote(text: "JMA station intensities unavailable (\(reason))")
        case .loaded(let r):
            let stations = (r.stations ?? []).sorted {
                (ShindoScale.find($0.intensityKey)?.rank ?? 0) > (ShindoScale.find($1.intensityKey)?.rank ?? 0)
            }
            if let ev = r.event {
                if let h = ev.headline, !h.isEmpty {
                    Text(h).font(.caption).foregroundStyle(theme.text)
                }
                Text("\(stations.count) station\(stations.count == 1 ? "" : "s") reported"
                     + (PropValue.string(ev.max_intensity?.value).map { " · max 震度 \($0)" } ?? ""))
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                if stations.isEmpty {
                    WorldUnavailableNote(text: "JMA published no station intensities for this event.",
                                         icon: "info.circle")
                } else {
                    VStack(spacing: 1) {
                        ForEach(Array(stations.prefix(40).enumerated()), id: \.offset) { _, s in
                            stationRow(s)
                        }
                    }
                    .clipShape(RoundedRectangle(cornerRadius: Radius.md))
                    if stations.count > 40 {
                        Text("+\(stations.count - 40) more stations")
                            .font(.caption2).foregroundStyle(theme.textMuted)
                    }
                }
            } else {
                WorldUnavailableNote(text: "No matching JMA event (\(r.reason ?? "not found"))",
                                     icon: "info.circle")
            }
        }
    }

    private func stationRow(_ s: JmaStation) -> some View {
        let cls = ShindoScale.find(s.intensityKey)
        return HStack(spacing: Space.sm) {
            Text(cls?.label ?? s.intensityKey)
                .font(.caption.weight(.bold))
                .foregroundStyle(.white)
                .frame(width: 34, height: 20)
                .background(Color(hex: cls?.color ?? "6B5A48"), in: RoundedRectangle(cornerRadius: 4))
            Text(s.name ?? "—")
                .font(.caption)
                .foregroundStyle(theme.text)
                .lineLimit(1)
            Spacer()
        }
        .padding(.horizontal, Space.sm)
        .padding(.vertical, Space.xs)
        .background(theme.surfaceElevated)
    }

    private func loadJma() async {
        jma = .loading
        let at = info.time.map { ISO8601DateFormatter().string(from: $0) } ?? info.timeRaw
        do {
            let r = try await apiClient.api.worldJmaQuake(
                eid: info.eid, at: at,
                lat: info.coordinate.latitude, lon: info.coordinate.longitude)
            jma = .loaded(r)
        } catch is CancellationError {
            return
        } catch {
            jma = .failed(WorldFetchError.describe(error))
        }
    }
}
