/* lib/feedlib.h — shared source toolkit. P4: HTTP-GET-JSON. RSS/Atom, GTFS-RT
 * (protobuf-c), HTML scrape, CSV are added here as P5 waves need them — each
 * source.c stays tiny by leaning on this. */
#ifndef JO_FEEDLIB_H
#define JO_FEEDLIB_H
#include "../third_party/cJSON.h"
#include "../core/httpclient.h"

/* GET url, parse JSON. Returns cJSON* (caller cJSON_Delete) or NULL. */
cJSON *feed_get_json(http_client *http, const char *url, int timeout_ms);

/* Like feed_get_json but with extra request headers (NULL-terminated array of
 * "Key: value" strings, or NULL). For API-key'd JSON endpoints. */
cJSON *feed_get_json_h(http_client *http, const char *url,
                       const char *const *headers, int timeout_ms);

/* What this thread's most recent feed_get_json / feed_get_json_h /
 * feed_post_json call met, for a caller that got NULL back and must say WHY:
 * the HTTP status, FEED_ST_TRANSPORT when the exchange never completed, or
 * FEED_ST_UNPARSED for a 2xx whose body was not JSON. FEED_ST_UNKNOWN after
 * feed_last_json_status_reset() until one of those calls records something,
 * so a page walker whose fetch callback does not go through them can tell
 * "unknown" from a real status. Per thread: collectors run concurrently. */
#define FEED_ST_UNKNOWN   (-1L)
#define FEED_ST_TRANSPORT   0L
#define FEED_ST_UNPARSED  (-2L)
long feed_last_json_status(void);
void feed_last_json_status_reset(void);
/* "HTTP 304", "a transport failure", "an HTTP 200 whose body was not JSON",
 * "an unrecorded failure" — the words a truncation notice uses for `st`. */
void feed_status_describe(long st, char *out, size_t cap);

/* The body of this thread's most recent feed_get_text / feed_get_text_max
 * call WHEN THAT CALL WAS REFUSED (non-2xx), else NULL. Bounded at 64 KB,
 * owned by the library, valid until this thread's next text fetch. It exists
 * for one question — did the refusal say the service is in maintenance
 * (jo_body_says_maintenance, lib/jocore.h), whose remedy is to wait — and is
 * deliberately NOT returned as data: a refused body is never a record. */
const char *feed_last_failed_body(void);

/* TEST SEAM: record an outcome as if a fetch on this thread had met it, so a
 * unit test can exercise a reader of the two accessors above without a server.
 * No collector calls it. */
void feed_test_set_last(long status, const char *failed_body);

/* GET url, return raw body (malloc'd, caller frees) or NULL.
 *
 * Since 2026-11-16 the text path records its outcome in the SAME per-thread
 * slot the JSON calls use, so after a NULL a caller can ask
 * feed_last_json_status() for the HTTP status (or FEED_ST_TRANSPORT) and
 * feed_last_failed_body() for what a non-2xx answer SAID. FEED_ST_UNPARSED is
 * never set here: text has no parse. */
char *feed_get_text(http_client *http, const char *url, int timeout_ms);

/* feed_get_text with a response-body ceiling for this one fetch (0 = the
 * default). For a row whose complete answer is one file larger than the 64 MB
 * security default — see http_request_max() in core/httpclient.h. */
char *feed_get_text_max(http_client *http, const char *url, int timeout_ms,
                        size_t max_body);

/* POST `body` to url with extra headers (NULL-terminated "K: v" array, set
 * Content-Type there), parse JSON reply. cJSON* (caller cJSON_Delete) or
 * NULL. Backs the POST+JSON-body collectors (osv-dev, quake360-jp, …). */
cJSON *feed_post_json(http_client *http, const char *url, const char *body,
                      const char *const *headers, int timeout_ms);

/* Port of intelHelpers.intelHashKey: sha1( for each non-null part: part,"|" )
 * → first 20 hex chars into out (>=21 bytes). NULL parts skipped. */
void feed_hash_key(char *out21, const char *const *parts, int n);

/* The other joined-SHA-1 shape: separator only BETWEEN parts, full 40 hex
 * chars into out (>=41 bytes). station_clusterer's cluster_uid hashes
 * member_uids.join('|'), which is a different input string from
 * feed_hash_key's trailing-pipe form — the two are not interchangeable. */
void feed_hash_join(char *out41, const char *const *parts, int n);

/* Is `url`'s host under .jp? The one gate on "read a non-UTF-8 body as
 * Shift_JIS". Exported (rather than static in feedlib.c) because jocore.h's
 * jo_get() has the identical decision to make for 133 collectors, and two
 * copies of a host test is how the two answers drift. Port, userinfo, path and
 * query are all handled; `something.jp.evil.com` is NOT a match. */
int feed_url_host_is_jp(const char *url);

#endif
