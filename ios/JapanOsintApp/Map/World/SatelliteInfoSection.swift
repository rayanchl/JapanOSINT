import SwiftUI
import MapKit
import CoreLocation

// ─────────────────────────────────────────────────────────────────────────────
// Satellite popup section: altitude, velocity, sub-satellite point and a
// "View below" action that switches the basemap to satellite imagery and
// zooms onto the sub-point, framing the ground a 60° lens would see from that
// altitude (client/src/world/interactions/satelliteView.js, OSIRIS MIT).
//
// The app has no Swift SGP4, so nothing is propagated on-device: every value
// is the feed's own (alt_km / altitude_km / height_km …, the feature's
// position). A value the feed did not send prints "unavailable".
// ─────────────────────────────────────────────────────────────────────────────

struct SatelliteInfo {
    let name: String
    let noradId: String?
    let subPoint: CLLocationCoordinate2D?
    /// Altitude in km, only from keys that state km.
    let altitudeKm: Double?
    /// An altitude value whose unit the feed did not state (`altitude`, `height`).
    let altitudeUnstated: Double?
    let velocityKmS: Double?
    let inclinationDeg: Double?
    let category: String?
    let epoch: String?

    init?(_ feat: GeoFeature) {
        let p = feat.properties
        let layer = feat.layerId.lowercased()
        let hasTle = p["tle_line1"] != nil && p["tle_line2"] != nil
        let satLayer = layer == "satellite-orbits" || layer.contains("satellite-tracking")
            || layer == "satellitetracking"
        guard hasTle || satLayer || (p["norad_id"] != nil && !layer.contains("station")) else { return nil }

        name = feat.displayName
        noradId = PropValue.firstString(p, ["norad_id", "norad", "satnum"])
        if let lat = PropValue.firstDouble(p, ["sub_lat", "subpoint_lat", "lat", "latitude"]),
           let lon = PropValue.firstDouble(p, ["sub_lon", "subpoint_lon", "lon", "lng", "longitude"]),
           (-90...90).contains(lat), (-180...360).contains(lon) {
            subPoint = CLLocationCoordinate2D(latitude: lat, longitude: lon > 180 ? lon - 360 : lon)
        } else if case .point(let c) = feat.geometry {
            subPoint = c
        } else {
            subPoint = nil
        }
        altitudeKm = PropValue.firstDouble(p, ["alt_km", "altitude_km", "height_km"])
        altitudeUnstated = altitudeKm == nil ? PropValue.firstDouble(p, ["altitude", "height"]) : nil
        velocityKmS = PropValue.firstDouble(p, ["velocity_kms", "velocity_km_s", "speed_kms", "velocity"])
        inclinationDeg = PropValue.firstDouble(p, ["inclination_deg", "inclination"])
        category = PropValue.firstString(p, ["category", "group", "type"])
        epoch = PropValue.firstString(p, ["epoch", "tle_epoch", "fetched_at", "updated_at"])
    }

    // satelliteView.js constants
    private static let earthRadiusKm = 6371.0088
    private static let baseFovDeg = 60.0
    private static let diskMargin = 1.15

    /// Ground width (km) a 60° lens sees from `altKm` (narrower once the
    /// Earth's disk fits), along the curve, stopping at the horizon.
    static func footprintKm(altKm: Double) -> Double {
        let R = earthRadiusKm, h = max(0.01, altKm)
        let diskDeg = 2 * asin(R / (R + h)) * 180 / .pi
        let fov = min(baseFovDeg, diskDeg * diskMargin)
        let half = fov * .pi / 360
        let sinGround = (R + h) / R * sin(half)
        let central = sinGround >= 1 ? acos(R / (R + h)) : asin(sinGround) - half
        return 2 * R * central
    }
}

struct SatelliteInfoSection: View {
    let info: SatelliteInfo
    var mapActions: MapActions?
    @Environment(\.theme) private var theme
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            PopupSectionHeader("Orbit", icon: "globe.asia.australia")
            WorldFieldGrid(rows: rows)
            Text("Values as reported by the feed when it was fetched; the app does not propagate orbits.")
                .font(.caption2)
                .foregroundStyle(theme.textMuted)
            if let mapActions, let sub = info.subPoint {
                Button {
                    let km = info.altitudeKm.map(SatelliteInfo.footprintKm(altKm:))
                    // Without a stated altitude there is no lens geometry to
                    // honour, so frame a plain ~200 km view of the sub-point.
                    let spanDeg = min(60, max(0.05, (km ?? 200) / 111.32))
                    mapActions.viewBelow(sub, spanDeg)
                    dismiss()
                } label: {
                    Label("View below", systemImage: "binoculars")
                        .frame(maxWidth: .infinity)
                }
                .buttonStyle(.borderedProminent)
                if info.altitudeKm == nil {
                    Text("Altitude unavailable: the view is framed at a fixed ~200 km, not the satellite's real footprint.")
                        .font(.caption2)
                        .foregroundStyle(theme.textMuted)
                }
            }
        }
    }

    private var rows: [(String, String)] {
        var r: [(String, String)] = []
        if let n = info.noradId { r.append(("NORAD", n)) }
        if let a = info.altitudeKm {
            r.append(("Altitude", "\(Int(a.rounded()).formatted()) km"))
        } else if let u = info.altitudeUnstated {
            r.append(("Altitude", "\(u.formatted()) (unit not stated by the feed)"))
        } else {
            r.append(("Altitude", "altitude unavailable"))
        }
        r.append(("Velocity", info.velocityKmS.map { String(format: "%.2f km/s", $0) } ?? "unavailable"))
        r.append(("Sub-point", info.subPoint.map(WorldFormat.coord) ?? "unavailable"))
        if let i = info.inclinationDeg { r.append(("Inclination", String(format: "%.1f°", i))) }
        if let c = info.category { r.append(("Category", c)) }
        if let e = info.epoch { r.append(("Epoch / fetched", e)) }
        return r
    }
}

/// The world-feature sections a popup shows above its usual content:
/// earthquake card, aircraft follow card or satellite orbit section.
struct WorldFeatureSections: View {
    let feature: GeoFeature
    var mapActions: MapActions?

    var body: some View {
        if let quake = QuakeInfo(feature) {
            QuakeInfoSection(info: quake)
        } else if let hex = AircraftDetect.hex(for: feature) {
            AircraftFollowSection(feature: feature, hex: hex, mapActions: mapActions)
        } else if let sat = SatelliteInfo(feature) {
            SatelliteInfoSection(info: sat, mapActions: mapActions)
        }
    }
}
