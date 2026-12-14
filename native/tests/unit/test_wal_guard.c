/* tests/unit/test_wal_guard.c — core/db.c's WAL guard and wal hook.
 *
 * The live -wal reached 152 GB: the automatic checkpoint is PASSIVE and never
 * waits for a reader, the TRUNCATE that does wait ran on a timer in short
 * attempts, nothing reacted to the log's size and nothing bounded a reader.
 * Holds:
 *   1. db_wal_guard_once() on a log past the threshold while a reader holds a
 *      snapshot in it: refused (0), counted, the log untouched;
 *   2. THE READER BOUND: db_interrupt_old_readers() interrupts a connection
 *      whose unfinished statements are all read-only and old enough, and
 *      never one with an unfinished write; the interrupted statement returns
 *      SQLITE_INTERRUPT, and once it is reset the guard truncates the -wal to
 *      0 bytes;
 *   3. THE KICK: a connection opened with $JO_DB_WAL_TRUNCATE_MB set wakes the
 *      guard thread by committing past it, and the thread truncates the log
 *      with no caller asking;
 *   4. THE AUTOMATIC CHECKPOINT SURVIVES the wal hook that replaced SQLite's
 *      (one hook per connection): with $JO_DB_WAL_AUTOCHECKPOINT=100 a run of
 *      small commits keeps the -wal small; with 0 (the control) it grows. */
#include "../../core/db.h"
#include "../../third_party/sqlite3.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int fails;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)

static char g_path[1024];

static long long wal_size(void) {
  char p[1100];
  snprintf(p, sizeof p, "%s-wal", g_path);
  struct stat st;
  return stat(p, &st) == 0 ? (long long)st.st_size : -1;
}

static void ex(sqlite3 *h, const char *sql) {
  char *err = NULL;
  if (sqlite3_exec(h, sql, NULL, NULL, &err) != SQLITE_OK) {
    printf("  exec failed: %s: %s\n", sql, err ? err : "?");
    fails++;
  }
  sqlite3_free(err);
}

/* `mb` MB of blobs, in commits of 64 KB each. */
static void write_mb(sqlite3 *h, int mb) {
  for (int i = 0; i < mb * 16; i++)
    ex(h, "INSERT INTO t_wg(b) VALUES (randomblob(65536))");
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  snprintf(g_path, sizeof g_path, "%s", dbp);
  setenv("JO_DB_WAL_TRUNCATE_MB", "0", 1);         /* parts 1-2 drive the guard by hand */
  setenv("JO_DB_WAL_TRUNCATE_WAIT_MS", "400", 1);
  unsetenv("JO_DB_WAL_AUTOCHECKPOINT");

  db_handle w, r, g;
  if (db_open(&w, g_path, NULL) != 0 || db_attach(&r, g_path) != 0 || db_attach(&g, g_path) != 0) {
    printf("open failed\n"); return 2;
  }
  ex(w.h, "CREATE TABLE IF NOT EXISTS t_wg(b BLOB)");
  ex(w.h, "PRAGMA wal_checkpoint(TRUNCATE)");

  /* 1. a reader holds a snapshot; 3 MB are written after it */
  sqlite3_stmt *rs = NULL;
  ex(w.h, "INSERT INTO t_wg(b) VALUES (x'00')");
  sqlite3_prepare_v2(r.h, "SELECT rowid FROM t_wg", -1, &rs, NULL);
  int stepped = sqlite3_step(rs) == SQLITE_ROW;
  write_mb(w.h, 3);
  long runs0, ok0, busy0, int0;
  db_wal_guard_stats(&runs0, &ok0, &busy0, &int0);
  long long before = wal_size();
  int rc = db_wal_guard_once(&g, 1LL << 20);
  long runs1, ok1, busy1, int1;
  db_wal_guard_stats(&runs1, &ok1, &busy1, &int1);
  printf("    -wal %lld KB, guard pass rc=%d\n", before >> 10, rc);
  CHECK(stepped && before > (2LL << 20) && rc == 0 && busy1 == busy0 + 1 && wal_size() >= before,
        "1: a reader holds the log: the guard's TRUNCATE is refused, counted, and says so");
  CHECK(int1 == int0, "1: with the default reader bound (1800 s) a young read is left alone");

  /* 2. the reader bound */
  sqlite3_stmt *ws = NULL;
  int wok = sqlite3_prepare_v2(w.h, "UPDATE t_wg SET b=b WHERE rowid=1 RETURNING rowid",
                               -1, &ws, NULL) == SQLITE_OK && sqlite3_step(ws) == SQLITE_ROW;
  sleep(2);
  int n = db_interrupt_old_readers(g.h, 1);
  CHECK(wok && n == 1, "2: one connection interrupted: the old read-only one, not the unfinished write");
  sqlite3_reset(ws); sqlite3_finalize(ws);
  int irc = sqlite3_step(rs);
  CHECK(irc == SQLITE_INTERRUPT, "2: the interrupted read's next step returns SQLITE_INTERRUPT");
  sqlite3_finalize(rs);
  rc = db_wal_guard_once(&g, 1LL << 20);
  CHECK(rc == 1 && wal_size() == 0, "2: once the read is gone the guard truncates the -wal to 0 bytes");
  db_close(&r);
  db_close(&g);
  db_close(&w);

  /* 3. the kick: a connection opened with the threshold set */
  setenv("JO_DB_WAL_TRUNCATE_MB", "1", 1);
  db_handle k;
  if (db_attach(&k, g_path) != 0) { printf("attach failed\n"); return 2; }
  db_wal_guard_stats(NULL, &ok0, NULL, NULL);
  write_mb(k.h, 3);
  int truncated = 0;
  for (int i = 0; i < 100 && !truncated; i++) {
    usleep(100 * 1000);
    db_wal_guard_stats(NULL, &ok1, NULL, NULL);
    truncated = ok1 > ok0;
  }
  CHECK(truncated, "3: committing past JO_DB_WAL_TRUNCATE_MB wakes the guard thread, which truncates");
  db_close(&k);
  setenv("JO_DB_WAL_TRUNCATE_MB", "0", 1);

  /* 4. the automatic checkpoint, through the hook that replaced SQLite's */
  long long grown[2];
  const char *ac[2] = { "100", "0" };
  for (int v = 0; v < 2; v++) {
    setenv("JO_DB_WAL_AUTOCHECKPOINT", ac[v], 1);
    db_handle a;
    if (db_attach(&a, g_path) != 0) { printf("attach failed\n"); return 2; }
    ex(a.h, "PRAGMA wal_checkpoint(TRUNCATE)");
    for (int i = 0; i < 1500; i++) ex(a.h, "INSERT INTO t_wg(b) VALUES (randomblob(3000))");
    grown[v] = wal_size();
    db_close(&a);
  }
  printf("    -wal after 1,500 commits: autocheckpoint 100 -> %lld KB, 0 -> %lld KB\n",
         grown[0] >> 10, grown[1] >> 10);
  CHECK(grown[0] >= 0 && grown[0] < (2LL << 20) && grown[1] > (4LL << 20),
        "4: JO_DB_WAL_AUTOCHECKPOINT still folds and restarts the log (and 0 does not)");
  unsetenv("JO_DB_WAL_AUTOCHECKPOINT");

  printf(fails ? "\n%d FAILURES\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
