/* core/reqcancel.h — stop a request's off-loop work when its client is gone.
 *
 * A read that left the event loop (httpd.c's worker threads) kept running to
 * the end after the browser navigated away or aborted the fetch: it waited in
 * the LLM queue, held a generation slot, fetched from an upstream — for a
 * reply nobody would read. The loop knows the moment the connection closes
 * (MG_EV_CLOSE); this carries that fact to the worker.
 *
 * The worker binds itself to its connection id; the loop fires that id on
 * close. While bound and fired:
 *   - reqcancel_cancelled() is true on that thread,
 *   - the HTTP client makes no new request and aborts one in flight (the
 *     token is installed as the thread's hostgate cancel flag, core/hostgate.h),
 *   - core/llm_worker.c withdraws the thread's queued job, or aborts its
 *     generation so the llama-server slot is freed.
 *
 * WHAT IT DOES NOT DO: interrupt SQLite. An interrupted statement ends a
 * `while (step == SQLITE_ROW)` loop exactly like the last row does, so a
 * builder would hand a truncated list to whatever caches its result. Queries
 * run to completion; only their reply is dropped.
 *
 * Bind ONLY workers whose work is a read. A run that has side effects (a
 * collector run, an upload commit, a rescan) must finish whether or not the
 * person who started it is still looking. */
#ifndef JO_REQCANCEL_H
#define JO_REQCANCEL_H

/* Worker thread: tie this thread to connection `cid` until reqcancel_unbind().
 * A connection that closed before the bind is seen (the token starts fired). */
void reqcancel_bind(unsigned long cid);
/* Worker thread: release the binding. A no-op on a thread that never bound. */
void reqcancel_unbind(void);
/* Loop thread, on MG_EV_CLOSE: connection `cid` is gone. */
void reqcancel_fire(unsigned long cid);
/* Any thread: 1 when this thread is bound to a connection that has closed. */
int  reqcancel_cancelled(void);
/* Bound requests whose connection closed while they were still working. */
long long reqcancel_fired_total(void);

#endif
