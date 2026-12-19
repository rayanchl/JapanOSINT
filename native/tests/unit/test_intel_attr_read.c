/* test_intel_attr_read.c — every read route honours the search attribution
 * (core/intel_attr.h, audit 2026-12-12 / 2026-12-13).
 *
 * Workspace A's search stores a shared ('legacy') row, a failure notice and
 * an extracted entity. Pinned, for each read surface:
 *   - the row is NOT shown to workspace B: intel search (/api/intel/items),
 *     item similarity (/similar: 404), proximity (/api/intel/items?near=),
 *     entity search and profile, the /api/layers overlay, the source detail
 *     page (rows and notices) and the source search's health note;
 *   - it IS shown to A, and to a platform operator;
 *   - a scheduled (unattributed) row that A's derived pivot rewrites stays
 *     shared: no attribution, visible to every workspace;
 *   - the merge-review queue hides a pair whose shared entity only A's search
 *     produced, and clamps a page to MERGE_REVIEW_LIMIT_MAX;
 *   - corroboration never uses another workspace's private identifier;
 *   - fail closed: a bind that cannot be set up says -1, and a non-workspace
 *     tenant binds nothing.
 *
 * Offline; a scratch DB (JO_DB). */
#include "../../core/intel_attr.c"
#include "../../core/intelapi.h"
#include "../../core/nearapi.h"
#include "../../core/entityapi.h"
#include "../../core/entitystore.h"
#include "../../core/entity_review.h"
#include "../../core/miscapi.h"
#include "../../core/sourceapi.h"
#include "../../core/semsearchapi.h"
#include "../../source.h"
#include <assert.h>
#include <stdlib.h>

static db_handle g_db;
static int g_fail;

#define CHECK(cond, msg) do { if (cond) printf("  ok   %s\n", msg); \
  else { printf("  FAIL %s\n", msg); g_fail = 1; } } while (0)

static void exec_ok(const char *sql) {
  char *err = NULL;
  if (sqlite3_exec(g_db.h, sql, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "sql failed: %s\n  %s\n", err ? err : "?", sql);
    exit(1);
  }
}
static long count_sql(const char *sql) {
  sqlite3_stmt *s = NULL; long n = -1;
  if (sqlite3_prepare_v2(g_db.h, sql, -1, &s, NULL) == SQLITE_OK &&
      sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return n;
}
static int has(char *js, const char *needle) {     /* frees js */
  int yes = js && strstr(js, needle) != NULL;
  free(js);
  return yes;
}

static const char *SECRET = "SecretSubjectXyz";

static void insert_item(const char *uid, const char *src, const char *rt,
                        const char *title, const char *props) {
  sqlite3_stmt *s = NULL;
  assert(sqlite3_prepare_v2(g_db.h,
    "INSERT INTO intel_items(uid,source_id,title,record_type,properties,lat,lon,"
    " fetched_at,tenant_id) VALUES(?1,?2,?3,?4,?5,35.0,139.0,"
    " '2026-12-13T00:00:00Z','legacy')"
    " ON CONFLICT(uid) DO UPDATE SET title=excluded.title", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, src, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 3, title, -1, SQLITE_TRANSIENT);
  if (rt) sqlite3_bind_text(s, 4, rt, -1, SQLITE_TRANSIENT); else sqlite3_bind_null(s, 4);
  sqlite3_bind_text(s, 5, props ? props : "{}", -1, SQLITE_TRANSIENT);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
}

static char *intel_list(const char *tenant) {
  intel_items_query q = {0};
  q.tenant = tenant;
  q.limit = 200;
  return intelapi_list_items(&g_db, &q);
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  setenv("JO_SOURCEAPI_SNAP_SEC", "0", 1);         /* every read rebuilds */
  assert(db_open(&g_db, NULL, NULL) == 0);
  assert(registry_count() > 0);
  const char *S = registry_all()[0]->id;           /* a registered source */
  char pivot_title[128], note[160];
  snprintf(pivot_title, sizeof pivot_title, "record about %s", SECRET);
  snprintf(note, sizeof note, "{\"note\":\"fetch for %s refused\"}", SECRET);

  /* the scheduled, shared corpus */
  insert_item("attr-sched-1", S, "attr-test", "scheduled row", NULL);

  /* workspace A's search */
  assert(intel_attr_bind(&g_db, "ws-a") == 1);
  insert_item("attr-pivot-a", S, "attr-test", pivot_title, NULL);
  insert_item("attr-notice-a", S, "collector-fetch-failure", pivot_title, note);
  /* a derived pivot of A's re-stores the scheduled row (an upsert = UPDATE) */
  insert_item("attr-sched-1", S, "attr-test", "scheduled row (rewritten)", NULL);
  intel_attr_unbind(&g_db);

  printf("-- the writer\n");
  CHECK(count_sql("SELECT COUNT(*) FROM intel_item_tenant WHERE uid='attr-pivot-a'"
                  " AND tenant_id='ws-a'") == 1, "A's search row is attributed to A");
  CHECK(count_sql("SELECT COUNT(*) FROM intel_item_tenant WHERE uid='attr-sched-1'") == 0,
        "a scheduled row A's derived pivot rewrote is NOT attributed");
  /* a search row re-stored by B's search: attributed to both */
  assert(intel_attr_bind(&g_db, "ws-b") == 1);
  insert_item("attr-pivot-both", S, "attr-test", "both", NULL);
  intel_attr_unbind(&g_db);
  assert(intel_attr_bind(&g_db, "ws-a") == 1);
  insert_item("attr-pivot-both", S, "attr-test", "both again", NULL);
  intel_attr_unbind(&g_db);
  CHECK(count_sql("SELECT COUNT(*) FROM intel_item_tenant WHERE uid='attr-pivot-both'") == 2,
        "an attributed row re-stored by another search gains that workspace");

  printf("-- intel search\n");
  CHECK(!has(intel_list("ws-b"), "attr-pivot-a"), "B does not see A's search row");
  CHECK(has(intel_list("ws-b"), "attr-sched-1"), "B sees the rewritten scheduled row");
  CHECK(has(intel_list("ws-a"), "attr-pivot-a"), "A sees its own search row");
  CHECK(has(intel_list(NULL), "attr-pivot-a"), "an unscoped (operator) read sees it");

  printf("-- item similarity\n");
  int st = 0;
  free(semsearchapi_similar(&g_db, "ws-b", "attr-pivot-a", "", 0, &st));
  CHECK(st == 404, "B: A's row is not found");
  st = 0;
  free(semsearchapi_similar(&g_db, "ws-a", "attr-pivot-a", "", 0, &st));
  CHECK(st != 404, "A: its row is found (no vector here, so not 200)");

  printf("-- proximity\n");
  st = 0;
  CHECK(!has(nearapi_items(&g_db, "ws-b", "35.0,139.0", "", &st), "attr-pivot-a"),
        "B's radius does not hold A's row");
  CHECK(st == 200, "B's near answered 200");
  CHECK(has(nearapi_items(&g_db, "ws-b", "35.0,139.0", "", &st), "attr-sched-1"),
        "B's radius holds the scheduled row");
  CHECK(has(nearapi_items(&g_db, "ws-a", "35.0,139.0", "", &st), "attr-pivot-a"),
        "A's radius holds its row");
  st = 0;
  free(nearapi_items(&g_db, "ws-a", "35.0,139.0", "since=not-a-time", &st));
  CHECK(st == 400, "an unreadable since is refused, not an empty answer");
  CHECK(has(nearapi_items(&g_db, "ws-a", "35.0,139.0", "until=2026-12-13", &st), "attr-pivot-a"),
        "until=<date> includes that whole UTC day");

  printf("-- entities\n");
  char *e1 = es_upsert_entity(&g_db, "person", SECRET);
  assert(e1);
  es_add_mention(&g_db, e1, "attr-pivot-a", S, SECRET, "title", 0.9, "test");
  char *e2 = es_upsert_entity(&g_db, "person", "SharedPersonQwe");
  assert(e2);
  es_add_mention(&g_db, e2, "attr-sched-1", S, "SharedPersonQwe", "title", 0.9, "test");
  CHECK(!has(entityapi_search_scoped(&g_db, SECRET, NULL, 10, 0, "ws-b", 0), e1),
        "B's entity search does not find A's search-only entity");
  CHECK(has(entityapi_search_scoped(&g_db, SECRET, NULL, 10, 0, "ws-a", 0), e1),
        "A's entity search finds it");
  char *pb = entityapi_get_scoped(&g_db, "person", e1, "ws-b", 0);
  CHECK(pb == NULL, "B: the entity profile is not found");
  free(pb);
  char *pa = entityapi_get_scoped(&g_db, "person", e1, "ws-a", 0);
  CHECK(pa != NULL, "A: the entity profile is found");
  free(pa);

  printf("-- merge review\n");
  {
    const char *a = strcmp(e1, e2) < 0 ? e1 : e2, *b = strcmp(e1, e2) < 0 ? e2 : e1;
    sqlite3_stmt *s = NULL;
    entity_review_ensure(&g_db);
    assert(sqlite3_prepare_v2(g_db.h, "INSERT OR REPLACE INTO entity_merge_review"
      "(entity_a,entity_b,type,canonical_a,canonical_b,status) VALUES(?1,?2,'person','x','y','pending')",
      -1, &s, NULL) == SQLITE_OK);
    sqlite3_bind_text(s, 1, a, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, b, -1, SQLITE_TRANSIENT);
    assert(sqlite3_step(s) == SQLITE_DONE);
    sqlite3_finalize(s);
    CHECK(has(merge_review_list(&g_db, "pending", "ws-b", 0, 0), "\"total\":0"),
          "B: a pair whose entity only A's search produced is hidden");
    CHECK(has(merge_review_list(&g_db, "pending", "ws-a", 0, 0), "\"total\":1"),
          "A: the pair is listed");
    CHECK(has(merge_review_list(&g_db, "pending", NULL, 0, 0), "\"total\":1"),
          "operator: the pair is listed");
    char *cl = merge_review_list(&g_db, NULL, NULL, 100000, 0);
    CHECK(cl && strstr(cl, "\"limit\":500") && strstr(cl, "\"limit_asked\":100000"),
          "a page is clamped to 500 and says it was");
    free(cl);
  }

  printf("-- corroboration\n");
  {
    char *q1 = es_upsert_entity(&g_db, "person", "Corro One");
    char *q2 = es_upsert_entity(&g_db, "person", "Corro Two");
    assert(q1 && q2);
    exec_ok("INSERT OR IGNORE INTO entities(entity_id,type,canonical,norm_key,tenant_id)"
            " VALUES('attr-priv-email','email','z@example.org','z@example.org','ws-z')");
    insert_item("attr-corro-1", S, "attr-test", "one", NULL);
    insert_item("attr-corro-2", S, "attr-test", "two", NULL);
    es_add_mention(&g_db, q1, "attr-corro-1", S, NULL, "body", 0.9, "test");
    es_add_mention(&g_db, q2, "attr-corro-2", S, NULL, "body", 0.9, "test");
    es_add_mention(&g_db, "attr-priv-email", "attr-corro-1", S, NULL, "body", 0.9, "test");
    es_add_mention(&g_db, "attr-priv-email", "attr-corro-2", S, NULL, "body", 0.9, "test");
    CHECK(entity_corroboration(&g_db, q1, q2, NULL, 0) == 0,
          "another workspace's private identifier corroborates nothing");
    free(q1); free(q2);
  }

  printf("-- layers overlay\n");
  {
    char *base = miscapi_list_layers(&g_db);
    assert(base);
    char *mine = NULL;
    CHECK(miscapi_layers_overlay(&g_db, "ws-c", base, NULL, &mine) == 0 && !mine,
          "C has no geocoded row of its own: the shared listing as is");
    int ovb = miscapi_layers_overlay(&g_db, "ws-b", base, NULL, &mine);
    /* B's search produced attr-pivot-both only: its part is that one row */
    CHECK(ovb == 1 && mine && strstr(mine, "\"records_geocoded_workspace\":1"),
          "B's part is its own search's row only, not A's");
    free(mine); mine = NULL;
    int ov = miscapi_layers_overlay(&g_db, "ws-a", base, NULL, &mine);
    CHECK(ov == 1 && mine && strstr(mine, "records_geocoded_workspace"),
          "A's listing carries its own part");
    free(mine);
    free(base);
  }

  printf("-- source detail and health\n");
  CHECK(!has(sourceapi_detail_scoped(&g_db, S, "ws-b", 0), SECRET),
        "B's detail page names nothing A searched");
  CHECK(!has(sourceapi_detail_scoped(&g_db, S, NULL, 0), SECRET),
        "the no-workspace (shared summary) view names nothing A searched");
  CHECK(has(sourceapi_detail_scoped(&g_db, S, "ws-a", 0), SECRET),
        "A's detail page shows its own notice");
  CHECK(has(sourceapi_detail_scoped(&g_db, S, NULL, 1), SECRET),
        "an operator's detail page shows it");
  {
    sourceapi_query q = {0};
    q.q = S; q.limit = 5;
    CHECK(!has(sourceapi_search(&g_db, &q), SECRET), "member search health: no A note");
    q.op = 1;
    CHECK(has(sourceapi_search(&g_db, &q), SECRET), "operator search health: A's note");
  }

  printf("-- fail closed\n");
  db_handle none = {0};
  CHECK(intel_attr_bind(&none, "ws-a") == -1, "a bind that cannot be set up is -1");
  CHECK(intel_attr_bind(&g_db, "legacy") == 0 && intel_attr_bind(&g_db, NULL) == 0,
        "no workspace: nothing to bind");
  CHECK(intel_attr_is_workspace("ws-a") && !intel_attr_is_workspace("platform") &&
        !intel_attr_is_workspace(""), "intel_attr_is_workspace");

  free(e1); free(e2);
  db_close(&g_db);
  if (g_fail) { printf("test_intel_attr_read: FAILED\n"); return 1; }
  printf("test_intel_attr_read: ok\n");
  return 0;
}
