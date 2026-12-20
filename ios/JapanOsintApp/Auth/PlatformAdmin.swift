import Foundation

extension AuthSession {
    /// Platform-operator gate. The SERVER decides who is an operator
    /// (`PLATFORM_OPERATOR_IDS`, user ids, `opgate_check`); the app asks it, exactly
    /// as the web client does, by calling an operator-gated route once per
    /// session (`AuthSession.probeOperatorIfNeeded`) and caching the answer.
    /// Nothing about who the operator is is baked into the binary.
    ///
    /// Operator-only surfaces (raw DB explorer, scheduler, follow log,
    /// platform API keys, repair worker, breach corpus) affect every workspace
    /// on the host, so they are hidden for everyone else. Hiding them is
    /// presentation only: the server still answers 403 to a non-operator.
    var isPlatformAdmin: Bool { isOperator }

    /// Owner/admin of the ACTIVE workspace (`MeTenant.role`), as the web
    /// client's `canManageWorkspace`.
    var canManageWorkspace: Bool {
        let role = me?.tenant?.role
        return role == "owner" || role == "admin"
    }

    /// Who the server lets run a source (`POST /api/intel/sources/:id/run`,
    /// `collector_run_gate` in core/httpd.c): a platform operator, or the
    /// active workspace's owner/admin. Everyone else would get a 403, so the
    /// app does not offer them the button.
    var canRunSources: Bool { isOperator || canManageWorkspace }

    /// A maintenance pod (kind `internal`) runs for a platform operator only.
    var canRunPods: Bool { isOperator }
}
