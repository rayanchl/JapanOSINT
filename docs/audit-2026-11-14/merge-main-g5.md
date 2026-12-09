# g5 report (running log)
- Makefile: union. Single tools-selftest target (main's TOOLS_SELFTEST loop + ours py_compile/test_audit_tools/audit_test_coverage); .PHONY keeps test-coverage-list; fuzz link line keeps lib/joenv.c; fuzz-smoke keeps ours (crashes dir + seed corpus). All CI targets from both ci.yml exist.
- main.c: --schedule basis = main's `exempt` reason + our cadence_mode_for_row. NOTE for cadence owner: main's cadence_exempt_reason() tests collector `_` prefix for "pod" (violates kind rule) - should use source_def_kind_of()==POD.
- fuzz_rss_atom.c: union of stubs (http_credential_refusal*, tls label/remedy, http_tls_cause_name).
- tools/source-floor.txt, registry-floor.txt: left main's 110255; MUST be re-recorded from the built binary (`make source-floor-record registry-floor-record`).
- tests: rss_atom_test (main's tests 6/7 kept), test_cadence (ours: 3600/60 asserts, valid under wider realtime rule), test_hostgate (union: peek_ready + general_floor both run), test_intel_sink_write (main's freeing variant), test_sched_backoff (ours pod w/ .kind + main's realtime/transport asserts)
- hpengine_test.c: main's tests 58+ kept (ours side empty); fixtures referenced all defined. pagewalk_test.c: union (our pw_walk_list/lw_* helpers + main's run_jl/run_gj/run_resume helpers; both test series, sections [4]-[13]). NEEDS ELSEWHERE: pagewalk_test calls main's pw_walk_max_resume(), jsonlist_emit_paged(sink,...,9 args), geojson_emit_paged; lib/pagewalk must keep pw_walk_max_resume alongside pw_walk_list; test block may need compile check once lib is merged.
- test_unified.c: ONE file, both tests: ours' full suite + main's refusal-disclosure test as test_refusal_disclosed() (helpers kept, called from our main); our unified_capture calls now pass the new 4th arg (NULL). Could not compile (core/httpclient.h still conflicted, other group).
- audit_batch_emit.py: union (jo_registry import + main's jo_ulimit). audit_batch_pagination.py / audit_batch_reachable.py: ours (manifest.iter_rows/iter_lines, both exist in manifest.py; same behaviour as main's inline copy). audit_cycle_health.py: ours (jo_registry.warm_template; main's local copy dropped; main's ctable-based cycling_ids kept, stale ROW regex removed).
- gen_collectors_def.py: union (main's batch-69 labels + our row-level GIS/body-type derived groups). gen_hp_batch.py: union (AUTO state + require_keys in STR_OPTS). NOTE: main's hp3b69_* beats may need ours per-row collector classification (split_beats_by_theme) - not done here.
- probe_hp_batch.py: took main's (probe delegates to tools/jo_http.py: DEFAULT_UA, HOST_AGENTS, PACER, request()). NEEDS ELSEWHERE (jo_http.py is group d's, I may not edit): port OUR guarantee that SEC is a credential: in jo_http.load_host_agents() replace the `SEC_CONTACT_UA`-only override with our `_sec_contact_ua(template)` logic (SEC_CONTACT or SEC_CONTACT_UA, validity: <=256 chars, no control chars, contains an `@` address; bare address fills %CONTACT% in the HA_SEC template; unset/invalid -> agent None), and in jo_http.engine_headers/request raise RuntimeError("needs SEC_CONTACT: no request is sent to SEC without a configured contact address") when a listed host's agent is None. Source of truth: `git show HEAD:native/tools/probe_hp_batch.py` (_sec_contact_ua, _host_agents, fetch).
- gen_env_doc.py: ours (ranges, jo_env_* readers) + main's jo_getenv and the old env_int/env_long/... helper spellings (default only), so it recognises BOTH APIs per g2.md (joenv.c holds both). docs/ENVIRONMENT.md must be regenerated after merge (`python3 native/tools/gen_env_doc.py`); --check currently says stale (expected).

## competing designs
- Fusion test (test_unified.c): two different tests of one file; kept both in one file rather than choose.
- probe/jo_http: main's refactor (shared jo_http.py) is the better design (one request path for all tools); our SEC-credential guarantee must be ported into jo_http.py (group d) - see above.
- manifest readers: both sides moved to manifest.iter_lines; ours' iter_rows wrapper (manifest.py) is equivalent; kept.
- cadence tests: our wider realtime rule (<1h exempt) vs main's <300 s queue rule: both exist in merged CLAUDE.md; test_cadence kept ours' 3600-based asserts.

## needs elsewhere
- cadence.c: cadence_exempt_reason() must classify a pod via source_def_kind_of()==SOURCE_KIND_POD, not collector `_` prefix (test_sched_backoff asserts our pod has .kind=POD and expects "pod").
- lib/pagewalk: keep pw_walk_max_resume + jsonlist/geojson_emit_paged signatures used by pagewalk_test.c alongside pw_walk_list.
- jo_http.py SEC credential port (above). docs/ENVIRONMENT.md regeneration. Floors re-record.
- test_unified/test_hostgate/test_cadence need compiled check once core/httpclient.h etc. are unconflicted.

## unsure
- hpengine_test.c: took main's block 58+ wholesale; did not verify no duplicate test numbers with ours (ours side was empty at the hunk). 
- gen_collectors_def.py: main's hp3b69 beats got main's labels; our per-row-collector derivation untested for them.
