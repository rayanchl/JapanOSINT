import SwiftUI
import MapKit
import CoreLocation
import CoreGraphics
import ImageIO
import Observation

// ─────────────────────────────────────────────────────────────────────────────
// XYZ raster tiles drawn over a SwiftUI `Map`.
//
// SwiftUI's `Map` has no tile-overlay content (MKTileOverlay is MKMapView
// only), so the tiles are ordinary images laid over the map: each tile's
// north-west / north-east / south-west corners are projected through the
// `MapProxy` and the image gets the affine transform that maps its square onto
// them. That is exact for a flat camera at any heading. A pitched (3D) camera
// is not affine, so the overlay hides itself and says why instead of drawing
// misregistered imagery.
//
// The overlay sits above the map's annotations and never takes touches.
// ─────────────────────────────────────────────────────────────────────────────

/// A tiled raster: where tile (z, x, y) lives and the zooms it exists at.
struct RasterTileSource {
    /// Identity of the imagery (changes per radar frame so tiles reload).
    let id: String
    let minZoom: Int
    let maxZoom: Int
    /// Lon/lat box outside which the source has no tiles (nil = world).
    var bounds: (minLon: Double, minLat: Double, maxLon: Double, maxLat: Double)? = nil
    /// Himawari B13 greyscale → cloud alpha (see `TileImageCache.keyHimawari`).
    var keyHimawari: Bool = false
    /// Hard cap on tiles drawn at once (tile budget / courtesy to upstreams).
    var maxTiles: Int = 48
    let url: (Int, Int, Int) -> URL?
}

/// Per-overlay tile load outcome, shown in the overlay's status chip.
@Observable
final class TileLoadStatus {
    var loaded = 0
    var failed = 0
    var lastError: String?
    var sourceId: String = ""

    func reset(for id: String) {
        guard id != sourceId else { return }
        sourceId = id
        loaded = 0
        failed = 0
        lastError = nil
    }
}

/// Process-wide decoded-tile cache. Decoding a 256 px tile is cheap, so it
/// runs on the main actor after the (async) download.
final class TileImageCache {
    static let shared = TileImageCache()

    private final class Box {
        let image: CGImage
        init(_ image: CGImage) { self.image = image }
    }

    private let cache: NSCache<NSURL, Box> = {
        let c = NSCache<NSURL, Box>()
        c.countLimit = 400
        return c
    }()

    func cached(_ url: URL) -> CGImage? {
        cache.object(forKey: url as NSURL)?.image
    }

    func load(_ url: URL, keyHimawari: Bool) async throws -> CGImage {
        if let hit = cached(url) { return hit }
        let data = try await PublicFetch.data(url, timeout: 20)
        guard let decoded = Self.decode(data) else { throw APIError.decoding(TileDecodeError()) }
        let image = keyHimawari ? (Self.keyHimawari(decoded) ?? decoded) : decoded
        cache.setObject(Box(image), forKey: url as NSURL)
        return image
    }

    struct TileDecodeError: LocalizedError {
        var errorDescription: String? { "tile is not an image" }
    }

    static func decode(_ data: Data) -> CGImage? {
        guard let src = CGImageSourceCreateWithData(data as CFData, nil) else { return nil }
        return CGImageSourceCreateImageAtIndex(src, 0, nil)
    }

    /// JMA Himawari-9 B13 (10.4 µm IR) tiles are greyscale JPEG: cold cloud
    /// tops bright, warm ground mid-grey, space black. JPEG has no alpha, so
    /// grey is keyed to opacity (cold = opaque) and lit with a cool-grey →
    /// white ramp. Same constants as the web client (weather/liveClouds.js
    /// `keyHimawari`: clear at 100, solid at 200, shade rgb 112,126,148).
    static func keyHimawari(_ image: CGImage) -> CGImage? {
        let w = image.width, h = image.height
        guard w > 0, h > 0 else { return nil }
        let bytesPerRow = w * 4
        var buf = [UInt8](repeating: 0, count: bytesPerRow * h)
        let space = CGColorSpaceCreateDeviceRGB()
        let info = CGImageAlphaInfo.premultipliedLast.rawValue
        let ok: Bool = buf.withUnsafeMutableBytes { raw -> Bool in
            guard let ctx = CGContext(data: raw.baseAddress, width: w, height: h,
                                      bitsPerComponent: 8, bytesPerRow: bytesPerRow,
                                      space: space, bitmapInfo: info) else { return false }
            ctx.draw(image, in: CGRect(x: 0, y: 0, width: w, height: h))
            return true
        }
        guard ok else { return nil }
        func smooth(_ e0: Double, _ e1: Double, _ v: Double) -> Double {
            let t = min(1, max(0, (v - e0) / (e1 - e0)))
            return t * t * (3 - 2 * t)
        }
        let shade: (Double, Double, Double) = (112, 126, 148)
        var k = 0
        while k < buf.count {
            let v = Double(buf[k])
            let a = v < 8 ? 0 : smooth(100, 200, v)
            let lum = 0.55 + 0.45 * smooth(100, 240, v)
            // Premultiplied: colour channels scaled by alpha.
            buf[k]     = UInt8(max(0, min(255, (shade.0 + (255 - shade.0) * lum) * a)))
            buf[k + 1] = UInt8(max(0, min(255, (shade.1 + (255 - shade.1) * lum) * a)))
            buf[k + 2] = UInt8(max(0, min(255, (shade.2 + (255 - shade.2) * lum) * a)))
            buf[k + 3] = UInt8(max(0, min(255, a * 255)))
            k += 4
        }
        return buf.withUnsafeMutableBytes { raw -> CGImage? in
            guard let ctx = CGContext(data: raw.baseAddress, width: w, height: h,
                                      bitsPerComponent: 8, bytesPerRow: bytesPerRow,
                                      space: space, bitmapInfo: info) else { return nil }
            return ctx.makeImage()
        }
    }
}

/// One tile, placed: its URL and the transform from a 256×256 square onto
/// the projected tile corners.
struct PlacedTile: Identifiable {
    let id: String
    let url: URL
    let transform: CGAffineTransform
}

enum TileMath {
    static let tilePx: Double = 256

    /// Integer web-mercator zoom whose 256 px tiles best match the view.
    static func zoom(for viewport: MapViewport) -> Int {
        guard viewport.size.width > 0, viewport.rect.size.width > 0 else { return 0 }
        let pxPerMapPoint = Double(viewport.size.width) / viewport.rect.size.width
        let z = log2(MKMapSize.world.width * pxPerMapPoint / tilePx)
        return z.isFinite ? Int(z.rounded()) : 0
    }

    /// Lon/lat of a tile's west/north (x, y) or east/south (x+1, y+1) edge.
    static func lon(_ x: Int, _ z: Int) -> Double { Double(x) / Double(1 << z) * 360 - 180 }
    static func lat(_ y: Int, _ z: Int) -> Double {
        let n = Double.pi - 2 * Double.pi * Double(y) / Double(1 << z)
        return 180 / Double.pi * atan(0.5 * (exp(n) - exp(-n)))
    }

    /// The tiles covering the viewport at a zoom chosen within the source's
    /// range and tile cap. `trimmed` is true when even the coarsest allowed
    /// zoom needed more tiles than the cap and the outer ones were dropped.
    static func place(_ source: RasterTileSource, viewport: MapViewport,
                      proxy: MapProxy) -> (tiles: [PlacedTile], zoom: Int, trimmed: Bool) {
        var z = min(max(zoom(for: viewport), source.minZoom), source.maxZoom)
        let rect = viewport.rect
        let worldW = MKMapSize.world.width

        func ranges(_ z: Int) -> (ClosedRange<Int>, ClosedRange<Int>)? {
            let n = 1 << z
            let s = worldW / Double(n)
            var x0 = max(0, Int((rect.minX / s).rounded(.down)))
            var x1 = min(n - 1, Int((rect.maxX / s).rounded(.down)))
            var y0 = max(0, Int((rect.minY / s).rounded(.down)))
            var y1 = min(n - 1, Int((rect.maxY / s).rounded(.down)))
            if let b = source.bounds {
                // Clip to the source's own coverage.
                let bx0 = Int(((b.minLon + 180) / 360 * Double(n)).rounded(.down))
                let bx1 = Int(((b.maxLon + 180) / 360 * Double(n)).rounded(.down))
                let top = MKMapPoint(CLLocationCoordinate2D(latitude: b.maxLat, longitude: b.minLon))
                let bot = MKMapPoint(CLLocationCoordinate2D(latitude: b.minLat, longitude: b.minLon))
                let by0 = Int((top.y / s).rounded(.down))
                let by1 = Int((bot.y / s).rounded(.down))
                x0 = max(x0, bx0); x1 = min(x1, bx1)
                y0 = max(y0, by0); y1 = min(y1, by1)
            }
            guard x0 <= x1, y0 <= y1 else { return nil }
            return (x0...x1, y0...y1)
        }

        while z > source.minZoom, let r = ranges(z), r.0.count * r.1.count > source.maxTiles {
            z -= 1
        }
        guard let r = ranges(z) else { return ([], z, false) }
        let xs = r.0, ys = r.1

        var keys: [(x: Int, y: Int)] = []
        for x in xs { for y in ys { keys.append((x, y)) } }
        var trimmed = false
        if keys.count > source.maxTiles {
            // Keep the ones nearest the view centre.
            let n = Double(1 << z)
            let cx = rect.midX / worldW * n, cy = rect.midY / worldW * n
            keys.sort {
                hypot(Double($0.x) + 0.5 - cx, Double($0.y) + 0.5 - cy)
                    < hypot(Double($1.x) + 0.5 - cx, Double($1.y) + 0.5 - cy)
            }
            keys = Array(keys.prefix(source.maxTiles))
            trimmed = true
        }

        var out: [PlacedTile] = []
        out.reserveCapacity(keys.count)
        for k in keys {
            guard let url = source.url(z, k.x, k.y) else { continue }
            let west = lon(k.x, z), east = lon(k.x + 1, z)
            let north = lat(k.y, z), south = lat(k.y + 1, z)
            guard let nw = proxy.convert(CLLocationCoordinate2D(latitude: north, longitude: west), to: .local),
                  let ne = proxy.convert(CLLocationCoordinate2D(latitude: north, longitude: east), to: .local),
                  let sw = proxy.convert(CLLocationCoordinate2D(latitude: south, longitude: west), to: .local)
            else { continue }
            let t = CGAffineTransform(
                a: (ne.x - nw.x) / tilePx, b: (ne.y - nw.y) / tilePx,
                c: (sw.x - nw.x) / tilePx, d: (sw.y - nw.y) / tilePx,
                tx: nw.x, ty: nw.y
            )
            out.append(PlacedTile(id: "\(source.id)/\(z)/\(k.x)/\(k.y)", url: url, transform: t))
        }
        return (out, z, trimmed)
    }
}

/// The tiles of one source over the map.
struct RasterTileOverlay: View {
    let source: RasterTileSource
    let viewport: MapViewport
    let proxy: MapProxy
    let status: TileLoadStatus
    var opacity: Double = 0.75

    var body: some View {
        let placed = viewport.isFlat
            ? TileMath.place(source, viewport: viewport, proxy: proxy).tiles
            : []
        ZStack(alignment: .topLeading) {
            ForEach(placed) { tile in
                TileImageView(url: tile.url, keyHimawari: source.keyHimawari, status: status)
                    .frame(width: TileMath.tilePx, height: TileMath.tilePx)
                    .transformEffect(tile.transform)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .opacity(opacity)
        .allowsHitTesting(false)
        .accessibilityHidden(true)
        .onAppear { status.reset(for: source.id) }
        .onChange(of: source.id) { _, id in status.reset(for: id) }
    }
}

private struct TileImageView: View {
    let url: URL
    let keyHimawari: Bool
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
                let img = try await TileImageCache.shared.load(url, keyHimawari: keyHimawari)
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
