/* tests/unit/test_entity_union.c — which node survives es_union_entities and
 * what the loser's identity becomes (core/entitystore.c, union_order).
 *
 *   1. A node keyed on its 法人番号 survives a union with a name-keyed node,
 *      whatever the ids' order; the merged node keeps the corporate number.
 *   2. Between two name-keyed nodes, the one with more mentions survives,
 *      and the loser's properties are kept (json_patch), the survivor's
 *      winning a conflict.
 *
 * Offline; a scratch DB (JO_DB). */
#include "../../core/entitystore.c"
#include <assert.h>
#include <stdio.h>

static db_handle g_db;

static int exists(const char *id) {
  sqlite3_stmt *s; int yes = 0;
  sqlite3_prepare_v2(g_db.h, "SELECT 1 FROM entities WHERE entity_id=?1", -1, &s, NULL);
  sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
  yes = sqlite3_step(s) == SQLITE_ROW;
  sqlite3_finalize(s);
  return yes;
}

static char *col(const char *id, const char *expr) {
  char q[256];
  snprintf(q, sizeof q, "SELECT %s FROM entities WHERE entity_id=?1", expr);
  sqlite3_stmt *s; char *v = NULL;
  sqlite3_prepare_v2(g_db.h, q, -1, &s, NULL);
  sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW && sqlite3_column_text(s, 0))
    v = strdup((const char *)sqlite3_column_text(s, 0));
  sqlite3_finalize(s);
  return v;
}

int main(void) {
  assert(db_open(&g_db, NULL, NULL) == 0);

  /* 1. a 法人番号 node and a name node, the name node better mentioned */
  char *byname = es_upsert_entity(&g_db, "company", "アクメ商事");
  char *bynum = es_upsert_entity_ident(&g_db, "company", "アクメ商事株式会社",
                                       "1180301018771", NULL);
  assert(byname && bynum && strcmp(byname, bynum));
  for (int i = 0; i < 3; i++) {
    char item[16]; snprintf(item, sizeof item, "it|%d", i);
    es_add_mention(&g_db, byname, item, "t", "アクメ商事", "body", 0.9, "t");
  }
  assert(es_union_entities(&g_db, byname, bynum) == 1);
  assert(exists(bynum) && !exists(byname) && "the identity-keyed node survives");
  char *k = col(bynum, "norm_key");
  assert(k && !strcmp(k, "jcn:1180301018771"));
  char *cn = col(bynum, "json_extract(properties,'$.corporate_number')");
  assert(cn && !strcmp(cn, "1180301018771"));
  char *mc = col(bynum, "mention_count");
  assert(mc && atoi(mc) == 3 && "the loser's mentions moved");
  free(k); free(cn); free(mc);

  /* 2. two name nodes: more mentions wins; properties are joined */
  char *p1 = es_upsert_entity(&g_db, "place", "梅田");
  char *p2 = es_upsert_entity(&g_db, "place", "梅田駅");
  assert(p1 && p2);
  sqlite3_stmt *s;
  sqlite3_prepare_v2(g_db.h, "UPDATE entities SET properties=?2 WHERE entity_id=?1",
                     -1, &s, NULL);
  sqlite3_bind_text(s, 1, p1, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, "{\"a\":\"from-p1\",\"shared\":\"p1\"}", -1, SQLITE_TRANSIENT);
  sqlite3_step(s); sqlite3_reset(s);
  sqlite3_bind_text(s, 1, p2, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, "{\"b\":\"from-p2\",\"shared\":\"p2\"}", -1, SQLITE_TRANSIENT);
  sqlite3_step(s); sqlite3_finalize(s);
  es_add_mention(&g_db, p2, "x|1", "t", "梅田駅", "body", 0.9, "t");
  assert(es_union_entities(&g_db, p1, p2) == 1);
  assert(exists(p2) && !exists(p1) && "more mentions survives");
  char *a = col(p2, "json_extract(properties,'$.a')");
  char *b = col(p2, "json_extract(properties,'$.b')");
  char *sh = col(p2, "json_extract(properties,'$.shared')");
  assert(a && !strcmp(a, "from-p1") && "the loser's property is kept");
  assert(b && !strcmp(b, "from-p2"));
  assert(sh && !strcmp(sh, "p2") && "the survivor wins a conflict");
  free(a); free(b); free(sh);

  free(byname); free(bynum); free(p1); free(p2);
  db_close(&g_db);
  printf("test_entity_union: ok\n");
  return 0;
}
