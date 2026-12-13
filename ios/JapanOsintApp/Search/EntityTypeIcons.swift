import SwiftUI

// Entity type -> SF Symbol, for every type the analysis prompt can emit
// (native/core/prompts.c ENTITY_TYPES_PROMPT) plus the legacy spellings
// stored runs still carry. The web draws the same symbols' Lucide
// counterparts from client/src/utils/entityVisuals.js; a vitest test reads
// THIS file's two tables and fails when the platforms drift, so keep the
// `"type": "symbol"` literal form.

let entityTypeSymbols: [String: String] = [
    // CORE
    "email": "envelope",
    "ip": "server.rack",
    "domain": "globe",
    "url": "globe",
    "phone": "phone",
    "username": "at",
    "person": "person",
    "company": "building.2",
    "address": "mappin.and.ellipse",
    // TRANSPORT
    "vehicle": "car",
    "flight": "airplane",
    "vessel": "ferry",
    "container": "shippingbox",
    // FINANCIAL
    "crypto": "bitcoinsign.circle",
    "iban": "building.columns",
    "swift": "arrow.left.arrow.right",
    "credit_card": "creditcard",
    "bank_account": "banknote",
    // NETWORK
    "dns": "point.3.connected.trianglepath.dotted",
    "asn": "network",
    "mac": "wifi.router",
    "subnet": "square.grid.3x3",
    "port": "cable.connector",
    // LOCATION
    "coordinates": "mappin.and.ellipse",
    "timezone": "clock",
    // IDENTITY
    "ssn": "person.text.rectangle",
    "passport": "book.closed",
    "license": "checkmark.seal",
    "national_id": "person.crop.rectangle",
    "tax_id": "percent",
    // TECHNICAL
    "hash": "number",
    "cve": "ant",
    "api_key": "key",
    "jwt": "ticket",
    "uuid": "number.circle",
    "file_path": "doc",
    "registry": "list.bullet.rectangle",
    // DEVICE
    "imei": "iphone",
    "imsi": "simcard",
    "serial": "barcode",
    "barcode": "barcode",
    "qr": "qrcode",
    // REFERENCE
    "document": "doc.text",
    "package": "cube.box",
    "security": "chart.line.uptrend.xyaxis",
    "date": "calendar",
    "country": "flag",
    "identifier": "touchid",
    // OTHER
    "image": "photo",
    "keyword": "magnifyingglass",
    "unknown": "questionmark.circle",
    // Legacy spelling still found in stored runs (SEC filer id)
    "cik": "number.square",
]

/// Spellings that mean one of the types above.
let entityTypeAliases: [String: String] = [
    "name": "person",
    "person_name": "person",
    "organization": "company",
    "organisation": "company",
    "org": "company",
    "location": "address",
    "coords": "coordinates",
    "cryptocurrency": "crypto",
    "crypto_address": "crypto",
]

/// Lower-cased, spaces/dashes to underscores, aliases resolved.
func canonicalEntityType(_ type: String) -> String {
    let t = type.trimmingCharacters(in: .whitespaces).lowercased()
        .replacingOccurrences(of: " ", with: "_")
        .replacingOccurrences(of: "-", with: "_")
    return entityTypeAliases[t] ?? t
}

/// SF Symbol for an entity type (mirrors the web `entityVisual(type).sf`).
/// Unknown types get a plain tag.
func entityIcon(for type: String) -> String {
    entityTypeSymbols[canonicalEntityType(type)] ?? "tag"
}

/// Short display label for an entity type ("Person", "IP", …), the web's
/// `entityVisual(type).label`; unknown types keep their own spelling.
func entityTypeLabel(_ type: String) -> String {
    switch canonicalEntityType(type) {
    case "ip": return "IP"
    case "url": return "URL"
    case "dns": return "DNS"
    case "asn": return "ASN"
    case "mac": return "MAC"
    case "ssn": return "SSN"
    case "cve": return "CVE"
    case "jwt": return "JWT"
    case "uuid": return "UUID"
    case "iban": return "IBAN"
    case "swift": return "SWIFT"
    case "imei": return "IMEI"
    case "imsi": return "IMSI"
    case "qr": return "QR"
    case "cik": return "CIK"
    case "api_key": return "API key"
    case "tax_id": return "Tax ID"
    case "national_id": return "National ID"
    case "credit_card": return "Card"
    case "bank_account": return "Bank account"
    case "file_path": return "File path"
    case "coordinates": return "Coords"
    case "license": return "Licence"
    case let t where entityTypeSymbols[t] != nil:
        return t.prefix(1).uppercased() + t.dropFirst()
    default:
        return type.isEmpty ? "Entity" : type
    }
}

/// Tint per entity type — the web palette (entityVisuals.js) in SwiftUI colours.
func entityTint(for type: String) -> Color {
    switch canonicalEntityType(type) {
    case "email": return .blue
    case "ip", "security": return .green
    case "domain", "url", "dns": return .purple
    case "phone": return .yellow
    case "username", "image": return .pink
    case "person": return .indigo
    case "company", "package", "cik": return .orange
    case "address", "coordinates", "country": return Color(red: 0.98, green: 0.44, blue: 0.52)
    case "vehicle", "document": return Color(red: 0.98, green: 0.75, blue: 0.14)
    case "flight", "imei", "imsi", "serial", "barcode", "qr": return Color(red: 0.22, green: 0.74, blue: 0.97)
    case "vessel", "container": return .cyan
    case "crypto", "iban", "swift", "credit_card", "bank_account": return .mint
    case "asn", "mac", "subnet", "port": return .teal
    case "cve", "api_key", "jwt": return .red
    case "ssn", "passport", "license", "national_id", "tax_id": return Color(red: 0.65, green: 0.55, blue: 0.98)
    default: return .gray
    }
}
