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

/* Installs the tracer on h when $JO_DB_LOCK_TRACE_MS is set; else nothing. */
void dblocktrace_install(sqlite3 *h);

/* The same tracer, built but NOT installed, for a caller that already owns
 * the connection's one trace slot (core/db.c's connection registry) and
 * forwards SQLITE_TRACE_PROFILE and SQLITE_TRACE_CLOSE to it. Returns 1 with
 * fn and ctx set when $JO_DB_LOCK_TRACE_MS is set, else 0. *ctx is freed by the
 * CLOSE event, so the caller must deliver exactly one. */
typedef int (*dblocktrace_fn)(unsigned, void *, void *, void *);
int dblocktrace_make(dblocktrace_fn *fn, void **ctx);

/* Totals since the process started: write transactions seen, and the sum of
 * their hold times in ms. Both 0 while the tracer is off. */
void dblocktrace_totals(long long *txn, long long *hold_ms);

#endif
