import Foundation
import Combine
import CoreLocation

/// Tab indices for the top-level shell. Stored as Int on `selectedTab` so the
/// existing `Int` binding stays — the enum is just there to keep references
/// readable (no more `selectedTab = 9` magic-number lines).
/// Raw values are explicit and never reused: 2 was `saved`, which is now the
/// "Saved" segment of the Cases tab (`CasesSegment.saved`), so a stored 2 no
/// longer resolves to a tab rather than silently opening a different one.
enum AppTab: Int { case map = 0, intel = 1, console = 3, search = 4, cases = 5 }

/// Destinations inside the Console hub (the catch-all tab for everything that
/// isn't Map / Intel / Search / Cases). The hub uses a `NavigationStack(path:)`
/// so cross-tab actions like "open this API key" can deep-link straight in.
/// `alerts` is the merged Inbox / Rules / Timeline screen (`AlertsHub`); the
/// segment it opens on is `MapNavigation.alertsSegment`.
enum ConsoleDestination: Hashable {
    case sources, database, scheduler, cameras, followLog, apiKeys, alerts, settings, workspace, admin
    case aoi, watchlists, breachMonitors
    /// Entity merge-review queue: readable by any workspace member,
    /// decided by the platform operator (`EntityMergeReviewView`).
    case entityMerges
}

/// Segments of the Cases tab (`CasesHub`): server-side cases, starred map
/// features, and the workspace's saved searches.
enum CasesSegment: String, CaseIterable, Identifiable {
    case cases, saved, searches
    var id: String { rawValue }
    var label: String {
        switch self {
        case .cases:    return "Cases"
        case .saved:    return "Saved"
        case .searches: return "Searches"
        }
    }
}

/// Segments of Console › Alerts (`AlertsHub`).
enum AlertsSegment: String, CaseIterable, Identifiable {
    case inbox, rules, digest, timeline
    var id: String { rawValue }
    var label: String {
        switch self {
        case .inbox:    return "Inbox"
        case .rules:    return "Rules"
        case .digest:   return "Digest"
        case .timeline: return "Timeline"
        }
    }
}

/// Cross-tab coordinator. Tabs other than Map (Camera Discovery, etc.) push
/// a coordinate via `showOnMap(_:)` which switches to the Map tab and lets
/// `MapTab` consume `pendingFlyTo` to animate the camera.
@MainActor
final class MapNavigation: ObservableObject {
    @Published var selectedTab: Int = AppTab.map.rawValue
    @Published var consolePath: [ConsoleDestination] = []
    @Published var pendingFlyTo: CLLocationCoordinate2D?
    /// When non-nil, the Map tab consumes this on arrival and presents the
    /// matching feature popup. Lets cross-tab "Show on map" actions show the
    /// point's info even if the underlying data layer isn't toggled on.
    @Published var pendingPresent: GeoFeature?
    /// When non-nil, the Sources tab observes this and opens the
    /// matching SourceDetail sheet (also expanding its parent collector).
    /// Cleared by the consumer after the sheet is presented.
    @Published var pendingSourceId: String?
    /// When non-nil, the API Keys tab observes this and opens the matching
    /// ApiKeyDetailView sheet. Cleared by the consumer after presentation.
    @Published var pendingApiKeyName: String?
    /// When non-nil, the Search tab consumes this on arrival and starts a run.
    /// Set by App Intents / Siri / Shortcuts / the share-queue drain via
    /// `IntentRouter`. Cleared by `SearchTab` once the search is kicked off.
    @Published var pendingSearchQuery: String?
    /// When non-nil, the Intel tab consumes this on arrival and puts it in its
    /// search field (cross-source item search). `pendingIntelSemantic` picks
    /// the Semantic mode instead of Full-text. Cleared by `IntelTab`.
    @Published var pendingIntelQuery: String?
    @Published var pendingIntelSemantic: Bool = false
    /// When non-nil, the Entities browser (sidebar layout only) consumes this
    /// and puts it in its search field. Cleared by `EntitiesView`.
    @Published var pendingEntityQuery: String?
    /// Bumped by the `show…` helpers below. The sidebar layout (iPad / macOS)
    /// keeps its own selection and does not write `selectedTab` back, so a
    /// request for the tab `selectedTab` already holds would otherwise be
    /// invisible to it; `RootView` re-reads the target when this changes.
    @Published var navigationRequest: Int = 0
    /// Which segment the Cases tab shows (Cases / Saved / Searches).
    @Published var casesSegment: CasesSegment = .cases
    /// Which segment Console › Alerts shows (Inbox / Rules / Timeline).
    @Published var alertsSegment: AlertsSegment = .inbox

    /// Switch to the Search tab and hand it a query to run. Order matters: set
    /// the tab first so `SearchTab` is mounted before it consumes the query.
    func showSearch(_ query: String) {
        selectedTab = AppTab.search.rawValue
        pendingSearchQuery = query
        navigationRequest += 1
    }

    /// Switch to the Intel tab and hand it a query for the cross-source item
    /// search. Same ordering rule as `showSearch`.
    func showIntelSearch(_ query: String, semantic: Bool = false) {
        selectedTab = AppTab.intel.rawValue
        pendingIntelSemantic = semantic
        pendingIntelQuery = query
        navigationRequest += 1
    }

    /// Re-issue a recorded search (a history row or a saved search) on the
    /// surface for its OWN kind, using the kinds the server stores
    /// (`core/savedsearchapi.c`: intel | osint | entity | breach | map).
    /// Returns false when nothing was done: no query text, or a kind with no
    /// surface on this device that can take a query (breach, map; entity when
    /// the Entities browser is not on screen, i.e. the phone tab layout).
    /// Doing nothing is deliberate — replaying an Intel or entity row as an
    /// LLM investigation is the wrong thing, not a fallback.
    @discardableResult
    func rerunSearch(kind: String,
                     params: [String: AnyCodable]?,
                     entitiesReachable: Bool) -> Bool {
        guard let q = (params?["q"]?.value as? String)
                ?? (params?["query"]?.value as? String),
              !q.trimmingCharacters(in: .whitespaces).isEmpty else { return false }
        switch kind {
        case "osint":
            showSearch(q)
            return true
        case "intel":
            let mode = params?["mode"]?.value as? String
            showIntelSearch(q, semantic: mode == "semantic")
            return true
        case "entity":
            guard entitiesReachable else { return false }
            pendingEntityQuery = q
            return true
        default:
            return false
        }
    }

    /// Switch to the Cases tab on the given segment.
    func showCases(_ segment: CasesSegment) {
        casesSegment = segment
        selectedTab = AppTab.cases.rawValue
        navigationRequest += 1
    }

    /// Switch to Console › Alerts on the given segment.
    func showAlerts(_ segment: AlertsSegment) {
        alertsSegment = segment
        selectedTab = AppTab.console.rawValue
        consolePath = [.alerts]
        navigationRequest += 1
    }

    /// Switch to Console › Sources (the source catalogue).
    func showSources() {
        selectedTab = AppTab.console.rawValue
        consolePath = [.sources]
        navigationRequest += 1
    }

    func showOnMap(_ coord: CLLocationCoordinate2D, feature: GeoFeature? = nil) {
        pendingPresent = feature
        pendingFlyTo = coord
        selectedTab = AppTab.map.rawValue
    }

    /// Switch to the Console tab and push Sources, then publish the pending
    /// source id. Order matters: pushing first means SourceDashboardTab is
    /// mounted before the `pendingSourceId` value lands, so its `.task`
    /// consumption sees the value on first appear.
    func showSource(_ sourceId: String) {
        selectedTab = AppTab.console.rawValue
        consolePath = [.sources]
        pendingSourceId = sourceId
    }

    func showApiKey(_ name: String) {
        selectedTab = AppTab.console.rawValue
        consolePath = [.apiKeys]
        pendingApiKeyName = name
    }
}
