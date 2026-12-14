/* core/db.h — SQLite handle + boot migration (port of database.js boot path).
 *
 * The schema is applied from native/core/schema.sql, which is generated
 * verbatim from the authoritative live japanmap.db (idempotent: every object
 * is CREATE ... IF NOT EXISTS), so the C schema matches Node's exactly on
 * both fresh and existing databases. Opens WAL with the same pragmas Node
 * uses (database.js). */
#ifndef JO_DB_H
#define JO_DB_H

#include <stddef.h>
#include "../third_party/sqlite3.h"

typedef struct { sqlite3 *h; } db_handle;

/* Open (creating if absent), set WAL + pragmas, apply schema.sql.
 * db_path / schema_path default to repo-relative when NULL (env JO_DB /
 * JO_SCHEMA override). Returns 0 on success. */
int  db_open(db_handle *db, const char *db_path, const char *schema_path);

/* Open a SECOND connection to an already-migrated database: same file, same
 * pragmas, no schema apply / boot migration / registry seeding. A background
 * worker that runs its own transactions must not share the caller's handle —
 * a transaction belongs to a connection, not to a thread. Returns 0 on
 * success; close with db_close() as usual. */
int  db_attach(db_handle *db, const char *db_path);

void db_close(db_handle *db);

/* Secondary connection to the SAME database: identical path resolution and
 * pragmas as db_open(), but no schema apply and no boot migrations — those
 * already ran on the primary handle.
 *
 * Use this for a background pod that owns its writes. A SQLite transaction
 * belongs to a CONNECTION, not to a thread, so a worker that shares the event
 * loop's handle can interleave its BEGIN/COMMIT with request handling on the
 * same connection. Returns 0 on success. */
int  db_attach(db_handle *db, const char *db_path);

/* db_attach() with the boilerplate every off-loop caller was getting wrong.
 *
 * THE RULE. Any thread that is not the event loop and that runs a
 * transaction — every emit() is BEGIN/COMMIT, so that is every thread which
 * writes intel_items — must own its connection. A transaction belongs to a
 * CONNECTION, not a thread: a detached worker sharing the loop's handle can
 * have its rows discarded by a concurrent handler's ROLLBACK, or have its
 * half-written state published by that handler's COMMIT. SQLITE_THREADSAFE=1
 * serializes individual API CALLS; it does not scope transactions, and a
 * comment claiming otherwise is how this bug survived in three files.
 *
 * Usage — the whole pattern is three lines:
 *     db_handle own;
 *     db_handle *db = db_worker_open(&own, shared);
 *     ...                                  // use db, never `shared`
 *     db_worker_close(&own);
 *
 * Returns the private handle, or `fallback` (with a warning logged) if the
 * second connection could not be opened — degrading to the old shared-handle
 * behaviour beats dropping the work on the floor. db_worker_close() is a
 * no-op in that case, so it is always safe to call. */
db_handle *db_worker_open(db_handle *own, db_handle *fallback);
void       db_worker_close(db_handle *own);

/* Serve-path boot only, before any worker opens its own connection: a
 * TRUNCATE checkpoint, which then has no reader to wait for. The scheduled
 * wal-checkpoint pod is skipped whenever a collector holds a snapshot, so on
 * a busy fleet the -wal only grows (66 GB in two days, 2026-12-05) and every
 * later opener pays to read it. This bounds the log at each restart.
 * JO_NO_BOOT_CHECKPOINT=1 skips it. Returns 0 when the log was truncated or
 * the step was skipped, -1 otherwise (logged; never fatal). */
int  db_boot_checkpoint(db_handle *db);

/* The statements this process's connections have started and not finished
 * (or stepped to a row and never reset), at least `min_age_sec` old, oldest
 * information first come: "[3965s] SELECT ... | [12s] INSERT ...". `self`
 * (may be NULL) is skipped. Lock-free with respect to SQLite: it reads what
 * each connection's trace hook recorded, so it answers even while every
 * connection is inside a call. Returns how many statements it listed. A
 * diagnostic for the wal-checkpoint pod: the reader a TRUNCATE is waiting
 * for is one of these. */
int  db_readers_summary(char *buf, size_t cap, sqlite3 *self, int min_age_sec);

/* PRAGMA integrity_check — returns 1 if "ok", else 0 (msg via out). */
int  db_integrity_ok(db_handle *db, char *out, int out_sz);

/* Count user objects (tables+indexes, excluding sqlite_/fts shadow). */
int  db_object_count(db_handle *db);

/* exec a SQL script (multi-statement); returns 0 on success. */
int  db_exec(db_handle *db, const char *sql, char **errmsg);

/* Idempotent ADD COLUMN — probes PRAGMA table_info first, so it is safe to
 * call on every boot. `decl` is type + constraints only ("TEXT", "REAL",
 * "INTEGER NOT NULL DEFAULT 0"), not the column name.
 *
 * THIS is how a column is added in this codebase. schema.sql is generated
 * from the live DB and every statement in it is CREATE ... IF NOT EXISTS,
 * which silently no-ops on an existing table — a column appended to a CREATE
 * there would never reach any deployed database. Call this from db_open()'s
 * boot-migration block instead. */
void ensure_column(db_handle *db, const char *table, const char *col,
                   const char *decl);

/* The writer gate (db.c): bulk writers queue here instead of polling SQLite's
 * lock; every connection's busy handler waits on the same gate. Hold it only
 * around BEGIN..COMMIT, never across a fetch. */
void db_writer_enter(void);
void db_writer_leave(void);
int  db_writer_waiters(void);
/* Lock-wait limit for one connection, through the gate-aware busy handler.
 * Use this, never PRAGMA busy_timeout (which would replace the handler). */
void db_set_busy_ms(sqlite3 *h, long ms);
/* The limit db_set_busy_ms last set on this handle, or -1 if none was set
 * (SQLite cannot report it; PRAGMA busy_timeout reads 0 under a handler). */
long db_busy_ms_get(sqlite3 *h);

/* The file db_open()/db_attach() use when given no path: $JO_DB, else the
 * compiled-in live database ONLY after db_allow_default_path() (main() calls
 * it for --serve, --sched and --live-db). Otherwise NULL, with the reason on
 * stderr, and the open fails: a test or a tool never opens the live database
 * by leaving JO_DB unset. */
const char *db_default_path(void);
void        db_allow_default_path(void);

/* How many lines the JO_DB_SLOW_MS tracer has printed in this process (0 while
 * it is off). For tests/unit/test_db_trace.c: the tracer shares the
 * connection's one trace slot with two other diagnostics. */
long db_slow_trace_lines(void);

/* THE WAL GUARD (core/db.c, where the why is written down). Every connection
 * db_open()/db_attach() makes wakes a guard thread once the log passes
 * $JO_DB_WAL_TRUNCATE_MB (default 1024, 0 = off); the thread folds and
 * truncates it on its own connection, with a backoff while readers hold it,
 * and interrupts a read-only connection whose oldest statement is older than
 * $JO_DB_READER_MAX_SEC (default 1800, 0 = never).
 *
 * db_wal_guard_once()       one pass on `own` (a connection of the caller's):
 *                           1 = under `trunc_bytes` or truncated, 0 = still
 *                           past it (logged with sizes and open statements),
 *                           -1 = no connection.
 * db_interrupt_old_readers() the bound alone: interrupts every other connection
 *                           whose unfinished statements are all read-only and
 *                           the oldest started `max_sec` or more ago; returns
 *                           how many.
 * db_wal_guard_stats()      passes run, truncated, refused, readers interrupted. */
int  db_wal_guard_once(db_handle *own, long long trunc_bytes);
int  db_interrupt_old_readers(sqlite3 *self, long max_sec);
void db_wal_guard_stats(long *runs, long *ok, long *busy, long *interrupts);

#endif
