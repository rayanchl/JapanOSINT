/* test_httpd_replies.c — reply-shape guarantees in core/httpd.c (audit
 * 2026-12-12).
 *
 * (a) POST /api/intel/sources/:id/run says GATED when a required credential
 * is missing.
 *
 * The route answered 200 {"ran":true,"ingested":0} for SHODAN_HOST_BY_IP with
 * no key: the same bytes as a source that ran, asked and found nothing, while
 * the CLI said not_configured. Pinned here:
 *   - run_gate_before() names the row's key_env when it is unset, and nothing
 *     when it is set or the row has no key;
 *   - the gated reply is ran:false (or true when the collector was entered),
 *     state "gated", outcome "not_obtained", and names the credential — never
 *     an `ingested` count. */
#include "../../core/httpd.c"

#include <assert.h>

int main(void) {
  const hp_source *h = hp_source_get("SHODAN_HOST_BY_IP");
  assert(h && h->key_env && "the audited row is a keyed hpengine row");
  const source_def *d = registry_get("SHODAN_HOST_BY_IP");
  source_def fake = { .id = "SHODAN_HOST_BY_IP" };
  if (!d) d = &fake;

  unsetenv(h->key_env);
  const char *need = run_gate_before(d);
  assert(need && strcmp(need, h->key_env) == 0 && "an unset key gates the run");

  setenv(h->key_env, "", 1);
  assert(run_gate_before(d) && "an empty key is no key");

  setenv(h->key_env, "test-key-value", 1);
  assert(run_gate_before(d) == NULL && "a configured key runs");
  unsetenv(h->key_env);

  source_def nokey = { .id = "no_such_hp_row_for_gate_test" };
  assert(run_gate_before(&nokey) == NULL && "not an hp row: nothing to pre-check");
  assert(run_gate_before(NULL) == NULL);

  char *j = run_gated_json("SHODAN_HOST_BY_IP", h->key_env, 0);
  cJSON *o = cJSON_Parse(j);
  assert(o);
  assert(cJSON_IsFalse(cJSON_GetObjectItem(o, "ran")));
  assert(!strcmp(cJSON_GetObjectItem(o, "state")->valuestring, "gated"));
  assert(!strcmp(cJSON_GetObjectItem(o, "outcome")->valuestring, "not_obtained"));
  assert(!cJSON_GetObjectItem(o, "ingested") && "a gated run reports no count");
  cJSON *n = cJSON_GetObjectItem(o, "needs_credential");
  assert(cJSON_IsArray(n) && !strcmp(cJSON_GetArrayItem(n, 0)->valuestring, h->key_env));
  cJSON_Delete(o);
  free(j);

  j = run_gated_json("x\"y", "SEC_CONTACT", 1);
  o = cJSON_Parse(j);
  assert(o && cJSON_IsTrue(cJSON_GetObjectItem(o, "ran")) && "an id with a quote stays valid JSON");
  cJSON_Delete(o);
  free(j);

  /* (b) every JSON reply is valid UTF-8: invalid bytes are replaced by
   * U+FFFD, valid text (Japanese included) passes untouched, without a copy. */
  {
    assert(utf8_ok((const unsigned char *)"plain", 5));
    const char *ja = "{\"name\":\"\xe6\x9d\xb1\xe4\xba\xac\"}";      /* 東京 */
    assert(utf8_ok((const unsigned char *)ja, strlen(ja)));
    assert(!utf8_ok((const unsigned char *)"a\xff" "b", 3));
    assert(!utf8_ok((const unsigned char *)"\xc0\xaf", 2) && "overlong");
    assert(!utf8_ok((const unsigned char *)"\xed\xa0\x80", 3) && "surrogate");
    assert(!utf8_ok((const unsigned char *)"\xe6\x9d", 2) && "truncated");
    assert(!utf8_ok((const unsigned char *)"\xf4\x90\x80\x80", 4) && "> U+10FFFF");

    char *owned = NULL;
    size_t l = strlen(ja);
    assert(utf8_reply(ja, &l, &owned) == ja && !owned && "valid: no copy");
    const char *bad = "{\"name\":\"x\xffy\"}";
    l = strlen(bad);
    const char *fx = utf8_reply(bad, &l, &owned);
    assert(owned && fx == owned && utf8_ok((const unsigned char *)fx, l));
    assert(strstr(fx, "x\xef\xbf\xbdy") && "the bad byte became U+FFFD");
    cJSON *pj = cJSON_Parse(fx);
    assert(pj && "and the reply parses");
    cJSON_Delete(pj);
    free(owned);
  }

  /* (c) the merge-review queue routes: the table gates them (members list,
   * operators decide) and the decision codes map to the agreed statuses. */
  {
    const route_row *rr = NULL;
    const char *p1 = "/api/entities/merge-review";
    assert(routes_lookup("GET", 3, p1, strlen(p1), &rr) == ROUTE_OK &&
           rr->gate == RG_TENANT);
    const char *p2 = "/api/entities/merge-review/approve";
    assert(routes_lookup("POST", 4, p2, strlen(p2), &rr) == ROUTE_OK &&
           rr->gate == RG_OPERATOR && rr->runs == RR_WORKER);
    const char *p3 = "/api/entities/merge-review/reject";
    assert(routes_lookup("POST", 4, p3, strlen(p3), &rr) == ROUTE_OK &&
           rr->gate == RG_OPERATOR);
    assert(routes_lookup("GET", 3, p2, strlen(p2), &rr) != ROUTE_OK &&
           "approve is POST only, never a broader row's GET");

    const char *dbp = getenv("JO_DB");
    assert(dbp && *dbp);
    db_handle db = {0};
    assert(db_open(&db, NULL, NULL) == 0);
    int st = 0;
    char *r = merge_review_route(&db, "op-user", "no-separator", "", 0, &st);
    assert(st == 400 && r); free(r);
    r = merge_review_route(&db, "op-user", "ent-a\x1f" "ent-b", "", 0, &st);
    assert(st == 404 && strstr(r, "not_found") && "an unknown pair is 404"); free(r);
    r = merge_review_route(&db, "op-user", "ent-a\x1f" "ent-b", "", 1, &st);
    assert(st == 404 && "reject: the same"); free(r);
    char *lj = merge_review_list(&db, "pending", "tenant-x", 0, 0);
    cJSON *lo = cJSON_Parse(lj);
    assert(lo && cJSON_IsArray(cJSON_GetObjectItem(lo, "data")) &&
           cJSON_IsObject(cJSON_GetObjectItem(lo, "meta")) && "the list envelope");
    cJSON_Delete(lo); free(lj);

    /* (d) GET /api/follow/recent: run history from fetch_log, newest first,
     * paged by `before`, honest about its granularity (no more 501). */
    sqlite3_stmt *q = NULL;
    char sid[256] = {0};
    if (sqlite3_prepare_v2(db.h, "SELECT id FROM sources LIMIT 1", -1, &q, NULL) == SQLITE_OK &&
        sqlite3_step(q) == SQLITE_ROW)
      snprintf(sid, sizeof sid, "%s", (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    if (!sid[0]) {
      assert(sqlite3_exec(db.h, "INSERT INTO sources(id,name) VALUES('fr-src','fr')",
                          NULL, NULL, NULL) == SQLITE_OK);
      snprintf(sid, sizeof sid, "fr-src");
    }
    for (int i = 0; i < 3; i++) {
      char *ins = sqlite3_mprintf("INSERT INTO fetch_log(source_id,timestamp,status,"
        "records_fetched,duration_ms,error) VALUES(%Q,'2026-12-13 01:02:0%d',%Q,%d,%d,%Q)",
        sid, i, i == 1 ? "error" : "ok", i * 10, 100 + i, i == 1 ? "boom" : NULL);
      assert(sqlite3_exec(db.h, ins, NULL, NULL, NULL) == SQLITE_OK);
      sqlite3_free(ins);
    }
    r = follow_recent_route(&db, NULL, "", "limit=2", 1, &st);
    cJSON *fo = cJSON_Parse(r);
    assert(st == 200 && fo);
    assert(cJSON_GetObjectItem(fo, "count")->valueint == 2);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(fo, "has_more")));
    assert(!strcmp(cJSON_GetObjectItem(fo, "granularity")->valuestring, "run"));
    cJSON *e0 = cJSON_GetArrayItem(cJSON_GetObjectItem(fo, "events"), 0);
    assert(!strcmp(cJSON_GetObjectItem(e0, "timestamp")->valuestring, "2026-12-13T01:02:02Z"));
    assert(cJSON_GetObjectItem(e0, "record_count")->valueint == 20);
    cJSON *e1 = cJSON_GetArrayItem(cJSON_GetObjectItem(fo, "events"), 1);
    assert(!strcmp(cJSON_GetObjectItem(e1, "phase")->valuestring, "error"));
    assert(cJSON_IsNull(cJSON_GetObjectItem(e1, "url")) && "never recorded: null");
    char qs2[96];
    snprintf(qs2, sizeof qs2, "limit=2&before=%s",
             cJSON_GetObjectItem(fo, "next_before")->valuestring);
    cJSON_Delete(fo); free(r);
    r = follow_recent_route(&db, NULL, "", qs2, 1, &st);
    fo = cJSON_Parse(r);
    assert(fo && cJSON_GetObjectItem(fo, "count")->valueint == 1 &&
           cJSON_IsFalse(cJSON_GetObjectItem(fo, "has_more")) && "the last page");
    cJSON_Delete(fo); free(r);
    db_close(&db);
  }

  printf("test_httpd_replies: ok\n");
  return 0;
}
