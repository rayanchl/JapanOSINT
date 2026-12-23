import SwiftUI
#if canImport(UIKit)
import UIKit
#else
import AppKit
#endif

// OSINTsaas result-display mechanics, in SwiftUI idioms (the web
// counterparts are client/src/components/ui/LiveStatus.jsx, ui/CodeBlock.jsx
// and search/links.js):
//
//  - every service shows its own live status "à la Claude": a soft dot while
//    queued, a cycling glyph spinner while running, then a settled mark —
//    done / empty / needs key / failed / skipped, each distinct (rule 1);
//  - entities and services are linked: focusing one (tap, or pointer hover on
//    iPad/Mac) lights the other side's linked rows and dims the rest;
//  - raw results render as a code block with a header, line numbers, JSON
//    colours and a copy button.

// MARK: - Status vocabulary

struct ServiceStatusInfo {
    let key: String
    let label: String
    let tone: Pill.Tone
    let symbol: String?     // nil -> live spinner or queued dot
    let live: Bool
}

/// progress.c services[].status / pipeline.c call statuses -> what is drawn.
func serviceStatusInfo(_ raw: String?) -> ServiceStatusInfo {
    var s = (raw ?? "").lowercased()
    if s.isEmpty || s == "queued" { s = "pending" }
    if s == "error" { s = "failed" }
    if s == "done" || s == "ok" { s = "completed" }
    switch s {
    case "pending":   return .init(key: s, label: "queued", tone: .neutral, symbol: nil, live: false)
    case "running":   return .init(key: s, label: "running", tone: .info, symbol: nil, live: true)
    case "completed": return .init(key: s, label: "done", tone: .success, symbol: "checkmark", live: false)
    case "empty":     return .init(key: s, label: "empty", tone: .neutral, symbol: "minus", live: false)
    case "gated":     return .init(key: s, label: "needs key", tone: .warning, symbol: "lock", live: false)
    case "failed":    return .init(key: s, label: "failed", tone: .danger, symbol: "xmark", live: false)
    case "skipped":   return .init(key: s, label: "skipped", tone: .neutral, symbol: "forward.end", live: false)
    default:          return .init(key: s, label: s, tone: .neutral, symbol: "questionmark", live: false)
    }
}

/// A results.services[] call's status, as pipeline.c derives it.
func callStatusKey(_ c: ServiceResult) -> String {
    if c.success == true { return "completed" }
    switch c.error ?? "" {
    case "no_data": return "empty"
    case "needs_credential": return "gated"
    default: return "failed"
    }
}

/// Human text for the codes pipeline.c puts in status_message / error.
func serviceMessageText(_ msg: String?) -> String {
    guard let m = msg?.trimmingCharacters(in: .whitespaces), !m.isEmpty else { return "" }
    switch m {
    case "no_data": return "nothing found"
    case "needs_credential": return "needs an API key"
    case "not_implemented": return "not implemented"
    case "done": return ""
    default: return m.replacingOccurrences(of: "_", with: " ")
    }
}

// MARK: - Claude-style spinner

private let spinnerGlyphs = ["·", "✢", "✳", "✶", "✻", "✽"]

/// The Claude tool-call glyph spinner (forward then back), ~7.7 fps.
struct ClaudeSpinner: View {
    var font: Font = .system(.footnote, design: .monospaced).bold()
    @Environment(\.theme) private var theme
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    var body: some View {
        TimelineView(.periodic(from: .now, by: 0.13)) { ctx in
            Text(reduceMotion ? "✻" : frame(at: ctx.date))
                .font(font)
                .foregroundStyle(theme.accent)
                .frame(minWidth: 12)
        }
        .accessibilityLabel("Running")
    }

    private func frame(at date: Date) -> String {
        let n = spinnerGlyphs.count
        let period = 2 * n - 2
        let tick = Int(date.timeIntervalSinceReferenceDate / 0.13) % period
        return spinnerGlyphs[tick < n ? tick : period - tick]
    }
}

// MARK: - OSINTsaas run loader and phase glyphs

private let runLoaderGlyphs = ["❊", "✖", "❉", "❖", "✱", "୦", "❄", "•", "✻", "*", "+", "×"]

/// The OSINTsaas run loader (SearchCard `ClaudeLoader`): twelve glyphs, one
/// every 0.4 s, looping. Run-level only (card header, synthesis being
/// written, the model being asked); per-request rows keep `ClaudeSpinner`.
/// The web twin is LiveStatus.jsx `RunLoader`.
struct RunLoader: View {
    var font: Font = .system(.title3, design: .monospaced).bold()
    @Environment(\.theme) private var theme
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    var body: some View {
        TimelineView(.periodic(from: .now, by: 0.4)) { ctx in
            Text(reduceMotion ? "✻" : frame(at: ctx.date))
                .font(font)
                .foregroundStyle(theme.accent)
                .frame(minWidth: 18)
        }
        .accessibilityLabel("Working")
    }

    private func frame(at date: Date) -> String {
        let tick = Int(date.timeIntervalSinceReferenceDate / 0.4)
        return runLoaderGlyphs[((tick % runLoaderGlyphs.count) + runLoaderGlyphs.count) % runLoaderGlyphs.count]
    }
}

/// SF Symbol per backend phase — the OSINTsaas phase icons (Heroicons) as
/// the web draws them in Lucide (SearchCard.jsx `PHASE_ICON`): clock, photo,
/// flask, cpu, rocket-ish launch, gear, doc-magnifier, speech bubble, chart,
/// check circle, x circle.
func searchPhaseSymbol(_ phase: String?) -> String {
    switch phase ?? "" {
    case "queued":              return "clock"
    case "image_analyzing":     return "photo"
    case "gpt_analyzing", "followup_analyzing": return "flask"
    case "services_assigned":   return "cpu"
    case "services_launching":  return "paperplane"
    case "agents_working":      return "gearshape"
    case "preliminary_results": return "doc.text.magnifyingglass"
    case "awaiting_review":     return "ellipsis.bubble"
    case "aggregating":         return "chart.bar"
    case "completed":           return "checkmark.circle"
    case "error":               return "xmark.circle"
    default:                    return "gearshape"
    }
}

/// Left-edge colour per phase (web PHASE_BORDER, spec §2.5): Tailwind
/// 500-weight hues; the analysing / aggregating / review phases take the
/// accent (terra cotta on the Search screens).
func searchPhaseTint(_ phase: String?, theme: ThemePalette) -> Color {
    switch phase ?? "" {
    case "completed", "preliminary_results":       return Color(hex: "22C55E")
    case "error":                                  return Color(hex: "EF4444")
    case "services_launching":                     return Color(hex: "3B82F6")
    case "agents_working":                         return Color(hex: "60A5FA")
    case "image_analyzing", "followup_analyzing":  return Color(hex: "A855F7")
    case "services_assigned":                      return Color(hex: "4B5563")
    case "queued", "cancelled":                    return Color(hex: "6B7280")
    default:                                       return theme.accent
    }
}

/// Just the mark: dot / spinner / settled symbol.
struct ServiceStatusMark: View {
    let status: String?
    @Environment(\.theme) private var theme

    var body: some View {
        let info = serviceStatusInfo(status)
        Group {
            if info.live {
                ClaudeSpinner()
            } else if let sym = info.symbol {
                Image(systemName: sym).font(.caption2.bold()).foregroundStyle(color(info.tone))
            } else {
                Circle().fill(theme.textMuted.opacity(0.7)).frame(width: 6, height: 6)
                    .frame(minWidth: 12)
            }
        }
        .accessibilityLabel(info.label)
    }

    private func color(_ t: Pill.Tone) -> Color {
        switch t {
        case .success: return theme.success
        case .danger:  return theme.danger
        case .warning: return theme.warning
        case .info:    return theme.accentAlt
        case .accent:  return theme.accent
        case .neutral: return theme.textMuted
        }
    }
}

/// Mark + label pill. The shown status is held ≥ 0.9 s before the next one
/// replaces it (OSINTsaas ServiceStatusBadge), so a fast pending -> running
/// -> done still reads as three steps.
struct ServiceStatusBadge: View {
    let status: String?
    @State private var shown: String?
    @State private var lastChange = Date()
    @State private var pending: DispatchWorkItem?

    var body: some View {
        let info = serviceStatusInfo(shown ?? status)
        HStack(spacing: 3) {
            ServiceStatusMark(status: shown ?? status)
            Pill(text: info.label, tone: info.tone)
        }
        .fixedSize()
        .onAppear { shown = status; lastChange = Date() }
        .onChange(of: status) { _, new in schedule(new) }
    }

    private func schedule(_ new: String?) {
        pending?.cancel()
        let wait = max(0, 0.9 - Date().timeIntervalSince(lastChange))
        let item = DispatchWorkItem {
            withAnimation(.easeInOut(duration: 0.15)) { shown = new }
            lastChange = Date()
        }
        pending = item
        DispatchQueue.main.asyncAfter(deadline: .now() + wait, execute: item)
    }
}

// MARK: - Entity <-> service links

/// What the reader is pointing at: an entity (lower-cased value) or a service
/// (display name).
enum LinkFocus: Equatable {
    case entity(String)
    case service(String)
}

enum LinkFocusState { case none, focused, linked, dimmed }

/// Entity <-> service relations of one snapshot, read only off fields the
/// engine sends: services[].entities and results.services[].entity (called
/// for), discovered_entities[].discovered_by (discovered), and the value
/// appearing in a call's payload (mentioned). Matching is exact on the
/// lower-cased value — never by substring of the entity field.
struct SearchLinkGraph {
    private(set) var byService: [String: [String: Set<String>]] = [:]
    private(set) var byEntity: [String: [String: Set<String>]] = [:]

    init(_ snap: SearchSnapshot?) {
        for s in snap?.services ?? [] {
            for part in (s.entities ?? "").components(separatedBy: ", ") {
                link(s.displayName, Self.stripTypePrefix(part), "called")
            }
        }
        let calls = snap?.results?.services ?? []
        for r in calls {
            if let e = r.entity { link(SearchLinks.displayName(r.name), e, "called") }
        }
        for d in snap?.discovered_entities ?? [] {
            if let by = d.discovered_by, !by.isEmpty { link(SearchLinks.displayName(by), d.value, "discovered") }
        }
        let values = ((snap?.entities ?? []) + (snap?.discovered_entities ?? []))
            .map { $0.value.lowercased() }.filter { $0.count >= 3 }
        for r in calls {
            guard let data = r.data?.lowercased(), !data.isEmpty else { continue }
            for v in values where data.contains(v) { link(SearchLinks.displayName(r.name), v, "mentioned") }
        }
    }

    static func stripTypePrefix(_ raw: String) -> String {
        let p = raw.trimmingCharacters(in: .whitespaces)
        guard let colon = p.firstIndex(of: ":") else { return p }
        let head = p[..<colon]
        let rest = p[p.index(after: colon)...]
        if !head.isEmpty, head.count <= 25, head.allSatisfy({ $0.isLetter || $0 == "_" }), !rest.hasPrefix("//") {
            return String(rest).trimmingCharacters(in: .whitespaces)
        }
        return p
    }

    private mutating func link(_ service: String, _ value: String, _ rel: String) {
        let k = value.trimmingCharacters(in: .whitespaces).lowercased()
        guard !k.isEmpty, !service.isEmpty else { return }
        byService[service, default: [:]][k, default: []].insert(rel)
        byEntity[k, default: [:]][service, default: []].insert(rel)
    }

    /// Services linked to an entity value by one relation (called | discovered | mentioned).
    func services(for value: String, relation: String) -> [String] {
        (byEntity[value.trimmingCharacters(in: .whitespaces).lowercased()] ?? [:])
            .filter { $0.value.contains(relation) }.keys.sorted()
    }

    func state(of item: LinkFocus, under focus: LinkFocus?) -> LinkFocusState {
        // Only the focused item itself lights (the web's linkState): an
        // entity never lights its services, a service never lights its
        // entities, and nothing else dims, so there is one highlight at a time.
        guard let focus else { return .none }
        switch (focus, item) {
        case let (.entity(a), .entity(b)): return a == b ? .focused : .none
        case let (.service(a), .service(b)): return a == b ? .focused : .none
        default: return .none
        }
    }
}

extension View {
    /// Focused and linked: the site accent stroke (one orange for every
    /// link highlight, never the blue accentAlt). Dimmed: faded.
    func linkFocusStyle(_ state: LinkFocusState, theme: ThemePalette) -> some View {
        self
            .overlay(
                RoundedRectangle(cornerRadius: Radius.md)
                    .strokeBorder(state == .linked || state == .focused ? theme.accent : Color.clear,
                                  lineWidth: 1)
            )
            .opacity(state == .dimmed ? 0.4 : 1)
            .animation(.easeInOut(duration: 0.15), value: state)
    }
}

// MARK: - Entity pill

/// "Icon Type: value" capsule, tinted per type (the web EntityPill). A
/// discovered entity carries a sparkle.
struct EntityTypePill: View {
    let entity: EntityRef
    var discovered: Bool = false
    @Environment(\.theme) private var theme

    var body: some View {
        let tint = entityTint(for: entity.type)
        HStack(spacing: Space.xs) {
            Image(systemName: entityIcon(for: entity.type)).font(.caption2)
                .accessibilityHidden(true)
            (Text(entityTypeLabel(entity.type) + ": ").foregroundStyle(tint.opacity(0.75))
             + Text(entity.value).foregroundStyle(tint))
                .font(.caption.weight(.medium))
                .lineLimit(1)
            if discovered {
                Image(systemName: "sparkles").font(.caption2).accessibilityLabel("Discovered during the run")
            }
        }
        .padding(.horizontal, Space.sm).padding(.vertical, 3)
        .foregroundStyle(tint)
        // A rounded square, never a capsule: the same corner as the web's
        // entity tags and service cards (Radius.tag).
        .background(tint.opacity(0.15), in: RoundedRectangle(cornerRadius: Radius.tag, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: Radius.tag, style: .continuous)
            .strokeBorder(tint.opacity(0.35), lineWidth: 0.5))
    }
}

// MARK: - Sources, live (services[].sources_live)

/// What one live source row draws: a status key `ServiceStatusMark` knows
/// (running -> the spinner) and its words. Only what the engine observed: a
/// source not yet contacted is "waiting", never empty; a host row says what
/// the transport saw, never data or empty. Web twin: serviceStatus.js
/// `liveSourceView`.
func liveSourceInfo(_ s: LiveSource) -> (status: String, label: String) {
    switch s.state {
    case "waiting":     return ("pending", "waiting")
    case "running":     return ("running", "running")
    case "data":        return ("completed", "data")
    case "empty":       return ("empty", "empty")
    case "failed":      return ("failed", "failed")
    case "gated":       return ("gated", "needs key")
    case "skipped":     return ("skipped", "skipped")
    case "not_run":     return ("skipped", "not run")
    case "unreachable": return ("failed", "unreachable")
    case "http_error":  return ("failed", s.http_status.map { "HTTP \($0)" } ?? "HTTP error")
    case "answered":    return ("answered", "answered")
    case "returned":    return ("returned", "returned")
    case "":            return ("unknown", "status not reported")
    default:            return (s.state, s.state.replacingOccurrences(of: "_", with: " "))
    }
}

/// A source's own icon, fetched by OUR server (GET /api/search/icon?host=,
/// core/favicon.h) — never from the host or a favicon service, which would
/// tell an outsider what a search touched. Nothing is drawn until it loads,
/// and nothing at all when the server has none (404).
actor SourceIconCache {
    static let shared = SourceIconCache()
    private var done: [String: Data?] = [:]
    private var inflight: [String: Task<Data?, Never>] = [:]

    func icon(host: String, api: API) async -> Data? {
        if let d = done[host] { return d }
        if let t = inflight[host] { return await t.value }
        let t = Task<Data?, Never> {
            guard let url = try? api.makeURL("/api/search/icon",
                                             query: [URLQueryItem(name: "host", value: host)]),
                  let data = try? await api.request(url, timeout: 15) else { return nil }
            return data.isEmpty ? nil : data
        }
        inflight[host] = t
        let d = await t.value
        inflight[host] = nil
        done[host] = d
        return d
    }

    /// The same shape check as the web's iconHost(): a plain DNS name only.
    static func validHost(_ raw: String?) -> String? {
        guard let h = raw?.trimmingCharacters(in: .whitespaces).lowercased(),
              !h.isEmpty, h.count <= 253, h.contains("."),
              !h.hasPrefix("."), !h.hasSuffix("."), !h.contains(".."),
              h.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "." || $0 == "-") }),
              !h.allSatisfy({ $0.isNumber || $0 == "." }) else { return nil }
        return h
    }
}

struct SourceHostIcon: View {
    let host: String?
    var size: CGFloat = 12
    @EnvironmentObject private var apiClient: APIClient
    @State private var image: Image?

    var body: some View {
        Group {
            if let image {
                image.resizable().scaledToFit()
                    .frame(width: size, height: size)
                    .clipShape(RoundedRectangle(cornerRadius: 2))
                    .accessibilityHidden(true)
            }
        }
        .task(id: host) {
            image = nil
            guard let h = SourceIconCache.validHost(host) else { return }
            let api = apiClient.api
            if let data = await SourceIconCache.shared.icon(host: h, api: api) {
                image = Self.decode(data)
            }
        }
    }

    /// Only an image that decodes is drawn; anything else draws nothing.
    private static func decode(_ d: Data) -> Image? {
        #if canImport(UIKit)
        return UIImage(data: d).map { Image(uiImage: $0) }
        #else
        return NSImage(data: d).map { Image(nsImage: $0) }
        #endif
    }
}

/// One live source row: mark, icon (only when the server has one), name and
/// what was measured.
struct LiveSourceRow: View {
    let source: LiveSource
    @Environment(\.theme) private var theme

    var body: some View {
        let info = liveSourceInfo(source)
        HStack(spacing: Space.sm) {
            if ["answered", "returned", "unknown"].contains(info.status) {
                // An observation, not an outcome: a still ring, never a check.
                Circle().strokeBorder(theme.textMuted, lineWidth: 1)
                    .frame(width: 6, height: 6).frame(minWidth: 12)
                    .accessibilityLabel(info.label)
            } else {
                ServiceStatusMark(status: info.status)
            }
            SourceHostIcon(host: source.iconHost, size: 12)
            Text(source.name).font(Typography.body(11)).foregroundStyle(theme.text).lineLimit(1)
            Spacer(minLength: 0)
            Text(measured(info.label)).font(Typography.monoSmall).foregroundStyle(theme.textMuted)
                .lineLimit(1)
        }
    }

    private func measured(_ label: String) -> String {
        var parts: [String] = []
        if let r = source.records { parts.append("\(r) rec") }
        else if let q = source.requests, q > 0 { parts.append("\(q) req") }
        parts.append(label)
        return parts.joined(separator: " · ")
    }
}

/// Every live source of a running service; past `shown` rows behind a
/// counted toggle, and the rows the engine did not keep counted (rule 2).
struct LiveSourcesList: View {
    let sources: [LiveSource]
    let untracked: Int
    @State private var all = false
    @Environment(\.theme) private var theme
    private let shown = 5

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            Label("Sources (\(sources.count + untracked))\(summary.isEmpty ? "" : ", \(summary)")",
                  systemImage: "globe")
                .font(Typography.body(10, weight: .semibold)).foregroundStyle(theme.textMuted)
            ForEach(all ? sources : Array(sources.prefix(shown))) { s in LiveSourceRow(source: s) }
            if sources.count > shown {
                Button(all ? "show less" : "\(sources.count - shown) more") { all.toggle() }
                    .font(Typography.body(10)).buttonStyle(.plain).foregroundStyle(theme.accent)
            }
            if untracked > 0 {
                Text("+\(untracked) more not listed by the engine")
                    .font(Typography.body(10)).foregroundStyle(theme.textMuted)
            }
        }
    }

    private var summary: String {
        let running = sources.filter { $0.state == "running" }.count
        let waiting = sources.filter { $0.state == "waiting" }.count
        return [running > 0 ? "\(running) running" : nil, waiting > 0 ? "\(waiting) waiting" : nil]
            .compactMap { $0 }.joined(separator: " · ")
    }
}

// MARK: - Code block

/// Raw-result viewer: header (traffic dots, title, language + line count,
/// copy), line numbers, JSON syntax colours. Long payloads are clipped on a
/// line boundary and say so; "Show all" renders the rest. Copy always copies
/// the whole payload.
struct JSONCodeBlock: View {
    let title: String
    let code: String
    var isJSON: Bool = true
    var maxChars: Int = 4000
    @Environment(\.theme) private var theme
    /// Set on the Search screens: the block takes the "ember" tone there
    /// (monochrome terra cotta on parchment / #1f1f1f, no traffic dots, no
    /// outer stroke). Everywhere else it keeps the app look.
    @Environment(\.searchSkin) private var skin
    @State private var showAll = false
    @State private var copied = false

    var body: some View {
        let clipped = !showAll && code.count > maxChars
        let shown = clipped ? Self.clip(code, maxChars) : code
        let totalLines = code.components(separatedBy: "\n").count
        let shownLines = shown.components(separatedBy: "\n").count
        let ember = skin
        let fg = ember?.codeFg ?? theme.text
        let radius: CGFloat = ember == nil ? Radius.md : 8
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: Space.sm) {
                if ember == nil {
                    HStack(spacing: 3) {
                        Circle().fill(theme.danger.opacity(0.5)).frame(width: 7, height: 7)
                        Circle().fill(theme.accent.opacity(0.5)).frame(width: 7, height: 7)
                        Circle().fill(theme.success.opacity(0.5)).frame(width: 7, height: 7)
                    }
                    .accessibilityHidden(true)
                }
                Text(title).font(Typography.monoSmall).foregroundStyle(fg).lineLimit(1)
                Spacer(minLength: Space.xs)
                Text("\(isJSON ? "json" : "text") · \(totalLines) line\(totalLines == 1 ? "" : "s")")
                    .font(ember == nil ? Typography.monoSmall : .system(.caption2, design: .monospaced))
                    .foregroundStyle(ember?.textMuted ?? theme.textMuted)
                Button {
                    Clipboard.copy(code)
                    copied = true
                    DispatchQueue.main.asyncAfter(deadline: .now() + 1.2) { copied = false }
                } label: {
                    Label(copied ? "copied" : "copy", systemImage: copied ? "checkmark" : "doc.on.doc")
                        .font(Typography.monoSmall)
                        .padding(.horizontal, ember == nil ? 0 : 6)
                        .padding(.vertical, ember == nil ? 0 : 2)
                        .overlay {
                            if let ember {
                                RoundedRectangle(cornerRadius: 4)
                                    .strokeBorder(ember.codeFg.opacity(0.3), lineWidth: 1)
                            }
                        }
                }
                .buttonStyle(.plain)
                .foregroundStyle(copied ? theme.success : (ember?.codeFg ?? theme.textMuted))
                .accessibilityLabel("Copy payload")
            }
            .padding(.horizontal, ember == nil ? Space.sm : Space.md)
            .padding(.vertical, ember == nil ? 6 : Space.sm)
            .background(ember == nil ? theme.surfaceElevated : Color.clear)
            .overlay(alignment: .bottom) {
                if let ember {
                    Rectangle().fill(ember.codeFg.opacity(0.15)).frame(height: 1)
                }
            }

            ScrollView(.horizontal, showsIndicators: false) {
                HStack(alignment: .top, spacing: Space.sm) {
                    Text((1...max(1, shownLines)).map(String.init).joined(separator: "\n"))
                        .font(Typography.monoSmall)
                        .foregroundStyle(ember.map { $0.codeFg.opacity(0.35) } ?? theme.textMuted.opacity(0.5))
                        .multilineTextAlignment(.trailing)
                        .accessibilityHidden(true)
                    if let ember {
                        Rectangle().fill(ember.codeFg.opacity(0.12)).frame(width: 1)
                            .accessibilityHidden(true)
                    }
                    Text(isJSON
                         ? (ember.map { Self.highlightEmber(shown, fg: $0.codeFg) } ?? Self.highlight(shown, theme: theme))
                         : Self.plain(shown, fg: ember?.codeFg))
                        .font(Typography.monoSmall)
                        .lineSpacing(ember == nil ? 0 : 2)
                        .textSelection(.enabled)
                        .fixedSize(horizontal: false, vertical: true)
                }
                .padding(ember == nil ? Space.sm : Space.md)
            }
            .frame(maxHeight: 320)

            if clipped {
                HStack {
                    Text("Showing the first \(shown.count) of \(code.count) characters.")
                        .font(Typography.monoSmall).foregroundStyle(ember?.codeFg ?? theme.accent)
                    Spacer()
                    Button("Show all") { showAll = true }
                        .font(Typography.monoSmall).buttonStyle(.plain)
                        .foregroundStyle(ember?.codeFg ?? theme.textMuted)
                }
                .padding(.horizontal, Space.sm).padding(.vertical, Space.xs)
                .overlay(alignment: .top) {
                    if let ember {
                        Rectangle().fill(ember.codeFg.opacity(0.15)).frame(height: 1)
                    }
                }
            }
        }
        .background(RoundedRectangle(cornerRadius: radius).fill(ember?.codeBg ?? theme.surface))
        .clipShape(RoundedRectangle(cornerRadius: radius))
        .overlay(RoundedRectangle(cornerRadius: radius)
            .strokeBorder(theme.textMuted.opacity(ember == nil ? 0.25 : 0), lineWidth: 0.5))
    }

    /// Unhighlighted text, in the ember colour when the skin is on.
    static func plain(_ text: String, fg: Color?) -> AttributedString {
        var out = AttributedString(text)
        if let fg { out.foregroundColor = fg }
        return out
    }

    /// Ember tone: every token in the one code colour (monochrome, as the
    /// reference prints it), punctuation at 55 %, true / false / null italic.
    static func highlightEmber(_ text: String, fg: Color) -> AttributedString {
        let pattern = #"("(?:\\.|[^"\\])*")(\s*:)?|(-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)|(\btrue\b|\bfalse\b|\bnull\b)"#
        var out = AttributedString(text)
        out.foregroundColor = fg.opacity(0.55)
        guard let re = try? NSRegularExpression(pattern: pattern) else { return out }
        let ns = text as NSString
        for m in re.matches(in: text, range: NSRange(location: 0, length: ns.length)) {
            let r: NSRange
            var italic = false
            if m.range(at: 1).location != NSNotFound {
                r = m.range(at: 1)
            } else if m.range(at: 3).location != NSNotFound {
                r = m.range(at: 3)
            } else {
                r = m.range(at: 4); italic = true
            }
            guard let sr = Range(r, in: text),
                  let lo = AttributedString.Index(sr.lowerBound, within: out),
                  let hi = AttributedString.Index(sr.upperBound, within: out) else { continue }
            out[lo..<hi].foregroundColor = fg
            if italic {
                out[lo..<hi].font = Font.system(.caption, design: .monospaced).italic()
            }
        }
        return out
    }

    static func clip(_ s: String, _ max: Int) -> String {
        let head = String(s.prefix(max))
        if let nl = head.lastIndex(of: "\n"), head.distance(from: head.startIndex, to: nl) >= max / 2 {
            return String(head[..<nl])
        }
        return head
    }

    /// The web tokenizer (ui/jsonTokens.js), as AttributedString runs.
    static func highlight(_ text: String, theme: ThemePalette) -> AttributedString {
        let pattern = #"("(?:\\.|[^"\\])*")(\s*:)?|(-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)|(\btrue\b|\bfalse\b|\bnull\b)"#
        var out = AttributedString(text)
        out.foregroundColor = theme.textMuted
        guard let re = try? NSRegularExpression(pattern: pattern) else { return out }
        let ns = text as NSString
        for m in re.matches(in: text, range: NSRange(location: 0, length: ns.length)) {
            let color: Color
            let r: NSRange
            if m.range(at: 1).location != NSNotFound {
                r = m.range(at: 1)
                color = m.range(at: 2).location != NSNotFound ? theme.accentAlt : theme.success
            } else if m.range(at: 3).location != NSNotFound {
                r = m.range(at: 3); color = theme.accent
            } else {
                r = m.range(at: 4); color = .purple
            }
            guard let sr = Range(r, in: text),
                  let lo = AttributedString.Index(sr.lowerBound, within: out),
                  let hi = AttributedString.Index(sr.upperBound, within: out) else { continue }
            out[lo..<hi].foregroundColor = color
        }
        return out
    }
}

// MARK: - Measured timing (core/progress.c services[] readings)

/// "0.4 s" / "12 s" / "2 min 05 s"; nil for a missing reading.
func formatElapsedMs(_ ms: Double?) -> String? {
    guard let v = ms, v.isFinite, v >= 0 else { return nil }
    if v < 10_000 { return String(format: "%.1f s", v / 1000) }
    let s = Int(v / 1000)
    if s < 60 { return "\(s) s" }
    return String(format: "%d min %02d s", s / 60, s % 60)
}

/// "querying SRC · 3.2 s" while running, "3.2 s" after: the engine's own
/// elapsed figure from the latest snapshot (the stream sends one every
/// 500 ms), and the source it is asking. "" when nothing was measured.
func serviceTimingText(_ s: ServiceProgress) -> String {
    var parts: [String] = []
    if s.isTimedRunning {
        let ids = s.queryingSourceIDs
        if let first = ids.first {
            parts.append(ids.count == 1 ? "querying \(first)" : "querying \(first) +\(ids.count - 1) more")
        }
    }
    if let el = formatElapsedMs(s.elapsed_ms) { parts.append(el) }
    return parts.joined(separator: " · ")
}

// MARK: - Entity review between rounds (OSINTsaas EntityReviewPanel)

/// Shown under a run that opted into review while the engine waits
/// (snapshot.awaiting_user_action + snapshot.review). Untick entities, then
/// continue with the rest, finish with what was gathered, or cancel the run.
/// Nothing can be added: the engine dispatches only what the round proposed.
struct EntityReviewSection: View {
    let requestId: String
    let review: ReviewRequest
    let api: API
    @Environment(\.theme) private var theme
    @State private var off: Set<String> = []
    @State private var busy: String?
    @State private var error: String?

    private var entities: [ReviewEntity] { review.entities ?? [] }
    private var kept: [ReviewEntity] { entities.filter { !off.contains($0.id) } }

    var body: some View {
        VStack(alignment: .leading, spacing: Space.sm) {
            Text("Review before round \(review.round ?? 0)")
                .font(.caption.weight(.semibold))
                .foregroundStyle(theme.accent)
            Text("The round proposed \(entities.count) entit\(entities.count == 1 ? "y" : "ies"). Untick the ones not worth a query.")
                .font(.caption2)
                .foregroundStyle(theme.textMuted)
            ForEach(entities) { e in
                Button {
                    if off.contains(e.id) { off.remove(e.id) } else { off.insert(e.id) }
                } label: {
                    HStack(spacing: Space.sm) {
                        Image(systemName: off.contains(e.id) ? "circle" : "checkmark.circle.fill")
                            .foregroundStyle(off.contains(e.id) ? theme.textMuted : theme.success)
                        Pill(text: e.type, tone: .neutral)
                        Text(e.value)
                            .font(.caption)
                            .lineLimit(1)
                            .strikethrough(off.contains(e.id))
                            .foregroundStyle(off.contains(e.id) ? theme.textMuted : theme.text)
                        Spacer(minLength: 0)
                        if let n = e.services?.count, n > 0 {
                            Text("\(n) svc").font(.caption2).foregroundStyle(theme.textMuted)
                        }
                    }
                }
                .buttonStyle(.plain)
            }
            if let error {
                Text(error).font(.caption2).foregroundStyle(theme.danger)
            }
            HStack(spacing: Space.sm) {
                Button("Cancel run") { send("cancel") }
                    .foregroundStyle(theme.danger)
                Button("Finish now") { send("finish") }
                Spacer(minLength: 0)
                Button("Continue with \(kept.count)") { send("continue") }
                    .buttonStyle(.borderedProminent)
                    .disabled(kept.isEmpty)
            }
            .font(.caption.weight(.semibold))
            .disabled(busy != nil)
        }
        .padding(Space.sm)
        .background(RoundedRectangle(cornerRadius: Radius.md).fill(theme.surfaceElevated))
    }

    private func send(_ action: String) {
        busy = action
        error = nil
        let keep: [ReviewEntity]? = (action == "continue" && kept.count < entities.count) ? kept : nil
        Task {
            do {
                _ = try await api.searchReview(requestId, action: action, keep: keep)
            } catch {
                self.error = "Review failed: \(error.localizedDescription)"
            }
            busy = nil
        }
    }
}
