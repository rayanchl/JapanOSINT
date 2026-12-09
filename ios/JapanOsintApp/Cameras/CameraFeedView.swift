import SwiftUI

/// Shared camera feed renderer used by both the map's `CameraPopup` and the
/// `CameraDiscoveryView` list cards. Resolves the appropriate render mode via
/// `CameraFeedResolver` and dispatches to AsyncImage (direct image / backend
/// proxy), `CameraWebView` (YouTube / iframeable hosts), or
/// `CameraVideoPlayer` (HLS m3u8). Auto-refreshes image-based feeds at the
/// user-chosen cadence.
///
/// When no mode can render — `.linkOnly` — the card says so and offers the
/// source page. It never fakes a feed and never dresses a permanent absence up
/// as a load failure.
struct CameraFeedView: View {
    enum Style { case full, compact }

    let directSnapshotURLString: String?
    let pageURLString: String?
    var youtubeID: String? = nil
    var hlsURLString: String? = nil
    var discoveryChannel: String? = nil
    var cameraUID: String? = nil
    /// Original aggregator page URL (e.g. `webcam.scs.com.ua/...`) for cases
    /// where `pageURLString` was upgraded to a YouTube channel-live embed.
    /// Offered as the "open the source" link when the YouTube iframe fails to
    /// render (channel currently offline / embedding blocked / 4xx).
    var originalPageURLString: String? = nil
    var style: Style = .full
    var showsHeader: Bool = true
    /// Override per-call. When nil (default), uses `settings.cameraRefreshSeconds`
    /// so the user-chosen cadence in the Settings tab applies everywhere.
    var refreshSecondsOverride: TimeInterval? = nil

    @EnvironmentObject var settings: AppSettings
    @Environment(\.theme) private var theme

    @State private var refreshTick: UUID = UUID()
    @State private var lastRefresh: Date = Date()
    @State private var pulse: Bool = false
    /// Set when `CameraWebView` reports a load failure on a YouTube channel-live
    /// iframe; flips this view to the "no in-app feed, open `original_page_url`"
    /// state.
    @State private var iframeDidFail: Bool = false

    private var refreshSeconds: TimeInterval {
        refreshSecondsOverride ?? TimeInterval(settings.cameraRefreshSeconds)
    }

    private var mode: FeedMode {
        let resolved = CameraFeedResolver.resolve(
            directHint: directSnapshotURLString,
            pageHint: pageURLString,
            youtubeID: youtubeID,
            hlsHint: hlsURLString,
            discoveryChannel: discoveryChannel,
            cameraUID: cameraUID
        )
        // YouTube-first fallback for channels whose YouTube iframe can fail to
        // render (e.g. scs.com.ua channel-live URLs when the channel isn't
        // broadcasting). There is no snapshot service to fall back *to* — see
        // `CameraFeedResolver.embedBlockedChannels` — so the fallback is the
        // honest "no in-app feed, here is the source page" state pointed at the
        // original aggregator URL, not a request to a route that 404s.
        if iframeDidFail,
           case .iframe = resolved,
           let original = originalPageURLString, !original.isEmpty {
            return .linkOnly(pageURL: original, reason: .embedBlocked)
        }
        return resolved
    }

    /// Image-based modes get the LIVE header + auto-refresh cadence. Iframe /
    /// YouTube / HLS embeds have their own players, so the LIVE chrome would
    /// just be redundant there — and `.linkOnly` has nothing to refresh.
    private var isImageBased: Bool {
        switch mode {
        case .directImage, .proxiedImage:         return true
        case .youtube, .iframe, .hls, .linkOnly:  return false
        }
    }

    var body: some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            if showsHeader && isImageBased {
                header
            }
            feedView
        }
        .task(id: refreshTaskID) {
            // Only image modes need to be re-fetched; webviews/players manage
            // their own lifecycle.
            guard isImageBased else { return }
            while !Task.isCancelled {
                try? await Task.sleep(for: .seconds(refreshSeconds))
                if Task.isCancelled { break }
                lastRefresh = Date()
                refreshTick = UUID()
            }
        }
    }

    /// Re-keys the refresh task whenever the resolved mode changes from
    /// non-image to image (or vice-versa) so the loop starts/stops correctly
    /// when callers swap inputs without remounting the view.
    private var refreshTaskID: String {
        isImageBased ? "img" : "embed"
    }

    // MARK: - Header

    private var header: some View {
        HStack(spacing: 6) {
            Circle().fill(theme.success).frame(width: 6, height: 6)
            Text("LIVE")
                .font(.caption2.weight(.bold))
                .foregroundStyle(theme.success)
            Text("· refreshes every \(Int(refreshSeconds))s")
                .font(.caption2)
                .foregroundStyle(theme.textMuted)
            Spacer()
            Button {
                lastRefresh = Date()
                refreshTick = UUID()
            } label: {
                Image(systemName: "arrow.clockwise")
                    .font(.caption)
            }
            .accessibilityLabel("Refresh feed")
        }
    }

    // MARK: - Feed dispatch

    @ViewBuilder
    private var feedView: some View {
        switch mode {
        case .youtube(let id):
            // `id` originates from scraped page HTML, so it is NOT trusted to
            // be URL-safe — a stray space or quote makes URL(string:) nil and
            // the old force-unwrap crashed the whole app on a bad scrape.
            if let url = Self.youtubeEmbedURL(id) {
                embed(url)
            } else {
                noInAppFeed(pageURL: pageURLString, reason: .noFeedURL)
            }
        case .iframe(let url):
            embed(url)
        case .hls(let url):
            videoPlayer(url)
        case .directImage(let url):
            asyncImage(at: cacheBust(url))
        case .proxiedImage(let uid):
            if let url = proxyEndpointURL(uid) {
                asyncImage(at: url)
            } else {
                noInAppFeed(pageURL: pageURLString, reason: .noFeedURL)
            }
        case .linkOnly(let pageURL, let reason):
            noInAppFeed(pageURL: pageURL, reason: reason)
        }
    }

    /// The honest "there is no picture to show you" state.
    ///
    /// Deliberately worded and shaped so it cannot be mistaken for the
    /// `AsyncImage` `.failure` case below ("Couldn't load", which really does
    /// mean a fetch failed and may work on the next refresh). This one is a
    /// statement about the source, not about the network, so it never spins,
    /// never retries, and offers the one thing that does work: the source page.
    @ViewBuilder
    private func noInAppFeed(pageURL: String?,
                             reason: FeedMode.LinkOnlyReason) -> some View {
        let link = pageURL.flatMap { URL(string: $0) }
        placeholder(showing:
            VStack(spacing: 6) {
                Image(systemName: "rectangle.slash")
                    .font(.title3)
                    .foregroundStyle(theme.textMuted)
                    .accessibilityHidden(true)   // the text below says it
                Text("No in-app feed")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(theme.text)
                Text(reason == .embedBlocked
                     ? "This source doesn't allow embedding."
                     : "This camera published no viewable feed.")
                    .font(.caption2)
                    .foregroundStyle(theme.textMuted)
                    .multilineTextAlignment(.center)
                if let link {
                    Link(destination: link) {
                        Label("Open source page", systemImage: "safari")
                            .font(.caption2.weight(.semibold))
                    }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                    .padding(.top, 2)
                }
            }
            .padding(.horizontal, Space.sm)
        )
    }

    private func asyncImage(at url: URL) -> some View {
        AsyncImage(url: url, transaction: Transaction(animation: .easeInOut(duration: 0.2))) { phase in
            switch phase {
            case .empty:
                placeholder(showing: ProgressView())
            case .success(let img):
                Group {
                    if style == .full {
                        img.resizable()
                            .aspectRatio(contentMode: .fit)
                            .frame(maxWidth: .infinity, maxHeight: .infinity)
                            .clipped()
                    } else {
                        // Pin the layout box to a fixed 16:9 band (matching the
                        // iframe / video paths) first, then overlay and clip the
                        // image. `.scaledToFill()` directly on the image inflates
                        // its intrinsic layout size to the scaled bitmap, and
                        // `.clipped()` only clips drawing — not layout — so a wide
                        // thumbnail would push the card past its grid cell and
                        // overlap the next column.
                        Color.clear
                            .aspectRatio(16.0 / 9.0, contentMode: .fit)
                            .frame(maxWidth: .infinity)
                            .overlay(img.resizable().scaledToFill())
                            .clipped()
                    }
                }
                .clipShape(RoundedRectangle(cornerRadius: cornerRadius, style: .continuous))
                .overlay(alignment: .topTrailing) {
                    if !showsHeader {
                        liveDot.padding(Space.sm)
                    }
                }
            case .failure:
                // Transient: the fetch failed and the refresh loop will try
                // again. Deliberately worded differently from `noInAppFeed`,
                // which is permanent.
                placeholder(showing: statusStack(icon: "exclamationmark.arrow.circlepath",
                                                 text: "Couldn't load — retrying"))
            @unknown default: EmptyView()
            }
        }
        .id(refreshTick)
    }

    private func embed(_ url: URL) -> some View {
        // Only attach a fallback handler when we actually have somewhere to
        // fall back to. Keeps the failure state from latching for hosts where
        // we have no alternative page to offer (Windy, river.go.jp, …).
        let canFallback = (originalPageURLString?.isEmpty == false)
        return CameraWebView(
            url: url,
            onLoadFailure: canFallback ? { iframeDidFail = true } : nil
        )
        .aspectRatio(16.0 / 9.0, contentMode: .fit)
        .frame(maxWidth: .infinity)
        .clipShape(RoundedRectangle(cornerRadius: cornerRadius, style: .continuous))
    }

    private func videoPlayer(_ url: URL) -> some View {
        CameraVideoPlayer(url: url)
            .aspectRatio(16.0 / 9.0, contentMode: .fit)
            .frame(maxWidth: .infinity)
            .clipShape(RoundedRectangle(cornerRadius: cornerRadius, style: .continuous))
    }

    private func statusStack(icon: String, text: String) -> some View {
        VStack(spacing: Space.xs) {
            Image(systemName: icon)
                .font(.title3)
                .foregroundStyle(theme.textMuted)
                .accessibilityHidden(true)   // the text below says it
            Text(text)
                .font(.caption2)
                .foregroundStyle(theme.textMuted)
                .multilineTextAlignment(.center)
        }
    }

    private var liveDot: some View {
        Circle()
            .fill(theme.success)
            .frame(width: 8, height: 8)
            .overlay(Circle().stroke(.white.opacity(0.85), lineWidth: 1))
            .opacity(pulse ? 0.4 : 1.0)
            .animation(.easeInOut(duration: 1).repeatForever(autoreverses: true), value: pulse)
            .onAppear { pulse = true }
            .accessibilityLabel("Live")
    }

    @ViewBuilder
    private func placeholder<Content: View>(showing content: Content) -> some View {
        if style == .full {
            Rectangle()
                .fill(theme.surfaceElevated)
                .frame(maxWidth: .infinity, minHeight: minHeight)
                .overlay(content)
                .clipShape(RoundedRectangle(cornerRadius: cornerRadius, style: .continuous))
        } else {
            // Match the compact image / iframe / video 16:9 band so every grid
            // card is the same height regardless of feed state.
            Rectangle()
                .fill(theme.surfaceElevated)
                .aspectRatio(16.0 / 9.0, contentMode: .fit)
                .frame(maxWidth: .infinity)
                .overlay(content)
                .clipShape(RoundedRectangle(cornerRadius: cornerRadius, style: .continuous))
        }
    }

    // MARK: - URL builders

    /// Characters a YouTube video id may legally contain. Anything else means
    /// the collector handed us junk (or an attacker-controlled page did), so we
    /// refuse to build a URL from it rather than trusting `URL(string:)`.
    private static let youtubeIDAllowed = CharacterSet(
        charactersIn: "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")

    static func youtubeEmbedURL(_ id: String) -> URL? {
        guard !id.isEmpty, id.count <= 24,
              id.unicodeScalars.allSatisfy({ youtubeIDAllowed.contains($0) })
        else { return nil }
        return URL(string:
            "https://www.youtube.com/embed/\(id)?autoplay=1&mute=1&playsinline=1")
    }

    private var bustQuery: String {
        "_t=\(Int(lastRefresh.timeIntervalSince1970))"
    }

    private func cacheBust(_ url: URL) -> URL {
        let raw = url.absoluteString
        let sep = raw.contains("?") ? "&" : "?"
        return URL(string: raw + sep + bustQuery) ?? url
    }

    // There is deliberately no `snapshotEndpointURL` here any more. It used to
    // build `\(base)/api/data/cameras/snapshot?url=…`, which the backend has
    // never served and cannot serve — see
    // `CameraFeedResolver.embedBlockedChannels`. Every camera that reached it
    // rendered `AsyncImage` → `.failure` → "Couldn't load" forever, which
    // presented a permanent absence as a transient network error.

    private func proxyEndpointURL(_ uid: String) -> URL? {
        guard !uid.isEmpty,
              let encoded = uid.addingPercentEncoding(withAllowedCharacters: .urlQueryAllowed) else {
            return nil
        }
        let base = settings.backendBaseURL.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        return URL(string: "\(base)/api/data/cameras/proxy?camera_uid=\(encoded)&\(bustQuery)")
    }

    // MARK: - Style helpers

    private var cornerRadius: CGFloat {
        switch style {
        case .full:    return 12
        case .compact: return 8
        }
    }

    private var minHeight: CGFloat {
        switch style {
        case .full:    return 200
        case .compact: return 140
        }
    }
}
