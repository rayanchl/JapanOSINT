import Foundation
import CoreLocation
import Combine
import SwiftData

/// Codable snapshot of a `GeoFeature`. Stores a single representative
/// coordinate (the feature's anchor) since popups only read
/// `feature.geometry.anchor` for display — full geometry isn't needed.
///
/// Kept as a value type so view code (`SavedTab`, `SavedCard`) can stay
/// agnostic of SwiftData. Conversions to/from the persistent
/// `SavedFeature` row happen inside `SavedStore`.
struct SavedItem: Codable, Identifiable, Hashable {
    let id: String
    let layerId: String
    let displayName: String
    let lat: Double
    let lon: Double
    let imageURL: String?
    let properties: [String: AnyCodable]
    let savedAt: Date

    var coordinate: CLLocationCoordinate2D {
        CLLocationCoordinate2D(latitude: lat, longitude: lon)
    }

    func toFeature() -> GeoFeature {
        GeoFeature(
            id: id,
            layerId: layerId,
            geometry: .point(coordinate),
            properties: properties
        )
    }

    static func from(_ f: GeoFeature) -> SavedItem? {
        guard let coord = f.geometry.anchor else { return nil }
        return SavedItem(
            id: f.id,
            layerId: f.layerId,
            displayName: f.displayName,
            lat: coord.latitude,
            lon: coord.longitude,
            imageURL: f.imageURL,
            properties: f.properties,
            savedAt: Date()
        )
    }
}

/// SwiftData-backed bookmark store. Persists each saved feature as its own
/// row in the shared `ModelContainer`, replacing the previous unbounded
/// UserDefaults JSON blob. The published `items` array is a sorted snapshot
/// kept in sync with the database after every mutation so SwiftUI views can
/// observe changes without holding a `@Query`.
@MainActor
final class SavedStore: ObservableObject {
    @Published private(set) var items: [SavedItem] = []
    /// Set when a persistence write fails so the UI can surface that a
    /// bookmark change didn't stick, rather than silently drifting from disk.
    @Published var lastError: String?

    private let context: ModelContext

    init(container: ModelContainer) {
        self.context = container.mainContext
        migrateFromUserDefaultsIfNeeded()
        refresh()
    }

    func contains(id: String) -> Bool {
        items.contains { $0.id == id }
    }

    /// Add or remove based on current state. Returns the new state (true = saved).
    @discardableResult
    func toggle(_ feature: GeoFeature) -> Bool {
        if contains(id: feature.id) {
            remove(id: feature.id)
            // The store's own answer: a failed write leaves it saved.
            let saved = contains(id: feature.id)
            if !saved { Haptics.tap() }
            return saved
        }
        if let item = SavedItem.from(feature) {
            add(item)
            let saved = contains(id: feature.id)
            if saved { Haptics.success() }
            return saved
        }
        Haptics.warning()
        return false
    }

    func add(_ item: SavedItem) {
        // Inserting after a failed lookup could leave two rows for one id.
        guard deleteRows(matching: item.id) else { return }
        context.insert(SavedFeature(from: item))
        save()
        refresh()
    }

    func remove(id: String) {
        guard deleteRows(matching: id) else { return }
        save()
        refresh()
    }

    func clearAll() {
        do {
            try context.delete(model: SavedFeature.self)
        } catch {
            lastError = "Couldn’t clear bookmarks: \(error.localizedDescription)"
            return
        }
        save()
        refresh()
    }

    // MARK: - Internals

    /// False (and `lastError` set) when the rows could not be looked up.
    @discardableResult
    private func deleteRows(matching id: String) -> Bool {
        let descriptor = FetchDescriptor<SavedFeature>(
            predicate: #Predicate { $0.id == id }
        )
        do {
            for row in try context.fetch(descriptor) { context.delete(row) }
            return true
        } catch {
            lastError = "Couldn’t read bookmarks: \(error.localizedDescription)"
            Haptics.error()
            return false
        }
    }

    private func refresh() {
        let descriptor = FetchDescriptor<SavedFeature>(
            sortBy: [SortDescriptor(\.savedAt, order: .reverse)]
        )
        do {
            items = try context.fetch(descriptor).map { $0.toSavedItem() }
        } catch {
            // A failed read is not "no bookmarks": keep what is on screen and
            // say the store could not be read.
            lastError = "Couldn’t read bookmarks: \(error.localizedDescription)"
        }
    }

    private func save() {
        do {
            try context.save()
            lastError = nil
        } catch {
            // Don't crash the UI on a single-row failure, but do surface it
            // so the user knows the bookmark change didn't persist.
            lastError = "Couldn’t save bookmark: \(error.localizedDescription)"
            Haptics.error()
        }
    }

    /// One-shot import of the legacy UserDefaults blob. The migration flag
    /// stays set forever even if no data was found, so we don't repeatedly
    /// re-decode an empty key on every launch.
    private func migrateFromUserDefaultsIfNeeded() {
        let migrationKey = "savedFeatures.migratedToSwiftData.v1"
        let defaults = UserDefaults.standard
        guard !defaults.bool(forKey: migrationKey) else { return }
        defer { defaults.set(true, forKey: migrationKey) }

        guard let data = defaults.data(forKey: "savedFeatures.v1"),
              let decoded = try? JSONDecoder().decode([SavedItem].self, from: data),
              !decoded.isEmpty
        else { return }

        for item in decoded {
            context.insert(SavedFeature(from: item))
        }
        save()
        // Leave the legacy key in place so a downgrade can still read it.
    }
}
