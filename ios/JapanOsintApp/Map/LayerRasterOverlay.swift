import SwiftUI
import MapKit
import CoreLocation

// ─────────────────────────────────────────────────────────────────────────────
// RASTER-modality server layers (core/layers.def: satellite-imagery,
// jp-satellite-imagery, ...).
//
// Same contract as the web client (client/src/components/map/renderers/
// modalityRenderers.js `resolveRasterSources` / `renderByModality` 'raster'):
// the imagery comes from URLs the features themselves carry —
//   • an XYZ tile template ({z}/{x}/{y}) in tile_url, tiles, tile_template,
//     xyz_url, tile, url or href  → drawn with `RasterTileOverlay`;
//   • otherwise a georeferenced image (png/jpg/webp/gif/tif URL in image_url,
//     image, preview_url, thumbnail_url, browse_url, url or href) placed on
//     the feature's bbox (properties.bbox or its polygon extent).
// Nothing is invented: a feature with no usable URL contributes no imagery,
// and its footprint is still drawn by MapTab's ordinary geometry content.
// ─────────────────────────────────────────────────────────────────────────────

/// What one raster layer's features carry.
struct LayerRasterSources {
    struct GeoImage {
        let url: URL
        let west: Double, south: Double, east: Double, north: Double
    }

    let layerId: String
    var tileTemplates: [String] = []
    var images: [GeoImage] = []
    var scanned = 0

    var isEmpty: Bool { tileTemplates.isEmpty && images.isEmpty }

    private static let tileKeys = ["tile_url", "tiles", "tile_template", "xyz_url", "tile", "url", "href"]
    private static let imageKeys = ["image_url", "image", "preview_url", "thumbnail_url", "browse_url", "url", "href"]

    private static func isTileTemplate(_ v: String) -> Bool {
        v.contains("{z}") && v.contains("{x}") && v.contains("{y}")
    }

    private static func isImageURL(_ v: String) -> Bool {
        let lower = v.lowercased()
        guard lower.hasPrefix("http://") || lower.hasPrefix("https://") else { return false }
        return v.range(of: #"\.(png|jpe?g|webp|gif|tiff?)(\?|$)"#,
                       options: [.regularExpression, .caseInsensitive]) != nil
    }

    private static func number(_ a: Any?) -> Double? {
        if let d = a as? Double { return d.isFinite ? d : nil }
        if let i = a as? Int { return Double(i) }
        return nil
    }

    /// [w, s, e, n] from `properties.bbox`, else the polygon's own extent.
    private static func bbox(of f: GeoFeature) -> (Double, Double, Double, Double)? {
        if let arr = f.properties["bbox"]?.value as? [Any], arr.count == 4 {
            let n = arr.compactMap { number($0) }
            if n.count == 4, n[0] < n[2], n[1] < n[3] { return (n[0], n[1], n[2], n[3]) }
        }
        let rings: [[CLLocationCoordinate2D]]
        switch f.geometry {
        case .polygon(let r):       rings = r
        case .multiPolygon(let ps): rings = ps.flatMap { $0 }
        default:                    return nil
        }
        var minX = Double.infinity, minY = Double.infinity
        var maxX = -Double.infinity, maxY = -Double.infinity
        for ring in rings {
            for c in ring {
                minX = min(minX, c.longitude); maxX = max(maxX, c.longitude)
                minY = min(minY, c.latitude);  maxY = max(maxY, c.latitude)
            }
        }
        guard minX.isFinite, minX < maxX, minY < maxY else { return nil }
        return (minX, minY, maxX, maxY)
    }

    /// Scan every feature of a raster layer for imagery it carries.
    static func resolve(layerId: String, features: [GeoFeature]) -> LayerRasterSources {
        var out = LayerRasterSources(layerId: layerId)
        var seen = Set<String>()
        for f in features {
            out.scanned += 1
            var hit = false
            for k in tileKeys {
                let raw = f.properties[k]?.value
                let v: String? = (raw as? String) ?? ((raw as? [Any])?.first as? String)
                if let v, isTileTemplate(v), !seen.contains(v) {
                    seen.insert(v)
                    out.tileTemplates.append(v)
                    hit = true
                    break
                }
            }
            if hit { continue }
            for k in imageKeys {
                guard let v = f.properties[k]?.value as? String,
                      isImageURL(v), !seen.contains(v),
                      let url = URL(string: v),
                      let b = bbox(of: f) else { continue }
                seen.insert(v)
                out.images.append(GeoImage(url: url, west: b.0, south: b.1, east: b.2, north: b.3))
                break
            }
        }
        return out
    }

    /// `RasterTileSource` for one template. Zoom range 0–22 mirrors
    /// MapLibre's raster-source default, which is what the site uses.
    static func tileSource(layerId: String, template: String) -> RasterTileSource {
        RasterTileSource(id: tileSourceId(layerId: layerId, template: template), minZoom: 0, maxZoom: 22) { z, x, y in
            URL(string: template
                .replacingOccurrences(of: "{z}", with: String(z))
                .replacingOccurrences(of: "{x}", with: String(x))
                .replacingOccurrences(of: "{y}", with: String(y)))
        }
    }

    /// Status-book key of one tile template's overlay.
    static func tileSourceId(layerId: String, template: String) -> String {
        "layer:\(layerId):\(template)"
    }

    /// Status-book key of one layer's georeferenced images.
    static func imagesStatusId(layerId: String) -> String {
        "layer:\(layerId):images"
    }

    /// Every status-book key this layer's imagery loads under.
    var statusIds: [String] {
        tileTemplates.map { Self.tileSourceId(layerId: layerId, template: $0) }
            + [Self.imagesStatusId(layerId: layerId)]
    }
}

/// One `TileLoadStatus` per raster source id, created on first use so each
/// `RasterTileOverlay` resets only its own counts. Plain class: handing out a
/// status is not a SwiftUI state change.
final class LayerRasterStatusBook {
    private var book: [String: TileLoadStatus] = [:]

    func status(for id: String) -> TileLoadStatus {
        if let s = book[id] { return s }
        let s = TileLoadStatus()
        book[id] = s
        return s
    }

    /// Failed loads across the given source ids (reads only `failed` /
    /// `lastError`, so successful loads do not re-render the reader).
    func failures(for ids: [String]) -> (count: Int, lastError: String?) {
        var n = 0
        var last: String?
        for id in ids {
            guard let s = book[id] else { continue }
            if s.failed > 0 {
                n += s.failed
                last = s.lastError ?? last
            }
        }
        return (n, last)
    }
}

/// One active raster layer as the overlay draws it.
struct LayerRasterEntry: Identifiable {
    let sources: LayerRasterSources
    let opacity: Double
    var id: String { sources.layerId }
}

/// Imagery of every active raster layer over the map. Lives in the Map's
/// `.overlay` beside `WorldMapOverlays`; never takes touches.
struct LayerRasterOverlay: View {
    let proxy: MapProxy
    let viewport: MapViewport
    /// One entry per active raster layer.
    let layers: [LayerRasterEntry]
    let statusBook: LayerRasterStatusBook

    var body: some View {
        ZStack {
            ForEach(layers) { entry in
                let layerId = entry.sources.layerId
                ForEach(entry.sources.tileTemplates, id: \.self) { template in
                    let source = LayerRasterSources.tileSource(layerId: layerId, template: template)
                    RasterTileOverlay(source: source, viewport: viewport, proxy: proxy,
                                      status: statusBook.status(for: source.id),
                                      opacity: entry.opacity)
                }
                if !entry.sources.images.isEmpty {
                    GeoImagesOverlay(images: entry.sources.images, viewport: viewport, proxy: proxy,
                                     status: statusBook.status(for: LayerRasterSources.imagesStatusId(layerId: layerId)))
                        .opacity(entry.opacity)
                }
            }
        }
        .allowsHitTesting(false)
        .accessibilityHidden(true)
    }
}

/// Georeferenced images placed on their bbox through the `MapProxy` (the
/// same affine placement `TileMath.place` uses for tiles: exact for a flat
/// camera, hidden when pitched). Images outside the view are not loaded.
private struct GeoImagesOverlay: View {
    let images: [LayerRasterSources.GeoImage]
    let viewport: MapViewport
    let proxy: MapProxy
    let status: TileLoadStatus

    private struct Placed: Identifiable {
        let id: String
        let url: URL
        let transform: CGAffineTransform
    }

    private func placed() -> [Placed] {
        guard viewport.isFlat else { return [] }
        let rect = viewport.rect
        let px = TileMath.tilePx
        var out: [Placed] = []
        for (i, im) in images.enumerated() {
            let nwC = CLLocationCoordinate2D(latitude: im.north, longitude: im.west)
            let seC = CLLocationCoordinate2D(latitude: im.south, longitude: im.east)
            let a = MKMapPoint(nwC), b = MKMapPoint(seC)
            let box = MKMapRect(x: min(a.x, b.x), y: min(a.y, b.y),
                                width: abs(b.x - a.x), height: abs(b.y - a.y))
            guard box.intersects(rect) else { continue }
            guard let nw = proxy.convert(nwC, to: .local),
                  let ne = proxy.convert(CLLocationCoordinate2D(latitude: im.north, longitude: im.east), to: .local),
                  let sw = proxy.convert(CLLocationCoordinate2D(latitude: im.south, longitude: im.west), to: .local)
            else { continue }
            let t = CGAffineTransform(
                a: (ne.x - nw.x) / px, b: (ne.y - nw.y) / px,
                c: (sw.x - nw.x) / px, d: (sw.y - nw.y) / px,
                tx: nw.x, ty: nw.y
            )
            out.append(Placed(id: "\(i)|\(im.url.absoluteString)", url: im.url, transform: t))
        }
        return out
    }

    var body: some View {
        let items = placed()
        ZStack(alignment: .topLeading) {
            ForEach(items) { item in
                GeoImageView(url: item.url, status: status)
                    .frame(width: TileMath.tilePx, height: TileMath.tilePx)
                    .transformEffect(item.transform)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    }
}

private struct GeoImageView: View {
    let url: URL
    let status: TileLoadStatus
    @State private var image: CGImage?

    var body: some View {
        Group {
            if let image {
                Image(decorative: image, scale: 1)
                    .resizable()
                    .interpolation(.medium)
            } else {
                Color.clear
            }
        }
        .task(id: url) {
            if let hit = TileImageCache.shared.cached(url) {
                image = hit
                return
            }
            image = nil
            do {
                let img = try await TileImageCache.shared.load(url, keyHimawari: false)
                guard !Task.isCancelled else { return }
                image = img
                status.loaded += 1
            } catch {
                if Task.isCancelled { return }
                if let u = error as? URLError, u.code == .cancelled { return }
                status.failed += 1
                status.lastError = WorldFetchError.describe(error)
            }
        }
    }
}
