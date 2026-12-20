import Foundation
import Combine
import SwiftData

/// SwiftData-backed cache for the Intel tab's first page of sources and `/api/intel/items`.
///
/// Why: previously these endpoints were re-fetched from scratch on every
/// view appearance. With the cache, opening Intel paints instantly from the
/// last successful response, then the network call refreshes in-place.
/// Offline launches still show meaningful data instead of an empty list.
///
/// Scope: only the most recent first-page items per source are cached.
/// Pagination cursors continue to live on the API side; we never try to
/// reconstruct them locally.
@MainActor
final class IntelCache: ObservableObject {
    private let context: ModelContext

    /// Why the last cache read or write failed, or nil when it worked. A
    /// failed fetch used to read as an empty cache (`try? … ?? []`), which is
    /// indistinguishable from "nothing cached yet"; screens that paint from
    /// the cache show this instead.
    @Published private(set) var lastError: String?

    init(container: ModelContainer) {
        self.context = container.mainContext
    }

    // MARK: - Sources

    func cachedSources() -> [IntelSource] {
        let descriptor = FetchDescriptor<CachedIntelSource>()
        let rows: [CachedIntelSource]
        do {
            rows = try context.fetch(descriptor)
        } catch {
            lastError = "Offline cache could not be read: \(error.localizedDescription)"
            return []
        }
        return decodeAll(rows.map(\.rawJSON), as: IntelSource.self, what: "sources")
    }

    /// Most rows the offline catalogue keeps. The registry is ~61k sources;
    /// the cache holds only what the Intel tab has on screen (its first page),
    /// never the catalogue.
    static let maxCachedSources = 100

    /// Replace the cache with the rows the Intel tab is showing — at most
    /// `maxCachedSources`, so the write is bounded whatever the registry size.
    /// (It used to delete and re-insert EVERY source on the main actor after
    /// each load and each Run tap.)
    func cacheSources(_ sources: [IntelSource]) {
        do {
            try context.delete(model: CachedIntelSource.self)
        } catch {
            lastError = "Offline cache could not be updated: \(error.localizedDescription)"
            return
        }
        let now = Date()
        for source in sources.prefix(Self.maxCachedSources) {
            guard let data = try? JSONEncoder().encode(source) else { continue }
            context.insert(CachedIntelSource(id: source.id, rawJSON: data, fetchedAt: now))
        }
        save()
    }

    /// Refresh ONE cached row (after a manual run). Inserts it if absent.
    func upsertSource(_ source: IntelSource) {
        guard let data = try? JSONEncoder().encode(source) else { return }
        let id = source.id
        let descriptor = FetchDescriptor<CachedIntelSource>(
            predicate: #Predicate { $0.id == id }
        )
        let found: CachedIntelSource?
        do {
            found = try context.fetch(descriptor).first
        } catch {
            lastError = "Offline cache could not be updated: \(error.localizedDescription)"
            return
        }
        if let existing = found {
            existing.rawJSON = data
            existing.fetchedAt = Date()
        } else {
            context.insert(CachedIntelSource(id: id, rawJSON: data, fetchedAt: Date()))
        }
        save()
    }

    // MARK: - Items

    func cachedItems(for sourceId: String) -> [IntelItem] {
        let descriptor = FetchDescriptor<CachedIntelItem>(
            predicate: #Predicate { $0.sourceId == sourceId },
            sortBy: [SortDescriptor(\.fetchedAt, order: .reverse)]
        )
        let rows: [CachedIntelItem]
        do {
            rows = try context.fetch(descriptor)
        } catch {
            lastError = "Offline cache could not be read: \(error.localizedDescription)"
            return []
        }
        return decodeAll(rows.map(\.rawJSON), as: IntelItem.self, what: "items")
    }

    /// Cache the most recent first page for a source. Older rows for the
    /// same source are dropped — pagination beyond the first page is a
    /// network-only path.
    func cacheItems(_ items: [IntelItem], for sourceId: String) {
        let descriptor = FetchDescriptor<CachedIntelItem>(
            predicate: #Predicate { $0.sourceId == sourceId }
        )
        do {
            for row in try context.fetch(descriptor) { context.delete(row) }
        } catch {
            // Inserting anyway would leave the old page beside the new one.
            lastError = "Offline cache could not be updated: \(error.localizedDescription)"
            return
        }
        let now = Date()
        for item in items {
            guard let data = try? JSONEncoder().encode(item) else { continue }
            context.insert(CachedIntelItem(
                uid: item.uid, sourceId: sourceId,
                rawJSON: data, fetchedAt: now
            ))
        }
        save()
    }

    // MARK: -

    /// Decodes every cached row; a row that no longer decodes (an older app
    /// version's shape) is counted and said, not dropped silently.
    private func decodeAll<T: Decodable>(_ blobs: [Data], as type: T.Type,
                                         what: String) -> [T] {
        var out: [T] = []
        var failed = 0
        for blob in blobs {
            if let v = try? JSONDecoder().decode(T.self, from: blob) { out.append(v) }
            else { failed += 1 }
        }
        lastError = failed == 0 ? nil
            : "\(failed) of \(blobs.count) cached \(what) could not be read and are not shown."
        return out
    }

    private func save() {
        // The cache is best-effort: never crash the UI on a write failure,
        // but say it, so a stale cache is not mistaken for a fresh one.
        do {
            try context.save()
        } catch {
            lastError = "Offline cache could not be saved: \(error.localizedDescription)"
        }
    }
}
