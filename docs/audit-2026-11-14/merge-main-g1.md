# g1 report (in progress)
- cadence.h, cadence.c: union/redesign. ONE real-time exemption: policy field realtime_max_sec (ours, knob+env+db) with default CAD_DEFAULT_REALTIME_SEC=3599 (main's owner decision "under an hour"), plus transport category; pod via sched_is_pod (kind, not '_' prefix). cadence_exempt_reason/cadence_apply_for (theirs) kept as THE row-level rule; cadence_apply_row/mode_for_row (ours) kept; exempt rows are outside ALL policy incl. min/max (main). Dropped CAD_REALTIME_SEC=300 (theirs). JSON: realtime_max_sec, exempt_rows, exempt_runs_per_day, realtime_exempt_rows.
  needs elsewhere: test_cadence.c must assert default realtime_max_sec==3599, floor does NOT hold realtime rows; scheduler SCHED_RT_RESERVE test must use "declared <= realtime_max_sec" not cadence_is_realtime(<300).
- source_interval.c: theirs' cadence_apply_for/cadence_exempt_reason composition + basis "realtime"|"pod", ours' cadence_mode_for_row for non-exempt; jo_iso_now_s (ours).
- hostgate.h (ours: hostgate_peek_ready_ms), ratelimit.c (ours includes + joclock.h include added; ours comment), llm.c (ours; theirs' ctx cache block duplicated already-present code).
- llm_worker.c: ours (jo_env_*, no private env_long) but http_request_service() (theirs: LLM endpoint is an operator service, exempt from private-address floor). respcache.c: ours (rc_norm long-key fold) with jocore.h; joclock arrives via jocore.h.
- httpclient.h: union of non-conflicting; body ceiling = main's http_run_body_ceiling_set (ours' http_body_ceiling_set dropped; osint_dispatch.c already uses main's); http_request_service from theirs.
- httpclient.c: theirs for floor/egress-proxy prereq, http_request_service, tls_cause_name, HTTP/2->1.1 retry; ours' joenv include kept plus netdb; dropped ours' http_body_ceiling_set (main's http_run_body_ceiling_set; scheduler.c must use it). Compiles with no httpclient.c diagnostics.
- scheduler.c: ONE scheduler = ours (host-aware pop, due-time heap, deferred lists, cancel cap 900, degraded/disclosed status, JO_SCHED_DB_BUSY_MS, jo_env_*) + theirs ported in:
  * clock-step compensation (sched_clock_step/sched_steady_sec, auto-merged): applied each tick; added heap_rebuild() after the shift because every heap pair is keyed on next[] (without it nothing would fire after a step).
  * stride walk (sched_walk_stride/index): kept; used by boot ramp (ours already). The steady-state walk is gone: the due heap makes it moot (cost = rows that came due; host-aware pop spreads hosts).
  * real-time front-of-queue: main's reserve of last 64 queue slots + key -8 for a healthy row, ported into sched_tick (deferred pass stops at the reserve for non-front rows; heap pass uses need). Narrow class is a SEPARATE local rule sched_front_row() = declared <300 s, non-pod (main documents why: 64 slots cannot serve 3,168 exempt rows). Policy exemption is the single cadence_exempt_reason().
  * workers: default 96, clamp 1-256 (ours, 296 runs/min measurement comment kept). Main's 24 (and the owner's 40 mentioned in main's CLAUDE) rest on unbatched-sink readings; with the batched sink + writer gate (ours) the writer is no longer the limit, so 96 is safe. Dropped main's private env_long (jo_env_long used; JO_INGEST_BATCH read via jo_env_long).
  * body ceiling: main's http_run_body_ceiling_set + feed_last_json_status_reset + intel_sink_flush/intel_sink_failed after run (theirs), plus ours' http_credential_refusal_reset, disclosed/degraded logic, failed_pending.
  
## competing designs (summary)
1. Real-time exemption: see cadence entry. Default boundary = under an hour (main, owner decision) rather than ours 300; knob kept.
2. Scheduler: see above. 3. Body ceiling: main's name. 4. Floor/service: main's http_request_service + egress-proxy allowance in on_prereq; ours' strict/credential features untouched.

## needs elsewhere
- tests/unit/test_cadence.c (UU): default realtime_max_sec==3599; cadence_apply(60)==60 with a floor set (exempt rows are outside min/max); cadence_mode_for(60)=="realtime" under no global too; JSON has exempt_rows+realtime_exempt_rows; assert on 300 boundary must go ("300" now exempt; 3600 not).
- tests/unit/test_cadence.c line 64 uses cadence_is_realtime(10/299/300) — rewrite to the policy rule.
- test_sched_backoff.c (UU)/test_sched_pool.c: realtime reserve now keyed by sched_front_row (declared<300, non-pod) not cadence_is_realtime; cadence_exempt_reason pins 3,599/3,600 edge now = policy realtime_max_sec (3599) — pass; the "pod" reason uses sched_is_pod.
- intel.c/intel.h: BOTH sides' batched sink exist in the tree (intel_sink_flush defined at intel.c:1250 and :1381; failed/failed_pending/set_batch). scheduler.c calls intel_sink_set_batch(64), intel_sink_flush, intel_sink_failed, intel_sink_failed_pending, intel_sink_free, intel_sink_stored: intel group must provide ONE definition of each and declare intel_sink_free in intel.h (implicit-declaration warning at scheduler.c:1077).
- lib/jocore.h (UU): ws_last_oversize_dropped_bytes implicit decl warning from jo_ws_oversize_notice; jo_iso_now_s is what g1 files use (jo_iso_now_sec also exists).
- tools/gen_env_doc.py: must read JO_SCHED_WORKERS default from jo_env_long("JO_SCHED_WORKERS", 96, 1, 256) (main's reads env_long).
- main.c (`--schedule` printer) uses cadence_mode_for_row (kept) -> "realtime-exempt"; should also use cadence_exempt_reason for transport rows.
- osint_dispatch.c already uses http_run_body_ceiling_set (kept).

## unsure
- Whether transport rows declaring >=1h (static timetables) should be exempt: followed main's owner decision (exempt, run as declared).
- Dropping ours' "min/max still clamp real-time rows" (ENG-17) in favour of main's "outside the policy altogether": owner's wording supports it, but ours' test asserts the opposite.
- Did not compile-link; only per-file compile of cadence/source_interval/ratelimit/llm/llm_worker/respcache/httpclient/scheduler: g1 files have no diagnostics except intel_sink_free (header owned elsewhere) and jocore.h.

## marker counts: every g1 file at 0 (cadence.c cadence.h hostgate.h httpclient.c httpclient.h scheduler.c source_interval.c ratelimit.c llm.c llm_worker.c respcache.c).
