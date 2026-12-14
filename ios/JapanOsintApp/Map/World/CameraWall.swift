import SwiftUI
import MapKit
import CoreLocation
import Observation

// ─────────────────────────────────────────────────────────────────────────────
// Camera previews on the map and the camera wall.
//
// Previews: at street-level zoom the nearest visible cameras (max 6) get a
// live thumbnail pinned above their marker. Only cameras whose feed resolves
// to a still image (direct snapshot URL, or the backend's
// /api/data/cameras/proxy?camera_uid= path, exactly as CameraFeedView builds
// it) get one; a YouTube / iframe / HLS camera is not turned into a fake still.
//
// Wall: up to 9 chosen cameras in a grid sheet, persisted in UserDefaults
// (the feed fields are stored with each id so the wall works without the
// camera layer loaded). Mirrors client/src/world/cameras/wallStore.js.
// ─────────────────────────────────────────────────────────────────────────────

enum CameraPreviewSupport {
    /// Same routing rule as `featurePopup(for:)` plus the property test.
    static func isCamera(_ feat: GeoFeature) -> Bool {
        let id = feat.layerId.lowercased()
        if id == "cameras" || id.contains("camera") || id.contains("webcam") { return true }
        return CameraFeedFields.describesCamera(feat.properties)
    }

    static func mode(_ fields: CameraFeedFields) -> FeedMode {
        CameraFeedResolver.resolve(
            directHint: fields.directSnapshotURL,
            pageHint: fields.pageURL,
            youtubeID: fields.youtubeID,
            hlsHint: fields.hlsURL,
            discoveryChannel: fields.discoveryChannel,
            cameraUID: fields.cameraUID
        )
    }

    /// The still-image URL for a camera, or nil when its feed is not a still.
    static func stillURL(_ fields: CameraFeedFields, backendBaseURL: String, bust: Int) -> URL? {
        switch mode(fields) {
        case .directImage(let url):
            let raw = url.absoluteString
            return URL(string: raw + (raw.contains("?") ? "&" : "?") + "_t=\(bust)")
        case .proxiedImage(let uid):
            guard !uid.isEmpty,
                  let enc = uid.addingPercentEncoding(withAllowedCharacters: .urlQueryAllowed) else { return nil }
            let base = backendBaseURL.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
            return URL(string: "\(base)/api/data/cameras/proxy?camera_uid=\(enc)&_t=\(bust)")
        default:
            return nil
        }
    }

    static func hasStill(_ feat: GeoFeature) -> Bool {
        switch mode(CameraFeedFields(properties: feat.properties)) {
        case .directImage, .proxiedImage: return true
        default:                          return false
        }
    }
}

/// Thumbnail pinned above a camera marker.
struct CameraPreviewThumb: View {
    let feature: GeoFeature
    @EnvironmentObject var settings: AppSettings
    @Environment(\.theme) private var theme
    @State private var bust = Int(Date().timeIntervalSince1970)

    var body: some View {
        let fields = CameraFeedFields(properties: feature.properties)
        VStack(spacing: 0) {
            Group {
                if let url = CameraPreviewSupport.stillURL(fields, backendBaseURL: settings.backendBaseURL, bust: bust) {
                    AsyncImage(url: url) { phase in
                        switch phase {
                        case .success(let img):
                            img.resizable().scaledToFill()
                        case .failure:
                            Label("No image", systemImage: "exclamationmark.triangle")
                                .font(.caption2)
                                .foregroundStyle(theme.textMuted)
                        default:
                            ProgressView().controlSize(.mini)
                        }
                    }
                } else {
                    Text("No still feed").font(.caption2).foregroundStyle(theme.textMuted)
                }
            }
            .frame(width: 112, height: 63)
            .background(theme.surface)
            .clipShape(RoundedRectangle(cornerRadius: Radius.sm, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: Radius.sm, style: .continuous)
                .stroke(theme.accentAlt.opacity(0.9), lineWidth: 1))
            // Little stem pointing at the marker below.
            Rectangle()
                .fill(theme.accentAlt.opacity(0.9))
                .frame(width: 1, height: 10)
        }
        .dynamicTypeSize(...DynamicTypeSize.xxLarge)
        .task {
            let every = max(10, settings.cameraRefreshSeconds)
            while !Task.isCancelled {
                try? await Task.sleep(for: .seconds(every))
                if Task.isCancelled { return }
                bust = Int(Date().timeIntervalSince1970)
            }
        }
        .accessibilityLabel("Camera preview: \(feature.displayName)")
    }
}

// MARK: - Wall store

struct WallCamera: Codable, Identifiable, Equatable {
    let id: String
    let name: String
    let layerId: String
    let lat: Double?
    let lon: Double?
    let directSnapshotURL: String?
    let pageURL: String?
    let youtubeID: String?
    let hlsURL: String?
    let discoveryChannel: String?
    let cameraUID: String?
    let originalPageURL: String?

    init(feature: GeoFeature) {
        let f = CameraFeedFields(properties: feature.properties)
        id = feature.id
        name = feature.displayName
        layerId = feature.layerId
        lat = feature.geometry.anchor?.latitude
        lon = feature.geometry.anchor?.longitude
        directSnapshotURL = f.directSnapshotURL
        pageURL = f.pageURL
        youtubeID = f.youtubeID
        hlsURL = f.hlsURL
        discoveryChannel = f.discoveryChannel
        cameraUID = f.cameraUID
        originalPageURL = f.originalPageURL
    }
}

@Observable
final class CameraWallStore {
    static let shared = CameraWallStore()
    static let maxCameras = 9
    private static let defaultsKey = "world.cameraWall"

    private(set) var cameras: [WallCamera] = []
    var notice: String?

    init() {
        if let data = UserDefaults.standard.data(forKey: Self.defaultsKey),
           let list = try? JSONDecoder().decode([WallCamera].self, from: data) {
            cameras = Array(list.prefix(Self.maxCameras))
        }
    }

    func contains(_ id: String) -> Bool { cameras.contains { $0.id == id } }

    enum AddResult { case added, alreadyOpen, full }

    @discardableResult
    func add(_ feature: GeoFeature) -> AddResult {
        if contains(feature.id) { return .alreadyOpen }
        guard cameras.count < Self.maxCameras else {
            notice = "Wall full (\(Self.maxCameras)/\(Self.maxCameras)): remove a camera to add another"
            return .full
        }
        cameras.append(WallCamera(feature: feature))
        notice = nil
        persist()
        return .added
    }

    func remove(_ id: String) {
        cameras.removeAll { $0.id == id }
        notice = nil
        persist()
    }

    func removeAll() {
        cameras = []
        notice = nil
        persist()
    }

    private func persist() {
        if let data = try? JSONEncoder().encode(cameras) {
            UserDefaults.standard.set(data, forKey: Self.defaultsKey)
        }
    }
}

/// "Add to camera wall" control for the camera popup.
struct CameraWallButton: View {
    let feature: GeoFeature
    private var wall: CameraWallStore { CameraWallStore.shared }
    @Environment(\.theme) private var theme

    var body: some View {
        VStack(alignment: .leading, spacing: Space.xs) {
            if wall.contains(feature.id) {
                Button(role: .destructive) { wall.remove(feature.id) } label: {
                    Label("Remove from camera wall", systemImage: "rectangle.grid.3x2")
                        .frame(maxWidth: .infinity)
                }
                .buttonStyle(.bordered)
            } else {
                Button { wall.add(feature) } label: {
                    Label("Add to camera wall (\(wall.cameras.count)/\(CameraWallStore.maxCameras))",
                          systemImage: "rectangle.grid.3x2")
                        .frame(maxWidth: .infinity)
                }
                .buttonStyle(.bordered)
                .disabled(wall.cameras.count >= CameraWallStore.maxCameras)
            }
            if wall.cameras.count >= CameraWallStore.maxCameras && !wall.contains(feature.id) {
                Text("Wall full (\(CameraWallStore.maxCameras)/\(CameraWallStore.maxCameras)): remove a camera to add another")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
            }
        }
    }
}

/// Grid of the chosen cameras.
struct CameraWallSheet: View {
    /// Called with a camera's coordinate when "Show on map" is tapped.
    var onLocate: ((CLLocationCoordinate2D) -> Void)? = nil
    private var wall: CameraWallStore { CameraWallStore.shared }
    @Environment(\.theme) private var theme
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            ScrollView {
                if wall.cameras.isEmpty {
                    VStack(spacing: Space.sm) {
                        Image(systemName: "rectangle.grid.3x2")
                            .font(.largeTitle)
                            .foregroundStyle(theme.textMuted)
                            .accessibilityHidden(true)
                        Text("No cameras on the wall")
                            .font(.headline)
                        Text("Open a camera on the map and choose “Add to camera wall”. Up to \(CameraWallStore.maxCameras).")
                            .font(.caption)
                            .foregroundStyle(theme.textMuted)
                            .multilineTextAlignment(.center)
                    }
                    .padding(40)
                    .frame(maxWidth: .infinity)
                } else {
                    LazyVGrid(columns: [GridItem(.adaptive(minimum: 170), spacing: 10)], spacing: 10) {
                        ForEach(wall.cameras) { cam in
                            cell(cam)
                        }
                    }
                    .padding()
                }
            }
            .themedScreenBackground(theme)
            .navigationTitle("Camera wall (\(wall.cameras.count)/\(CameraWallStore.maxCameras))")
            .compatInlineTitle()
            .toolbar {
                ToolbarItem(placement: .compatLeading) {
                    if !wall.cameras.isEmpty {
                        Button("Clear", role: .destructive) { wall.removeAll() }
                    }
                }
                ToolbarItem(placement: .compatPrimary) {
                    Button("Close") { dismiss() }
                }
            }
        }
        .compatSheetSizing(.large)
    }

    private func cell(_ cam: WallCamera) -> some View {
        VStack(alignment: .leading, spacing: Space.xs) {
            CameraFeedView(
                directSnapshotURLString: cam.directSnapshotURL,
                pageURLString: cam.pageURL,
                youtubeID: cam.youtubeID,
                hlsURLString: cam.hlsURL,
                discoveryChannel: cam.discoveryChannel,
                cameraUID: cam.cameraUID,
                originalPageURLString: cam.originalPageURL,
                style: .compact,
                showsHeader: false
            )
            HStack(spacing: Space.xs) {
                Text(cam.name)
                    .font(.caption)
                    .foregroundStyle(theme.text)
                    .lineLimit(1)
                Spacer(minLength: 0)
                if let onLocate, let lat = cam.lat, let lon = cam.lon {
                    Button {
                        onLocate(CLLocationCoordinate2D(latitude: lat, longitude: lon))
                        dismiss()
                    } label: {
                        Image(systemName: "mappin.and.ellipse")
                    }
                    .buttonStyle(.borderless)
                    .accessibilityLabel("Show \(cam.name) on map")
                }
                Button(role: .destructive) { wall.remove(cam.id) } label: {
                    Image(systemName: "xmark.circle.fill")
                }
                .buttonStyle(.borderless)
                .accessibilityLabel("Remove \(cam.name) from wall")
            }
        }
        .padding(6)
        .background(theme.surfaceElevated, in: RoundedRectangle(cornerRadius: Radius.md, style: .continuous))
    }
}
