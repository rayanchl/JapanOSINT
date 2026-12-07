# Re-audit r5: issues 65-127 (second half) on merged tree 39ffc335

Verdicts: SF = STILL_FIXED, CV = CANNOT_VERIFY, P = PARTIAL (not a merge regression). No row is REGRESSED.
All paths under /home/user/JapanOSINT.

| # | id | verdict | evidence |
|---|----|---------|----------|
| 65 | IOS-12 | SF | ios/JapanOsintApp/Dashboard/SourceDashboardTab.swift:62 kindFilter, :356 `q.kind`, :442-474 facetItems/facets from registry |
| 66 | IOS-13 | SF | Dashboard/SourceDetailView.swift:97 noticesSection, :375 notices count, :604 `api.sourceSettings(id)` |
| 67 | IOS-14 | SF | API.swift:40-58 `waitsForConnectivity = false` |
| 68 | IOS-15 | SF | Intel/IntelSourceItemsView.swift:113 `.task(id: searchText)` + 250 ms sleep |
| 69 | IOS-16 | SF | Console/BreachCorpusView.swift:482-492 `statusSummary()` / `statusWindow(limit:)`; ApiKeys view filters locally, no status dump seen |
| 70 | IOS-17 | SF (status: needs Xcode) | ios/Unbuilt/README.md; pbxproj has 0 Widget/Share refs; code under ios/Unbuilt |
| 71 | IOS-18 | SF | API.swift:943-947 `API.mayCarryCredentials(url)` guard on the SSE request |
| 72 | IOS-19 | SF | BuildConfig.swift:30-40 release returns "" |
| 73 | IOS-20 | SF | SimilarityThresholdsView.swift:49 says measured 2026-10-23; OnboardingFlow.swift:637-645 showcase ids filtered by /api/layers (line ~645) |
| 74 | IOS-21 | SF | Auth/OAuth.swift:163-166 `if let scene = scenes.first ... return ASPresentationAnchor()`; AlertEventsView.swift:61 discloses "latest 200"; SourcePipelineView.swift:190 "latest 12 of N"; CasePickerSheet.swift:306 `moreCasesExist` |
| 75 | OPS-01 | P | CLAUDE.md is 36,638 B (was 324 KB). Fix target was under 10 KB. Branch side was 36,244 B before merge; main's side was 475,008 B, so the merge kept the branch file (+~400 B). Still about 3.6x the stated target. Not a regression, but the target was not met |
| 76 | OPS-02 | SF | native/Makefile:87-95 HARDEN_CFLAGS (-fstack-protector-strong -fPIE, FORTIFY, -pie, relro/now); :124,133,141 vendored objects use HARDEN_CFLAGS |
| 77 | OPS-03 | SF | /LICENSE (proprietary), native/third_party/README.md (versions, Mongoose GPLv2-or-commercial flagged), sqlite-vec LICENSE files |
| 78 | OPS-04 | SF | core/host_agents.def:~50-55 HA_SEC is a `%CONTACT%` template; `git grep` of the address finds only docs/detail-hop-scan-2026-11-14.tsv:179 (one evidence file, no code). Matches CLAUDE.md branch rule |
| 79 | OPS-05 | SF | core/db.c:612-654 JO_SCHEMA_VERSION + user_version, refuses newer file; :845 stamps; Dockerfile, deploy/japanosint.service, native/tools/db-backup.py exist. No ordered migrations (version is 1) |
| 80 | OPS-06 | SF | native/tools/gen_env_doc.py, lint_env_readers.py; docs/ENVIRONMENT.md (483 lines); ci.yml:206 checks it; Makefile:414 env-doc-check |
| 81 | OPS-07 | SF | ci.yml:203-204 tools/audit_test_coverage.py (+ make test-coverage-list in the merge commit) |
| 82 | OPS-07b | SF | native/tests/fuzz/{fuzz_csv,fuzz_htmlparse,fuzz_rss_atom,fuzz_xlsx,fuzz_zipread}.c; ci.yml:618-632 fuzz-smoke job |
| 83 | OPS-08 | SF | ci.yml:196 `python3 -W error -m py_compile tools/*.py`; :512 ESLint step; client/eslint.config.js |
| 84 | OPS-09 | SF | ci.yml:277-285 still continue-on-error but now writes ::warning and GITHUB_STEP_SUMMARY (the "triage or delete" alternative was not taken; the fix as recorded is the surfaced one) |
| 85 | OPS-10 | P | `git ls-files | grep __pycache__` = 0 (cache untracked). But native/tests/contract/_api_sources.json (5.9 MB), _api_sources.node.json (6.0 MB), _api_status.node.json (2.7 MB) are still tracked, unchanged since 8e2346f0 (main). The "generate fixtures" half of the fix was not done. Low |
| 86 | OPS-11 | CV | by-decision row; docs is 163 MB / 846 tracked files now, up from 143 MB. Growth is main's evidence files. Not a code check |
| 87 | OPS-12 | SF | ci.yml:94-115, 448-464, 597-605 ccache for build, TSan, ASan jobs (the -O1 tables half not checked) |
| 88 | OPS-13 | P | 17 audit-named tools remain in native/tools; no consolidated CLI seen; low, unchanged by merge |
| 89 | OPS-14 | SF | core/httpd.c:3262-3270 `/api/metrics` -> metricsapi_render |
| 90 | OPS-15 | SF | native/third_party/README.md table with versions |
| 91 | DOC-01 | SF | CLAUDE.md:8 "Registered source count: 111,255 ... measured 2026-12-02"; native/tools/registry-floor.txt and source-floor.txt both 111255 (HEAD commit) |
| 92 | DOC-02 | SF | client/src/components/console/ThresholdsTab area line 99 (admin console) says "Measured ... 2026-10-23"; ios SimilarityThresholdsView.swift:49 same |
| 93 | ARC-01 | SF | lib/ws.c:4-5,94-129 hostgate_url_check, http_easy_harden, http_ua_override, hostgate_acquire; lib/jsonstream.c:6,222-250 same policy |
| 94 | ARC-02 | SF | core/intel.c:19 includes lib/seenset.h, :96 `seen_hset seen`, :150 helper |
| 95 | ARC-03 | SF | collectors/pod/geojson_file.c:9-33 behind `#ifdef JO_TEST_PODS`; CLAUDE.md count line confirms (main reads +1) |
| 96 | ARC-04 | SF | core/osint_dispatch.c:427-430, 501 "hand-written pivots first, then registry order" |
| 97 | LIB-01 | SF | lib/xlsx.c:341-353 max_bytes() (JO_XLSX_MAX_BYTES), pass-1 est_bytes at :393-445, applied at :634 |
| 98 | LIB-02 | SF | lib/htmlparse.c:448-480 ht_scan_tables single pass with stack. (Pass 1 at :529 still calls ht_table_end for a nested table inside a chosen one; that is the pre-existing bounded fold, not the candidate loop) |
| 99 | LIB-03 | SF | lib/hpengine.c:5972-5990 pw_resolve_url + pw_same_host, key stripped; :5462-5463,5483 xhost uses xhost_hdrs/no body; :1333,1591-1600 detail hop uses no_cred_hdrs cross-host; lib/pagewalk.c:864-874 shared rule |
| 100 | LIB-04 | SF | lib/csv.c:651-666, 717+ CP932 in both entry points; rss_atom.c:439 and feedlib.c:118,200 call csv_decode_sjis; only iconv_open("UTF-8","SHIFT_JIS") left is csv.c:666 fallback if CP932 unknown |
| 101 | LIB-05 | SF | lib/rss_atom.c:38-118 unprefixed first, prefixed second, self-closing only as last resort |
| 102 | LIB-06 | SF | lib/csv.c:255-300 open-addressing name table, `.1/.2` suffixes |
| 103 | LIB-07 | SF | lib/xlsx.c:201-219 rPh searched once |
| 104 | LIB-08 | SF | lib/jsonbig.h (jo_json_quote_bigints); hpengine.c:22, parse at :1611 and :2621 via jo_json_parse; jsonlist.c:22 |
| 105 | LIB-09 | SF | lib/utf8.h:27-50 rejects overlong, surrogates, >0x10FFFF |
| 106 | LIB-10 | SF | lib/keyqual.c:54-72 counts by binary search / stored |
| 107 | LIB-11 | SF | port_scanner.c:43-66, email_validator.c:117-122, ssl_analyzer.c:105-136 one getaddrinfo, hostgate_addr_check per address, connect to that sockaddr |
| 108 | LIB-12 | SF | email_validator.c:232-256 url_encode; :150-170 reads to final reply line |
| 109 | LIB-13 | SF | hpengine.c:984-988 and :2948 range-checked before cast |
| 110 | LIB-14 | SF | htmlparse.c:358-372 out-of-range -> U+FFFD |
| 111 | LIB-15 | SF | rss_atom.c:564,666,673-676 `items_skipped` notice via jo_shape_notice |
| 112 | LIB-16 | SF | zipread.c:43 ceiling, :115-153 ZIP64 EOCD, declared count; hpengine.c:5704-5711 unreached members disclosed |
| 113 | LIB-17 | SF | lib/datetok.c:78-90 signed suffix required |
| 114 | LIB-18 | SF | lib/ws.c:16-21,47 JO_WS_MAX_MSG_BYTES bound; :94-129 hostgate and agent policy |
| 115 | LIB-19 | SF | hpengine.c:3440-3465 per-name counter index |
| 116 | LIB-20 | SF | academic_world.c:25-74 aw_join, no cap |
| 117 | ENG-17 | SF | core/cadence.c:133-146 is_realtime exempt in apply_row; :168-176 cadence_exempt_reason (pod, transport, <= realtime_max_sec); scheduler.c:1258-1265 SCHED_RT_RESERVE |
| 118 | ENG-18 | SF | core/scheduler.c:2198 `jo_env_long("JO_SCHED_WORKERS", 96, 1, 256)` (branch value; CLAUDE.md conflict note says branch value stands) |
| 119 | ENG-19 | SF | core/hostgate.c:332-347 hostgate_cancelled, sliced waits; httpclient.c:1069-1070; hpengine.c:5457-5459 sliced page_delay |
| 120 | ENG-20 | SF | core/dbexplorerapi.c:183-202 cron strings removed, next_run null |
| 121 | ARC-05 | P | lib/jocore.h:552-597 helpers exist (jo_iso_now, _s, _ms0). Still private strftime copies: core/camera_refframe.c:268, source_category.c:305, pipeline.c:1072, semsearchapi.c:819, storyapi.c:98, fewshot.c:141 (".000Z" form = jo_iso_now_ms0); sourceapi.c:42 takes a time_t. Same on both parents (main=1,branch=1 per file), so not merge damage. Private mono_ms: loopdl.c:12, hostgate.c:219 (adds skew), llm.c:180 (sec) |
| 122 | OPS-16 | SF | tests/unit/test_source_interval.c:125-137 single db_close |
| 123 | SRC-01 | SF | bird_flu_outbreaks.c:153,272 return -1; phone_scam_hotspots.c:109-118,202; real_estate.c:216-219 return -1 with disclosure comment |
| 124 | SRC-02 | SF | collectors/feed/generated/hp17_kr_courts_1.c:37 `.key_env = "LAW_GO_KR_OC"`; hpengine.c:5010,6452 jo_needs_credential gate |
| 125 | SRC-03 | CV | status 4 (deliberately unchanged); no code claim |
| 126 | SRC-04 | CV | live-measurement note against sweep.tsv; nothing in code to check |
| 127 | SRC-05 | CV | measurement note; code side (resume, page_resume) not re-verified here |

## REGRESSED
None found. Main's side did not overwrite or bypass any fix in this half.

## Structural checks (no second copy came back)
- One SJIS decoder: only csv.c calls iconv for Shift_JIS; no collector copy.
- One cross-host rule: pw_same_host in pagewalk.c, used by hpengine for next link and detail hop.
- One transport policy for ws/jsonstream: both go through hostgate and httpclient helpers.
- One cadence exemption: cadence_exempt_reason by kind, not `_` prefix (sched_is_pod = source_def_is_internal).
- One env doc/lint: gen_env_doc.py and lint_env_readers.py present.

## Residual items (not regressions; for the owner)
1. OPS-01: CLAUDE.md 36.6 KB vs the under-10 KB target.
2. OPS-10: three 2.7-6 MB contract fixtures still tracked.
3. ARC-05: six private strftime ISO copies in core/ and three mono-ms copies remain.
4. OPS-13: audit tool consolidation not done.
