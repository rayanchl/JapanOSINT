# g2 report (in progress)

## API DECISIONS (settled; other groups depend on these)

### lib/joenv.c  (AA -> union in ONE file; lib/joenv.h stays OURS, unconflicted)
Typed reader (ours, declared in lib/joenv.h):
  long long jo_env_ll(const char*,long long def,long long min,long long max);
  long long jo_env_ll_strict(...same...);
  long jo_env_long(const char*,long def,long min,long max);  jo_env_long_strict(same)
  int jo_env_int(const char*,int def,int min,int max);       jo_env_int_strict(same)
  double jo_env_double(const char*,double def,double min,double max); jo_env_double_strict(same)
  int jo_env_bool(const char*,int def);
  const char *jo_env_str(const char*,const char *def);
Credential resolver (main's, declared in native/source.h, already merged there):
  const char *jo_getenv(const char *name);
  typedef const char *(*jo_env_resolver_fn)(void *ctx,const char *name);
  void jo_env_resolver_set(jo_env_resolver_fn fn, void *ctx);
Both APIs live in lib/joenv.c (they were unrelated; same filename only). Nothing dropped.
NOTE: lint_env_readers.py may flag the getenv() in jo_getenv/joenv.c; whitelist joenv.c if so (other group).

### lib/jocore.h + lib/joclock.h (one clock header = main's lib/joclock.h, included by jocore.h)
joclock.h: static inline long long jo_mono_ms(void); long long jo_wall_ms(void).
jocore.h keeps: jo_iso_fmt(time_t,int ms,char*,size_t), jo_iso_now_ms(char*,size_t), jo_iso_now_sec, jo_iso_now (alias of _ms),
 OURS added kept: jo_iso_now_s (==_sec shape), jo_iso_now_ms0 ("...SS.000Z"), jo_sql_now ("YYYY-MM-DD HH:MM:SS"), jo_fmt_utc_ helper.
OURS' private jo_mono_ms in jocore.h DELETED (joclock.h provides it, same signature). Callers of either side compile.

## per-file log
core/breach_adapter.c union (ours jo_iso_now_s) ; camera_feed.c theirs comment ; camera_store.c ours calls (jo_iso_now) ;
entity_vec.c ours (jo_iso_now_ms0) ; story.c ours (jo_env_int_strict, jo_mono_ms via jocore) ; content_change.c ours (jo_iso_now_s; main's now_utc_sql helper dropped, jo_sql_now used) ;
camera_stills.c / image_vec.c / service_vec.c / isochrone.c ours (joenv.h/jocore.h includes; main's private env_long dropped) ;
ffmpeg.c theirs: ffmpeg_extract_series removed (main removed it, ffmpeg.h already merged w/o decl).
lib/jocore.h, lib/joenv.c done.
lib/csv.c theirs (CP932 + SHIFT_JIS fallback superset); lib/xlsx.c ours (jo_env_ll_strict); lib/mlit_ksj.c union: main's rc=-1 comment + our read_ok so a fully-filtered answered collection stays an honest 0
lib/ws.c, ws.h ours (ws_asm reassembly + dropped_bytes/ceiling API) + main's joclock.h include (jo_wall_ms)
lib/ws.c: duplicates from auto-merge removed
lib/geojson.c ours (pw_walk_list single paging core; main's private walker dropped, see competing designs)
lib/pagewalk.c UNION (compiles clean standalone): ours' pw_* core kept (fingerprints, pw_walk_list, pw_notice_emit, pw_next_link, pw_resolve_url, pw_cut_reason/pw_cut_remedy/pw_failed_page_reason, pw_page_ceiling).
 Main's API ADDED and served by it: jo_declared_total(doc,page_records,basis,cap) is now THE total reader (main's key list incl. resultSetSize/PagingInfo.Total/page_metadata.*/numberOfRecords/RecordCount/summary.hits; bare `count` only if > page_records, or always with JO_TOTAL_TRUST_BARE_COUNT); pw_declared_total(doc,flags) = wrapper (PW_TOT_COUNT => TRUST_BARE_COUNT). Ours' private PW_TOTAL_KEYS table DELETED (every key is in jo_declared_total).
 jo_next_link(doc,base)=pw_next_link ; jo_resolve_link(base,href)=pw_resolve_url(base,href,0) (wrappers). pw_cut_describe + jo_page_ceiling_describe (main's, status-specific remedies) kept verbatim; ours' pw_cut_reason etc. kept too (different signatures, both declared in the merged pagewalk.h).
 pw_walk_max_resume tail: main's version (jo_declared_total with page records, jo_next_link(doc,cur), !resumed more_known, jo_page_ceiling_describe/pw_cut_describe) + ours' pw_notice_emit.
lib/jsonlist.c ours in all 3 hunks (walk = pw_walk_list; main's private walker/PAGERS/next_link/declared_total dropped); main's conflict-free additions kept (literal-dotted-key fallbacks in find_array/columnar_parent/jsonlist_node). PORTED INTO pagewalk.c: PW_PAGERS += perpage/page, take/skip (JSON+DECL+HP), queryParameters.take/skip, parameters.take/skip; PNUM page-number advance in pw_next_page (page,p,pageNumber,pagina,pageNum); pw_walk_list uses jo_declared_total with basis and emits records_available_key on the notice. jsonlist public names unchanged: jsonlist_declared_total, jsonlist_query_int/set, jsonlist_next_page, jsonlist_emit_paged, jsonlist_page_fp(s)/fps_has.
lib/hpengine.c UNION (compiles clean with -I. -Icollectors/sources): refusal vocabulary = MAIN's (hp_body_refusal_at, ratelimit/botwall/challenge/maintenance(2 routes)/ipblock, hp_unreadable_log, jo_title_says_maintenance). OURS' hp_classify_refusal_body/hp_body_is_html_doc DELETED; ours' pre-parse "HTML document where a feed was expected" check KEPT but rebuilt on hp_body_is_html + hp_body_refusal + hp_unreadable_log. Declared total = jo_declared_total with page records (main); XML total = pw_declared_total_xml (ours; main's hp_xml_declared_total dropped). Host/redirect/credential-strip = pw_host_of/pw_same_host/pw_strip_secret/pw_resolve_url (ours). Fetch-failure notice: main's body_parsed-only-on-2xx, ipblock/challenge/ratelimit/botwall/maintenance remedies+titles, PLUS ours' upstream error-document (err_doc/errline/upstream_error_code/_message) branch kept in outcome, remedy and title chains.
core/intel.h union: ours' flush/failed/failed_pending + main's intel_sink_rebind_tenant + intel_sink_set_batch(k,n) (kept; implemented over ours' batch)
core/intel.c REDESIGNED = OURS' batched sink as the ONE sink (pend/flush_buf, JO_SINK_BATCH/_MS/_BYTES, writer gate db_writer_enter/leave around the batch txn, simhash standing aside when db_writer_waiters()>0 and resetting changed rows' simhash to NULL for the backfill pod, wait/hold timing log, per-record fallback on batch failure, stored=DISTINCT-UID via seen_hset, COMMIT failure = failed emits via intel_sink_failed/_pending, no txn held across fetches). MAIN's batch (batch_cap/batch_flush/BATCH_MAX_AGE_MS 2000, plain BEGIN IMMEDIATE with no writer gate, simhash in a 2nd txn per batch) DROPPED: strictly weaker on the measured facts (no gate => refusals under 96 workers; simhash holds the writer). PORTED from main: (1) env-secret redaction wrapper: emit() = scrub(secrets cache, 60 s refresh) -> emit_raw() (ours' emit renamed emit_raw) + intel_secrets_reset(); (2) intel_sink_rebind_tenant (batch_max=1 like rebind); (3) intel_sink_set_batch(k,n) mapped onto ours (n<=1 => per-record exact answers; n>1 sets batch_max; flushes first). TR_STALE_SET/TR_TEXT_CHANGED were already in ours. jo_iso_now_ms/jo_mono_ms from jocore/joclock.
 Caller-visible names KEPT: intel_sink_make/_rebind/_rebind_tenant/_free/_stored/_stored_notices/_flush/_failed/_failed_pending/_set_batch, intel_secrets_reset, intel_item_is_notice, intel_fts_remirror. Nothing dropped.

## needs elsewhere
- core/scheduler.c (main's line ~906): `intel_sink_set_batch(&inner, JO_INGEST_BATCH default 64)` — drop it or keep: it now only overrides ours' default JO_SINK_BATCH=200; prefer dropping so one knob (JO_SINK_BATCH) rules.
- tools/lint_env_readers.py: joenv.c now also holds jo_getenv() (getenv by design) — whitelist if the lint flags it. docs/ENVIRONMENT.md generator unaffected.
- tests: main's tests/pagewalk_test.c, hpengine_test.c, unit/test_jsonlist_title.c call jo_declared_total/jo_next_link/pw_cut_describe/jo_page_ceiling_describe/JO_TOTAL_TRUST_BARE_COUNT (all provided); ours' tests call pw_declared_total/pw_next_link/pw_cut_reason (all provided). hpengine_test expectations on hp_classify_refusal_body wording ("the body is an HTML document, not a X feed ...") now go through hp_unreadable_log: line reads "unreadable body: the body is an HTML document, not a X feed — it is a RATE-LIMIT page ..." — check tests that grep the old text.
- core/hostgate.h must declare hostgate_release (ws.c uses it; saw implicit-declaration while compiling, header owned elsewhere/in conflict).
- core/image_vec.c needs -DJO_REPO_ROOT (Makefile provides); syntax-only gcc without it errors, expected.
- main's tests that assume main's batch (BATCH_MAX_AGE 2 s, "a failed COMMIT loses its whole batch", failed counted per whole batch) may need adjusting to ours' semantics (age 500 ms via JO_SINK_BATCH_MS, per-record retry after a failed batch commit).

## unsure
- jo_declared_total uses main's rule (bare `count` only when > page records) for pw_walk rows; pw_walk_list/jsonlist/geojson/hpengine paths opt into TRUST_BARE_COUNT (ours' behaviour). `meta.count` is now unconditional for pw_walk (main's rule), previously opt-in in ours.
- take/skip is now a JSON pager (ours treated `take` as a size yardstick only); rows with take= and no skip= will now advance `skip` after a full page.
- Not compiled with the full tree: only per-file -fsyntax-only (clean except header-owned issues above).

## marker check: every file in g2.txt at 0 (grep -c '^<<<<<<<\|^>>>>>>>\|^=======$').
