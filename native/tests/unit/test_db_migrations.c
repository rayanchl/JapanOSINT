/* test_db_migrations.c — the ordered migration table in core/db.c (OPS-05).
 *
 *  1. A fresh database ends at the binary's schema version.
 *  2. A database built "the old way" — stamped version 1 (or 0) and missing
 *     columns that boot-time ensure_column() calls used to add — is brought to
 *     the SAME schema as the fresh one: same objects, same columns (name,
 *     type, NOT NULL, default) in every table.
 *  3. A database stamped by a NEWER binary is refused, and is not touched.
 *  4. A second open changes nothing (idempotent). */
#include "core/db.h"
#include "third_party/sqlite3.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static char *g_dir;

static void exec_ok(sqlite3 *h, const char *sql) {
  char *e = NULL;
  if (sqlite3_exec(h, sql, NULL, NULL, &e) != SQLITE_OK) {
    fprintf(stderr, "sql failed: %s\n  %s\n", e ? e : "?", sql);
    exit(1);
  }
}
static int exec_try(sqlite3 *h, const char *sql) {
  return sqlite3_exec(h, sql, NULL, NULL, NULL) == SQLITE_OK;
}
static int scalar(sqlite3 *h, const char *sql) {
  sqlite3_stmt *s = NULL; int n = -1;
  assert(sqlite3_prepare_v2(h, sql, -1, &s, NULL) == SQLITE_OK);
  if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int(s, 0);
  sqlite3_finalize(s);
  return n;
}

/* A canonical text of the schema: every non-FTS-shadow object (type, name,
 * table), the SQL of indexes/triggers/views, and per table its columns sorted
 * by name (type, notnull, default). A table's own CREATE text is left out: an
 * ALTER ... ADD COLUMN appends to it, so drop-then-re-add reorders the text
 * without changing the schema. */
static char *dump(sqlite3 *h) {
  size_t cap = 1 << 20, len = 0;
  char *o = malloc(cap); o[0] = 0;
  sqlite3_stmt *s = NULL;
  assert(sqlite3_prepare_v2(h,
    "SELECT type,name,tbl_name,CASE WHEN type='table' THEN '' ELSE COALESCE(sql,'') END"
    " FROM sqlite_master WHERE name NOT LIKE 'sqlite_%'"
    " AND name NOT LIKE '%\\_fts\\_%' ESCAPE '\\'"
    " ORDER BY type,name", -1, &s, NULL) == SQLITE_OK);
  while (sqlite3_step(s) == SQLITE_ROW) {
    const char *ty = (const char *)sqlite3_column_text(s, 0);
    const char *nm = (const char *)sqlite3_column_text(s, 1);
    const char *tb = (const char *)sqlite3_column_text(s, 2);
    const char *sq = (const char *)sqlite3_column_text(s, 3);
    char line[4096];
    snprintf(line, sizeof line, "%s|%s|%s|%s\n", ty, nm, tb, sq);
    if (len + strlen(line) + 1 > cap) { cap *= 2; o = realloc(o, cap); }
    strcpy(o + len, line); len += strlen(line);
    if (strcmp(ty, "table") != 0) continue;
    char q[512];
    snprintf(q, sizeof q,
      "SELECT name,type,\"notnull\",COALESCE(dflt_value,'~') FROM pragma_table_info('%s') ORDER BY name", nm);
    sqlite3_stmt *c = NULL;
    if (sqlite3_prepare_v2(h, q, -1, &c, NULL) != SQLITE_OK) continue;   /* virtual tables */
    while (sqlite3_step(c) == SQLITE_ROW) {
      snprintf(line, sizeof line, "  %s.%s %s nn=%d d=%s\n", nm,
               sqlite3_column_text(c, 0), sqlite3_column_text(c, 1),
               sqlite3_column_int(c, 2), sqlite3_column_text(c, 3));
      if (len + strlen(line) + 1 > cap) { cap *= 2; o = realloc(o, cap); }
      strcpy(o + len, line); len += strlen(line);
    }
    sqlite3_finalize(c);
  }
  sqlite3_finalize(s);
  return o;
}

/* db_open() in a CHILD process. Several boot migrations latch once per
 * process (es_breach_scope_migrate's g_bscope_done, the media and camera
 * passes), so a second database opened in the same process silently skips
 * them: two opens in one process are not comparable. Returns db_open's rc. */
static int open_in_child(const char *path) {
  fflush(NULL);
  pid_t pid = fork();
  assert(pid >= 0);
  if (pid == 0) {
    db_handle d = {0};
    int rc = db_open(&d, path, NULL);
    if (rc == 0) db_close(&d);
    _exit(rc == 0 ? 0 : 3);
  }
  int st = 0;
  assert(waitpid(pid, &st, 0) == pid);
  return WIFEXITED(st) ? WEXITSTATUS(st) : 99;
}
static sqlite3 *raw_open(const char *path) {
  sqlite3 *h = NULL;
  assert(sqlite3_open_v2(path, &h, SQLITE_OPEN_READWRITE, NULL) == SQLITE_OK);
  return h;
}

static void path_of(char *out, size_t n, const char *name) {
  snprintf(out, n, "%s/%s", g_dir, name);
  unlink(out);
  char w[512];
  snprintf(w, sizeof w, "%s-wal", out); unlink(w);
  snprintf(w, sizeof w, "%s-shm", out); unlink(w);
}

int main(void) {
  const char *jo = getenv("JO_DB");
  if (!jo || !*jo) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  g_dir = strdup(jo);
  char *slash = strrchr(g_dir, '/');
  if (slash) *slash = 0; else strcpy(g_dir, ".");

  char pa[600], pb[600], pc[600];

  /* 1. fresh */
  path_of(pa, sizeof pa, "mig_fresh.db");
  assert(open_in_child(pa) == 0);
  sqlite3 *h = raw_open(pa);
  int fresh_ver = scalar(h, "PRAGMA user_version");
  assert(fresh_ver >= 4 && "fresh database must be stamped with the latest migration");
  char *dump_a = dump(h);
  sqlite3_close(h);
  printf("  ok   fresh database stamped %d\n", fresh_ver);

  /* 4. idempotent: a second open changes neither schema nor version */
  assert(open_in_child(pa) == 0);
  h = raw_open(pa);
  assert(scalar(h, "PRAGMA user_version") == fresh_ver);
  char *dump_a2 = dump(h);
  sqlite3_close(h);
  assert(strcmp(dump_a, dump_a2) == 0);
  printf("  ok   second open is a no-op\n");

  /* 2. the old path: stamped 1 (or 0), columns the old boot code added are absent */
  static const char *DROP[] = {
    "ALTER TABLE source_sched_state DROP COLUMN resume_token",
    "ALTER TABLE source_sched_state DROP COLUMN freshness_interval",
    "ALTER TABLE alert_events DROP COLUMN read_at",
    "ALTER TABLE alert_events DROP COLUMN rule_name",
    "ALTER TABLE entity_relationships DROP COLUMN pmi",
    "ALTER TABLE entity_relationships DROP COLUMN lift",
    "ALTER TABLE entity_relationships DROP COLUMN co_count",
    "ALTER TABLE entity_relationships DROP COLUMN stats_at",
    "ALTER TABLE fetch_log DROP COLUMN stored",
    "ALTER TABLE fetch_log DROP COLUMN bytes_fetched",
    "ALTER TABLE sources DROP COLUMN category_confidence",
    "ALTER TABLE sources DROP COLUMN entity_types_provenance",
    "ALTER TABLE search_run_owners DROP COLUMN query",
    "ALTER TABLE intel_items DROP COLUMN last_seen_at",
  };
  for (int ver = 1; ver >= 0; ver--) {
    path_of(pb, sizeof pb, ver ? "mig_old_v1.db" : "mig_old_v0.db");
    assert(open_in_child(pb) == 0);
    h = raw_open(pb);
    int dropped = 0;
    for (size_t i = 0; i < sizeof DROP / sizeof DROP[0]; i++) dropped += exec_try(h, DROP[i]);
    assert(dropped >= 8 && "need enough droppable columns for the test to mean something");
    char v[48]; snprintf(v, sizeof v, "PRAGMA user_version=%d", ver);
    exec_ok(h, v);
    sqlite3_close(h);

    assert(open_in_child(pb) == 0);
    h = raw_open(pb);
    assert(scalar(h, "PRAGMA user_version") == fresh_ver);
    char *dump_b = dump(h);
    sqlite3_close(h);
    if (strcmp(dump_a, dump_b) != 0) {
      fprintf(stderr, "schema of the v%d-built database differs from a fresh one\n", ver);
      const char *x = dump_a, *y = dump_b;
      while (*x && *x == *y) { x++; y++; }
      while (x > dump_a && x[-1] != '\n') { x--; y--; }
      fprintf(stderr, "  fresh: %.200s\n  old:   %.200s\n", x, y);
      exit(1);
    }
    free(dump_b);
    printf("  ok   database stamped %d (%d columns missing) migrates to the fresh schema\n", ver, dropped);
  }

  /* 3. a database from a newer binary is refused and left alone */
  path_of(pc, sizeof pc, "mig_newer.db");
  assert(open_in_child(pc) == 0);
  h = raw_open(pc);
  char v[48]; snprintf(v, sizeof v, "PRAGMA user_version=%d", fresh_ver + 5);
  exec_ok(h, v);
  exec_ok(h, "ALTER TABLE fetch_log DROP COLUMN stored");
  sqlite3_close(h);
  assert(open_in_child(pc) != 0 && "newer database must be refused");
  h = raw_open(pc);
  assert(scalar(h, "PRAGMA user_version") == fresh_ver + 5);
  assert(scalar(h, "SELECT count(*) FROM pragma_table_info('fetch_log') WHERE name='stored'") == 0);
  sqlite3_close(h);
  printf("  ok   newer database refused, untouched\n");

  free(dump_a); free(dump_a2);
  printf("self-test passed (0 failing)\n");
  return 0;
}
