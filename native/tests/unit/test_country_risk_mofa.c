/* tests/unit/test_country_risk_mofa.c — Japan MOFA risk levels in the
 * country-risk record (core/country_risk.c, 2026-12-11).
 *
 * WHAT IS BEING PROTECTED.
 *   1. A MOFA country number maps to ISO 3166 only through the stored GeoNames
 *      countryInfo `phone` column, and only when exactly one country carries
 *      that code ("0856" -> 856 -> LA; "1242" -> 1-242 -> BS).
 *   2. A shared code ("0007": +7 is RU and KZ) is NOT guessed: unmapped and
 *      counted. A code no country carries ("9007") is counted too.
 *   3. The newest notice wins, and its value is the highest flagged level.
 *   4. A notice naming several countries is not attributed, and is counted.
 *   5. Without countryInfo rows nothing is mapped (no built-in table). */
#include "core/country_risk.h"
#include "core/db.h"
#include "third_party/sqlite3.h"
#include "third_party/cJSON.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void ins(sqlite3 *h, const char *uid, const char *src, const char *rt, const char *props) {
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(h,
    "INSERT OR REPLACE INTO intel_items(uid,source_id,title,fetched_at,record_type,properties)"
    " VALUES(?1,?2,?1,'2026-12-11T00:00:00Z',?3,?4)", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 2, src, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 3, rt, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 4, props, -1, SQLITE_STATIC);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
}

#define MOFA "JO40_JPNAT_MOFA_OVERSEAS_SAFETY_ALL"

static cJSON *feat(cJSON *fs, const char *cc) {
  cJSON *f;
  cJSON_ArrayForEach(f, fs) {
    cJSON *p = cJSON_GetObjectItem(f, "properties");
    if (!strcmp(cJSON_GetObjectItem(p, "country_iso2")->valuestring, cc)) return p;
  }
  return NULL;
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  assert(dbp && "run.sh sets JO_DB to a scratch database");
  db_handle db;
  if (db_open(&db, dbp, NULL) != 0) return 2;
  int fails = 0;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)
  sqlite3_exec(db.h, "DELETE FROM intel_items WHERE source_id IN ('" MOFA "','world-geonames-places')",
               NULL, NULL, NULL);

  /* 5. notices but no countryInfo: nothing mapped */
  ins(db.h, "m-la-old", MOFA, "overseas-safety-notice",
      "{\"infoType\":\"T40\",\"country.cd\":\"0856\",\"country.name\":\"ラオス\","
      "\"leaveDate\":\"2025/01/01 00:00:00\",\"riskLevel1\":\"1\",\"riskLevel2\":\"1\","
      "\"riskLevel3\":\"1\",\"riskLevel4\":\"0\"}");
  cr_stats st;
  cJSON *fs = cr_build(&db, &st);
  CHECK(fs && st.phone_codes == 0 && st.mofa_mapped == 0 && !feat(fs, "LA"),
        "5: no stored countryInfo -> no MOFA notice is placed (no built-in table)");
  cJSON_Delete(fs);

  /* GeoNames countryInfo rows as world_places.c stores them */
  ins(db.h, "gn-la", "world-geonames-places", "geonames-country", "{\"iso\":\"LA\",\"phone\":\"856\"}");
  ins(db.h, "gn-bs", "world-geonames-places", "geonames-country", "{\"iso\":\"BS\",\"phone\":\"+1-242\"}");
  ins(db.h, "gn-do", "world-geonames-places", "geonames-country", "{\"iso\":\"DO\",\"phone\":\"+1-809 and 1-829\"}");
  ins(db.h, "gn-ru", "world-geonames-places", "geonames-country", "{\"iso\":\"RU\",\"phone\":\"7\"}");
  ins(db.h, "gn-kz", "world-geonames-places", "geonames-country", "{\"iso\":\"KZ\",\"phone\":\"7\"}");

  ins(db.h, "m-la-new", MOFA, "overseas-safety-notice",
      "{\"infoType\":\"T40\",\"country.cd\":\"0856\",\"country.name\":\"ラオス\","
      "\"leaveDate\":\"2026/11/04 10:00:00\",\"riskLevel1\":\"1\",\"riskLevel2\":\"1\","
      "\"riskLevel3\":\"0\",\"riskLevel4\":\"0\"}");
  ins(db.h, "m-bs", MOFA, "overseas-safety-notice",
      "{\"infoType\":\"T40\",\"country.cd\":\"1242\",\"leaveDate\":\"2026/10/01 10:00:00\","
      "\"riskLevel1\":\"0\",\"riskLevel2\":\"0\",\"riskLevel3\":\"0\",\"riskLevel4\":\"0\"}");
  ins(db.h, "m-do", MOFA, "overseas-safety-notice",
      "{\"infoType\":\"T40\",\"country.cd\":\"1829\",\"leaveDate\":\"2026/10/01 10:00:00\","
      "\"riskLevel1\":\"1\",\"riskLevel2\":\"0\",\"riskLevel3\":\"0\",\"riskLevel4\":\"0\"}");
  ins(db.h, "m-kz", MOFA, "overseas-safety-notice",
      "{\"infoType\":\"T40\",\"country.cd\":\"0007\",\"country.name\":\"カザフスタン\","
      "\"leaveDate\":\"2026/10/01 10:00:00\",\"riskLevel1\":\"1\"}");
  ins(db.h, "m-ru", MOFA, "overseas-safety-notice",
      "{\"infoType\":\"T40\",\"country.cd\":\"9007\",\"country.name\":\"ロシア\","
      "\"leaveDate\":\"2026/10/01 10:00:00\",\"riskLevel4\":\"1\"}");
  ins(db.h, "m-multi", MOFA, "overseas-safety-notice",
      "{\"infoType\":\"T40\",\"country.cd\":\"0856\",\"country.cd.1\":\"0066\","
      "\"leaveDate\":\"2026/12/01 10:00:00\",\"riskLevel4\":\"1\"}");
  ins(db.h, "m-inf", MOFA, "overseas-safety-notice",
      "{\"infoType\":\"T81\",\"country.cd\":\"0856\",\"leaveDate\":\"2026/12/02 10:00:00\","
      "\"riskLevel4\":\"1\"}");

  fs = cr_build(&db, &st);
  printf("  measured: notices %ld, mapped %d, shared %d, no-code %d, multi %d, phone codes %d\n",
         st.mofa_rows, st.mofa_mapped, st.mofa_shared_code, st.mofa_no_code,
         st.mofa_multi_country, st.phone_codes);
  cJSON *la = feat(fs, "LA"), *bs = feat(fs, "BS"), *dop = feat(fs, "DO");
  CHECK(la && cJSON_GetObjectItem(la, "mofa_risk_level")->valuedouble == 2,
        "1+3: 0856 -> LA; the newest notice wins; value = highest flagged level (2)");
  cJSON *li = la ? cJSON_GetObjectItem(cJSON_GetObjectItem(la, "indicators"), "mofa_risk_level") : NULL;
  CHECK(li && !strcmp(cJSON_GetObjectItem(li, "record_uid")->valuestring, "m-la-new") &&
        strstr(cJSON_GetObjectItem(li, "note")->valuestring, "levels flagged: 1,2"),
        "3: the record names its notice and the levels it flagged");
  CHECK(bs && cJSON_GetObjectItem(bs, "mofa_risk_level")->valuedouble == 0,
        "1: 1242 -> 1-242 -> BS; a notice that flags none is level 0");
  CHECK(dop && cJSON_GetObjectItem(dop, "mofa_risk_level")->valuedouble == 1,
        "1: the second code of \"1-809 and 1-829\" is read");
  CHECK(!feat(fs, "KZ") && !feat(fs, "RU") && st.mofa_shared_code == 1 && st.mofa_no_code == 1,
        "2: shared +7 and unknown 9007 are not guessed, and are counted");
  CHECK(st.mofa_multi_country == 1, "4: a notice naming several countries is counted, not attributed");
  CHECK(st.mofa_rows == 7, "only T40 risk notices are read (the T81 infection notice is not)");
  cJSON_Delete(fs);

  sqlite3_exec(db.h, "DELETE FROM intel_items WHERE source_id IN ('" MOFA "','world-geonames-places')",
               NULL, NULL, NULL);
  db_close(&db);
  printf("%s\n", fails ? "FAILED" : "all passed");
  return fails ? 1 : 0;
}
