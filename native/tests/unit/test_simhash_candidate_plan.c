/* test_simhash_candidate_plan.c — the near-duplicate candidate lookup is a
 * handful of primary-key seeks, not a scan of the tenant.
 *
 * CAND_SQL runs inside the sink's write transaction for every clusterable
 * record (core/intel.c batch_flush → simhash_on_item_segmented). Written as
 * `i.tenant_id=?5`, SQLite's planner chose idx_intel_items_tenant_tsnorm and
 * walked EVERY row of the tenant testing `uid IN (…)`, stopping only at the
 * LIMIT — which a novel record never reaches. Measured 2026-12-07 on a
 * 158,266-row scheduler database: 25 ms a lookup against 1 ms by the uid
 * index, the cost growing with the corpus, and the simhash transaction held
 * 82% of all write-lock time in a 64-worker scheduler run (121 s of 148 s).
 *
 * Holds:
 *   1. the plan reaches intel_items by its uid index and not by any tenant
 *      index (fails against the old `i.tenant_id=?5`);
 *   2. the tenant filter still holds: a near-duplicate in another tenant is
 *      not a candidate, the ones in the tenant are, and the row itself is not.
 */
#include "../../core/simhash.c"
#include "../../core/db.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static db_handle db;

static void add(const char *uid, const char *tenant, long long fp) {
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(db.h,
    "INSERT INTO intel_items(uid,source_id,fetched_at,tenant_id,simhash)"
    " VALUES(?1,'t-sh-plan','2026-12-07T00:00:00.000Z',?2,?3)", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, tenant, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(s, 3, fp);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
  bands_write(db.h, uid, (uint64_t)fp);
}

static void bind_cand(sqlite3_stmt *s, uint64_t fp, const char *tenant, const char *self) {
  for (int i = 0; i < SIMHASH_BANDS; i++) sqlite3_bind_int(s, i + 1, band_val(fp, i));
  sqlite3_bind_text(s, 5, tenant, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 6, self, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(s, 7, SIMHASH_MAX_CANDIDATES);
}

int main(void) {
  if (!getenv("JO_DB")) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  assert(db_open(&db, NULL, NULL) == 0);
  simhash_ensure_schema(&db);

  /* Enough unrelated rows in the tenant that a tenant walk is a real walk. */
  sqlite3_exec(db.h, "BEGIN", NULL, NULL, NULL);
  char uid[64];
  for (int i = 0; i < 3000; i++) {
    snprintf(uid, sizeof uid, "t-sh-plan|bg%d", i);
    add(uid, "legacy", (long long)(0x0101010101010101ULL * (uint64_t)(i % 97 + 3)) ^ i);
  }
  const uint64_t fp = 0x123456789abcdef0ULL;
  add("t-sh-plan|self",  "legacy", (long long)fp);
  add("t-sh-plan|near1", "legacy", (long long)(fp ^ 0x1ULL));          /* bands 1-3 equal */
  add("t-sh-plan|near2", "legacy", (long long)(fp ^ 0x10000ULL));      /* bands 0,2,3 equal */
  add("t-sh-plan|other", "ws-other", (long long)(fp ^ 0x2ULL));        /* another tenant */
  sqlite3_exec(db.h, "COMMIT", NULL, NULL, NULL);

  /* 1. the plan */
  char eqp[2048];
  snprintf(eqp, sizeof eqp, "EXPLAIN QUERY PLAN %s", CAND_SQL);
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(db.h, eqp, -1, &s, NULL) == SQLITE_OK);
  bind_cand(s, fp, "legacy", "t-sh-plan|self");
  int by_uid = 0, by_tenant = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    const char *d = (const char *)sqlite3_column_text(s, 3);
    printf("    plan: %s\n", d ? d : "");
    if (d && strstr(d, "SEARCH i ") && strstr(d, "(uid=?)")) by_uid = 1;
    if (d && strstr(d, " i ") && strstr(d, "tenant")) by_tenant = 1;
  }
  sqlite3_finalize(s);
  assert(by_uid && !by_tenant);
  printf("  the candidate lookup reaches intel_items by uid, not by tenant: ok\n");

  /* 2. the answer */
  assert(sqlite3_prepare_v2(db.h, CAND_SQL, -1, &s, NULL) == SQLITE_OK);
  bind_cand(s, fp, "legacy", "t-sh-plan|self");
  int n1 = 0, n2 = 0, nother = 0, nself = 0, n = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    const char *u = (const char *)sqlite3_column_text(s, 0);
    n++;
    if (!strcmp(u, "t-sh-plan|near1")) n1++;
    if (!strcmp(u, "t-sh-plan|near2")) n2++;
    if (!strcmp(u, "t-sh-plan|other")) nother++;
    if (!strcmp(u, "t-sh-plan|self"))  nself++;
  }
  sqlite3_finalize(s);
  assert(n1 == 1 && n2 == 1 && nother == 0 && nself == 0);
  printf("  both near rows of the tenant are candidates, the other tenant's and the row itself are not (%d rows): ok\n", n);

  /* 3 (2026-12-13). A degenerate bucket: more candidates than the cap. The
   * lookup is in uid order (the same rows examined every time), and the
   * bound that decided the row's cluster is recorded beside it — the
   * candidate cap, and here the merge cap too — then cleared by a join that
   * is not bounded. */
  const uint64_t fp2 = 0x0f0f0f0f0f0f0f0fULL;
  sqlite3_exec(db.h, "BEGIN", NULL, NULL, NULL);
  for (int i = 0; i < SIMHASH_MAX_CANDIDATES + 5; i++) {
    snprintf(uid, sizeof uid, "t-sh-cap|%04d", (i * 37) % (SIMHASH_MAX_CANDIDATES + 5));
    add(uid, "legacy", (long long)fp2);
  }
  add("t-sh-cap|new", "legacy", (long long)fp2);
  sqlite3_exec(db.h, "COMMIT", NULL, NULL, NULL);
  assert(sqlite3_prepare_v2(db.h, CAND_SQL, -1, &s, NULL) == SQLITE_OK);
  bind_cand(s, fp2, "legacy", "t-sh-cap|new");
  char prev[64] = "";
  int ordered = 1, got = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    const char *u = (const char *)sqlite3_column_text(s, 0);
    if (prev[0] && strcmp(prev, u) >= 0) ordered = 0;
    snprintf(prev, sizeof prev, "%s", u);
    got++;
  }
  sqlite3_finalize(s);
  assert(ordered && got == SIMHASH_MAX_CANDIDATES);
  assert(!strcmp(prev, "t-sh-cap|0255"));            /* the first 256 by uid */
  sqlite3_exec(db.h, "BEGIN", NULL, NULL, NULL);
  join_cluster(db.h, "t-sh-cap|new", "legacy", fp2);
  sqlite3_exec(db.h, "COMMIT", NULL, NULL, NULL);
  char why[256];
  int nb = simhash_cluster_truncated(&db, "t-sh-cap|new", why, sizeof why);
  printf("    bounded: %d — %s\n", nb, why);
  assert(nb == 2 && strstr(why, "candidates") && strstr(why, "bridged"));
  /* the same row joined again with an ordinary bucket: the record goes */
  sqlite3_exec(db.h, "BEGIN", NULL, NULL, NULL);
  join_cluster(db.h, "t-sh-cap|new", "legacy", fp ^ 0x4ULL);
  sqlite3_exec(db.h, "COMMIT", NULL, NULL, NULL);
  assert(simhash_cluster_truncated(&db, "t-sh-cap|new", why, sizeof why) == 0 && !why[0]);
  printf("  a capped lookup is in uid order and the bound is recorded beside the row, then cleared: ok\n");

  db_close(&db);
  printf("\nall passed\n");
  return 0;
}
