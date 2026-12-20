#include "llm.h"
#include "llm_worker.h"
#include "reqcancel.h"
#include "httpclient.h"
#include "../lib/joenv.h"
#include "../third_party/cJSON.h"
#include "../lib/vecindex.h"
#include <math.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "lib/joenv.h"
#include "../lib/joclock.h"

/* Pessimistic on purpose — see llm_ctx_chars() in llm.h. Ids, JSON and
 * Japanese all tokenize worse than the ~4 bytes/token English average, and
 * underestimating costs the whole stage while overestimating costs a few menu
 * entries. */
#define LLM_BYTES_PER_TOKEN 3

/* Generation calls are serialized per llama-server by the global LLM worker
 * (core/llm_worker.c): each base_url has one dedicated thread, so concurrent
 * pipelines/rounds/pods queue rather than piling onto the single-slot server,
 * and the request-serving thread never blocks on a model call. The main 20B
 * (LLM_BASE_URL, :8080) and the fast suggest server (:8081) get independent
 * workers, so typeahead never waits behind a 20B job. */

void llm_init(llm_client *c, http_client *http) {
  c->http = http;
  const char *b = getenv("LLM_BASE_URL");
  c->base_url = (b && *b) ? b : "http://localhost:8080";
  c->interactive = 0;          /* background by default (scheduler/pods) */
}

void llm_init_suggest(llm_client *c, http_client *http) {
  c->http = http;
  const char *s = getenv("LLM_SUGGEST_BASE_URL");
  const char *b = (s && *s) ? s : getenv("LLM_BASE_URL");
  c->base_url = (b && *b) ? b : "http://localhost:8080";
  c->interactive = 1;          /* user-facing typeahead */
}

static char *url_join(const char *base, const char *path) {
  size_t n = strlen(base);
  int trim = (n > 0 && base[n - 1] == '/') ? 1 : 0;
  char *u = malloc(n + strlen(path) + 1);
  if (!u) return NULL;
  memcpy(u, base, n - trim);
  strcpy(u + n - trim, path);
  return u;
}

static __thread long g_last_queued_ms, g_last_http_ms;

/* Generation requests made from this thread (llm_complete, llm_chat_ex).
 * Read around a collector's run by the dispatcher, which labels an answer
 * that involved one `model_inferred` — see llm.h. */
static __thread long g_gen_calls;
long llm_generation_count(void) { return g_gen_calls; }

void llm_last_call_timing(long *queued_ms, long *http_ms) {
  if (queued_ms) *queued_ms = g_last_queued_ms;
  if (http_ms)   *http_ms = g_last_http_ms;
}

const char *llm_status_code(llm_status s) {
  switch (s) {
    case LLM_OK:              return "ok";
    case LLM_ERR_BAD_REQUEST: return "llm_bad_request";
    case LLM_ERR_UNREACHABLE: return "llm_unreachable";
    case LLM_ERR_TIMEOUT:     return "llm_timeout";
    case LLM_ERR_HTTP:        return "llm_http_error";
    case LLM_ERR_EMPTY:       return "llm_empty_response";
    case LLM_ERR_QUEUE_TIMEOUT: return "llm_queue_timeout";
    case LLM_ERR_QUEUE_FULL:  return "llm_queue_full";
  }
  return "llm_error";
}

/* `st`/`http` (either may be NULL) report WHY a NULL came back — see the
 * llm_status comment in llm.h. http_request's contract is the discriminator we
 * need and it was being thrown away: it returns 0 for any COMPLETED exchange
 * whatever the status, and non-zero only when no exchange happened at all. So
 * rc != 0 (or a status of 0) is "nothing is listening on base_url", which is
 * the operational condition the search pipeline has to be able to name, and a
 * non-2xx is a server that is up and refusing — a different fix entirely. */
static char *post_json(llm_client *c, const char *path, cJSON *body,
                       int timeout_ms, llm_status *st, long *http) {
  if (st)   *st = LLM_ERR_BAD_REQUEST;
  if (http) *http = 0;
  char *url = url_join(c->base_url, path);
  char *payload = cJSON_PrintUnformatted(body);
  /* cJSON copies string bytes through as they are, and llama-server refuses a
   * whole request over one ill-formed UTF-8 byte (HTTP 400, "invalid string").
   * Prompts quote fetched pages, and Japanese sites still serve Shift_JIS and
   * EUC-JP, so that byte does arrive. Outside ASCII the only place it can sit
   * in the serialized text is inside a string, so replacing it here (U+FFFD,
   * one per bad byte) keeps the JSON structure intact. */
  if (payload) {
    size_t bad = 0;
    char *clean = vecindex_utf8_sanitize(payload, &bad);
    if (clean && bad) {
      fprintf(stderr, "[llm] %s%s: replaced %zu ill-formed UTF-8 byte(s) in "
                      "the request\n", c->base_url, path, bad);
      free(payload); payload = clean;
    } else free(clean);
  }
  if (!url || !payload) { free(url); free(payload); cJSON_Delete(body); return NULL; }
  const char *hdrs[] = { "Content-Type: application/json", NULL };
  http_response r = {0};
  /* Route through the per-server worker: one thread owns generation for this
   * base_url, so callers queue here instead of contending on the server (or
   * blocking the request thread). c->http is no longer used for generation. */
  int budget = timeout_ms > 0 ? timeout_ms : 30000;
  /* What this exchange will occupy of a context its server's slots share
   * (llm_worker.h, JO_LLM_CTX_POOL_TOKENS): the request at the same
   * bytes-per-token every prompt budget here uses, plus the completion it
   * asks for. An over-estimate only makes two large calls take turns. */
  long cost = (long)(strlen(payload) / LLM_BYTES_PER_TOKEN);
  { const cJSON *np = cJSON_GetObjectItem(body, "n_predict");
    if (!cJSON_IsNumber(np)) np = cJSON_GetObjectItem(body, "max_tokens");
    cost += (cJSON_IsNumber(np) && np->valueint > 0) ? np->valueint : 2048; }
  llm_worker_req q = {
    .method = "POST", .url = url, .headers = hdrs, .body = payload,
    .body_len = strlen(payload), .timeout_ms = budget,
    /* One retry, and only after a failure that cost nothing (refused
     * connection, 5xx/429) — never after a timeout, for any caller. */
    .retry = 1,
    .high_priority = c->interactive,
    .max_wait_ms = c->bound_queue_wait ? budget : 0,
    .cost_tokens = cost,
  };
  llm_worker_info wi;
  int rc = llm_worker_call(c->base_url, &q, &r, &wi);
  g_last_queued_ms = wi.queued_ms;
  g_last_http_ms = wi.http_ms;
  free(url); free(payload); cJSON_Delete(body);
  if (http) *http = r.status;
  if (wi.verdict == LLM_Q_CANCELLED) {
    /* The caller's client went away while this sat in the queue. Nobody reads
     * the status; "never sent" is the truthful one of those there are. */
    if (st) *st = LLM_ERR_QUEUE_TIMEOUT;
    return NULL;
  }
  if (wi.verdict == LLM_Q_TIMEOUT || wi.verdict == LLM_Q_FULL) {
    if (st) *st = wi.verdict == LLM_Q_FULL ? LLM_ERR_QUEUE_FULL
                                           : LLM_ERR_QUEUE_TIMEOUT;
    fprintf(stderr, "[llm] %s%s: %s after %ld ms queued (never sent)\n",
            c->base_url, path, wi.verdict == LLM_Q_FULL ? "queue full"
                                                        : "queue deadline",
            wi.queued_ms);
    return NULL;
  }
  if ((rc != 0 || r.status == 0) && reqcancel_cancelled()) {
    /* Aborted mid-generation because the client left: not "unreachable" and
     * not "too slow", and not worth an operator's attention in the log. */
    if (st) *st = LLM_ERR_QUEUE_TIMEOUT;
    http_response_free(&r);
    return NULL;
  }
  if (rc != 0 || r.status == 0) {
    /* SPLIT ON WHAT FAILED, because "unreachable" and "too slow" send an
     * operator to opposite ends of the system. A local llama-server on CPU
     * spends ~100 s on prompt-eval for the 18k-token analysis request, blows
     * the 60 s budget, and was reported as "llama-server is not running" while
     * it was sitting there working. This used to be decided by the wall clock
     * around the whole call — which included the QUEUE wait, so a refused
     * connection after a long queue read as a timeout. The worker now reports
     * the transport's own verdict for the exchange alone: a connected
     * exchange that ran out its timeout is a timeout; a connect that never
     * completed (refused, unresolvable, black-holed) is unreachable. The
     * clock on the HTTP time alone backs up an "other" failure. */
    int timed_out = wi.transport == HTTP_TE_TIMEOUT ||
                    (wi.transport == HTTP_TE_OTHER &&
                     wi.http_ms >= (long)budget * 9 / 10);
    if (st) *st = timed_out ? LLM_ERR_TIMEOUT : LLM_ERR_UNREACHABLE;
    fprintf(stderr, "[llm] %s%s: %s — %ld ms queued + %ld ms HTTP over %d "
                    "attempt(s)\n", c->base_url, path,
            timed_out ? "timed out" : "unreachable", wi.queued_ms, wi.http_ms,
            wi.attempts);
    http_response_free(&r);
    return NULL;
  }
  if (r.status < 200 || r.status >= 300) {
    if (st) *st = LLM_ERR_HTTP;
    http_response_free(&r);
    return NULL;
  }
  if (!r.body) {
    if (st) *st = LLM_ERR_EMPTY;
    http_response_free(&r);
    return NULL;
  }
  char *resp = strdup(r.body);
  http_response_free(&r);
  if (st) *st = resp ? LLM_OK : LLM_ERR_EMPTY;
  return resp;
}

/* Anti-degeneration sampler floor, applied to every generation call.
 * llama-server's default repeat_penalty is 1.0 (disabled); with GBNF masking
 * pushing a reasoning model (first seen on gpt-oss-20b, no longer used) off-distribution, generation can
 * collapse onto a repeating low-entropy token — the "i....i...." reasoning and
 * {"value":"i","type":"image"} junk-entity bug. A modest repeat penalty plus a
 * top-k / nucleus / min-p floor stops the loop without hurting normal output.
 * Overridable via env so the floor can be tuned without a rebuild. */
static void add_sampler_defaults(cJSON *b) {
  cJSON_AddNumberToObject(b, "repeat_penalty", jo_env_double("LLM_REPEAT_PENALTY", 1.15, -DBL_MAX, DBL_MAX));
  cJSON_AddNumberToObject(b, "repeat_last_n", jo_env_double("LLM_REPEAT_LAST_N", 256, -DBL_MAX, DBL_MAX));
  cJSON_AddNumberToObject(b, "top_k", jo_env_double("LLM_TOP_K", 40, -DBL_MAX, DBL_MAX));
  cJSON_AddNumberToObject(b, "top_p", jo_env_double("LLM_TOP_P", 0.95, -DBL_MAX, DBL_MAX));
  cJSON_AddNumberToObject(b, "min_p", jo_env_double("LLM_MIN_P", 0.05, -DBL_MAX, DBL_MAX));
}

/* See llm.h. Cached PER SERVER (base_url): the interactive/suggest client and
 * the main analysis server have different n_ctx, and the first caller's value
 * used to become everybody's. n_ctx is fixed for the life of a llama-server, so
 * a known value is kept; an UNKNOWN one (server still loading at boot, a 2 s
 * timeout) is retried after LLM_CTX_RETRY_SEC instead of being remembered for
 * the life of the process. The /props request runs outside the mutex. */
#define LLM_CTX_RETRY_SEC 60
#define LLM_CTX_SLOTS 8
/* `nslots`: /props `total_slots` — how many parallel slots the server runs
 * (--parallel), 0 when unknown. Read from the same response as n_ctx. */
typedef struct { char url[256]; int ctx; int nslots; long asked; int used; } ctx_slot;
static ctx_slot g_ctx_slots[LLM_CTX_SLOTS];
static pthread_mutex_t g_ctx_mu = PTHREAD_MUTEX_INITIALIZER;

static long mono_sec(void) { return (long)(jo_mono_ms() / 1000); }

/* The arithmetic llm_ctx_chars() applies to the n_ctx it read, for a caller
 * that already HAS a context size — `japanosint --route-eval` scores the menu
 * a 16,384-token server would be shown without one running. */
size_t llm_ctx_chars_of(int ctx, int reserve_tokens) {
  if (ctx <= 0) return 0;                     /* unknown: caller keeps its own */
  if (reserve_tokens < 0) reserve_tokens = 0;
  int usable = ctx - reserve_tokens;
  if (usable < 256) usable = 256;             /* never return a useless budget */
  return (size_t)usable * LLM_BYTES_PER_TOKEN;
}

size_t llm_ctx_chars(llm_client *c, int reserve_tokens) {
  ctx_slot *slots = g_ctx_slots;
  static int next_evict;
  pthread_mutex_t *mu = &g_ctx_mu;
  const char *base = c && c->base_url ? c->base_url : "http://127.0.0.1:8080";
  long now = mono_sec();
  int ask = 0, ctx = 0, si = -1;
  pthread_mutex_lock(mu);
  for (int i = 0; i < LLM_CTX_SLOTS; i++)
    if (slots[i].used && strcmp(slots[i].url, base) == 0) { si = i; break; }
  if (si < 0) {
    for (int i = 0; i < LLM_CTX_SLOTS && si < 0; i++) if (!slots[i].used) si = i;
    if (si < 0) { si = next_evict; next_evict = (next_evict + 1) % LLM_CTX_SLOTS; }
    memset(&slots[si], 0, sizeof slots[si]);
    snprintf(slots[si].url, sizeof slots[si].url, "%s", base);
    slots[si].used = 1;
    ask = 1;
  } else if (slots[si].ctx <= 0 && now - slots[si].asked >= LLM_CTX_RETRY_SEC) {
    ask = 1;
  }
  if (ask) slots[si].asked = now;      /* concurrent callers see "unknown" meanwhile */
  ctx = slots[si].ctx;
  pthread_mutex_unlock(mu);
  if (ask) {
    int got = 0, nslots = 0;
    char url[512];
    snprintf(url, sizeof url, "%s/props", base);
    http_response r = {0};
    /* Short timeout and no retry: this is a hint, not the work. A server that
     * will not answer /props in two seconds leaves the caller on its default. */
    if (http_request_service(c ? c->http : NULL, "GET", url, NULL, NULL, 0, 2000, 0, &r) == 0
        && r.status >= 200 && r.status < 300 && r.body) {
      cJSON *j = cJSON_Parse(r.body);
      if (j) {
        /* llama-server reports the PER-SLOT context here, which is the number
         * that actually applies to one request — not the --ctx-size it was
         * started with, which it may divide across parallel slots. */
        const cJSON *g = cJSON_GetObjectItem(j, "default_generation_settings");
        const cJSON *n = g ? cJSON_GetObjectItem(g, "n_ctx") : NULL;
        if (cJSON_IsNumber(n) && n->valueint > 0) got = n->valueint;
        const cJSON *ts = cJSON_GetObjectItem(j, "total_slots");
        if (cJSON_IsNumber(ts) && ts->valueint > 0) nslots = ts->valueint;
        cJSON_Delete(j);
      }
    }
    http_response_free(&r);
    if (got > 0)
      fprintf(stderr, "[llm] %s reports n_ctx=%d tokens per slot\n", base, got);
    else
      fprintf(stderr, "[llm] could not read n_ctx from %s/props — prompt budgets "
                      "stay on their built-in defaults (retry in %d s)\n",
              base, LLM_CTX_RETRY_SEC);
    pthread_mutex_lock(mu);
    if (slots[si].used && strcmp(slots[si].url, base) == 0) {
      slots[si].ctx = got;
      slots[si].nslots = nslots;
    }
    pthread_mutex_unlock(mu);
    ctx = got;
  }
  return llm_ctx_chars_of(ctx, reserve_tokens);
}

int llm_total_slots(llm_client *c) {
  (void)llm_ctx_chars(c, 0);          /* reads /props once per server */
  const char *base = c && c->base_url ? c->base_url : "http://127.0.0.1:8080";
  int n = 0;
  pthread_mutex_lock(&g_ctx_mu);
  for (int i = 0; i < LLM_CTX_SLOTS; i++)
    if (g_ctx_slots[i].used && !strcmp(g_ctx_slots[i].url, base)) {
      n = g_ctx_slots[i].nslots;
      break;
    }
  pthread_mutex_unlock(&g_ctx_mu);
  return n;
}

int llm_analysis_slot(llm_client *c) {
  /* Unset means slot 0; a negative value is the operator saying never pin. */
  int v = jo_env_int("JO_LLM_ANALYSIS_SLOT", 0, -1, INT_MAX);
  if (v < 0) return -1;
  int n = llm_total_slots(c);
  return (n >= 2 && v < n) ? v : -1;
}

/* `cache_prompt` on the chat endpoint too. llama-server reuses the KV cache
 * of a request's longest common prefix with what the slot last held; it has
 * done so on /completion here since the port, and the two prompts that
 * matter most — analysis and follow-up rounds — go through
 * /v1/chat/completions, which did not ask. JO_LLM_CACHE_PROMPT=0 drops the
 * field for a server that refuses unknown fields. */
static int cache_prompt_on(void) {
  const char *e = getenv("JO_LLM_CACHE_PROMPT");
  return !(e && *e == '0');
}

char *llm_complete(llm_client *c, const char *prompt, const char *grammar,
                   int max_tokens, double temperature, int timeout_ms) {
  g_gen_calls++;
  cJSON *b = cJSON_CreateObject();
  cJSON_AddStringToObject(b, "prompt", prompt);
  cJSON_AddNumberToObject(b, "n_predict", max_tokens > 0 ? max_tokens : 2048);
  cJSON_AddNumberToObject(b, "temperature", temperature >= 0 ? temperature : 0.2);
  cJSON_AddBoolToObject(b, "cache_prompt", 1);
  add_sampler_defaults(b);
  if (grammar && *grammar) cJSON_AddStringToObject(b, "grammar", grammar);
  char *raw = post_json(c, "/completion", b, timeout_ms, NULL, NULL);
  if (!raw) return NULL;
  cJSON *j = cJSON_Parse(raw);
  free(raw);
  if (!j) return NULL;
  cJSON *content = cJSON_GetObjectItem(j, "content");
  char *out = (content && cJSON_IsString(content) && content->valuestring &&
               content->valuestring[0])
                ? strdup(content->valuestring) : NULL;
  cJSON_Delete(j);
  return out;
}

char *llm_chat(llm_client *c, const char *messages_json, const char *json_schema,
               int max_tokens, double temperature, int timeout_ms) {
  return llm_chat_ex(c, messages_json, json_schema, max_tokens, temperature,
                     timeout_ms, NULL, NULL);
}

/* A THINKING MODEL CAN SPEND THE WHOLE ANSWER BUDGET THINKING.
 *
 * max_tokens covers the reasoning channel and the answer together. Measured
 * 2026-12-06 on Qwen3.5-9B: a one-line extraction used all of its tokens on
 * "Thinking Process: ..." and returned finish_reason "length" with an EMPTY
 * content, so every search analysis and synthesis read llm_empty_response.
 * The same request with chat_template_kwargs.enable_thinking=false answered
 * in 14 tokens.
 *
 * So: when a reply is empty, was cut by length and carries reasoning, the
 * request is sent once more with thinking switched off. For the next
 * THINK_SKIP_SEC seconds requests of at least that size go without thinking
 * from the start, so one overrun is not paid for on every call; after that
 * thinking is tried again (the operator may have switched models).
 *   JO_LLM_THINKING=0  never think      JO_LLM_THINKING=1  never retry
 *   unset / auto       the behaviour above
 * A template with no enable_thinking switch ignores the field. */
#define THINK_SKIP_SEC 600
static _Atomic long g_think_skip_until;    /* time() until which thinking is skipped */

static int think_mode(void) {              /* 0 never, 1 always, 2 auto */
  const char *e = getenv("JO_LLM_THINKING");
  if (e && !strcmp(e, "0")) return 0;
  if (e && !strcmp(e, "1")) return 1;
  return 2;
}

char *llm_chat_ex(llm_client *c, const char *messages_json,
                  const char *json_schema, int max_tokens, double temperature,
                  int timeout_ms, llm_status *out_status, long *out_http) {
  return llm_chat_slot(c, messages_json, json_schema, max_tokens, temperature,
                       timeout_ms, out_status, out_http, -1);
}

char *llm_chat_slot(llm_client *c, const char *messages_json,
                    const char *json_schema, int max_tokens, double temperature,
                    int timeout_ms, llm_status *out_status, long *out_http,
                    int id_slot) {
  g_gen_calls++;
  if (out_status) *out_status = LLM_ERR_BAD_REQUEST;
  if (out_http)   *out_http = 0;
  int mode = think_mode();
  int think = mode == 1 || (mode == 2 && (long) time(NULL) >= g_think_skip_until);
  for (int attempt = 0; attempt < 2; attempt++) {
    cJSON *msgs = cJSON_Parse(messages_json);
    if (!msgs) return NULL;
    cJSON *b = cJSON_CreateObject();
    const char *model = getenv("LLM_MODEL");
    cJSON_AddStringToObject(b, "model", model && *model ? model : "local-model");
    cJSON_AddItemToObject(b, "messages", msgs);
    cJSON_AddNumberToObject(b, "max_tokens", max_tokens > 0 ? max_tokens : 2048);
    cJSON_AddNumberToObject(b, "temperature", temperature >= 0 ? temperature : 0.1);
    add_sampler_defaults(b);
    if (cache_prompt_on()) cJSON_AddBoolToObject(b, "cache_prompt", 1);
    /* A pinned slot keeps one prompt family's prefix in one KV cache: without
     * it, another request scheduled onto the slot that holds the analysis
     * prefix evicts it, and the next search pays for the whole prompt again. */
    if (id_slot >= 0) cJSON_AddNumberToObject(b, "id_slot", id_slot);
    if (!think) {
      cJSON *kw = cJSON_CreateObject();
      cJSON_AddBoolToObject(kw, "enable_thinking", 0);
      cJSON_AddItemToObject(b, "chat_template_kwargs", kw);
    }
    /* Constrain the FINAL channel via response_format json_schema (NOT a raw
     * `grammar`): on a reasoning model launched with --jinja --reasoning-format,
     * llama.cpp applies the schema lazily once the final (answer) channel begins,
     * so the model still reasons in its own channel — a raw grammar engages from
     * token 0 and suppresses reasoning, collapsing extraction quality. */
    if (json_schema && *json_schema) {
      cJSON *schema = cJSON_Parse(json_schema);
      if (schema) {
        cJSON *rf = cJSON_CreateObject();
        cJSON_AddStringToObject(rf, "type", "json_schema");
        cJSON *js = cJSON_CreateObject();
        cJSON_AddStringToObject(js, "name", "structured_output");
        cJSON_AddBoolToObject(js, "strict", 1);
        cJSON_AddItemToObject(js, "schema", schema);  /* takes ownership */
        cJSON_AddItemToObject(rf, "json_schema", js);
        cJSON_AddItemToObject(b, "response_format", rf);
      }
    }
    char *raw = post_json(c, "/v1/chat/completions", b, timeout_ms, out_status,
                          out_http);
    if (!raw) return NULL;
    /* From here on the exchange succeeded, so any remaining failure is a body we
     * could not use — a distinct verdict from "the host is down", and the one a
     * caller answers by fixing the prompt/schema rather than the deployment. */
    cJSON *j = cJSON_Parse(raw);
    free(raw);
    if (!j) { if (out_status) *out_status = LLM_ERR_EMPTY; return NULL; }
    char *out = NULL;
    cJSON *choices = cJSON_GetObjectItem(j, "choices");
    cJSON *ch0 = choices ? cJSON_GetArrayItem(choices, 0) : NULL;
    cJSON *msg = ch0 ? cJSON_GetObjectItem(ch0, "message") : NULL;
    cJSON *content = msg ? cJSON_GetObjectItem(msg, "content") : NULL;
    if (content && cJSON_IsString(content) && content->valuestring &&
        content->valuestring[0])
      out = strdup(content->valuestring);
    cJSON *fin = ch0 ? cJSON_GetObjectItem(ch0, "finish_reason") : NULL;
    cJSON *rsn = msg ? cJSON_GetObjectItem(msg, "reasoning_content") : NULL;
    int overran = !out && think && mode == 2 &&
                  cJSON_IsString(fin) && !strcmp(fin->valuestring, "length") &&
                  cJSON_IsString(rsn) && rsn->valuestring && rsn->valuestring[0];
    cJSON_Delete(j);
    if (overran) {
      g_think_skip_until = (long) time(NULL) + THINK_SKIP_SEC;
      fprintf(stderr, "[llm] %s: the model spent all %d tokens reasoning and "
              "gave no answer; asking again with thinking off, and skipping "
              "thinking for %d s (JO_LLM_THINKING=0|1 fixes the choice)\n",
              c->base_url, max_tokens > 0 ? max_tokens : 2048, THINK_SKIP_SEC);
      think = 0;
      continue;
    }
    if (out_status) *out_status = out ? LLM_OK : LLM_ERR_EMPTY;
    return out;
  }
  if (out_status) *out_status = LLM_ERR_EMPTY;
  return NULL;
}

int llm_healthy(llm_client *c) {
  char *url = url_join(c->base_url, "/health");
  if (!url) return 0;
  http_response r = {0};
  int rc = http_request_service(c->http, "GET", url, NULL, NULL, 0, 5000, 0, &r);
  free(url);
  int ok = (rc == 0 && r.status >= 200 && r.status < 300);
  http_response_free(&r);
  return ok;
}

int llm_embed(llm_client *c, const char *const *texts, int n,
              float **out_vecs, int *out_dim, int timeout_ms, llm_status *st) {
  return llm_embed_ex(c, texts, n, out_vecs, out_dim, timeout_ms, st, NULL);
}

int llm_embed_ex(llm_client *c, const char *const *texts, int n,
                 float **out_vecs, int *out_dim, int timeout_ms,
                 llm_status *st, long *out_http) {
  if (st) *st = LLM_ERR_BAD_REQUEST;
  if (out_http) *out_http = 0;
  if (out_vecs) *out_vecs = NULL;
  if (out_dim) *out_dim = 0;
  if (!c || !texts || n <= 0 || !out_vecs || !out_dim) return -1;
  cJSON *b = cJSON_CreateObject();
  cJSON *in = cJSON_CreateArray();
  for (int i = 0; i < n; i++)
    cJSON_AddItemToArray(in, cJSON_CreateString(texts[i] ? texts[i] : ""));
  cJSON_AddItemToObject(b, "input", in);
  const char *model = getenv("JO_EMBED_MODEL");
  cJSON_AddStringToObject(b, "model", model && *model ? model : "embedding-model");
  /* Anything the server returns is a float array we copy out, so we do not
   * ask for base64 — the default `float` encoding keeps the parse trivial. */
  char *raw = post_json(c, "/v1/embeddings", b, timeout_ms, st, out_http);
  if (!raw) return -1;
  cJSON *j = cJSON_Parse(raw);
  free(raw);
  if (!j) { if (st) *st = LLM_ERR_EMPTY; return -1; }
  cJSON *data = cJSON_GetObjectItem(j, "data");
  int rc = -1, dim = 0;
  float *vecs = NULL;
  /* Which inputs have been answered. Count alone is not enough: n entries
   * that name index 0 twice and never index 1 pass a size check, and the row
   * nobody answered keeps calloc's zero vector — stored as if embedded. */
  unsigned char *seen = calloc((size_t)n, 1);
  if (seen && cJSON_IsArray(data) && cJSON_GetArraySize(data) == n) {
    rc = 0;
    /* OpenAI shape: data[i].index says which input it answers; llama-server
     * emits them in order but honouring `index` costs nothing and guards
     * against a reordering server attributing vectors to the wrong rows. */
    cJSON *e;
    cJSON_ArrayForEach(e, data) {
      cJSON *emb = cJSON_GetObjectItem(e, "embedding");
      cJSON *idx = cJSON_GetObjectItem(e, "index");
      int i = cJSON_IsNumber(idx) ? (int)idx->valuedouble : -1;
      if (!cJSON_IsArray(emb) || i < 0 || i >= n || seen[i]) { rc = -1; break; }
      seen[i] = 1;
      int d = cJSON_GetArraySize(emb);
      if (d <= 0 || (dim && d != dim)) { rc = -1; break; }
      if (!dim) {
        dim = d;
        vecs = calloc((size_t)n * (size_t)dim, sizeof(float));
        if (!vecs) { rc = -1; break; }
      }
      int k = 0;
      cJSON *v;
      cJSON_ArrayForEach(v, emb) {
        /* isfinite on the STORED float: an overflowing literal (1e999, or
         * anything past FLT_MAX) becomes inf, and one inf component turns
         * every distance to this row into inf/NaN. */
        float f = cJSON_IsNumber(v) ? (float)v->valuedouble : NAN;
        if (!isfinite(f)) { rc = -1; break; }
        vecs[(size_t)i * dim + k++] = f;
      }
      if (rc) break;
    }
  }
  cJSON_Delete(j);
  free(seen);
  if (rc != 0 || !vecs) {
    free(vecs);
    if (st) *st = LLM_ERR_EMPTY;
    return -1;
  }
  *out_vecs = vecs;
  *out_dim = dim;
  if (st) *st = LLM_OK;
  return 0;
}
