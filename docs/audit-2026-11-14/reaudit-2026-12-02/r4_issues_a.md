# Re-audit r4 (issues, first half: rows 1-64) on the merged tree

Method: read each row's `where`/`fix`, opened the file in /home/user/JapanOSINT as it stands (HEAD 39ffc335), quoted the line. Read-only. Paths: native/ for C, client/src/ for web, ios/JapanOsintApp/ for iOS.
Result: 64 rows, 0 REGRESSED, 0 CANNOT_VERIFY. 63 STILL_FIXED, 1 STILL_FIXED by a different remedy than the audit proposed (IOS-06). Several fixes MOVED into new helpers/files but the fix is present; noted.

| # | ID | Verdict | Evidence |
|---|----|---------|----------|
| 1 | ENG-01 | STILL_FIXED (MOVED) | core/scheduler.c:1641-1643 `q_push` returns -1 and counts `L->dropped`; sched_tick (≈2128-2132) on -1 calls `defer_add(...)` "stays due", plan not advanced. Deferral lists + `SCHED_RT_RESERVE` replace the old drop. (Did not verify the "report in /api/status" clause.) |
| 2 | ENG-02 | STILL_FIXED | core/cadence.c:176-178 `cadence_apply_for` returns base when `cadence_exempt_reason(d)`; :164-170 exempts `sched_is_pod(d)` (kind-based, scheduler.c:304-305). Main's realtime exemption is merged into the same function, one rule. |
| 3 | ENG-03 | STILL_FIXED | collectors/pod/collector_repair.c:502 and 728 `prompt_fence_untrusted(...)` for sample and bundle; :848 `cross_host = !hostgate_same_host(old,new)`, :885-892 cross-host needs operator approval. |
| 4 | ENG-04 | STILL_FIXED | core/alert_deliver.c:172 `hostgate_url_check_strict(url)` at delivery; :183 `http_request_strict(... )`; core/alertsapi.c:418 strict check at save. |
| 5 | ENG-05 | STILL_FIXED | core/httpclient.c:356 `header_is_credential`, :1144-1208 manual redirect loop strips credential headers on host change ("dropped %d auth header(s)"). |
| 6 | ENG-06 | STILL_FIXED | core/scheduler.c:925-926 `http_reset_last_error()` at run start (comment names the stale-thread-local problem). |
| 7 | ENG-07 | STILL_FIXED | core/scheduler.c:1052-1065 `disclosed` flag, `disc_why`; :1152 `data_records = ... - (disclosed ? 1 : 0)`. |
| 8 | ENG-08 | STILL_FIXED | core/llm.c:176-245 per-base-URL slot table, `LLM_CTX_RETRY_SEC 60` retry on unknown, `/props` request outside the mutex. |
| 9 | ENG-09 | STILL_FIXED | core/intel.c:204 `TR_STALE_SET` inside the ON CONFLICT update (clears translation on change); no second upsert copy found. |
| 10 | ENG-10 | STILL_FIXED | core/scheduler.c:936 `ctx.body_ceiling = source_settings_int(...)`, :955 `http_run_body_ceiling_set(...)` around the run, :967 restored. Applies to every engine. Main's "no default body ceiling" does not bypass it. |
| 11 | ENG-11 | STILL_FIXED | core/scheduler.c:427 `SCHED_RESUME_MAX 8192`; :453 disclosed drop with byte count. |
| 12 | ENG-12 | STILL_FIXED | core/scheduler.c:1625-1631 next due recomputed after state refresh (`sched_next_due(st,...)` → `plan_set`). |
| 13 | ENG-13 | STILL_FIXED | core/source_interval.c:46-56 `g_reload_mu` serialises reload; comment states the stale-cache race. |
| 14 | ENG-14 | STILL_FIXED | core/catrust.c:65 warns "does not resolve ... no extra intermediates loaded"; :117 logs count loaded. |
| 15 | ENG-15 | STILL_FIXED | core/hostgate.c:545-546 CGNAT 100.64/10 and 192.0.0/24; :557-568 v4-mapped, NAT64 64:ff9b::/96, 6to4 2002::/16. |
| 16 | ENG-16 | STILL_FIXED | core/alertsapi.c:93-98 `err()` builds a fresh cJSON string per call; `validate_rule` takes caller buffers (:283-285 nbuf/ebuf). No static return buffers. |
| 17 | API-01 | STILL_FIXED | core/casesapi.c:376-391 `breach_ref` takes no client snapshot, operator-only, `intelapi_item_by_uid_tenant(db, ref_id, t->tenant_id)`; core/intelapi.c:145-148 reroute inside tenant lookup. |
| 18 | API-02 | STILL_FIXED | core/httpd.c:2287-2300 `data_allow_run` calls `collector_run_gate`+`run_begin` (single-flight); :588-596 gate rejects personal workspace (`tenant_is_personal`); :5926-5934 pods answered 403 on GET /api/data/<id>. |
| 19 | API-03 | STILL_FIXED | core/alert_deliver.c:183 strict, no redirects; :195-200 stores status only (`"http_%ld"`), no response bytes. |
| 20 | API-04 | STILL_FIXED | core/tenantapi.c:248-276 matches on the token's own email claim, records verified emails (`user_verified_emails`), claims invites only when `auth_email_verified()`. |
| 21 | API-05 | STILL_FIXED | core/tenantapi.c:765-777 existing-user add joins `user_verified_emails`; otherwise queued. |
| 22 | API-06 | STILL_FIXED | core/tenantapi.c:635-640, 862-872, 907-909 owner-only owner changes, last-owner guards. |
| 23 | API-07 | STILL_FIXED | core/httpd.c:1941-1960 `layer_geojson_route`, transit route via `sem_spawn`; :1996 docmeta/commit off-loop; :3658 `sem_spawn`. |
| 24 | API-08 | STILL_FIXED | core/httpd.c:1055-1105 per-user worker cap (`JO_HTTP_USER_WORKERS` default 4, 429 not 503); :359-361 `if (!op) a->refresh = 0`. |
| 25 | API-09 | STILL_FIXED | core/exportapi.c:643-658 `csv_formula_start`, prefix only on TEXT cells. |
| 26 | API-10 | STILL_FIXED | core/keysapi.c:46-68 open 0600 + fchmod + fsync with checked results. |
| 27 | API-11 | STILL_FIXED | core/keysapi.c:798-804 `bg_last_step` replay guard; core/ratelimit.c:144-193 trusted-proxy client-IP resolution. (Global ceiling not separately checked.) |
| 28 | API-12 | STILL_FIXED | core/httpd.c:5819-5840 POST-only + `collector_run_gate`. |
| 29 | API-13 | STILL_FIXED | core/tenantapi.c:377-383 returns TENANT_NOT_MEMBER; httpd.c:3-uses map to 403 (e.g. :596-600). |
| 30 | API-14 | STILL_FIXED | core/uploadapi.c:473,543 `UP_MAX_OPEN_PER_TENANT 64`; core/searchapi.c:126,141 16 KiB query cap; core/alertsapi.c:506 rule limit 409. |
| 31 | API-15 | STILL_FIXED | core/auth.c:579-591 with `g_aud` set, missing aud is a mismatch (reject). |
| 32 | API-16 | STILL_FIXED | core/media.c:2085 `http_request_strict(...)`. |
| 33 | API-17 | STILL_FIXED | core/cameraproxy.c:194 camera record_type restriction, :316-317 refuses image/svg. |
| 34 | WEB-01 | STILL_FIXED (MOVED) | client components/sources/RunControl.jsx:24,65-67 entity input + refuses empty entity; used by SourceDetailPage.jsx:376 and SourcesListPage.jsx:148; server core/httpd.c:3755-3760 422 needs_entity; test pivotRun.test.jsx:42. |
| 35 | WEB-02 | STILL_FIXED | SourcesListPage.jsx:177 `auth?.isPlatformAdmin === true`; AuthContext.jsx:45,237 exports isPlatformAdmin. |
| 36 | WEB-03 | STILL_FIXED | IntelPage.jsx:38 uses /api/sources/search; IntelSourceItemsPage.jsx:19 `/detail`; TimelinePage.jsx:168 typeahead on search; SourcesPanel.jsx:414 `/api/status?summary=1`, :422 search; ApiKeysPage.jsx:59,227 search. |
| 37 | WEB-04 | STILL_FIXED | SourceDetailPage.jsx:294 `usePagedList('/api/sources/:id/logs', pageSize 50)`. |
| 38 | WEB-05 | STILL_FIXED | console/SettingsPage.jsx:~218-225 per-row `/api/sources/:id`, comment states old whole-registry download removed. |
| 39 | WEB-06 | STILL_FIXED | RunControl.jsx:18-20,58 `useCanRun` read-only note; SourcesPanel.jsx:146; SettingsPage.jsx:50-51 admin-gated sections. |
| 40 | WEB-07 | STILL_FIXED | SourcesListPage.jsx:62-68,105-120 semantic finder over /api/sources/semantic. |
| 41 | WEB-08 | STILL_FIXED | SourcesListPage.jsx:172,212-214 Typeahead on `/api/collectors?q=`. |
| 42 | WEB-09 | STILL_FIXED | SourceDetailPage.jsx:305-311 `MapLayerNote`, :474-475 resolved layer + geocoded of item_count. |
| 43 | WEB-10 | STILL_FIXED | useMapLayers.js:94-102 `records_available`, :447 "showing N of M". |
| 44 | WEB-11 | STILL_FIXED (by allow-list test) | hooks/__tests__/layerDefinitionsAllowList.test.js freezes client-only definitions; useMapLayers.js:215 prefers /api/layers/:id/geojson. Fallback intentionally kept. |
| 45 | WEB-12 | STILL_FIXED | useCollectorFollowStream.js:99 comment: no history seed; grep finds no call to /api/follow/recent. |
| 46 | WEB-13 | STILL_FIXED | auth/session.js:12,24 refresh token not stored (httpOnly cookie, core/httpd.c:2645 /api/auth cookie exchange); legacy copy migrated then deleted (:72-74). |
| 47 | WEB-14 | STILL_FIXED | auth/session.js:338-349 401 with no session hint fires `deathListeners`. |
| 48 | WEB-15 | STILL_FIXED | hooks/useLayerCatalog.js:13-14 key includes tenant id, :11 wiped on sign-out. |
| 49 | WEB-16 | STILL_FIXED | components/collectors/CollectorDetailPage.jsx:19,37 `SourceRow`/`SourceTable` at module scope. |
| 50 | WEB-17 | STILL_FIXED (weak) | 15 `aria-label`/`scope="col"` hits under components/sources+collectors (e.g. SourcesListPage.jsx:204 aria-hidden). Audit gave no checkable bar; present, not exhaustively verified. |
| 51 | WEB-18 | STILL_FIXED | App.jsx:20-21 `lazy(() => import('./components/map/MapPage'))`. |
| 52 | WEB-19 | STILL_FIXED | hooks/useApi.js:49-53 and hooks/useDataSources.js:41-45 skip polling when `document.hidden`. |
| 53 | WEB-20 | STILL_FIXED | components/sources/__tests__/pivotRun.test.jsx (Run now, cadence gate, entity), sourcePages.test.jsx. |
| 54 | IOS-01 | STILL_FIXED (not built in Xcode) | Dashboard/SourceDashboardTab.swift:11-13 `/api/status?summary=1`, `/api/collectors`, `/api/sources/search` 50 at a time. |
| 55 | IOS-02 | STILL_FIXED (not built) | SourceDashboardTab.swift:423-424,891 `LazyVStack`, chart over buckets (:320-326) not per source. (SourceScheduleSettingsView O(n²) not re-read.) |
| 56 | IOS-03 | STILL_FIXED (not built) | Intel/IntelTab.swift:116-144,226-262 paged catalogue with `page?.has_more`, only on-screen rows cached. |
| 57 | IOS-04 | STILL_FIXED (not built) | IntelTab.swift:7 "deliberately NO run all"; SourceDashboardTab.swift:678-703 per-collector run capped `runAllMax = 12`, pivots skipped and counted. |
| 58 | IOS-05 | STILL_FIXED (not built) | Dashboard/SourceDetailView.swift:39,288-302 entity field, Run disabled until entity typed. |
| 59 | IOS-06 | STILL_FIXED, different remedy | API.swift:32 `runTimeout = 30*60`, :56-57,136 longRunning sessions. Not a polled job as the audit proposed, but runs no longer die at 120 s. |
| 60 | IOS-07 | STILL_FIXED (not built) | Auth/PlatformAdmin.swift:3-12 server decides (`probeOperatorIfNeeded`), no hardcoded address. |
| 61 | IOS-08 | STILL_FIXED (not built) | Map/MapTab.swift:790-806 shows "N of M loaded", :1033,1071 reads `records_available`, :1058,1109 pages `_meta.next_offset`. |
| 62 | IOS-09 | STILL_FIXED (not built) | No restart-server call remains: grep of ios/ for restart finds only comments/unrelated. |
| 63 | IOS-10 | STILL_FIXED (not built) | API.swift:417-440 `API.pathEscape(uid)` in similar/item/entities/reveal. |
| 64 | IOS-11 | STILL_FIXED (not built) | Models.swift:766-779 `collector-*-notice` plus `collector-fetch-failure`/`-error` classed as notices. |

## REGRESSED
None. Second-copy checks (structural choices):
- One run gate: `collector_run_gate` (httpd.c:567) is used by /run (:3773), GET /api/data (:2290) and cameras/trigger (:5836). The fan-out thread at httpd.c:712 calls `scheduler_run_source` only after the trigger gate. No second gate or ungated run route seen.
- One cadence rule: `cadence_exempt_reason` (cadence.c:164) carries both this branch's pod exemption and main's realtime exemption; no parallel policy function.
- One upsert (intel.c:190) with `TR_STALE_SET`; one webhook delivery path (alert_deliver.c) strict; one `http_request` redirect loop.
- One reachable-by-merge risk worth a look elsewhere (outside this scope): direct `getenv()` of credentials remains in core/auth.c:28,469, authcookie.c:179, httpclient.c:952 (OPENALEX_API_KEY), keysapi.c:179. CLAUDE.md already records the joenv CONFLICT; not an ENG/API/WEB/IOS row 1-64, so not counted.

## Not verified (honest gaps)
ENG-01 "report dropped in /api/status", ENG-06 "print only when hosts>0", API-11 global ceiling, WEB-17 completeness, SourceScheduleSettingsView dictionary lookup (IOS-02). iOS rows are source-read only; nothing builds here.
