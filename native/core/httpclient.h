/* core/httpclient.h — libcurl wrapper (subset port of OSINTsaas http_client.c).
 * P1: GET/POST, headers, timeout, exponential-backoff retry on transport
 * errors / 5xx. Response cache + per-domain rate-limit land in P4/P5. */
#ifndef JO_HTTPCLIENT_H
#define JO_HTTPCLIENT_H

/* THE User-Agent for every outbound fetch. One string, defined once.
 *
 * There were three: httpclient's "JapanOSINT/1.0 (+native)", feedlib's
 * "JapanOSINT/1.0 (+https://github.com)" (a placeholder URL that resolves to
 * nothing), and rss_atom's descriptive one. Only the last identifies the
 * client and offers a contact route, which is what the audit's defect #14 was
 * about: ReliefWeb blocklists a bare "japanosint" UA, and the documented
 * remedy is a descriptive UA with a contact address — NOT browser spoofing
 * (still the default; every exception is a host in core/host_agents.def).
 * That fix reached rss_atom.c only, so every JSON and text fetch in the fleet
 * still went out with an anonymous UA. */
#define JO_USER_AGENT \
  "JapanOSINT/1.0 (+https://github.com/RCorp/OSINTsaas; " \
  "feed collector; contact via repo issues)"

#include <stddef.h>
#include <stdio.h>

/* 1 when `url`'s host is HA_BROWSER in core/host_agents.def: it refuses every
 * self-identifying agent. http_request() applies the profile itself. */
int http_browser_host(const char *url);
/* core/host_agents.def as TSV (host, kind, agent, extra headers): what
 * `./bin/japanosint --host-agents` prints and tools/probe_hp_batch.py reads. */
void http_host_agents_dump(FILE *out);

/* The per-host User-Agent this URL needs, or NULL when JO_USER_AGENT is fine.
 * Only for callers that set their own "User-Agent:" request header — such a
 * header outranks CURLOPT_USERAGENT, so those callers bypass the table in
 * httpclient.c unless they ask. See the table's comment for what an entry is
 * and is not allowed to be (it routes around a filter that objects to one
 * token, or answer only a browser) — core/host_agents.def, one table. */
const char *http_ua_override(const char *url);

typedef struct {
  long  status;       /* HTTP status, 0 on transport failure */
  char *body;         /* malloc'd, NUL-terminated; caller frees */
  size_t body_len;
  /* 1 when the exchange was about a BYTE RANGE: the request sent a `Range:`
   * header or the response carried `Content-Range:`. A 206 then holds a slice
   * of a representation, not the answer. 0 otherwise; see
   * http_status_complete(). */
  int   range_slice;
} http_response;

/* Is this a complete answer the caller may read as the resource? 200 always;
 * 206 Partial Content only when it is NOT a byte-range slice (range_slice 0).
 *
 * Measured 2026-12-22 on hubeau.eaufrance.fr (France's water-data API):
 * every page of a multi-page result answers `206 Partial Content` to a plain
 * GET that sent no Range, with no Content-Range and no Accept-Ranges, a
 * `Link: <…page=2…>; rel="next"` header and the same `"next"` URL in the JSON
 * body; a result that fits one page answers 200. That 206 is the server's own
 * "more pages exist" signal and its body is the whole page. A 206 to a Range
 * request (or carrying Content-Range) is a slice and stays a refusal.
 *
 * It says nothing about the BODY: a 206 (or 200) whose body is not the feed is
 * still a failed fetch, judged by whoever parses it (CLAUDE.md rule 1).
 * Inline so the offline harnesses that stub http_request() get it too. */
static inline int http_status_complete(const http_response *r) {
  return r && (r->status == 200 || (r->status == 206 && !r->range_slice));
}

typedef struct http_client http_client; /* opaque (shared curl share/handle) */

/* The one curl_global_init() in the process. Idempotent and thread-safe, so
 * callers that reach curl WITHOUT going through http_client_new() (e.g. the
 * camera-stills grabber, which drives a raw easy handle) can call it directly
 * instead of racing a second global init on a worker thread. */
void         http_client_global_init(void);

/* The transport policy http_request() puts on every transfer — redirects
 * capped at 5, http/https only on the request AND the redirect chain, and the
 * per-connection SSRF re-check at the floor — applied to a caller's own easy
 * handle (a CURL *, typed void * so this header needs no curl.h). For the few
 * paths that must drive libcurl directly (lib/jsonstream.c streams a body too
 * big to buffer); a private handle otherwise starts with none of it. */
void         http_easy_harden(void *curl_easy);

http_client *http_client_new(void);
void         http_client_free(http_client *);

/* A SESSION client: http_client_new() plus ONE in-memory cookie jar that
 * every request made through it shares — cookies a response sets (on any
 * redirect hop too) go back on the client's later requests, by libcurl's own
 * cookie rules (domain, path, secure, expiry). For an upstream that needs the
 * cookie its first page sets: an ASP.NET or Java portal whose search form
 * POST is refused without the session the form's GET started
 * (lib/hpengine.h `session` / `form_url`).
 *   - the jar lives exactly as long as the client: nothing is read from or
 *     written to disk, and http_client_free() discards it;
 *   - no two clients share a jar, so a run that makes its own session client
 *     cannot see, or leak, another run's cookies;
 *   - it may be used from several threads (the jar is locked); it never uses
 *     the thread's connection cache (see thread_share() in httpclient.c);
 *   - a response memo is never consulted for it (an answer depends on
 *     cookies the memo key does not see).
 * NULL when the linked libcurl has no cookie support. */
http_client *http_client_new_session(void);
int          http_client_is_session(const http_client *c);

/* core/host_cookies.def: every request to a listed host — session client or
 * not — carries that host's consent cookie(s), host-only, so a redirect to
 * another host does not. One table, read by tools/jo_http.py as well; see its
 * header for what an entry may and may not be. */

/* A RESPONSE MEMO: answers a request that was already answered, without
 * sending it again. For a caller that knows several of its runs ask the SAME
 * question — a fused platform family (core/source_family.h), whose twin rows
 * call one endpoint and read different parts of the answer. Attach one memo
 * to the clients of one such run, free it when the run ends; it is never
 * global and never outlives the run, so it cannot serve a stale answer to a
 * later question.
 *   - keyed on method, effective URL (after url_override), every header and
 *     the body: two requests that differ in any byte are two requests;
 *   - stores only a COMPLETED 2xx answer: a refusal or a transport failure is
 *     asked again, as it would have been;
 *   - a hit transfers nothing and is not counted in the client's requests or
 *     host log, because nothing was sent;
 *   - thread-safe, bounded (64 MB of bodies; past that it stops storing). */
typedef struct http_memo http_memo;
http_memo *http_memo_new(void);
void       http_memo_free(http_memo *);
int        http_memo_hits(const http_memo *);
/* Attach (or with NULL detach) `m` to `c`. The client borrows it. */
void       http_client_set_memo(http_client *c, http_memo *m);

/* method: "GET"/"POST"/... ; headers: NULL-terminated array or NULL;
 * body/body_len for POST (may be NULL). timeout_ms<=0 → 30000. retries: extra
 * attempts on transport error, 429, 5xx or a 3xx naming no redirect target (exp backoff; a Retry-After on a
 * 429/503 is honoured when <= 30 s and <= timeout, and a longer one stops the
 * retries and returns that status). Returns 0 on a completed
 * HTTP exchange (any status), non-zero only on hard failure. */
/* Cap the body of the requests THIS THREAD makes until the previous value is
 * restored (returns it). Only for reads that are not a source's response:
 * webhook replies, media files, camera stills. 0 = none. See httpclient.c. */
size_t http_download_cap_set(size_t cap);

int http_request(http_client *c, const char *method, const char *url,
                  const char *const *headers, const char *body, size_t body_len,
                  int timeout_ms, int retries, http_response *out);

/* http_request() for an OPERATOR-CONFIGURED SERVICE ENDPOINT (LLM, embedding,
 * vision sidecar, the IdP's JWKS). The outbound floor refuses loopback and
 * private ranges by default since 2026-11-12 (JO_HTTP_BLOCK_PRIVATE=0 lowers
 * it); this call is judged at the lenient floor instead — metadata and
 * link-local still refused, on every redirect hop — because its URL came from
 * operator configuration, not from a collector row, a tenant or an LLM. Never
 * route a collector, pivot or caller-supplied URL through it. */
int http_request_service(http_client *c, const char *method, const char *url,
                         const char *const *headers, const char *body,
                         size_t body_len, int timeout_ms, int retries,
                         http_response *out);

/* http_request() for a destination the caller did not choose (an alert
 * webhook, an image URL scraped from an upstream item): the URL is checked at
 * the STRICT ruleset (loopback, RFC1918, CGNAT, link-local and metadata
 * refused, name resolved and every answer judged), the connected address is
 * checked strictly again by the per-connection hook — on every hop when
 * follow_redirects is non-zero, and with follow_redirects == 0 redirects are
 * NOT followed: a 3xx comes back as the response (webhooks). Thread-local and restored when
 * this returns. */
int http_request_strict(http_client *c, const char *method, const char *url,
                        const char *const *headers, const char *body,
                        size_t body_len, int timeout_ms, int retries,
                        int follow_redirects, http_response *out);
void http_response_free(http_response *r);

/* ── Hosts that need a configured CREDENTIAL before any request is sent ──────
 * SEC (www/data/efts.sec.gov) answers 403 to a User-Agent with no `@` contact
 * address, so its agent (core/host_agents.def, HA_SEC) is built at run time
 * from the deployment's SEC_CONTACT — a credential like an API key: the Keys
 * screen (data/api-keys.json, mirrored into the process environment), or the
 * environment; $SEC_CONTACT_UA replaces the whole string.
 *
 * http_host_needs_credential(url): the credential's NAME ("SEC_CONTACT") when
 *   url's host is such a host and no valid value is configured, else NULL.
 *   http_request() REFUSES such a request without touching the network.
 * http_credential_refusal(): the name of a credential whose absence made a
 *   request on THIS thread refuse since the last http_credential_refusal_reset()
 *   — sticky, so an engine or the scheduler reading it after the run still sees
 *   it. The scheduler resets it before each run and files the gated notice.
 * http_contact_check(v, &why): 0 when v is an acceptable contact — an address
 *   (`@` with a local part and a dotted domain), alone or inside a full
 *   User-Agent string, and no control character (CR/LF = header injection);
 *   else -1 with a one-sentence reason in *why. Used at set time by keysapi.
 * http_contact_ua(buf,n,&why): the resolved SEC agent, or -1. */
const char *http_host_needs_credential(const char *url);
const char *http_credential_refusal(void);
void        http_credential_refusal_reset(void);
int         http_contact_check(const char *v, const char **why);
int         http_contact_ua(char *buf, size_t n, const char **why);

/* Why the most recent attempt made by http_request() ON THE CALLING THREAD
 * failed: HTTP_TE_NONE when it completed an exchange (any status),
 * HTTP_TE_CONNECT when nothing answered (refused, unresolvable, or the connect
 * itself timed out), HTTP_TE_TIMEOUT when a connected exchange ran out its
 * timeout, HTTP_TE_OTHER for anything else (TLS, oversize body, a refused
 * URL). http_request's own retry treats all of them alike; the LLM worker
 * (core/llm_worker.c) must not, because retrying a 120 s generation that
 * timed out spends a second 120 s the caller never granted. */
enum { HTTP_TE_NONE = 0, HTTP_TE_CONNECT, HTTP_TE_TIMEOUT, HTTP_TE_OTHER };
int http_last_transport_error(void);

/* WHICH TLS FAILURE, ON THE CALLING THREAD — because "TLS error" is four
 * findings with four remedies and only one of them is about a certificate we
 * should not trust.
 *
 * `docs/tls-intermediates-2026-10-21.md` is the whole argument: of 30 hosts
 * written off as "TLS refused", **24 were a missing intermediate** — a public
 * CA signed the leaf and the server simply did not send the link, which
 * `native/data/tls/extra-intermediates.pem` now completes, taking nine hosts
 * from `rc=1 status=0` to HTTP 200. Two were a different hostname, one was
 * this container's own egress, and only two were genuinely unreachable. The
 * fetch-failure record could not tell any of them apart (open item D1-bis): it
 * said "the request failed at the transport level", which sends a reader to
 * guess.
 *
 * The discriminator is OpenSSL's own verify result (CURLINFO_SSL_VERIFYRESULT,
 * an X509_V_ERR_* code), not the message text — a translated or reworded libcurl
 * string would silently reclassify every host. The text is read only where the
 * verify result cannot speak: some backends report a hostname mismatch with a
 * verify result of 0, and a handshake that fails before verification (a
 * protocol or cipher refusal) has no verify result at all.
 *
 * HTTP_TLS_NONE means the last attempt was not a TLS failure — including every
 * successful fetch, so a caller must check the transport error first. */
enum { HTTP_TLS_NONE = 0,
       HTTP_TLS_NO_LOCAL_ISSUER,     /* the server omitted an intermediate     */
       HTTP_TLS_EXPIRED,             /* the certificate's validity has passed  */
       HTTP_TLS_NOT_YET_VALID,       /* notBefore is in the future / bad clock */
       HTTP_TLS_HOSTNAME_MISMATCH,   /* a real certificate for another name    */
       HTTP_TLS_SELF_SIGNED,         /* signed by nobody but itself            */
       HTTP_TLS_REVOKED,             /* the CA withdrew it                     */
       HTTP_TLS_UNRECOGNIZED_NAME,   /* the server does not serve this SNI name */
       HTTP_TLS_HANDSHAKE,           /* refused before verification: protocol,
                                      * cipher or security level              */
       HTTP_TLS_OTHER };             /* a verification failure none of the above */
int http_last_tls_cause(void);
/* The host that answered this thread's last request, after any redirects
 * ("" when none was made). A body of the wrong shape that came from ANOTHER
 * host is a redirect, not a changed envelope. */
const char *http_last_effective_host(void);
/* Clear this thread's last transport error and TLS cause (start of a run). */
void http_reset_last_error(void);
/* One clause naming the cause, and one naming what to do about it. Both are
 * safe for any value, so a cause this build does not know still reads as a
 * sentence rather than as an empty string in a stored record. */
/* The stable machine slug for a cause ("no_local_issuer", "expired", …) —
 * the `tls_cause` field every fetch-failure record carries. It was a ternary
 * chain written out twice, in lib/hpengine.c and core/scheduler.c; one copy
 * now, beside its label and remedy. */
const char *http_tls_cause_name(int cause);
const char *http_tls_cause_label(int cause);
const char *http_tls_cause_remedy(int cause);

/* Per-client log of the distinct hosts contacted (every http_request goes
 * through one client). Lets the OSINT dispatcher attribute a service's output
 * to the real upstream providers it hit — automatic source attribution for
 * every HTTP collector, no per-collector code. The dispatcher creates a fresh
 * client per service call, so the log is naturally scoped to that call. */
int  http_client_host_count(http_client *c);
/* i-th distinct host (0-based). Writes request count + whether any response
 * was 2xx/3xx into the out params (either may be NULL). Returns NULL if i is
 * out of range. The pointer is owned by the client. */
const char *http_client_host_at(http_client *c, int i,
                                 int *out_requests, int *out_ok);
/* The last HTTP status the i-th host answered; 0 when no exchange with it
 * completed (transport failure) or i is out of range. */
long http_client_host_status(http_client *c, int i);
/* Response body bytes received through this client over its lifetime (every
 * attempt, retries included) and the number of attempts. The scheduler makes
 * one client per run, so these are the run's transfer size — the figure
 * fetch_log.bytes_fetched records and the source detail page shows. */
unsigned long long http_client_bytes_in(const http_client *c);
int                http_client_request_count(const http_client *c);
/* Fold a worker's client into the run's: bytes, attempts and the host log.
 * A collector that fans out over its own clients (one per worker) calls this
 * as each worker finishes, so the run line, fetch_log.bytes_fetched and the
 * fetch-failure disclosure's hosts see every request the run made, not only
 * the ones on ctx->http.
 *
 * Threads: since 74ac6620 a per-client mutex (stat_mu) guards every WRITE to
 * the counters and the host log, so several threads may make requests through
 * one client, and `dst` here may still be in use by other threads (this takes
 * dst's lock). What the lock does NOT cover: `src` is read without a lock, so
 * its worker must have finished with it; the readers above
 * (http_client_bytes_in, _request_count, _host_count, _host_at, _host_status)
 * are unlocked, so read them once the threads are done; and the connection
 * cache is per THREAD by default — with $JO_HTTP_SHARE_PER_RUN=1 a client owns
 * one curl share with no lock callbacks, which is not safe to use from two
 * threads at once. A session client's cookie jar has its own locks. */
void               http_client_absorb(http_client *dst, const http_client *src);

/* TESTS ONLY: record a host in the log as though a request had been made,
 * without making one. `core/scheduler.c`'s fetch-failure disclosure branches on
 * "every host answered and the collector still returned non-zero", which is the
 * case that reaches a maintenance page served as a 200 — and no unit test can
 * reach it, because the host log is only ever written by a real transfer and
 * these tests make no network calls. Same role as
 * hostgate_camera_test_allow_lan(): a hook that exists so a decision can be
 * pinned rather than only measured in production. */
void http_client_test_log_host(http_client *c, const char *url, long status);

/* `url` with an OPTIONAL per-host query credential appended, or NULL when it
 * goes out as written. Today: $OPENALEX_API_KEY on api.openalex.org, and
 * $JO_CONTACT_MAILTO (as mailto=) on api.openalex.org and api.crossref.org.
 * Exposed for tests; the engine applies it inside the request, never in a
 * string that is logged. malloc'd, caller frees. */
char *http_optional_key_url(const char *url);

#endif
