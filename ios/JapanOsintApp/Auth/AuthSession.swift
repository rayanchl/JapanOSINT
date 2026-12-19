import Foundation
import Combine

/// Owns the authenticated session and drives the top-level onboarding gate.
///
/// Responsibilities:
///  - bootstrap on launch: decide `loading` → `onboarding` | `ready`
///  - sign in / sign up / sign out against Supabase
///  - keep `AuthTokenBox` (read by `API.request`) in lockstep with the token
///  - install a refresh hook so a 401 mid-session self-heals once
///  - resolve the active tenant via `GET /api/me`
@MainActor
final class AuthSession: ObservableObject {
    enum Gate: Equatable {
        case loading
        case onboarding
        case ready
    }

    @Published private(set) var gate: Gate = .loading
    @Published private(set) var me: MeResponse?
    @Published private(set) var lastError: String?
    /// Why the last `switchTenant` failed (its /api/me did not answer), or nil.
    @Published private(set) var tenantSwitchError: String?
    /// Set when launch bootstrap can't even *reach* the backend (wrong URL /
    /// server down / off-LAN). The loading screen watches this to surface a
    /// "Server settings" escape so a returning user isn't trapped on the
    /// spinner with no way to fix the backend URL.
    @Published var connectionStalled = false
    /// Whether the SERVER says this caller is a platform operator. Learned by
    /// probing an operator-gated route once per session (never from an email
    /// address baked into the app), cached until sign-out.
    @Published private(set) var isOperator = false
    /// The user id the cached `isOperator` answer belongs to.
    private var operatorProbedFor: String?
    /// Set by `performRefresh`: true when the last failed refresh was a
    /// transport / server-side failure rather than the auth server refusing
    /// the refresh token. Read by `bootstrap` to decide between "retry" and
    /// "sign in again".
    private var lastRefreshFailureWasTransient = false

    private unowned let settings: AppSettings

    init(settings: AppSettings) {
        self.settings = settings
        AuthTokenBox.shared.setRefreshHandler { [weak self] in
            await self?.performRefresh() ?? false
        }
    }

    // MARK: - Derived

    var accountEmail: String? { me?.user?.email }
    var tenantName: String? { me?.tenant?.name }
    var memberships: [MeTenant] { me?.memberships ?? [] }

    private var supabase: SupabaseAuth {
        // Point-of-use fallback so a future field rename can't silently empty
        // the config. The init-time backfill in AppSettings is the primary fix.
        SupabaseAuth(
            projectURL: settings.supabaseURL.isEmpty ? BuildConfig.supabaseURL : settings.supabaseURL,
            anonKey:    settings.supabaseAnonKey.isEmpty ? BuildConfig.supabaseAnonKey : settings.supabaseAnonKey)
    }
    private var api: API { API(baseURL: settings.backendBaseURL) }

    // MARK: - Launch

    /// Called once from the App `.task`. Never throws — every failure path
    /// resolves to a concrete gate so the UI is never stuck on a spinner.
    func bootstrap() async {
        guard settings.onboardingCompleted else {
            gate = .onboarding
            return
        }
        // Re-arm the token box from the Keychain so requests this launch
        // carry the bearer even before /api/me round-trips.
        let access = KeychainStore.get(KeychainStore.Account.accessToken)
        applyToken(access)
        connectionStalled = false

        do {
            // Bound the call so a wrong/dead backend URL can't hang the spinner
            // for the full URLSession timeout — fail fast to the escape instead.
            let m = try await meWithTimeout(6)
            adopt(m)
            gate = .ready
        } catch APIError.http(let code, _) where code == 401 {
            // Token expired between launches — try one refresh. Route through
            // the box so this coalesces with any concurrent /api refresh
            // instead of racing it (Supabase refresh tokens are single-use).
            //
            // Only a refresh the auth server REFUSED, or a second 401 with the
            // fresh token, means the session is gone. A refresh that failed
            // in transit (offline, timeout, Supabase 5xx/429) says nothing
            // about the session, and used to drop a signed-in user onto the
            // sign-in screen: stay on the loading gate with the retry escape
            // instead, exactly as for an unreachable backend.
            if await AuthTokenBox.shared.coalescedRefresh() {
                do {
                    let m = try await api.me()
                    adopt(m)
                    gate = .ready
                } catch APIError.http(let code, _) where code == 401 {
                    gate = .onboarding
                } catch let err where Self.isUnreachable(err) {
                    connectionStalled = true
                } catch {
                    // The backend answered with something other than 401:
                    // same rule as the outer catch below.
                    gate = .ready
                }
            } else if lastRefreshFailureWasTransient {
                connectionStalled = true
            } else {
                gate = .onboarding
            }
        } catch let err where Self.isUnreachable(err) {
            // Can't even reach the backend (wrong URL / server down / off-LAN).
            // Don't silently drop into a broken shell and don't spin forever —
            // stay on the loading gate and flag a stall so the UI can offer the
            // "Server settings" escape + a retry.
            connectionStalled = true
        } catch {
            // Other errors (decoding, non-401 HTTP, etc.): the backend answered,
            // so don't lock a returning user out — proceed with the cached token.
            gate = .ready
        }
    }

    /// `api.me()` raced against a timeout so launch can't hang on a dead URL.
    private func meWithTimeout(_ seconds: Double) async throws -> MeResponse {
        try await withThrowingTaskGroup(of: MeResponse.self) { group in
            group.addTask { [api] in try await api.me() }
            group.addTask {
                try await Task.sleep(nanoseconds: UInt64(seconds * 1_000_000_000))
                throw URLError(.timedOut)
            }
            defer { group.cancelAll() }
            guard let first = try await group.next() else { throw URLError(.timedOut) }
            return first
        }
    }

    /// True for errors that mean "couldn't reach the host" (vs. the server
    /// answering with an error) — drives the connection-settings escape.
    private static func isUnreachable(_ error: Error) -> Bool {
        if let u = error as? URLError {
            switch u.code {
            case .cannotConnectToHost, .cannotFindHost, .timedOut,
                 .networkConnectionLost, .notConnectedToInternet,
                 .dnsLookupFailed, .secureConnectionFailed:
                return true
            default: return false
            }
        }
        if case APIError.http(let code, _) = error, code < 0 { return true }
        return false
    }

    /// Re-run launch bootstrap after the user edits the backend URL on the
    /// connection-settings escape. Resets to the spinner first.
    func retryBootstrap() async {
        gate = .loading
        connectionStalled = false
        await bootstrap()
    }

    // MARK: - Sign in / up

    func signIn(email: String, password: String) async throws {
        let s = try await supabase.signIn(email: email, password: password)
        try await establish(session: s)
    }

    func signUp(email: String, password: String) async throws {
        switch try await supabase.signUp(email: email, password: password) {
        case .session(let s):
            try await establish(session: s)
        case .confirmationRequired:
            // Email-confirmation is enabled on the project.
            throw SupabaseAuth.AuthError.server(
                200, "Check your inbox to confirm your email, then sign in.")
        }
    }

    /// Social sign-in (Google / X / Apple / GitHub). Opens the provider in an
    /// `ASWebAuthenticationSession`, exchanges the PKCE code for a Session,
    /// then establishes it exactly like password sign-in. New users are
    /// auto-provisioned a workspace by the server's tenant middleware.
    func signIn(provider: OAuthProvider) async throws {
        let pkce = PKCEPair()
        let url = try supabase.oauthAuthorizeURL(
            provider: provider.rawValue, codeChallenge: pkce.challenge)
        let runner = WebAuthRunner()
        let callback = try await runner.authenticate(
            url: url, callbackScheme: SupabaseAuth.oauthScheme)
        let session = try await supabase.completeOAuth(
            callback: callback, verifier: pkce.verifier)
        try await establish(session: session)
    }

    func signOut() {
        KeychainStore.delete(KeychainStore.Account.accessToken)
        KeychainStore.delete(KeychainStore.Account.refreshToken)
        AuthTokenBox.shared.set(accessToken: nil, tenantId: nil)
        me = nil
        isOperator = false
        operatorProbedFor = nil
        settings.onboardingCompleted = false
        gate = .onboarding
    }

    /// Switch the active tenant (multi-membership users). Persists the choice
    /// and re-reads /api/me with the new `X-Tenant-Id`.
    ///
    /// If /api/me fails, the switch did not happen: the previous tenant is
    /// restored (setting and token box) and `tenantSwitchError` says why.
    /// It used to keep the new id while `me` still described the old
    /// workspace, so requests went to one tenant while the UI named another.
    func switchTenant(_ tenantId: String) async {
        let previous = settings.activeTenantId
        tenantSwitchError = nil
        settings.activeTenantId = tenantId
        AuthTokenBox.shared.set(
            accessToken: KeychainStore.get(KeychainStore.Account.accessToken),
            tenantId: tenantId.isEmpty ? nil : tenantId)
        do {
            let m = try await api.me()
            adopt(m)
        } catch {
            settings.activeTenantId = previous
            AuthTokenBox.shared.set(
                accessToken: KeychainStore.get(KeychainStore.Account.accessToken),
                tenantId: previous.isEmpty ? nil : previous)
            tenantSwitchError = "Could not switch workspace: \(ServerError.message(error))"
        }
    }

    /// Finalises onboarding once the wizard has a usable session (or the
    /// backend is legacy single-tenant and needs no auth at all).
    func completeOnboarding() {
        settings.onboardingCompleted = true
        settings.requestMapIntro = true
        gate = .ready
    }

    // MARK: - Internals

    private func establish(session: SupabaseAuth.Session) async throws {
        KeychainStore.set(session.access_token, for: KeychainStore.Account.accessToken)
        KeychainStore.set(session.refresh_token, for: KeychainStore.Account.refreshToken)
        applyToken(session.access_token)
        let m = try await api.me()
        adopt(m)
    }

    /// Mirror server identity into local state + token box. Picks up the
    /// resolved tenant id so subsequent requests pin to it.
    private func adopt(_ m: MeResponse) {
        me = m
        // Learn the operator role from the server, once per user per session.
        Task { await probeOperatorIfNeeded() }
        let tenantId = m.tenant?.id ?? (settings.activeTenantId.isEmpty ? nil : settings.activeTenantId)
        if let tid = m.tenant?.id { settings.activeTenantId = tid }
        AuthTokenBox.shared.set(
            accessToken: KeychainStore.get(KeychainStore.Account.accessToken),
            tenantId: tenantId)
    }

    /// Probes an operator-gated route (see `API.probeOperator`) and caches the
    /// verdict for this user. An unknown answer (network error) is not cached,
    /// so the next `adopt` tries again; it leaves `isOperator` unchanged.
    func probeOperatorIfNeeded() async {
        guard let uid = me?.user?.id else { return }
        if operatorProbedFor == uid { return }
        guard let verdict = await api.probeOperator() else { return }
        isOperator = verdict
        operatorProbedFor = uid
    }

    private func applyToken(_ token: String?) {
        let tid = settings.activeTenantId.isEmpty ? nil : settings.activeTenantId
        AuthTokenBox.shared.set(accessToken: token, tenantId: tid)
    }

    /// Refresh hook — also installed into `AuthTokenBox` for the 401 retry.
    /// `nonisolated` boundary handled by hopping to the main actor for the
    /// `settings`/Keychain reads.
    private func performRefresh() async -> Bool {
        guard let refresh = KeychainStore.get(KeychainStore.Account.refreshToken),
              !settings.supabaseURL.isEmpty else { return false }
        do {
            let s = try await supabase.refresh(refreshToken: refresh)
            KeychainStore.set(s.access_token, for: KeychainStore.Account.accessToken)
            KeychainStore.set(s.refresh_token, for: KeychainStore.Account.refreshToken)
            applyToken(s.access_token)
            lastRefreshFailureWasTransient = false
            return true
        } catch {
            lastRefreshFailureWasTransient = Self.isTransientRefreshFailure(error)
            return false
        }
    }

    /// Whether a failed token refresh leaves the session's validity UNKNOWN.
    /// Only the auth server answering 4xx (other than 408 / 429) is a verdict
    /// on the refresh token; a transport error, a 5xx, a rate limit or an
    /// unreadable body is not. Mirrors the web client, which keeps the session
    /// on a transient failure.
    private static func isTransientRefreshFailure(_ error: Error) -> Bool {
        if case SupabaseAuth.AuthError.server(let code, _) = error {
            if code == 408 || code == 429 { return true }
            return !(400..<500).contains(code)
        }
        if let auth = error as? SupabaseAuth.AuthError {
            switch auth {
            case .badConfig, .insecureURL:
                // The Supabase settings themselves are unusable. Waiting will
                // not fix that; onboarding is where they are edited, so this
                // keeps the old route there.
                return false
            default:
                // decoding: the auth server answered with a body we could not
                // read — not a refusal of the token.
                return true
            }
        }
        return true   // URLError and anything else in transit
    }
}
