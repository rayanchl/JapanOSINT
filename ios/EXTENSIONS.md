# iOS extensions (widgets, share)

`JapanOsintApp.xcodeproj` has three targets. The two extensions were added by
hand-editing `project.pbxproj` (objectVersion 77, no Mac available), so their
first real compile is the CI `ios-build` job; nothing has compiled them before.

| Target | Folder | Product | Bundle id |
| --- | --- | --- | --- |
| `JapanOsintApp` | `JapanOsintApp/` | `.app` | `RCorp.JapanOsintApp` |
| `JapanOsintWidgets` | `JapanOsintWidgets/` | `.appex` (`com.apple.widgetkit-extension`) | `RCorp.JapanOsintApp.JapanOsintWidgets` |
| `JapanOsintShare` | `JapanOsintShare/` | `.appex` (`com.apple.share-services`) | `RCorp.JapanOsintApp.JapanOsintShare` |

Each folder is a synchronized root group. `Info.plist` and `*.entitlements` in
each extension folder are membership exceptions (not compiled or copied).
`Shared/` is a fourth synchronized group attached to all three targets:
`SharedSnapshot.swift` (`AppGroup`, `WidgetSnapshot`, `ShareQueue`) goes into
all three; `SearchActivityAttributes.swift` is excluded from the share target.
App-only code (`WidgetSnapshotBuilder`, `BackgroundRefresh`) lives under
`JapanOsintApp/`. The app embeds both extensions ("Embed Foundation
Extensions", iOS only: the target dependencies carry `platformFilter = ios`,
so the macOS and visionOS builds of the app have no extensions).

All three targets use the App Group `group.RCorp.JapanOsintApp`
(`AppGroup.identifier`) through their `.entitlements` files. CI builds with
`CODE_SIGNING_ALLOWED=NO`, so no profile is needed there. On a device the group
must be registered on the developer portal and enabled for the three bundle
ids, otherwise `AppGroup.containerURL` is nil and everything gated on
`AppGroup.isConfigured` stays dark (it logs once).

Renamed 2026-12-14 to the RCorp.JapanOsintApp family (the BGTask ids are now
`RCorp.JapanOsintApp.refresh` / `.sync`). Before building, register
`group.RCorp.JapanOsintApp` in the Apple developer account and enable it for
all three targets (`RCorp.JapanOsintApp`, `.JapanOsintWidgets`,
`.JapanOsintShare`). Existing installs lose their shared widget/share data
once: the old group's container is not migrated.

Not done: nothing calls `Activity.request` yet, so the Live Activity renderer
is compiled but idle. Live Activities do not render in the Simulator.
Plan and history: `docs/ios-extensions-plan.md`.
