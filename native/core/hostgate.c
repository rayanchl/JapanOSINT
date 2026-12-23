#include "hostgate.h"
#include "../lib/joclock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include "lib/joenv.h"

/* Capacity. This was 1,024 open-addressed slots with no eviction, and the
 * collectors name ~6,500 distinct hosts: once 1,024 had been seen, slot_for()
 * returned NULL and acquire() returned 0 — UNGATED and uncounted — so every
 * host first contacted after the table filled was fetched with no politeness
 * at all, and nothing on the heartbeat line said so. Each lookup of a new host
 * on the full table also walked all 1,024 slots under the global mutex.
 *
 * Now: 16,384 slots (2.5x the registry's host count) in STABLE storage, found
 * through a chained hash index, so a lookup costs one short chain, never a
 * table walk. A slot is reclaimed only when it is provably idle — nothing in
 * flight, nobody waiting on it, and its gap and any server-requested penalty
 * over by HG_IDLE_TTL_MS — at which point a fresh slot for that host behaves
 * identically, so eviction loses no politeness. Reclaim is a clock sweep. A
 * table genuinely full of live hosts still fails open, but COUNTED
 * (hostgate_counters' over_budget, hostgate_stats' table_full). */
#define HG_SLOTS    16384
#define HG_BUCKETS  32768          /* power of two; load factor <= 0.5         */
#define HG_HOSTLEN  128
/* A slot idle this long past its ready time may be reclaimed. Generous on
 * purpose: reclaiming is only ever needed past 16,384 live hosts. A variable,
 * not a constant, only so the unit test can shrink it. */
static long long g_idle_ttl_ms = 60000;
/* After a sweep finds NOTHING reclaimable, new hosts fail open (counted) for
 * this long without sweeping again, so a table full of live hosts costs one
 * walk per second rather than one walk per request. */
#define HG_FULL_RESCAN_MS 1000
/* Ceiling on a server-requested back-off (hostgate_penalize). A Retry-After of
 * an hour must not park every worker that touches that host for an hour; a
 * minute stops a burst from walking into the same 429 wall, and the fetch that
 * received the long Retry-After surfaces the status to its own caller. */
#define HG_PENALTY_MAX_MS 60000

typedef struct {
  char      host[HG_HOSTLEN];    /* empty => never claimed                    */
  int       in_flight;
  int       waiters;             /* threads parked in acquire() on THIS slot  */
  long long last_start_ms;       /* monotonic ms of the most recent grant     */
  long long penalty_until_ms;    /* the server asked us to stay away until    */
  int       gap_ms;              /* min gap for THIS host (override or global)*/
  int       conc;                /* in-flight cap for THIS host, 0 = none     */
  int       conc_strict;         /* conc came from host_limits.def / env      */
  long long throttle_until_ms;   /* a 429 holds the host to 1 in flight until */
  int       next;                /* hash chain: slot index + 1, 0 = end       */
} hg_slot;

static hg_slot         g_slots[HG_SLOTS];
static int             g_bucket[HG_BUCKETS];   /* slot index + 1, 0 = empty   */
static int             g_used;                 /* slots ever handed out       */
static int             g_hand;                 /* clock-sweep position        */
static long long       g_full_until_ms;        /* see HG_FULL_RESCAN_MS       */
static pthread_mutex_t g_mu  = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_cv  = PTHREAD_COND_INITIALIZER;
static long            g_waits, g_timeouts, g_inflight;
static long            g_table_full, g_evictions, g_penalties, g_hosts;
static long            g_throttles;

static int g_max_conc, g_min_gap_ms;

/* pthread_once, not a `if (initialised) return;` guard: acquire() is called
 * from every collector worker at once, and an unsynchronised read of the
 * init flag is a data race (ThreadSanitizer caught exactly that here). Same
 * pattern http_client_global_init uses for curl_global_init. */
static pthread_once_t g_cfg_once = PTHREAD_ONCE_INIT;

static void cfg_init(void) {
  g_max_conc   = jo_env_int("JO_HOST_MAX_CONC", 2, 0, INT_MAX);
  g_min_gap_ms = jo_env_int("JO_HOST_MIN_GAP_MS", 150, 0, INT_MAX);
}
/* ── per-host minimum-gap overrides ───────────────────────────────────────
 * Some upstreams rate-limit per client IP far above the global 150 ms gap.
 * reddit.com is the measured case (sources/reddit_world_geo.c): roughly one
 * request per 30 s per IP, and the multireddit groups all come due together,
 * so 15 of 17 groups were 429'd on every pass even when run one at a time.
 * The floor has to live HERE, at the point of the real fetch, because no
 * per-source interval can pace a family that fires as a block.
 *
 * A host in this table matches the hostname or any subdomain of it.
 * JO_HOST_MIN_GAP_OVERRIDES="host=ms,host=ms" adds or replaces entries at
 * boot. An override is a GAP between starts, never a delay of the first
 * request. */
#define HG_MAX_OVERRIDES 32
typedef struct { char host[HG_HOSTLEN]; int gap_ms; } hg_override;
/* The built-in table. It is copied into g_over[] at boot (overrides_init) so
 * the live count is sizeof arithmetic and never a number a human maintains:
 * that number read `1` while the table held two (2026-09-15) and `7` while
 * it held nine (2026-10-22 — the Energinet and Tronscan gaps below were
 * compiled in and never consulted, and the sweep that added them measured a
 * 32-request run at 390 ms a request under a 1,500 ms gap). */
static const hg_override g_over_builtin[] = {
  { "reddit.com", 30000 },
  /* 615 gnews-* rows share news.google.com; under a 4-worker sweep they
   * fire together and come back empty, alone every one emits (2026-08-25
   * sweep: 7 marked dead, 5/5 sampled fine serially). 1.5 s keeps a full
   * pass of the family at ~15 min. */
  { "news.google.com", 1500 },
  /* NCBI E-utilities allow 3 requests/second per IP without an API key. The
   * esearch → esummary hop rows (collectors/sources/_ncbi_esummary.inc) pass
   * run one at a time and fail when a sweep runs several together (measured
   * 2026-09-15); 400 ms keeps the whole family under the limit. */
  { "eutils.ncbi.nlm.nih.gov", 400 },
  /* crates.io's own crawler policy is one request per second per client, and
   * it enforces it: measured 2026-10-04, a reverse_dependencies walk under a
   * 4-worker batch sweep was 429'd part-way (the engine stamped the
   * truncation notice naming the 429 and pointing here) and a later single
   * run of the same row was 429'd on its FIRST request while the window was
   * still hot. The batch-33 crates.io rows walk hundreds of pages, so the
   * floor has to be at the fetch, not in a per-source interval. */
  { "crates.io", 1100 },
  /* San Francisco's Open311 server is a small city endpoint and
   * us-sf-311-open311-requests has a DETAIL HOP, so one run fires a request
   * per list record on top of the page walk. Measured 2026-10-06: page 4 and
   * several detail fetches came back 429, the walk stopped at
   * "TRUNCATED: a later page failed", and 5 of 20 records collapsed — the
   * engine's own truncation notice pointed here for the remedy. */
  { "mobile311.sfgov.org", 1200 },
  /* data.qld.gov.au publishes 188,879 datasets through CKAN package_search
   * (result.count, measured 2026-10-12 — Queensland registers individual
   * borehole and core records as datasets), so ckan-au-qld's complete read is
   * ~945 pages of 200.
   *
   * 250 ms was the first guess and the portal refused it: measured 2026-10-12,
   * the walk got 76 pages in 47 s and page 77 answered HTTP 429, which
   * lib/pagewalk.c disclosed as a truncation notice naming the status and
   * pointing here. The budget is not a simple per-second rate — twelve
   * requests at 250 ms all answered 200 — so it is a longer window, and the
   * run that got furthest (427 pages, no 429) was pacing at about 3.5 s a
   * page. 1,500 ms is inside that and puts the complete daily read at roughly
   * 24 minutes. If it still 429s, the walk stops and SAYS SO; it does not
   * pretend to be complete. */
  { "data.qld.gov.au", 1500 },
  /* data.nsw.gov.au is the same shape at 17,192 datasets / ~86 pages. */
  { "data.nsw.gov.au", 250 },
  /* apilist.tronscanapi.com rate-limits per IP close to the global 150 ms gap,
   * and TRONSCAN_TOP_ACCOUNTS is the worst shape for it: a list page of 50
   * accounts is followed by a DETAIL HOP PER ACCOUNT, so one page is 51
   * requests to this host in a burst.
   *
   * Measured 2026-10-22, ten sequential requests at each spacing: at 150 ms
   * two of ten answered HTTP 429; at 1,000 ms ten of ten answered 200. The
   * row's own cycle had been stalled by exactly that — page 2 was 429'd, and
   * a failed page clears the cycle position rather than bookmarking a refused
   * page, so it re-read the same 25 accounts of 10,000 every day. */
  { "apilist.tronscanapi.com", 1000 },
  /* opendata.adsb.fi allows about one request a second and, above that,
   * soft-throttles by answering 200 with an EMPTY aircraft list rather than a
   * 429 (OSIRIS src/app/api/flights/route.ts pacer, ported 2026-12-09). An
   * empty list from a 250 NM circle over a busy corridor is that throttle,
   * not a quiet sky. world-aircraft's 30-circle sweep, sec-adsb-fi-mil and the
   * ADSB_FI pivot all share the host, so the floor sits at the fetch. */
  { "opendata.adsb.fi", 1100 },
};
#define HG_N_BUILTIN ((int)(sizeof g_over_builtin / sizeof g_over_builtin[0]))
static hg_override g_over[HG_MAX_OVERRIDES];
static int g_nover;   /* live entries in g_over[]: the built-ins, then the env */

static void override_set(const char *host, int gap_ms) {
  for (int i = 0; i < g_nover; i++)
    if (strcmp(g_over[i].host, host) == 0) { g_over[i].gap_ms = gap_ms; return; }
  if (g_nover < HG_MAX_OVERRIDES) {
    snprintf(g_over[g_nover].host, HG_HOSTLEN, "%s", host);
    g_over[g_nover].gap_ms = gap_ms;
    g_nover++;
  }
}

static void overrides_init(void) {
  for (int i = 0; i < HG_N_BUILTIN && i < HG_MAX_OVERRIDES; i++) g_over[g_nover++] = g_over_builtin[i];
  const char *e = getenv("JO_HOST_MIN_GAP_OVERRIDES");
  if (!e || !*e) return;
  char buf[2048];
  snprintf(buf, sizeof buf, "%s", e);
  char *save = NULL;
  for (char *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
    char *eq = strchr(tok, '=');
    if (!eq) continue;
    *eq = 0;
    /* Hosts are compared lowercased (hostgate_url_host), so " Reddit.com =1"
     * must mean reddit.com rather than silently match nothing. */
    while (isspace((unsigned char)*tok)) tok++;
    for (char *e2 = eq; e2 > tok && isspace((unsigned char)e2[-1]); ) *--e2 = 0;
    for (char *c = tok; *c; c++) *c = (char)tolower((unsigned char)*c);
    int ms = atoi(eq + 1);
    if (*tok && ms >= 0) override_set(tok, ms);
  }
}

/* Gap for `host`: the longest matching override (exact or parent domain),
 * else the global gap. "notreddit.com" does not match "reddit.com". */
static int gap_for_host(const char *host) {
  int best = g_min_gap_ms; size_t bestlen = 0;
  size_t hl = strlen(host);
  for (int i = 0; i < g_nover; i++) {
    size_t ol = strlen(g_over[i].host);
    if (ol > hl || ol <= bestlen) continue;
    if (strcmp(host + (hl - ol), g_over[i].host) != 0) continue;
    if (ol < hl && host[hl - ol - 1] != '.') continue;
    best = g_over[i].gap_ms; bestlen = ol;
  }
  return best;
}

/* ── per-host in-flight limits (core/host_limits.def) ─────────────────────
 * Same shape as the gap overrides: built-ins copied into g_conc[] at boot,
 * then JO_HOST_MAX_CONC_OVERRIDES="host=n,host=n" adds or replaces. A host
 * matches itself and its subdomains; the longest match wins. Immutable after
 * cfg_once(), so it is read without g_mu. */
typedef struct { char host[HG_HOSTLEN]; int conc; } hg_conc;
static const hg_conc g_conc_builtin[] = {
#define HOST_LIMIT(h, n) { h, n },
#include "host_limits.def"
#undef HOST_LIMIT
};
#define HG_N_CONC_BUILTIN ((int)(sizeof g_conc_builtin / sizeof g_conc_builtin[0]))
static hg_conc g_conc[HG_MAX_OVERRIDES];
static int g_nconc;

static void conc_set(const char *host, int n) {
  for (int i = 0; i < g_nconc; i++)
    if (strcmp(g_conc[i].host, host) == 0) { g_conc[i].conc = n; return; }
  if (g_nconc < HG_MAX_OVERRIDES) {
    snprintf(g_conc[g_nconc].host, HG_HOSTLEN, "%s", host);
    g_conc[g_nconc].conc = n;
    g_nconc++;
  }
}

static void conc_init(void) {
  for (int i = 0; i < HG_N_CONC_BUILTIN; i++)
    conc_set(g_conc_builtin[i].host, g_conc_builtin[i].conc);
  const char *e = getenv("JO_HOST_MAX_CONC_OVERRIDES");
  if (!e || !*e) return;
  char buf[2048];
  snprintf(buf, sizeof buf, "%s", e);
  char *save = NULL;
  for (char *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
    char *eq = strchr(tok, '=');
    if (!eq) continue;
    *eq = 0;
    while (isspace((unsigned char)*tok)) tok++;
    for (char *e2 = eq; e2 > tok && isspace((unsigned char)e2[-1]); ) *--e2 = 0;
    for (char *c = tok; *c; c++) *c = (char)tolower((unsigned char)*c);
    int n = atoi(eq + 1);
    if (*tok && n >= 1) conc_set(tok, n);    /* a limit of 0 would never fetch */
  }
}

/* In-flight cap for `host` (lowercase): the longest matching limit, else the
 * global cap (0 = none). *strict, when given, says whether a limit matched. */
static int conc_for_host(const char *host, int *strict) {
  int best = g_max_conc; size_t bestlen = 0;
  size_t hl = strlen(host);
  if (strict) *strict = 0;
  for (int i = 0; i < g_nconc; i++) {
    size_t ol = strlen(g_conc[i].host);
    if (ol > hl || ol <= bestlen) continue;
    if (strcmp(host + (hl - ol), g_conc[i].host) != 0) continue;
    if (ol < hl && host[hl - ol - 1] != '.') continue;
    best = g_conc[i].conc; bestlen = ol;
    if (strict) *strict = 1;
  }
  return best;
}

/* A 429 says the host is over ITS limit right now, whatever the table says.
 * For this long after one, the host gets one request in flight at a time and
 * its waiters wait for that slot rather than fail open (as for a listed host).
 * Every further 429 restarts the window. Ten minutes: long enough for a family
 * of rows fired together to drain one at a time, short enough that a host
 * that 429'd once is not serialised for the day. A variable only so the unit
 * test can read it; nothing writes it. */
static long long g_throttle_ms = 600000;

/* An override host is NOT allowed to fail open on its gap: proceeding into a
 * known per-IP rate limit is a guaranteed 429, which is worse than waiting.
 * The wait is still bounded — a queue deeper than this fails open, and the
 * source retries on its own interval, now de-clustered by the wait. */
#define HG_OVERRIDE_MAX_WAIT_MS 300000

static void cfg_init_all(void) { cfg_init(); overrides_init(); conc_init(); }
static void cfg_once(void) { pthread_once(&g_cfg_once, cfg_init_all); }

/* Always 0 in the product; the unit test advances it to age slots without
 * sleeping. */
static long long g_clock_skew_ms;

static long long mono_ms(void) { return jo_mono_ms() + g_clock_skew_ms; }

/* Lowercased hostname of `url` into out[]. Returns 0 if there is nothing to
 * gate: unparseable, over-long, or loopback (see header). Mirrors the host
 * parse in httpclient.c's log_host so the gate and the per-client host stats
 * agree on what "the host" is. */
int hostgate_url_host(const char *url, char *out, size_t cap) {
  if (!url || cap == 0) return 0;
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  const char *at = NULL;                   /* strip user:pass@ if present     */
  for (const char *q = p; *q && *q != '/' && *q != '?' && *q != '#'; q++)
    if (*q == '@') at = q;
  if (at) p = at + 1;
  size_t n = 0;
  /* A bracketed IPv6 literal keeps its colons: stop at the ']' and unwrap it,
   * otherwise "[::1]" truncates to "[" and every IPv6 destination looks like a
   * different host than the one we connect to. */
  if (*p == '[') {
    const char *close = strchr(p, ']');
    if (!close) return 0;
    p++;
    n = (size_t)(close - p);
  } else {
    while (p[n] && p[n] != '/' && p[n] != ':' && p[n] != '?' && p[n] != '#') n++;
  }
  if (n == 0 || n >= cap) return 0;
  for (size_t i = 0; i < n; i++) out[i] = (char)tolower((unsigned char)p[i]);
  out[n] = 0;
  return 1;
}

static int url_host(const char *url, char *out, size_t cap) {
  if (!hostgate_url_host(url, out, cap)) return 0;
  if (!strcmp(out, "localhost") || !strcmp(out, "127.0.0.1") ||
      !strcmp(out, "::1")) return 0;
  return 1;
}

static unsigned hg_hash(const char *s) {
  unsigned h = 2166136261u;                /* FNV-1a                          */
  for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
  return h;
}

/* The earliest instant this slot may start another request. */
static long long slot_ready_at(const hg_slot *s) {
  long long r = s->last_start_ms + s->gap_ms;
  return s->penalty_until_ms > r ? s->penalty_until_ms : r;
}

/* The in-flight cap in force for this slot now (0 = none): its configured cap,
 * or 1 while a 429's throttle runs. */
static int slot_cap(const hg_slot *s, long long now) {
  if (now < s->throttle_until_ms) return 1;
  return s->conc;
}

/* A slot whose waiters wait for their turn instead of failing open: a listed
 * host (host_limits.def) or one inside a 429's throttle window. */
static int slot_strict(const hg_slot *s, long long now) {
  return s->conc_strict || now < s->throttle_until_ms;
}

/* Existing slot for `host`, or NULL. Never claims. Caller holds g_mu. */
static hg_slot *slot_lookup(const char *host) {
  for (int i = g_bucket[hg_hash(host) & (HG_BUCKETS - 1)]; i; i = g_slots[i - 1].next)
    if (strcmp(g_slots[i - 1].host, host) == 0) return &g_slots[i - 1];
  return NULL;
}

/* Reclaimable: nothing in flight, nobody parked on it (acquire() holds `s`
 * across its cond waits — reclaiming under a waiter would hand that thread
 * another host's slot), and idle well past its gap and any penalty. */
static int slot_evictable(const hg_slot *s, long long now) {
  long long quiet = slot_ready_at(s);
  if (s->throttle_until_ms > quiet) quiet = s->throttle_until_ms;
  return s->in_flight == 0 && s->waiters == 0 && now >= quiet + g_idle_ttl_ms;
}

static void slot_unlink(int idx) {
  int *pp = &g_bucket[hg_hash(g_slots[idx].host) & (HG_BUCKETS - 1)];
  while (*pp && *pp != idx + 1) pp = &g_slots[*pp - 1].next;
  if (*pp) *pp = g_slots[idx].next;
  g_slots[idx].next = 0;
}

/* One clock sweep for a reclaimable slot; its index, or -1. Caller holds g_mu. */
static int slot_reclaim(long long now) {
  if (now < g_full_until_ms) return -1;
  for (int k = 0; k < HG_SLOTS; k++) {
    int idx = g_hand;
    g_hand = (g_hand + 1) % HG_SLOTS;
    if (slot_evictable(&g_slots[idx], now)) {
      slot_unlink(idx);
      g_evictions++;
      g_hosts--;
      return idx;
    }
  }
  g_full_until_ms = now + HG_FULL_RESCAN_MS;
  return -1;
}

/* Slot for `host`, claiming (or reclaiming) one if needed. Caller holds g_mu.
 * NULL only when all HG_SLOTS hold hosts that are live right now; the caller
 * fails open and COUNTS it rather than blocking forever. */
static hg_slot *slot_for(const char *host) {
  hg_slot *s = slot_lookup(host);
  if (s) return s;
  int idx = g_used < HG_SLOTS ? g_used++ : slot_reclaim(mono_ms());
  if (idx < 0) return NULL;
  s = &g_slots[idx];
  memset(s, 0, sizeof *s);
  snprintf(s->host, sizeof s->host, "%s", host);
  s->gap_ms = gap_for_host(host);
  s->conc = conc_for_host(host, &s->conc_strict);
  /* A gap separates two starts; a fresh slot has had none. Left at 0, the
   * first request to a 30 s host waited until UPTIME reached 30 s — the
   * monotonic clock starts near zero in a fresh VM or container. */
  s->last_start_ms = mono_ms() - s->gap_ms;
  unsigned b = hg_hash(host) & (HG_BUCKETS - 1);
  s->next = g_bucket[b];
  g_bucket[b] = idx + 1;
  g_hosts++;
  return s;
}

/* The cancel flag of the run this THREAD is executing, or NULL. Every wait on
 * the fetch path (this gate, the retry backoff, a row's page delay) used to
 * sleep through a cancellation: a run the watchdog or a shutdown had already
 * told to stop could stay parked here for HG_OVERRIDE_MAX_WAIT_MS. The
 * scheduler sets it around each run; a thread that never set one behaves
 * exactly as before. */
static __thread volatile int *g_hg_cancel;
void hostgate_set_cancel(volatile int *flag) { g_hg_cancel = flag; }
int hostgate_cancelled(void) {
  volatile int *f = g_hg_cancel;
  return f && __atomic_load_n((int *)f, __ATOMIC_ACQUIRE);
}

int hostgate_acquire(const char *url, int max_wait_ms) {
  char host[HG_HOSTLEN];
  if (!url_host(url, host, sizeof host)) return 0;
  cfg_once();
  if (g_max_conc == 0 && g_min_gap_ms == 0) return 0;   /* gate disabled      */

  long long deadline = mono_ms() + (max_wait_ms > 0 ? max_wait_ms : 0);
  int waited = 0;

  pthread_mutex_lock(&g_mu);
  hg_slot *s = slot_for(host);
  if (!s) {                                /* fail open — but COUNTED         */
    if (g_table_full++ % 1000 == 0)
      fprintf(stderr, "[hostgate] table full (%d live hosts): %s fetched "
                      "ungated (%ld so far)\n", HG_SLOTS, host, g_table_full);
    pthread_mutex_unlock(&g_mu);
    return 0;
  }
  const int gap_ms = s->gap_ms;
  if (gap_ms > g_min_gap_ms) {             /* override host: wait for the gap */
    long long floor = mono_ms() + HG_OVERRIDE_MAX_WAIT_MS;
    if (floor > deadline) deadline = floor;
  }
  /* A server-requested back-off is waited out for the same reason an override
   * gap is: going in early is a guaranteed 429. hostgate_penalize() caps it at
   * HG_PENALTY_MAX_MS, so this wait is bounded too. */
  if (s->penalty_until_ms > deadline) deadline = s->penalty_until_ms;
  /* A listed host, or one a 429 has throttled, waits for its slot, bounded as
   * an override gap is: failing open there is the 429 the limit exists to
   * avoid. Re-checked every pass, since a 429 can land while we wait. */
  const long long strict_deadline = mono_ms() + HG_OVERRIDE_MAX_WAIT_MS;

  s->waiters++;                           /* pins `s`: see slot_evictable()  */
  for (;;) {
    long long now = mono_ms();
    /* Re-read every pass: a 429 that lands while we are parked here set its
     * penalty AFTER the deadline above was computed, and failing open inside
     * it is walking into the wall the server just named. */
    if (s->penalty_until_ms > deadline) deadline = s->penalty_until_ms;
    if (slot_strict(s, now) && strict_deadline > deadline) deadline = strict_deadline;
    int cap = slot_cap(s, now);
    int conc_ok = (cap == 0) || (s->in_flight < cap);
    long long ready_at = slot_ready_at(s);
    int gap_ok  = (now >= ready_at);

    if (conc_ok && gap_ok) {
      s->waiters--;
      s->in_flight++;
      s->last_start_ms = now;
      g_inflight++;
      if (waited) g_waits++;
      pthread_mutex_unlock(&g_mu);
      return 1;
    }
    if (hostgate_cancelled()) {            /* the run was told to stop        */
      s->waiters--;
      pthread_mutex_unlock(&g_mu);
      return 0;                            /* not gated; the caller must not fetch */
    }
    if (now >= deadline) {                 /* fail open — see header          */
      s->waiters--;
      g_timeouts++;
      /* The caller fetches now, so this IS a start: later arrivals gap from
       * it instead of following straight behind an ungated request. */
      if (now > s->last_start_ms) s->last_start_ms = now;
      pthread_mutex_unlock(&g_mu);
      return 0;
    }
    waited = 1;

    /* Wake either when a slot frees (broadcast) or when the gap elapses,
     * whichever is sooner — a pure broadcast wait would sleep past the gap
     * when nothing else is in flight on this host. */
    long long wake = deadline;
    if (!gap_ok && ready_at < wake) wake = ready_at;
    long long delta = wake - now;
    if (delta < 1) delta = 1;
    /* nothing broadcasts on a cancel, so a cancellable wait re-checks */
    if (g_hg_cancel && delta > 250) delta = 250;

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec  += (time_t)(delta / 1000);
    ts.tv_nsec += (long)(delta % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    pthread_cond_timedwait(&g_cv, &g_mu, &ts);
    /* `s` stays valid: slots never move, and our waiters count keeps
     * slot_reclaim() from handing it to another host while we sleep. */
  }
}

/* How long until `host` would grant a slot, WITHOUT taking one or waiting -
 * the scheduler's dispatch question ("is this host ready right now?"). 0 means
 * an acquire would succeed at once: an unknown host, an exempt one, a disabled
 * gate, or a slot whose gap, penalty and concurrency all allow a start. When
 * only the in-flight cap blocks, nothing says when a slot frees, so it answers
 * HG_PEEK_BUSY_MS rather than a guess at a duration. Read-only: unlike
 * slot_for() it never claims or evicts a slot, so asking about 85,000 hosts
 * cannot push a live one out of the table. */
#define HG_PEEK_BUSY_MS 100
long hostgate_peek_ready_ms(const char *host) {
  if (!host || !*host) return 0;
  cfg_once();
  if (g_max_conc == 0 && g_min_gap_ms == 0) return 0;
  if (!strcmp(host, "localhost") || !strcmp(host, "127.0.0.1") ||
      !strcmp(host, "::1")) return 0;
  pthread_mutex_lock(&g_mu);
  hg_slot *s = slot_lookup(host);
  long ms = 0;
  if (s) {
    long long now = mono_ms();
    long long ready = slot_ready_at(s);
    if (ready > now) ms = (long)(ready - now);
    else {
      int cap = slot_cap(s, now);
      if (cap > 0 && s->in_flight >= cap) ms = HG_PEEK_BUSY_MS;
    }
  }
  pthread_mutex_unlock(&g_mu);
  return ms;
}

void hostgate_release(const char *url) {
  char host[HG_HOSTLEN];
  if (!url_host(url, host, sizeof host)) return;
  pthread_mutex_lock(&g_mu);
  /* Lookup, never claim: a release for a host we hold no slot for (acquire
   * failed open) must not consume a slot — that used to be slot_for(). */
  hg_slot *s = slot_lookup(host);
  if (s && s->in_flight > 0) { s->in_flight--; g_inflight--; }
  pthread_mutex_unlock(&g_mu);
  pthread_cond_broadcast(&g_cv);
}

void hostgate_penalize(const char *url, long ms) {
  char host[HG_HOSTLEN];
  if (ms <= 0 || !url_host(url, host, sizeof host)) return;
  cfg_once();
  if (ms > HG_PENALTY_MAX_MS) ms = HG_PENALTY_MAX_MS;
  pthread_mutex_lock(&g_mu);
  hg_slot *s = slot_for(host);
  if (s) {
    long long until = mono_ms() + ms;
    if (until > s->penalty_until_ms) s->penalty_until_ms = until;
    g_penalties++;
  }
  pthread_mutex_unlock(&g_mu);
}

void hostgate_throttle(const char *url) {
  char host[HG_HOSTLEN];
  if (!url_host(url, host, sizeof host)) return;
  cfg_once();
  pthread_mutex_lock(&g_mu);
  hg_slot *s = slot_for(host);
  if (s) {
    long long until = mono_ms() + g_throttle_ms;
    if (until > s->throttle_until_ms) s->throttle_until_ms = until;
    g_throttles++;
  }
  pthread_mutex_unlock(&g_mu);
}

int hostgate_host_conc(const char *host) {
  if (!host || !*host) return 0;
  cfg_once();
  char lc[HG_HOSTLEN];
  size_t n = strlen(host);
  if (n >= sizeof lc) return g_max_conc;
  for (size_t i = 0; i <= n; i++) lc[i] = (char)tolower((unsigned char)host[i]);
  return conc_for_host(lc, NULL);          /* g_conc[] is immutable after cfg_once */
}

/* `over_budget` on the scheduler heartbeat is every fail-open, whatever the
 * cause: a wait that ran out of budget AND a host the table had no room for.
 * The second used to be invisible, which is how ~5,000 hosts went ungated
 * without the heartbeat moving. hostgate_stats() splits them. */
void hostgate_counters(long *out_waits, long *out_timeouts, long *out_inflight) {
  pthread_mutex_lock(&g_mu);
  if (out_waits)    *out_waits    = g_waits;
  if (out_timeouts) *out_timeouts = g_timeouts + g_table_full;
  if (out_inflight) *out_inflight = g_inflight;
  pthread_mutex_unlock(&g_mu);
}

void hostgate_stats(hostgate_stats_t *out) {
  if (!out) return;
  pthread_mutex_lock(&g_mu);
  out->waits      = g_waits;
  out->timeouts   = g_timeouts;
  out->table_full = g_table_full;
  out->inflight   = g_inflight;
  out->hosts      = g_hosts;
  out->capacity   = HG_SLOTS;
  out->evictions  = g_evictions;
  out->penalties  = g_penalties;
  out->throttles  = g_throttles;
  pthread_mutex_unlock(&g_mu);
}

/* ── SSRF destination check (see header) ──────────────────────────────────── */

/* Hostnames that name a link-local metadata service without looking like one.
 * The 169.254.169.254 literal is covered by the address rules below; these are
 * the CNAME-style aliases the cloud providers also answer on. */
static int metadata_hostname(const char *h) {
  return !strcmp(h, "metadata.google.internal") ||
         !strcmp(h, "metadata.goog")            ||
         !strcmp(h, "metadata")                 ||
         !strcmp(h, "instance-data");
}

/* Classify one IPv4 address (host byte order). Returns 0 allowed, 1 blocked
 * at the floor, 2 blocked only under `strict`. Split this way so the two
 * strengths cannot disagree about which range is which. */
static int v4_class(unsigned a) {
  unsigned b1 = (a >> 24) & 0xFF, b2 = (a >> 16) & 0xFF;
  if (b1 == 0)                       return 1;   /* 0.0.0.0/8   "this host"  */
  if (b1 == 169 && b2 == 254)        return 1;   /* 169.254/16  link-local   */
  if (b1 >= 224)                     return 1;   /* multicast + reserved     */
  if (a == 0xFFFFFFFFu)              return 1;   /* broadcast                */
  if (b1 == 127)                     return 2;   /* loopback                 */
  if (b1 == 10)                      return 2;   /* RFC1918                  */
  if (b1 == 172 && b2 >= 16 && b2 <= 31) return 2;
  if (b1 == 192 && b2 == 168)        return 2;
  /* Cloud metadata services live here (Alibaba 100.100.100.200, Oracle
   * 192.0.0.192), so these two are the FLOOR and not strict-only: the default
   * non-strict floor must not let a collector URL, an LLM-proposed override
   * or a webhook reach them. */
  /* Only the metadata ADDRESS in 100.64/10 is floor. The rest of that range
   * is carrier-grade NAT and is what Tailscale hands out, so an operator's
   * model server on a tailnet address must keep working at the default
   * floor; it is private under strict like loopback and RFC1918. */
  if (a == 0x646464C8u)              return 1;   /* 100.100.100.200          */
  if (b1 == 100 && b2 >= 64 && b2 <= 127) return 2;  /* CGNAT 100.64/10      */
  if (b1 == 192 && b2 == 0 && ((a >> 8) & 0xFF) == 0) return 1;  /* 192.0.0/24 */
  if (b1 == 198 && (b2 == 18 || b2 == 19)) return 2; /* benchmark 198.18/15  */
  return 0;
}

static unsigned v4_at(const unsigned char *p) {
  return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) |
         ((unsigned)p[2] << 8)  |  (unsigned)p[3];
}

static int v6_class(const unsigned char *a) {
  static const unsigned char v4mapped[12] =
    {0,0,0,0,0,0,0,0,0,0,0xFF,0xFF};
  static const unsigned char nat64[12] =
    {0,0x64,0xFF,0x9B,0,0,0,0,0,0,0,0};
  if (memcmp(a, v4mapped, 12) == 0)             /* ::ffff:1.2.3.4           */
    return v4_class(v4_at(a + 12));
  /* Forms that EMBED an IPv4 address are judged by the address they embed: a
   * NAT64 gateway or a 6to4 relay will happily deliver to 169.254.169.254 or
   * 10.0.0.5 on the caller's behalf. */
  if (memcmp(a, nat64, 12) == 0)                /* 64:ff9b::/96 NAT64       */
    return v4_class(v4_at(a + 12));
  if (a[0] == 0x20 && a[1] == 0x02)             /* 2002::/16 6to4           */
    return v4_class(v4_at(a + 2));
  /* 64:ff9b:1::/48, the LOCAL-USE NAT64 prefix (RFC 8215): a site's own
   * translator, so never less than strict-private, and the floor when the
   * IPv4 it embeds (last 32 bits) is. */
  if (a[0] == 0 && a[1] == 0x64 && a[2] == 0xFF && a[3] == 0x9B &&
      a[4] == 0 && a[5] == 1) {
    int c = v4_class(v4_at(a + 12));
    return c == 1 ? 1 : 2;
  }
  /* 2001::/32 Teredo: a relay tunnels to the client IPv4 it embeds
   * (bit-inverted in the last 32 bits) — and to whatever a crafted address
   * says. Refused at the floor (review 2026-12-13): nothing legitimate a
   * collector fetches lives behind a Teredo address. */
  if (a[0] == 0x20 && a[1] == 0x01 && a[2] == 0 && a[3] == 0) return 1;
  /* fec0::/10, the deprecated site-local range: private like fc00::/7. */
  if (a[0] == 0xFE && (a[1] & 0xC0) == 0xC0) return 2;
  int all_zero = 1;
  for (int i = 0; i < 16; i++) if (a[i]) { all_zero = 0; break; }
  if (all_zero)                       return 1;  /* ::  unspecified          */
  if (a[0] == 0xFF)                   return 1;  /* ff00::/8 multicast       */
  if (a[0] == 0xFE && (a[1] & 0xC0) == 0x80) return 1;  /* fe80::/10 link-loc */
  {
    static const unsigned char loop[16] =
      {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1};
    if (memcmp(a, loop, 16) == 0)     return 2;  /* ::1                      */
  }
  if ((a[0] & 0xFE) == 0xFC)          return 2;  /* fc00::/7 unique-local    */
  {
    /* ::a.b.c.d, the deprecated IPv4-compatible form (::1 was handled above). */
    int zero12 = 1;
    for (int i = 0; i < 12; i++) if (a[i]) { zero12 = 0; break; }
    if (zero12) return v4_class(v4_at(a + 12));
  }
  return 0;
}

/* Classifies one already-resolved address in its textual form ("93.184.216.34",
 * "::1"). `strict` selects the same two strengths as above. This is what the
 * per-connection callback in httpclient.c reaches (through
 * hostgate_addr_check_floor), so a redirect or a rebound DNS
 * answer is judged on the address we actually connected to rather than on the
 * name we started from. A host NAME (no ':') is allowed here — it is judged on
 * what it resolves to — but text with a ':' that does not parse as IPv6, and
 * any zone-scoped address, is refused (fail closed, 2026-12-13). */
/* One IPv4 literal read the way inet_aton(3) reads it on glibc: one to four
 * dot-separated numbers, each decimal, 0-prefixed octal or 0x-prefixed hex,
 * the last one filling every byte left ("127.1", "2130706433"). Read by hand
 * because the libc does not read them all alike: the macOS CI job failed on
 * "0177.0.0.1" (2026-12-14), and an SSRF floor must not depend on which libc
 * it was built against. 1 and the address in host order, or 0 (not this form;
 * the caller falls back to inet_aton, so nothing is read LESS than before). */
static int v4_classic(const char *s, unsigned *out) {
  unsigned long long part[4];
  int n = 0;
  const char *p = s;
  for (;;) {
    unsigned base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
    else if (p[0] == '0' && p[1] >= '0' && p[1] <= '9') base = 8;
    unsigned long long v = 0;
    int nd = 0;
    for (;; p++) {
      int c = (unsigned char)*p, dv;
      if (c >= '0' && c <= '9') dv = c - '0';
      else if (base == 16 && (c | 32) >= 'a' && (c | 32) <= 'f') dv = (c | 32) - 'a' + 10;
      else break;
      if ((unsigned)dv >= base) return 0;
      v = v * base + (unsigned)dv;
      if (v > 0xFFFFFFFFull) return 0;
      nd++;
    }
    if (!nd) return 0;
    part[n++] = v;
    if (*p == '.') { if (n == 4) return 0; p++; continue; }
    if (*p) return 0;                                   /* trailing text */
    break;
  }
  unsigned long long a = 0;
  for (int i = 0; i < n - 1; i++) {
    if (part[i] > 255) return 0;
    a |= part[i] << (24 - 8 * i);
  }
  if (part[n - 1] >= (1ull << (8 * (5 - n)))) return 0;
  a |= part[n - 1];
  *out = (unsigned)a;
  return 1;
}

int hostgate_addr_check(const char *ip_text, int strict) {
  if (!ip_text || !*ip_text) return HG_URL_OK;
  struct in_addr  v4;
  unsigned        v4h;
  struct in6_addr v6;
  int cls;
  /* A SCOPED IPv6 address ("fe80::1%2", "[fe80::1%25eth0]" in a URL) names an
   * interface of THIS host. inet_pton refuses the zone suffix, so it fell to
   * the fail-open branch below and was allowed — the link-local floor walked
   * past by a '%' (review 2026-12-13). Any zone is refused. */
  if (strchr(ip_text, ':') && strchr(ip_text, '%')) return HG_URL_PRIVATE;
  if (inet_pton(AF_INET, ip_text, &v4) == 1) {
    cls = v4_class(ntohl(v4.s_addr));
    /* macOS's inet_pton reads "0177.0.0.1" as DECIMAL 177.0.0.1 while
     * getaddrinfo and curl read it as octal 127.0.0.1: judge the spelling both
     * ways and keep the stricter class (1 = always refused, 2 = strict only,
     * 0 = allowed). */
    if (v4_classic(ip_text, &v4h)) {
      int c2 = v4_class(v4h);
      if (c2 == 1 || (c2 == 2 && cls == 0)) cls = c2;
    }
  } else if (inet_pton(AF_INET6, ip_text, &v6) == 1)
    cls = v6_class((const unsigned char *)&v6);
  /* The other IPv4 spellings the resolver and curl accept — decimal
   * "2130706433", octal "0177.0.0.1", hex "0x7f.1", short "127.1" — each
   * reach 127.0.0.1, and inet_pton (dotted-quad only) passed every one of
   * them as "not an address" (review 2026-12-13). inet_aton reads all of
   * them the way getaddrinfo will. v4_classic reads the documented forms
   * itself (same answer on every libc); inet_aton stays behind it for
   * anything stranger it would have caught before. */
  else if (v4_classic(ip_text, &v4h))
    cls = v4_class(v4h);
  else if (inet_aton(ip_text, &v4) != 0)
    cls = v4_class(ntohl(v4.s_addr));
  /* Text with a ':' is an IPv6 literal or nothing: one that does not parse
   * is refused rather than waved through. A host NAME (no ':') is judged on
   * the addresses it resolves to, by the per-connection check. */
  else if (strchr(ip_text, ':'))
    return HG_URL_PRIVATE;
  else
    return HG_URL_OK;                    /* a host name, not a literal */
  if (cls == 1) return HG_URL_PRIVATE;
  if (cls == 2 && strict) return HG_URL_PRIVATE;
  return HG_URL_OK;
}

/* THE FLOOR IS STRICT BY DEFAULT (2026-11-12, the repository owner's
 * decision: "Block by default"). Every outbound fetch refuses loopback,
 * RFC1918, CGNAT, unique-local IPv6, link-local and the metadata range unless
 * the operator sets JO_HTTP_BLOCK_PRIVATE=0. Until this date the default was
 * the lenient floor (metadata/link-local only), justified by "llama-server
 * lives on 127.0.0.1" — which made every COLLECTOR fetch, and every redirect a
 * collector's upstream hands us, able to reach this host's own API and the
 * LAN. A collector URL is not operator-chosen: an LLM-proposed override, a
 * {q} pivot, a 302 from an upstream all decide it.
 *
 * The operator's OWN service endpoints — the LLM / embedding / vision servers
 * configured as loopback URLs, the identity provider's JWKS — are exempt by an
 * EXPLICIT per-call flag (hostgate_service_scope(), set by
 * http_request_service() in core/httpclient.c), never by a host list. A host
 * list derived from those URLs would also admit a COLLECTOR URL that happens
 * to name 127.0.0.1:8080, which is exactly the target the floor protects; the
 * flag marks the CALL, so only code that read the URL from operator config
 * can use it. The exempt call still gets the lenient floor, not no floor:
 * metadata and link-local stay refused, including on a redirect.
 *
 * Unset, empty or any value but "0" is strict. */
static int floor_is_strict(void) {
  const char *e = getenv("JO_HTTP_BLOCK_PRIVATE");
  return (e && !strcmp(e, "0")) ? 0 : 1;
}

/* Per-thread: the fetch in flight on this thread is to an operator-configured
 * service endpoint. Thread-local because libcurl's easy interface runs the
 * per-connection callback on the calling thread, so the scope covers the URL
 * check, every redirect hop and the resolved-address check of that one call. */
static __thread int g_service_scope;

int hostgate_service_scope(int on) {
  int prev = g_service_scope;
  g_service_scope = on ? 1 : 0;
  return prev;
}

/* The strength the fetch in flight is judged at. The camera policy below does
 * NOT read this: a camera is never an operator service. */
static int floor_strict_now(void) {
  return g_service_scope ? 0 : floor_is_strict();
}

/* Scheme + literal-host check. No DNS: this runs on every outbound request and
 * the resolved-address half is done by httpclient's per-connection callback,
 * which sees redirects too. */
static int url_check(const char *url, int strict) {
  if (!url) return HG_URL_BAD_HOST;
  if (strncasecmp(url, "http://", 7) != 0 && strncasecmp(url, "https://", 8) != 0)
    return HG_URL_BAD_SCHEME;
  char host[HG_HOSTLEN];
  if (!hostgate_url_host(url, host, sizeof host)) return HG_URL_BAD_HOST;
  if (metadata_hostname(host)) return HG_URL_PRIVATE;
  if (strict && (!strcmp(host, "localhost") ||
                 (strlen(host) > 10 && !strcmp(host + strlen(host) - 10, ".localhost"))))
    return HG_URL_PRIVATE;
  return hostgate_addr_check(host, strict);
}

int hostgate_url_check(const char *url) {
  return url_check(url, floor_strict_now());
}

/* The floor, applied to an already-resolved address. httpclient.c's
 * per-connection callback used to hardcode `strict = 0`, which quietly made
 * the strict floor a no-op for every HOSTNAME target: url_check() can
 * only judge literal addresses, so the resolved-address callback is the ONLY
 * place a name pointing at 10.0.0.5 is ever seen. Keeping the strength choice
 * here — rather than at the call site — is what stops the two halves of the
 * same policy from disagreeing again. */
int hostgate_addr_check_floor(const char *ip_text) {
  return hostgate_addr_check(ip_text, floor_strict_now());
}

/* The strict RULESET without the DNS half. For a URL that is a match KEY
 * rather than a destination — url_override's `old_url` — resolvability is not
 * a safety property, and demanding it refuses exactly the overrides that
 * matter most: a repair usually exists BECAUSE the old host stopped
 * resolving. The literal-address and metadata-hostname rules still apply, so
 * an internal address cannot be smuggled in on that side either. */
int hostgate_url_check_strict_nodns(const char *url) {
  return url_check(url, 1);
}

int hostgate_host_check(const char *host, int strict) {
  if (!host || !*host) return HG_URL_BAD_HOST;
  if (metadata_hostname(host)) return HG_URL_PRIVATE;
  struct addrinfo hints, *res = NULL;
  memset(&hints, 0, sizeof hints);
  hints.ai_family   = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
    return HG_URL_BAD_HOST;              /* unresolvable: refuse to store it  */
  int bad = HG_URL_OK;
  for (struct addrinfo *ai = res; ai && bad == HG_URL_OK; ai = ai->ai_next) {
    char txt[64] = {0};
    if (ai->ai_family == AF_INET)
      inet_ntop(AF_INET, &((struct sockaddr_in *)ai->ai_addr)->sin_addr,
                txt, sizeof txt);
    else if (ai->ai_family == AF_INET6)
      inet_ntop(AF_INET6, &((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr,
                txt, sizeof txt);
    else continue;
    bad = hostgate_addr_check(txt, strict);
  }
  freeaddrinfo(res);
  return bad;
}

int hostgate_url_check_strict(const char *url) {
  int rc = url_check(url, 1);
  if (rc != HG_URL_OK) return rc;

  /* Caller-supplied URL: resolve it and judge EVERY answer, so a name that
   * points at 127.0.0.1 (or at a metadata address) is rejected at save time
   * rather than at fetch time. One DNS lookup on a config-write path is free;
   * doing this on the collector hot path would not be. */
  char host[HG_HOSTLEN];
  if (!hostgate_url_host(url, host, sizeof host)) return HG_URL_BAD_HOST;
  return hostgate_host_check(host, 1);
}

/* ── camera / media destination policy (see header) ───────────────────────── */

/* Unit tests serve fixture frames from 127.0.0.1; nothing else sets this.
 * There is deliberately no environment variable, config key or route for it
 * (JO_CAMERA_ALLOW_LAN was one, and was removed 2026-10-20). */
static int g_camera_test_lan;

void hostgate_camera_test_allow_lan(int on) { g_camera_test_lan = on ? 1 : 0; }

/* Always strict for camera destinations, except under a unit test's fixture
 * server — and strict even then unless JO_HTTP_BLOCK_PRIVATE=0 lowered the
 * floor (a fixture test sets both; strict is the default since 2026-11-12). */
static int camera_strict(void) {
  return floor_is_strict() || !g_camera_test_lan;
}

int hostgate_camera_addr_check(const char *ip_text) {
  return hostgate_addr_check(ip_text, camera_strict());
}

int hostgate_camera_url_check(const char *url, int resolve) {
  if (!url) return HG_URL_BAD_HOST;
  const char *sep = strstr(url, "://");
  if (!sep || sep == url) return HG_URL_BAD_SCHEME;
  for (const char *p = url; p < sep; p++)
    if (!isalnum((unsigned char)*p) && *p != '+' && *p != '-' && *p != '.')
      return HG_URL_BAD_SCHEME;
  char host[HG_HOSTLEN];
  if (!hostgate_url_host(url, host, sizeof host)) return HG_URL_BAD_HOST;
  if (metadata_hostname(host)) return HG_URL_PRIVATE;
  int strict = camera_strict();
  size_t hl = strlen(host);
  if (strict && (!strcmp(host, "localhost") ||
                 (hl > 10 && !strcmp(host + hl - 10, ".localhost"))))
    return HG_URL_PRIVATE;
  int rc = hostgate_addr_check(host, strict);
  if (rc != HG_URL_OK || !resolve) return rc;
  return hostgate_host_check(host, strict);
}

const char *hostgate_url_reason(int rc) {
  switch (rc) {
    case HG_URL_OK:         return "ok";
    case HG_URL_BAD_SCHEME: return "url must be http(s)";
    case HG_URL_BAD_HOST:   return "url host is missing or does not resolve";
    case HG_URL_PRIVATE:    return "url resolves to a private, loopback or "
                                   "link-local address";
    default:                return "url rejected";
  }
}

int hostgate_same_host(const char *a, const char *b) {
  char ha[HG_HOSTLEN], hb[HG_HOSTLEN];
  if (!hostgate_url_host(a, ha, sizeof ha)) return 0;
  if (!hostgate_url_host(b, hb, sizeof hb)) return 0;
  return strcmp(ha, hb) == 0;
}

int hostgate_pace_ms(const char *host) {
  if (!host || !*host) return 0;
  /* Before the first fetch nothing has read the config yet, and the table is
   * then empty: the source page said 0 for reddit.com instead of 30000. */
  cfg_once();
  char lc[HG_HOSTLEN];
  size_t n = strlen(host);
  if (n >= sizeof lc) return g_min_gap_ms;
  for (size_t i = 0; i <= n; i++) lc[i] = (char)tolower((unsigned char)host[i]);
  pthread_mutex_lock(&g_mu);
  int gap = gap_for_host(lc);
  pthread_mutex_unlock(&g_mu);
  return gap;
}
