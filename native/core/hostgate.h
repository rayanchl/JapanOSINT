/* core/hostgate.h — per-upstream-host politeness gate.
 *
 * WHY THIS EXISTS. The scheduler used to run one source at a time, so no two
 * collectors could ever hit the same upstream simultaneously — serialisation
 * was accidental politeness. Running a worker pool removes that guarantee:
 * ~90 sources issue nationwide Overpass queries and would now arrive at
 * overpass-api.de together, which is both rude and self-defeating (the mirror
 * throttles, every one of them times out, and the fleet looks broken).
 *
 * So the concurrency we gain has to be spent ACROSS hosts, not within one.
 * This gate caps in-flight requests per host and enforces a minimum gap
 * between consecutive request starts to the same host.
 *
 * WHY IT LIVES UNDER httpclient AND NOT IN THE SCHEDULER. A registry-metadata
 * bucket (keyed on source_def.url) would miss the cases that matter most:
 * lib/overpass.c rotates over four endpoints of its own, feedlib follows
 * redirects to other hosts, and ~150 sources carry a NULL or `internal://`
 * url. Gating at the point of the actual fetch keys on the host we are
 * REALLY talking to, covers every path (scheduler, on-demand /api/sources
 * triggers, and the OSINT search fan-out) and needs no per-source metadata.
 *
 * FAIL-OPEN, DELIBERATELY. acquire() returns 0 if it waited out its budget
 * without a slot, and the caller proceeds anyway. A politeness gate must
 * never turn into an availability bug: the alternative is synthesising a
 * fetch failure for a source whose upstream was fine, which would feed
 * fetch_log/anomaly_detect and quarantine a healthy source — the exact class
 * of defect the audit spent a session removing.
 *
 * Loopback is exempt: llama-server is reached through this same http_client
 * and a 2-in-flight cap on 127.0.0.1 would throttle the LLM.
 *
 * Tunables (env, read once):
 *   JO_HOST_MAX_CONC    in-flight requests per host   (default 2, 0 = off)
 *   JO_HOST_MIN_GAP_MS  min ms between request starts (default 150)
 *   JO_HOST_MIN_GAP_OVERRIDES  "host=ms,host=ms" per-host gaps that beat the
 *                       global one (built in: reddit.com=30000 — measured
 *                       per-IP floor). Matches the host and its subdomains.
 *                       An override host waits for its gap (up to 5 min)
 *                       instead of failing open: walking into a known 429
 *                       wall is not availability.
 *   JO_HOST_MAX_CONC_OVERRIDES "host=n,host=n" per-host in-flight caps that
 *                       beat the global one; built in: core/host_limits.def
 *                       (courtlistener.com=1, measured). A listed host is
 *                       strict like an override-gap host: a request finding
 *                       it full waits (cancel-aware, up to 5 min) instead of
 *                       failing open.
 *   A 429 (hostgate_throttle) holds its host to one in flight for 10 min,
 *                       with the same strict wait.
 */
#ifndef JO_HOSTGATE_H
#define JO_HOSTGATE_H

#include <stddef.h>

/* Blocks until this URL's host has a free slot and its minimum gap has
 * elapsed, or until max_wait_ms passes. Returns 1 if a slot was taken (the
 * caller MUST pair it with hostgate_release), 0 if it timed out or the host
 * is exempt/unparseable (the caller must NOT release). */
int  hostgate_acquire(const char *url, int max_wait_ms);
/* The calling thread's run-cancel flag (NULL clears it). While it reads
 * non-zero, hostgate_acquire returns 0 at once instead of waiting, and the
 * HTTP client makes no request; see hostgate_cancelled(). */
void hostgate_set_cancel(volatile int *flag);
int hostgate_cancelled(void);

/* Non-blocking, non-claiming: milliseconds until `host` (a lowercase hostname,
 * as hostgate_url_host yields) would grant a slot; 0 = an acquire would
 * succeed now (also for an unknown, exempt or ungated host). Lets the
 * scheduler leave a queued source whose host is not ready and take another,
 * instead of parking a worker inside hostgate_acquire. */
long hostgate_peek_ready_ms(const char *host);

/* Releases the slot taken by a hostgate_acquire that returned 1. */
void hostgate_release(const char *url);

/* Observability for the scheduler heartbeat: how many acquisitions failed
 * open — waited out their budget OR found the host table full of live hosts —
 * and how many are in flight right now. */
void hostgate_counters(long *out_waits, long *out_timeouts, long *out_inflight);

/* The same, split by cause, plus table occupancy. */
typedef struct {
  long waits;        /* grants that had to wait                              */
  long timeouts;     /* fail-opens: wait budget exhausted                    */
  long table_full;   /* fail-opens: every slot held a live host              */
  long inflight;
  long hosts;        /* hosts holding a slot now                             */
  long capacity;     /* slots                                                */
  long evictions;    /* idle slots reclaimed for a new host                  */
  long penalties;    /* hostgate_penalize() calls that landed                */
  long throttles;    /* hostgate_throttle() calls that landed (429s)         */
} hostgate_stats_t;
void hostgate_stats(hostgate_stats_t *out);

/* The server told us to back off (Retry-After on a 429/503): no request to
 * `url`'s host starts for `ms` (capped at 60 s), across every caller. Waiters
 * wait it out rather than failing open, as for an override host. */
void hostgate_penalize(const char *url, long ms);

/* The server answered 429: `url`'s host is held to ONE request in flight for
 * the next ten minutes (each further 429 restarts the window), and its waiters
 * wait for that slot instead of failing open. Independent of Retry-After,
 * which hostgate_penalize() handles; a 429 without one throttles too. */
void hostgate_throttle(const char *url);

/* The configured in-flight cap for `host` (any case): its core/host_limits.def
 * or JO_HOST_MAX_CONC_OVERRIDES entry, else JO_HOST_MAX_CONC (0 = none). The
 * scheduler sizes its per-host worker cap from it. Not the 429 throttle, which
 * hostgate_peek_ready_ms() reports. */
int hostgate_host_conc(const char *host);

/* ── SSRF destination check ────────────────────────────────────────────────
 * This lives here, next to url_host(), because this file already owns "what
 * host is this URL really talking to" and a second copy of that parse is how
 * the two answers drift apart. Two strengths, deliberately:
 *
 *   hostgate_url_check()        the floor every outbound fetch must clear:
 *                               http(s) only, and — since 2026-11-12, by
 *                               default — the STRICT ruleset below: no
 *                               loopback, RFC1918, CGNAT, unique-local,
 *                               link-local or metadata. JO_HTTP_BLOCK_PRIVATE=0
 *                               lowers it to the old floor (metadata and
 *                               link-local only). A call inside
 *                               hostgate_service_scope() — an operator-
 *                               configured service endpoint such as the
 *                               llama-server on 127.0.0.1, reached through
 *                               http_request_service() — gets that lower
 *                               floor whatever the variable says. (Camera
 *                               fetches have their own policy, below.)
 *
 *   hostgate_url_check_strict() for URLs an API CALLER supplied (alert webhook
 *                               targets, LLM-proposed collector URL
 *                               overrides). No loopback, no RFC1918, no
 *                               link-local, no CGNAT, no unique-local IPv6.
 *                               There is no legitimate reason for a tenant to
 *                               aim our request engine at our own network.
 *
 * Hostnames are resolved and EVERY returned address is checked, so
 * "evil.example.com IN A 127.0.0.1" is rejected too. Returns 0 when allowed,
 * else one of the HG_URL_* codes; hostgate_url_reason() maps that to a short
 * stable string suitable for an API error body. */
#define HG_URL_OK          0
#define HG_URL_BAD_SCHEME (-1)   /* not http:// or https://                 */
#define HG_URL_BAD_HOST   (-2)   /* unparseable, over-long, or unresolvable */
#define HG_URL_PRIVATE    (-3)   /* resolves into a blocked address range   */

int         hostgate_url_check(const char *url);
int         hostgate_url_check_strict(const char *url);

/* The strict ruleset MINUS the DNS lookup: scheme, literal address and
 * metadata hostnames only. For a URL used as a match key rather than as a
 * destination (url_override's `old_url`), where "does not resolve" is the
 * normal state and must not be a rejection. */
int         hostgate_url_check_strict_nodns(const char *url);
const char *hostgate_url_reason(int rc);

/* Mark the fetch in flight on THIS THREAD as one to an operator-configured
 * service endpoint (LLM, embedding, vision, the IdP's JWKS): the floor is the
 * lenient one (metadata and link-local still refused) for its URL check, its
 * redirects and its resolved-address checks. Returns the previous value so a
 * caller restores it. Use http_request_service() rather than this directly; it
 * restores on every exit path. NEVER for a URL a collector, a tenant or an LLM
 * chose — the flag marks a call whose URL came from operator configuration. */
int hostgate_service_scope(int on);

/* Classifies one already-resolved address in its textual form ("93.184.216.34",
 * "::1"). `strict` selects the two strengths: 0 = metadata and link-local
 * only, 1 = loopback, RFC1918, CGNAT and unique-local too. Public because
 * http_request_strict()'s per-connection hook and the raw-socket probes
 * (port_scanner, ssl_analyzer, email_validator) judge an address at the strict
 * strength whatever the floor is set to. Unparseable text is allowed. */
int hostgate_addr_check(const char *ip_text, int strict);

/* hostgate_addr_check() at the CURRENT floor, i.e. honouring
 * JO_HTTP_BLOCK_PRIVATE and hostgate_service_scope(). Use this — not hostgate_addr_check(ip, 0) — anywhere
 * on the outbound fetch path: url_check() can only judge a literal address, so
 * this is the only place a hostname that resolves into a private range is
 * seen, and hardcoding the strength there silently disabled the env switch. */
int hostgate_addr_check_floor(const char *ip_text);

/* Resolve a BARE HOSTNAME (no URL, no scheme) and judge every address it
 * answers with, plus the metadata hostnames. Returns HG_URL_OK or an HG_URL_*
 * code, same as the url_check family.
 *
 * This exists for the collectors that open RAW SOCKETS rather than going
 * through core/httpclient.c — port_scanner, ssl_analyzer and email_validator
 * call socket()/connect() directly, so none of the protection inside
 * http_request() reaches them. They take ctx->entity, which on the
 * /api/search pivot path is caller-supplied text, so `strict` is the right
 * strength there: a tenant has no legitimate reason to aim our socket layer at
 * our own network. Call it AFTER resolution is needed and BEFORE connect(). */
int hostgate_host_check(const char *host, int strict);

/* ── camera / media destinations ───────────────────────────────────────────
 * Camera URLs are NOT ours: shodan_api, insecam_scrape and friends write
 * whatever their upstream reported into intel_items.properties, and the camera
 * proxy, the stills pod and ffmpeg then dial it on behalf of any signed-in
 * user. At the floor strength that let one poisoned record aim the server at
 * 127.0.0.1 or the operator's LAN, with the proxy's "upstream <status>" error
 * text acting as a port/status oracle. So these paths ALWAYS use the STRICT
 * ruleset: loopback, RFC1918, metadata and link-local are refused, and there
 * is no operator opt-in (JO_CAMERA_ALLOW_LAN existed and was removed on
 * 2026-10-20 — this deployment reads public cameras only).
 *
 * hostgate_camera_url_check() takes any "scheme://host" (rtsp, rtmp, tcp …) —
 * the CALLER pins the scheme set. `resolve` = 1 also resolves the name and
 * judges every answer: for ffmpeg, which owns its socket, that is the only
 * resolved-address check there is. curl paths pass 0 and rely on
 * hostgate_camera_addr_check() in their CURLOPT_PREREQFUNCTION. */
/* UNIT TESTS ONLY: admit loopback/LAN (never metadata or link-local) so a
 * test can dial its own fixture server on 127.0.0.1. Nothing in the product
 * calls it, and no environment variable or route reaches it. */
void hostgate_camera_test_allow_lan(int on);
int hostgate_camera_url_check(const char *url, int resolve);
int hostgate_camera_addr_check(const char *ip_text);

/* Textual (lowercased, port/userinfo/brackets stripped) host of `url` into
 * out[], including loopback — url_host()'s politeness exemption is NOT applied.
 * Returns 1 on success, 0 if there is no parseable host. */
int hostgate_url_host(const char *url, char *out, size_t cap);
/* The per-host minimum gap, in ms, this process paces `host` at: the override
 * table (reddit 30 s, news.google.com 1.5 s, …) by longest dotted-suffix
 * match, else the global default gap. Read-only; for the source detail API, so
 * a row's pacing is a fact on its page rather than a comment in this file. */
int hostgate_pace_ms(const char *host);

/* True when `a` and `b` have the same (lowercased) host. Used to decide
 * whether a URL rewrite may keep carrying the original request's credentials.
 * A NULL or unparseable side is never "same". */
int hostgate_same_host(const char *a, const char *b);

#endif
