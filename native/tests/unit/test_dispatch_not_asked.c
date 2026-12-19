/* test_dispatch_not_asked.c — an hpengine pivot given an entity it cannot use
 * asked nothing, and the dispatcher says so (core/osint_dispatch.c reading
 * hp_last_not_asked()).
 *
 * A row that wants a domain, handed a person's name, returns 0 with no request
 * spent. That used to be judged outcome=empty / no_records — "the upstream
 * answered nothing" for a question never put. Pinned: outcome not_obtained,
 * outcome_why "not_asked", success 0, and the engine's reason in `error`;
 * no fetch_log row is written for it (it made no fetch).
 *
 * Offline; a scratch DB (JO_DB). */
#include "core/osint_dispatch.h"
#include "core/intel.h"
#include "core/db.h"
#include "lib/hpengine.h"
#include "third_party/sqlite3.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const hp_source T_ROWS[] = {
  { .id = "T_NOT_ASKED_DOMAIN", .name = "not-asked test row",
    .collector = "test_dispatch_not_asked", .category = "test",
    .record_type = "test-record", .mode = HP_JSON, .want = HP_DOMAIN,
    .url = "http://127.0.0.1:9/lookup?domain={q}" },
};
HP_REGISTER_TABLE(T_ROWS)

static long count_sql(db_handle *db, const char *sql) {
  sqlite3_stmt *s = NULL; long n = -1;
  if (sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) == SQLITE_OK &&
      sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return n;
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);

  osint_result r = {0};
  intel_sink sink = intel_sink_make(&db, "osint-search", "legacy");
  osint_dispatch(&db, NULL, "T_NOT_ASKED_DOMAIN", "Taro Yamada", "name", &sink, &r);
  intel_sink_free(&sink);

  printf("  outcome=%s why=%s success=%d error=%s hosts=%d\n",
         r.outcome ? r.outcome : "(null)", r.outcome_why, r.success,
         r.error ? r.error : "(null)", r.hosts);
  assert(r.success == 0);
  assert(r.hosts == 0 && "no request was spent");
  assert(r.outcome && !strcmp(r.outcome, "not_obtained") && "not asked is not empty");
  assert(!strcmp(r.outcome_why, "not_asked"));
  assert(r.error && !strncmp(r.error, "not_asked: ", 11) && "the engine's reason, in-band");
  assert(count_sql(&db, "SELECT COUNT(*) FROM fetch_log WHERE source_id='T_NOT_ASKED_DOMAIN'") == 0
         && "no fetch was made, so no fetch_log row");
  osint_result_free(&r);
  printf("  a wrong-shaped entity: not_obtained / not_asked with the reason: ok\n");

  db_close(&db);
  printf("test_dispatch_not_asked: all ok\n");
  return 0;
}
