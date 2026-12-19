/* collectors/pod/wal_checkpoint_pod.c — fold the WAL back into the database
 * on a schedule, forcibly.
 *
 * WHY A POD. core/db.c sets journal_size_limit=256MB, and that limit is only
 * applied AFTER a checkpoint completes. SQLite's automatic checkpoints are
 * PASSIVE: they copy what they can and stop at the first frame some reader's
 * snapshot still needs. On this server some connection is always inside a
 * read transaction (the API, the enricher, the embed backfill, the scheduler's
 * own status sweeps), so a passive checkpoint never reaches the end of the
 * log, the log is never truncated, and the limit never fires.
 *
 * Measured 2026-09-21: after 15 hours of cold fill the database was 57.9 GB
 * and its -wal was 98.2 GB. The host volume hit 0.1 GB free, WSL refused to
 * start its VM, and every measurement process on the box died mid-run. The
 * same shape at 9.75 GB is what the db.c comment already records from
 * 2026-09-15; the cap did not help either time because nothing ever completed
 * a checkpoint for it to apply to.
 *
 * WHAT THIS DOES, AND WHAT IT USED TO DO. Every five minutes, from the
 * scheduler worker connection the pod is handed:
 *
 *   1. A PASSIVE checkpoint. It takes no writer lock and never calls the busy
 *      handler: it copies every frame no reader still needs and returns. On a
 *      quiet moment that is the whole log, and SQLite then reuses the WAL
 *      from its beginning as soon as the readers that predate it move on, so
 *      the file stops growing even when step 2 does not succeed.
 *   2. A TRUNCATE checkpoint, in up to WAL_TRUNC_TRIES short attempts of
 *      WAL_TRUNC_WAIT_MS each, with a gap between them. This is the step that
 *      shrinks the -wal file to zero.
 *
 * WHY THE TRUNCATE MUST BE SHORT. A RESTART/TRUNCATE checkpoint takes the
 * database's WRITER lock first and then waits — holding it — for readers whose
 * snapshots still need the log. This pod used to wait up to 20 s in one go.
 * db.c gives every connection a gate-aware busy limit (db_set_busy_ms; the
 * scheduler workers and the search pipeline raise theirs to 30 s; the event
 * loop and the off-loop API workers keep the default), so any reader holding a snapshot past 5 s (an export walk, an
 * /api/status build) made those writers fail with "database is locked" while
 * the pod sat on the lock: intel.c's emit() rolled back and returned -1, the scheduler's counting
 * sink skipped the error so the run line still looked whole, event-loop writes
 * stalled 5 s, and audit_write lost rows. The checkpoint that was meant to
 * protect the disk was costing records.
 *
 * Now the writer lock is held for at most WAL_TRUNC_WAIT_MS at a time — well
 * under the 5 s every other connection will wait — and released between
 * attempts so the writers queued behind it get through. A reader that outlives
 * every attempt costs a skipped TRUNCATE (the PASSIVE pass already folded what
 * it could), never a lost write. The pod says so, with the WAL size, so a
 * leaked statement is still a log line instead of a full disk.
 *
 * THE CONNECTION IS BORROWED. ctx->db is the scheduler worker's own handle
 * (db_set_busy_ms 30000, set in scheduler.c's worker_thread). The pod used to
 * leave its 20 s timeout behind on it, silently changing how every later
 * collector run on that worker waited for the lock. The previous limit is read
 * back with db_busy_ms_get and restored with db_set_busy_ms on every path out.
 * Never PRAGMA busy_timeout / sqlite3_busy_timeout here: they replace the
 * gate-aware handler and read 0 under it.
 *
 * THE LIMITS HAVE MOVED SINCE (checked 2026-12-14 against core/db.c). The
 * default busy limit is now JO_DB_BUSY_MS (20 s; the scheduler workers set
 * JO_SCHED_DB_BUSY_MS, 120 s), not the 5 s the paragraphs above and the
 * constants below were sized against; the attempt lengths here are still far
 * under it. And db.c now runs a WAL GUARD thread (db_wal_guard_once, past
 * JO_DB_WAL_TRUNCATE_MB, default 1 GB) that truncates on its own connection
 * and logs the statements that hold the log (it interrupts no reader). This
 * pod is the scheduled pass under that threshold; the guard is the backstop
 * above it.
 *
 * `_maint`: emits no intel_items, so it is exempt from records_drop. */
#include <stdio.h>
#include <sys/stat.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include "source.h"
#include "core/db.h"
#include "core/scheduler.h"
#include "third_party/sqlite3.h"

/* Per-attempt ceiling on how long the TRUNCATE may hold the writer lock while
 * it waits for readers. Must stay well below the busy limit of every other
 * connection (db.c) or this pod becomes the thing that makes
 * their writes fail. */
#define WAL_TRUNC_WAIT_MS 1000
#define WAL_TRUNC_TRIES   3
/* ONE SECOND IS TOO SHORT ONCE THE LOG IS LARGE, AND THEN IT STAYS LARGE.
 * Measured 2026-12-06 with no long reader left (PASSIVE was folding 96% of
 * the log on every pass): 0 of 30 TRUNCATEs completed and the -wal went from
 * 54 MB to 1.9 GB in fifteen minutes. A TRUNCATE has to outwait every read
 * that was in flight when it took the writer lock, and on a 117 GB database
 * an ordinary per-run read takes longer than a second. So past WAL_LOUD_MB
 * each attempt may hold the lock for WAL_TRUNC_WAIT_LOUD_MS — still under the
 * busy limit every other connection will wait (5 s when this was written,
 * JO_DB_BUSY_MS = 20 s now), which is the bound that matters. */
#define WAL_TRUNC_WAIT_LOUD_MS 4000
#define WAL_TRUNC_GAP_MS  500   /* writers queued behind an attempt run here */
#define WAL_LOUD_MB 1024LL   /* a WAL past this after a failed checkpoint is an incident */

static long long wal_bytes(sqlite3 *h) {
  const char *f = sqlite3_db_filename(h, "main");
  if (!f || !*f) return -1;
  char p[4096];
  snprintf(p, sizeof p, "%s-wal", f);
  struct stat st;
  return stat(p, &st) == 0 ? (long long)st.st_size : 0;
}

static void sleep_ms(int ms) {
  struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
  nanosleep(&ts, NULL);
}

/* One checkpoint at a time in this process: the scheduled pod and the
 * dedicated thread below can both come due, and the second one would only get
 * SQLITE_BUSY from the first and report a reader that is not there. */
static atomic_flag g_ckpt_running = ATOMIC_FLAG_INIT;

static int run_locked(const source_ctx *ctx);

static int run(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;
  if (!ctx || !ctx->db || !ctx->db->h) return -1;
  if (atomic_flag_test_and_set(&g_ckpt_running)) return 0;
  int rc = run_locked(ctx);
  atomic_flag_clear(&g_ckpt_running);
  return rc;
}

static int run_locked(const source_ctx *ctx) {
  sqlite3 *h = ctx->db->h;
  long long before = wal_bytes(h);

  /* A connection that has never read the database has not opened its WAL
   * yet, and sqlite3_wal_checkpoint_v2() on it is a silent no-op: SQLITE_OK
   * with -1/-1 frame counts, i.e. "success" with nothing checkpointed.
   * Reading the schema cookie opens the WAL without touching any table. */
  sqlite3_exec(h, "PRAGMA schema_version", NULL, NULL, NULL);

  /* 1. PASSIVE — no writer lock, no busy handler. */
  int plog = -1, pckpt = -1;
  int prc = sqlite3_wal_checkpoint_v2(h, "main", SQLITE_CHECKPOINT_PASSIVE,
                                      &plog, &pckpt);

  /* 2. TRUNCATE in short, separated attempts; the caller's timeout is put
   *    back after each one, so no exit path can leave ours behind. */
  long saved = db_busy_ms_get(h);            /* db.c remembers it; PRAGMA reads 0 */
  if (saved < 0) saved = 5000;
  int rc = SQLITE_BUSY, nlog = -1, nckpt = -1, tries = 0;
  long long held_max = 0;   /* longest single TRUNCATE call, i.e. writer lock held */
  int wait_ms = (before >> 20) > WAL_LOUD_MB ? WAL_TRUNC_WAIT_LOUD_MS : WAL_TRUNC_WAIT_MS;
  while (tries < WAL_TRUNC_TRIES) {
    if (tries > 0) {
      if (ctx->cancel && *ctx->cancel) break;
      sleep_ms(WAL_TRUNC_GAP_MS);
    }
    tries++;
    db_set_busy_ms(h, wait_ms);
    struct timespec a0, a1;
    clock_gettime(CLOCK_MONOTONIC, &a0);
    rc = sqlite3_wal_checkpoint_v2(h, "main", SQLITE_CHECKPOINT_TRUNCATE,
                                   &nlog, &nckpt);
    clock_gettime(CLOCK_MONOTONIC, &a1);
    long long ms = (a1.tv_sec - a0.tv_sec) * 1000LL + (a1.tv_nsec - a0.tv_nsec) / 1000000;
    if (ms > held_max) held_max = ms;
    db_set_busy_ms(h, saved);
    if (rc != SQLITE_BUSY) break;
  }
  long long after = wal_bytes(h);

  if (rc == SQLITE_OK && nlog < 0) {
    fprintf(stderr, "[wal] checkpoint did nothing: this connection is not in WAL "
            "mode (journal_mode changed?), -wal %lld MB\n", after >> 20);
    return -1;
  }
  if (rc == SQLITE_OK) {
    if (before > 64LL * 1024 * 1024 || nlog > 0)
      fprintf(stderr, "[wal] checkpoint TRUNCATE: %d of %d frames folded, -wal %lld MB -> %lld MB (%lld ms in the call)\n",
              nckpt, nlog, before >> 20, after >> 20, held_max);
    return 0;
  }
  if (rc == SQLITE_BUSY) {
    /* The PASSIVE pass is what still protects the disk here: when it folded
     * every frame, the next writer restarts the log from the top. */
    int all_folded = (prc == SQLITE_OK && plog >= 0 && pckpt == plog);
    /* "(leaked sqlite3_stmt?)" used to be a genuine guess: this pod only
     * holds ITS OWN connection, so it could not name the reader it was
     * waiting on. scheduler_running_summary() reads the same worker-slot
     * state the "has held a worker slot" WARN lines already come from, so
     * the next occurrence names a suspect instead of restating the
     * question — see the 2026-10-22 incident this was added for, where the
     * 100% failure rate here went un-diagnosed for ~5 hours while the WAL
     * grew past 190 GB. */
    char running[512];
    scheduler_running_summary(running, sizeof running, ctx->source_id);
    fprintf(stderr, "[wal] TRUNCATE skipped after %d x %d ms: a reader is holding a "
            "snapshot open. PASSIVE folded %d of %d frames%s; "
            "-wal is %lld MB%s (longest call %lld ms)\n",
            tries, wait_ms, pckpt, plog,
            all_folded ? " (the log is reused once those readers move on)" : "",
            after >> 20,
            (after >> 20) > WAL_LOUD_MB ? " — this is how the disk filled on 2026-09-21" : "",
            held_max);
    if (!all_folded)
      fprintf(stderr, "[wal]   held open by: %s\n", running);
    /* The list above is every source holding a worker slot. This one is the
     * statements themselves (core/db.c): whichever has been running, or left
     * un-reset, the longest is the snapshot the log cannot be folded past. */
    char readers[3072];
    if (db_readers_summary(readers, sizeof readers, h, 5) > 0)
      fprintf(stderr, "[wal]   statements open for 5 s or more: %s\n", readers);
    return all_folded ? 0 : -1;
  }
  fprintf(stderr, "[wal] checkpoint failed rc=%d (%s), -wal %lld MB\n", rc, sqlite3_errstr(rc), before >> 20);
  return -1;
}

/* THE CHECKPOINT HAS ITS OWN THREAD, because the lane it was scheduled on is
 * not its own. The maintenance lane has two workers and the pods that share
 * it run for a long time — embedding-backfill held one for 3,965 s — so on
 * 2026-12-06 this pod, due every 300 s, ran TWICE in two hours while the -wal
 * went from 20 KB to 20 GB. A job whose whole purpose is to bound a file must
 * not wait behind the work that grows it.
 *
 * The thread owns its connection, runs the same run_locked() every
 * WAL_THREAD_SEC, and every WAL_THREAD_FAST_SEC while the log is past
 * WAL_LOUD_MB. The scheduled pod stays registered (it is how the source pages
 * show the job); whichever comes due second returns at once. */
#define WAL_THREAD_SEC       300
#define WAL_THREAD_FAST_SEC   60

static void *wal_thread(void *vp) {
  (void) vp;
  db_handle own;
  db_handle *db = db_worker_open(&own, NULL);
  if (!db) {
    fprintf(stderr, "[wal] checkpoint thread could not open a connection; "
                    "only the scheduled pod will run\n");
    return NULL;
  }
  source_ctx ctx = {0};
  ctx.source_id = "wal-checkpoint";
  ctx.db = db;
  int wait = WAL_THREAD_FAST_SEC;          /* first pass a minute after boot */
  for (;;) {
    sleep_ms(wait * 1000);
    if (!atomic_flag_test_and_set(&g_ckpt_running)) {
      run_locked(&ctx);
      atomic_flag_clear(&g_ckpt_running);
    }
    long long mb = wal_bytes(db->h) >> 20;
    wait = mb > WAL_LOUD_MB ? WAL_THREAD_FAST_SEC : WAL_THREAD_SEC;
  }
  return NULL;
}

void wal_checkpoint_thread_start(void) {
  static atomic_flag started = ATOMIC_FLAG_INIT;
  if (atomic_flag_test_and_set(&started)) return;
  const char *off = getenv("JO_NO_WAL_THREAD");
  if (off && *off && strcmp(off, "0")) return;
  pthread_t th;
  if (pthread_create(&th, NULL, wal_thread, NULL) == 0) pthread_detach(th);
  else fprintf(stderr, "[wal] checkpoint thread not started; only the "
                       "scheduled pod will run\n");
}

static const source_def wal_checkpoint_def = {
  .id = "wal-checkpoint", .collector = "_maint", .kind = SOURCE_KIND_POD,
  .name = "WAL Checkpoint (PASSIVE, then bounded TRUNCATE)",
  .name_ja = "WAL チェックポイント（受動＋短時間の切り詰め）",
  .update_interval_sec = 300, .run = run,
  .category = "maintenance" };
REGISTER_SOURCE(wal_checkpoint_def)
