/* core/dblocktrace.h — who holds SQLite's write lock, and for how long.
 *
 * Opt-in with $JO_DB_LOCK_TRACE_MS=<ms>; unset (the default) installs nothing
 * and costs nothing. When set, every connection db_open()/db_attach() makes
 * gets a SQLITE_TRACE_PROFILE callback that:
 *
 *   - times each span during which the connection's transaction state is
 *     SQLITE_TXN_WRITE (from the end of the statement that took the lock to
 *     the end of the statement that released it) and prints
 *     `[dblock] held_ms=… sql_ms=… stmts=… first=… last=…` for any span of at
 *     least the given ms;
 *   - every 10 s prints `[dblock-sum]` (transactions, total hold ms, BEGIN
 *     waits: the longest and how many over 5 s / 20 s) and `[dblock-agg]`,
 *     total hold per transaction KIND — the first non-BEGIN statement's first
 *     32 characters — for kinds over 2 s.
 *
 * Two readings it CANNOT separate, and says so in its lines: an autocommit
 * write (no BEGIN) is one statement, so its time includes its own busy wait
 * (`autocommit_incl_wait=1`, and `AC:` in the aggregate); and a COMMIT's time
 * includes any automatic WAL checkpoint the committing connection runs after
 * releasing the lock (`commit_ms` in the aggregate, so it can be subtracted).
 *
 * Measured 2026-12-07 with it: at 64 scheduler workers the sink's simhash
 * transaction held 82% of all write-lock time, because the candidate query
 * scanned the tenant (core/simhash.c CAND_SQL). Diagnostic only: nothing in
 * the tree reads its output. */
#ifndef JO_DBLOCKTRACE_H
#define JO_DBLOCKTRACE_H

#include "../third_party/sqlite3.h"

/* The tracer does NOT install itself: a connection has one trace slot, which
 * core/db.c's db_trace_cb owns and shares with JO_DB_SLOW_MS and the
 * open-statement registry (a second sqlite3_trace_v2 replaced the first, so
 * on a connection that also had the registry this tracer saw nothing).
 *
 * dblocktrace_new()      one connection's context when $JO_DB_LOCK_TRACE_MS is
 *                        set, else NULL.
 * dblocktrace_profile()  one finished statement (SQLITE_TRACE_PROFILE): the
 *                        statement and its run time in nanoseconds.
 * dblocktrace_free()     after the connection's callback is unhooked. */
void *dblocktrace_new(void);
void  dblocktrace_profile(void *ctx, sqlite3_stmt *st, sqlite3_int64 ns);
void  dblocktrace_free(void *ctx);

/* Totals since the process started: write transactions seen, and the sum of
 * their hold times in ms. Both 0 while the tracer is off. */
void dblocktrace_totals(long long *txn, long long *hold_ms);

#endif
