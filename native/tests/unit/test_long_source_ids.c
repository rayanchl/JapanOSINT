/* test_long_source_ids.c — a source id longer than 63 characters is dispatched
 * as itself, and a manual run of one longer than 79 releases its slot.
 *
 * The dispatcher held ids in char[64]: two ids that share their first 63
 * characters answered for each other (the shorter one ran, and its records
 * were attributed to the one asked for), and any other long id was
 * not_implemented. The manual-run guard held them in char[80]: run_end() never
 * matched the cut copy, so the source stayed claimed until a restart and 16
 * such runs refused every later manual run (measured 2026-12-31: 1,376 pivot
 * ids are longer than 63 characters). Offline: the rows want a domain and are
 * given a name, so no request is made. */
#include "../../core/httpd.c"

#include "core/osint_dispatch.h"
#include "core/intel.h"
#include "lib/hpengine.h"
#include <assert.h>

/* P63 is exactly 63 characters: the old cut of LONG_B is the id of SIBLING. */
#define P63 "T_LONGID_ABCDEFGHIJKLMNOPQRSTUVWXYZ_ABCDEFGHIJKLMNOPQRSTUVWXYZ_"
#define SIBLING P63
#define LONG_B  P63 "REGIONAL_TABLE_TWO"

static const hp_source T_ROWS[] = {
  { .id = SIBLING, .name = "long id sibling", .collector = "test_long_source_ids",
    .category = "test", .record_type = "test-record", .mode = HP_JSON,
    .want = HP_DOMAIN, .url = "http://127.0.0.1:9/a?domain={q}" },
  { .id = LONG_B, .name = "long id", .collector = "test_long_source_ids",
    .category = "test", .record_type = "test-record", .mode = HP_JSON,
    .want = HP_DOMAIN, .url = "http://127.0.0.1:9/b?domain={q}" },
};
HP_REGISTER_TABLE(T_ROWS)

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  assert(strlen(SIBLING) == 63 && strlen(LONG_B) > 79);
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);

  osint_result r = {0};
  intel_sink sink = intel_sink_make(&db, "osint-search", "legacy");
  osint_dispatch(&db, NULL, LONG_B, "Taro Yamada", "name", &sink, &r);
  intel_sink_free(&sink);
  printf("  asked %s\n  ran   %s (%s)\n", LONG_B, r.service, r.outcome_why);
  assert(!strcmp(r.service, LONG_B) && "the id asked for, not its prefix");
  assert(!strcmp(r.outcome_why, "not_asked") && "found and reached, not not_implemented");
  osint_result_free(&r);
  assert(osint_is_implemented(LONG_B));

  for (int i = 0; i < 40; i++) {
    assert(run_begin(LONG_B) == 1 && "the slot was released last time");
    assert(run_begin(LONG_B) == 0 && "single-flight holds while it runs");
    run_end(LONG_B);
  }
  assert(run_begin(SIBLING) == 1);
  run_end(SIBLING);
  printf("  40 manual runs of an 81-character id: claimed and released: ok\n");
  db_close(&db);
  printf("test_long_source_ids: all ok\n");
  return 0;
}
