/* tests/unit/test_sourceindexapi.c — GET /api/sources/search
 * (core/sourceindexapi.c) and service_vec_route_sources() over the widened
 * service index, against tools/embed_stub_server.py.
 *
 * WHAT IS BEING PROTECTED.
 *   1. Inert without an embedding server: an honest 503 naming the reason,
 *      never an empty 200 that reads as "no source matches".
 *   2. A kind filter is a filter: kind=scheduled returns scheduled sources
 *      only, on both arms (rule 4d's confident wrong answer, in miniature).
 *   3. Bad input is refused, not guessed at: no q, an unknown kind.
 *   4. A capped k says it was capped (rule 2).
 *   5. route_sources returns SCHEDULED sources only, really registered.
 *
 * The stub's vectors are hashed character trigrams — deterministic and
 * query-dependent, with no claim about embedding quality.
 *
 * Includes sourceindexapi.c directly, so run.sh links every object EXCEPT
 * obj/core/sourceindexapi.o and obj/main.o. */

#include "../../core/sourceindexapi.c"
#include "../../core/llm.h"
#include "../../core/pipeline.h"
#include "../../core/osint_dispatch.h"

#include <assert.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t g_stub = 0;

static void stub_stop(void) {
  if (g_stub > 0) { kill(g_stub, SIGKILL); waitpid(g_stub, NULL, 0); g_stub = 0; }
}

static int answers(int port) {
  char url[64];
  snprintf(url, sizeof url, "http://127.0.0.1:%d", port);
  llm_client c = { .http = NULL, .base_url = url, .interactive = 1 };
  const char *t[1] = { "ping" };
  float *v = NULL; int d = 0; llm_status st;
  int ok = llm_embed(&c, t, 1, &v, &d, 1000, &st) == 0;
  free(v);
  return ok;
}

/* tools/embed_stub_server.py on the first free port from `port`. */
static int stub_start(int port) {
  for (int tries = 0; tries < 40 && answers(port); tries++) port++;
  if (answers(port)) return -1;
  fflush(stdout);                    /* freopen in the child would flush it again */
  pid_t p = fork();
  if (p < 0) return -1;
  if (p == 0) {
    char ps[16];
    snprintf(ps, sizeof ps, "%d", port);
    /* Both streams: an inherited pipe would hold a reader open after this
     * test died, which hangs `run.sh | tail` rather than failing it. */
    if (!freopen("/dev/null", "w", stdout) || !freopen("/dev/null", "w", stderr)) {
      /* stub noise is harmless */
    }
    execlp("python3", "python3", "tools/embed_stub_server.py", ps, "64", (char *)NULL);
    _exit(127);
  }
  g_stub = p;
  for (int i = 0; i < 100; i++) {
    if (answers(port)) {
      char url[64];
      snprintf(url, sizeof url, "http://127.0.0.1:%d", port);
      setenv("JO_EMBED_URL", url, 1);
      return 0;
    }
    usleep(100000);
  }
  return -1;
}

static cJSON *call(db_handle *db, const char *qs, int *st) {
  *st = 0;
  char *body = sourceindexapi_search(db, NULL, "", qs, 0, st);
  assert(body);
  cJSON *o = cJSON_Parse(body);
  free(body);
  assert(o);
  return o;
}

static void test_inert(db_handle *db) {
  unsetenv("JO_EMBED_URL");
  int st;
  cJSON *o = call(db, "q=who%20owns%20example.com", &st);
  assert(st == 503);
  cJSON *r = cJSON_GetObjectItem(o, "reason");
  assert(cJSON_IsString(r) && strstr(r->valuestring, "JO_EMBED_URL"));
  assert(cJSON_GetObjectItem(o, "coverage"));
  cJSON_Delete(o);
  char **ids = NULL;
  assert(service_vec_route_sources(db, "earthquake", NULL, 5, &ids) == -1);
  assert(ids == NULL);
  printf("  inert: 503 with the reason, route_sources -1: ok\n");
}

static void test_bad_input(db_handle *db) {
  int st;
  cJSON *o = call(db, "kind=pivot", &st);
  assert(st == 400); cJSON_Delete(o);
  o = call(db, "q=x&kind=feeds", &st);
  assert(st == 400); cJSON_Delete(o);
  printf("  no q / unknown kind refused with 400: ok\n");
}

static void test_search(db_handle *db) {
  int st;
  cJSON *o = call(db, "q=domain%20whois%20registrar&k=10", &st);
  assert(st == 200);
  cJSON *res = cJSON_GetObjectItem(o, "results");
  assert(cJSON_IsArray(res) && cJSON_GetArraySize(res) > 0 &&
         cJSON_GetArraySize(res) <= 10);
  cJSON *it;
  cJSON_ArrayForEach(it, res) {
    const char *id = cJSON_GetObjectItem(it, "id")->valuestring;
    assert(registry_get(id));
    assert(cJSON_IsString(cJSON_GetObjectItem(it, "category")));
    assert(cJSON_IsString(cJSON_GetObjectItem(it, "kind")));
    assert(cJSON_IsNumber(cJSON_GetObjectItem(it, "score")));
  }
  cJSON *cov = cJSON_GetObjectItem(o, "coverage");
  assert(cov && cJSON_GetArraySize(cJSON_GetObjectItem(cov, "searched_kinds")) == 4);
  assert(cJSON_GetObjectItem(cov, "cards_searched")->valueint > 18000);
  printf("  search: %d results with id/name/category/kind/score over %d cards: ok\n",
         cJSON_GetArraySize(res), cJSON_GetObjectItem(cov, "cards_searched")->valueint);
  cJSON_Delete(o);

  o = call(db, "q=earthquake%20seismic%20intensity&kind=scheduled&k=25", &st);
  assert(st == 200);
  res = cJSON_GetObjectItem(o, "results");
  assert(cJSON_GetArraySize(res) > 0);
  cJSON_ArrayForEach(it, res)
    assert(!strcmp(cJSON_GetObjectItem(it, "kind")->valuestring, "scheduled"));
  printf("  kind=scheduled returns scheduled sources only: ok\n");
  cJSON_Delete(o);

  o = call(db, "q=earthquake&k=5000", &st);
  assert(st == 200);
  assert(cJSON_GetObjectItem(o, "k")->valueint == SIDX_K_MAX);
  assert(cJSON_GetObjectItem(o, "k_requested")->valueint == 5000);
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(o, "results")) <= SIDX_K_MAX);
  printf("  k=5000 capped at %d and the cap stated: ok\n", SIDX_K_MAX);
  cJSON_Delete(o);
}

/* R7: an entity filter returns only pivots labelled for that type, on the
 * API and on the catalogue; a bad type name is a 400. */
static void test_entity_filter(db_handle *db) {
  int st;
  cJSON *o = call(db, "q=x&entity=ship", &st);
  assert(st == 400); cJSON_Delete(o);
  o = call(db, "q=domain%20dns%20whois%20ip%20address&entity=domain_ip&k=10", &st);
  assert(st == 200);
  cJSON *res = cJSON_GetObjectItem(o, "results"), *it;
  assert(cJSON_GetArraySize(res) > 0);
  cJSON_ArrayForEach(it, res) {
    const source_card *c = source_card_get(cJSON_GetObjectItem(it, "id")->valuestring);
    assert(c && c->kind == SC_KIND_PIVOT && (c->entity_types & SC_ET_DOMAIN_IP));
    assert(cJSON_IsString(cJSON_GetObjectItem(it, "entity_types_provenance")));
  }
  cJSON *cov = cJSON_GetObjectItem(o, "coverage");
  assert(cJSON_GetObjectItem(cov, "entity_filter_read")->valueint > 0);
  printf("  entity=domain_ip: %d labelled pivots, filter read %d candidates: ok\n",
         cJSON_GetArraySize(res), cJSON_GetObjectItem(cov, "entity_filter_read")->valueint);
  cJSON_Delete(o);

  service_vec_filter f = { .kind = "pivot", .entity_types = SC_ET_DOMAIN_IP };
  char **ids = NULL; int cnt = 0;
  osint_catalogue_note note = {0};
  char *cat = service_vec_catalogue_filtered(db, "domain whois", 10, 0, &f, &note,
                                             &ids, &cnt);
  assert(cat && cnt > 0);
  for (int i = 0; i < cnt; i++)
    assert(source_card_get(ids[i])->entity_types & SC_ET_DOMAIN_IP);
  assert(strstr(cat, "labelled for this entity type"));
  printf("  catalogue filtered by entity type: %d of %d: ok\n", cnt, note.total);
  service_vec_free_ids(ids, cnt); free(cat);
}

static void test_route_sources(db_handle *db) {
  char **ids = NULL;
  int n = service_vec_route_sources(db, "earthquake seismic intensity reports",
                                    NULL, 8, &ids);
  assert(n > 0 && n <= 8 && ids);
  for (int i = 0; i < n; i++) {
    const source_def *d = registry_get(ids[i]);
    assert(d && d->update_interval_sec > 0);
    assert(source_kind_of(d) == SC_KIND_SCHEDULED);
  }
  printf("  route_sources: %d scheduled sources for a no-entity question "
         "(first %s): ok\n", n, ids[0]);
  service_vec_free_ids(ids, n);
  /* an explicit kind other than scheduled is honoured, never widened */
  n = service_vec_route_sources(db, "domain whois", "pivot", 5, &ids);
  assert(n > 0);
  for (int i = 0; i < n; i++)
    assert(source_kind_of(registry_get(ids[i])) == SC_KIND_PIVOT);
  service_vec_free_ids(ids, n);
}

/* Derived-pivot routing (core/pipeline.h): every id it returns is a
 * SCHEDULED row that the dispatcher would run as a derived pivot, at most k
 * of them; and a run with no embedding server says so instead of returning
 * an empty list that reads as "nothing relevant". */
static void test_route_derived(db_handle *db) {
  char **ids = NULL; char why[160];
  int n = pipeline_route_derived(db, "ransomware", "keyword",
                                 "ransomware attacks on hospitals", 3, &ids,
                                 why, sizeof why);
  assert(n > 0 && n <= 3 && ids);
  for (int i = 0; i < n; i++) {
    const source_def *d = registry_get(ids[i]);
    char url[4096];
    assert(d && source_kind_of(d) == SC_KIND_SCHEDULED);
    assert(osint_derived_pivot(d, url, sizeof url, NULL));
    assert(strstr(url, "{q}"));          /* the entity goes in at dispatch */
  }
  printf("  route_derived: %d derivable scheduled sources for an entity "
         "(first %s): ok\n", n, ids[0]);
  service_vec_free_ids(ids, n);
  /* k bounds the answer */
  n = pipeline_route_derived(db, "Tokyo", "place", "Tokyo", 1, &ids, why, sizeof why);
  assert(n >= 0 && n <= 1);
  service_vec_free_ids(ids, n);
}

/* The menu section: appended to the menu with descriptions, ids appended to
 * the menu's vocabulary, every one derivable, the byte share respected, and
 * the schema enum built from that vocabulary admits them — while still
 * refusing a scheduled row the dispatcher would refuse. */
static void test_menu_add_derived(db_handle *db) {
  char *menu = strdup("PIVOT_A: something\n");
  char **ids = calloc(1, sizeof *ids);
  ids[0] = strdup("DNS_RECORDS");
  int n = 1;
  char why[160];
  int added = pipeline_menu_add_derived(db, "ransomware attacks on hospitals",
                                        0, &menu, &ids, &n, why, sizeof why);
  assert(added > 0 && n == 1 + added);
  assert(strstr(menu, "derived pivots"));
  for (int i = 1; i < n; i++) {
    char url[4096];
    assert(osint_derived_pivot(registry_get(ids[i]), url, sizeof url, NULL));
    assert(strstr(menu, ids[i]));
  }
  char *sch = osint_phase2_schema_dynamic_ids((const char *const *)ids, n);
  assert(sch);
  for (int i = 0; i < n; i++) {
    char q[300];
    snprintf(q, sizeof q, "\"%s\"", ids[i]);
    assert(strstr(sch, q));                 /* pivot AND derived ids admitted */
  }
  free(sch);
  /* a scheduled row that is NOT derivable stays out of the enum */
  const source_def **all = registry_all();
  const char *nd = NULL;
  for (int i = 0; i < registry_count() && !nd; i++) {
    char url[4096];
    if (all[i]->update_interval_sec > 0 && all[i]->collector &&
        all[i]->collector[0] != '_' &&
        !osint_derived_pivot(all[i], url, sizeof url, NULL))
      nd = all[i]->id;
  }
  assert(nd);
  const char *one[1] = { nd };
  assert(osint_phase2_schema_dynamic_ids(one, 1) == NULL);
  printf("  menu_add_derived: %d listed, in the enum; non-derivable %s refused: ok\n",
         added, nd);
  service_vec_free_ids(ids, n); free(menu);

  /* a byte share too small for one line lists nothing and adds no id */
  menu = strdup("x\n"); ids = NULL; n = 0;
  added = pipeline_menu_add_derived(db, "ransomware", 10, &menu, &ids, &n, why, sizeof why);
  assert(added == 0 && n == 0 && !strcmp(menu, "x\n"));
  free(ids); free(menu);
  printf("  menu_add_derived: a 10-byte share lists nothing: ok\n");
}

static void test_route_derived_inert(db_handle *db) {
  char **ids = NULL; char why[160];
  assert(pipeline_route_derived(db, "ransomware", "keyword", "x", 3, &ids,
                                why, sizeof why) == -1);
  assert(ids == NULL && why[0]);
  printf("  route_derived inert: -1, reason \"%s\": ok\n", why);
}

static void add_geo_row(db_handle *db, const char *uid, const char *sid) {
  sqlite3_stmt *s = NULL;
  assert(sqlite3_prepare_v2(db->h, "INSERT INTO intel_items(uid,source_id,title,"
         "fetched_at,lat,lon) VALUES(?1,?2,'t','2026-10-12T00:00:00Z',35.6,139.7)",
         -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 2, sid, -1, SQLITE_STATIC);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
}

/* R5: geodata sources without a layer, with proposals; operator only; a
 * source already on a layer is not proposed for. */
static void test_layers_review(db_handle *db) {
  const char *unassigned = NULL, *assigned = NULL;
  const source_def **all = registry_all();
  for (int i = 0; i < registry_count() && (!assigned || !unassigned); i++) {
    if (layertab_layer_for_source(all[i]->id)) { if (!assigned) assigned = all[i]->id; }
    else if (!unassigned && source_kind_of(all[i]) == SC_KIND_SCHEDULED)
      unassigned = all[i]->id;
  }
  assert(assigned && unassigned);
  add_geo_row(db, "lr-1", unassigned);
  add_geo_row(db, "lr-2", unassigned);
  add_geo_row(db, "lr-3", assigned);
  int st = 0;
  char *b = sourceindexapi_layers_review(db, NULL, "", "", 0, &st);
  assert(st == 403);
  free(b);
  b = sourceindexapi_layers_review(db, NULL, "", "", 1, &st);
  assert(st == 200 && b);
  cJSON *o = cJSON_Parse(b);
  free(b);
  assert(o);
  cJSON *arr = cJSON_GetObjectItem(o, "sources"), *it;
  int seen_un = 0, seen_as = 0;
  cJSON_ArrayForEach(it, arr) {
    const char *id = cJSON_GetObjectItem(it, "id")->valuestring;
    if (!strcmp(id, assigned)) seen_as = 1;
    if (!strcmp(id, unassigned)) {
      seen_un = 1;
      assert(cJSON_GetObjectItem(it, "geocoded_rows")->valueint == 2);
      cJSON *pr = cJSON_GetObjectItem(it, "proposals");
      assert(cJSON_GetArraySize(pr) >= 1 && cJSON_GetArraySize(pr) <= 3);
      cJSON *p0 = cJSON_GetArrayItem(pr, 0);
      assert(cJSON_IsString(cJSON_GetObjectItem(p0, "layer")));
      assert(cJSON_IsNumber(cJSON_GetObjectItem(p0, "similarity")));
      printf("  layers review: %s -> %s (%.3f): ", id,
             cJSON_GetObjectItem(p0, "layer")->valuestring,
             cJSON_GetObjectItem(p0, "similarity")->valuedouble);
    }
  }
  assert(seen_un && !seen_as);
  assert(cJSON_GetObjectItem(cJSON_GetObjectItem(o, "coverage"),
                             "layers_compared")->valueint > 0);
  printf("operator-only, layered source not proposed: ok\n");
  cJSON_Delete(o);
}

int main(void) {
  /* The outbound floor refuses loopback by default (2026-11-12); this test's
   * stub servers are on 127.0.0.1, so it opts out before any request. */
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);
  const char *dbp = getenv("JO_DB");
  assert(dbp && "run.sh sets JO_DB to a scratch database");
  db_handle db;
  if (db_open(&db, dbp, NULL) != 0) return 2;
  setenv("JO_EMBED_MODEL_CHECK_TTL_MS", "0", 1);
  setenv("JO_SVEC_MAX_PER_RUN", "0", 1);
  unsetenv("JO_EMBED_MODEL");

  test_inert(&db);
  test_route_derived_inert(&db);
  test_bad_input(&db);
  if (stub_start(18240) != 0) {
    printf("test_sourceindexapi: stub unavailable, active-path tests skipped\n");
    stub_stop();
    db_close(&db);
    return 0;
  }
  assert(service_vec_build(&db) > 0);
  test_search(&db);
  test_route_sources(&db);
  test_route_derived(&db);
  test_menu_add_derived(&db);
  test_entity_filter(&db);
  test_layers_review(&db);
  stub_stop();
  db_close(&db);
  printf("test_sourceindexapi: ok\n");
  return 0;
}
