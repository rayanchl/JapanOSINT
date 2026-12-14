import SwiftUI
import MapKit
import CoreLocation
import Observation

// ─────────────────────────────────────────────────────────────────────────────
// Weather overlays: rain radar (RainViewer world / JMA nowcast Japan) with a
// frame slider + play loop, live clouds (JMA Himawari-9 B13 IR, latest frame)
// and GFS wind arrows from the engine's wind grid.
//
// Ported in behaviour from the web client (client/src/world/weather/rain.js,
// windField.js, liveClouds.js; OSIRIS, MIT). Every fetch failure is stated in
// the panel ("… unavailable (HTTP 404)"); nothing is drawn from made-up data.
// ─────────────────────────────────────────────────────────────────────────────

enum WorldLoadState: Equatable {
    case idle
    case loading
    case ready
    case failed(String)
}

private let utc14: DateFormatter = {
    let f = DateFormatter()
    f.locale = Locale(identifier: "en_US_POSIX")
    f.timeZone = TimeZone(identifier: "UTC")
    f.dateFormat = "yyyyMMddHHmmss"
    return f
}()

/// JMA targetTimes_*.json entry.
nonisolated struct JmaTargetTime: Decodable, Sendable {
    let basetime: String
    let validtime: String
}

// MARK: - Rain radar

enum RainSource: String, CaseIterable, Identifiable {
    case rainviewer, jma
    var id: String { rawValue }
    var label: String { self == .jma ? "JMA (Japan)" : "RainViewer" }
    var attribution: String { self == .jma ? "降水ナウキャスト © 気象庁 JMA" : "Radar © RainViewer" }
}

struct RadarFrame: Identifiable {
    let time: Date
    let tiles: RasterTileSource
    var id: String { tiles.id }
}

@Observable
final class RainRadarModel {
    var source: RainSource = .rainviewer
    var frames: [RadarFrame] = []
    var index: Int = 0
    var playing = false
    var state: WorldLoadState = .idle
    @ObservationIgnored private var playTask: Task<Void, Never>?

    var current: RadarFrame? { frames.indices.contains(index) ? frames[index] : nil }

    private nonisolated struct RainViewerIndex: Decodable, Sendable {
        let host: String?
        let radar: Radar?
        nonisolated struct Radar: Decodable, Sendable { let past: [Frame]? }
        nonisolated struct Frame: Decodable, Sendable { let time: Double; let path: String }
    }

    func load() async {
        let wanted = source
        if frames.isEmpty { state = .loading }
        do {
            let loaded: [RadarFrame]
            switch wanted {
            case .rainviewer:
                guard let url = URL(string: "https://api.rainviewer.com/public/weather-maps.json") else { return }
                let idx: RainViewerIndex = try await PublicFetch.json(url)
                guard let host = idx.host, !host.isEmpty else {
                    throw APIError.http(-1, "index has no host")
                }
                loaded = (idx.radar?.past ?? []).map { f in
                    let tiles = RasterTileSource(id: "rv:\(f.path)", minZoom: 0, maxZoom: 7) { z, x, y in
                        URL(string: "\(host)\(f.path)/256/\(z)/\(x)/\(y)/2/1_1.png")
                    }
                    return RadarFrame(time: Date(timeIntervalSince1970: f.time), tiles: tiles)
                }
            case .jma:
                guard let url = URL(string: "https://www.jma.go.jp/bosai/jmatile/data/nowc/targetTimes_N1.json") else { return }
                let times: [JmaTargetTime] = try await PublicFetch.json(url)
                loaded = times
                    .filter { $0.basetime == $0.validtime }
                    .compactMap { t -> RadarFrame? in
                        guard let date = utc14.date(from: t.validtime) else { return nil }
                        let base = t.basetime, valid = t.validtime
                        var tiles = RasterTileSource(id: "jma:\(base)", minZoom: 4, maxZoom: 10) { z, x, y in
                            URL(string: "https://www.jma.go.jp/bosai/jmatile/data/nowc/\(base)/none/\(valid)/surf/hrpns/\(z)/\(x)/\(y).png")
                        }
                        tiles.bounds = (118, 20, 150, 48)
                        return RadarFrame(time: date, tiles: tiles)
                    }
            }
            guard wanted == source else { return }   // source switched mid-flight
            let sorted = loaded.sorted { $0.time < $1.time }
            let wasAtEnd = index >= frames.count - 1
            frames = sorted
            if wasAtEnd || !frames.indices.contains(index) { index = max(0, frames.count - 1) }
            state = sorted.isEmpty ? .failed("no frames published") : .ready
        } catch {
            guard wanted == source else { return }
            state = .failed(WorldFetchError.describe(error))
        }
    }

    func switchSource(_ s: RainSource) {
        stop()
        source = s
        frames = []
        index = 0
        state = .idle
    }

    func togglePlay() {
        playing ? stop() : start()
    }

    func start() {
        guard frames.count > 1 else { return }
        playing = true
        playTask?.cancel()
        playTask = Task { @MainActor [weak self] in
            while !Task.isCancelled {
                try? await Task.sleep(for: .milliseconds(800))
                guard let self, !Task.isCancelled else { return }
                if self.frames.isEmpty { continue }
                self.index = (self.index + 1) % self.frames.count
            }
        }
    }

    func stop() {
        playing = false
        playTask?.cancel()
        playTask = nil
    }
}

// MARK: - Live clouds (Himawari B13)

@Observable
final class CloudsModel {
    var frameTime: Date?
    var tiles: RasterTileSource?
    var state: WorldLoadState = .idle

    func load() async {
        if tiles == nil { state = .loading }
        do {
            guard let url = URL(string: "https://www.jma.go.jp/bosai/himawari/data/satimg/targetTimes_fd.json") else { return }
            let times: [JmaTargetTime] = try await PublicFetch.json(url)
            guard let latest = times.max(by: { $0.validtime < $1.validtime }) else {
                state = .failed("no frames published")
                return
            }
            let base = latest.basetime, valid = latest.validtime
            tiles = RasterTileSource(id: "himawari:\(base):\(valid)", minZoom: 3, maxZoom: 5,
                                     keyHimawari: true, maxTiles: 64) { z, x, y in
                URL(string: "https://www.jma.go.jp/bosai/himawari/data/satimg/\(base)/fd/\(valid)/B13/TBB/\(z)/\(x)/\(y).jpg")
            }
            frameTime = utc14.date(from: valid)
            state = .ready
        } catch {
            state = .failed(WorldFetchError.describe(error))
        }
    }
}

// MARK: - GFS wind

/// Beaufort bands as in client/src/world/weather/windField.js (m/s lower edge).
enum WindBands {
    struct Band { let from: Double; let name: String; let rgb: (Double, Double, Double); let alpha: Double }
    static let all: [Band] = [
        Band(from: 0,    name: "Calm to light breeze", rgb: (255, 255, 255), alpha: 0.3),
        Band(from: 3.4,  name: "Gentle breeze",        rgb: (255, 255, 255), alpha: 0.55),
        Band(from: 5.5,  name: "Moderate breeze",      rgb: (242, 232, 205), alpha: 0.72),
        Band(from: 8,    name: "Fresh breeze",         rgb: (230, 211, 163), alpha: 0.82),
        Band(from: 10.8, name: "Strong breeze",        rgb: (224, 192, 100), alpha: 0.9),
        Band(from: 13.9, name: "Near gale",            rgb: (212, 175, 55),  alpha: 0.95),
        Band(from: 17.2, name: "Gale",                 rgb: (235, 135, 45),  alpha: 1),
        Band(from: 24.5, name: "Storm",                rgb: (228, 80, 50),   alpha: 1),
    ]

    static func band(_ speed: Double) -> Int {
        var b = all.count - 1
        while b > 0 && speed < all[b].from { b -= 1 }
        return b
    }

    static func color(_ index: Int) -> Color {
        let b = all[max(0, min(all.count - 1, index))]
        return Color(.sRGB, red: b.rgb.0 / 255, green: b.rgb.1 / 255, blue: b.rgb.2 / 255, opacity: b.alpha)
    }
}

@Observable
final class WindModel {
    var grid: WindGrid?
    var run: Date?
    var valid: Date?
    var state: WorldLoadState = .idle

    func load(api: API) async {
        if grid == nil { state = .loading }
        do {
            let index = try await api.worldWindIndex()
            guard let run = index.run, let times = index.times, !times.isEmpty else {
                state = .failed("no GFS run published")
                return
            }
            // The latest step at or before now; else the first published one.
            let now = Date()
            let dated = times.compactMap { t in WorldFormat.parseISO(t).map { (t, $0) } }
            let pick = dated.filter { $0.1 <= now }.max { $0.1 < $1.1 } ?? dated.first
            guard let picked = pick else {
                state = .failed("unreadable forecast times")
                return
            }
            let timeStr = picked.0, validDate = picked.1
            let g = try await api.worldWindGrid(run: run, time: timeStr)
            guard g.ni > 1, g.nj > 1, g.u.count >= g.ni * g.nj, g.v.count >= g.ni * g.nj else {
                state = .failed("malformed wind grid")
                return
            }
            grid = g
            self.run = WorldFormat.parseISO(run)
            valid = validDate
            state = .ready
        } catch {
            state = .failed(WorldFetchError.describe(error))
        }
    }
}

/// Arrows sampled from the wind grid at a fixed screen spacing, pointing where
/// the wind blows TO, coloured and sized by Beaufort band.
struct WindArrowsOverlay: View {
    let grid: WindGrid
    let viewport: MapViewport
    let proxy: MapProxy

    private struct Arrow {
        let at: CGPoint
        let angle: Double   // radians, screen space, 0 = up, clockwise
        let length: Double
        let band: Int
    }

    var body: some View {
        let arrows = viewport.isFlat ? sample() : []
        Canvas { ctx, _ in
            for a in arrows {
                let dx = sin(a.angle), dy = -cos(a.angle)
                let half = a.length / 2
                let tail = CGPoint(x: a.at.x - dx * half, y: a.at.y - dy * half)
                let tip  = CGPoint(x: a.at.x + dx * half, y: a.at.y + dy * half)
                let head = min(6.0, a.length * 0.4)
                let left  = CGPoint(x: tip.x - head * sin(a.angle - 0.5), y: tip.y + head * cos(a.angle - 0.5))
                let right = CGPoint(x: tip.x - head * sin(a.angle + 0.5), y: tip.y + head * cos(a.angle + 0.5))
                var p = Path()
                p.move(to: tail); p.addLine(to: tip)
                p.move(to: left); p.addLine(to: tip); p.addLine(to: right)
                // Dark casing so pale (light-wind) arrows read on a light basemap.
                ctx.stroke(p, with: .color(.black.opacity(0.35)),
                           style: StrokeStyle(lineWidth: 3, lineCap: .round, lineJoin: .round))
                ctx.stroke(p, with: .color(WindBands.color(a.band)),
                           style: StrokeStyle(lineWidth: 1.6, lineCap: .round, lineJoin: .round))
            }
        }
        .allowsHitTesting(false)
        .accessibilityHidden(true)
    }

    private func sample() -> [Arrow] {
        let size = viewport.size
        guard size.width > 0, size.height > 0 else { return [] }
        let spacing: CGFloat = 44
        let heading = viewport.camera?.heading ?? 0
        var out: [Arrow] = []
        var y = spacing / 2
        while y < size.height {
            var x = spacing / 2
            while x < size.width {
                let pt = CGPoint(x: x, y: y)
                if let c = proxy.convert(pt, from: .local),
                   let w = grid.sample(lat: c.latitude, lon: c.longitude) {
                    let speed = hypot(w.u, w.v)
                    if speed > 0.2 {
                        let bearingTo = atan2(w.u, w.v)          // clockwise from north
                        let angle = bearingTo - heading * .pi / 180
                        let len = 10 + min(speed, 25) / 25 * 16
                        out.append(Arrow(at: pt, angle: angle, length: len, band: WindBands.band(speed)))
                    }
                }
                x += spacing
            }
            y += spacing
        }
        return out
    }
}

// MARK: - Panel

/// Compact controls + honest status for the active weather overlays. Sits
/// above the time slider.
struct WorldWeatherPanel: View {
    let rain: RainRadarModel?
    let clouds: CloudsModel?
    let wind: WindModel?
    let rainTiles: TileLoadStatus
    let cloudTiles: TileLoadStatus
    let viewport: MapViewport
    @Environment(\.theme) private var theme

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            if !viewport.isFlat {
                WorldUnavailableNote(text: "Weather overlays draw on a flat map: tilt back to 2D to see them.",
                                     icon: "view.2d")
            }
            if let rain { rainRow(rain) }
            if let clouds { cloudsRow(clouds) }
            if let wind { windRow(wind) }
        }
        .padding(.horizontal, 10)
        .padding(.vertical, Space.sm)
        .mapBarSurface(in: RoundedRectangle(cornerRadius: Radius.lg, style: .continuous))
    }

    @ViewBuilder
    private func rainRow(_ m: RainRadarModel) -> some View {
        VStack(alignment: .leading, spacing: Space.xs) {
            HStack(spacing: Space.sm) {
                Image(systemName: "cloud.rain").foregroundStyle(theme.accentAlt)
                    .accessibilityHidden(true)
                Picker("Radar source", selection: Binding(
                    get: { m.source },
                    set: { m.switchSource($0) }
                )) {
                    ForEach(RainSource.allCases) { s in Text(s.label).tag(s) }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                Button { m.togglePlay() } label: {
                    Image(systemName: m.playing ? "pause.fill" : "play.fill")
                        .frame(width: 28, height: 28)
                }
                .buttonStyle(.bordered)
                .disabled(m.frames.count < 2)
                .accessibilityLabel(m.playing ? "Pause radar loop" : "Play radar loop")
            }
            if m.frames.count > 1 {
                HStack(spacing: Space.sm) {
                    Slider(value: Binding(
                        get: { Double(m.index) },
                        set: { m.stop(); m.index = Int($0.rounded()) }
                    ), in: 0...Double(m.frames.count - 1), step: 1)
                    .accessibilityLabel("Radar frame")
                    if let t = m.current?.time {
                        Text(t, format: .dateTime.hour().minute())
                            .font(.caption2.monospacedDigit())
                            .foregroundStyle(theme.text)
                    }
                }
            }
            statusLine(state: m.state, what: "Rain radar", tiles: rainTiles,
                       extra: m.source.attribution
                        + (m.source == .jma ? " · Japan and its seas only" : ""))
        }
    }

    @ViewBuilder
    private func cloudsRow(_ m: CloudsModel) -> some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack(spacing: 6) {
                Image(systemName: "cloud").foregroundStyle(theme.accentAlt)
                    .accessibilityHidden(true)
                Text("Himawari-9 B13 IR")
                    .font(.caption.weight(.semibold))
                if let t = m.frameTime {
                    Text(WorldFormat.utc(t)).font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
            }
            statusLine(state: m.state, what: "Live clouds", tiles: cloudTiles,
                       extra: "© JMA · Asia-Pacific full disk")
        }
    }

    @ViewBuilder
    private func windRow(_ m: WindModel) -> some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack(spacing: 6) {
                Image(systemName: "wind").foregroundStyle(theme.accentAlt)
                    .accessibilityHidden(true)
                Text("GFS wind").font(.caption.weight(.semibold))
                if let v = m.valid {
                    Text("valid \(WorldFormat.utc(v))").font(.caption2.monospacedDigit())
                        .foregroundStyle(theme.textMuted)
                }
            }
            if m.state == .ready {
                HStack(spacing: 3) {
                    ForEach(WindBands.all.indices, id: \.self) { i in
                        RoundedRectangle(cornerRadius: 2)
                            .fill(WindBands.color(i))
                            .overlay(RoundedRectangle(cornerRadius: 2).stroke(.black.opacity(0.3), lineWidth: 0.5))
                            .frame(width: 14, height: 6)
                            .accessibilityLabel("\(WindBands.all[i].name) from \(WindBands.all[i].from.formatted()) m/s")
                    }
                    Text("0 → 24.5+ m/s (Beaufort)").font(.caption2).foregroundStyle(theme.textMuted)
                }
            }
            statusLine(state: m.state, what: "Wind data", tiles: nil, extra: "NOAA GFS")
        }
    }

    @ViewBuilder
    private func statusLine(state: WorldLoadState, what: String,
                            tiles: TileLoadStatus?, extra: String) -> some View {
        switch state {
        case .failed(let reason):
            Text("\(what) unavailable (\(reason))")
                .font(.caption2)
                .foregroundStyle(theme.danger)
        case .loading, .idle:
            HStack(spacing: 6) {
                ProgressView().controlSize(.mini)
                Text("Loading \(what.lowercased())…").font(.caption2).foregroundStyle(theme.textMuted)
            }
        case .ready:
            VStack(alignment: .leading, spacing: 1) {
                if let tiles, tiles.failed > 0 {
                    Text("\(tiles.failed) tile\(tiles.failed == 1 ? "" : "s") failed (\(tiles.lastError ?? "error"))")
                        .font(.caption2)
                        .foregroundStyle(theme.warning)
                }
                Text(extra).font(.caption2).foregroundStyle(theme.textMuted)
            }
        }
    }
}

// MARK: - Host

/// Everything raster/vector the weather features draw over the map, plus the
/// refresh loops that feed them. Lives in the Map's `.overlay` (inside the
/// `MapReader`), so per-frame camera updates re-render only this view.
struct WorldMapOverlays: View {
    let proxy: MapProxy
    let viewport: MapViewport
    let rain: RainRadarModel
    let clouds: CloudsModel
    let wind: WindModel
    let rainTiles: TileLoadStatus
    let cloudTiles: TileLoadStatus
    let rainOn: Bool
    let cloudsOn: Bool
    let windOn: Bool
    @EnvironmentObject var apiClient: APIClient

    var body: some View {
        ZStack {
            if cloudsOn, let tiles = clouds.tiles {
                RasterTileOverlay(source: tiles, viewport: viewport, proxy: proxy,
                                  status: cloudTiles, opacity: 0.85)
            }
            if rainOn, let frame = rain.current {
                RasterTileOverlay(source: frame.tiles, viewport: viewport, proxy: proxy,
                                  status: rainTiles, opacity: 0.7)
            }
            if windOn, let grid = wind.grid {
                WindArrowsOverlay(grid: grid, viewport: viewport, proxy: proxy)
            }
        }
        .allowsHitTesting(false)
        // Radar index: RainViewer publishes a frame every 10 min; re-read
        // every 5. Restarts when the source changes.
        .task(id: rainOn ? rain.source.rawValue : "off") {
            guard rainOn else { rain.stop(); return }
            while !Task.isCancelled {
                await rain.load()
                try? await Task.sleep(for: .seconds(300))
            }
        }
        .task(id: cloudsOn) {
            guard cloudsOn else { return }
            while !Task.isCancelled {
                await clouds.load()
                try? await Task.sleep(for: .seconds(600))
            }
        }
        .task(id: windOn) {
            guard windOn else { return }
            while !Task.isCancelled {
                await wind.load(api: apiClient.api)
                try? await Task.sleep(for: .seconds(1800))
            }
        }
    }
}
