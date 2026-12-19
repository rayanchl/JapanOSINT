import Foundation

/// A count as the server stated it, or "—" when it did not. A missing count is
/// "not known", and rendering it as `0` (the old `?? 0` pattern) claims the
/// server answered "none". Use for any number shown to the user.
func knownCount(_ v: Int?) -> String {
    v.map(String.init) ?? "—"
}
