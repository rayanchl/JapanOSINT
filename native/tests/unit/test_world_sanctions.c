/* tests/unit/test_world_sanctions.c — core/sanctions.c, the OFAC SDN screen.
 *
 * Ported from the stale Node port's server/test/world-places.test.js
 * (sanctions + crosscheck cases), which ported OSIRIS's design: confidence
 * tiers identifier > exact > strong > possible, review=true unless
 * identifier, a vessel matched on name alone always "possible", legal-form vs
 * descriptor words, short-word cap, substring hits kept at their real score,
 * wallets skipped, and a screen with no list is an error, never "clear". */
#include "../../core/sanctions.c"
#include "../../core/db.h"
#include <assert.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

static const char *SDN_CSV =
  "\"id\",\"schema\",\"name\",\"aliases\",\"birth_date\",\"countries\",\"addresses\",\"identifiers\",\"sanctions\",\"phones\",\"emails\",\"program_ids\",\"dataset\",\"first_seen\",\"last_seen\",\"last_change\"\n"
  "\"NK-1\",\"Vessel\",\"Nurkez\",\"\",\"\",\"pa\",\"\",\"352002470;3E2311;IMO9253325\",\"RUSSIA-EO14024\",\"\",\"\",\"US-RUSHAR\",\"SDN\",\"2025-01-10\",\"2026-12-06\",\"2026-01-06\"\n"
  "\"NK-2\",\"Organization\",\"Acme Shadow Holdings Co., Ltd.\",\"Acme Shadow;AS Holdings\",\"\",\"ir\",\"\",\"\",\"SDGT\",\"\",\"\",\"US-TERR\",\"SDN\",\"2024-01-01\",\"2026-12-06\",\"2026-01-06\"\n"
  "\"NK-3\",\"Person\",\"John \"\"Jack\"\" Doe\",\"Jack Doe\",\"\",\"ru\",\"\",\"\",\"SDGT\",\"\",\"\",\"US-TERR\",\"SDN\",\"2024-01-01\",\"2026-12-06\",\"2026-01-06\"\n"
  "\"NK-4\",\"CryptoWallet\",\"0xdeadbeef\",\"\",\"\",\"\",\"\",\"\",\"SDGT\",\"\",\"\",\"US-TERR\",\"SDN\",\"2024-01-01\",\"2026-12-06\",\"2026-01-06\"\n";

static const cJSON *first(cJSON *r) {
  return cJSON_GetArrayItem(cJSON_GetObjectItem(r, "matches"), 0);
}
static const char *fs(const cJSON *m, const char *a, const char *b) {
  const cJSON *x = cJSON_GetObjectItem(m, a);
  if (b) x = cJSON_GetObjectItem(x, b);
  return cJSON_GetStringValue(x);
}
static double fscore(const cJSON *m) { return cJSON_GetNumberValue(cJSON_GetObjectItem(m, "score")); }
static int nmatch(cJSON *r) { return cJSON_GetArraySize(cJSON_GetObjectItem(r, "matches")); }

static cJSON *S(const char *q, const char *schema) {
  int st = 0; const char *err = NULL;
  return sanctions_search(q, schema, 25, &st, &err);
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);

  printf("-- scoring\n");
  ok(sanctions_name_score("Acme Shadow Holdings Limited", "Acme Shadow Holdings Co., Ltd.") == 1,
     "legal-form words aside: one name (1)");
  ok(fabs(sanctions_name_score("Acme Shadow Holdings", "Acme Shadow Shipping") - 0.93) < 1e-9,
     "equal only once a descriptor is dropped: 0.93 (maybe another entity)");
  ok(sanctions_name_score("Sun Trading", "Sun Group") <= 0.85, "one short word carries it: capped at 0.85");
  ok(sanctions_name_score("John M Doe", "John Doe") < 1, "a middle initial is not a legal form");
  ok(sanctions_name_score("Toyota Motor", "Acme Shadow") < 0.5, "unrelated names score low");
  ok(!strcmp(sanctions_confidence("imo", 1, "Vessel"), "identifier"), "IMO -> identifier");
  ok(!strcmp(sanctions_confidence("exact", 1, "Vessel"), "possible"), "vessel by name -> possible");
  ok(!strcmp(sanctions_confidence("exact", 1, "Organization"), "exact"), "org exact -> exact");
  ok(!strcmp(sanctions_confidence("fuzzy", 0.93, "Person"), "strong"), "0.93 -> strong");

  printf("-- no list: not screened, never clear\n");
  {
    /* No list has been set and the fetch is refused offline: a 502 error. */
    g_sdn_url = "http://127.0.0.1:9/targets.simple.csv";   /* refused: private */
    int st = 0; const char *err = NULL;
    cJSON *r = sanctions_search("Nurkez", NULL, 25, &st, &err);
    if (r) { ok(0, "screen without a list returned a result"); cJSON_Delete(r); }
    else ok(st == 502 && err && strstr(err, "not screened"), "502 + 'not screened' when the list is unavailable");
  }

  printf("-- index\n");
  ok(sanctions_index_set_csv("not,a,list\n1,2,3\n") == -1, "a CSV without a name column is refused");
  ok(sanctions_index_set_csv(SDN_CSV) == 3, "three entries indexed, the wallet skipped");

  printf("-- search\n");
  cJSON *r = S("nurkez", NULL);
  ok(r && !strcmp(fs(first(r), "sdn", "name"), "Nurkez") && !strcmp(fs(first(r), "sdn", "type"), "Vessel")
     && fscore(first(r)) == 1, "name -> Nurkez, Vessel, score 1");
  ok(r && !strcmp(fs(first(r), "confidence", NULL), "possible") &&
     cJSON_IsTrue(cJSON_GetObjectItem(first(r), "review")),
     "an exact vessel NAME is only a lead (possible, review)");
  ok(r && strstr(cJSON_GetStringValue(cJSON_GetObjectItem(r, "note")), "leads for review, not findings"),
     "note: leads for review, not findings");
  cJSON_Delete(r);
  r = S("IMO 9253325", NULL);
  ok(r && !strcmp(fs(first(r), "how", NULL), "imo") && !strcmp(fs(first(r), "confidence", NULL), "identifier")
     && cJSON_IsFalse(cJSON_GetObjectItem(first(r), "review")), "IMO -> identifier, review false");
  cJSON_Delete(r);
  r = S("9253325", NULL);
  ok(r && !strcmp(fs(first(r), "sdn", "id"), "NK-1"), "seven bare digits read as IMO");
  cJSON_Delete(r);
  r = S("352002470", NULL);
  ok(r && !strcmp(fs(first(r), "how", NULL), "mmsi"), "nine digits -> MMSI");
  cJSON_Delete(r);
  r = S("Acme Shadow Holdings Limited", NULL);
  ok(r && !strcmp(fs(first(r), "sdn", "id"), "NK-2") && fscore(first(r)) == 1 &&
     !strcmp(fs(first(r), "confidence", NULL), "exact") && cJSON_IsTrue(cJSON_GetObjectItem(first(r), "review")),
     "company-form words aside: exact, still review");
  cJSON_Delete(r);
  r = S("Acme Shadw", NULL);
  ok(r && !strcmp(fs(first(r), "sdn", "id"), "NK-2") && fscore(first(r)) > 0.8 && fscore(first(r)) < 1,
     "a typo finds it at 0.8 < score < 1");
  cJSON_Delete(r);
  r = S("John Jack Doe", NULL);
  ok(r && !strcmp(fs(first(r), "sdn", "id"), "NK-3"), "quoted nickname normalised away");
  cJSON_Delete(r);
  r = S("0xdeadbeef", NULL);
  ok(r && nmatch(r) == 0, "wallets are not screened as names");
  cJSON_Delete(r);
  r = S("nurkez", "Person");
  ok(r && nmatch(r) == 0, "schema filter");
  cJSON_Delete(r);
  r = S("Shadow", NULL);
  {
    int ok_real = 1;
    const cJSON *m;
    cJSON_ArrayForEach(m, cJSON_GetObjectItem(r, "matches"))
      if (!strcmp(fs(m, "how", NULL), "substring") && fscore(m) >= 0.75) ok_real = 0;
    ok(r && nmatch(r) >= 1 && ok_real, "substring hits keep their real (low) score, not lifted to the threshold");
  }
  cJSON_Delete(r);
  {
    int st = 0; const char *err = NULL;
    ok(!sanctions_search("ab", NULL, 25, &st, &err) && st == 400, "query < 3 chars -> 400");
    ok(!sanctions_search("abcd", "Bogus", 25, &st, &err) && st == 400, "unknown schema -> 400");
  }

  printf("-- crosscheck over stored vessels and filers\n");
  setenv("JO_SINK_BATCH", "1", 1);
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  char *e = NULL;
  assert(sqlite3_exec(db.h, "DELETE FROM intel_items", NULL, NULL, &e) == SQLITE_OK);
  const char *ins =
    "INSERT INTO intel_items(uid,source_id,title,author,fetched_at,properties) VALUES"
    "('t1','maritime-ais','EVER GIVEN',NULL,strftime('%Y-%m-%dT%H:%M:%SZ','now'),'{\"name\":\"EVER GIVEN\",\"mmsi\":\"353136000\",\"imo\":\"9811000\"}'),"
    "('t2','maritime-ais','Some Ship',NULL,strftime('%Y-%m-%dT%H:%M:%SZ','now'),'{\"name\":\"Some Ship\",\"mmsi\":\"352002470\"}'),"
    "('t3','maritime-ais','NURKEZ',NULL,strftime('%Y-%m-%dT%H:%M:%SZ','now'),'{\"vessel_name\":\"NURKEZ\"}'),"
    "('t4','maritime-ais','old',NULL,'2020-01-01T00:00:00Z','{\"name\":\"Nurkez\",\"imo\":\"9253325\"}'),"
    "('t5','edinet-filings','x','Acme Shadow Holdings Co., Ltd.',strftime('%Y-%m-%dT%H:%M:%SZ','now'),'{}'),"
    "('t6','edinet-filings','y','Toyota Motor',strftime('%Y-%m-%dT%H:%M:%SZ','now'),'{}')";
  ok(sqlite3_exec(db.h, ins, NULL, NULL, &e) == SQLITE_OK, "fixture rows inserted");
  int st = 0; const char *err = NULL;
  cJSON *x = sanctions_crosscheck(&db, "Jack Doe, Nobody Special", 0.92, NULL, 7, &st, &err);
  ok(x != NULL, "crosscheck answers");
  if (x) {
    const cJSON *chk = cJSON_GetObjectItem(x, "checked");
    ok(cJSON_GetNumberValue(cJSON_GetObjectItem(cJSON_GetObjectItem(chk, "vessels"), "subjects")) == 3,
       "three distinct recent vessels screened (the 2020 row is outside the window)");
    ok(cJSON_GetNumberValue(cJSON_GetObjectItem(chk, "edinet-filings")) == 2, "two filers screened");
    ok(cJSON_GetNumberValue(cJSON_GetObjectItem(chk, "names")) == 2, "two extra names screened");
    int v_mmsi = 0, v_name = 0, v_imo_old = 0, ed = 0, names = 0, other = 0;
    const cJSON *m;
    cJSON_ArrayForEach(m, cJSON_GetObjectItem(x, "matches")) {
      const char *src = fs(m, "source", NULL), *how = fs(m, "how", NULL);
      if (!strcmp(src, "vessels") && !strcmp(how, "mmsi")) v_mmsi++;
      else if (!strcmp(src, "vessels") && !strcmp(how, "name") &&
               !strcmp(fs(m, "confidence", NULL), "possible")) v_name++;
      else if (!strcmp(src, "vessels") && !strcmp(how, "imo")) v_imo_old++;
      else if (!strcmp(src, "edinet-filings") && !strcmp(fs(m, "sdn", "id"), "NK-2")) ed++;
      else if (!strcmp(src, "names") && !strcmp(fs(m, "sdn", "id"), "NK-3")) names++;
      else other++;
    }
    ok(v_mmsi == 1, "a sanctioned MMSI under a new name: identifier match");
    ok(v_name == 1, "vessel by name only: possible");
    ok(v_imo_old == 0, "rows outside the window are not read");
    ok(ed == 1, "EDINET filer matched NK-2");
    ok(names == 1, "extra name matched NK-3 only");
    ok(other == 0, "no other matches");
    ok(!strcmp(fs(cJSON_GetArrayItem(cJSON_GetObjectItem(x, "matches"), 0), "confidence", NULL), "identifier"),
       "identifier matches rank first");
    ok(strstr(cJSON_GetStringValue(cJSON_GetObjectItem(x, "note")), "leads for review") != NULL,
       "crosscheck note carried");
    cJSON_Delete(x);
  }
  db_close(&db);

  printf(g_fail ? "\n%d FAILED\n" : "\nall passed\n", g_fail);
  return g_fail ? 1 : 0;
}
