/* test_gtfs_rt_snapshot.c — the GTFS-RT timetable lookups must not keep the
 * connection's read snapshot open.
 *
 * collectors/sources/gtfs_rt_jp.c prepares two SELECTs on gtfs_stop_times once
 * per run. sched_secs() returned with its statement still on SQLITE_ROW, and
 * seq_for_stop() did too when it stopped at the second row of an ambiguous
 * stop. A statement left on a row keeps the read transaction open through the
 * COMMIT in commit_org(), so the connection kept a WAL snapshot while it
 * fetched the next operator's feeds. On the live server (2026-12-12/13, one
 * ~20 h run) that statement was listed in 745 of 912 "[wal] statements open"
 * lines, up to 708 s old; 0 of 986 TRUNCATE checkpoints completed, the -wal
 * reached 178.9 GB, the disk filled and COMMITs failed with "disk I/O error";
 * the run's own sink failed 1,708 times with BEGIN IMMEDIATE ->
 * SQLITE_BUSY_SNAPSHOT (517). Measured against the old code this test fails
 * the last five checks (state 1, rc 5 / extended 517, TRUNCATE rc 5).
 *
 * This runs both lookups inside a BEGIN … COMMIT on one connection, as
 * commit_org() does, then checks, from the outside:
 *   - neither statement is still busy and the connection holds no transaction;
 *   - after another connection commits, BEGIN IMMEDIATE on the first one
 *     succeeds (it returned 517 with the old code);
 *   - a TRUNCATE checkpoint from the other connection completes and leaves a
 *     0-byte -wal (it returned SQLITE_BUSY with the old code). */
#include "../../collectors/sources/gtfs_rt_jp.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_fail;
#define CHECK(cond, ...) do { \
    if (cond) printf("ok   - " __VA_ARGS__); \
    else { printf("FAIL - " __VA_ARGS__); g_fail = 1; } \
    printf("\n"); } while (0)

static sqlite3 *open_conn(const char *path) {
  sqlite3 *h = NULL;
  if (sqlite3_open_v2(path, &h, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                      SQLITE_OPEN_FULLMUTEX, NULL) != SQLITE_OK) {
    fprintf(stderr, "open %s: %s\n", path, h ? sqlite3_errmsg(h) : "?");
    exit(2);
  }
  sqlite3_busy_timeout(h, 200);   /* a plain scratch connection, not db.c's */
  return h;
}

static void exec_ok(sqlite3 *h, const char *sql) {
  char *err = NULL;
  if (sqlite3_exec(h, sql, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "exec failed: %s (%s)\n", sql, err ? err : "?");
    exit(2);
  }
  sqlite3_free(err);
}

static long long file_size(const char *p) {
  struct stat st;
  return stat(p, &st) == 0 ? (long long)st.st_size : -1;
}

int main(void) {
  char path[4096], wal[4200];
  const char *dir = getenv("TMPDIR");
  snprintf(path, sizeof path, "%s/jo-gtfs-rt-snapshot-%ld.db",
           dir && *dir ? dir : "/tmp", (long)getpid());
  snprintf(wal, sizeof wal, "%s-wal", path);
  unlink(path); unlink(wal);

  sqlite3 *a = open_conn(path);          /* the collector's connection */
  sqlite3 *b = open_conn(path);          /* every other writer */
  exec_ok(a, "PRAGMA journal_mode=WAL");
  exec_ok(a, "CREATE TABLE gtfs_stop_times(org_id TEXT, feed_id TEXT, trip_id TEXT,"
             " stop_sequence INTEGER, stop_id TEXT, arrival_sec INTEGER,"
             " departure_sec INTEGER)");
  exec_ok(a, "CREATE TABLE other(x INTEGER)");
  /* S1 is visited twice (a loop route): its sequence is ambiguous, so
   * seq_for_stop() stops at the second row — the path that used to return
   * with the statement still on a row. */
  exec_ok(a, "INSERT INTO gtfs_stop_times VALUES"
             " ('o','f','t1',1,'S1',100,110), ('o','f','t1',2,'S2',200,210),"
             " ('o','f','t1',3,'S1',300,310)");

  grt_stmts st;
  prep(a, &st);
  CHECK(st.sched && st.seq_by_stop, "both timetable statements prepared");

  /* What commit_org() does around take_body(). */
  exec_ok(a, "BEGIN");
  long long arr = 0, dep = 0; int ha = 0, hd = 0;
  int got = sched_secs(&st, "o", "f", "t1", 2, &arr, &ha, &dep, &hd);
  CHECK(got == 1 && ha && hd && arr == 200 && dep == 210,
        "sched_secs found (arr %lld, dep %lld)", arr, dep);
  int miss = sched_secs(&st, "o", "f", "t1", 9, &arr, &ha, &dep, &hd);
  CHECK(miss == 0, "sched_secs miss returns 0");
  got = sched_secs(&st, "o", "f", "t1", 3, &arr, &ha, &dep, &hd);   /* leave it on a hit */
  uint32_t seq = 0;
  int one = seq_for_stop(&st, "o", "f", "t1", "S2", &seq);
  CHECK(one == 1 && seq == 2, "seq_for_stop unique stop -> sequence %u", seq);
  int amb = seq_for_stop(&st, "o", "f", "t1", "S1", &seq);         /* the break path */
  CHECK(amb == 0, "seq_for_stop ambiguous stop -> 0");
  exec_ok(a, "COMMIT");

  CHECK(!sqlite3_stmt_busy(st.sched), "sched statement is not left on a row");
  CHECK(!sqlite3_stmt_busy(st.seq_by_stop), "seq_by_stop statement is not left on a row");
  CHECK(sqlite3_txn_state(a, "main") == SQLITE_TXN_NONE,
        "collector connection holds no transaction after COMMIT (state %d)",
        sqlite3_txn_state(a, "main"));

  /* Another connection commits: the log moves past any snapshot A kept. */
  exec_ok(b, "BEGIN");
  for (int i = 0; i < 500; i++) exec_ok(b, "INSERT INTO other VALUES (1)");
  exec_ok(b, "COMMIT");

  /* The sink's BEGIN IMMEDIATE on the collector's own connection. */
  int brc = sqlite3_exec(a, "BEGIN IMMEDIATE", NULL, NULL, NULL);
  int ext = sqlite3_extended_errcode(a);
  CHECK(brc == SQLITE_OK, "BEGIN IMMEDIATE on the collector connection: rc %d, extended %d%s",
        brc, ext, ext == SQLITE_BUSY_SNAPSHOT ? " (SQLITE_BUSY_SNAPSHOT: stale snapshot)" : "");
  if (brc == SQLITE_OK) exec_ok(a, "COMMIT");

  /* The wal-checkpoint pod's TRUNCATE from another connection. */
  int nlog = -1, nckpt = -1;
  int crc = sqlite3_wal_checkpoint_v2(b, "main", SQLITE_CHECKPOINT_TRUNCATE, &nlog, &nckpt);
  long long wsz = file_size(wal);
  CHECK(crc == SQLITE_OK && wsz == 0,
        "TRUNCATE checkpoint: rc %d, %d of %d frames, -wal %lld bytes", crc, nckpt, nlog, wsz);

  unprep(&st);
  sqlite3_close(a);
  sqlite3_close(b);
  unlink(path); unlink(wal);
  {
    char shm[4200];
    snprintf(shm, sizeof shm, "%s-shm", path);
    unlink(shm);
  }
  printf("%s\n", g_fail ? "test_gtfs_rt_snapshot: FAILED" : "test_gtfs_rt_snapshot: all passed");
  return g_fail;
}
