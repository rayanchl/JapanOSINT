/* tests/unit/test_entity_review.c — when the resolver may merge two entities
 * (core/entity_review.h).
 *
 *   1. 法人番号: the check digit is enforced, full-width and T-prefixed forms
 *      fold to the same 13 digits.
 *   2. A shared exact identifier read beside each entity corroborates: the
 *      pair is merged and the review row says why and who (auto).
 *   3. No shared identifier: queued as pending, never merged; a person
 *      approves (the union happens) or rejects (nothing changes); a decided
 *      pair is not decided twice.
 *   4. Two companies with different 法人番号: closed as rejected, not merged.
 *   5. An item naming two people and one email corroborates neither.
 *   6. Tenancy: a tenant sees only pairs of shared or its own entities.
 *
 * Offline; a scratch DB (JO_DB). */
#include "../../core/entity_review.c"
#include "core/entitystore.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static db_handle g_db;

static long count_sql(const char *q) {
  sqlite3_stmt *s; long n = -1;
  if (sqlite3_prepare_v2(g_db.h, q, -1, &s, NULL) == SQLITE_OK) {
    if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int64(s, 0);
    sqlite3_finalize(s);
  }
  return n;
}

static int exists(const char *id) {
  sqlite3_stmt *s; int yes = 0;
  sqlite3_prepare_v2(g_db.h, "SELECT 1 FROM entities WHERE entity_id=?1", -1, &s, NULL);
  sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
  yes = sqlite3_step(s) == SQLITE_ROW;
  sqlite3_finalize(s);
  return yes;
}

static char *ent(const char *type, const char *value) {
  char *id = es_upsert_entity(&g_db, type, value);
  assert(id);
  return id;
}

static void mention(const char *id, const char *item) {
  es_add_mention(&g_db, id, item, "test-src", NULL, "body", 0.9, "test");
}

static char *status_of(const char *a, const char *b) {
  if (strcmp(a, b) > 0) { const char *t = a; a = b; b = t; }
  sqlite3_stmt *s; char *v = NULL;
  sqlite3_prepare_v2(g_db.h, "SELECT status||'/'||COALESCE(decided_by,'')"
      " FROM entity_merge_review WHERE entity_a=?1 AND entity_b=?2", -1, &s, NULL);
  sqlite3_bind_text(s, 1, a, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, b, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW) v = strdup((const char *)sqlite3_column_text(s, 0));
  sqlite3_finalize(s);
  return v;
}

int main(void) {
  assert(db_open(&g_db, NULL, NULL) == 0);
  sqlite3_exec(g_db.h, "DELETE FROM entity_merge_review", NULL, NULL, NULL);

  /* 1. 法人番号 (Toyota Motor's: 1180301018771) */
  char cn[14];
  assert(entity_corp_number("1180301018771", cn) && !strcmp(cn, "1180301018771"));
  assert(entity_corp_number("１１８０３０１０１８７７１", cn) && !strcmp(cn, "1180301018771"));
  assert(entity_corp_number("T1180301018771", cn) && !strcmp(cn, "1180301018771"));
  assert(entity_corp_number("1180-3010-18771", cn));
  assert(!entity_corp_number("1180301018772", cn) && "check digit");
  assert(!entity_corp_number("118030101877", cn) && "twelve digits");
  assert(!entity_corp_number("4901234567894", cn) && "a JAN code is not one");
  printf("  法人番号: check digit, width, T prefix: ok\n");

  /* 2. corroborated by a shared email: merged */
  char *p1 = ent("person", "田中太郎"), *p2 = ent("person", "Tanaka Taro");
  char *em = ent("email", "taro@example.jp");
  mention(p1, "item-1"); mention(em, "item-1");
  mention(p2, "item-2"); mention(em, "item-2");
  char why[256];
  assert(entity_corroboration(&g_db, p1, p2, why, sizeof why) == 1);
  assert(strstr(why, "taro@example.jp"));
  assert(entity_merge_decide(&g_db, p1, p2, 0.9, "same", "m1") == ENTITY_DECIDE_MERGED);
  assert(exists(p1) + exists(p2) == 1 && "one survives");
  char *st = status_of(p1, p2);
  assert(st && !strcmp(st, "approved/auto:corroboration"));
  free(st);
  printf("  shared email: merged, recorded as auto: ok\n");

  /* 3. name only: queued, never merged */
  char *p3 = ent("person", "佐藤花子"), *p4 = ent("person", "Sato Hanako");
  mention(p3, "item-3"); mention(p4, "item-4");
  assert(entity_corroboration(&g_db, p3, p4, NULL, 0) == 0);
  assert(entity_merge_decide(&g_db, p3, p4, 0.99, "same name", "m1") == ENTITY_DECIDE_QUEUED);
  assert(exists(p3) && exists(p4));
  assert(entity_merge_decide(&g_db, p4, p3, 0.99, "again", "m1") == ENTITY_DECIDE_QUEUED);
  assert(count_sql("SELECT COUNT(*) FROM entity_merge_review WHERE status='pending'") == 1);
  char *js = merge_review_list(&g_db, "pending", NULL, 0, 0);
  assert(js && strstr(js, "\"total\":1") && strstr(js, "佐藤花子") && strstr(js, "\"model\":\"m1\""));
  free(js);
  assert(merge_review_reject(&g_db, "nope", p4, "u1", NULL) == -1);
  char err[200];
  assert(merge_review_approve(&g_db, p4, p3, "u1", NULL, err, sizeof err) == 0);
  assert(exists(p3) + exists(p4) == 1);
  assert(merge_review_approve(&g_db, p3, p4, "u1", NULL, err, sizeof err) == -2);
  assert(merge_review_reject(&g_db, p3, p4, "u1", NULL) == -2);
  st = status_of(p3, p4);
  assert(st && !strcmp(st, "approved/u1"));
  free(st);
  /* and a decided pair is not reopened by the resolver */
  assert(entity_merge_decide(&g_db, p3, p4, 0.99, "x", "m1") == ENTITY_DECIDE_SKIPPED);

  char *p5 = ent("person", "鈴木一郎"), *p6 = ent("person", "Suzuki Ichiro");
  assert(entity_merge_decide(&g_db, p5, p6, 0.8, NULL, NULL) == ENTITY_DECIDE_QUEUED);
  assert(merge_review_reject(&g_db, p6, p5, "u2", NULL) == 0);
  assert(exists(p5) && exists(p6));
  st = status_of(p5, p6);
  assert(st && !strcmp(st, "rejected/u2"));
  free(st);
  printf("  name only: queued; approve merges, reject keeps both: ok\n");

  /* 4. different 法人番号: rejected */
  char *c1 = ent("company", "トヨタ自動車株式会社"), *c2 = ent("company", "トヨタ自動車九州");
  char *n1 = ent("tax_id", "1180301018771");
  char *n2 = ent("identifier", "T5290001048749");   /* a different, valid number */
  { char t[14]; assert(entity_corp_number("T5290001048749", t)); }
  mention(c1, "item-5"); mention(n1, "item-5");
  mention(c2, "item-6"); mention(n2, "item-6");
  assert(entity_corroboration(&g_db, c1, c2, why, sizeof why) == -1);
  assert(entity_merge_decide(&g_db, c1, c2, 0.95, "same", "m1") == ENTITY_DECIDE_REJECTED);
  assert(exists(c1) && exists(c2));
  st = status_of(c1, c2);
  assert(st && !strcmp(st, "rejected/auto:corp-number"));
  free(st);
  /* the same number written two ways corroborates */
  char *c3 = ent("company", "トヨタ自動車"), *n3 = ent("identifier", "T1180301018771");
  mention(c3, "item-7"); mention(n3, "item-7");
  assert(entity_corroboration(&g_db, c1, c3, why, sizeof why) == 1);
  printf("  法人番号: different numbers reject, one number two ways corroborates: ok\n");

  /* 5. one item, two people, one email: nobody's email */
  char *p7 = ent("person", "山田一郎"), *p8 = ent("person", "Yamada Ichiro");
  char *e2 = ent("email", "info@example.org");
  mention(p7, "item-8"); mention(p8, "item-8"); mention(e2, "item-8");
  assert(entity_corroboration(&g_db, p7, p8, NULL, 0) == 0);
  /* a site's home page is not specific either */
  char *p9 = ent("person", "高橋三郎"), *p10 = ent("person", "Takahashi Saburo");
  char *u = ent("url", "https://www.nhk.or.jp/");
  mention(p9, "item-9"); mention(u, "item-9");
  mention(p10, "item-10"); mention(u, "item-10");
  assert(entity_corroboration(&g_db, p9, p10, NULL, 0) == 0);
  printf("  lists and home pages corroborate nothing: ok\n");

  /* 6. tenancy */
  assert(entity_merge_decide(&g_db, p7, p8, 0.9, NULL, "m1") == ENTITY_DECIDE_QUEUED);
  sqlite3_exec(g_db.h, "UPDATE entity_merge_review SET tenant_a='t1'"
               " WHERE status='pending'", NULL, NULL, NULL);
  js = merge_review_list(&g_db, "pending", "t2", 10, 0);
  assert(js && strstr(js, "\"total\":0"));
  free(js);
  js = merge_review_list(&g_db, "pending", "t1", 10, 0);
  assert(js && strstr(js, "\"total\":1"));
  free(js);
  assert(merge_review_reject(&g_db, p7, p8, "u3", "t2") == -1 && "invisible = not found");
  js = merge_review_list(&g_db, NULL, NULL, 2, 0);
  assert(js && strstr(js, "\"total\":5") && strstr(js, "\"limit\":2"));
  free(js);
  printf("  tenancy and paging: ok\n");

  free(p1); free(p2); free(em); free(p3); free(p4); free(p5); free(p6);
  free(c1); free(c2); free(n1); free(n2); free(c3); free(n3);
  free(p7); free(p8); free(e2); free(p9); free(p10); free(u);
  db_close(&g_db);
  printf("test_entity_review: ok\n");
  return 0;
}
