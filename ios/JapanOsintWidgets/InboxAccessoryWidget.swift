import WidgetKit
import SwiftUI

/// Lock Screen / StandBy accessory: unread alert count (roadmap 35).
///
/// Accessory families render in a monochrome vibrant context — colour is
/// mostly ignored by the system, so this leans on glyph + number rather than
/// tint to carry the state.
struct InboxAccessoryWidget: Widget {
    var body: some WidgetConfiguration {
        StaticConfiguration(kind: "InboxAccessoryWidget",
                            provider: SnapshotProvider()) { entry in
            InboxAccessoryView(entry: entry)
                .containerBackground(.clear, for: .widget)
        }
        .configurationDisplayName("Unread alerts")
        .description("Unread alert matches at a glance.")
        .supportedFamilies([.accessoryCircular, .accessoryInline,
                            .accessoryRectangular])
    }
}

struct InboxAccessoryView: View {
    let entry: SnapshotEntry
    @Environment(\.widgetFamily) private var family

    var body: some View {
        // Every other widget gates on `connected` (AlertInboxWidget:24,
        // QuakeWidget:23). Without it this one rendered a confident "0 unread"
        // and a zeroed gauge when there was no snapshot to read — the most
        // glanceable surface asserting the least-known fact.
        if !entry.snapshot.connected {
            unavailable
        } else {
            content
        }
    }

    @ViewBuilder
    private var unavailable: some View {
        switch family {
        case .accessoryInline:
            Label("Alerts unavailable", systemImage: "wifi.exclamationmark")
        case .accessoryCircular:
            Image(systemName: "wifi.exclamationmark")
        default:
            WidgetDisconnected()
        }
    }

    @ViewBuilder
    private var content: some View {
        switch family {
        case .accessoryInline:
            // Inline gets one line of text and no custom layout.
            Label("\(entry.snapshot.unreadAlerts) unread",
                  systemImage: "tray.full.fill")

        case .accessoryCircular:
            Gauge(value: Double(min(entry.snapshot.unreadAlerts, 99)),
                  in: 0...99) {
                Image(systemName: "tray.full.fill")
            } currentValueLabel: {
                Text("\(entry.snapshot.unreadAlerts)").monospacedDigit()
            }
            .gaugeStyle(.accessoryCircular)

        default:
            VStack(alignment: .leading, spacing: 1) {
                Label("\(entry.snapshot.unreadAlerts) unread",
                      systemImage: "tray.full.fill")
                    .font(.headline)
                if let a = entry.snapshot.latestAlerts.first {
                    Text(a.title ?? a.ruleName ?? "Match")
                        .font(.caption2).lineLimit(1)
                } else {
                    Text("Nothing new").font(.caption2)
                }
                if let failed = entry.snapshot.refreshFailedAt,
                   failed >= entry.snapshot.generatedAt {
                    Text("Refresh failed").font(.caption2)
                }
            }
        }
    }
}
