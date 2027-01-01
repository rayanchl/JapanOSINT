#include "httpclient.h"
#include "catrust.h"
#include "url_override.h"
#include "evidence.h"
#include "content_change.h"
#include "hostgate.h"
#include "progress.h"   /* progress_http_begin/_end: no-op outside a search */
#include "../lib/jocore.h"   /* jo_strcasestr: strcasestr needs _GNU_SOURCE */
#include <stdio.h>
#include <curl/curl.h>
/* For the X509_V_ERR_* codes only — the verify result is how a TLS failure is
 * told apart from the three others it is routinely confused with (see
 * http_last_tls_cause in httpclient.h). OpenSSL's headers are always present
 * here; core/catrust.c says why. */
#include <openssl/x509.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include "lib/joenv.h"
#include <netdb.h>
#include <sys/socket.h>

/* A URL as it may appear in a log line: everything before the query string.
 * Keyed rows put credentials in the query (`apikey=`, `key=`, `api_key=`),
 * and these lines go to stderr, which ends up in container logs nobody treats
 * as a credential store: a transport error on a keyed Etherscan or Whale Alert
 * call printed the key (audit 2026-12-07,
 * docs/osintsaas-port-audit-2026-12-07.tsv). A key in the URL PATH (the
 * IPQualityScore form) is still the caller's to keep out of its own logs.
 * Use as `"%.*s%s", LOGURL(u)`. */
static int url_log_len(const char *u) {
  if (!u) return 0;
  size_t n = strcspn(u, "?#");
  return n > 400 ? 400 : (int)n;
}
static const char *url_log_str(const char *u) { return u ? u : ""; }
static const char *url_log_tail(const char *u) {
  return u && strpbrk(u, "?#") ? "?[query not logged]" : "";
}
/* Functions rather than inline ternaries: a caller passing a char ARRAY made
 * `(u) ? …` an always-true test, which -Waddress reports. */
#define LOGURL(u) url_log_len(u), url_log_str(u), url_log_tail(u)

/* `status`: the LAST HTTP status this host answered (0 = no exchange
 * completed). Kept for the per-finding provenance block (osint_dispatch.h),
 * which names the status the answer came with rather than "it worked". */
typedef struct { char *host; int requests; int ok; long status; } host_log;

struct http_client { CURLSH *share; host_log *hosts; int n_hosts, cap_hosts;
                     unsigned long long bytes_in; int requests;
                     http_memo *memo;   /* borrowed; see http_memo_new() */
                     /* One client may be handed to several threads (each
                      * uses its own curl share): the counters and the host
                      * log are written by all of them. */
                     pthread_mutex_t stat_mu;
                     /* A SESSION client's cookie jar (http_client_new_session):
                      * a share of its own holding cookies, DNS and TLS
                      * sessions, locked because the client may cross threads.
                      * NULL on every other client. In memory only, freed with
                      * the client. */
                     CURLSH *jar;
                     pthread_mutex_t jar_mu[CURL_LOCK_DATA_LAST]; };

/* Record one request's host (parsed from the effective URL) + outcome. */
static void log_host_locked(http_client *c, const char *url, long status, int hard) {
  if (!c || !url) return;
  /* One host parser (hostgate's): a private copy here kept `user:pass@` and
   * the IPv6 brackets, so a URL-embedded token was logged — and stored in the
   * fetch-failure record — as the host. */
  char host[256];
  if (!hostgate_url_host(url, host, sizeof host) || !host[0]) return;
  int ok = (!hard && status >= 200 && status < 400) ? 1 : 0;
  for (int i = 0; i < c->n_hosts; i++) {
    if (strcmp(c->hosts[i].host, host) == 0) {
      c->hosts[i].requests++;
      if (ok) c->hosts[i].ok = 1;
      c->hosts[i].status = hard ? 0 : status;
      return;
    }
  }
  if (c->n_hosts >= c->cap_hosts) {
    int nc = c->cap_hosts ? c->cap_hosts * 2 : 4;
    host_log *q = realloc(c->hosts, (size_t)nc * sizeof *q);
    if (!q) return;
    c->hosts = q; c->cap_hosts = nc;
  }
  c->hosts[c->n_hosts].host = strdup(host);
  c->hosts[c->n_hosts].requests = 1;
  c->hosts[c->n_hosts].ok = ok;
  c->hosts[c->n_hosts].status = hard ? 0 : status;
  c->n_hosts++;
}

static void log_host(http_client *c, const char *url, long status, int hard) {
  if (!c) return;
  pthread_mutex_lock(&c->stat_mu);
  log_host_locked(c, url, status, hard);
  pthread_mutex_unlock(&c->stat_mu);
}

void http_client_test_log_host(http_client *c, const char *url, long status) {
  log_host(c, url, status, 0);
}

int http_client_host_count(http_client *c) { return c ? c->n_hosts : 0; }

const char *http_client_host_at(http_client *c, int i,
                                int *out_requests, int *out_ok) {
  if (!c || i < 0 || i >= c->n_hosts) return NULL;
  if (out_requests) *out_requests = c->hosts[i].requests;
  if (out_ok)       *out_ok       = c->hosts[i].ok;
  return c->hosts[i].host;
}

long http_client_host_status(http_client *c, int i) {
  if (!c || i < 0 || i >= c->n_hosts) return 0;
  return c->hosts[i].status;
}

/* THERE IS NO RESPONSE-SIZE CEILING (the owner's decision of 2026-12-02,
 * "remove all limitation of response size"). It was a 64 MB default, then an
 * opt-in ($JO_HTTP_MAX_BODY, a per-source setting, a per-call
 * http_request_max); every form of it refused real datasets whose complete
 * answer is one large export. What is given up is stated, not hidden:
 * CURLOPT_ACCEPT_ENCODING "" makes libcurl inflate before on_data sees a
 * byte, so an upstream can make one worker hold as much as it cares to send,
 * and the only bound left is the request timeout and the machine's memory. */

/* Strict mode for ONE request on THIS thread, set by http_request_strict() and
 * restored when it returns (thread-local: several scheduler workers are inside
 * http_request() at once). It is for a destination somebody OTHER than the
 * collector author chose (an alert webhook, an image URL scraped from an
 * upstream item): the strict address ruleset applies to the URL and to the
 * connected address, and redirects are not followed at all, so a 302 cannot
 * walk the request somewhere the caller never judged. */
static __thread int g_strict_once;
/* With g_strict_once: 1 = redirects ARE followed (each hop re-judged by the
 * strict per-connection check), 0 = none followed. */
static __thread int g_strict_follow;

/* Where the last do_once() on this thread was told to go next, when it was
 * asked not to follow redirects (CURLINFO_REDIRECT_URL, always absolute). */
static __thread char g_redirect_url[2048];

/* A download cap for callers that are NOT reading a source: a webhook's
 * reply, a media file or a camera still whose URL a tenant or an upstream
 * chose. The owner's 2026-12-02 decision removed every limit on RESPONSES
 * FROM A SOURCE; it names uploads, the camera proxy and ffmpeg frame sizes as
 * not touched, and these three reads are of that kind. Thread-local and set
 * only around one call by http_download_cap_set(), so no source read on any
 * worker ever sees it. 0 = no cap (every source read). Enforced on the
 * DECOMPRESSED stream: an over-cap transfer aborts (returns short, so curl
 * fails the write) and the caller reads it as a failed fetch. */
static __thread size_t g_download_cap;

size_t http_download_cap_set(size_t cap) {
  size_t prev = g_download_cap;
  g_download_cap = cap;
  return prev;
}

typedef struct { char *buf; size_t len, cap; } sbuf;

/* The buffer grows by half again each time it fills. It grew by exactly each
 * chunk (16 KB from libcurl), so a 500 MB body was ~32,000 reallocs, each of
 * which may copy everything received so far (audit 2026-12-12). Half, not
 * double: no response size is capped, so the slack is kept to a third. */
static size_t on_data(void *ptr, size_t sz, size_t nm, void *ud) {
  size_t n = sz * nm;
  sbuf *b = (sbuf *)ud;
  if (g_download_cap && b->len + n > g_download_cap) return 0;
  if (b->len + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 16384;
    while (nc < b->len + n + 1) nc = nc > SIZE_MAX / 3 ? b->len + n + 1 : nc + nc / 2;
    char *p = realloc(b->buf, nc);
    if (!p) return 0;
    b->buf = p;
    b->cap = nc;
  }
  memcpy(b->buf + b->len, ptr, n);
  b->len += n;
  b->buf[b->len] = '\0';
  return n;
}

/* Per-connection SSRF re-check. libcurl calls this after the socket is
 * connected and before the request goes out — once per hop, so a 302 into
 * 169.254.169.254 (or a DNS answer that rebinds between our check and curl's
 * own resolve) is caught here rather than being followed. */
#if LIBCURL_VERSION_NUM >= 0x075000            /* 7.80.0: CURLOPT_PREREQFUNCTION */
/* The operator's egress proxy, as libcurl itself will use it: the proxy
 * variables in the process environment. Behind a proxy the connected peer
 * this callback sees is the PROXY, never the destination — and an egress
 * proxy commonly listens on loopback. Measured 2026-11-14 in this tree's own
 * cloud container: HTTPS_PROXY=http://127.0.0.1:<port>, and with private
 * addresses refused by default every fetch the engine made was aborted here
 * ("blocked connection to 127.0.0.1") in under a second, while the same run
 * with JO_HTTP_BLOCK_PRIVATE=0 stored 429 records. So a peer that is EXACTLY
 * a configured proxy endpoint — address AND port — is the operator's egress,
 * not a target. Matching the port matters: a collector URL whose name
 * resolves to the same loopback address on any other port (this server's own
 * API, a local database) is still refused. What this cannot judge is where
 * the proxy then connects: the destination's literal is still checked by
 * hostgate_url_check() before any socket opens, and resolving a name behind a
 * proxy is the proxy's job (as it was before strict became the default). */
#define EGRESS_PROXY_MAX 8
static struct { char ip[64]; int port; } g_egress[EGRESS_PROXY_MAX];
static int g_egress_n;
static pthread_once_t g_egress_once = PTHREAD_ONCE_INIT;

static void egress_add(const char *url) {
  if (!url || !*url) return;
  const char *h = strstr(url, "://");
  h = h ? h + 3 : url;
  const char *at = strchr(h, '@');                 /* user:pass@ */
  const char *slash = strchr(h, '/');
  if (at && (!slash || at < slash)) h = at + 1;
  char host[256]; int port = 1080;                 /* libcurl's proxy default */
  const char *end = h;
  if (*h == '[') {                                 /* [v6]:port */
    const char *rb = strchr(h, ']');
    if (!rb) return;
    snprintf(host, sizeof host, "%.*s", (int)(rb - h - 1), h + 1);
    end = rb + 1;
  } else {
    while (*end && *end != ':' && *end != '/') end++;
    snprintf(host, sizeof host, "%.*s", (int)(end - h), h);
  }
  if (*end == ':') port = atoi(end + 1);
  if (!host[0] || port <= 0 || port > 65535) return;
  struct addrinfo hints = {0}, *res = NULL;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, NULL, &hints, &res) != 0) return;
  for (struct addrinfo *ai = res; ai && g_egress_n < EGRESS_PROXY_MAX; ai = ai->ai_next) {
    char ip[64];
    if (getnameinfo(ai->ai_addr, ai->ai_addrlen, ip, sizeof ip, NULL, 0,
                    NI_NUMERICHOST) != 0) continue;
    int dup = 0;
    for (int i = 0; i < g_egress_n; i++)
      if (g_egress[i].port == port && !strcmp(g_egress[i].ip, ip)) dup = 1;
    if (dup) continue;
    snprintf(g_egress[g_egress_n].ip, sizeof g_egress[0].ip, "%s", ip);
    g_egress[g_egress_n++].port = port;
  }
  freeaddrinfo(res);
}

static void egress_init(void) {
  static const char *const VARS[] = {
    "https_proxy", "HTTPS_PROXY", "http_proxy", "HTTP_PROXY",
    "all_proxy", "ALL_PROXY", NULL };
  for (int i = 0; VARS[i]; i++) egress_add(getenv(VARS[i]));
}

static int is_egress_proxy(const char *ip, int port) {
  pthread_once(&g_egress_once, egress_init);
  if (!ip) return 0;
  for (int i = 0; i < g_egress_n; i++)
    if (g_egress[i].port == port && !strcmp(g_egress[i].ip, ip)) return 1;
  return 0;
}

static int on_prereq(void *ud, char *conn_primary_ip, char *conn_local_ip,
                     int conn_primary_port, int conn_local_port) {
  (void)conn_local_ip; (void)conn_local_port;
  /* The FLOOR as configured, not a hardcoded 0: strict by default since
   * 2026-11-12 (RFC1918/loopback refused unless JO_HTTP_BLOCK_PRIVATE=0 or the
   * call is http_request_service()), and a hostname is only ever caught here
   * (url_check() sees a name, not an address). The operator's egress proxy is
   * the one private peer that is not a target (above).
   * A non-NULL `ud` is http_request_strict(): the strict ruleset whatever the
   * floor is set to, so a name that rebinds to loopback/RFC1918 after the
   * caller's own check is refused here. */
  if (is_egress_proxy(conn_primary_ip, conn_primary_port)) return CURL_PREREQFUNC_OK;
  int bad = ud ? hostgate_addr_check(conn_primary_ip, 1)
               : hostgate_addr_check_floor(conn_primary_ip);
  if (bad != HG_URL_OK) {
    fprintf(stderr, "[http] blocked connection to %s (private/link-local)\n",
            conn_primary_ip ? conn_primary_ip : "?");
    return CURL_PREREQFUNC_ABORT;
  }
  return CURL_PREREQFUNC_OK;
}
#endif

void http_easy_harden(void *curl_easy) {
  CURL *e = (CURL *)curl_easy;
  if (!e) return;
  curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(e, CURLOPT_MAXREDIRS, 5L);
  /* Pin the protocol set on BOTH the initial request and the redirect chain.
   * Without REDIR_PROTOCOLS a 302 can walk an http(s) fetch into file:// or
   * scp:// — libcurl's redirect default has historically been permissive. */
#if LIBCURL_VERSION_NUM >= 0x075500            /* 7.85.0 */
  curl_easy_setopt(e, CURLOPT_PROTOCOLS_STR, "http,https");
  curl_easy_setopt(e, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
  curl_easy_setopt(e, CURLOPT_PROTOCOLS,
                   (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
  curl_easy_setopt(e, CURLOPT_REDIR_PROTOCOLS,
                   (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
#if LIBCURL_VERSION_NUM >= 0x075000
  curl_easy_setopt(e, CURLOPT_PREREQFUNCTION, on_prereq);
  curl_easy_setopt(e, CURLOPT_PREREQDATA, (void *)0);
#endif
  /* Supply the intermediates nine upstreams omit from their own handshake.
   * This ADDS links to the verification store; it cannot add a trust anchor
   * and does not touch VERIFYPEER or VERIFYHOST. See core/catrust.h. */
  catrust_install(e);
}

/* usleep() takes a 32-bit useconds_t and POSIX allows EINVAL past one second;
 * a 30 s Retry-After is 3e10 µs. */
/* libcurl's progress hook, used only to STOP: a non-zero return aborts the
 * transfer (CURLE_ABORTED_BY_CALLBACK). The cancel flag was read once, before
 * curl_easy_perform, so a run cancelled a second into a 120 s generation or a
 * slow upstream still held its connection — and its llama-server slot — to
 * the end. libcurl calls this about once a second while a transfer is idle. */
static int on_xfer_cancel(void *p, curl_off_t dt, curl_off_t dn,
                          curl_off_t ut, curl_off_t un) {
  (void)p; (void)dt; (void)dn; (void)ut; (void)un;
  return hostgate_cancelled();
}

static void sleep_ms(long ms) {
  if (ms <= 0) return;
  /* In slices, so a cancelled run does not sleep out a 30 s Retry-After. */
  while (ms > 0 && !hostgate_cancelled()) {
    long step = ms > 200 ? 200 : ms;
    struct timespec ts = { (time_t)(step / 1000), (long)(step % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
    ms -= step;
  }
}

/* Header names that must not follow a URL rewrite onto a different host. */
static int header_is_credential(const char *h) {
  static const char *N[] = { "authorization:", "proxy-authorization:",
                             "cookie:", "x-api-key:", "api-key:",
                             "x-auth-token:", "x-access-token:", NULL };
  for (int i = 0; N[i]; i++) {
    size_t l = strlen(N[i]);
    if (strncasecmp(h, N[i], l) == 0) return 1;
  }
  /* Anything shaped "<something>-key: " / "<something>-token: " too. */
  const char *colon = strchr(h, ':');
  if (!colon) return 0;
  char name[128];
  size_t nl = (size_t)(colon - h);
  if (nl >= sizeof name) return 0;
  for (size_t i = 0; i < nl; i++) name[i] = (char)tolower((unsigned char)h[i]);
  name[nl] = 0;
  /* "ocp-apim-subscription-key", "x-rapidapi-key", "hibp-api-key", "key"... */
  if (nl >= 3 && strcmp(name + nl - 3, "key") == 0) return 1;
  return strstr(name, "token") || strstr(name, "secret") ||
         strstr(name, "apikey") || strstr(name, "auth") ? 1 : 0;
}

static void curl_boot(void) { curl_global_init(CURL_GLOBAL_DEFAULT); }

/* pthread_once rather than a plain static flag: clients are created from
 * collector worker threads, and two of them hitting an unguarded flag can both
 * run curl_global_init(), which is not re-entrant. */
void http_client_global_init(void) {
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, curl_boot);
}

static CURLSH *share_new(void) {
  CURLSH *s = curl_share_init();
  if (s) {
    curl_share_setopt(s, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
    curl_share_setopt(s, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
    curl_share_setopt(s, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT);
  }
  return s;
}

/* ONE CONNECTION CACHE PER THREAD, NOT PER RUN.
 *
 * Every scheduled run made a client and every client its own curl share, so
 * nothing outlived a run: each run to a CKAN host that serves tens of
 * thousands of rows paid a new DNS lookup, TCP connect and TLS handshake
 * (audit 2026-12-12). The share (DNS cache, TLS sessions, open connections)
 * now belongs to the THREAD that makes the request and lives as long as it:
 * a scheduler worker that runs one row after another on the same host reuses
 * the connection. It is per thread, not per process, because libcurl does
 * not support one connection cache used by concurrent threads; within a
 * thread requests are sequential, so the share needs no lock callbacks. That
 * also holds when one client is handed to several threads: each request uses
 * the share of the thread it runs on. Freed when the thread exits.
 * Cookies are not shared (never were). $JO_HTTP_SHARE_PER_RUN=1 puts back a
 * share per client. */
static pthread_key_t g_share_key;
static int g_share_key_ok;
static void share_free(void *p) { if (p) curl_share_cleanup((CURLSH *)p); }
static void share_key_make(void) {
  g_share_key_ok = pthread_key_create(&g_share_key, share_free) == 0;
}
static int share_per_run(void) {
  return jo_env_int("JO_HTTP_SHARE_PER_RUN", 0, 0, 1) != 0;
}
static CURLSH *thread_share(void) {
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, share_key_make);
  if (!g_share_key_ok) return NULL;
  CURLSH *s = pthread_getspecific(g_share_key);
  if (!s && (s = share_new()) != NULL && pthread_setspecific(g_share_key, s) != 0) {
    curl_share_cleanup(s);
    s = NULL;
  }
  return s;
}

http_client *http_client_new(void) {
  http_client_global_init();
  http_client *c = calloc(1, sizeof *c);
  if (!c) return NULL;
  pthread_mutex_init(&c->stat_mu, NULL);
  if (share_per_run()) c->share = share_new();   /* else the thread's (thread_share) */
  return c;
}

/* ── SESSION CLIENTS: one in-memory cookie jar for one run ────────────────
 * See http_client_new_session() in httpclient.h. The jar is a curl share
 * with CURL_LOCK_DATA_COOKIE: every transfer made through this client reads
 * and writes the same cookie store, across redirects and across requests,
 * and nothing else can reach it. No CURLOPT_COOKIEJAR is ever set, so the
 * store is never written to disk; curl_share_cleanup() discards it.
 *
 * Connections are NOT shared here: libcurl does not support one connection
 * cache used by concurrent threads, and a session client may be handed to
 * several. DNS and TLS sessions are, under the locks below. */
static void jar_lock(CURL *h, curl_lock_data d, curl_lock_access a, void *u) {
  (void)h; (void)a;
  http_client *c = u;
  if ((int)d >= 0 && d < CURL_LOCK_DATA_LAST) pthread_mutex_lock(&c->jar_mu[d]);
}
static void jar_unlock(CURL *h, curl_lock_data d, void *u) {
  (void)h;
  http_client *c = u;
  if ((int)d >= 0 && d < CURL_LOCK_DATA_LAST) pthread_mutex_unlock(&c->jar_mu[d]);
}

http_client *http_client_new_session(void) {
  http_client *c = http_client_new();
  if (!c) return NULL;
  for (int i = 0; i < CURL_LOCK_DATA_LAST; i++) pthread_mutex_init(&c->jar_mu[i], NULL);
  CURLSH *s = curl_share_init();
  if (!s) { http_client_free(c); return NULL; }
  curl_share_setopt(s, CURLSHOPT_LOCKFUNC, jar_lock);
  curl_share_setopt(s, CURLSHOPT_UNLOCKFUNC, jar_unlock);
  curl_share_setopt(s, CURLSHOPT_USERDATA, c);
  if (curl_share_setopt(s, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE) != CURLSHE_OK) {
    /* A libcurl built without cookie support: a session client that cannot
     * hold a cookie must not pretend to be one. */
    curl_share_cleanup(s);
    http_client_free(c);
    return NULL;
  }
  curl_share_setopt(s, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
  curl_share_setopt(s, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
  c->jar = s;
  return c;
}

int http_client_is_session(const http_client *c) { return c && c->jar; }

void http_client_free(http_client *c) {
  if (!c) return;
  if (c->jar) {
    curl_share_cleanup(c->jar);           /* the cookies go with it */
    c->jar = NULL;
    for (int i = 0; i < CURL_LOCK_DATA_LAST; i++) pthread_mutex_destroy(&c->jar_mu[i]);
  }
  if (c->share) curl_share_cleanup(c->share);
  for (int i = 0; i < c->n_hosts; i++) free(c->hosts[i].host);
  free(c->hosts);
  pthread_mutex_destroy(&c->stat_mu);
  free(c);
}

/* PER-HOST USER-AGENT OVERRIDES.
 *
 * JO_USER_AGENT is deliberately descriptive and contactable, which is the
 * documented remedy for a host that blocklists anonymous clients (httpclient.h
 * records the ReliefWeb case). A few hosts have the opposite policy: their bot
 * filter matches on a SUBSTRING of the agent and refuses anything containing
 * it, regardless of how honest the rest of the string is.
 *
 * data.humdata.org (OCHA HDX) is one. Measured against
 * /api/3/action/package_search:
 *
 *     "JapanOSINT/1.0 (+https://github.com/RCorp/OSINTsaas; …)"  406
 *     "JapanOSINT/1.0"                                            406
 *     "OSINT/1.0"                                                 406
 *     "Japan"                                                     200
 *     "curl/8.5.0"                                                200
 *     no User-Agent at all                                        200
 *
 * The blocked token is "OSINT" — which our repo URL also contains, so even
 * renaming the product was not enough on its own. The response is
 * 406 {"error":"Blocked due to bot activity."}, so all 20 afr-hdx-* sources
 * fetched nothing on every scheduled run.
 *
 * The override is therefore NOT browser spoofing, which httpclient.h rules out
 * and which is not needed here anyway: the replacement still names the client,
 * still says what it is, and still offers a contact route. It only avoids the
 * one token their filter rejects.
 *
 * Scoped per host on purpose. Changing JO_USER_AGENT globally would silently
 * re-open every source verified under the current agent — batch 19's 1,692
 * rows were re-probed specifically "under the engine's own request conditions"
 * — so a host-specific problem gets a host-specific answer.
 *
 * Since 2026-10-21 every per-host agent lives in core/host_agents.def, and a
 * listed host's agent wins over a caller-supplied "User-Agent:" (the request
 * builder below drops the caller's), so a row's own header1= now applies to
 * hosts NOT in the table only. */
/* THE per-host agent table: core/host_agents.def, also read by
 * tools/probe_hp_batch.py. One X-macro file, three expansions. */
typedef enum {
#define HOST_AGENT_KIND(k, s) k,
#define HOST_AGENT(h, k)
#include "core/host_agents.def"
#undef HOST_AGENT
#undef HOST_AGENT_KIND
  HA__COUNT
} host_agent_kind;

static const char *const HOST_AGENT_STRING[HA__COUNT] = {
#define HOST_AGENT_KIND(k, s) [k] = s,
#define HOST_AGENT(h, k)
#include "core/host_agents.def"
#undef HOST_AGENT
#undef HOST_AGENT_KIND
};

static const char *const HOST_AGENT_NAME[HA__COUNT] = {
#define HOST_AGENT_KIND(k, s) [k] = #k,
#define HOST_AGENT(h, k)
#include "core/host_agents.def"
#undef HOST_AGENT
#undef HOST_AGENT_KIND
};

static const struct { const char *host; host_agent_kind kind; } HOST_AGENTS[] = {
#define HOST_AGENT_KIND(k, s)
#define HOST_AGENT(h, k) { h, k },
#include "core/host_agents.def"
#undef HOST_AGENT
#undef HOST_AGENT_KIND
};

/* THE per-host consent-cookie table: core/host_cookies.def, also read by
 * tools/jo_http.py. The terminating { NULL } keeps an empty table legal C.
 * JO_TEST_HOST_COOKIES lets a unit test that #includes this file add rows
 * (tests/unit/test_http_session.c), because the shipped table may be empty. */
static const struct { const char *host, *name, *value; } HOST_COOKIES[] = {
#define HOST_COOKIE(h, n, v) { h, n, v },
#include "core/host_cookies.def"
#ifdef JO_TEST_HOST_COOKIES
  JO_TEST_HOST_COOKIES
#endif
#undef HOST_COOKIE
  { NULL, NULL, NULL }
};

/* Sent beside HA_BROWSER's agent: www.bls.gov needs the Sec-Fetch-* headers,
 * not just the agent. The caller's own Accept is kept — the NOAA hosts answer
 * an HTML Accept with a 202 challenge page. */
static const char *const BROWSER_EXTRA_HEADERS[] = {
  "Accept-Language: en-US,en;q=0.9",
  "Sec-Fetch-Dest: document",
  "Sec-Fetch-Mode: navigate",
  "Sec-Fetch-Site: none",
  "Upgrade-Insecure-Requests: 1",
  NULL };

/* The entry for `url`'s host, or -1. Exact host match on the authority
 * without :port: "data.humdata.org.evil.example" must not inherit an entry,
 * and neither may a path that merely contains a listed name. */
static int host_agent_index(const char *url) {
  if (!url) return -1;
  const char *h = strstr(url, "://");
  if (!h) return -1;
  h += 3;
  size_t n = strcspn(h, "/?#");
  const char *colon = memchr(h, ':', n);
  if (colon) n = (size_t)(colon - h);
  for (size_t i = 0; i < sizeof HOST_AGENTS / sizeof *HOST_AGENTS; i++)
    if (strlen(HOST_AGENTS[i].host) == n && strncasecmp(h, HOST_AGENTS[i].host, n) == 0)
      return (int)i;
  return -1;
}

/* The next core/host_cookies.def entry for `url`'s host at or after `from`,
 * or -1. The same exact-host match as host_agent_index(). */
static int host_cookie_next(const char *url, int from) {
  if (!url || from < 0) return -1;
  const char *h = strstr(url, "://");
  if (!h) return -1;
  h += 3;
  size_t n = strcspn(h, "/?#");
  const char *colon = memchr(h, ':', n);
  if (colon) n = (size_t)(colon - h);
  for (int i = from; HOST_COOKIES[i].host; i++)
    if (strlen(HOST_COOKIES[i].host) == n && strncasecmp(h, HOST_COOKIES[i].host, n) == 0)
      return i;
  return -1;
}

/* Put `url`'s host cookies (core/host_cookies.def) into this transfer's
 * cookie engine — host-only, path "/", no expiry — so they go to that host
 * and, after a redirect, to no other. Enabling the engine (CURLOPT_COOKIEFILE
 * "", which reads no file) is per handle, or the session's jar when the
 * handle has one. Returns how many were set. */
static int host_cookies_apply(CURL *e, const char *url) {
  int n = 0;
  for (int i = host_cookie_next(url, 0); i >= 0; i = host_cookie_next(url, i + 1)) {
    const char *h = HOST_COOKIES[i].host, *nm = HOST_COOKIES[i].name,
               *val = HOST_COOKIES[i].value;
    if (!h || !nm || !val) break;
    if (!n) curl_easy_setopt(e, CURLOPT_COOKIEFILE, "");
    char line[1024];
    /* Netscape format: domain, include-subdomains, path, secure, expiry,
     * name, value. */
    int w = snprintf(line, sizeof line, "%s\tFALSE\t/\tFALSE\t0\t%s\t%s", h, nm, val);
    if (w <= 0 || (size_t)w >= sizeof line) continue;
    curl_easy_setopt(e, CURLOPT_COOKIELIST, line);
    n++;
  }
  return n;
}

/* ── SEC_CONTACT: a credential the User-Agent is built from ──────────────────
 * HA_SEC's table string carries a %CONTACT% placeholder. The value comes from
 * $SEC_CONTACT_UA (a full agent string, kept for compatibility, wins) else
 * $SEC_CONTACT — an address or a full agent string — which keysapi mirrors
 * from data/api-keys.json into the environment at boot and on every PUT, so
 * the Keys screen and the environment resolve through one getenv. */
int http_contact_check(const char *v, const char **why) {
  static const char *w;
  if (!why) why = &w;
  if (!v || !*v) { *why = "empty"; return -1; }
  size_t n = strlen(v);
  if (n > 256) { *why = "longer than 256 characters"; return -1; }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)v[i];
    if (c < 0x20 || c == 0x7f) {
      *why = "contains a control character (CR/LF would inject a header)";
      return -1;
    }
  }
  for (size_t i = 0; i < n; i++) {
    if (v[i] != '@') continue;
    size_t l = i, r = i + 1;
    while (l > 0 && (isalnum((unsigned char)v[l - 1]) || strchr("._%+-", v[l - 1]))) l--;
    while (r < n && (isalnum((unsigned char)v[r]) || strchr(".-", v[r]))) r++;
    if (l == i) continue;                       /* no local part */
    const char *dom = v + i + 1;
    size_t dl = r - (i + 1);
    const char *dot = dl ? memchr(dom, '.', dl) : NULL;
    if (dl >= 3 && dot && dot != dom && dom[dl - 1] != '.') return 0;
  }
  *why = "must contain an e-mail address (user@example.org) - SEC refuses a "
         "User-Agent without one";
  return -1;
}

static const char *trim_span(const char *v, size_t *len) {
  while (*v && isspace((unsigned char)*v)) v++;
  size_t n = strlen(v);
  while (n && isspace((unsigned char)v[n - 1])) n--;
  *len = n;
  return v;
}

int http_contact_ua(char *buf, size_t cap, const char **why) {
  static const char *w;
  if (!why) why = &w;
  const char *full = getenv("SEC_CONTACT_UA"), *val = getenv("SEC_CONTACT");
  int from_full = full && *full;
  const char *src = from_full ? full : val;
  if (!src || !*src) { *why = "SEC_CONTACT is not configured"; return -1; }
  size_t n; const char *t = trim_span(src, &n);
  char tmp[300];
  if (n == 0 || n >= sizeof tmp) { *why = n ? "longer than 256 characters" : "empty"; return -1; }
  memcpy(tmp, t, n); tmp[n] = 0;
  if (http_contact_check(tmp, why) != 0) return -1;
  int bare = !from_full && !strpbrk(tmp, " \t()/");
  if (bare) snprintf(buf, cap, "JapanOSINT/1.0 research (%s)", tmp);
  else snprintf(buf, cap, "%s", tmp);
  return 0;
}

static __thread char g_ua_buf[400];
static __thread const char *g_cred_refusal;

/* The credential a kind needs before it may be used, or NULL. */
static const char *host_agent_credential(host_agent_kind k) {
  return k == HA_SEC ? "SEC_CONTACT" : NULL;
}

/* The agent a kind puts on the wire; NULL when the kind needs a credential
 * that is not (validly) configured. One function, because a kind whose string
 * an operator supplies must resolve the same way wherever it is read — the
 * table dump, the override accessor and the request builder. */
static const char *host_agent_ua(host_agent_kind k) {
  if (host_agent_credential(k)) {
    if (http_contact_ua(g_ua_buf, sizeof g_ua_buf, NULL) != 0) return NULL;
    return g_ua_buf;
  }
  return HOST_AGENT_STRING[k];
}

const char *http_host_needs_credential(const char *url) {
  int i = host_agent_index(url);
  if (i < 0) return NULL;
  host_agent_kind k = HOST_AGENTS[i].kind;
  const char *c = host_agent_credential(k);
  return (c && !host_agent_ua(k)) ? c : NULL;
}

const char *http_credential_refusal(void) { return g_cred_refusal; }
void http_credential_refusal_reset(void) { g_cred_refusal = NULL; }

int http_browser_host(const char *url) {
  int i = host_agent_index(url);
  return i >= 0 && HOST_AGENTS[i].kind == HA_BROWSER;
}

const char *http_ua_override(const char *url) {
  int i = host_agent_index(url);
  return i >= 0 ? host_agent_ua(HOST_AGENTS[i].kind) : NULL;
}

void http_host_agents_dump(FILE *out) {
  fprintf(out, "host\tkind\tuser_agent\textra_headers\n");
  for (size_t i = 0; i < sizeof HOST_AGENTS / sizeof *HOST_AGENTS; i++) {
    host_agent_kind k = HOST_AGENTS[i].kind;
    const char *ua = host_agent_ua(k);
    if (ua) fprintf(out, "%s\t%s\t%s\t", HOST_AGENTS[i].host, HOST_AGENT_NAME[k], ua);
    else    fprintf(out, "%s\t%s\t(unset: %s)\t", HOST_AGENTS[i].host,
                    HOST_AGENT_NAME[k], host_agent_credential(k));
    if (k == HA_BROWSER)
      for (const char *const *x = BROWSER_EXTRA_HEADERS; *x; x++)
        fprintf(out, "%s%s", x == BROWSER_EXTRA_HEADERS ? "" : " | ", *x);
    fputc('\n', out);
  }
}

/* ── Retry-After ────────────────────────────────────────────────────────────
 * The retry loop below used to answer every 429/503 with 250·2^n ms (capped at
 * 4 s) and never looked at Retry-After, so a server that said "come back in
 * 120 s" got up to `retries` more requests inside a few seconds — each one a
 * fresh 429, and each one lengthening the ban on the shared IP for every other
 * collector on that host.
 *
 * Now: the header is parsed in both of RFC 9110's forms (delta-seconds and an
 * HTTP-date — curl_getdate() reads all three date spellings). A delay within
 * HTTP_RETRY_AFTER_MAX_MS and within the caller's own timeout is slept before
 * the retry; a longer one is NOT retried, and the 429/503 is returned for the
 * caller to report. Either way the delay is recorded in the host gate
 * (hostgate_penalize) so every other fetch to that host backs off too. */
#define HTTP_RETRY_AFTER_MAX_MS 30000

/* Retry-After value -> milliseconds from `now`, or -1 when the value is
 * neither form. A date in the past is 0 ("now"). Bounded to a day so the
 * arithmetic cannot overflow on a hostile value. */
static long retry_after_parse_ms(const char *v, time_t now) {
  if (!v) return -1;
  while (*v == ' ' || *v == '\t') v++;
  size_t n = strlen(v);
  while (n && (v[n - 1] == ' ' || v[n - 1] == '\t' || v[n - 1] == '\r' ||
               v[n - 1] == '\n')) n--;
  if (n == 0 || n >= 128) return -1;
  char buf[128];
  memcpy(buf, v, n);
  buf[n] = 0;
  const long day_ms = 86400L * 1000L;
  int digits = 1;
  for (size_t i = 0; i < n; i++) if (!isdigit((unsigned char)buf[i])) { digits = 0; break; }
  if (digits) {
    if (n > 6) return day_ms;               /* > 999,999 s: clamp, no overflow */
    long s = strtol(buf, NULL, 10);
    return s * 1000L > day_ms ? day_ms : s * 1000L;
  }
  time_t t = curl_getdate(buf, NULL);
  if (t == (time_t)-1) return -1;
  if (t <= now) return 0;
  double d = difftime(t, now) * 1000.0;
  return d > (double)day_ms ? day_ms : (long)d;
}

/* What to do with a response's Retry-After: -2 not applicable (no header, or
 * a status it does not govern here), -1 do not retry (longer than we will
 * wait), else the milliseconds to sleep before retrying. */
static long retry_after_decision(long status, long ra_ms, int timeout_ms) {
  if (ra_ms < 0 || (status != 429 && status != 503)) return -2;
  long bound = HTTP_RETRY_AFTER_MAX_MS;
  if (timeout_ms > 0 && timeout_ms < bound) bound = timeout_ms;
  return ra_ms > bound ? -1 : ra_ms;
}

typedef struct { long retry_after_ms; int content_range; } hdr_state;

/* Sees every header of every hop. A status line starts a new response, so a
 * Retry-After from a redirect hop cannot leak onto the final one. */
static size_t on_header(char *buf, size_t sz, size_t nm, void *ud) {
  size_t n = sz * nm;
  hdr_state *h = (hdr_state *)ud;
  if (n >= 5 && strncmp(buf, "HTTP/", 5) == 0) {
    h->retry_after_ms = -1; h->content_range = 0; return n;
  }
  /* A Content-Range makes a 206 a byte slice (http_status_complete()). */
  static const char CR[] = "content-range:";
  if (n >= sizeof CR - 1 && strncasecmp(buf, CR, sizeof CR - 1) == 0) h->content_range = 1;
  static const char K[] = "retry-after:";
  if (n > sizeof K - 1 && n < 256 && strncasecmp(buf, K, sizeof K - 1) == 0) {
    char v[256];
    memcpy(v, buf + sizeof K - 1, n - (sizeof K - 1));
    v[n - (sizeof K - 1)] = 0;
    h->retry_after_ms = retry_after_parse_ms(v, time(NULL));
  }
  return n;
}

/* What the last do_once() on THIS thread failed on — see
 * http_last_transport_error() in httpclient.h. Thread-local because the one
 * caller that reads it (the LLM worker) reads it on the thread that fetched. */
static __thread int g_last_te = HTTP_TE_NONE;

int http_last_transport_error(void) { return g_last_te; }

/* Which TLS failure, if the last attempt was one — see httpclient.h. Same
 * thread-local reasoning as g_last_te. */
static __thread int g_last_tls = HTTP_TLS_NONE;
int http_last_tls_cause(void) { return g_last_tls; }

static __thread char g_last_eff_host[256];
const char *http_last_effective_host(void) { return g_last_eff_host; }
/* Both are per-THREAD and a scheduler worker outlives the run it is on, so a
 * run that made no request used to read the previous source's cause back out
 * of them and print it in its own fetch-failure notice. The scheduler clears
 * them at the start of every run. */
void http_reset_last_error(void) { g_last_te = HTTP_TE_NONE; g_last_tls = HTTP_TLS_NONE; }

const char *http_tls_cause_name(int cause) {
  switch (cause) {
    case HTTP_TLS_NO_LOCAL_ISSUER:   return "no_local_issuer";
    case HTTP_TLS_EXPIRED:           return "expired";
    case HTTP_TLS_NOT_YET_VALID:     return "not_yet_valid";
    case HTTP_TLS_HOSTNAME_MISMATCH: return "hostname_mismatch";
    case HTTP_TLS_SELF_SIGNED:       return "self_signed";
    case HTTP_TLS_REVOKED:           return "revoked";
    case HTTP_TLS_UNRECOGNIZED_NAME: return "unrecognized_name";
    case HTTP_TLS_HANDSHAKE:         return "handshake";
    case HTTP_TLS_NONE:              return "none";
    default:                         return "other";
  }
}

const char *http_tls_cause_label(int cause) {
  switch (cause) {
    case HTTP_TLS_NO_LOCAL_ISSUER:
      return "the certificate chain could not be completed — no client here "
             "could find the certificate that SIGNED this one, which usually "
             "means the server sent its leaf without the intermediate";
    case HTTP_TLS_EXPIRED:
      return "the server's certificate has expired";
    case HTTP_TLS_NOT_YET_VALID:
      return "the server's certificate is not valid yet, so either it was "
             "issued for a later date or this machine's clock is wrong";
    case HTTP_TLS_HOSTNAME_MISMATCH:
      return "the certificate is valid but is for a different hostname, so "
             "this row is asking the wrong name";
    case HTTP_TLS_SELF_SIGNED:
      return "the certificate is self-signed, so no public CA vouches for it";
    case HTTP_TLS_REVOKED:
      return "the issuing CA has revoked the certificate";
    case HTTP_TLS_UNRECOGNIZED_NAME:
      return "the server answered the TLS handshake with \"unrecognized "
             "name\": it does not serve this hostname at all, so no "
             "certificate was ever offered";
    case HTTP_TLS_HANDSHAKE:
      return "the TLS handshake was refused before any certificate was "
             "judged — a protocol version, cipher or security-level mismatch";
    case HTTP_TLS_OTHER:
      return "the certificate failed verification for a reason this build "
             "does not name separately";
    default:
      return "";
  }
}

const char *http_tls_cause_remedy(int cause) {
  switch (cause) {
    case HTTP_TLS_NO_LOCAL_ISSUER:
      /* The one cause that is usually OURS to fix, and the one that was
       * mislabelling 24 live hosts as untrustworthy until 2026-10-21. */
      return "this is the fixable one and it is not a trust problem: read the "
             "leaf's AIA CA-Issuers extension, fetch that intermediate, verify "
             "it against the SYSTEM root store, and add it to "
             "native/data/tls/extra-intermediates.pem with its provenance "
             "(core/catrust.c loads it for the engine and tools/jo_tls.py for "
             "the tools). An entry there can COMPLETE a chain and never ANCHOR "
             "one, which tests/unit/test_catrust.c enforces";
    case HTTP_TLS_EXPIRED:
    case HTTP_TLS_NOT_YET_VALID:
      return "nothing here can fix this: it is the upstream's certificate, or "
             "this machine's clock. Check the clock first, then re-run — an "
             "expiry is often fixed within hours";
    case HTTP_TLS_HOSTNAME_MISMATCH:
      return "re-point the row at the name the certificate carries; this is "
             "how www.ip.kyusan-u.ac.jp resolved to www.kyusan-u.ac.jp and "
             "matrix.kde.org to kde.modular.im. Do NOT stop checking the "
             "hostname — that is the one route to this host nobody should take";
    case HTTP_TLS_SELF_SIGNED:
      return "a self-signed certificate cannot be completed by an "
             "intermediate, so extra-intermediates.pem is the wrong lever: "
             "record the row as unreachable rather than widening trust";
    case HTTP_TLS_REVOKED:
      return "a revoked certificate is a decision by the CA; record the row as "
             "unreachable and do not work around it";
    case HTTP_TLS_UNRECOGNIZED_NAME:
      /* Named apart from HTTP_TLS_HANDSHAKE because that remedy points at a
       * cipher security level, and a knob that cannot move is worse than no
       * remedy at all. Measured 2026-10-23: dataverse.openscholar.org and
       * nesstar.statssa.gov.za — the two hosts docs/tls-intermediates-
       * 2026-10-21.md records as "genuinely unreachable, an SNI mismatch" —
       * both answer CURLE 35 `tlsv1 unrecognized name`, and no cipher or
       * trust change reaches that. */
      return "the host is not serving this name: find the name it does serve "
             "and re-point the row, or record it as unreachable. Neither a "
             "cipher level nor a trust change reaches this — there is no "
             "certificate in the exchange to fix";
    case HTTP_TLS_HANDSHAKE:
      return "no certificate was judged, so this is not about trust: compare "
             "against tools/jo_tls.py, which lowers OpenSSL's CIPHER SECURITY "
             "LEVEL (verification and hostname checking stay on) and reaches "
             "hosts the default context refuses — yamaguchi-opendata.jp is the "
             "measured case. Behind an egress proxy a handshake reset can be "
             "the TUNNEL closing, not the host refusing: check the proxy's own "
             "relay-failure log and re-read from another network before "
             "changing anything";
    case HTTP_TLS_OTHER:
      return "read the libcurl message on the [http] line above: \"no local "
             "issuer\", \"expired\", \"hostname mismatch\" and \"self-signed\" "
             "are four findings with four remedies";
    default:
      return "";
  }
}

/* The verify result is the discriminator; the message text is the fallback for
 * the cases it cannot express (see httpclient.h). `msg` may be empty. */
static int tls_cause_of(CURLcode rc, long verify, const char *msg) {
  switch (verify) {
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT:
    case X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE:
      return HTTP_TLS_NO_LOCAL_ISSUER;
    case X509_V_ERR_CERT_HAS_EXPIRED:
    case X509_V_ERR_CRL_HAS_EXPIRED:
      return HTTP_TLS_EXPIRED;
    case X509_V_ERR_CERT_NOT_YET_VALID:
    case X509_V_ERR_CRL_NOT_YET_VALID:
      return HTTP_TLS_NOT_YET_VALID;
    case X509_V_ERR_HOSTNAME_MISMATCH:
      return HTTP_TLS_HOSTNAME_MISMATCH;
    case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT:
    case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
      return HTTP_TLS_SELF_SIGNED;
    case X509_V_ERR_CERT_REVOKED:
      return HTTP_TLS_REVOKED;
    default: break;
  }
  /* No verify result to read. A hostname mismatch arrives this way on some
   * backends, and `strcasestr` is jo_strcasestr in this tree for the reason
   * CLAUDE.md gives (glibc declares strcasestr only under _GNU_SOURCE). */
  if (msg && msg[0]) {
    /* The two spellings libcurl actually uses: "no alternative certificate
     * subject name matches target host name 'x'" and "certificate subject name
     * 'x' does not match target host name 'y'". A bare "hostname" is NOT in
     * this list on purpose — it appears in resolver and proxy messages that
     * have nothing to do with a certificate, and an over-broad alternative in
     * a classifier is how this tree has twice filed one finding as another. */
    if (jo_strcasestr(msg, "subject name") || jo_strcasestr(msg, "subjectAltName")
        || jo_strcasestr(msg, "host name"))
      return HTTP_TLS_HOSTNAME_MISMATCH;
    if (jo_strcasestr(msg, "local issuer")) return HTTP_TLS_NO_LOCAL_ISSUER;
    if (jo_strcasestr(msg, "expired"))      return HTTP_TLS_EXPIRED;
    if (jo_strcasestr(msg, "self signed") || jo_strcasestr(msg, "self-signed"))
      return HTTP_TLS_SELF_SIGNED;
    /* OpenSSL alert 112, which libcurl reports as "tlsv1 unrecognized name"
     * inside CURLE 35. It is not a certificate verdict and wants the opposite
     * remedy from a cipher mismatch — see http_tls_cause_remedy. */
    if (jo_strcasestr(msg, "unrecognized name")) return HTTP_TLS_UNRECOGNIZED_NAME;
  }
  /* A refusal before verification has no certificate verdict at all, so it is
   * not a trust finding and must not be reported as one. */
  if (rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_SSL_CIPHER)
    return HTTP_TLS_HANDSHAKE;
  return HTTP_TLS_OTHER;
}

/* OpenAlex, measured 2026-11-16: an unkeyed request "shares one free daily
 * budget ($0.10) with everyone on your network's IP address" — the API's own
 * `meta.notice`, with `x-ratelimit-remaining: 3` of 1,000 on the reading that
 * carried it — and the same notice names the remedy: "add api_key=YOUR_KEY to
 * your requests". So when the operator has set $OPENALEX_API_KEY, every
 * request to api.openalex.org carries it; unset, nothing changes at all.
 *
 * It is a host rule rather than a `key_env` on each row because key_env GATES
 * (a row without its key stores a needs-credential notice and fetches
 * nothing), and these ~170 rows work without one — just on a budget shared
 * with strangers. An optional key must not turn a working row into a gated
 * one. Returns a malloc'd URL, or NULL for "send it as written" (other host,
 * no key, a URL that already carries api_key, or a key with a character that
 * could not be a key). The host test is exact, so the key never reaches
 * another server, including a url-override's target.
 *
 * $JO_CONTACT_MAILTO rides the same path for api.openalex.org and
 * api.crossref.org: see the note inside. */
/* Is `url` exactly https://<host>, followed by a path, a query or nothing? */
static int url_is_https_host(const char *url, const char *host) {
  if (strncmp(url, "https://", 8) != 0) return 0;
  size_t n = strlen(host);
  if (strncmp(url + 8, host, n) != 0) return 0;
  char after = url[8 + n];
  return after == '/' || after == '?' || after == 0;
}

/* Append `name=value` to `url`'s query, before any fragment. malloc'd. */
static char *url_add_param(const char *url, const char *name, const char *value) {
  const char *frag = strchr(url, '#');
  size_t base = frag ? (size_t)(frag - url) : strlen(url);
  size_t cap = strlen(url) + strlen(name) + strlen(value) + 4;
  char *out = malloc(cap);
  if (!out) return NULL;
  snprintf(out, cap, "%.*s%c%s=%s%s", (int)base, url,
           memchr(url, '?', base) ? '&' : '?', name, value, frag ? frag : "");
  return out;
}

static int url_has_param(const char *url, const char *name) {
  char pat[48];
  snprintf(pat, sizeof pat, "?%s=", name);
  if (strstr(url, pat)) return 1;
  pat[0] = '&';
  return strstr(url, pat) != NULL;
}

/* A value safe to put in a query string unescaped: a key, or an address. No
 * `&`, `=`, `#`, `%`, space or control byte can pass, so a variable cannot
 * smuggle a second parameter onto the request. */
static int optional_value_ok(const char *v, int allow_at) {
  if (!v || !*v || strlen(v) > 200) return 0;
  for (const char *p = v; *p; p++)
    if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') ||
          (*p >= 'A' && *p <= 'Z') || *p == '-' || *p == '_' || *p == '.' ||
          (allow_at && (*p == '@' || *p == '+'))))
      return 0;
  return 1;
}

char *http_optional_key_url(const char *url) {
  if (!url) return NULL;
  int openalex = url_is_https_host(url, "api.openalex.org");
  int crossref = url_is_https_host(url, "api.crossref.org");
  if (!openalex && !crossref) return NULL;
  char *out = NULL;
  /* The operator's contact address for the two scholarly APIs that run a
   * "polite pool" keyed on one. It lived in eleven committed row URLs until
   * 2026-11-24 — a personal address in the repository, sent by every clone.
   * It is the DEPLOYMENT's to state now: unset, the requests are anonymous. */
  const char *mail = getenv("JO_CONTACT_MAILTO");
  if (optional_value_ok(mail, 1) && strchr(mail, '@') &&
      !url_has_param(url, "mailto"))
    out = url_add_param(url, "mailto", mail);
  if (openalex) {
    const char *key = jo_getenv("OPENALEX_API_KEY");   /* a workspace key first (lib/joenv.c) */
    const char *cur = out ? out : url;
    if (optional_value_ok(key, 0) && !url_has_param(cur, "api_key")) {
      char *k = url_add_param(cur, "api_key", key);
      if (k) { free(out); out = k; }
    }
  }
  return out;
}

static int do_once(http_client *c, const char *method, const char *url,
                   const char *const *headers, const char *body,
                   size_t body_len, int timeout_ms, http_response *out,
                   long *retry_after_ms, int nofollow) {
  *retry_after_ms = -1;
  g_redirect_url[0] = 0;
  g_last_te = HTTP_TE_OTHER;            /* every early refusal below is "other" */
  g_last_tls = HTTP_TLS_NONE;           /* nothing below this is a TLS verdict */
  /* Defensive: a NULL client/method/url must never segfault the process.
   * On-demand runs (e.g. dataapi_layer) may invoke an HTTP-backed collector
   * without a client wired up; treat that as a hard failure (rc=1 → caller
   * degrades to empty) rather than dereferencing NULL. */
  if (!c || !method || !url) { out->status = 0; out->body = NULL; out->body_len = 0; return 1; }
  /* Scheme + literal-host SSRF floor. Refusing here (rather than letting curl
   * dial) is what stops file:/gopher: and the cloud metadata range from ever
   * being reachable through a collector URL, an LLM-proposed override, or a
   * redirect target we were handed. */
  { int gk = g_strict_once ? hostgate_url_check_strict(url)
                           : hostgate_url_check(url);
    if (gk != HG_URL_OK) {
      fprintf(stderr, "[http] refused %.*s%s: %s\n", LOGURL(url), hostgate_url_reason(gk));
      out->status = 0; out->body = NULL; out->body_len = 0; return 1;
    } }
  CURL *e = curl_easy_init();
  if (!e) return 1;
  sbuf b = {0};
  struct curl_slist *hl = NULL;
  /* One precedence for every caller: a host in core/host_agents.def gets the
   * table's agent whatever User-Agent the caller set; any other host keeps a
   * caller's header, else JO_USER_AGENT. */
  int ha = host_agent_index(url);
  int sent_range = 0;          /* a caller's own byte Range: see range_slice */
  for (const char *const *h = headers; h && *h; ++h) {
    if (!strncasecmp(*h, "Range:", 6)) sent_range = 1;
    if (ha >= 0 && !strncasecmp(*h, "User-Agent:", 11)) continue;
    hl = curl_slist_append(hl, *h);
  }
  if (ha >= 0 && HOST_AGENTS[ha].kind == HA_BROWSER)
    for (const char *const *h = BROWSER_EXTRA_HEADERS; *h; ++h) hl = curl_slist_append(hl, *h);

  /* An OPTIONAL per-host query credential, applied only on the wire: `url`
   * stays keyless for every log line, the evidence hook and the host log, so
   * the key cannot leak through any of them. See http_optional_key_url(). */
  char *keyed = http_optional_key_url(url);
  curl_easy_setopt(e, CURLOPT_URL, keyed ? keyed : url);   /* libcurl copies it */
  free(keyed);
  curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, on_data);
  curl_easy_setopt(e, CURLOPT_WRITEDATA, &b);
  hdr_state hs = { -1, 0 };
  curl_easy_setopt(e, CURLOPT_HEADERFUNCTION, on_header);
  curl_easy_setopt(e, CURLOPT_HEADERDATA, &hs);
  /* curl_easy_strerror() gives the CLASS ("SSL peer certificate or SSH remote
   * key was not OK"); the error buffer gives the sentence that names which
   * ("unable to get local issuer certificate"). Both are logged, because the
   * first is stable and the second is what tells four TLS findings apart. */
  char ebuf[CURL_ERROR_SIZE];
  ebuf[0] = 0;
  curl_easy_setopt(e, CURLOPT_ERRORBUFFER, ebuf);
  http_easy_harden(e);
  if (nofollow) curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 0L);
#if LIBCURL_VERSION_NUM >= 0x075000
  if (g_strict_once) curl_easy_setopt(e, CURLOPT_PREREQDATA, (void *)1);
#endif
  /* Belt to the write-callback's braces: when the server DOES advertise a
   * length, refuse before a single byte is transferred. */
  curl_easy_setopt(e, CURLOPT_TIMEOUT_MS, (long)(timeout_ms > 0 ? timeout_ms : 30000));
  /* For HTTPS the connect timeout covers the TLS handshake, so a flat 10 s made
   * slow-handshaking hosts unreachable no matter what budget the caller asked
   * for: api.gdeltproject.org handshakes in 9.6-10.8 s, so GDELT_TV died at
   * 10.8 s while requesting 45 s. Honour the caller, capped so a generous
   * per-request budget can't hang the scheduler slot on a black-holed host. */
  {
    long ct = (long)(timeout_ms > 0 ? timeout_ms : 30000);
    if (ct > 20000) ct = 20000;
    curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT_MS, ct);
  }
  curl_easy_setopt(e, CURLOPT_ACCEPT_ENCODING, "");
  {
    /* http_request() refuses a credential-less SEC host before getting here,
     * so a NULL agent cannot occur; the fallback is the engine's own. */
    const char *ua = ha >= 0 ? host_agent_ua(HOST_AGENTS[ha].kind) : NULL;
    curl_easy_setopt(e, CURLOPT_USERAGENT, ua ? ua : JO_USER_AGENT);
  }
  curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(e, CURLOPT_XFERINFOFUNCTION, on_xfer_cancel);
  curl_easy_setopt(e, CURLOPT_NOPROGRESS, 0L);
  if (c->jar) {
    /* A session client: its own share, which holds the run's cookies, and
     * the cookie engine on (COOKIEFILE "" reads no file; no COOKIEJAR is
     * ever set, so nothing is written). */
    curl_easy_setopt(e, CURLOPT_SHARE, c->jar);
    curl_easy_setopt(e, CURLOPT_COOKIEFILE, "");
  } else {
    CURLSH *sh = c->share ? c->share : thread_share();
    if (sh) curl_easy_setopt(e, CURLOPT_SHARE, sh);
  }
  host_cookies_apply(e, url);   /* core/host_cookies.def; after the share */
  if (hl) curl_easy_setopt(e, CURLOPT_HTTPHEADER, hl);
  if (strcmp(method, "GET") != 0)
    curl_easy_setopt(e, CURLOPT_CUSTOMREQUEST, method);
  /* CUSTOMREQUEST alone still makes libcurl wait for a response body, which a
   * HEAD never sends — so every HEAD stalled until the timeout and the whole
   * probe family reported `reachable:false` for sites that answer `curl -I`
   * with a 200. NOBODY is what actually makes it a HEAD. */
  if (strcmp(method, "HEAD") == 0)
    curl_easy_setopt(e, CURLOPT_NOBODY, 1L);
  if (body) {
    curl_easy_setopt(e, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(e, CURLOPT_POSTFIELDSIZE, (long)body_len);
  }

  /* Per-host politeness (core/hostgate.h). The scheduler is a worker pool now,
   * so the accidental one-at-a-time serialisation that kept ~90 Overpass
   * collectors from arriving together is gone and has to be made explicit.
   * The wait budget is the caller's own timeout: a fetch already willing to
   * spend 30 s on the network can spend some of it queueing. Fails open, so a
   * saturated host degrades to "as rude as before", never to a fetch error. */
  int gated = hostgate_acquire(url, timeout_ms > 0 ? timeout_ms : 30000);
  /* A cancelled run makes no request: the gate returned without a slot. */
  CURLcode rc = hostgate_cancelled() ? CURLE_ABORTED_BY_CALLBACK : curl_easy_perform(e);
  /* A server that sends a header HTTP/2 forbids — measured 2026-11-12 on a
   * French commune's feed (JO47_FR_8CAA…): nghttp2 rejects an `upgrade: h2,h2c`
   * response header on stream 1, intermittently (0 of 10 paced reads from
   * curl, yet the engine's run failed on it) — fails the transfer with
   * CURLE_HTTP2 / CURLE_HTTP2_STREAM although the same request answers 200 over
   * HTTP/1.1. That is a framing fault in the protocol negotiation, not a
   * refusal, so the request is made once more on the same handle with
   * HTTP/1.1 pinned, inside the same host-gate slot. Any other failure is
   * returned as before; a second HTTP/2 error cannot occur on the retry. */
  if (rc == CURLE_HTTP2 || rc == CURLE_HTTP2_STREAM) {
    fprintf(stderr, "[http] %.*s%s: %s; retrying once over HTTP/1.1\n", LOGURL(url),
            ebuf[0] ? ebuf : curl_easy_strerror(rc));
    free(b.buf); b.buf = NULL; b.len = 0; b.cap = 0;
    hs.retry_after_ms = -1;
    ebuf[0] = 0;
    curl_easy_setopt(e, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    rc = curl_easy_perform(e);
  }
  if (gated) hostgate_release(url);
  long code = 0;
  curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &code);
  {
    char *eff = NULL;                 /* the host that ANSWERED, after redirects */
    g_last_eff_host[0] = 0;
    if (curl_easy_getinfo(e, CURLINFO_EFFECTIVE_URL, &eff) == CURLE_OK && eff)
      hostgate_url_host(eff, g_last_eff_host, sizeof g_last_eff_host);
  }
  {
    /* A timeout before the connection completed is a host that is not there
     * (black-holed), not a slow answer; the LLM worker retries the first and
     * never the second, so the two must not share a verdict. */
    double conn = 0;
    curl_easy_getinfo(e, CURLINFO_CONNECT_TIME, &conn);
    g_last_te = rc == CURLE_OK ? HTTP_TE_NONE
              : rc == CURLE_OPERATION_TIMEDOUT ? (conn > 0 ? HTTP_TE_TIMEOUT
                                                           : HTTP_TE_CONNECT)
              : (rc == CURLE_COULDNT_CONNECT || rc == CURLE_COULDNT_RESOLVE_HOST ||
                 rc == CURLE_COULDNT_RESOLVE_PROXY) ? HTTP_TE_CONNECT
              : HTTP_TE_OTHER;
    /* Which TLS failure (open item D1-bis). Read from the handle BEFORE
     * cleanup, and only for the CURLcodes that mean the TLS layer refused —
     * CURLINFO_SSL_VERIFYRESULT is 0 on a plain HTTP error too, and 0 is also
     * X509_V_OK, so asking unconditionally would read every connect refusal as
     * a certificate verdict. */
    if (rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_SSL_CONNECT_ERROR ||
        rc == CURLE_SSL_CERTPROBLEM || rc == CURLE_SSL_CIPHER ||
        rc == CURLE_SSL_ISSUER_ERROR || rc == CURLE_SSL_INVALIDCERTSTATUS) {
      long verify = 0;
      curl_easy_getinfo(e, CURLINFO_SSL_VERIFYRESULT, &verify);
      g_last_tls = tls_cause_of(rc, verify, ebuf);
    }
  }
  if (nofollow && rc == CURLE_OK) {
    char *loc = NULL;
    if (curl_easy_getinfo(e, CURLINFO_REDIRECT_URL, &loc) == CURLE_OK && loc &&
        strlen(loc) < sizeof g_redirect_url)
      strcpy(g_redirect_url, loc);
  }
  if (hl) curl_slist_free_all(hl);
  curl_easy_cleanup(e);
  *retry_after_ms = hs.retry_after_ms;

  if (rc != CURLE_OK) {
    if (ebuf[0])  /* the sentence that names WHICH failure, not the class */
      fprintf(stderr, "[http] %.*s%s: %s (%s)\n", LOGURL(url), ebuf, curl_easy_strerror(rc));
    else  /* callers log only "transport failure"; say which one */
      fprintf(stderr, "[http] %.*s%s: %s\n", LOGURL(url), curl_easy_strerror(rc));
    free(b.buf); out->status = 0; out->body = NULL; out->body_len = 0; return 1;
  }
  out->status = code;
  out->body = b.buf ? b.buf : calloc(1, 1);
  out->body_len = b.len;
  out->range_slice = sent_range || hs.content_range;
  return 0;
}

/* One logical request with redirects handled HERE when the request must not
 * let libcurl follow them: a strict request follows none, and a request that
 * carries a credential header follows manually so the credential can be
 * dropped when a hop changes host. libcurl strips only `Authorization:` (and
 * Cookie) from a custom header list on a cross-host redirect, so an
 * `X-API-Key:` was sent to whatever host a 302 named. Each hop goes through
 * do_once(), so it gets the same URL check, per-host gate and connection
 * check as the first. Otherwise this is exactly do_once(). */
static int do_follow(http_client *c, const char *method, const char *url,
                     const char *const *headers, const char *body,
                     size_t body_len, int timeout_ms, http_response *out,
                     long *retry_after_ms) {
  int has_cred = 0;
  for (const char *const *h = headers; h && *h; ++h)
    if (header_is_credential(*h)) { has_cred = 1; break; }
  int strict_nf = g_strict_once && !g_strict_follow;
  int nofollow = strict_nf || has_cred;
  int hard = do_once(c, method, url, headers, body, body_len, timeout_ms, out,
                     retry_after_ms, nofollow);
  if (!nofollow || strict_nf || hard) return hard;

  const char *const *hdrs = headers;
  const char **stripped = NULL;
  char cur[2048];
  if (strlen(url) >= sizeof cur) return hard;
  strcpy(cur, url);
  const char *m = method;
  const char *b = body;
  size_t bl = body_len;
  for (int hop = 0;; hop++) {
    long st = out->status;
    if (!(st == 301 || st == 302 || st == 303 || st == 307 || st == 308) ||
        !g_redirect_url[0])
      break;                                    /* not a redirect: done */
    if (hop >= 5) {                             /* libcurl's MAXREDIRS, same */
      fprintf(stderr, "[http] %.*s%s: too many redirects\n", LOGURL(url));
      http_response_free(out);
      free(stripped);
      return 1;
    }
    char next[2048];
    strcpy(next, g_redirect_url);
    if (hdrs && *hdrs && !hostgate_same_host(cur, next)) {
      size_t nh = 0;
      while (hdrs[nh]) nh++;
      const char **ns = malloc((nh + 1) * sizeof *ns);
      if (!ns) {                                /* fail closed, as the override path */
        const char *next_url = next;   /* LOGURL null-checks; an array never is */
        fprintf(stderr, "[http] refusing redirect to %.*s%s: cannot build a "
                        "credential-free header list\n", LOGURL(next_url));
        http_response_free(out);
        free(stripped);
        return 1;
      }
      size_t n = 0;
      int dropped = 0;
      for (size_t i = 0; i < nh; i++) {
        if (header_is_credential(hdrs[i])) { dropped++; continue; }
        ns[n++] = hdrs[i];
      }
      ns[n] = NULL;
      free(stripped);
      stripped = ns;
      hdrs = (const char *const *)stripped;
      if (dropped)
        fprintf(stderr, "[http] dropped %d auth header(s): redirect changed "
                        "host\n", dropped);
    }
    /* libcurl's own method rewrite for the three historic redirects. */
    if ((st == 301 || st == 302 || st == 303) && strcmp(m, "GET") != 0 &&
        strcmp(m, "HEAD") != 0) {
      m = "GET"; b = NULL; bl = 0;
    }
    if (c) { pthread_mutex_lock(&c->stat_mu); c->bytes_in += (unsigned long long)out->body_len; pthread_mutex_unlock(&c->stat_mu); }
    http_response_free(out);
    hard = do_once(c, m, next, hdrs, b, bl, timeout_ms, out, retry_after_ms, 1);
    if (hard) { free(stripped); return hard; }
    strcpy(cur, next);
  }
  free(stripped);
  return hard;
}


/* ── the response memo ─────────────────────────────────────────────────
 * See http_memo_new() in httpclient.h. One mutex, a list, a byte budget. */
typedef struct memo_ent {
  char *key; size_t key_len;
  long status; int range_slice; char *body; size_t body_len;
  struct memo_ent *next;
} memo_ent;
struct http_memo {
  pthread_mutex_t mu;
  memo_ent *head;
  size_t bytes;
  int hits, stores;
};
#define MEMO_MAX_BYTES (64u * 1024u * 1024u)

http_memo *http_memo_new(void) {
  http_memo *m = calloc(1, sizeof *m);
  if (m) pthread_mutex_init(&m->mu, NULL);
  return m;
}

void http_memo_free(http_memo *m) {
  if (!m) return;
  for (memo_ent *e = m->head, *n; e; e = n) {
    n = e->next; free(e->key); free(e->body); free(e);
  }
  pthread_mutex_destroy(&m->mu);
  free(m);
}

int http_memo_hits(const http_memo *m) { return m ? m->hits : 0; }

void http_client_set_memo(http_client *c, http_memo *m) { if (c) c->memo = m; }

/* method \n url \n header \n header … \0 body — every byte that makes two
 * requests the same request. */
static char *memo_key(const char *method, const char *url,
                      const char *const *headers, const char *body,
                      size_t body_len, size_t *len_out) {
  size_t n = strlen(method) + strlen(url) + 3 + body_len;
  for (const char *const *h = headers; h && *h; h++) n += strlen(*h) + 1;
  char *k = malloc(n + 1);
  if (!k) return NULL;
  size_t o = 0;
  o += (size_t)sprintf(k + o, "%s\n%s\n", method, url);
  for (const char *const *h = headers; h && *h; h++)
    o += (size_t)sprintf(k + o, "%s\n", *h);
  k[o++] = 0;
  if (body_len) { memcpy(k + o, body, body_len); o += body_len; }
  *len_out = o;
  return k;
}

static int memo_get(http_memo *m, const char *method, const char *url,
                    const char *const *headers, const char *body,
                    size_t body_len, http_response *out) {
  size_t kl = 0;
  char *k = memo_key(method, url, headers, body, body_len, &kl);
  if (!k) return 0;
  int hit = 0;
  pthread_mutex_lock(&m->mu);
  for (memo_ent *e = m->head; e; e = e->next) {
    if (e->key_len != kl || memcmp(e->key, k, kl) != 0) continue;
    char *b = malloc(e->body_len + 1);
    if (b) {
      if (e->body_len) memcpy(b, e->body, e->body_len);
      b[e->body_len] = 0;
      out->status = e->status; out->body = b; out->body_len = e->body_len;
      out->range_slice = e->range_slice;
      m->hits++;
      hit = 1;
    }
    break;
  }
  pthread_mutex_unlock(&m->mu);
  free(k);
  return hit;
}

static void memo_put(http_memo *m, const char *method, const char *url,
                     const char *const *headers, const char *body,
                     size_t body_len, const http_response *r) {
  if (r->status < 200 || r->status > 299) return;        /* answers only */
  size_t kl = 0;
  char *k = memo_key(method, url, headers, body, body_len, &kl);
  if (!k) return;
  pthread_mutex_lock(&m->mu);
  if (m->bytes + r->body_len + kl > MEMO_MAX_BYTES) {
    pthread_mutex_unlock(&m->mu); free(k); return;
  }
  for (memo_ent *e = m->head; e; e = e->next)
    if (e->key_len == kl && !memcmp(e->key, k, kl)) {
      pthread_mutex_unlock(&m->mu); free(k); return;
    }
  memo_ent *e = calloc(1, sizeof *e);
  char *b = malloc(r->body_len + 1);
  if (!e || !b) { free(e); free(b); free(k); pthread_mutex_unlock(&m->mu); return; }
  if (r->body_len) memcpy(b, r->body, r->body_len);
  b[r->body_len] = 0;
  e->key = k; e->key_len = kl; e->status = r->status; e->range_slice = r->range_slice;
  e->body = b; e->body_len = r->body_len;
  e->next = m->head; m->head = e;
  m->bytes += r->body_len + kl;
  m->stores++;
  pthread_mutex_unlock(&m->mu);
}

int http_request(http_client *c, const char *method, const char *url,
                  const char *const *headers, const char *body, size_t body_len,
                  int timeout_ms, int retries, http_response *out) {
  out->status = 0; out->body = NULL; out->body_len = 0; out->range_slice = 0;
  /* Single choke point for the maintenance pod's verified URL-swap repairs:
   * a stored override transparently rewrites this outbound URL for every
   * collector with no per-collector edits. No-op unless an override matches. */
  const char *eff = url_override_apply(url);
  /* A host that needs a configured credential (SEC_CONTACT) is refused here,
   * before any network, with a distinct named reason the engine and the
   * scheduler disclose as "needs <credential>" - a request is a certain 403. */
  {
    const char *need = http_host_needs_credential(eff ? eff : url);
    if (need) {
      g_cred_refusal = need;
      g_last_te = HTTP_TE_OTHER;
      /* scheme://host/path only: EDGAR full-text URLs carry the query. */
      fprintf(stderr, "[http] refused %.*s%s: %s is not configured (SEC returns "
                      "403 to a User-Agent without a contact address)\n",
              LOGURL(eff ? eff : url), need);
      return 1;
    }
  }
  /* An override is proposed by the LLM maintenance pod, so the new host is not
   * necessarily the one the collector's credentials were issued to. Sending
   * this source's API key to a host somebody else nominated is credential
   * exfiltration with our own outbound connection; drop the credential headers
   * whenever the rewrite crosses hosts. Same-host repairs (a moved path, a
   * changed query) keep their auth and keep working. */
  const char *const *eff_headers = headers;
  const char **stripped = NULL;
  if (eff != url && eff && url && strcmp(eff, url) != 0) {
    fprintf(stderr, "[url-override] rewrite %.*s%s -> %.*s%s\n", LOGURL(url), LOGURL(eff));
    if (!hostgate_same_host(url, eff) && headers && *headers) {
      /* This scan MUST reach the end of the array. It used to stop at 23 KEPT
       * headers — a bound on the wrong counter and in the wrong direction: a
       * caller with 23 innocuous headers ahead of its `Authorization:` never
       * reached the credential, `dropped` stayed 0, `eff_headers` was left
       * pointing at the ORIGINAL array, and the key went to the host this
       * check exists to keep it away from. A security control whose overflow
       * behaviour is fail-OPEN is not a control.
       *
       * So the list is now sized to the input and the failure is closed. If
       * the copy cannot be allocated we do not fall back to sending the
       * original headers — we refuse the request, because the only thing we
       * know at that point is that we cannot prove the credential is gone. */
      size_t nh = 0;
      while (headers[nh]) nh++;
      int dropped = 0;
      for (size_t i = 0; i < nh; i++)
        if (header_is_credential(headers[i])) dropped++;
      if (dropped) {
        stripped = malloc((nh + 1) * sizeof *stripped);
        if (!stripped) {
          fprintf(stderr, "[url-override] refusing %.*s%s: cannot build a "
                          "credential-free header list\n", LOGURL(eff));
          return 1;                 /* out is already zeroed: status 0, no body */
        }
        size_t n = 0;
        for (size_t i = 0; i < nh; i++) {
          if (header_is_credential(headers[i])) continue;
          stripped[n++] = headers[i];
        }
        stripped[n] = NULL;
        fprintf(stderr, "[url-override] dropped %d auth header(s): host "
                        "changed\n", dropped);
        eff_headers = (const char *const *)stripped;
      }
    }
    url = eff;
  }
  headers = eff_headers;
  /* A request this run has already had answered is answered again from the
   * memo — no transfer, no request counted, no host logged: nothing was
   * sent. Keyed AFTER the override, on what would really have gone out.
   * Never on a SESSION client: its answers depend on cookies the key does
   * not see, and a remembered answer would set none. */
  if (c && c->memo && !c->jar &&
      memo_get(c->memo, method, url, headers, body, body_len, out)) {
    free(stripped);
    return 0;
  }
  int attempt = 0;
  /* The search run view's live per-host row (core/progress.h "SOURCES,
   * LIVE"); returns at once outside a search. One begin, one end, however
   * many retries the request takes. */
  progress_http_begin(url);
  for (;;) {
    http_response r = {0};
    long ra_ms = -1;
    int hard = do_follow(c, method, url, headers, body, body_len, timeout_ms, &r,
                         &ra_ms);
    /* Every attempt's body counts, retried ones included: transfer is what
     * the upstream sent us, not what we kept. */
    if (c) { pthread_mutex_lock(&c->stat_mu); c->bytes_in += (unsigned long long)r.body_len; c->requests++; pthread_mutex_unlock(&c->stat_mu); }   /* NULL client: do_once answered a hard failure */
    /* A redirect status with NO target is an incomplete answer, not a
     * verdict: libcurl follows every 3xx that names a Location (and a loop
     * is a hard CURLE_TOO_MANY_REDIRECTS), so a 3xx that reaches here — 304
     * aside — named none. Measured 2026-11-11 on openapi.twse.com.tw: its CDN
     * answers from cache with 200 JSON and, on a miss its origin refuses,
     * with a 307 carrying a 947-byte "FOR SECURITY REASONS" page and no
     * Location; the cached copy is served on 7 of 12 rapid reads. Retrying
     * it is what a second request is for. */
    int dangling_3xx = !hard && r.status >= 300 && r.status <= 399 && r.status != 304;
    int retryable = hard || (r.status >= 500 && r.status <= 599) || r.status == 429 ||
                    dangling_3xx;
    /* A 429 drops the host to one request in flight for a while, for every
     * caller (core/hostgate.h): the burst that drew it does not keep firing. */
    if (!hard && r.status == 429) hostgate_throttle(url);
    long ra_wait = hard ? -2 : retry_after_decision(r.status, ra_ms, timeout_ms);
    if (ra_wait != -2) {
      /* Every other fetch to this host honours the server's delay too. */
      hostgate_penalize(url, ra_ms);
      if (ra_wait == -1) {
        if (retryable && attempt < retries)
          fprintf(stderr, "[http] %.*s%s: %ld with Retry-After %ld s — longer than "
                          "we wait, not retrying\n", LOGURL(url), r.status, ra_ms / 1000);
        retryable = 0;
      }
    }
    if (!retryable || attempt >= retries) {
      *out = r;
      if (c && c->memo && !c->jar && !hard)
        memo_put(c->memo, method, url, headers, body, body_len, &r);
      log_host(c, url, r.status, hard);   /* attribute to the real upstream host */
      progress_http_end(url, r.status, hard);
      /* Chain of custody (roadmap 17). No-op unless the calling thread has an
       * evidence scope bound AND the source opted in — this file has no
       * db_handle or source_id of its own, so the scope is thread-local and
       * fails closed. Never affects the fetch's result. Auth headers and
       * URL query/userinfo are redacted inside the hook: evidence must not
       * become a credential store. */
      evidence_http_hook(method, url, headers, r.status, r.body, r.body_len);
      /* Content change detection (roadmap 26). Also scope-gated and fails
       * closed. Rejects non-GET and non-200 internally: a 404 page is not
       * "content changed", and admitting it would fire on every outage AND
       * again on every recovery. */
      content_change_http_hook(method, url, r.status, r.body, r.body_len);
      free(stripped);
      return hard && attempt >= retries ? 1 : 0;
    }
    http_response_free(&r);
    /* exponential backoff: 250ms, 500ms, 1s, ... capped at 4s — or the
     * server's own Retry-After when it named one we are willing to wait. */
    long ms = attempt < 5 ? 250L << attempt : 4000L;
    if (ms > 4000) ms = 4000;
    if (ra_wait > ms) ms = ra_wait;
    sleep_ms(ms);
    attempt++;
  }
}

/* http_request() to an OPERATOR-CONFIGURED SERVICE ENDPOINT — the
 * LLM/embedding/vision server, the identity provider. Since 2026-11-12 the
 * floor refuses loopback and private ranges by default (core/hostgate.c,
 * floor_is_strict), and those servers are normally configured as
 * http://127.0.0.1:<port>. This is the explicit exemption: the caller states
 * that the URL came from operator configuration, and the call is judged at the
 * lenient floor (metadata/link-local still refused, on every redirect hop).
 * The scope is thread-local and restored on every exit, so it cannot leak into the next fetch this worker makes. */
int http_request_service(http_client *c, const char *method, const char *url,
                         const char *const *headers, const char *body,
                         size_t body_len, int timeout_ms, int retries,
                         http_response *out) {
  int prev = hostgate_service_scope(1);
  int rc = http_request(c, method, url, headers, body, body_len,
                        timeout_ms, retries, out);
  hostgate_service_scope(prev);
  return rc;
}

/* http_request() under the strict ruleset for this one call. See
 * g_strict_once / g_strict_follow. Restored on every exit path, so it
 * cannot leak into the next fetch this worker makes. */
int http_request_strict(http_client *c, const char *method, const char *url,
                        const char *const *headers, const char *body,
                        size_t body_len, int timeout_ms, int retries,
                        int follow_redirects, http_response *out) {
  int prev = g_strict_once, prev_f = g_strict_follow;
  g_strict_once = 1;
  g_strict_follow = follow_redirects ? 1 : 0;
  int rc = http_request(c, method, url, headers, body, body_len,
                        timeout_ms, retries, out);
  g_strict_once = prev;
  g_strict_follow = prev_f;
  return rc;
}
void http_response_free(http_response *r) {
  if (r && r->body) { free(r->body); r->body = NULL; r->body_len = 0; r->status = 0; }
}

unsigned long long http_client_bytes_in(const http_client *c) { return c ? c->bytes_in : 0; }
int http_client_request_count(const http_client *c) { return c ? c->requests : 0; }

/* See httpclient.h. Each host of `src` is merged into `dst` the way log_host
 * records one: requests summed, `ok` if either side ever answered. */
static void http_client_absorb_locked(http_client *dst, const http_client *src);
void http_client_absorb(http_client *dst, const http_client *src) {
  if (!dst || !src || dst == src) return;
  /* dst may be the run's client while other threads still use it (a family
   * fan-out; hpengine folding a session client back): its own lock. */
  pthread_mutex_lock(&dst->stat_mu);
  http_client_absorb_locked(dst, src);
  pthread_mutex_unlock(&dst->stat_mu);
}

static void http_client_absorb_locked(http_client *dst, const http_client *src) {
  dst->bytes_in += src->bytes_in;
  dst->requests += src->requests;
  for (int i = 0; i < src->n_hosts; i++) {
    const host_log *h = &src->hosts[i];
    int j = 0;
    for (; j < dst->n_hosts; j++)
      if (strcmp(dst->hosts[j].host, h->host) == 0) break;
    if (j < dst->n_hosts) {
      dst->hosts[j].requests += h->requests;
      if (h->ok) dst->hosts[j].ok = 1;
      if (h->status) dst->hosts[j].status = h->status;
      continue;
    }
    if (dst->n_hosts >= dst->cap_hosts) {
      int nc = dst->cap_hosts ? dst->cap_hosts * 2 : 4;
      host_log *q = realloc(dst->hosts, (size_t)nc * sizeof *q);
      if (!q) return;
      dst->hosts = q; dst->cap_hosts = nc;
    }
    char *dup = strdup(h->host);
    if (!dup) return;
    dst->hosts[dst->n_hosts].host = dup;
    dst->hosts[dst->n_hosts].requests = h->requests;
    dst->hosts[dst->n_hosts].ok = h->ok;
    dst->hosts[dst->n_hosts].status = h->status;
    dst->n_hosts++;
  }
}
