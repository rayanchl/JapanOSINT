#include <unistd.h>
#include <time.h>
#include <stdatomic.h>
#include "../lib/joenv.h"
#include "db.h"
#include "dblocktrace.h"     /* $JO_DB_LOCK_TRACE_MS */
#include "entitystore.h"
/* sqlite3_vec_init is declared here rather than via third_party/sqlite-vec.h:
 * that header pulls in sqlite3ext.h unless SQLITE_CORE is defined, and this
 * TU is not the extension (the vendored object is built with -DSQLITE_CORE,
 * see the Makefile). The signature is the standard loadable-extension entry. */
int sqlite3_vec_init(sqlite3 *db, char **pzErrMsg, const sqlite3_api_routines *pApi);
#include <pthread.h>
#include "translate.h"         /* translate_migrate (owns its own index) */
#include "simhash.h"           /* simhash_ensure_schema (owns its own index) */
#include "content_change.h"    /* content_change_ensure_schema (same reason) */
#include "media.h"             /* media_migrate (same reason) */
#include "camera_stills.h"     /* camera_stills_migrate (same reason) */
#include "story.h"             /* story_migrate (story_id, novelty columns) */
#include "alert_sem.h"         /* alert_sem_migrate (alert_rule_vec)        */
#include "thresholds.h"        /* threshold_migrate (settings_thresholds)   */
#include "fts_schema.h"        /* fts_schema_migrate (widens intel_items_fts) */
#include "entitystore.h"       /* es_norm_migrate */
#include "intel_attr.h"        /* intel_attr_ensure */
#include "source_registry.h"   /* src_meta_get (merged metadata)        */
#include "../source.h"         /* registry_all / registry_count (sources) */
#include "../third_party/cJSON.h" /* live-id array for the stale-source prune */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "../lib/joclock.h"

/* JO_REPO_ROOT is -D'd by the Makefile to the JapanOSINT repo root so the
 * binary finds the DB + schema without args; JO_DB / JO_SCHEMA env override. */
#include "reporoot.h"

static char *slurp(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  /* ftell returns -1 on a non-seekable stream (a FIFO, /dev/stdin, a process
   * substitution — all of which fopen happily). Unchecked, that became
   * malloc(0) followed by fread(buf, 1, SIZE_MAX, f): an unbounded heap
   * overflow at boot, and a one-byte overwrite even when the read is empty. */
  if (n < 0) { fclose(f); return NULL; }
  char *buf = malloc((size_t)n + 1);
  if (!buf) { fclose(f); return NULL; }
  size_t rd = fread(buf, 1, (size_t)n, f);
  fclose(f);
  buf[rd] = '\0';
  return buf;
}

int db_exec(db_handle *db, const char *sql, char **errmsg) {
  return sqlite3_exec(db->h, sql, NULL, NULL, errmsg) == SQLITE_OK ? 0 : 1;
}

/* ADD COLUMN, but only when it is genuinely absent.
 *
 * SQLite has no "ALTER TABLE ... ADD COLUMN IF NOT EXISTS", and db_open()
 * re-applies schema.sql on every boot, so an unguarded ALTER fails on the
 * second start and would abort boot. Probing PRAGMA table_info first makes
 * the migration idempotent and keeps every added column in one auditable
 * place. `decl` is the type + constraints only (e.g. "TEXT",
 * "INTEGER NOT NULL DEFAULT 0") — not the column name.
 *
 * NOTE the SQLite restriction this quietly respects: a column added with a
 * NOT NULL constraint must carry a non-NULL DEFAULT, otherwise existing rows
 * would violate it and the ALTER is rejected. */
void ensure_column(db_handle *db, const char *table, const char *col,
                   const char *decl) {
  if (!db || !db->h || !table || !col || !decl) return;
  char q[256];
  snprintf(q, sizeof q, "PRAGMA table_info(%s)", table);
  sqlite3_stmt *st;
  int found = 0, any = 0;
  if (sqlite3_prepare_v2(db->h, q, -1, &st, NULL) != SQLITE_OK) return;
  while (sqlite3_step(st) == SQLITE_ROW) {
    any = 1;
    const unsigned char *n = sqlite3_column_text(st, 1);
    if (n && strcmp((const char *)n, col) == 0) { found = 1; break; }
  }
  sqlite3_finalize(st);
  /* No rows at all => the table does not exist yet. Adding a column to a
   * missing table is not an error we should paper over, so skip silently and
   * let whoever owns the CREATE handle it. */
  if (!any || found) return;

  char sql[512];
  snprintf(sql, sizeof sql, "ALTER TABLE %s ADD COLUMN %s %s", table, col, decl);
  char *err = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "[db] ensure_column %s.%s failed: %s\n",
            table, col, err ? err : "?");
    sqlite3_free(err);
  } else {
    fprintf(stderr, "[db] migrated: added %s.%s\n", table, col);
  }
}

/* Seed the sources table from the runtime registry so EVERY registered source
 * (Japan map collector and OSINT-SaaS service alike) has a row and therefore
 * appears in /api/status, /api/sources, /api/keys with full metadata. Pulls
 * type/category/url/name from the merged src_meta_get() (curated table, else
 * synthesized from the source_def). Runs after the REGISTER_SOURCE
 * constructors (which fire before main), so the registry is fully populated.
 *
 * Idempotent, and on conflict it REFRESHES the four registry-derived columns
 * (name/type/category/url) while leaving every operational column —
 * status, last_check/last_success, probe_consent, schedule_mode — untouched.
 * It used to be ON CONFLICT DO NOTHING, which meant a row seeded once was
 * frozen forever: correcting a source's metadata in the curated table changed
 * nothing on any existing install. That bit us with the camera collectors,
 * whose rows had been seeded from synthesized defaults (category
 * "investigation", url NULL) and stayed that way after the curated rows were
 * re-pointed onto their real ids. Those four columns have exactly one author —
 * this function — so refreshing them can't clobber user state. `url` is
 * COALESCEd so a metadata row without a url never blanks a seeded one. */
/* A FINGERPRINT OF WHAT THE SEED WOULD WRITE, so a seed that would change
 * nothing costs one query instead of 116,110.
 *
 * The loop below is two prepared-statement steps per registered source, and at
 * 58,055 sources that is the dominant cost of EVERY db_open — measured
 * 2026-10-24 at 0.5 s natively and, because ThreadSanitizer instruments every
 * one of those steps, at **16 s under TSan even when it inserts nothing** ("0
 * new, 0 metadata-refreshed"). The unit suite opens a database at least once
 * per test and `test_alert_tenancy` opens 39, so the TSan job spent about 45 of
 * its 82.8 minutes re-deriving a table it had already derived: the four slowest
 * tests' logs are a column of identical no-op seed lines.
 *
 * So hash exactly the five values the seed writes — id, name, type, category,
 * url, in registry order — store that beside the row count the table had when
 * the full pass finished, and skip the pass when both still match. FNV-1a over
 * the same bytes the statement would have bound, so a changed name, a new
 * source, a removed one or a reordered registry all change it.
 *
 * What it assumes, stated rather than hoped: those four columns have exactly
 * one author, which is the invariant the comment above already relies on to
 * refresh them unconditionally. What it gives up: a database whose name/type/
 * category/url were edited BY HAND outside this function keeps the edit until
 * the registry or the row count changes, where before the next boot reverted
 * it. `JO_DB_RESEED=1` forces the full pass for exactly that case.
 *
 * The row count is the half that catches drift on the database's side: a row
 * inserted or deleted by anything else makes count(*) disagree and the next
 * boot does the full pass (including the prune). A stale row KEPT for its
 * history is counted the same way, by storing the count observed after the
 * pass rather than the registry's size. */
static unsigned long long db_seed_fingerprint(const source_def **a, int n) {
  unsigned long long h = 1469598103934665603ULL;   /* FNV-1a 64 */
#define FP_STR(s) do {                                                  \
    for (const unsigned char *q = (const unsigned char *)(s); q && *q; q++) \
      h = (h ^ *q) * 1099511628211ULL;                                  \
    h = (h ^ 0x1fU) * 1099511628211ULL;   /* field separator */          \
  } while (0)
  for (int i = 0; i < n; i++) {
    const source_def *d = a[i];
    const src_meta *m = src_meta_get(d->id);
    FP_STR(d->id);
    FP_STR((m && m->name) ? m->name : (d->name ? d->name : d->id));
    FP_STR((m && m->type) ? m->type : "api");
    FP_STR((m && m->category) ? m->category : "investigation");
    FP_STR((m && m->url) ? m->url : "");
  }
#undef FP_STR
  return h;
}

/* The stamp, in `_registry_seed` (core/schema.sql, beside _fts_meta, which
 * keys the same kind of skip on the same kind of hash). Absent, unparseable or
 * from a database too old to have the table all read as "no stamp", which is
 * the safe direction: the full pass runs. */
static int db_seed_stamp_read(db_handle *db, unsigned long long *fp, long *rows) {
  sqlite3_stmt *s = NULL;
  int ok = 0;
  if (sqlite3_prepare_v2(db->h,
        "SELECT fingerprint, rows FROM _registry_seed WHERE name='sources'",
        -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW) {
    const unsigned char *a = sqlite3_column_text(s, 0);
    if (a) {
      char *ea = NULL;
      unsigned long long v = strtoull((const char *)a, &ea, 10);
      if (ea && !*ea) {
        *fp = v;
        *rows = (long)sqlite3_column_int64(s, 1);
        ok = 1;
      }
    }
  }
  if (s) sqlite3_finalize(s);
  return ok;
}

static void db_seed_stamp_write(db_handle *db, unsigned long long fp,
                                long rows, int sources) {
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h,
        "INSERT INTO _registry_seed (name,fingerprint,rows,sources,seeded_at) "
        "VALUES ('sources',?1,?2,?3,strftime('%Y-%m-%dT%H:%M:%SZ','now')) "
        "ON CONFLICT(name) DO UPDATE SET fingerprint=excluded.fingerprint, "
        "  rows=excluded.rows, sources=excluded.sources, "
        "  seeded_at=excluded.seeded_at",
        -1, &s, NULL) != SQLITE_OK) return;
  char buf[32];
  snprintf(buf, sizeof buf, "%llu", fp);
  sqlite3_bind_text(s, 1, buf, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(s, 2, rows);
  sqlite3_bind_int(s, 3, sources);
  sqlite3_step(s);
  sqlite3_finalize(s);
}

static long db_sources_rows(db_handle *db) {
  sqlite3_stmt *s = NULL;
  long r = -1;
  if (sqlite3_prepare_v2(db->h, "SELECT COUNT(*) FROM sources", -1, &s, NULL)
      == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW)
    r = (long)sqlite3_column_int64(s, 0);
  if (s) sqlite3_finalize(s);
  return r;
}

static void db_seed_sources(db_handle *db) {
  const source_def **a = registry_all();
  int n = registry_count();

  /* The fast path. Deliberately BEFORE the `n <= 0` reasoning below: an empty
   * registry has an empty fingerprint, which cannot match a stamp written by a
   * binary that had sources, so a sanitiser or unit-test build still takes the
   * full pass and still declines to prune. */
  unsigned long long fp = db_seed_fingerprint(a, n);
  const char *force = getenv("JO_DB_RESEED");
  if (n > 0 && !(force && *force && strcmp(force, "0") != 0)) {
    unsigned long long had_fp = 0;
    long had_rows = -1;
    if (db_seed_stamp_read(db, &had_fp, &had_rows) && had_fp == fp) {
      long now = db_sources_rows(db);
      if (now == had_rows) {
        fprintf(stderr, "[db] sources already seeded from registry "
                        "(%d sources, %ld rows, fingerprint unchanged)\n", n, now);
        return;
      }
    }
  }

  static const char *SQL =
    "INSERT INTO sources (id,name,type,category,url,status) "
    "VALUES (?1,?2,?3,?4,?5,'pending') "
    "ON CONFLICT(id) DO UPDATE SET "
    "  name=excluded.name, type=excluded.type, category=excluded.category, "
    "  url=COALESCE(excluded.url, sources.url) "
    " WHERE sources.name     IS NOT excluded.name "
    "    OR sources.type     IS NOT excluded.type "
    "    OR sources.category IS NOT excluded.category "
    "    OR sources.url      IS NOT COALESCE(excluded.url, sources.url)";
  /* Counting inserts separately from refreshes: sqlite3_changes() reports 1
   * for both, so ask the table whether the row existed before the step. */
  static const char *EXISTS_SQL = "SELECT 1 FROM sources WHERE id=?1";
  sqlite3_stmt *s, *ex;
  if (sqlite3_prepare_v2(db->h, SQL, -1, &s, NULL) != SQLITE_OK) return;
  if (sqlite3_prepare_v2(db->h, EXISTS_SQL, -1, &ex, NULL) != SQLITE_OK) {
    sqlite3_finalize(s); return;
  }
  sqlite3_exec(db->h, "BEGIN", NULL, NULL, NULL);
  int added = 0, refreshed = 0;
  for (int i = 0; i < n; i++) {
    const source_def *d = a[i];
    const src_meta *m = src_meta_get(d->id);
    const char *type = (m && m->type)     ? m->type     : "api";
    const char *cat  = (m && m->category) ? m->category : "investigation";
    const char *url  = (m && m->url)      ? m->url      : NULL;
    const char *name = (m && m->name)     ? m->name
                       : (d->name ? d->name : d->id);
    sqlite3_reset(ex);
    sqlite3_bind_text(ex, 1, d->id, -1, SQLITE_TRANSIENT);
    int existed = sqlite3_step(ex) == SQLITE_ROW;
    sqlite3_reset(ex);

    sqlite3_bind_text(s, 1, d->id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, name,  -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 3, type,  -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 4, cat,   -1, SQLITE_TRANSIENT);
    if (url) sqlite3_bind_text(s, 5, url, -1, SQLITE_TRANSIENT);
    else     sqlite3_bind_null(s, 5);
    if (sqlite3_step(s) == SQLITE_DONE) {
      int ch = sqlite3_changes(db->h);
      if (ch) { if (existed) refreshed++; else added++; }
    }
    sqlite3_reset(s);
    sqlite3_clear_bindings(s);
  }
  sqlite3_exec(db->h, "COMMIT", NULL, NULL, NULL);
  sqlite3_finalize(s);
  sqlite3_finalize(ex);

  /* Prune rows for sources that no longer exist.
   *
   * This only ever inserted and refreshed, so a database seeded before a
   * collector was retired keeps that collector's row forever. Once the
   * curated metadata row goes too, the API serves it with a null nameJa /
   * description / free / layer — a source that cannot be run, cannot be
   * explained, and is indistinguishable from a live one in the dashboard.
   *
   * Deletion is guarded rather than unconditional. `foreign_keys=ON` and four
   * tables reference sources(id) with no ON DELETE clause, so a row with
   * history would abort the statement; more importantly that history is worth
   * keeping — a retired source's fetch_log is still the record of what it did.
   * So: drop only the rows nothing refers to, and report the rest rather than
   * failing silently. */
  static const char *PRUNE_SQL =
    "DELETE FROM sources WHERE id NOT IN (SELECT value FROM json_each(?1)) "
    "  AND NOT EXISTS (SELECT 1 FROM fetch_log            f WHERE f.source_id = sources.id) "
    "  AND NOT EXISTS (SELECT 1 FROM collector_anomaly    c WHERE c.source_id = sources.id) "
    "  AND NOT EXISTS (SELECT 1 FROM collector_repair     r WHERE r.source_id = sources.id) "
    "  AND NOT EXISTS (SELECT 1 FROM collector_url_overrides o WHERE o.source_id = sources.id)";
  static const char *KEPT_SQL =
    "SELECT COUNT(*) FROM sources WHERE id NOT IN (SELECT value FROM json_each(?1))";

  /* An empty registry is never evidence that every source was retired — it is
   * evidence that this BINARY does not link the collectors (a unit-test or
   * sanitiser build, which resolves JO_DB to the same default path as the
   * server). With n == 0 the live-id array is `[]` and the DELETE below matches
   * every history-free row, i.e. it would silently empty `sources` on a freshly
   * seeded install. Prune only when we actually know what is live. */
  if (n <= 0) return;

  cJSON *ids = cJSON_CreateArray();
  for (int i = 0; i < n; i++)
    cJSON_AddItemToArray(ids, cJSON_CreateString(a[i]->id));
  char *ids_json = cJSON_PrintUnformatted(ids);
  cJSON_Delete(ids);
  if (!ids_json) return;

  int pruned = 0, kept = 0;
  sqlite3_stmt *p = NULL;
  if (sqlite3_prepare_v2(db->h, PRUNE_SQL, -1, &p, NULL) == SQLITE_OK) {
    sqlite3_bind_text(p, 1, ids_json, -1, SQLITE_STATIC);
    if (sqlite3_step(p) == SQLITE_DONE) pruned = sqlite3_changes(db->h);
    sqlite3_finalize(p);
  }
  if (sqlite3_prepare_v2(db->h, KEPT_SQL, -1, &p, NULL) == SQLITE_OK) {
    sqlite3_bind_text(p, 1, ids_json, -1, SQLITE_STATIC);
    if (sqlite3_step(p) == SQLITE_ROW) kept = sqlite3_column_int(p, 0);
    sqlite3_finalize(p);
  }
  free(ids_json);

  /* Stamp what this pass settled on, AFTER the prune, so the row count
   * includes any stale row kept for its history. A stamp written before the
   * prune would disagree with the table on the very next boot and the fast
   * path would never fire on an install that has retired a source. */
  db_seed_stamp_write(db, fp, db_sources_rows(db), n);

  fprintf(stderr,
          "[db] seeded sources from registry (%d new, %d metadata-refreshed",
          added, refreshed);
  if (pruned || kept)
    fprintf(stderr, ", %d stale pruned, %d stale kept for their history",
            pruned, kept);
  fprintf(stderr, ")\n");
}

/* The pragmas every connection to this database must carry.
 *
 * cache_size/mmap_size are here and not only on the primary handle because
 * they are per-CONNECTION, and the connections that do the heavy reading are
 * the attached ones (scheduler workers, dispatch pool, the background pods).
 * The measured effect on /api/intel/items was 35.1 s -> 0.002 s together with
 * idx_intel_items_pub (schema.sql): the index removes the sort, these remove
 * the page churn underneath it.
 *
 *   cache_size=-65536  → 64 MiB of page cache (negative = KiB, not pages, so
 *                        it does not change meaning with the page size).
 *   mmap_size=256MiB   → read the DB through the page cache instead of
 *                        copying every page via pread. Advisory: SQLite
 *                        silently ignores it where mmap is unavailable.
 * Both are ceilings, not reservations. */
/* sqlite-vec (third_party/sqlite-vec.c, v0.1.9) provides the vec0 virtual
 * table behind /api/intel/semantic. sqlite3_auto_extension() registers it
 * process-wide so EVERY connection — db_open's primary, db_attach's worker
 * connections, the unit-test fixtures — sees vec0 and the vec_* functions.
 * It must run before the first sqlite3_open_v2, hence pthread_once from both
 * openers rather than a call site in main(). */
static pthread_once_t vec_once = PTHREAD_ONCE_INIT;
static void vec_register(void) {
  sqlite3_auto_extension((void (*)(void))sqlite3_vec_init);
}

/* JO_DB_SLOW_MS > 0: name every statement that ran longer than that on stderr.
 * A slow WRITE holds the single WAL writer lock for its whole run, and the
 * waiters only ever show up as "database is locked"; this names the holder. */
/* ---- the writer gate --------------------------------------------------------
 * WAL has ONE writer. SQLite's own wait for it is a poll (sleep, retry, up to
 * 100 ms apart) and is not fair: measured 2026-11-29 on a 21-minute boot at 24
 * workers, no transaction held the lock longer than ~5 s, yet 105 writers
 * polled for a full 30 s without ever finding it free, gave up, and the sink
 * dropped their records (disclosed as EMIT-FAILED, but dropped).
 *
 * So the bulk writers (the sink's batch transaction) queue on a process-wide
 * mutex instead of polling, and every other writer's busy handler waits on the
 * same mutex: it wakes when the holder commits rather than up to 100 ms later.
 * A holder that is not behind the gate (a small autocommit write) is waited
 * out with a short sleep. The handler still gives up at the connection's
 * limit; the gate itself has none, because a queued writer loses nothing. */
static pthread_mutex_t g_wgate = PTHREAD_MUTEX_INITIALIZER;
static __thread int t_wgate_held;
static __thread long long t_busy_t0;
static long long db_gate_now(void) { return jo_mono_ms(); }
static _Atomic int g_wgate_waiters;
/* The busy handler runs INSIDE sqlite, holding the connection's own mutex. It
 * must not block on g_wgate there: the sink takes g_wgate and then the
 * connection mutex, the handler would take them the other way round, and
 * ThreadSanitizer reports the inversion (CI 2026-12-02; a deadlock the moment
 * two threads share one connection). So waiters sleep on a separate condition
 * that db_writer_leave signals; g_wwait is never held while taking either of
 * the other two locks. */
static pthread_mutex_t g_wwait = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_wleft = PTHREAD_COND_INITIALIZER;
static int g_wheld;                 /* a gated writer is inside (under g_wwait) */
static unsigned long g_wgen;        /* bumped on every leave (under g_wwait) */
/* The timed wait on g_wleft is measured on the MONOTONIC clock. It was an
 * absolute CLOCK_REALTIME deadline, so a wall clock set back by N seconds
 * while a writer waited lengthened that wait by N. The condition is given the
 * monotonic clock the first time anything waits on it (under g_wwait, where
 * every broadcast also runs, and before any waiter exists); macOS has no
 * pthread_condattr_setclock and waits a relative time instead. */
static int g_wleft_mono;            /* under g_wwait */
static int db_gate_wait_ms(long ms) {              /* caller holds g_wwait */
#if defined(__APPLE__)
  struct timespec rel = { ms / 1000, (ms % 1000) * 1000000L };
  return pthread_cond_timedwait_relative_np(&g_wleft, &g_wwait, &rel);
#else
  if (!g_wleft_mono) {
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&g_wleft, &a);
    pthread_condattr_destroy(&a);
    g_wleft_mono = 1;
  }
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  ts.tv_sec += ms / 1000; ts.tv_nsec += (ms % 1000) * 1000000L;
  if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
  return pthread_cond_timedwait(&g_wleft, &g_wwait, &ts);
#endif
}
void db_writer_enter(void) {
  atomic_fetch_add(&g_wgate_waiters, 1);
  pthread_mutex_lock(&g_wgate);
  atomic_fetch_sub(&g_wgate_waiters, 1);
  t_wgate_held = 1;
  pthread_mutex_lock(&g_wwait); g_wheld = 1; pthread_mutex_unlock(&g_wwait);
}
/* How many bulk writers are queued behind the gate right now. Optional work
 * that needs the writer (near-duplicate fingerprints) reads this and stands
 * aside when it is non-zero: storing a record outranks clustering it. */
int db_writer_waiters(void) { return atomic_load(&g_wgate_waiters); }
void db_writer_leave(void) {
  pthread_mutex_lock(&g_wwait);
  g_wheld = 0; g_wgen++;
  pthread_cond_broadcast(&g_wleft);
  pthread_mutex_unlock(&g_wwait);
  t_wgate_held = 0; pthread_mutex_unlock(&g_wgate);
}
static int db_gate_busy(void *ctx, int count) {
  long limit = (long)(size_t)ctx;
  long long now = db_gate_now();
  if (count == 0) t_busy_t0 = now;
  long long left = limit - (now - t_busy_t0);
  if (left <= 0) return 0;                                /* give up: SQLITE_BUSY */
  if (t_wgate_held) { usleep(1000); return 1; }           /* we are the queued writer; the holder is a small one */
  pthread_mutex_lock(&g_wwait);
  if (!g_wheld) {                                         /* nobody behind the gate holds it */
    pthread_mutex_unlock(&g_wwait); usleep(2000); return 1;
  }
  /* Sleep until the gated writer commits, or our own limit runs out. */
  unsigned long gen = g_wgen;
  long long until = now + left;
  while (g_wheld && g_wgen == gen) {
    long long rest = until - db_gate_now();
    if (rest <= 0 || db_gate_wait_ms((long)rest) != 0) break;
  }
  pthread_mutex_unlock(&g_wwait);
  return 1;
}
void db_set_busy_ms(sqlite3 *h, long ms) {
  if (ms < 1) ms = 1;
  sqlite3_busy_handler(h, db_gate_busy, (void *)(size_t)ms);
  /* Remembered on the handle so a borrower can put it back (db_busy_ms_get):
   * SQLite cannot report a handler's limit, and PRAGMA busy_timeout reads 0
   * once a handler is installed. */
  sqlite3_set_clientdata(h, "jo.busy_ms", (void *)(size_t)ms, NULL);
}
long db_busy_ms_get(sqlite3 *h) {
  void *p = sqlite3_get_clientdata(h, "jo.busy_ms");
  return p ? (long)(size_t)p : -1;
}

typedef struct { long limit_ms; long long tw; char first[140]; int in_txn; long nstmt; } db_trace_ctx;
static long long db_trace_now(void) { return jo_mono_ms(); }
static atomic_long g_slow_lines;    /* lines the slow tracer has printed */
long db_slow_trace_lines(void) { return atomic_load(&g_slow_lines); }
/* One finished statement (SQLITE_TRACE_PROFILE), from db_trace_cb. */
static void db_slow_trace(db_trace_ctx *c, sqlite3_stmt *p, sqlite3_int64 ns) {
  long long ms = ns / 1000000;
  const char *sql = sqlite3_sql(p);
  if (!sql) return;
  while (*sql == ' ' || *sql == '\n') sql++;
  int is_begin = !strncmp(sql, "BEGIN", 5);
  int is_end = !strncmp(sql, "COMMIT", 6) || !strncmp(sql, "ROLLBACK", 8) || !strncmp(sql, "END", 3);
  long long now = db_trace_now();
  if (is_begin) {
    c->in_txn = 1; c->first[0] = 0; c->tw = 0; c->nstmt = 0;
    if (strstr(sql, "IMMEDIATE") || strstr(sql, "EXCLUSIVE")) c->tw = now;   /* the lock is held from here */
    return;
  }
  if (is_end) {
    /* A transaction that held the writer lock a long time while each of its
     * statements was fast: the time went on work done BETWEEN statements. */
    if (c->in_txn && c->tw && now - c->tw >= c->limit_ms) {
      atomic_fetch_add(&g_slow_lines, 1);
      fprintf(stderr, "[db] long write transaction %lld ms, %ld statement(s), first write: %.110s\n", now - c->tw, c->nstmt, c->first);
    }
    c->in_txn = 0; c->tw = 0;
    return;
  }
  int is_write = strncmp(sql, "SELECT", 6) && strncmp(sql, "PRAGMA", 6) && strncmp(sql, "WITH", 4);
  if (c->in_txn && is_write && !c->first[0]) {
    if (!c->tw) c->tw = now - ms;
    snprintf(c->first, sizeof c->first, "%s", sql);
  }
  if (c->in_txn) c->nstmt++;
  if (ms >= c->limit_ms) {
    atomic_fetch_add(&g_slow_lines, 1);
    fprintf(stderr, "[db] slow statement %lld ms (lock wait included): %.160s\n", ms, sql);
  }
}

static void db_apply_pragmas(sqlite3 *h) {
  /* The trace hooks (JO_DB_SLOW_MS, JO_DB_LOCK_TRACE_MS, the open-statement
   * registry) are installed by conn_trace_install(), below, as ONE callback:
   * a connection has one trace slot. */
  sqlite3_exec(h, "PRAGMA journal_mode=WAL;",  NULL, NULL, NULL);
  sqlite3_exec(h, "PRAGMA foreign_keys=ON;",   NULL, NULL, NULL);
  /* How long a writer waits for the single WAL writer lock. 5 s was measured
   * too short at production load (2026-11-29, 24 workers, 21 min, 2.4 GB DB):
   * 105 "database is locked" lines and 19 runs whose sink refused records.
   * A worker that waits loses nothing; one that gives up drops data. The event
   * loop is not affected: core/loopdl.c installs its own busy handler there.
   * Nothing else may touch the handler (lint-sources busy-timeout-outside-db). */
  db_set_busy_ms(h, jo_env_int("JO_DB_BUSY_MS", 20000, 1000, 600000));
  sqlite3_exec(h, "PRAGMA synchronous=NORMAL;", NULL, NULL, NULL);
  sqlite3_exec(h, "PRAGMA cache_size=-65536;", NULL, NULL, NULL);
  sqlite3_exec(h, "PRAGMA mmap_size=268435456;", NULL, NULL, NULL);
  /* CAP THE WAL, OR IT BECOMES THE BIGGEST FILE ON THE DISK.
   *
   * WAL mode was set above and nothing bounded the journal. SQLite's automatic
   * checkpoint fires at 1000 pages, but a checkpoint cannot reset a WAL while
   * ANY connection still holds an older snapshot — and this process runs 8
   * scheduler workers plus dispatch workers plus the event loop, each on its
   * own connection, reading continuously. There is almost never a quiet moment,
   * so the WAL only grows. Measured 2026-09-15, twenty minutes after a restart:
   * a 32 GB database with a 9.75 GB -wal beside it.
   *
   * That is not just disk. The database and its WAL live on the same volume,
   * and a volume that fills while SQLite is writing is exactly what corrupted
   * intel_items_fts — a repair that cost a full rebuild of 4.3M rows.
   *
   * journal_size_limit makes a checkpoint TRUNCATE the file back to this size
   * instead of leaving it at its high-water mark. It changes no durability
   * guarantee: the limit applies after the checkpoint has already committed
   * those frames into the database. 256 MB is generous for the biggest single
   * transaction this tree runs while keeping the steady-state footprint
   * bounded. That is the FTS rebuild's FTS_REBUILD_BATCH-row commit
   * (core/fts_schema.c) — and has been only since 2026-10-06: before that the
   * rebuild was ONE transaction over the whole corpus, so this comment
   * promised per-batch commits that did not exist, and a WAL that is still
   * being appended to cannot be truncated at all. */
  sqlite3_exec(h, "PRAGMA journal_size_limit=268435456;", NULL, NULL, NULL);
  /* THE AUTOMATIC CHECKPOINT, STATED. It was never set, so every connection
   * ran SQLite's default: a PASSIVE checkpoint by the committing thread once
   * the log holds 1000 pages. The sink commits inside the writer gate
   * (core/intel.c txn_write_once), so that checkpoint and its two fsyncs run
   * while every other bulk writer queues; it is also what lets the log restart
   * from its first frame, because no gated writer appends meanwhile. The
   * default is unchanged; $JO_DB_WAL_AUTOCHECKPOINT (pages, 0 = none) makes it
   * a number that can be measured: JO_DB_LOCK_TRACE_MS reports the commit time
   * per transaction kind (`commit_ms`), which is where a checkpoint shows.
   * With 0 only the wal-checkpoint thread and pod fold the log. */
  { char sql[64];
    snprintf(sql, sizeof sql, "PRAGMA wal_autocheckpoint=%d;",
             jo_env_int("JO_DB_WAL_AUTOCHECKPOINT", 1000, 0, 1048576));
    sqlite3_exec(h, sql, NULL, NULL, NULL); }
}

/* ---- every open connection, so a skipped checkpoint can name its reader ----
 *
 * A TRUNCATE checkpoint waits for whichever connection still holds a snapshot,
 * and the wal-checkpoint pod only knows its own connection: its "held open
 * by" line listed every source occupying a worker slot, which on a busy fleet
 * is forty names and no answer. Every connection this process opens goes
 * through db_open()/db_attach(), so they are listed here and
 * db_readers_summary() asks each one whether it is inside a transaction and
 * which statement it has not finished. */
#define DB_REG_MAX 1024
#define DB_REG_STMTS 6

/* One open connection and the statements it has started and not finished.
 * Filled by SQLite's own trace hook (STMT when a statement first steps,
 * PROFILE when it finishes or is reset), under the entry's own mutex — never
 * the connection's. That matters: the first version asked the connection
 * (sqlite3_next_stmt under sqlite3_db_mutex) and on the live server every one
 * of 41 connections was inside a call, so it could name nothing. A statement
 * that is stepped to a row and then left un-reset stays listed, which is the
 * other way a snapshot is held. */
typedef struct {
  sqlite3 *h;
  pthread_mutex_t mu;
  struct { sqlite3_stmt *st; time_t t0; char sql[112]; } run[DB_REG_STMTS];
} db_reg_entry;

static pthread_mutex_t g_reg_mu = PTHREAD_MUTEX_INITIALIZER;
static db_reg_entry *g_reg[DB_REG_MAX];
static int g_reg_n;

static void reg_trace(unsigned what, db_reg_entry *e, sqlite3_stmt *st) {
  pthread_mutex_lock(&e->mu);
  if (what == SQLITE_TRACE_STMT) {
    int slot = -1;
    for (int i = 0; i < DB_REG_STMTS; i++) {
      if (e->run[i].st == st) { slot = -2; break; }      /* already listed */
      if (slot < 0 && !e->run[i].st) slot = i;
    }
    if (slot >= 0) {
      const char *sql = sqlite3_sql(st);
      e->run[slot].st = st;
      e->run[slot].t0 = time(NULL);
      snprintf(e->run[slot].sql, sizeof e->run[slot].sql, "%s", sql ? sql : "?");
    }
  } else {                                               /* PROFILE: finished */
    for (int i = 0; i < DB_REG_STMTS; i++)
      if (e->run[i].st == st) e->run[i].st = NULL;
  }
  pthread_mutex_unlock(&e->mu);
}

static db_reg_entry *reg_add(sqlite3 *h) {
  db_reg_entry *e = calloc(1, sizeof *e);
  if (!e) return NULL;
  e->h = h;
  pthread_mutex_init(&e->mu, NULL);
  pthread_mutex_lock(&g_reg_mu);
  int ok = g_reg_n < DB_REG_MAX;
  if (ok) g_reg[g_reg_n++] = e;
  pthread_mutex_unlock(&g_reg_mu);
  if (!ok) { pthread_mutex_destroy(&e->mu); free(e); return NULL; }
  return e;
}

/* Forget the connection. The caller has already unhooked the trace callback,
 * so nothing can be inside reg_trace() for this entry. */
static void reg_del(sqlite3 *h) {
  db_reg_entry *e = NULL;
  pthread_mutex_lock(&g_reg_mu);
  for (int i = 0; i < g_reg_n; i++)
    if (g_reg[i]->h == h) { e = g_reg[i]; g_reg[i] = g_reg[--g_reg_n]; break; }
  pthread_mutex_unlock(&g_reg_mu);
  if (!e) return;
  pthread_mutex_destroy(&e->mu);
  free(e);
}

/* ---- ONE trace callback per connection -------------------------------------
 *
 * SQLite gives a connection a single trace slot: a second sqlite3_trace_v2()
 * replaces the first. Three diagnostics want it (the open-statement registry
 * above, JO_DB_SLOW_MS, JO_DB_LOCK_TRACE_MS). They used to be installed one
 * after another, so the registry, installed last, silently replaced whichever
 * of the other two was asked for: JO_DB_SLOW_MS and JO_DB_LOCK_TRACE_MS did
 * nothing, and their per-connection context was never freed (it was released
 * on SQLITE_TRACE_CLOSE, an event the replaced callback never received).
 *
 * Now there is one callback, db_trace_cb, and it hands each event to whichever
 * of the three this connection has. The context is owned here and released by
 * conn_trace_remove() in db_close(), AFTER the callback is unhooked: not on
 * SQLITE_TRACE_CLOSE, which sqlite3_close_v2() sends before a zombie
 * connection's last statements have finished. */
typedef struct {
  db_reg_entry *reg;       /* NULL when the registry was full */
  db_trace_ctx *slow;      /* JO_DB_SLOW_MS > 0 */
  void         *lock;      /* JO_DB_LOCK_TRACE_MS set (core/dblocktrace.c) */
  /* The WAL hook (db_wal_hook, below) shares this context. */
  int           autockpt;  /* $JO_DB_WAL_AUTOCHECKPOINT, pages (0 = none) */
  long long     trunc_frames; /* log length, in frames, that wakes the WAL guard (0 = off) */
} db_trace_mux;

static void wal_guard_kick(sqlite3 *h, long long frames);

static int db_trace_cb(unsigned what, void *ctx, void *p, void *x) {
  db_trace_mux *m = ctx;
  if (what == SQLITE_TRACE_PROFILE) {
    if (m->lock) dblocktrace_profile(m->lock, (sqlite3_stmt *)p, *(sqlite3_int64 *)x);
    if (m->slow) db_slow_trace(m->slow, (sqlite3_stmt *)p, *(sqlite3_int64 *)x);
  }
  if (m->reg && (what == SQLITE_TRACE_STMT || what == SQLITE_TRACE_PROFILE))
    reg_trace(what, m->reg, (sqlite3_stmt *)p);
  return 0;
}

/* SQLite's wal hook, after every commit, with the log's length in frames.
 *
 * It does what the automatic checkpoint did (a connection has one wal hook,
 * and PRAGMA wal_autocheckpoint IS that hook: SQLite's own runs a PASSIVE
 * checkpoint once the log holds N frames), plus one comparison: a log past
 * $JO_DB_WAL_TRUNCATE_MB wakes the WAL guard thread (below). The commit is
 * already done; the hook's return value only reports a checkpoint error. */
static int db_wal_hook(void *ctx, sqlite3 *h, const char *zdb, int nframe) {
  db_trace_mux *m = ctx;
  if (m->autockpt > 0 && nframe >= m->autockpt)
    sqlite3_wal_checkpoint(h, zdb);
  if (m->trunc_frames > 0 && nframe >= m->trunc_frames)
    wal_guard_kick(h, nframe);
  return SQLITE_OK;
}

static long db_page_size(sqlite3 *h) {
  sqlite3_stmt *s = NULL;
  long ps = 4096;
  if (sqlite3_prepare_v2(h, "PRAGMA page_size", -1, &s, NULL) == SQLITE_OK &&
      sqlite3_step(s) == SQLITE_ROW && sqlite3_column_int(s, 0) > 0)
    ps = sqlite3_column_int(s, 0);
  sqlite3_finalize(s);
  return ps;
}

static void conn_trace_install(sqlite3 *h) {
  if (!h) return;
  db_trace_mux *m = calloc(1, sizeof *m);
  if (!m) return;
  m->lock = dblocktrace_new();
  long slow = jo_env_long("JO_DB_SLOW_MS", 0, 0, 3600000);
  if (slow > 0) {
    m->slow = calloc(1, sizeof *m->slow);
    if (m->slow) m->slow->limit_ms = slow;
  }
  m->reg = reg_add(h);
  /* Found again by conn_trace_remove(); no destructor, because SQLite would
   * run it inside sqlite3_close_v2() while statements can still finish. */
  if (sqlite3_set_clientdata(h, "jo.trace", m, NULL) != SQLITE_OK) {
    reg_del(h);
    dblocktrace_free(m->lock); free(m->slow); free(m);
    return;
  }
  sqlite3_trace_v2(h, SQLITE_TRACE_STMT | SQLITE_TRACE_PROFILE, db_trace_cb, m);
  /* Replaces the hook PRAGMA wal_autocheckpoint installed in
   * db_apply_pragmas, and does its work (db_wal_hook). */
  m->autockpt = jo_env_int("JO_DB_WAL_AUTOCHECKPOINT", 1000, 0, 1048576);
  long long mb = jo_env_long("JO_DB_WAL_TRUNCATE_MB", 1024, 0, 1048576);
  m->trunc_frames = mb > 0 ? (mb << 20) / db_page_size(h) : 0;
  if (m->trunc_frames < 1 && mb > 0) m->trunc_frames = 1;
  sqlite3_wal_hook(h, db_wal_hook, m);
}

/* Unhook and release; call before closing the connection. */
static void conn_trace_remove(sqlite3 *h) {
  db_trace_mux *m = sqlite3_get_clientdata(h, "jo.trace");
  sqlite3_trace_v2(h, 0, NULL, NULL);     /* no callback can start after this */
  if (m) sqlite3_wal_hook(h, NULL, NULL);
  reg_del(h);
  if (!m) return;
  sqlite3_set_clientdata(h, "jo.trace", NULL, NULL);
  dblocktrace_free(m->lock);
  free(m->slow);
  free(m);
}

int db_readers_summary(char *buf, size_t cap, sqlite3 *self, int min_age_sec) {
  if (!buf || cap == 0) return 0;
  buf[0] = '\0';
  size_t used = 0;
  int found = 0;
  time_t now = time(NULL);
  pthread_mutex_lock(&g_reg_mu);
  for (int i = 0; i < g_reg_n; i++) {
    db_reg_entry *e = g_reg[i];
    if (e->h == self) continue;
    pthread_mutex_lock(&e->mu);
    for (int k = 0; k < DB_REG_STMTS; k++) {
      if (!e->run[k].st) continue;
      long age = (long) (now - e->run[k].t0);
      if (age < min_age_sec) continue;
      found++;
      if (used + 1 < cap) {
        int n = snprintf(buf + used, cap - used, "%s[%lds] %s",
                         used ? " | " : "", age, e->run[k].sql);
        if (n > 0) used += (size_t) n < cap - used ? (size_t) n : cap - used - 1;
      }
    }
    pthread_mutex_unlock(&e->mu);
  }
  pthread_mutex_unlock(&g_reg_mu);
  /* a newline inside a statement would break the one-line log record */
  for (char *c = buf; *c; c++) if (*c == '\n' || *c == '\r' || *c == '\t') *c = ' ';
  return found;
}

/* ---- the WAL guard: a log past a size is folded and truncated -------------
 *
 * WHY THE LOG GREW TO 152 GB (read from the code, 2026-12-13). SQLite folds
 * the log into the database (checkpoint) only up to the oldest frame a reader
 * still needs, and starts writing it from the top again only when a writer
 * finds it fully folded AND no reader holds a snapshot in it. Three things
 * stood in the way:
 *   - the automatic checkpoint is PASSIVE and runs on whichever thread
 *     commits; it never waits for a reader, so under 40 workers that always
 *     have some read in flight it folds part of the log and the log is never
 *     restarted;
 *   - the TRUNCATE that does wait for readers ran only from the wal-checkpoint
 *     thread/pod (collectors/pod/wal_checkpoint_pod.c) every 60-300 s, as 3
 *     attempts of 1-4 s: a reader older than the attempt (a long per-run read,
 *     an export walk, a statement stepped and left un-reset) outlives every
 *     attempt, and while it lives the log only grows;
 *   - nothing reacted to the log's SIZE: a log at 150 GB was retried on the
 *     same timer as one at 50 MB, and nobody bounded the reader.
 *
 * THE GUARD. Every connection's wal hook (db_wal_hook) compares the log's
 * length after each commit with $JO_DB_WAL_TRUNCATE_MB (default 1024, 0 =
 * off) and, past it, wakes this thread. The thread, on a connection of its
 * own:
 *   1. runs a PASSIVE checkpoint (no lock, no wait) and re-reads the length;
 *      under the threshold it goes back to sleep;
 *   2. runs a TRUNCATE that may wait $JO_DB_WAL_TRUNCATE_WAIT_MS (default
 *      3000) for the readers that hold the log; on success the -wal is 0 bytes;
 *   3. on failure says so, with the log and file sizes and the statements
 *      open for 5 s or more (db_readers_summary: the snapshot the log cannot
 *      be folded past), and retries with a backoff of 10 s doubling to 600 s
 *      for as long as the log stays past the threshold;
 *   4. BOUNDS THE READERS: on such a failure, a connection whose unfinished
 *      statements are all read-only and the oldest of them has run longer
 *      than $JO_DB_READER_MAX_SEC (default 1800, 0 = never) is interrupted
 *      (sqlite3_interrupt: its statement returns SQLITE_INTERRUPT), named in
 *      the log. A read that long is what grows the log without bound; a
 *      writer is never interrupted.
 * Every line states the log's length and the -wal file's size. It does not
 * replace the wal-checkpoint thread and pod; whichever runs second gets BUSY
 * from the first and retries on its own schedule. */
static pthread_mutex_t g_wg_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_wg_cv = PTHREAD_COND_INITIALIZER;
static char            g_wg_path[4096];   /* the file a kick asked for (under g_wg_mu) */
static int             g_wg_kicked;       /* under g_wg_mu */
static int             g_wg_started;      /* under g_wg_mu */
static atomic_llong    g_wg_quiet_until;  /* jo_mono_ms: kicks before this are ignored */
static atomic_long     g_wg_runs, g_wg_ok, g_wg_busy, g_wg_interrupts;

void db_wal_guard_stats(long *runs, long *ok, long *busy, long *interrupts) {
  if (runs) *runs = atomic_load(&g_wg_runs);
  if (ok) *ok = atomic_load(&g_wg_ok);
  if (busy) *busy = atomic_load(&g_wg_busy);
  if (interrupts) *interrupts = atomic_load(&g_wg_interrupts);
}

static long long wal_file_bytes(const char *dbfile) {
  char p[4200];
  snprintf(p, sizeof p, "%s-wal", dbfile);
  struct stat st;
  return stat(p, &st) == 0 ? (long long)st.st_size : 0;
}

int db_interrupt_old_readers(sqlite3 *self, long max_sec) {
  if (max_sec <= 0) return 0;
  int n = 0;
  time_t now = time(NULL);
  pthread_mutex_lock(&g_reg_mu);
  for (int i = 0; i < g_reg_n; i++) {
    db_reg_entry *e = g_reg[i];
    if (e->h == self) continue;
    long oldest = -1;
    int all_ro = 1;
    char sql[112] = "";
    /* e->mu also holds off a finalize of these statements: its PROFILE event
     * clears the slot under this mutex before SQLite frees the statement. */
    pthread_mutex_lock(&e->mu);
    for (int k = 0; k < DB_REG_STMTS; k++) {
      if (!e->run[k].st) continue;
      if (!sqlite3_stmt_readonly(e->run[k].st)) all_ro = 0;
      long age = (long)(now - e->run[k].t0);
      if (age > oldest) { oldest = age; snprintf(sql, sizeof sql, "%s", e->run[k].sql); }
    }
    pthread_mutex_unlock(&e->mu);
    if (oldest >= max_sec && all_ro) {
      for (char *c = sql; *c; c++) if (*c == '\n' || *c == '\r' || *c == '\t') *c = ' ';
      fprintf(stderr, "[wal] guard: interrupting a read open %ld s (over "
                      "JO_DB_READER_MAX_SEC=%ld) that holds the log: %s\n",
              oldest, max_sec, sql);
      sqlite3_interrupt(e->h);           /* thread-safe; the handle is live under g_reg_mu */
      n++;
    }
  }
  pthread_mutex_unlock(&g_reg_mu);
  return n;
}

/* One pass. 1 = the log is under the threshold (or was truncated), 0 = it is
 * still past it, -1 = no connection. */
int db_wal_guard_once(db_handle *own, long long trunc_bytes) {
  if (!own || !own->h) return -1;
  sqlite3 *h = own->h;
  const char *f = sqlite3_db_filename(h, "main");
  long ps = db_page_size(h);
  atomic_fetch_add(&g_wg_runs, 1);
  sqlite3_exec(h, "PRAGMA schema_version", NULL, NULL, NULL);   /* opens the WAL */
  int plog = -1, pckpt = -1;
  sqlite3_wal_checkpoint_v2(h, "main", SQLITE_CHECKPOINT_PASSIVE, &plog, &pckpt);
  if (plog >= 0 && (long long)plog * ps < trunc_bytes) return 1;
  long long fb = f ? wal_file_bytes(f) : -1;
  long wait = jo_env_long("JO_DB_WAL_TRUNCATE_WAIT_MS", 3000, 100, 600000);
  long saved = db_busy_ms_get(h);
  db_set_busy_ms(h, wait);
  int nlog = -1, nckpt = -1;
  long long t0 = jo_mono_ms();
  int rc = sqlite3_wal_checkpoint_v2(h, "main", SQLITE_CHECKPOINT_TRUNCATE, &nlog, &nckpt);
  long long ms = jo_mono_ms() - t0;
  db_set_busy_ms(h, saved > 0 ? saved : 5000);
  long long fa = f ? wal_file_bytes(f) : -1;
  if (rc == SQLITE_OK) {
    atomic_fetch_add(&g_wg_ok, 1);
    fprintf(stderr, "[wal] guard: log %lld MB past JO_DB_WAL_TRUNCATE_MB=%lld; TRUNCATE "
                    "folded %d frame(s) in %lld ms; -wal file %lld MB -> %lld MB\n",
            ((long long)plog * ps) >> 20, trunc_bytes >> 20, nckpt, ms, fb >> 20, fa >> 20);
    return 1;
  }
  atomic_fetch_add(&g_wg_busy, 1);
  char readers[3072];
  int nr = db_readers_summary(readers, sizeof readers, h, 5);
  fprintf(stderr, "[wal] guard: log %lld MB past JO_DB_WAL_TRUNCATE_MB=%lld (-wal file "
                  "%lld MB); PASSIVE folded %d of %d frames; TRUNCATE %s after %lld ms; "
                  "statements open 5 s or more: %s\n",
          ((long long)plog * ps) >> 20, trunc_bytes >> 20, fa >> 20, pckpt, plog,
          rc == SQLITE_BUSY ? "waited out by a reader" : sqlite3_errstr(rc), ms,
          nr > 0 ? readers : "none listed (a connection outside db.c, or another process)");
  long rmax = jo_env_long("JO_DB_READER_MAX_SEC", 1800, 0, 86400 * 30);
  atomic_fetch_add(&g_wg_interrupts, db_interrupt_old_readers(h, rmax));
  return 0;
}

static void wg_sleep_ms(long ms) {                  /* caller holds g_wg_mu */
#if defined(__APPLE__)
  struct timespec rel = { ms / 1000, (ms % 1000) * 1000000L };
  pthread_cond_timedwait_relative_np(&g_wg_cv, &g_wg_mu, &rel);
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  ts.tv_sec += ms / 1000; ts.tv_nsec += (ms % 1000) * 1000000L;
  if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
  pthread_cond_timedwait(&g_wg_cv, &g_wg_mu, &ts);
#endif
}

static void *wal_guard_thread(void *arg) {
  (void)arg;
  db_handle own = {0};
  char open_path[4096] = "";
  long backoff = 10;
  pthread_mutex_lock(&g_wg_mu);
  for (;;) {
    while (!g_wg_kicked) pthread_cond_wait(&g_wg_cv, &g_wg_mu);
    g_wg_kicked = 0;
    char path[4096];
    snprintf(path, sizeof path, "%s", g_wg_path);
    pthread_mutex_unlock(&g_wg_mu);
    if (own.h && strcmp(open_path, path)) db_close(&own);
    if (!own.h && db_attach(&own, path) == 0) snprintf(open_path, sizeof open_path, "%s", path);
    long long mb = jo_env_long("JO_DB_WAL_TRUNCATE_MB", 1024, 0, 1048576);
    int r = own.h && mb > 0 ? db_wal_guard_once(&own, mb << 20) : 1;
    if (!own.h)
      fprintf(stderr, "[wal] guard: cannot open %s; the log is left to the "
                      "wal-checkpoint thread\n", path);
    /* Past the threshold still: kicks are ignored until the backoff runs out,
     * then the thread tries again by itself (a quiet database commits
     * nothing that would kick it). Under it: the next kick runs at once. */
    long wait = r == 0 || !own.h ? backoff : 0;
    backoff = r == 0 ? (backoff * 2 > 600 ? 600 : backoff * 2) : 10;
    atomic_store(&g_wg_quiet_until, jo_mono_ms() + wait * 1000);
    pthread_mutex_lock(&g_wg_mu);
    if (wait > 0) {
      long long until = jo_mono_ms() + wait * 1000;
      for (long long rest; (rest = until - jo_mono_ms()) > 0;) wg_sleep_ms((long)rest);
      if (r == 0) g_wg_kicked = 1;                  /* retry on our own */
    }
  }
  return NULL;
}

static void wal_guard_kick(sqlite3 *h, long long frames) {
  (void)frames;
  if (jo_mono_ms() < atomic_load(&g_wg_quiet_until)) return;   /* no lock per commit */
  const char *f = sqlite3_db_filename(h, "main");
  if (!f || !*f) return;                                       /* :memory: / temp */
  pthread_mutex_lock(&g_wg_mu);
  if (!g_wg_started) {
    pthread_t th;
#if !defined(__APPLE__)
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&g_wg_cv, &a);
    pthread_condattr_destroy(&a);
#endif
    if (pthread_create(&th, NULL, wal_guard_thread, NULL) == 0) {
      pthread_detach(th);
      g_wg_started = 1;
    } else {
      g_wg_started = -1;
      fprintf(stderr, "[wal] guard thread not started; the log is left to the "
                      "wal-checkpoint thread\n");
    }
  }
  if (g_wg_started == 1 && !g_wg_kicked) {
    snprintf(g_wg_path, sizeof g_wg_path, "%s", f);
    g_wg_kicked = 1;
    pthread_cond_signal(&g_wg_cv);
  }
  /* until the thread has run this pass, further commits need not lock */
  atomic_store(&g_wg_quiet_until, jo_mono_ms() + 1000);
  pthread_mutex_unlock(&g_wg_mu);
}

int db_boot_checkpoint(db_handle *db) {
  if (!db || !db->h) return -1;
  const char *off = getenv("JO_NO_BOOT_CHECKPOINT");
  if (off && *off && strcmp(off, "0")) return 0;
  long long t0 = jo_mono_ms();
  int nlog = -1, nckpt = -1;
  /* Another process may have the database open (a second server, a CLI
   * run); TRUNCATE then waits busy_timeout and gives up, which is fine. */
  int rc = sqlite3_wal_checkpoint_v2(db->h, "main", SQLITE_CHECKPOINT_TRUNCATE,
                                     &nlog, &nckpt);
  long secs = (long) ((jo_mono_ms() - t0) / 1000);
  if (rc != SQLITE_OK) {
    fprintf(stderr, "[db] boot checkpoint did not complete (%s) after %ld s; "
                    "the write-ahead log keeps its size\n",
            sqlite3_errmsg(db->h), secs);
    return -1;
  }
  if (nlog > 0 || secs >= 2)
    fprintf(stderr, "[db] boot checkpoint: %d frame(s) folded into the database "
                    "and the write-ahead log truncated in %ld s\n",
            nlog > 0 ? nlog : 0, secs);
  return 0;
}

/* ---- which file is "the database" when the caller names none ----------------
 *
 * $JO_DB, when set. Otherwise the compiled-in $JO_REPO_ROOT/data/japanmap.db,
 * which on the machine that built the binary is the LIVE database, and that
 * default used to apply to everything: `make selftest` ran a full
 * integrity_check over it, a `--run` from a tool wrote into it, and a unit
 * test started by hand without JO_DB opened it and applied schema and
 * migrations to it. So the default now has to be asked for:
 * db_allow_default_path() is called by main() for --serve, --sched and
 * --live-db, and by nothing else. Every other process names its database with
 * JO_DB or is refused here, with the reason on stderr. */
static atomic_int g_default_path_ok;
void db_allow_default_path(void) { atomic_store(&g_default_path_ok, 1); }

const char *db_default_path(void) {
  const char *e = getenv("JO_DB");
  if (e && *e) return e;
  if (atomic_load(&g_default_path_ok)) return JO_REPO_ROOT "/data/japanmap.db";
  fprintf(stderr, "[db] no database named: JO_DB is not set, and the built-in "
                  "default (%s/data/japanmap.db) is the live database, which "
                  "only --serve, --sched or --live-db may open. Set JO_DB to a "
                  "scratch file.\n", JO_REPO_ROOT);
  return NULL;
}

/* Secondary connection — see db_attach() in db.h. Deliberately does NOT apply
 * schema.sql or the boot migrations: those ran on the primary handle at boot,
 * and re-running them from a worker thread while the event loop is serving
 * requests means concurrent DDL on a live WAL database for no gain. */
int db_attach(db_handle *db, const char *db_path) {
  if (!db) return 1;
  const char *dbp = db_path ? db_path : db_default_path();
  if (!dbp) { db->h = NULL; return 1; }             /* refused, and said why */
  pthread_once(&vec_once, vec_register);
  int rc = sqlite3_open_v2(dbp, &db->h, SQLITE_OPEN_READWRITE, NULL);
  if (rc != SQLITE_OK) {
    fprintf(stderr, "[db] attach failed: %s\n", sqlite3_errmsg(db->h));
    sqlite3_close(db->h);
    db->h = NULL;
    return 1;
  }
  /* The same set as the primary handle — these are per-connection, and this
   * is the connection kind that does the bulk of the reading. */
  db_apply_pragmas(db->h);
  conn_trace_install(db->h);
  return 0;
}

/* See db.h. Deliberately falls back rather than failing: an off-loop pod that
 * cannot get its own connection should run slightly unsafely and log it, not
 * silently do nothing (which is what a hard failure would look like from the
 * outside — an investigation that "found nothing"). */
db_handle *db_worker_open(db_handle *own, db_handle *fallback) {
  if (!own) return fallback;
  own->h = NULL;
  if (db_attach(own, NULL) == 0) {
    /* The same lock-wait limit the scheduler's workers get (scheduler.c
     * worker_attach). db_attach's 5 s default is for one writer; a manual
     * POST /run or a source-page build lands in the middle of the scheduler's
     * 40 bulk writers, and its sources-row write failed with "database is
     * locked" while the fleet held the WAL write lock (seen 2026-12-06: the
     * run reported success, its sources row and fetch_log were not written).
     * Through db_set_busy_ms so the wait queues on the writer gate. */
    db_set_busy_ms(own->h, jo_env_long("JO_SCHED_DB_BUSY_MS", 120000, 1000, 3600000));
    return own;
  }
  fprintf(stderr, "[db] worker connection failed; falling back to the shared "
                  "handle (its transactions can now interleave)\n");
  return fallback;
}

void db_worker_close(db_handle *own) {
  if (own && own->h) db_close(own);
}

/* Create the parent directory of `path`, one level, best effort.
 *
 * SQLITE_OPEN_CREATE creates the FILE, never the DIRECTORY, and data/ is
 * gitignored — so on a fresh clone the very first run died with
 * "[db] open failed: unable to open database file" and nothing worked,
 * including read-only commands like --list-sources and --selftest, because
 * main() opens the DB before it parses argv. A clone that cannot start is a
 * bad first impression for a defect that is one mkdir. */
static void ensure_parent_dir(const char *path) {
  char buf[1024];
  snprintf(buf, sizeof buf, "%s", path);
  char *slash = strrchr(buf, '/');
#ifdef _WIN32
  char *bs = strrchr(buf, '\\');
  if (bs && (!slash || bs > slash)) slash = bs;
#endif
  if (!slash || slash == buf) return;
  *slash = 0;                                 /* buf is now the parent dir */
  if (!*buf) return;
  struct stat st;
  if (stat(buf, &st) == 0) return;            /* already there */

  /* Every missing level, not just the last one: mkdir() creates ONE
   * directory, so a JO_DB pointing somewhere two levels deep would still fail
   * with the same unhelpful "unable to open database file". Walk the path and
   * create each component; errors stay silent here because the real diagnosis
   * is sqlite's own message a few lines below, which the caller already
   * prints. */
  for (char *p = buf + 1; *p; p++) {
    if (*p != '/'
#ifdef _WIN32
        && *p != '\\'
#endif
       ) continue;
    char sep = *p;
    *p = 0;
    if (stat(buf, &st) != 0) mkdir(buf, 0755);
    *p = sep;
  }
  mkdir(buf, 0755);
}

static void alert_events_unique_migrate(db_handle *db);   /* below db_open */
static void anomaly_verdict_migrate(db_handle *db);       /* below db_open */

/* ORDERED MIGRATIONS (audit OPS-05). `PRAGMA user_version` is the number of
 * the last migration this file has had applied; JO_SCHEMA_VERSION is the
 * number of the last one in the table below. db_open() runs, in order, every
 * migration whose version is above the file's, each in ONE transaction that
 * also stamps its own version (so a failed one rolls back and leaves the old
 * number, and the next boot retries it). A file stamped by a NEWER binary is
 * refused at open, before any statement touches it.
 *
 * To change the schema in a way an older binary must not run against: append
 * a row (next number, never renumber, never edit a shipped row's effect) and
 * bump JO_SCHEMA_VERSION. Every migration must be idempotent: a database
 * stamped 1 before this table existed has had SOME of the column adds applied
 * by earlier binaries and not others, and a fresh database (version 0) runs
 * the whole table over the schema.sql it was just given. ensure_column()
 * probes table_info, which is what makes that safe.
 *
 *   own_txn = 0  the runner wraps fn in BEGIN IMMEDIATE ... COMMIT.
 *   own_txn = 1  fn manages its own transaction (it needs writable_schema or
 *                a temp table across COMMIT); the runner stamps afterwards.
 *
 * What stays OUTSIDE the table: alert_events_unique_migrate() and
 * anomaly_verdict_migrate() (self-guarded repairs of an index and a CHECK
 * that a deployed database can lack at ANY version: tests drop the index at
 * the current version and expect the next open to rebuild it), and the
 * per-module *_migrate()/ensure_schema() passes below (translate, media, FTS, ...). They are not versioned steps:
 * they run on every boot, are cheap when there is nothing to do, and several
 * create indexes over columns migration 2 adds. ALTER TABLE ADD COLUMN calls
 * in OTHER modules (collector_ttl, entity_stats, tenantapi, station_merges,
 * vecindex) are likewise still ad hoc. */
#define JO_SCHEMA_VERSION 3

typedef struct {
  int version;
  const char *name;
  int own_txn;
  void (*fn)(db_handle *db);
} db_migration;

/* 2: every column added to a schema.sql table after the table was first
 * created. The statements are the ones db_open() used to run inline on every
 * boot, in the same order. */
static void mig_boot_columns(db_handle *db) {
  ensure_column(db, "sources", "schedule_mode",
    "TEXT NOT NULL DEFAULT 'map_cron' "
    "CHECK(schedule_mode IN ('map_cron','search_only'))");

  /* Where a collector stopped reading, so a collection larger than one run's
   * page budget is read over a cycle rather than from page 1 forever
   * (source.h's resume_in / resume_out, core/scheduler.c's resume load/store).
   * One row per scheduled source already exists here; this is one more column
   * on it, not a table of its own. */
  ensure_column(db, "source_sched_state", "resume_token", "TEXT");
  /* The cadence an adaptive row re-measured from its newest stored item
   * (source_def.adaptive_interval, core/scheduler.c sched_freshness_measure).
   * NULL = not measured / undated rows: the declared interval stands. */
  ensure_column(db, "source_sched_state", "freshness_interval", "INTEGER");

  /* Notification inbox (roadmap item 11): read/unread state per event. */
  ensure_column(db, "alert_events", "read_at", "TEXT");
  /* The rule's name, stamped when the rule is deleted: events outlive their
   * rule (they are the inbox's history), and the inbox/export still name it. */
  ensure_column(db, "alert_events", "rule_name", "TEXT");

  /* Correlation scoring (roadmap item 22): significance over co-mention
   * edges. NULL until the stats pod has run, and NULL for pairs below the
   * support floor — a missing score is "not enough evidence", not zero. */
  ensure_column(db, "entity_relationships", "pmi",      "REAL");
  ensure_column(db, "entity_relationships", "lift",     "REAL");
  ensure_column(db, "entity_relationships", "co_count", "INTEGER");
  ensure_column(db, "entity_relationships", "stats_at", "TEXT");

  /* Breach exposure monitoring (roadmap item 24): the email host, so a domain
   * monitor is an index seek instead of an unindexable LIKE '%@host' scan over
   * the whole corpus. The INDEX on this column is created by
   * breach_monitor_migrate(), not schema.sql — schema.sql runs above this
   * block, so it would reference a column that does not exist yet. */
  ensure_column(db, "breach_items", "value_domain", "TEXT");

  /* House rule 4b, "emitting is not storing either". fetch_log.records_fetched
   * counts emit() CALLS; this counts the DISTINCT rows those calls left
   * behind. They differ whenever a source's records key onto each other in the
   * sink's uid — ECDC_RESPIRATORY emitted 12,648 and stored 31 — and until
   * this column existed there was nowhere to see that except by eye, in one
   * run, on stderr.
   *
   * NO DEFAULT, deliberately. Every fetch_log row written before this
   * migration is NULL here, and NULL is the truth about them: the number was
   * not measured. A `DEFAULT 0` would backfill the entire history with a
   * measurement nobody took and make every archived run look like total loss.
   * A NEGATIVE value is a floor, not a count — see fetch_log_set_stored() in
   * core/scheduler.c. */
  ensure_column(db, "fetch_log", "stored", "INTEGER");
  /* transfer size of the run (every response body, retries included); NULL
   * on rows written before the column existed = not measured */
  ensure_column(db, "fetch_log", "bytes_fetched", "INTEGER");

  /* Evidence capture (roadmap 17) is per-source OPT-IN and defaults OFF. 415
   * sources on schedules down to 60s would fill a disk in days otherwise, and
   * the hot-path check fails closed if this column is missing. */
  ensure_column(db, "sources", "capture_evidence", "INTEGER NOT NULL DEFAULT 0");

  /* Content change detection (roadmap 26). watch_content is tri-state:
   * NULL = use the source type's default, 0 = never, 1 = always. Its index is
   * created inside content_change_ensure_schema() for the same reason as
   * above — the column does not exist when schema.sql runs. */
  ensure_column(db, "sources", "watch_content", "INTEGER");
  /* DERIVED labels, never renames (core/source_category.h): `category` stays
   * what the source declared; these say which of source.h's 31 categories it
   * belongs to and how that was decided ('declared' | 'derived'). */
  ensure_column(db, "sources", "category_canonical", "TEXT");
  ensure_column(db, "sources", "category_provenance", "TEXT");
  ensure_column(db, "sources", "category_confidence", "REAL");
  /* What a pivot can be asked about (core/source_card.h: a SC_ET_* mask
   * derived from its declaration) and the facts it was derived from. NULL on
   * a non-pivot; 0 with NULL provenance on an unlabelled pivot. */
  ensure_column(db, "sources", "entity_types", "INTEGER");
  ensure_column(db, "sources", "entity_types_provenance", "TEXT");
  /* The workspace run list names each run's query (searchapi_runs). */
  ensure_column(db, "search_run_owners", "query", "TEXT");

  /* Media analysis (roadmap 27). media_migrate() owns the rest, including the
   * one index that references the column added just above. */
  ensure_column(db, "intel_items", "media_scanned_at", "TEXT");

  /* Camera stills (roadmap 28). Cameras are intel_items rows
   * ("camera-discovery|<uid>") — there is no separate cameras table — so the
   * opt-in flag lives there. camera_stills_migrate() owns the partial index
   * over it, for the usual schema.sql-ordering reason. */
  ensure_column(db, "intel_items", "capture_stills", "INTEGER NOT NULL DEFAULT 0");

  /* The sink's unchanged-re-fetch path (core/intel.c, UNCHANGED RE-FETCH):
   * content_hash is the 128-bit digest of what the upsert writes, compared on
   * the next fetch of the same uid; last_seen_at is the one column a re-fetch
   * of unchanged content still moves. Unindexed on purpose — that is what
   * makes the write cheap. NULL on every row written before the column existed,
   * which just means its first re-fetch is a full write, as before. */
  ensure_column(db, "intel_items", "content_hash", "BLOB");
  ensure_column(db, "intel_items", "last_seen_at", "TEXT");
}

/* 3: consecutive complete reads that changed nothing (core/scheduler.c,
 * sched_stable_apply): what stretches a static row's cadence. NULL = 0. */
static void mig_stable_runs(db_handle *db) {
  ensure_column(db, "source_sched_state", "stable_runs", "INTEGER");
}

static const db_migration DB_MIGRATIONS[] = {
  { 2, "boot-columns",             0, mig_boot_columns },
  { 3, "stable-runs",              0, mig_stable_runs },
};

/* Run the migrations above `from`. 0 = every one applied and stamped. */
static int db_run_migrations(db_handle *db, int from) {
  for (size_t i = 0; i < sizeof DB_MIGRATIONS / sizeof DB_MIGRATIONS[0]; i++) {
    const db_migration *m = &DB_MIGRATIONS[i];
    if (m->version <= from) continue;
    char pv[48], *err = NULL;
    snprintf(pv, sizeof pv, "PRAGMA user_version=%d;", m->version);
    if (!m->own_txn) {
      if (sqlite3_exec(db->h, "BEGIN IMMEDIATE;", NULL, NULL, &err) != SQLITE_OK) goto fail;
      m->fn(db);
      if (sqlite3_exec(db->h, pv, NULL, NULL, &err) != SQLITE_OK ||
          sqlite3_exec(db->h, "COMMIT;", NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_exec(db->h, "ROLLBACK;", NULL, NULL, NULL);
        goto fail;
      }
    } else {
      m->fn(db);
      if (sqlite3_exec(db->h, pv, NULL, NULL, &err) != SQLITE_OK) goto fail;
    }
    fprintf(stderr, "[db] schema version %d -> %d (%s)\n", from, m->version, m->name);
    from = m->version;
    continue;
fail:
    fprintf(stderr, "[db] migration %d (%s) failed: %s\n", m->version, m->name,
            err ? err : sqlite3_errmsg(db->h));
    sqlite3_free(err);
    return 1;
  }
  return 0;
}

static int db_user_version(db_handle *db) {
  sqlite3_stmt *st = NULL;
  int v = -1;
  if (sqlite3_prepare_v2(db->h, "PRAGMA user_version;", -1, &st, NULL) == SQLITE_OK) {
    if (sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
  }
  return v;
}

int db_open(db_handle *db, const char *db_path, const char *schema_path) {
  const char *dbp = db_path ? db_path : db_default_path();
  if (!dbp) { db->h = NULL; return 1; }             /* refused, and said why */
  const char *scp = schema_path ? schema_path
    : (getenv("JO_SCHEMA") ? getenv("JO_SCHEMA") : JO_REPO_ROOT "/native/core/schema.sql");

  ensure_parent_dir(dbp);

  pthread_once(&vec_once, vec_register);
  int rc = sqlite3_open_v2(dbp, &db->h,
                           SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
  if (rc != SQLITE_OK) {
    fprintf(stderr, "[db] open failed: %s\n", sqlite3_errmsg(db->h));
    return 1;
  }
  /* Mirror database.js: WAL + sane pragmas. */
  db_apply_pragmas(db->h);
  conn_trace_install(db->h);

  int file_ver = db_user_version(db);
  if (file_ver > JO_SCHEMA_VERSION) {
    fprintf(stderr, "[db] REFUSING to open %s: its schema version is %d but this "
                    "binary only understands up to %d. Run a newer build, or "
                    "restore a backup made by this one.\n",
            dbp, file_ver, JO_SCHEMA_VERSION);
    db_close(db);
    return 1;
  }

  char *schema = slurp(scp);
  if (!schema) {
    fprintf(stderr, "[db] cannot read schema: %s\n", scp);
    return 1;
  }
  char *err = NULL;
  rc = sqlite3_exec(db->h, schema, NULL, NULL, &err);
  free(schema);
  if (rc != SQLITE_OK) {
    fprintf(stderr, "[db] schema apply failed: %s\n", err ? err : "?");
    sqlite3_free(err);
    return 1;
  }
  /* Boot migrations (idempotent, same discipline as the tenancy ALTERs in
   * Node). schema.sql is generated from the live DB so new runtime-only
   * columns are added here, not in the generated schema.
   *
   * SQLite has no "ADD COLUMN IF NOT EXISTS", and schema.sql re-runs on every
   * boot, so a bare ALTER would error on the second start. ensure_column()
   * probes table_info first — this is THE way to add a column in this
   * codebase, inside a numbered migration (DB_MIGRATIONS above); do not
   * append it to the generated schema.sql instead, because
   * CREATE TABLE IF NOT EXISTS silently skips an existing table and the
   * column would never appear on any deployed database. */
  if (db_run_migrations(db, file_ver < 0 ? 0 : file_ver) != 0) {
    db_close(db);                     /* also unhooks the trace and the registry entry */
    return 1;
  }
  alert_events_unique_migrate(db);
  anomaly_verdict_migrate(db);

  /* Translation (roadmap 29) owns its own migration: its pending-scan partial
   * index references title_en/translated_at/translate_failed, which do not
   * exist until its own ensure_column calls have run. Putting that index in
   * schema.sql (which executes above this block) would fail with "no such
   * column", abandon the rest of the script, and brick first boot. */
  translate_migrate(db);

  /* Breach-derived entity/mention quarantine. Breach ingest used to write the
   * cleartext identifier into the SHARED entity graph (tenant_id NULL) and
   * into entities_fts, where /api/entities/... — which has no role check — served
   * it to any authenticated viewer, bypassing the platform-operator gate that
   * every other door onto the corpus carries. Those rows now carry a reserved
   * tenant sentinel so they fall out of the ordinary shared-graph predicate by
   * construction. This runs the one-time backfill for rows earlier ingests
   * already wrote; entitystore.c self-heals if it is ever missed, but doing it
   * at boot means the first entity request after a deploy is not the one that
   * pays for a corpus-sized UPDATE. */
  es_breach_scope_migrate(db);

  /* Near-duplicate clustering (roadmap 25) likewise owns its own migration:
   * idx_intel_items_cluster and its partial backfill index both reference
   * columns added below, so they cannot live in schema.sql either. */
  simhash_ensure_schema(db);
  content_change_ensure_schema(db);
  media_migrate(db);
  camera_stills_migrate(db);

  /* Which workspace's search produced a shared row (core/intel_attr.h): the
   * search routes read it, so it exists from boot, not from the first run. */
  intel_attr_ensure(db);

  /* Stories and novelty from the embedding pod's post-batch hook (core/
   * story.h): intel_items.story_id (separate from simhash's cluster_id) and
   * .novelty, plus the story index and the hook's pending queue. */
  story_migrate(db);
  /* Semantic alert rules' stored vectors (core/alert_sem.h). */
  alert_sem_migrate(db);
  /* Operator overrides of the similarity thresholds (core/thresholds.h):
   * the table, then the in-memory cache every threshold_get() reads. */
  threshold_migrate(db);

  /* Widen intel_items_fts to also index link/author/tags/properties. No-op
   * unless the live index is still the old column set. Deliberately LAST of
   * the migrations: it rewinds translate.c's FTS watermark (so translate_state
   * must already exist) and recreates the uid_map rowid index that
   * translate_migrate() created. It is also the only migration here that can
   * take minutes on a large corpus — everything cheap has already run, so a
   * JO_FTS_REBUILD=0 boot skips only this. */
  fts_schema_migrate(db);
  /* Entity norm_key/readings re-key (ENTITY_NORM_VERSION); after the FTS
   * migration so entities_fts is already at the shape it re-indexes into. */
  es_norm_migrate(db);

  /* Every registered source gets a sources-table row (idempotent). */
  db_seed_sources(db);

  /* Give the planner statistics to choose between the intel_items indexes.
   * PRAGMA optimize, not a bare ANALYZE: it re-analyses only tables whose
   * stats are actually stale, and analysis_limit caps the scan per index so
   * boot cost stays bounded on a large corpus instead of growing with it. */
  sqlite3_exec(db->h, "PRAGMA analysis_limit=1000;", NULL, NULL, NULL);
  sqlite3_exec(db->h, "PRAGMA optimize;", NULL, NULL, NULL);

  fprintf(stderr, "[db] opened %s, schema applied (%d objects)\n",
          dbp, db_object_count(db));
  return 0;
}

void db_close(db_handle *db) {
  /* close_v2: a statement some caller forgot to finalize (an intel sink
   * never freed) turns the connection into a zombie that closes with its last
   * statement, instead of sqlite3_close()'s SQLITE_BUSY and a leaked handle. */
  if (db && db->h) {
    conn_trace_remove(db->h);
    sqlite3_close_v2(db->h);
    db->h = NULL;
  }
}

int db_integrity_ok(db_handle *db, char *out, int out_sz) {
  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(db->h, "PRAGMA integrity_check;", -1, &st, NULL) != SQLITE_OK)
    return 0;
  int ok = 0;
  if (sqlite3_step(st) == SQLITE_ROW) {
    const unsigned char *v = sqlite3_column_text(st, 0);
    if (v) {
      if (out && out_sz > 0) { strncpy(out, (const char *)v, out_sz - 1); out[out_sz - 1] = 0; }
      ok = strcmp((const char *)v, "ok") == 0;
    }
  }
  sqlite3_finalize(st);
  return ok;
}

/* ONE EVENT PER (rule, item), ENFORCED BY THE TABLE.
 *
 * Dedup used to be check-then-insert in core/alert_eval.c fire(): SELECT for
 * a recent event, then INSERT. The ingest path (intel.c, on the collector's
 * thread) and the entity sweep (its own thread, own connection) both reach
 * fire() for the same rule and item, and nothing stopped both SELECTs from
 * running before either INSERT — two events, two deliveries, one match. A
 * UNIQUE index turns the race into an INSERT OR IGNORE that one side loses.
 *
 * Existing duplicates must go first or the index cannot be built. Kept per
 * pair: the deliverable row (suppressed=0) over a storm marker, then the
 * earliest; the deliveries queued for the dropped rows go with them, since
 * they are the double notifications this exists to stop. Runs once: after
 * the index exists there is nothing left to dedupe. breach_monitor.c already
 * wrote at most one row per (rule, item) through its NOT EXISTS guard, so
 * its rows are unaffected. */
static void alert_events_unique_migrate(db_handle *db) {
  sqlite3_stmt *st = NULL;
  int have = 0;
  if (sqlite3_prepare_v2(db->h,
        "SELECT 1 FROM sqlite_master WHERE type='index' AND"
        " name='ux_alert_events_rule_item'", -1, &st, NULL) == SQLITE_OK) {
    have = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
  }
  if (have) return;
  static const char *MARK =
    "BEGIN IMMEDIATE;"
    "CREATE TEMP TABLE IF NOT EXISTS _ae_dup(id TEXT PRIMARY KEY);"
    "DELETE FROM _ae_dup;"
    "INSERT INTO _ae_dup(id) SELECT id FROM ("
    "  SELECT id, ROW_NUMBER() OVER (PARTITION BY rule_id, item_uid"
    "    ORDER BY suppressed ASC, matched_at ASC, rowid ASC) AS rn"
    "  FROM alert_events) WHERE rn > 1;";
  static const char *APPLY =
    "DELETE FROM alert_deliveries WHERE event_id IN (SELECT id FROM _ae_dup);"
    "DELETE FROM alert_events WHERE id IN (SELECT id FROM _ae_dup);"
    "CREATE UNIQUE INDEX IF NOT EXISTS ux_alert_events_rule_item"
    "  ON alert_events(rule_id, item_uid);"
    "DROP TABLE _ae_dup;"
    "COMMIT;";
  char *err = NULL;
  long dups = 0;
  int rc = sqlite3_exec(db->h, MARK, NULL, NULL, &err);
  if (rc == SQLITE_OK &&
      sqlite3_prepare_v2(db->h, "SELECT count(*) FROM _ae_dup", -1, &st,
                         NULL) == SQLITE_OK) {
    if (sqlite3_step(st) == SQLITE_ROW) dups = (long)sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
  }
  if (rc == SQLITE_OK) rc = sqlite3_exec(db->h, APPLY, NULL, NULL, &err);
  if (rc != SQLITE_OK) {
    fprintf(stderr, "[db] alert_events unique-index migration failed: %s — "
                    "duplicate fires stay possible until it succeeds\n",
            err ? err : "?");
    sqlite3_free(err);
    sqlite3_exec(db->h, "ROLLBACK", NULL, NULL, NULL);
    return;
  }
  if (dups)
    fprintf(stderr, "[db] alert_events: removed %ld duplicate (rule, item) "
                    "event(s) before adding ux_alert_events_rule_item\n", dups);
}

int db_object_count(db_handle *db) {
  sqlite3_stmt *st = NULL;
  const char *q =
    "SELECT COUNT(*) FROM sqlite_master "
    "WHERE name NOT LIKE 'sqlite_%' "
    "AND name NOT GLOB '*_fts_data' AND name NOT GLOB '*_fts_idx' "
    "AND name NOT GLOB '*_fts_content' AND name NOT GLOB '*_fts_docsize' "
    "AND name NOT GLOB '*_fts_config' AND sql IS NOT NULL;";
  if (sqlite3_prepare_v2(db->h, q, -1, &st, NULL) != SQLITE_OK) return -1;
  int n = (sqlite3_step(st) == SQLITE_ROW) ? sqlite3_column_int(st, 0) : -1;
  sqlite3_finalize(st);
  return n;
}

/* collector_anomaly.verdict has a CHECK list, and core/maint_detect.c files a
 * `never_produced` verdict that the list did not admit: the INSERT failed
 * (unchecked) and the log line said "anomaly opened" — the fleet's silent-empty
 * cohort was detected and then thrown away. The list is widened in schema.sql
 * for fresh databases; a deployed table keeps its old CHECK (CREATE TABLE IF
 * NOT EXISTS skips it), so this widens the stored text in place. Widening a
 * CHECK cannot invalidate an existing row, which is what makes rewriting
 * sqlite_master safe here; schema_version is bumped so this connection
 * re-reads it. Idempotent: once the text carries the verdict it does nothing. */
static void anomaly_verdict_migrate(db_handle *db) {
  sqlite3_stmt *st = NULL;
  int need = 0;
  if (sqlite3_prepare_v2(db->h,
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name='collector_anomaly'"
        " AND sql LIKE '%''sanity_failed'',%' AND sql NOT LIKE '%never_produced%'",
        -1, &st, NULL) == SQLITE_OK) {
    need = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
  }
  if (!need) return;
  char *err = NULL;
  int rc = sqlite3_exec(db->h,
    "BEGIN IMMEDIATE;"
    "PRAGMA writable_schema=ON;"
    "UPDATE sqlite_master SET sql=replace(sql,'''sanity_failed'',',"
    "'''sanity_failed'',''never_produced'',') WHERE type='table' AND"
    " name='collector_anomaly' AND sql NOT LIKE '%never_produced%';"
    "PRAGMA writable_schema=OFF;"
    "COMMIT;", NULL, NULL, &err);
  if (rc != SQLITE_OK) {
    fprintf(stderr, "[db] collector_anomaly verdict migration failed: %s\n", err ? err : "?");
    sqlite3_free(err);
    sqlite3_exec(db->h, "PRAGMA writable_schema=OFF;ROLLBACK;", NULL, NULL, NULL);
    return;
  }
  sqlite3_stmt *sv = NULL;
  long v = 0;
  if (sqlite3_prepare_v2(db->h, "PRAGMA schema_version", -1, &sv, NULL) == SQLITE_OK) {
    if (sqlite3_step(sv) == SQLITE_ROW) v = (long)sqlite3_column_int64(sv, 0);
    sqlite3_finalize(sv);
  }
  char q[64];
  snprintf(q, sizeof q, "PRAGMA schema_version=%ld", v + 1);
  sqlite3_exec(db->h, q, NULL, NULL, NULL);
  fprintf(stderr, "[db] migrated: collector_anomaly.verdict admits never_produced\n");
}
