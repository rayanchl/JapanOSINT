import SwiftUI

/// Console › Alerts. One destination for the three alert surfaces that used to
/// be separate rows: the cross-rule Inbox, the Rules list (`AlertsTab`) and the
/// Timeline (`TimelineScreen`, previously reachable from the iPad sidebar only).
///
/// Does NOT own a `NavigationStack` — it is pushed by `ConsoleHub` and wrapped
/// by `RootView.detailView` on the sidebar layout, exactly like the three
/// screens it hosts. Each segment keeps its own title, toolbar and
/// `navigationDestination`; only one is mounted at a time.
///
/// The selected segment lives on `MapNavigation` so a deep link
/// (`mapNav.showAlerts(.inbox)`) can pick it.
struct AlertsHub: View {
    /// The ONE inbox store, owned by `RootView` (the tab badge reads it too).
    @ObservedObject var inbox: AlertInboxModel

    @EnvironmentObject var mapNav: MapNavigation
    @Environment(\.theme) private var theme

    var body: some View {
        VStack(spacing: 0) {
            Picker("Section", selection: $mapNav.alertsSegment) {
                ForEach(AlertsSegment.allCases) { s in
                    Text(s.label).tag(s)
                }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .padding(.horizontal, Space.lg)
            .padding(.vertical, Space.sm)

            switch mapNav.alertsSegment {
            case .inbox:    AlertInboxView(model: inbox)
            case .rules:    AlertsTab()
            case .digest:   AlertDigestView()
            case .timeline: TimelineScreen()
            }
        }
        .themedScreenBackground(theme)
    }
}

extension AlertRule {
    /// A new rule pre-filled from a query the user is looking at ("Save as
    /// alert"). Moved here unchanged from the removed Workspace › Queries
    /// screen: "fts" ⇒ a keyword rule on `q`; "llm" ⇒ a "Describe it in words"
    /// (semantic) rule on `nlQuery`, with `q` as optional extra keywords.
    static func draft(mode: String, q: String, nlQuery: String) -> AlertRule {
        var pred = AlertPredicate()
        pred.mode = mode
        let tq = q.trimmingCharacters(in: .whitespaces)
        if !tq.isEmpty { pred.q = tq }
        if mode == "llm" {
            let nl = nlQuery.trimmingCharacters(in: .whitespaces)
            if !nl.isEmpty { pred.nl_query = nl }
        }
        var rule = AlertRule.blank
        rule.predicate = pred
        return rule
    }
}
