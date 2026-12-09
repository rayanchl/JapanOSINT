# g3 merge report (in progress, appended per file)

## Per file
- alertsapi.c: union; kept ours jo_iso_now (alias of jo_iso_now_ms in jocore.h), dropped the stray comment.
- casesapi.c: took theirs for the cursor codec (jo_b64url_encode_str/decode_str from core/jo_codec.h, drops private b64url copies); ts calls ours.
- dataapi.c: collcache comment from theirs, jo_iso_now ours.
- dbexplorerapi.c: ours (source_def_kind_of()==SOURCE_KIND_POD, not the `_` prefix test).
- entityapi.c, maintenanceapi.c, miscapi.c: jo_iso_now (ours); stray comments dropped.
- exportapi.c, intelapi.c: kept ours `#include "lib/joenv.h"` (jo_env_long_strict etc. are used in the merged body), theirs jo_codec cursor decoding.
- keysapi.c: includes both (httpclient.h for http_contact_check, jo_codec.h); b64_decode private copy dropped (theirs, jo_b64_decode); kept ours setenv/unsetenv mirror of PUT; error string theirs 'key_store_write_failed'.
- reportapi.c, sourceapi_summary.c, timelineapi.c: clock calls ours (jo_iso_now / jo_iso_now_s); stray comments dropped.
- sweepapi.c: union: ours 'capped' flag (true only when a row was left out) + theirs in-band records_available count, keyed on 'capped' (theirs keyed on n>=LIM which never fires with our LIM+1 read).
- tenantapi.h/.c: union of designs. Ours' per-request memo (tenant_resolve_scope_begin/end, tenant_is_personal, personal column) kept; theirs' strict-by-default TENANT_NOT_MEMBER(-403) + tenant_resolve_lenient (GET /api/me) kept. Memo key now includes strictness so a lenient result is never replayed to a strict caller. tenant_resolve_uncached takes a 'lenient' arg.
- statusapi.c: clock calls ours (hunks were comment/clock only; ours sourceKind/credential/realtime content is outside conflicts and untouched).
- sourceapi.c: union; includes credtab.h (ours) + joenv.h + joclock.h; built_ms uses jo_wall_ms (theirs; private now_ms gone); cadenceBasis: main's 'exempt ? exempt' (cadence_exempt_reason: realtime/pod) first, then ours 'realtime counts as declared' in the policy test; sourceKind/credential filter left untouched (outside conflicts).
- httpd.c: all 46 hunks resolved (see competing designs); compiles clean, 0 warnings. Remaining: audit main's route/gate additions vs routes.c.
- httpd.c: see "competing designs" below.
- httpd.c: 46 hunks, union (details below). Compiles with 0 warnings (`make obj/core/httpd.o`); `fn` and `fn_deadline` kept; every other g3 file also compiles.

## Competing designs
1. Tenant resolution (httpd.c, tenantapi.{c,h}): both sides made a non-member X-Tenant-Id a 403 (ours -403 literal, inline in ~27 routes; main TENANT_NOT_MEMBER, one reader tenant_resolve_hm/tenant_or_reply/tenant_or_reply_ex, and tenant_resolve_lenient for GET /api/me only). Took main's single reader everywhere (httpd.c: all inline `tenant_resolve(... xt ? xtid ...)` blocks and ours' intel_tenant_or_reply became tenant_or_reply; reply_tenant_err and the collector run gate use TENANT_NOT_MEMBER). Ported ours: the per-request memo (tenant_resolve_scope_begin/end) and tenant_is_personal (personal-workspace gate on collector runs, API-02) stay in tenantapi.c; the memo key now includes strictness, so a lenient /api/me result is never replayed to a strict caller.
2. Route table vs main's inline gates: ours wins. Operator gate of /api/keys, viewer refusal of /api/alerts/preview, the admin-block gate and /api/metrics gate stay as route-table rows (comments say so); main's inline copies were dropped. Main's `audit_write("collector.run")` (source run, camera discovery) was added: ours had no audit row there.
3. Heavy handlers: main moved GET /api/layers and /api/sources to sem_spawn workers, transit to a worker with real status mapping for error bodies; ours had already bounded /api/sources (FLEET_PAGE_MAX, page{} in-band, ?all=1 operator only). Union: sources_list_route runs on the worker AND keeps our bound/page/?all gate (op flag passed through sem_spawn); layers_list_route and transit_route are main's. Uploads: ours (every verb off-loop via worker_spawn, per-user cap) over main's commit-only thread; dm_thread uses worker_spawn.
4. sa_arg: both: ours credkey (`key=` filter) + main's `fresh` (cache bypass after a write).
5. sweepapi.c: ours `capped` (true only when a row was left out) + main's in-band `records_available` count, keyed on `capped`.
6. cadenceBasis (sourceapi.c): main's `exempt` reason (cadence_exempt_reason: realtime/pod) first, then ours (realtime mode counts as declared).
7. keysapi.c: kept our setenv/unsetenv mirror of PUT; main's 'key_store_write_failed' error code; main's jo_codec b64 (private decoder gone).
8. Clock helpers: one name per file kept (jo_iso_now = alias of jo_iso_now_ms, jo_iso_now_s for seconds); main's jo_wall_ms used in sourceapi.c.

## needs elsewhere
- native/core/routes.c: main added handlers that have no row, so they 404 today. Add (RG_OPERATOR rows, RR_LOOP, flags 0):
  R(RM_ANY, "/api/admin/collector-ttls",              RG_OPERATOR, RR_LOOP, 0, "admin-collector-ttls"),
  R(RM_ANY, "/api/admin/collector-ttls/:key",         RG_OPERATOR, RR_LOOP, 0, "admin-collector-ttl"),
  R(RM_ANY, "/api/admin/station-merges",              RG_OPERATOR, RR_LOOP, 0, "admin-station-merges"),
  R(RM_ANY, "/api/admin/station-merges/:id/approve",  RG_OPERATOR, RR_LOOP, 0, "admin-station-merge-approve"),
  R(RM_ANY, "/api/admin/station-merges/:id/reject",   RG_OPERATOR, RR_LOOP, 0, "admin-station-merge-reject"),
  and, for the member read / owner-admin write (the PUT checks the role inside report_template_api_put):
  R(RM_ANY, "/api/reports/template",                  RG_TENANT,   RR_LOOP, 0, "reports-template"),
  (check the `:key` pattern accepts keys with dots/slashes the way seg() does; test_routes also needs these rows if it enumerates handlers).
- routes.c: "/api/sources" and "/api/layers" are RR_LOOP but the handlers now spawn a worker via sem_spawn; change class to RR_WORKER if the class feeds the worker cap/deadline.
- core/jo_codec.h/.c (new on main) must be present for casesapi.c/keysapi.c/exportapi.c/intelapi.c; lib/jocore.h must keep both jo_iso_now and jo_iso_now_ms (+ _s, _sec) and joclock.h's jo_wall_ms; core/httpclient.h still has a conflict marker at line 123 (not mine).
- tests/unit/test_tenant_header.c expects TENANT_NOT_MEMBER and tenant_resolve_lenient: both exist now.

## unsure
- Error body text for non-member (reply_tenant_err): took main's wording; nothing in tests/client greps either string.
- Whether ours' tenant_resolve memo should apply to lenient calls: made it per-strictness rather than disabling.
- Did not run any test (mid-merge); only per-file object compiles.

## marker check
All 19 g3 files: `grep -c '^<<<<<<<\|^>>>>>>>\|^=======$'` = 0.
