/* tests/unit/test_rejudge.c — osint_rejudge(), the OFFLINE half of the pivot
 * sweep (tools/audit-harness/pivot_sweep.py rejudge, `japanosint --rejudge`).
 *
 * WHAT IS BEING PROTECTED.
 *
 *   1. A LIVE DISPATCH AND ITS OWN REPLAY AGREE. The re-judge is only worth
 *      having if "what changed" means the deciding code changed. So each
 *      fixture pivot here is dispatched for real (through osint_dispatch(),
 *      into a real sink), the rows it stored are read back out of the
 *      database exactly as the sweep reads them, and the replay must return
 *      the same success, error, record count and notice count. If the two
 *      ever part — because dispatch_impl() grew a rule dispatch_verdict()
 *      does not have — this fails, which is the point of having ONE function.
 *
 *   2. The classes the sweep reports, each from the row that causes it:
 *      a record is data; a `collector-status-notice` alone is its own status
 *      (needs_credential), never no_data and never a record; a
 *      `collector-fetch-failure` alone is fetch_failed; a negative return
 *      with nothing emitted is service_error, and whether fetch_log would say
 *      "ok" or "error" follows the hosts that answered (sched_run_status).
 *
 *   3. `n` repeats a row — a recording keeps the first rows whole and the
 *      rest as a count — and the count is honoured.
 *
 *   4. `lexical` is the deterministic relevance step and nothing more: it
 *      ignores the request's own echo ("query"), it is null below
 *      RELEV_MIN_RECORDS, and no embedding server is consulted (none is
 *      configured here; the function has no way to reach one).
 *
 *   5. Malformed input is refused (NULL), not judged as an empty answer.
 *
 * Includes osint_dispatch.c, so run.sh links every object except
 * obj/core/osint_dispatch.o and obj/main.o. No network. */
#include "../../core/osint_dispatch.c"

#include <assert.h>

static int emit_rows(const source_ctx *ctx, intel_sink *sink, int n, const char *rt,
                     const char *fmt, const char *props_fmt) {
  for (int i = 0; i < n; i++) {
    char t[160], k[32], p[256];
    snprintf(t, sizeof t, fmt, ctx->entity, i);
    snprintf(k, sizeof k, "%s-%d", rt, i);
    snprintf(p, sizeof p, props_fmt, ctx->entity, i);
    intel_item it = {0};
    it.remote_key = k; it.title = t; it.summary = t;
    it.properties_json = p; it.record_type = rt;
    sink->emit(sink, &it);
  }
  return 0;
}

static int run_data(const source_ctx *c, intel_sink *s) {
  return emit_rows(c, s, 7, "record", "%s filing %d", "{\"query\":\"%s\",\"n\":%d}");
}
static int run_unfiltered(const source_ctx *c, intel_sink *s) {
  return emit_rows(c, s, 7, "record", "bakery permit %.0s%d", "{\"query\":\"%s\",\"n\":%d}");
}
static int run_gated(const source_ctx *c, intel_sink *s) {
  return emit_rows(c, s, 1, "collector-status-notice", "needs a key %.0s%d",
                   "{\"status\":\"needs_credential\",\"q\":\"%s\",\"n\":%d}");
}
static int run_refused(const source_ctx *c, intel_sink *s) {
  return emit_rows(c, s, 1, "collector-fetch-failure", "HTTP 403 %.0s%d",
                   "{\"http_status\":403,\"q\":\"%s\",\"n\":%d}");
}
static int run_nothing(const source_ctx *c, intel_sink *s) { (void)c; (void)s; return 0; }
static int run_error(const source_ctx *c, intel_sink *s) { (void)c; (void)s; return -1; }
static int run_mixed(const source_ctx *c, intel_sink *s) {
  emit_rows(c, s, 3, "record", "%s row %d", "{\"n\":\"%s %d\"}");
  return emit_rows(c, s, 1, "collector-truncation-notice", "cut %.0s%d",
                   "{\"records_used\":3,\"q\":\"%s\",\"n\":%d}");
}

/* THE TWO SHAPES THE OLD VERDICT CALLED SUCCESS (2026-12-07): one record
 * that is only the entity and a link back to a search page, and one record
 * that is the upstream saying "not found". Both were success=1, confidence 70
 * under `rc >= 0 && records > 0`. */
static int run_linkonly(const source_ctx *c, intel_sink *s) {
  return emit_rows(c, s, 1, "record", "%s%.0d",
                   "{\"query\":\"%s\",\"url\":\"https://example.org/search?n=%d\"}");
}
static int run_notfound(const source_ctx *c, intel_sink *s) {
  return emit_rows(c, s, 1, "record", "%s%.0d",
                   "{\"query\":\"%s\",\"found\":false,\"count\":%d}");
}

#define FIX(sym, ID, fn) \
  static const source_def sym = { .id = ID, .collector = "osint", .name = "t", \
    .update_interval_sec = 0, .run = fn, .category = "test" }; \
  REGISTER_SOURCE(sym)
FIX(t_data, "TEST_RJ_DATA", run_data)
FIX(t_unf, "TEST_RJ_UNFILTERED", run_unfiltered)
FIX(t_gated, "TEST_RJ_GATED", run_gated)
FIX(t_refused, "TEST_RJ_REFUSED", run_refused)
FIX(t_nothing, "TEST_RJ_NOTHING", run_nothing)
FIX(t_error, "TEST_RJ_ERROR", run_error)
FIX(t_mixed, "TEST_RJ_MIXED", run_mixed)
FIX(t_linkonly, "TEST_RJ_LINKONLY", run_linkonly)
FIX(t_notfound, "TEST_RJ_NOTFOUND", run_notfound)

/* The recording the sweep makes: the run's inputs from osint_result, the rows
 * from the database it stored them in. */
static cJSON *record(db_handle *db, const char *id, const char *entity,
                     const osint_result *r) {
  cJSON *rec = cJSON_CreateObject();
  cJSON_AddStringToObject(rec, "entity", entity);
  cJSON_AddNumberToObject(rec, "rc", r->run_rc);
  cJSON_AddNumberToObject(rec, "hosts", r->hosts);
  cJSON_AddNumberToObject(rec, "hosts_ok", r->hosts_ok);
  cJSON *items = cJSON_AddArrayToObject(rec, "items");
  /* A run that emitted NOTHING can still leave one row behind: the
   * dispatcher's own after-the-fact disclosure (sched_disclose_if_silent,
   * written to the real sink only, "not an answer"). It was never one of the
   * run's emits, so it is not replayed as one — the sweep applies this same
   * rule, and TEST_RJ_ERROR below is the case that needs it. */
  if (r->emitted + r->notices == 0) return rec;
  sqlite3_stmt *s = NULL;
  assert(sqlite3_prepare_v2(db->h,
      "SELECT record_type,title,summary,body,properties,sub_source_id "
      "FROM intel_items WHERE source_id=?1 ORDER BY rowid", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, id, -1, SQLITE_STATIC);
  static const char *const COL[] = { "record_type", "title", "summary", "body",
                                     "properties", "sub_source_id" };
  while (sqlite3_step(s) == SQLITE_ROW) {
    cJSON *o = cJSON_CreateObject();
    for (int c = 0; c < 6; c++)
      if (sqlite3_column_type(s, c) != SQLITE_NULL)
        cJSON_AddStringToObject(o, COL[c], (const char *)sqlite3_column_text(s, c));
    cJSON_AddItemToArray(items, o);
  }
  sqlite3_finalize(s);
  return rec;
}

static const char *jstr(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return cJSON_IsString(v) ? v->valuestring : NULL;
}

/* Dispatch `id` live, replay what it stored, and require the two to agree. */
static void live_vs_replay(db_handle *db, intel_sink *ps, const char *id,
                           int want_success, const char *want_error,
                           const char *want_outcome) {
  const char *entity = "acme shipping";
  osint_result r;
  osint_dispatch(db, NULL, id, entity, "company", ps, &r);
  assert(r.success == want_success);
  assert(want_error ? (r.error && !strcmp(r.error, want_error)) : r.error == NULL);
  assert(r.outcome && !strcmp(r.outcome, want_outcome));
  cJSON *rec = record(db, id, entity, &r);
  cJSON *v = osint_rejudge(rec);
  assert(v);
  assert(cJSON_IsTrue(cJSON_GetObjectItem(v, "success")) == !!r.success);
  const char *e = jstr(v, "error");
  assert(r.error ? (e && !strcmp(e, r.error)) : e == NULL);
  assert(cJSON_GetObjectItem(v, "records")->valueint == r.emitted);
  assert(cJSON_GetObjectItem(v, "notices")->valueint == r.notices);
  assert(!strcmp(jstr(v, "outcome"), r.outcome));          /* one judge, two callers */
  printf("  %-20s live success=%d error=%s outcome=%s records=%d notices=%d == replay: ok\n",
         id, r.success, r.error ? r.error : "-", r.outcome, r.emitted, r.notices);
  cJSON_Delete(v); cJSON_Delete(rec);
  osint_result_free(&r);
}

static cJSON *judge(const char *json) {
  cJSON *rec = cJSON_Parse(json);
  assert(rec);
  cJSON *v = osint_rejudge(rec);
  cJSON_Delete(rec);
  return v;
}

int main(void) {
  unsetenv("JO_EMBED_URL"); unsetenv("JO_EMBED_QUERY_URL");
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  intel_sink ps = intel_sink_make(&db, "osint-search", "legacy");

  /* 1 + 2: live == replay, per class */
  live_vs_replay(&db, &ps, "TEST_RJ_DATA", 1, NULL, "data");
  live_vs_replay(&db, &ps, "TEST_RJ_MIXED", 1, NULL, "data");
  live_vs_replay(&db, &ps, "TEST_RJ_GATED", 0, "needs_credential", "not_obtained");
  live_vs_replay(&db, &ps, "TEST_RJ_REFUSED", 0, "fetch_failed", "not_obtained");
  live_vs_replay(&db, &ps, "TEST_RJ_NOTHING", 0, "no_data", "empty");
  live_vs_replay(&db, &ps, "TEST_RJ_ERROR", 0, "service_error", "not_obtained");
  live_vs_replay(&db, &ps, "TEST_RJ_UNFILTERED", 1, NULL, "data");
  /* 2026-12-07: these two were success=1, confidence 70 */
  live_vs_replay(&db, &ps, "TEST_RJ_LINKONLY", 0, "not_obtained", "not_obtained");
  live_vs_replay(&db, &ps, "TEST_RJ_NOTFOUND", 0, "no_data", "empty");
  { osint_result r;
    osint_dispatch(&db, NULL, "TEST_RJ_LINKONLY", "acme shipping", "company", &ps, &r);
    assert(!r.success && !strcmp(r.outcome_why, "link_only"));
    cJSON *pv = osint_provenance_json(&r);
    assert(!strcmp(jstr(pv, "obtained"), "link_only"));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(pv, "is_evidence")));
    cJSON_Delete(pv);
    osint_result_free(&r);
    osint_dispatch(&db, NULL, "TEST_RJ_DATA", "acme shipping", "company", &ps, &r);
    pv = osint_provenance_json(&r);
    /* no request was made: not a live query, and not claimed to be one */
    assert(!strcmp(jstr(pv, "obtained"), "unknown"));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(pv, "is_evidence")));
    assert(cJSON_IsNull(cJSON_GetObjectItem(pv, "host")));
    assert(cJSON_IsString(cJSON_GetObjectItem(pv, "observed_at")));
    cJSON_Delete(pv);
    osint_result_free(&r);
    printf("  link-only answer: confidence 0, provenance link_only, not evidence: ok\n"); }
  intel_sink_free(&ps);
  db_close(&db);

  /* 2: fetch_log's word for a failed run follows the hosts that answered */
  cJSON *v = judge("{\"entity\":\"x\",\"rc\":-1,\"hosts\":2,\"hosts_ok\":2,\"items\":[]}");
  assert(!strcmp(jstr(v, "error"), "service_error") && !strcmp(jstr(v, "status"), "ok"));
  cJSON_Delete(v);
  v = judge("{\"entity\":\"x\",\"rc\":-1,\"hosts\":2,\"hosts_ok\":1,\"items\":[]}");
  assert(!strcmp(jstr(v, "status"), "error"));
  assert(!strcmp(jstr(v, "why"), "run returned non-zero; no host answered"));
  cJSON_Delete(v);
  printf("  rc<0: status follows the hosts that answered: ok\n");

  /* 2b (2026-12-07): no records, no notice, rc 0 is EMPTY only if somebody
   * answered. Nobody answering with a refusal (403, 429, 5xx, transport) is
   * not_obtained; 404 stays empty (lookup-by-id APIs say "no match" so); a
   * recording without the status is not guessed at. */
  v = judge("{\"entity\":\"x\",\"rc\":0,\"hosts\":1,\"hosts_ok\":0,\"http_status\":403,\"items\":[]}");
  assert(!strcmp(jstr(v, "outcome"), "not_obtained") && !strcmp(jstr(v, "outcome_why"), "refused") &&
         !strcmp(jstr(v, "error"), "not_obtained"));
  /* and fetch_log says error, so the breaker sees the refusal (2026-12-13) */
  assert(!strcmp(jstr(v, "status"), "error"));
  cJSON_Delete(v);
  v = judge("{\"entity\":\"x\",\"rc\":0,\"hosts\":1,\"hosts_ok\":0,\"http_status\":404,\"items\":[]}");
  assert(!strcmp(jstr(v, "outcome"), "empty") && !strcmp(jstr(v, "error"), "no_data"));
  cJSON_Delete(v);
  v = judge("{\"entity\":\"x\",\"rc\":0,\"hosts\":1,\"hosts_ok\":0,\"items\":[]}");
  assert(!strcmp(jstr(v, "outcome"), "empty"));               /* status not recorded */
  cJSON_Delete(v);
  v = judge("{\"entity\":\"x\",\"rc\":0,\"hosts\":2,\"hosts_ok\":1,\"http_status\":403,\"items\":[]}");
  assert(!strcmp(jstr(v, "outcome"), "empty"));               /* a host DID answer */
  cJSON_Delete(v);
  printf("  no records: refused (403) is not_obtained, 404 / unrecorded / answered stay empty: ok\n");

  /* 3: `n` repeats a row; 4: lexical counts the record, not the echo */
  v = judge("{\"entity\":\"github.com\",\"rc\":0,\"hosts\":1,\"hosts_ok\":1,\"items\":["
            "{\"record_type\":\"record\",\"title\":\"zone transfer\","
            "\"properties\":\"{\\\"query\\\":\\\"github.com\\\"}\",\"n\":40},"
            "{\"record_type\":\"collector-truncation-notice\",\"title\":\"cut\",\"n\":2}]}");
  assert(cJSON_IsTrue(cJSON_GetObjectItem(v, "success")));
  assert(cJSON_GetObjectItem(v, "records")->valueint == 40);
  assert(cJSON_GetObjectItem(v, "notices")->valueint == 2);
  const cJSON *l = cJSON_GetObjectItem(v, "lexical");
  assert(cJSON_IsObject(l));
  assert(cJSON_GetObjectItem(l, "sampled")->valueint == RELEV_SAMPLE_MAX);
  assert(cJSON_GetObjectItem(l, "carrying")->valueint == 0);     /* echo ignored */
  cJSON_Delete(v);
  v = judge("{\"entity\":\"github.com\",\"rc\":0,\"items\":["
            "{\"record_type\":\"record\",\"title\":\"NS for github.com\",\"n\":6}]}");
  l = cJSON_GetObjectItem(v, "lexical");
  assert(cJSON_GetObjectItem(l, "carrying")->valueint == 6);
  cJSON_Delete(v);
  v = judge("{\"entity\":\"github.com\",\"rc\":0,\"items\":["
            "{\"record_type\":\"record\",\"title\":\"one\",\"n\":4}]}");
  assert(cJSON_IsNull(cJSON_GetObjectItem(v, "lexical")));       /* too few to judge */
  cJSON_Delete(v);
  printf("  n repeats a row; lexical ignores the echo and abstains under %d: ok\n",
         RELEV_MIN_RECORDS);

  /* 6 (2026-12-13): a PLATFORM FAMILY's outcome is its own notice's, never
   * the first member notice's, so thread timing cannot change it; with no
   * record a failed member makes it not_obtained; any record makes it data;
   * the member counts ride in-band. */
#define FAM_NOTE(st, m, a, f) \
  "{\"record_type\":\"collector-status-notice\",\"sub_source_id\":\"WEKO3_REPOSITORIES\"," \
  "\"title\":\"fan-out\",\"properties\":\"{\\\"status\\\":\\\"" st "\\\",\\\"members\\\":" #m \
  ",\\\"members_asked\\\":" #a ",\\\"members_failed\\\":" #f "}\"}"
#define MEM_EMPTY \
  "{\"record_type\":\"collector-status-notice\",\"sub_source_id\":\"M1\"," \
  "\"title\":\"none\",\"properties\":\"{\\\"status\\\":\\\"no_data\\\"}\"}"
#define MEM_FAIL \
  "{\"record_type\":\"collector-fetch-failure\",\"sub_source_id\":\"M2\"," \
  "\"title\":\"HTTP 403\",\"properties\":\"{\\\"http_status\\\":403}\"}"
  { const char *orders[2] = {
      "{\"id\":\"WEKO3_REPOSITORIES\",\"entity\":\"x\",\"rc\":0,\"items\":["
        MEM_EMPTY "," MEM_FAIL "," FAM_NOTE("no_data", 158, 158, 1) "]}",
      "{\"id\":\"WEKO3_REPOSITORIES\",\"entity\":\"x\",\"rc\":0,\"items\":["
        MEM_FAIL "," MEM_EMPTY "," FAM_NOTE("no_data", 158, 158, 1) "]}" };
    for (int i = 0; i < 2; i++) {
      v = judge(orders[i]);
      assert(!strcmp(jstr(v, "outcome"), "not_obtained"));
      assert(!strcmp(jstr(v, "outcome_why"), "members_failed"));
      const cJSON *fc = cJSON_GetObjectItem(v, "family");
      assert(cJSON_IsObject(fc));
      assert(cJSON_GetObjectItem(fc, "members")->valueint == 158);
      assert(cJSON_GetObjectItem(fc, "answered")->valueint == 157);
      assert(cJSON_GetObjectItem(fc, "failed")->valueint == 1);
      assert(cJSON_GetObjectItem(fc, "unanswered")->valueint == 0);
      cJSON_Delete(v);
    }
    /* every asked member answered nothing: an honest empty; 40 never asked */
    v = judge("{\"id\":\"WEKO3_REPOSITORIES\",\"entity\":\"x\",\"rc\":0,\"items\":["
              MEM_EMPTY "," FAM_NOTE("no_data", 158, 118, 0) "]}");
    assert(!strcmp(jstr(v, "outcome"), "empty"));
    assert(cJSON_GetObjectItem(cJSON_GetObjectItem(v, "family"), "unanswered")->valueint == 40);
    cJSON_Delete(v);
    /* quarantined and not-run members are NOT read: no honest empty; the
     * notice's own members_answered / members_not_asked are used */
    v = judge("{\"id\":\"WEKO3_REPOSITORIES\",\"entity\":\"x\",\"rc\":0,\"items\":["
              MEM_EMPTY ",{\"record_type\":\"collector-status-notice\","
              "\"sub_source_id\":\"WEKO3_REPOSITORIES\",\"title\":\"fan-out\","
              "\"properties\":\"{\\\"status\\\":\\\"no_data\\\",\\\"members\\\":158,"
              "\\\"members_asked\\\":150,\\\"members_failed\\\":0,"
              "\\\"members_answered\\\":147,\\\"members_quarantined\\\":2,"
              "\\\"members_not_run\\\":1,\\\"members_not_asked\\\":8}\"}]}");
    assert(!strcmp(jstr(v, "outcome"), "not_obtained") &&
           !strcmp(jstr(v, "outcome_why"), "members_failed"));
    { const cJSON *fc = cJSON_GetObjectItem(v, "family");
      assert(cJSON_GetObjectItem(fc, "answered")->valueint == 147);
      assert(cJSON_GetObjectItem(fc, "quarantined")->valueint == 2);
      assert(cJSON_GetObjectItem(fc, "not_run")->valueint == 1);
      assert(cJSON_GetObjectItem(fc, "unanswered")->valueint == 8); }
    cJSON_Delete(v);
    /* every asked member failed */
    v = judge("{\"id\":\"WEKO3_REPOSITORIES\",\"entity\":\"x\",\"rc\":0,\"items\":["
              MEM_FAIL "," FAM_NOTE("no_data", 3, 3, 3) "]}");
    assert(!strcmp(jstr(v, "outcome"), "not_obtained") && !strcmp(jstr(v, "outcome_why"), "refused"));
    cJSON_Delete(v);
    /* any member's data is the family's data, failures notwithstanding */
    v = judge("{\"id\":\"WEKO3_REPOSITORIES\",\"entity\":\"x\",\"rc\":0,\"items\":["
              MEM_FAIL ",{\"record_type\":\"record\",\"sub_source_id\":\"M3\","
              "\"title\":\"x: a thesis\",\"properties\":\"{\\\"title\\\":\\\"a thesis on x\\\"}\"},"
              FAM_NOTE("ok", 158, 158, 1) "]}");
    assert(!strcmp(jstr(v, "outcome"), "data"));
    assert(cJSON_GetObjectItem(cJSON_GetObjectItem(v, "family"), "answered_with_records")->valueint == 1);
    cJSON_Delete(v);
    /* not a family: no `family` block */
    v = judge("{\"id\":\"NOT_A_FAMILY\",\"entity\":\"x\",\"rc\":0,\"items\":["
              FAM_NOTE("no_data", 3, 3, 1) "]}");
    assert(cJSON_GetObjectItem(v, "family") == NULL);
    cJSON_Delete(v);
    printf("  family: own notice decides in any member order; counts in-band: ok\n"); }
#undef FAM_NOTE
#undef MEM_EMPTY
#undef MEM_FAIL

  /* 5: malformed input is refused */
  cJSON *bad = cJSON_Parse("{\"entity\":\"x\",\"items\":[]}");          /* no rc */
  assert(osint_rejudge(bad) == NULL);
  cJSON_Delete(bad);
  bad = cJSON_Parse("{\"rc\":0,\"items\":\"nope\"}");
  assert(osint_rejudge(bad) == NULL);
  cJSON_Delete(bad);
  assert(osint_rejudge(NULL) == NULL);
  printf("  malformed input refused: ok\n");

  printf("test_rejudge: ok\n");
  return 0;
}
