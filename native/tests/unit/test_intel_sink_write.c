/* test_intel_sink_write.c — what the sink writes, and what it no longer
 * rewrites.
 *
 * Holds:
 *   1. an UNCHANGED re-fetch writes only last_seen_at: fetched_at, the FTS row
 *      (rowid AND the `keywords` translate.c put there) and the uid_map are
 *      untouched, and emit() returns 0 (not new) — so no alert fires;
 *   2. it still counts in `stored` (distinct uids), exactly as a full write;
 *   3. a CHANGED re-fetch is a full write: new fetched_at, new FTS row, new
 *      content hash, and the new text is searchable;
 *   4. a row whose FTS row went missing is re-indexed by the next re-fetch even
 *      when its content is unchanged (the self-heal the full write gave);
 *   5. an unchanged re-fetch does not make the row eligible for the embedding
 *      pod's delta walk again (it keys on fetched_at, which no longer moves);
 *   6. two remote_keys longer than the uid buffer that share their first 600
 *      bytes get DIFFERENT uids (they used to truncate onto one), the uid is
 *      deterministic, and it ends in '#' + 64 hex;
 *   7. a long key that would be cut inside a multibyte character leaves a
 *      valid UTF-8 prefix;
 *   8. the sink's cached statements are finalized by intel_sink_free(): the
 *      connection then closes cleanly with sqlite3_close (not _v2). */
#include "../../core/intel.c"
#include "../../core/db.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static db_handle db;

static void sql(const char *q) {
  char *e = NULL;
  if (sqlite3_exec(db.h, q, NULL, NULL, &e) != SQLITE_OK) {
    fprintf(stderr, "sql failed: %s\n  %s\n", e ? e : "?", q);
    exit(1);
  }
}

static char *text1(const char *q, const char *uid) {
  sqlite3_stmt *s; char *r = NULL;
  assert(sqlite3_prepare_v2(db.h, q, -1, &s, NULL) == SQLITE_OK);
  if (uid) sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW && sqlite3_column_type(s, 0) != SQLITE_NULL)
    r = strdup((const char *)sqlite3_column_text(s, 0));
  sqlite3_finalize(s);
  return r;
}

static long long int1(const char *q, const char *uid) {
  sqlite3_stmt *s; long long r = -1;
  assert(sqlite3_prepare_v2(db.h, q, -1, &s, NULL) == SQLITE_OK);
  if (uid) sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW) r = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return r;
}

static int put(intel_sink *k, const char *key, const char *title, const char *body) {
  intel_item it = {0};
  it.remote_key = key; it.title = title; it.body = body;
  it.record_type = "observation"; it.properties_json = "{\"n\":1}";
  return k->emit(k, &it);
}

static int valid_utf8(const char *s) {
  const unsigned char *p = (const unsigned char *)s;
  while (*p) {
    int n = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : (*p >> 3) == 30 ? 4 : 0;
    if (!n) return 0;
    for (int i = 1; i < n; i++) if ((p[i] & 0xC0) != 0x80) return 0;
    p += n;
  }
  return 1;
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  assert(db_open(&db, NULL, NULL) == 0);
  /* Sections 1-8 assert emit()'s per-record answers (1 new / 0 updated), which
   * is the JO_SINK_BATCH=1 contract; section 9 repeats the content assertions
   * under the default batching (see also test_intel_sink_batch.c). */
  setenv("JO_SINK_BATCH", "1", 1);
  /* Section 1 watches last_seen_at move on a re-fetch milliseconds after the
   * first write, so the step (core/intel.c rec_write, default one hour) is
   * off here; the stepped behaviour itself is pinned by test_supersede.c §6. */
  setenv("JO_LAST_SEEN_STEP_SEC", "0", 1);
  const char *U = "t-src|k1";

  /* ── 1/2: unchanged re-fetch ───────────────────────────────────────── */
  intel_sink k = intel_sink_make(&db, "t-src", NULL);
  assert(put(&k, "k1", "東京の観測点", "本文テキスト") == 1);
  intel_sink_free(&k);
  char *fetched0 = text1("SELECT fetched_at FROM intel_items WHERE uid=?1", U);
  long long rid0 = int1("SELECT rowid FROM intel_items_fts_uid_map WHERE uid=?1", U);
  assert(fetched0 && rid0 > 0);
  /* translate.c's write — the one an unconditional FTS re-insert wiped. */
  sql("UPDATE intel_items_fts SET keywords='tokyo observation point' "
      "WHERE uid='t-src|k1'");
  usleep(5000);                         /* make a moved timestamp visible */

  k = intel_sink_make(&db, "t-src", NULL);
  assert(put(&k, "k1", "東京の観測点", "本文テキスト") == 0 && "not new");
  int exact = 0;
  assert(intel_sink_stored(&k, &exact) == 1 && exact == 1);
  intel_sink_free(&k);
  char *fetched1 = text1("SELECT fetched_at FROM intel_items WHERE uid=?1", U);
  char *seen1 = text1("SELECT last_seen_at FROM intel_items WHERE uid=?1", U);
  assert(strcmp(fetched0, fetched1) == 0 && "fetched_at must not move");
  assert(seen1 && strcmp(seen1, fetched1) > 0 && "last_seen_at must move");
  assert(int1("SELECT rowid FROM intel_items_fts_uid_map WHERE uid=?1", U) == rid0);
  char *kw = text1("SELECT keywords FROM intel_items_fts WHERE uid=?1", U);
  assert(kw && strcmp(kw, "tokyo observation point") == 0 && "keywords survive");
  free(kw);
  printf("  unchanged re-fetch: last_seen_at only; fetched_at, FTS row and "
         "keywords untouched; stored=1: ok\n");

  /* ── 5: the embedding delta keys on fetched_at ─────────────────────── */
  {
    /* embed_pod's DELTA predicate is `embedded_at <= fetched_at`; with an
     * embedded_at taken between the two passes the row stays out. */
    char q[256];
    snprintf(q, sizeof q, "SELECT count(*) FROM intel_items WHERE uid=?1 AND "
             "fetched_at >= '%s'", seen1);
    assert(int1(q, U) == 0 && "an unchanged re-fetch is not re-eligible");
  }
  printf("  unchanged re-fetch does not re-qualify for the embed delta: ok\n");

  /* ── 3: changed re-fetch ───────────────────────────────────────────── */
  /* ENG-09: the row carries a finished translation of the OLD text. */
  sql("UPDATE intel_items SET title_en='Tokyo observation point',"
      " body_en='body text', summary_en='sum', translated_at='2026-01-01T00:00:00Z',"
      " translate_failed=1 WHERE uid='t-src|k1'");
  usleep(5000);
  k = intel_sink_make(&db, "t-src", NULL);
  assert(put(&k, "k1", "大阪の観測点", "本文テキスト") == 0);
  intel_sink_free(&k);
  char *fetched2 = text1("SELECT fetched_at FROM intel_items WHERE uid=?1", U);
  assert(strcmp(fetched2, fetched1) > 0 && "a change is a full write");
  /* The FTS row was re-inserted (FTS5 may reuse the rowid of a deleted last
   * row, so the stale translation is the visible proof). */
  kw = text1("SELECT keywords FROM intel_items_fts WHERE uid=?1", U);
  assert(kw && !*kw && "a changed row's stale translation is reset");
  free(kw);
  assert(int1("SELECT count(*) FROM intel_items_fts WHERE intel_items_fts MATCH "
              "'\"大阪\"'", NULL) == 1 && "the new text is searchable");
  assert(int1("SELECT count(*) FROM intel_items_fts", NULL) == 1 && "old FTS row gone");
  printf("  changed re-fetch: full write, re-indexed: ok\n");
  /* ENG-09: changed text => the stale English is cleared and the row is
   * pending for translate.c again (translated_at NULL, retry count reset). */
  assert(!text1("SELECT title_en FROM intel_items WHERE uid=?1", U));
  assert(!text1("SELECT body_en FROM intel_items WHERE uid=?1", U));
  assert(!text1("SELECT summary_en FROM intel_items WHERE uid=?1", U));
  assert(!text1("SELECT translated_at FROM intel_items WHERE uid=?1", U));
  assert(int1("SELECT translate_failed FROM intel_items WHERE uid=?1", U) == 0);
  assert(int1("SELECT count(*) FROM intel_items WHERE uid=?1 AND "
              "translated_at IS NULL AND translate_failed >= 0 AND "
              "translate_failed < 3", U) == 1 && "pending for translate.c");
  /* ...and a re-fetch whose text did NOT change leaves a translation alone. */
  sql("UPDATE intel_items SET title_en='Osaka observation point',"
      " translated_at='2026-01-02T00:00:00Z' WHERE uid='t-src|k1'");
  k = intel_sink_make(&db, "t-src", NULL);
  assert(put(&k, "k1", "大阪の観測点", "本文テキスト") == 0);
  intel_sink_free(&k);
  {
    char *te = text1("SELECT title_en FROM intel_items WHERE uid=?1", U);
    assert(te && strcmp(te, "Osaka observation point") == 0);
    free(te);
    char *ta = text1("SELECT translated_at FROM intel_items WHERE uid=?1", U);
    assert(ta);
    free(ta);
  }
  printf("  changed text clears the translation, unchanged keeps it: ok\n");

  /* ── 4: self-heal of a missing FTS row ─────────────────────────────── */
  sql("DELETE FROM intel_items_fts WHERE uid='t-src|k1'");
  sql("DELETE FROM intel_items_fts_uid_map WHERE uid='t-src|k1'");
  k = intel_sink_make(&db, "t-src", NULL);
  assert(put(&k, "k1", "大阪の観測点", "本文テキスト") == 0);
  intel_sink_free(&k);
  assert(int1("SELECT count(*) FROM intel_items_fts_uid_map WHERE uid=?1", U) == 1);
  assert(int1("SELECT count(*) FROM intel_items_fts", NULL) == 1);
  printf("  unchanged content but missing FTS row is re-indexed: ok\n");

  /* ── 6/7: long remote keys ─────────────────────────────────────────── */
  char ka[900], kb[900];
  memset(ka, 'x', 600); memset(kb, 'x', 600);
  snprintf(ka + 600, sizeof ka - 600, "-tail-A");
  snprintf(kb + 600, sizeof kb - 600, "-tail-B");
  k = intel_sink_make(&db, "long-src", NULL);
  assert(put(&k, ka, "a", NULL) == 1);
  assert(put(&k, kb, "b", NULL) == 1 && "distinct long keys must not collapse");
  assert(put(&k, ka, "a", NULL) == 0 && "the long-key uid is deterministic");
  assert(intel_sink_stored(&k, &exact) == 2);
  intel_sink_free(&k);
  assert(int1("SELECT count(*) FROM intel_items WHERE source_id='long-src'", NULL) == 2);
  char *u = text1("SELECT uid FROM intel_items WHERE source_id='long-src' AND title='a'", NULL);
  size_t ul = strlen(u);
  assert(ul == 511 && u[ul - 65] == '#' && strncmp(u, "long-src|xxxx", 13) == 0);
  for (size_t i = ul - 64; i < ul; i++) assert(strchr("0123456789abcdef", u[i]));
  free(u);
  /* A key that fits is stored verbatim, exactly as before. */
  assert(int1("SELECT count(*) FROM intel_items WHERE uid=?1", U) == 1);

  /* 3-byte characters straddling the cut: "long-src|" is 9 bytes, so the
   * 446-byte prefix ends mid-character for one of these offsets. */
  for (int pad = 0; pad < 3; pad++) {
    char kj[1400]; size_t o = 0;
    for (int i = 0; i < pad; i++) kj[o++] = 'p';
    while (o + 3 < 1300) { memcpy(kj + o, "観", 3); o += 3; }
    kj[o] = 0;
    char uidb[UID_CAP];
    intel_item it = {0}; it.remote_key = kj;
    assert(make_uid(uidb, "long-src", &it) == 0);
    assert(valid_utf8(uidb) && "the readable prefix must stay valid UTF-8");
    assert(strchr(uidb, '#'));
  }
  printf("  long keys: hashed tail, no collapse, deterministic, valid UTF-8: ok\n");

  /* ── 9: the same guarantees under batching (the default) ─────────────── */
  setenv("JO_SINK_BATCH", "200", 1);
  k = intel_sink_make(&db, "bat-src", NULL);
  for (int i = 0; i < 50; i++) {
    char kk[16]; snprintf(kk, sizeof kk, "k%d", i);
    assert(put(&k, kk, "観測点", "本文テキスト") >= 0);
  }
  assert(intel_sink_stored(&k, &exact) == 50 && exact == 1);
  intel_sink_free(&k);
  char *bf0 = text1("SELECT fetched_at FROM intel_items WHERE uid='bat-src|k7'", NULL);
  sql("UPDATE intel_items_fts SET keywords='kw' WHERE uid='bat-src|k7'");
  long long brid = int1("SELECT rowid FROM intel_items_fts_uid_map WHERE uid='bat-src|k7'", NULL);
  usleep(5000);
  k = intel_sink_make(&db, "bat-src", NULL);
  for (int i = 0; i < 50; i++) {
    char kk[16]; snprintf(kk, sizeof kk, "k%d", i);
    assert(put(&k, kk, i < 25 ? "観測点" : "観測所", "本文テキスト") >= 0);
  }
  assert(intel_sink_stored(&k, &exact) == 50);
  intel_sink_free(&k);
  char *bf1 = text1("SELECT fetched_at FROM intel_items WHERE uid='bat-src|k7'", NULL);
  assert(strcmp(bf0, bf1) == 0 && "batched unchanged re-fetch: fetched_at stays");
  char *bkw = text1("SELECT keywords FROM intel_items_fts WHERE uid='bat-src|k7'", NULL);
  assert(bkw && strcmp(bkw, "kw") == 0 && "batched unchanged re-fetch: keywords stay");
  assert(int1("SELECT rowid FROM intel_items_fts_uid_map WHERE uid='bat-src|k7'", NULL) == brid);
  assert(int1("SELECT count(*) FROM intel_items_fts WHERE uid LIKE 'bat-src|%'", NULL) == 50);
  assert(int1("SELECT count(*) FROM intel_items WHERE source_id='bat-src' AND "
              "title='観測所'", NULL) == 25 && "batched changed re-fetch is a full write");
  free(bf0); free(bf1); free(bkw);
  unsetenv("JO_SINK_BATCH");
  printf("  batched: unchanged re-fetch touches last_seen_at only, changed is "
         "a full write, stored counted: ok\n");

  /* ── 8: statements are finalized with the sink ─────────────────────── */
  /* ── batched writes (intel_sink_set_batch) ─────────────────────────── */
  {
    intel_sink b = intel_sink_make(&db, "t-batch", NULL);
    intel_sink_set_batch(&b, 8);
    char key[32], title[64];
    for (int i = 0; i < 20; i++) {
      snprintf(key, sizeof key, "b%d", i);
      snprintf(title, sizeof title, "batched record number %d", i);
      assert(put(&b, key, title, "body text") == 0);   /* answered at flush */
    }
    /* two full batches are rows; the last four are still waiting */
    assert(int1("SELECT count(*) FROM intel_items WHERE source_id='t-batch' "
                "AND ?1 IS NOT NULL", "x") == 16);
    /* the same key again inside the waiting batch collapses, as it always did */
    assert(put(&b, "b19", "batched record number 19", "body text") == 0);
    int ex = 0;
    assert(intel_sink_stored(&b, &ex) == 20 && ex == 1);   /* flushes first */
    assert(int1("SELECT count(*) FROM intel_items WHERE source_id='t-batch' "
                "AND ?1 IS NOT NULL", "x") == 20);
    assert(intel_sink_failed(&b) == 0);
    /* searchable and fingerprinted like a row written one at a time */
    assert(int1("SELECT count(*) FROM intel_items_fts_uid_map WHERE uid LIKE "
                "'t-batch|%' AND ?1 IS NOT NULL", "x") == 20);
    /* a record with no key is refused, and the caller is TOLD: emit() answers
     * -1 at once (source.h's contract, intel.c: "-1 for an item with no uid,
     * exactly as before"), which the scheduler's per-call `failed=` counts.
     * It is not also added to intel_sink_failed() — that counter is the
     * refusals the caller learns of later, and counting this one in both would
     * be the double count that one-mechanism accounting exists to prevent. */
    intel_item bad = {0}; bad.title = "no key";
    assert(b.emit(&b, &bad) == -1);
    intel_sink_flush(&b);
    assert(intel_sink_failed(&b) == 0);
    assert(int1("SELECT count(*) FROM intel_items WHERE source_id='t-batch' "
                "AND ?1 IS NOT NULL AND title='no key'", "x") == 0);
    /* free() writes whatever is still waiting */
    assert(put(&b, "tail", "written by free", "body") == 0);
    intel_sink_free(&b);
    assert(int1("SELECT count(*) FROM intel_items WHERE uid=?1", "t-batch|tail") == 1);
    /* an unchanged re-fetch through a batch writes nothing new and counts all */
    b = intel_sink_make(&db, "t-batch", NULL);
    intel_sink_set_batch(&b, 8);
    for (int i = 0; i < 20; i++) {
      snprintf(key, sizeof key, "b%d", i);
      snprintf(title, sizeof title, "batched record number %d", i);
      put(&b, key, title, "body text");
    }
    assert(intel_sink_stored(&b, NULL) == 20 && intel_sink_failed(&b) == 0);
    /* the stability measure's input: an unchanged re-fetch changed nothing */
    assert(intel_sink_changed(&b) == 0 && intel_sink_truncations(&b) == 0);
    intel_sink_free(&b);
    /* one record differs and a truncation notice is emitted: both counted,
     * and the notice is not counted as a changed record */
    b = intel_sink_make(&db, "t-batch", NULL);
    intel_sink_set_batch(&b, 8);
    for (int i = 0; i < 20; i++) {
      snprintf(key, sizeof key, "b%d", i);
      snprintf(title, sizeof title, i == 7 ? "batched record number %d, revised"
                                           : "batched record number %d", i);
      put(&b, key, title, "body text");
    }
    {
      intel_item tn = {0};
      tn.remote_key = "trunc"; tn.title = "truncated"; tn.properties_json = "{}";
      tn.record_type = "collector-truncation-notice";
      b.emit(&b, &tn);
    }
    assert(intel_sink_changed(&b) == 1 && intel_sink_truncations(&b) == 1);
    intel_sink_free(&b);
    printf("  changed/truncation counters: an unchanged re-fetch is 0, one "
           "revised record is 1, a notice is not a change: ok\n");
    assert(int1("SELECT count(*) FROM intel_items WHERE source_id='t-batch' "
                "AND ?1 IS NOT NULL", "x") == 22);
    printf("  batched writes: rows land per batch, stored() and free() flush, "
           "a refused row is counted: ok\n");
  }

  free(fetched0); free(fetched1); free(fetched2); free(seen1);
  db_trace_release(db.h);
  assert(sqlite3_close(db.h) == SQLITE_OK && "no statement left open by a sink");
  db.h = NULL;
  printf("  sink frees its cached statements; connection closes cleanly: ok\n");

  printf("\nall passed\n");

  return 0;
}
