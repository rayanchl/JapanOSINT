import SwiftUI
import MapKit
import CoreLocation
import Observation

// ─────────────────────────────────────────────────────────────────────────────
// Shared plumbing for the world map features (rain radar, wind, clouds, camera
// previews, quake FX, dossier, aircraft follow, satellite view-below).
//
// Client-only overlay toggles live in UserDefaults (@AppStorage), not in the
// SwiftData `AppPreferences` row: they are view preferences with no server
// meaning, and adding columns to that model would need a schema migration.
// ─────────────────────────────────────────────────────────────────────────────

enum WorldOverlayKeys {
    static let rainRadar      = "world.overlay.rainRadar"
    static let wind           = "world.overlay.wind"
    static let clouds         = "world.overlay.clouds"
    static let cameraPreviews = "world.overlay.cameraPreviews"
}

/// The four client-side overlay switches. Used in the Layers panel and the
/// map's ⋯ menu so both surfaces flip the same stored values.
struct WorldOverlayToggles: View {
    @AppStorage(WorldOverlayKeys.rainRadar)      private var rain = false
    @AppStorage(WorldOverlayKeys.wind)           private var wind = false
    @AppStorage(WorldOverlayKeys.clouds)         private var clouds = false
    @AppStorage(WorldOverlayKeys.cameraPreviews) private var previews = false

    var body: some View {
        Toggle(isOn: $rain) {
            Label("Rain radar", systemImage: "cloud.rain")
        }
        Toggle(isOn: $wind) {
            Label("Wind (GFS)", systemImage: "wind")
        }
        Toggle(isOn: $clouds) {
            Label("Live clouds (Himawari IR)", systemImage: "cloud")
        }
        Toggle(isOn: $previews) {
            Label("Camera previews", systemImage: "video.badge.waveform")
        }
    }
}

// MARK: - Live viewport

/// The map's camera as it moves (continuous updates). An `@Observable` class
/// held in MapTab's `@State` and only WRITTEN there, so the per-frame updates
/// re-render the overlay views that read it, not the whole map tab.
@Observable
final class MapViewport {
    var rect: MKMapRect = .world
    var camera: MapCamera?
    var size: CGSize = .zero

    /// Degrees of longitude across the view (a zoom proxy).
    var longitudeSpan: Double {
        rect.size.width / MKMapSize.world.width * 360
    }

    /// True when the map is close enough to north-up and flat that a raster
    /// drawn from projected corners lines up with the basemap.
    var isFlat: Bool {
        (camera?.pitch ?? 0) < 1
    }
}

// MARK: - Map actions for popups

/// What a popup may ask the map to do. Passed by MapTab through
/// `featurePopup(for:showsMiniMap:mapActions:)`; nil elsewhere (e.g. the
/// Saved tab), where map-driving buttons are hidden rather than shown dead.
struct MapActions {
    /// Centre on a coordinate. `spanDegrees` nil keeps the current zoom.
    var recentre: (CLLocationCoordinate2D, Double?) -> Void
    /// Switch the basemap to satellite imagery and fly to the coordinate.
    var viewBelow: (CLLocationCoordinate2D, Double) -> Void
    /// Show (or clear, with nil) the live position of a followed aircraft.
    var markAircraft: (CLLocationCoordinate2D?, Double?) -> Void
}

// MARK: - Shared small views

/// The honest "this is not available" line every world feature uses.
struct WorldUnavailableNote: View {
    let text: String
    var icon: String = "exclamationmark.triangle"
    @Environment(\.theme) private var theme

    var body: some View {
        Label(text, systemImage: icon)
            .font(.caption)
            .foregroundStyle(theme.textMuted)
            .frame(maxWidth: .infinity, alignment: .leading)
    }
}

/// Two-column key/value grid styled like the popups' property tables.
struct WorldFieldGrid: View {
    let rows: [(String, String)]
    @Environment(\.theme) private var theme

    var body: some View {
        VStack(spacing: 1) {
            ForEach(Array(rows.enumerated()), id: \.offset) { _, row in
                HStack(alignment: .top, spacing: Space.sm) {
                    Text(row.0)
                        .font(.caption.bold())
                        .foregroundStyle(theme.textMuted)
                        .frame(width: 110, alignment: .leading)
                    Text(row.1)
                        .font(.caption)
                        .foregroundStyle(theme.text)
                        .textSelection(.enabled)
                        .frame(maxWidth: .infinity, alignment: .leading)
                }
                .padding(Space.sm)
                .background(theme.surfaceElevated)
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: Radius.md))
    }
}

enum WorldFormat {
    static func coord(_ c: CLLocationCoordinate2D) -> String {
        String(format: "%.4f°%@ %.4f°%@",
               abs(c.latitude), c.latitude >= 0 ? "N" : "S",
               abs(c.longitude), c.longitude >= 0 ? "E" : "W")
    }

    static func distance(_ km: Double?) -> String {
        guard let km, km.isFinite else { return "—" }
        if km < 1 { return "\(Int((km * 1000).rounded())) m" }
        if km < 10 { return String(format: "%.1f km", km) }
        return "\(Int(km.rounded()).formatted()) km"
    }

    static func population(_ n: Double?) -> String? {
        guard let v = n, v.isFinite, v > 0 else { return nil }
        if v >= 1e9 { return String(format: "%.2f B", v / 1e9) }
        if v >= 1e6 { return String(format: "%.1f M", v / 1e6) }
        if v >= 1e3 { return "\(Int((v / 1e3).rounded())) k" }
        return String(Int(v.rounded()))
    }

    /// ISO-8601 with or without fractional seconds.
    static func parseISO(_ s: String?) -> Date? {
        guard let s, !s.isEmpty else { return nil }
        let f = ISO8601DateFormatter()
        f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        if let d = f.date(from: s) { return d }
        f.formatOptions = [.withInternetDateTime]
        return f.date(from: s)
    }

    /// Unix seconds / milliseconds (number or all-digit string) / ISO string → Date.
    static func parseTime(_ v: Any?) -> Date? {
        if let s = v as? String {
            if !s.isEmpty, s.allSatisfy(\.isNumber), let d = Double(s) {
                return Date(timeIntervalSince1970: d < 1e12 ? d : d / 1000)
            }
            return parseISO(s)
        }
        guard let d = PropValue.double(v) else { return nil }
        return Date(timeIntervalSince1970: d < 1e12 ? d : d / 1000)
    }

    static func utc(_ d: Date) -> String {
        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.timeZone = TimeZone(identifier: "UTC")
        f.dateFormat = "yyyy-MM-dd HH:mm 'UTC'"
        return f.string(from: d)
    }
}
