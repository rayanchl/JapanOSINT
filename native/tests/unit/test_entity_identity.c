/* test_entity_identity.c — what an entity node IS (2026-12-13, owner's
 * decision: companies keyed on 法人番号; a person never one node on a name
 * alone). core/entitystore.c es_upsert_entity_ident / es_identity_key.
 *
 * Holds:
 *   1. a company with a 法人番号 is keyed on it: two spellings with the same
 *      number are one node; the same name with no number is another; the
 *      number is stated in properties;
 *   2. a person with an identifier is keyed on name AND identifier: two
 *      田中太郎 with different emails are two nodes;
 *   3. a person with none is the name's node, and says so
 *      (properties.identity = "name_only");
 *   4. a node written before this (properties '{}') gets the statement the
 *      next time it is named, and keeps its id. */
#include "../../core/entitystore.h"
#include "../../core/db.h"
#include "../../third_party/sqlite3.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *props_of(db_handle *db, const char *id) {
  sqlite3_stmt *s;
  char *r = NULL;
  assert(sqlite3_prepare_v2(db->h, "SELECT properties FROM entities WHERE entity_id=?1",
                            -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW && sqlite3_column_text(s, 0))
    r = strdup((const char *)sqlite3_column_text(s, 0));
  sqlite3_finalize(s);
  return r ? r : strdup("");
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);

  /* 1. 法人番号 (Toyota Motor Corporation's, check digit valid) */
  char *c1 = es_upsert_entity_ident(&db, "company", "トヨタ自動車株式会社", "1180301018771", NULL);
  char *c2 = es_upsert_entity_ident(&db, "company", "TOYOTA MOTOR CORPORATION", "T1180301018771", NULL);
  char *c3 = es_upsert_entity_ident(&db, "company", "１１８０３０１０１８７７１", NULL, NULL);
  char *c4 = es_upsert_entity_ident(&db, "company", "トヨタ自動車株式会社", NULL, NULL);
  char *c5 = es_upsert_entity_ident(&db, "company", "トヨタ自動車株式会社", "1180301018772", NULL); /* bad check digit */
  assert(c1 && c2 && c3 && c4 && c5);
  assert(!strcmp(c1, c2) && "same 法人番号, two spellings: one node");
  assert(!strcmp(c1, c3) && "the number as the value: the same node");
  assert(strcmp(c1, c4) && "a name without a number is not keyed on one");
  assert(!strcmp(c4, c5) && "an invalid number is no number");
  char *p = props_of(&db, c1);
  assert(strstr(p, "\"corporate_number\":\"1180301018771\""));
  free(p);
  printf("  companies are keyed on a valid 法人番号: ok\n");

  /* 2, 3. persons */
  char *a = es_upsert_entity_ident(&db, "person", "田中太郎", "taro@example.com", NULL);
  char *b = es_upsert_entity_ident(&db, "person", "田中太郎", "tanaka@example.org", NULL);
  char *a2 = es_upsert_entity_ident(&db, "person", "田中太郎", "ＴＡＲＯ@example.com", NULL);
  char *n1 = es_upsert_entity(&db, "person", "田中太郎");
  char *n2 = es_upsert_entity_ident(&db, "person", "田中太郎", "", NULL);
  assert(a && b && a2 && n1 && n2);
  assert(strcmp(a, b) && "two identifiers, two people");
  assert(!strcmp(a, a2) && "the identifier is folded (width, case) like a name");
  assert(strcmp(a, n1) && strcmp(b, n1) && "the bare name is neither person");
  assert(!strcmp(n1, n2) && "the bare name is one node");
  p = props_of(&db, n1);
  assert(strstr(p, "\"identity\":\"name_only\""));
  free(p);
  p = props_of(&db, a);
  assert(strstr(p, "\"identity\":\"name+identifier\""));
  free(p);
  printf("  a person is keyed on name+identifier; a bare name says it is one: ok\n");

  /* 4. a pre-identity node is told what it is, and keeps its id */
  assert(sqlite3_exec(db.h, "INSERT INTO entities (entity_id,type,canonical,norm_key,"
    "aliases_json,properties,mention_count,first_seen_at,last_seen_at)"
    " VALUES ('ent_legacy0000000001','person','山田花子','山田花子','[]','{}',0,"
    "datetime('now'),datetime('now'))", NULL, NULL, NULL) == SQLITE_OK);
  char *l = es_upsert_entity(&db, "person", "山田花子");
  assert(l && !strcmp(l, "ent_legacy0000000001"));
  p = props_of(&db, l);
  assert(strstr(p, "name_only"));
  free(p);
  printf("  a node written before identity keys is told what it is: ok\n");

  free(c1); free(c2); free(c3); free(c4); free(c5);
  free(a); free(b); free(a2); free(n1); free(n2); free(l);
  db_close(&db);
  printf("test_entity_identity: ok\n");
  return 0;
}
