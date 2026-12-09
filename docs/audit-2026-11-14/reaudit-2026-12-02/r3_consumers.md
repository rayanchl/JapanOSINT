# r3 — server API vs web client vs iOS (read-only audit)

Method: routes.c table (150 rows) vs every `/api|/admin` literal in client/src and ios/JapanOsintApp, matched with the route patterns (`:id`, `*`, `RM_*`). Handlers read at cited lines.

## 1. Path lists
- Called by web, no server route: NONE. `/api/data/<id>` (layer ids), `/api/members/invite*`, `/api/export/case`, `/api/transit/*` all hit wildcard/param rows.
- Called by iOS, no server route: NONE (`/api/alert-events/unread-count|read-all` ride `/api/alert-events/*`).
- Server routes no consumer calls (user-facing or operator-facing):
  - `/api/sources/:id/interval` (GET/PUT/POST/DELETE, routes.c:89-90): per-source cadence override. Web: 0 callers. iOS: only a comment (Models.swift:449) and a decoded `overrideInterval`. No UI sets it (see F4).
  - Neither consumer: `/api/admin/routes`, `/api/admin/translate/backfill`, `/api/admin/layers/review`, `/api/admin/cameras/duplicates`, `/api/metrics`, `/api/evidence/gc`, `/api/docmeta`, `/api/uploads*`, `/api/vocab`. All operator or analyst tooling. Flag only.
  - Web only (no iOS): `/api/admin/collector-ttls*`, `/api/admin/station-merges*`, `/api/reports/template`, `/api/auth/*` (correct, see 4), `/api/audit*`, `/api/search/runs`, `/api/alert-events/:id/deliveries`, `/api/admin/pagination/*`, `/api/admin/restart`, ffmpeg/camera-stills capabilities.
  - iOS has no caller for `/api/admin/collector-ttls`, `/api/admin/station-merges` or `/api/reports/template`. Parity gap, not breakage.
  - Both consume: `/api/sources/cadence`, `/api/admin/thresholds*`, `/api/sources/:id/settings`, `/api/sources/:id/schedule`.

## 2. Source browser: list / search / open / RUN
Server: `kind` in search rows and detail is the DERIVED word from `derive_kind` (sourceapi.c:88-95: internal|pivot|scheduled|scheduled-pivot|unreachable). The explicit declared kind is a separate additive field `registry.sourceKind` (sourceapi.c:1512, statusapi.c:383). Pods and probes still map to "internal" because derive_kind calls `source_def_is_internal` (registry.c:260, kind POD or PROBE). Neither consumer tests a `_` id/collector prefix (grepped web and iOS: none).

### F1 (med) Web cannot run a `scheduled-pivot` row; iOS can. Web and server disagree.
- Web: RunControl.jsx:15 `isPivotKind` returns true for `'scheduled-pivot'`. The Run button is disabled until an entity is typed (line 74), and it POSTs `{entity}` (line 22).
- Server: httpd.c:3749 `pivot = registry_is_entity_pivot(d)`, which is 0 whenever `update_interval_sec != 0` (registry.c:281). Then httpd.c:3763 `if (!pivot && ent[0]) 400 entity_not_accepted`.
- So a hpengine row with interval>0 and a `{q}` token (derive_kind sourceapi.c:93) can never be run from the web UI. iOS uses `kind == "pivot"` only (SourceModels.swift:119) and runs it with no entity, which the server accepts.
- Count of such rows: UNMEASURED. `--list-sources` prints source_def_kind_of, which cannot show them.
- Also KIND_LABELS (sourceFormat.js:72-73) says "scheduled-pivot ... skipped on schedule (rule 3)" and "unreachable ... never runs". I did not verify the scheduler behaviour. The label asserts it.
- Fix: gate the UI on what the server gates on. Either emit `is_entity_pivot` (= `registry_is_entity_pivot`) in search/detail rows and have both clients use it, or make `isPivotKind` `kind === 'pivot'` only. Then the pivot test cannot drift from httpd.c:3749.

### F2 (low) iOS reads `registry.is_entity_pivot`, which the server never emits.
- SourceModels.swift:99 declares it; SourceDetailView.swift:288 `if let flag = d.registry?.is_entity_pivot`. `grep is_entity_pivot native/core/*.c` finds no JSON emitter (only C helpers).
- It silently falls back to `kind == "pivot"` (line 289). Harmless today. It is the field F1's fix needs the server to start emitting.

### F3 (med) Pods and probes cannot be run from either consumer, though the server runs them for an operator.
- Web: RunControl.jsx:44 `source.kind === 'internal'` returns null. The comment says "the server refuses those".
- iOS: SourceDetailView.swift:301/327 disables Run for `internalOnly`.
- Server: httpd.c:3773 `collector_run_gate(..., sched_is_pod(d), ...)` runs the pod for a platform operator (httpd.c:571-573: "maintenance pod requires platform operator"). A pod only refuses an entity (httpd.c:3743).
- So the claim in RunControl.jsx is wrong. The owner's "every source usable in site and iOS" is not met for the 19 pods and 1 probe (`--list-sources`: 19 kind=pod, 1 kind=probe). Fix: show Run for internal rows to operators and let the server's 403 speak.

### F4 (low) Per-source interval override has no UI.
- Server routes are `RG_OPERATOR` write / `RG_AUTH` read (routes.c:89-90). Neither web (0 callers) nor iOS (decode only) can set it. CLAUDE.md's cadence policy names the route as the operator's per-source lever. No consumer breaks.

### F5 (low) Gated sources: the web shows the variable names but gives no way to set the key. iOS does.
- Web SourceDetailPage.jsx:569 (`needs a credential: ...`) and :583 (`MISSING: ...`) print names only. There is no link to the Keys page (`ApiKeysPage.jsx` exists). A SEC row (credtab.c:137-145 maps these to `SEC_CONTACT`) tells a web user it is missing but not where to set it.
- iOS: SourceDetailView.swift:103 shows an "API key" section with `ProbeActionsView` (text: "Set ... in the API Keys tab first", ProbeActionsView.swift:53). iOS needs `row.requiresKey == true`, so it works for credtab-listed SEC rows.
- Server side is sound: `SEC_CONTACT` is in keysapi.c/credtab.c, so `PUT /api/keys/SEC_CONTACT` works.
- Fix: link the missing var name to `/console/keys` (preselected).

### Sound
- Both consumers list, search, open and filter via `/api/sources/search`, `/api/collectors[/:key]`, `/api/sources/:id/detail|summary|logs`.
- `needs_entity` 422 and `run_in_flight` 409 are handled in both (RunControl.jsx:30-34; API.swift:450-467).
- The web semantic search uses a different vocabulary (pivot|scheduled|pod|manual from source_card.c:54) but only offers `pivot|scheduled|any` (SourcesListPage.jsx:129-132). `isPivotKind(r.kind)` there is correct for that vocabulary.
- facets carry `shown/total`; the web FacetSelect prints "top N of M" (SourcesListPage.jsx:44).

## 3. Shape check (both sides read)
- `/api/sources/search` ({data,page,meta.facets,meta.credential,meta.registry_total}, sourceapi.c:790-840) matches web (`facets?.kinds`, `credential`) and iOS `SourceSearchMeta`.
- `/api/status` row fields `requiresKey/configured/envVars/missingVars/gated` (statusapi.c:128,346). iOS decodes row `requiresKey: Bool?` and summary `requiresKey: Int?`. The summary emits a number (statusapi.c:734), so they match.
- `/api/sources/:id/detail` `registry.kind` and `sourceKind` match the iOS fields. `sourceKind` is decoded and never used.
- `health.credentials_required` is an array or null (sourceapi.c:455-475). Web and iOS read it as an array.
- `/api/intel/sources/:id/run` ({ingested,duration_ms}) is read by RunControl.jsx:23. I checked the 422 body (`error`, `detail`) and the 409/403 mapping.
- No mismatch found on these six. Not read: cases, alerts, entities, timeline, intel items detail (the other 4 of the 10).

## 4. Auth / CORS
- Web: access token only in a module variable (session.js:46-48). The refresh token lives in an httpOnly cookie. The legacy localStorage refresh key is read once to migrate, then deleted (session.js:24-27, :72-73). The cookie exchange sends `X-JO-Refresh: 1` with `credentials: 'include'` (session.js:196-201) and uses `/api/auth/login|signup|oauth|refresh|logout`, matching routes.c:40-44. No stray token store found (localStorage hits are UI prefs and a non-secret session hint).
- iOS: talks to Supabase directly and keeps both tokens in the Keychain (AuthSession.swift:207-208). It sends the bearer. It has no `/api/auth/*` caller, which is correct for a native client.
- CORS: server sends no header unless `JO_CORS_ORIGINS` is set (httpd.c:144-156, :2662). The web client is same-origin and works with the default. A separately hosted web origin needs `JO_CORS_ORIGINS` set to include it, plus the cookie rule in authcookie.c:46. Assumption only; I did not test it.
- `/api/search/stream/:id` is `RG_PUBLIC` with the request id as a capability (routes.c:34). Deliberate, per the comment.

## 5. Silent slicing in consumers (rule 2)
All of these state the count, except:
- F6 (low) Web Collector typeahead `.slice(0, 30)` (SourcesListPage.jsx:215) over `/api/collectors?q=` (about 640 collectors). It does not say "30 of N", and the comment on line 210 claims it reaches every collector. Narrowing by typing works, so the loss is recoverable but unstated.
- F7 (low) iOS case notes: `annotations(..., limit: 100)` per finding with no paging or count (CaseDetailView.swift:899-903). The 60-finding cap IS disclosed (line 918); the per-finding 100 is not.
- F8 (low) iOS BreachCorpusView.swift:381 `pool.prefix(25)` source suggestions, no "N of M". It is a suggestion menu.
- Sound: EntityGraph "Showing X of Y edges", StationPopup "Showing N of M alerts", IntelItemRow "+N tags", iOS MapTab overflow count, iOS Exposure "+N" chips. FollowPanel `activeRuns.slice(0,6)` sits under a header that states the total N.

## Summary
No missing routes in either direction. Top items: F1 (web cannot run `scheduled-pivot` rows and the server refuses the entity it forces), F3 (pods and probes unrunnable from both clients despite server support), F5 (no key-setting path from the web source page). The rest are low.
