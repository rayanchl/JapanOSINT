import SwiftUI

/// The Cases tab. One destination for everything the analyst has kept:
/// server-side cases (`CasesTab`), starred map features (`SavedTab`, local) and
/// the workspace's saved searches (`SavedSearchesView`).
///
/// Owns the `NavigationStack` (it is a top-level tab on phone and a sidebar
/// workspace on iPad); none of the three hosted screens owns one. Each keeps
/// its own title, search field, toolbar and `navigationDestination`; only one
/// is mounted at a time.
///
/// The selected segment lives on `MapNavigation` so a deep link
/// (`mapNav.showCases(.saved)`) can pick it.
struct CasesHub: View {
    @EnvironmentObject var mapNav: MapNavigation
    @Environment(\.theme) private var theme
    @Environment(\.horizontalSizeClass) private var hSize

    var body: some View {
        NavigationStack {
            VStack(spacing: 0) {
                Picker("Section", selection: $mapNav.casesSegment) {
                    ForEach(CasesSegment.allCases) { s in
                        Text(s.label).tag(s)
                    }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .padding(.horizontal, Space.lg)
                .padding(.vertical, Space.sm)

                switch mapNav.casesSegment {
                case .cases:    CasesTab()
                case .saved:    SavedTab()
                case .searches: SavedSearchesView(onRun: { search in runSaved(search) })
                }
            }
            .themedScreenBackground(theme)
        }
    }

    /// The Entities browser exists only on the sidebar layout (same test as
    /// `RootView.shell`).
    private var entitiesReachable: Bool {
        #if os(macOS)
        return true
        #else
        return hSize == .regular
        #endif
    }

    /// Re-issue a saved search on the surface for its kind. The server's
    /// `POST /:id/run` is bookkeeping only (see `SavedSearchesView`), so this is
    /// what actually performs it. False ⇒ nothing could take it and the list
    /// says so.
    private func runSaved(_ search: SavedSearch) -> Bool {
        mapNav.rerunSearch(kind: search.kind,
                           params: search.params,
                           entitiesReachable: entitiesReachable)
    }
}
