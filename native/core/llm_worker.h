/* core/llm_worker.h — global per-server LLM execution worker.
 *
 * Every llama-server generation call funnels through one worker per target
 * base_url (lazily created on first use), so all callers — the OSINT search
 * pipeline, the entity enricher, the maintenance triage/repair pods, the
 * suggest path — queue here instead of racing one another onto the server. A
 * caller enqueues a job and parks until a worker thread runs it.
 *
 * One worker per base_url (not one global): the main server (:8080) and the
 * fast suggest server (:8081) are independent, so a slow analysis never delays
 * typeahead. Because the caller blocks on its job, all input pointers may be
 * borrowed (no copies needed).
 *
 * HOW MANY AT ONCE. A worker runs as many exchanges in parallel as its server
 * has slots, and it has to be told, because a llama-server started with
 * `--parallel N` is indistinguishable from one without it until a request
 * queues inside it:
 *   JO_LLM_PARALLEL          for LLM_BASE_URL          (default 1)
 *   JO_LLM_SUGGEST_PARALLEL  for LLM_SUGGEST_BASE_URL  (default 1)
 * Every other base_url (the embedding servers) keeps one thread. launch.sh
 * exports both to match the --parallel it starts each server with.
 *
 * With more than one thread, background work may hold at most all-but-one of
 * them, so an interactive job never finds every slot busy with a backlog.
 *
 * JO_LLM_CTX_POOL_TOKENS (LLM_BASE_URL only; 0/unset = no limit): the server's
 * slots share ONE context of this many tokens (`--kv-unified`). Jobs carry an
 * estimated cost and a second one starts only if it fits beside what is
 * already running; a job that would not fit waits its turn, exactly as it did
 * when there was one slot. A job larger than the pool still runs, alone. */
#ifndef JO_LLM_WORKER_H
#define JO_LLM_WORKER_H

#include "httpclient.h"

/* One generation/embedding exchange, as handed to the worker. Every pointer is
 * borrowed for the duration of the call (the caller blocks). */
typedef struct {
  const char *method, *url, *body;
  const char *const *headers;
  size_t body_len;
  int timeout_ms;      /* the exchange's own timeout (<=0: 30 s) */
  /* 1: ONE more attempt after a failure that cost nothing — nothing answered
   * the connect, or the server said 5xx/429. Never after a TIMEOUT: a 120 s
   * generation that ran out its budget is retried as a second 120 s the
   * caller never granted, which is how one call held a worker for ~240 s. */
  int retry;
  /* Lane. Interactive requests (the live OSINT search, a user's semantic
   * query, suggest) go high and jump ahead of background pod work on the same
   * server. A job already in flight is never preempted. */
  int high_priority;
  /* > 0: a bound on the WHOLE wait, queue included. If the worker has not
   * started the job within that many ms it is withdrawn unsent; once started,
   * the exchange gets what is left (at least 1 s). 0: the queue wait is
   * bounded by llm_worker_queue_wait_ms(timeout_ms) instead and the exchange
   * gets its full timeout. */
  int max_wait_ms;
  /* Estimated context this exchange needs, prompt plus completion, in tokens.
   * Only read when the server's worker has a JO_LLM_CTX_POOL_TOKENS budget;
   * 0 = unknown, counted as free. */
  long cost_tokens;
} llm_worker_req;

typedef enum {
  LLM_Q_RAN = 0,       /* the worker ran it; rc / out describe the exchange   */
  LLM_Q_TIMEOUT,       /* withdrawn unsent: it waited out its queue deadline  */
  LLM_Q_FULL,          /* refused unsent: its lane already held JO_LLM_QUEUE_MAX */
  LLM_Q_DIRECT,        /* no worker could be created; ran unserialized here   */
  LLM_Q_CANCELLED,     /* withdrawn unsent: the caller's client went away
                        * (core/reqcancel.h). A job already running is aborted
                        * instead and comes back LLM_Q_RAN with a failed rc. */
} llm_queue_verdict;

typedef struct {
  llm_queue_verdict verdict;
  long queued_ms;      /* enqueue → picked up (or → withdrawn) */
  long http_ms;        /* inside http_request, all attempts together */
  int attempts;        /* exchanges actually started (0 when never sent) */
  int transport;       /* HTTP_TE_* of the last attempt (httpclient.h) */
} llm_worker_info;

/* Run one exchange through the worker that owns `base_url` (lazily created).
 * Blocking. Fills *out (caller frees out->body via http_response_free) and,
 * when `info` is non-NULL, *info. Returns 0 on a completed exchange (any
 * status), non-zero when no exchange completed — including a job that was
 * never sent (info->verdict says which). Falls back to a direct one-off
 * request if a worker can't be created, so LLM calls degrade, never hang.
 *
 * THE QUEUE IS BOUNDED TWICE. In length: each lane holds at most
 * JO_LLM_QUEUE_MAX waiting jobs (default 64) and the next is refused at once
 * with LLM_Q_FULL — a caller that cannot be served soon learns it now rather
 * than parking a thread on a backlog that only grows. In time: every job has
 * a queue deadline, so a caller's own timeout is never the only bound on a
 * wait that its timeout does not cover. */
int llm_worker_call(const char *base_url, const llm_worker_req *req,
                    http_response *out, llm_worker_info *info);

/* The queue deadline a job without max_wait_ms gets: JO_LLM_QUEUE_WAIT_FACTOR
 * (default 4) times its own timeout — long enough to sit behind a few jobs of
 * its own size, never forever. */
int llm_worker_queue_wait_ms(int timeout_ms);

/* The per-lane length bound (JO_LLM_QUEUE_MAX, default 64, minimum 1). */
int llm_worker_queue_max(void);

#endif
