/* lib/hpengine.c — see hpengine.h.
 *
 * Real fetch or honest empty, everywhere. The only values that ever reach the
 * sink are bytes that came back from the upstream endpoint in this run; there
 * is no default record, no cached sample, no "source found" placeholder. A row
 * that cannot fetch emits zero items and logs why. */
#include "hpengine.h"
#include "jsonlist.h"      /* jsonlist_emit: page_walk rows are walked by pw_next_page, as VJSON is */
#include "pagewalk.h"      /* jo_page_max: the tree's one page ceiling */
#include "feedlib.h"       /* feed_status_body_is_declared_empty, FEED_ST_* — shared with the walkers */
#include "../core/url_override.h"
#include "csv.h"
#include "xlsx.h"
#include "zipread.h"     /* a body that arrives as a ZIP — see the page loop */
#include "osintemit.h"   /* jo_shape_notice(): schema drift reported as data */
#include "_credential_notice.inc"  /* jo_needs_credential — the key_env gate below */
#include "htmlparse.h"   /* the one anchor scanner + dedupe set */
#include "json5.h"       /* json_lenient: a JavaScript literal re-spelled as JSON */
#include "seenset.h"     /* the XML flatten's key index: no field bound, so no linear lookup */
#include "datetok.h"     /* {date…} tokens, shared with the VJSON fleet */
#include "jocore.h"      /* jo_memmem: memmem() is not declared without _GNU_SOURCE */
#include "geompoint.h"   /* geo_representative_point: one copy, shared with lib/geojson.c */
#include "../core/httpclient.h"
#include "../third_party/cJSON.h"
#include "jsonbig.h"      /* exact integers beyond 2^53: ids must not collide */
#include "utf8.h"         /* utf8_complete_len: a cut label never splits a character */
#include <ctype.h>
#include <arpa/inet.h>  /* inet_pton: {qptr} */
#include <netdb.h>      /* getaddrinfo: {qaddr} */
#include <sys/socket.h>
#include <math.h>
#include <limits.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>       /* {date…} and {ago:N} tokens: time() */
#include <unistd.h>     /* usleep: page_delay_ms */
#include <pthread.h>    /* the lazily-sorted spec table (hp_lookup) */
#include "joenv.h"

/* NOTHING IN A RECORD IS DROPPED BY THE FLATTEN (2026-12-06, the owner's
 * decision: "keep all data"). It had three bounds, each stamped when it bit:
 * 2,048 fields a record (`_fields_dropped`), 256 elements an array
 * (`_array_truncated`) and 8 levels of nesting. They date from the engine's
 * first day (2026-07-30), when they were 160 / 12 / 4 and silent, and were
 * raised and stamped the same day; the reasoning was "set well above any real
 * record", made for records of named fields. It was not true of GEOMETRY: a
 * GeoJSON or Esri shape flattens to one key per coordinate, so every polygon
 * of more than 256 vertices a ring was cut, and a polygon of a dozen rings
 * spent the whole field budget and lost the properties after it.
 *
 * What replaces them keeps every value and bounds only the SHAPE of what is
 * stored:
 *   - no field count and no array length: every scalar is flattened;
 *   - a nested numeric array too large to be worth one key a number (more
 *     than HP_WHOLE_NUM_ELEMS elements at a level, or HP_MAT_FLAT_LEAVES
 *     numbers) is stored whole as its JSON text under its own key — a shape,
 *     a long numeric series — and a GeoJSON geometry goes whole to the item's
 *     geometry column (hp_geom_capture);
 *   - past HP_FLAT_DEPTH levels a subtree is stored whole as its JSON text
 *     rather than walked, so the recursion is bounded by a constant on a
 *     512 KB thread stack (macOS's default for a secondary thread) and still
 *     nothing is lost.
 * Below those sizes a record flattens byte for byte as it always did, so a
 * row's keys and every stored uid are unchanged. `_fields_dropped` now means
 * only an allocation that failed. */
#define HP_WHOLE_NUM_ELEMS  256
#define HP_MAT_FLAT_LEAVES 1024
#define HP_FLAT_DEPTH        32   /* exhaustive-ok: recursion bound; deeper subtrees are stored whole, not dropped */
#define HP_HTTP_TIMEOUT 20000

/* HP_LOGURL (a URL as it may appear in a log line, query cut) lives in
 * lib/jocore.h, shared with pagewalk, jsonstream and arcgis_dir. */

/* The page size a URL asks for in its query (Count=1000, limit=32000,
 * rows=500, ...), or -1. Used only to recognise a one-request row whose answer
 * came back exactly that full: KKJ caps Count at 1,000 and honours no offset,
 * so a reply of exactly 1,000 with no stated total is a cut, not a whole. */
static long hp_url_size_param(const char *u) {
  return pw_url_size_any(u);   /* the spelling list lives in lib/pagewalk.c */
}

/* The size a ONE-REQUEST answer is full at: the URL's size parameter, lowered
 * to the server's own documented ceiling where the host caps below what was
 * asked. Nominatim's /search documents `limit` as "cannot be more than 40", so
 * OPENSTREETMAP_NOMINATIM's limit=50 came back with 40 and never read as full
 * — the exact-equality test saw 40 != 50 and disclosed nothing. Only caps an
 * upstream DOCUMENTS belong here; a guessed cap would flag honest short
 * answers as cuts. -1 when the URL states no size. */
static long hp_url_full_size(const char *u) {
  static const struct { const char *host, *path; long cap; } CAPS[] = {
    { "nominatim.openstreetmap.org", "/search", 40 },  /* nominatim.org/release-docs/latest/api/Search/ */
    { NULL, NULL, 0 } };
  long n = hp_url_size_param(u);
  if (n <= 0 || !u) return n;
  char *h = pw_host_of(u);
  if (!h) return n;
  const char *path = strstr(u, "://");
  path = path ? strchr(path + 3, '/') : NULL;
  for (int i = 0; CAPS[i].host; i++)
    if (!strcasecmp(h, CAPS[i].host) && path &&
        !strncmp(path, CAPS[i].path, strlen(CAPS[i].path)) && n > CAPS[i].cap)
      n = CAPS[i].cap;
  free(h);
  return n;
}
/* The page ceiling for a row that declares its own paging is jo_page_max()
 * (lib/pagewalk.c) — the SAME bound and the same $JO_PAGE_MAX knob as the
 * generated fleet and as this engine's own page_walk rows. It was a private
 * `10` here with no environment override, so these rows stopped at half the
 * tree's documented depth and no setting could move them: 1,919 scheduled rows
 * declare page_param/next_path/{page} with no per-row page_max. A row that
 * genuinely wants a different depth still says so in `page_max`. */
/* The detail budget is a COUNT and a CLOCK, and the clock is the one that
 * normally binds. It used to be a count of 25, applied to all ~633 rows that
 * declare a second hop: a CQC provider list is 1,000 records a page, so 975 of
 * every page's records shipped as `_detail_pending` — a per-record flag nobody
 * aggregates — and the run line, the fetch_log and the truncation notice all
 * reported a complete run. A count is the wrong unit for politeness anyway:
 * core/hostgate.c already spaces requests to one host, so what a run actually
 * spends is TIME on that host, and a fast host can afford far more hops in the
 * same budget than a slow one. So: up to 1,000 hops, inside 120 s of detail
 * fetching per run (JO_HP_DETAIL_MAX / JO_HP_DETAIL_SEC), and whatever the
 * budget did not reach is disclosed as a collector-truncation-notice. */
#define HP_DETAIL_MAX_DEF 1000  /* exhaustive-ok: request budget, disclosed */
#define HP_DETAIL_SEC_DEF  120  /* exhaustive-ok: time budget, disclosed    */

/* Grown on demand rather than fixed. The fixed HP_MAX_SOURCES array silently
 * ate every row past the cap: measured 2026-08-22, 1,481 rows were dropped at
 * boot — batches 18 and 19 alone register more than 1,024 between them, so most
 * of two batches was registered into nothing. It did print a line per drop, but
 * 1,481 lines of stderr at startup is not a signal anyone receives, and
 * /api/status showed no trace of it. A registry that cannot hold the registry
 * is not a bound worth keeping. */
static const hp_source **g_specs = NULL;
static int g_nspecs = 0;
static int g_cspecs = 0;

/* ── small utilities ─────────────────────────────────────────────────────── */

static char *hp_dup(const char *s) { return s ? strdup(s) : NULL; }

static char *hp_urlenc(const char *s) {
  if (!s) s = "";
  size_t n = strlen(s);
  char *out = malloc(n * 3 + 1);
  if (!out) return NULL;
  static const char hx[] = "0123456789ABCDEF";
  size_t j = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[j++] = (char)c;
    else { out[j++] = '%'; out[j++] = hx[c >> 4]; out[j++] = hx[c & 15]; }
  }
  out[j] = 0;
  return out;
}

/* A value placed in the PATH of a link template (no `?` before its {v}):
 * keep every character that structures a URL -- RFC 3986's unreserved and
 * reserved sets and an existing %XX -- and percent-encode only what may not
 * appear in a URL (space, controls, non-ASCII, `"<>\^`{|}`). hp_urlenc
 * encoded the `/` too, so a row linking a stored path to its host built a
 * dead link: https://static.cninfo.com.cn/finalpage%2F2025-12-01%2F1.PDF
 * (CNINFO announcement PDFs) and https://ardata.cy.gov.tw%2Fapi%2Fv1%2F...
 * (Control Yuan downloads), 2026-12-19. A value in a query (`?x={v}`) keeps
 * the full encoding: there a `&` or `=` inside it would split the parameter. */
static char *hp_urlenc_path(const char *s) {
  if (!s) s = "";
  size_t n = strlen(s);
  char *out = malloc(n * 3 + 1);
  if (!out) return NULL;
  static const char hx[] = "0123456789ABCDEF";
  size_t j = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (isalnum(c) || strchr("-._~:/?#[]@!$&'()*+,;=%", c))
      out[j++] = (char)c;
    else { out[j++] = '%'; out[j++] = hx[c >> 4]; out[j++] = hx[c & 15]; }
  }
  out[j] = 0;
  return out;
}

/* base64 of "<s>:" — HTTP Basic with an empty password, which is how the
 * Companies House / Prozorro style key-as-username APIs authenticate. */
/* base64 of `s` AS GIVEN: {keybasic}. For a basic-auth pair the operator
 * stores whole ("ACxxxx:token", Twilio), where {keyb64} would append a second
 * ':' and send the wrong credentials. */
static char *hp_b64_raw(const char *s) {
  static const char T[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if (!s) s = "";
  size_t n = strlen(s);
  char *out = malloc(((n + 2) / 3) * 4 + 1);
  if (!out) return NULL;
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    unsigned v = (unsigned char)s[i] << 16;
    if (i + 1 < n) v |= (unsigned char)s[i + 1] << 8;
    if (i + 2 < n) v |= (unsigned char)s[i + 2];
    out[o++] = T[(v >> 18) & 63];
    out[o++] = T[(v >> 12) & 63];
    out[o++] = (i + 1 < n) ? T[(v >> 6) & 63] : '=';
    out[o++] = (i + 2 < n) ? T[v & 63]        : '=';
  }
  out[o] = 0;
  return out;
}

static char *hp_b64_userpass(const char *s) {
  static const char T[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if (!s) s = "";
  size_t n = strlen(s) + 1;                 /* + the ':' */
  char *in = malloc(n + 1);
  if (!in) return NULL;
  snprintf(in, n + 1, "%s:", s);
  char *out = malloc(((n + 2) / 3) * 4 + 1);
  if (!out) { free(in); return NULL; }
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    unsigned v = (unsigned char)in[i] << 16;
    if (i + 1 < n) v |= (unsigned char)in[i + 1] << 8;
    if (i + 2 < n) v |= (unsigned char)in[i + 2];
    out[o++] = T[(v >> 18) & 63];
    out[o++] = T[(v >> 12) & 63];
    out[o++] = (i + 1 < n) ? T[(v >> 6) & 63] : '=';
    out[o++] = (i + 2 < n) ? T[v & 63]        : '=';
  }
  out[o] = 0;
  free(in);
  return out;
}

/* A coordinate entity: exactly two decimal numbers, "35.68,139.76" or
 * "35.68 139.76", latitude first, each within its range. Anything else leaves
 * both NULL, and hp_needs_missing() then keeps a {qlat}/{qlon} row from firing
 * a half-built URL — the same contract {qd} and {qh} have. It exists because a
 * reverse geocoder or a radius query takes latitude and longitude as TWO
 * parameters and an entity is ONE string: before it such an endpoint could not
 * be written as a row at all (batch 70 recorded five as inexpressible). */
static void hp_latlon_of(const char *e, char **lat, char **lon) {
  *lat = *lon = NULL;
  if (!e) return;
  char *end1 = NULL, *end2 = NULL;
  while (*e == ' ') e++;
  const char *a = e;
  double la = strtod(a, &end1);
  if (end1 == a) return;
  const char *b = end1;
  while (*b == ' ' || *b == ',' || *b == ';') b++;
  if (b == end1) return;                       /* no separator at all */
  double lo = strtod(b, &end2);
  if (end2 == b) return;
  while (*end2 == ' ') end2++;
  if (*end2) return;                           /* trailing text: not a pair */
  if (la < -90.0 || la > 90.0 || lo < -180.0 || lo > 180.0) return;
  for (const char *p = a; p < end1; p++) if (!strchr("+-.0123456789", *p)) return;
  for (const char *p = b; p < end2 && *p != ' '; p++) if (!strchr("+-.0123456789", *p)) return;
  size_t n1 = (size_t)(end1 - a), n2 = 0;
  while (b[n2] && b[n2] != ' ') n2++;
  *lat = malloc(n1 + 1); *lon = malloc(n2 + 1);
  if (!*lat || !*lon) { free(*lat); free(*lon); *lat = *lon = NULL; return; }
  memcpy(*lat, a, n1); (*lat)[n1] = 0;
  memcpy(*lon, b, n2); (*lon)[n2] = 0;
}

/* {qptr}: the reverse-DNS name of an IP address entity — "8.8.8.8" →
 * "8.8.8.8.in-addr.arpa" reversed, an IPv6 address → its 32 nibbles reversed
 * under ip6.arpa. A PTR question needs the octets REVERSED, which no other
 * token does (batch 70 recorded two OSINTsaas PTR lookups as inexpressible).
 * Anything that is not an address leaves it NULL, and hp_needs_missing() keeps
 * the row from firing. */
static char *hp_ptr_of(const char *e) {
  if (!e) return NULL;
  while (*e == ' ') e++;
  char buf[64];
  size_t n = strlen(e);
  while (n && e[n - 1] == ' ') n--;
  if (!n || n >= sizeof buf) return NULL;
  memcpy(buf, e, n); buf[n] = 0;
  unsigned char a4[4], a6[16];
  if (inet_pton(AF_INET, buf, a4) == 1) {
    char *o = malloc(40);
    if (o) snprintf(o, 40, "%u.%u.%u.%u.in-addr.arpa", a4[3], a4[2], a4[1], a4[0]);
    return o;
  }
  if (inet_pton(AF_INET6, buf, a6) == 1) {
    static const char H[] = "0123456789abcdef";
    char *o = malloc(64 + 9 + 1), *q = o;
    if (!o) return NULL;
    for (int i = 15; i >= 0; i--) {
      *q++ = H[a6[i] & 15]; *q++ = '.';
      *q++ = H[a6[i] >> 4]; *q++ = '.';
    }
    strcpy(q, "ip6.arpa");
    return o;
  }
  return NULL;
}

/* {qaddr}: one public address the host entity resolves to, for an API that
 * names an endpoint by host AND address (SSL Labs' getEndpointData, whose
 * fromCache=on answers only from a stored report and never starts a scan).
 * Resolved only when a row's template uses the token, so no other row makes a
 * DNS query. IPv4 is preferred, as SSL Labs assesses it first. A name that
 * resolves only to loopback, private, link-local, CGNAT or unique-local space
 * yields NULL: handing an internal address to a third party is a leak, and
 * hp_needs_missing() then keeps the row from firing. */
static int hp_addr_public4(const unsigned char *a) {
  if (a[0] == 0 || a[0] == 10 || a[0] == 127) return 0;
  if (a[0] == 169 && a[1] == 254) return 0;
  if (a[0] == 172 && (a[1] & 0xf0) == 16) return 0;
  if (a[0] == 192 && a[1] == 168) return 0;
  if (a[0] == 100 && (a[1] & 0xc0) == 64) return 0;
  if (a[0] >= 224) return 0;
  return 1;
}
static int hp_addr_public6(const unsigned char *a) {
  static const unsigned char z[16] = {0};
  if (!memcmp(a, z, 15) && (a[15] == 0 || a[15] == 1)) return 0;   /* :: ::1 */
  if ((a[0] & 0xfe) == 0xfc) return 0;                              /* fc00::/7 */
  if (a[0] == 0xfe && (a[1] & 0xc0) == 0x80) return 0;              /* fe80::/10 */
  if (a[0] == 0xff) return 0;                                       /* multicast */
  if (!memcmp(a, z, 10) && a[10] == 0xff && a[11] == 0xff)          /* v4-mapped */
    return hp_addr_public4(a + 12);
  return 1;
}
static char *hp_addr_of(const char *host) {
  if (!host || !*host) return NULL;
  struct addrinfo hints, *res = NULL;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return NULL;
  char buf[INET6_ADDRSTRLEN] = {0}; int found = 0;
  for (int pass = 0; pass < 2 && !found; pass++) {      /* IPv4 first, then IPv6 */
    for (struct addrinfo *ai = res; ai && !found; ai = ai->ai_next) {
      if (pass == 0 && ai->ai_family == AF_INET) {
        const unsigned char *a = (const unsigned char *)&((struct sockaddr_in *)ai->ai_addr)->sin_addr;
        if (hp_addr_public4(a) && inet_ntop(AF_INET, a, buf, sizeof buf)) found = 1;
      } else if (pass == 1 && ai->ai_family == AF_INET6) {
        const unsigned char *a = (const unsigned char *)&((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr;
        if (hp_addr_public6(a) && inet_ntop(AF_INET6, a, buf, sizeof buf)) found = 1;
      }
    }
  }
  freeaddrinfo(res);
  return found ? strdup(buf) : NULL;
}

/* A two-part entity, "system:name" or "system/name": the text before the
 * FIRST ':' or '/' (lower-cased) and everything after it, each URL-encoded.
 * For an endpoint whose path takes two identifiers that one entity has to
 * carry — deps.dev's /systems/{system}/packages/{name} — which before this
 * could only be written by expanding the SAME entity twice (2026-12-06,
 * DEPSDEV_V3_PACKAGE). Either half empty, or no separator: both NULL, and
 * hp_needs_missing() keeps a {qa}/{qb} row from firing. An npm scope keeps
 * its slash in the second half ("npm/@types/node" -> npm, @types/node). */
static void hp_pair_of(const char *e, char **a, char **b) {
  *a = *b = NULL;
  if (!e) return;
  while (*e == ' ') e++;
  size_t n = strcspn(e, ":/");
  if (n == 0 || !e[n] || !e[n + 1]) return;
  char *head = malloc(n + 1);
  if (!head) return;
  for (size_t i = 0; i < n; i++) head[i] = (char)tolower((unsigned char)e[i]);
  head[n] = 0;
  *a = hp_urlenc(head);
  *b = hp_urlenc(e + n + 1);
  free(head);
  if (!*a || !*b) { free(*a); free(*b); *a = *b = NULL; }
}

/* What a run's form_url page offered (hpengine.h `form_url`): every named
 * <input>, its value already URL-encoded, and {form} assembled once. */
typedef struct {
  html_input *in;    /* lib/htmlparse.h html_inputs(), page order          */
  char **enc;        /* enc[i]: in[i].value URL-encoded                    */
  char **hv;         /* hv[i]: in[i].value for a HEADER: control chars out */
  int n;
  char *all;         /* {form}: name=value&… as hpengine.h describes       */
} hp_form;

static void hp_form_free(hp_form *f) {
  if (!f) return;
  for (int i = 0; i < f->n; i++) {
    free(f->enc ? f->enc[i] : NULL);
    free(f->hv ? f->hv[i] : NULL);
  }
  free(f->enc);
  free(f->hv);
  html_inputs_free(f->in, f->n);
  free(f->all);
  free(f);
}

/* The first input named exactly `name` (length `nl`), or -1. */
static int hp_form_find(const hp_form *f, const char *name, size_t nl) {
  for (int i = 0; f && i < f->n; i++)
    if (strlen(f->in[i].name) == nl && !strncmp(f->in[i].name, name, nl)) return i;
  return -1;
}

/* Derived forms of the pivot entity. Every pointer member is malloc'd or NULL.
 * The scalars below them drive the {date…} and {page}/{offset…} tokens. */
typedef struct {
  char *raw, *enc, *digits, *cik10, *host, *user, *lower, *upper, *nospace,
       *key, *keyb64;
  char *lat, *lon;   /* {qlat}/{qlon}: the two numbers of a "lat,lon" entity  */
  char *ptr;         /* {qptr}: the reverse-DNS name of an IP entity          */
  char *addr;        /* {qaddr}: a public address the host resolves to        */
  char *bin;         /* {qbin}: at most the first 8 digits, NULL under 6      */
  char *path;        /* {qpath}: the entity encoded as PATH SEGMENTS ('/' kept) */
  char *key1, *key2; /* {key1}/{key2}: a key stored "a:b", split at the 1st ':' */
  char *keybasic;    /* {keybasic}: base64 of the key exactly as stored       */
  char *token;       /* {token}: the access token token_url exchanged for     */
  char *pa, *pb;     /* {qa}/{qb}: the halves of a "system:name" entity       */
  char *idx;         /* {idx}: the edition index_capture read off the index  */
  char *sqls;        /* {qsql}: the entity as a SQL string literal's inside  */
  char *jsons;       /* {qjson}: the entity as a JSON string literal's inside */
  time_t now;        /* the run's instant; {date…} tokens are relative to it */
  int    tz_min;     /* minutes east of UTC the date is rendered in          */
  int    day_shift;  /* steps taken back by date_back …                      */
  char   shift_unit; /* … each one this unit: 'd' 'w' 'm' 'y'                */
  int    pg_set;     /* {page}/{offset…} are expanded only once this is set  */
  char   date_stamp[64]; /* the first {date…} as rendered: date_field's value */
  long   pg_page, pg_offset, pg_size;
  int    win_set;    /* {wstart}/{wend} render only once this is set         */
  time_t win_start, win_end;   /* this run's date window (hpengine.h)        */
  hp_form *form;     /* {form…}: the run's form_url page; NULL until read     */
} hp_vars;

/* ── date tokens: lib/datetok.c is the one implementation ────────────── *
 * They exist for the upstreams that publish one answer per DAY (a gazette's
 * notes for a date, a daily register file): without them such a row had to
 * pin the date it was authored on, and then fetched that one day forever
 * while reporting success. Both spellings render through datetok:
 * `{date-2d:%Y%m%d}` and main's `{date:FORMAT:±N}` (the offset is the text
 * after the LAST ':' only when it is a signed integer, so `%H:%M` parses).
 * An offset lets a row ask for a day already complete where the upstream
 * lives — "-2" is a finished day in every timezone at any hour. A token that
 * does not render is left verbatim, as any unknown token is. */
static int hp_render_date(const char *spec, size_t n, const hp_vars *v,
                          char *out, size_t cap) {
  return datetok_render(spec, n, v->now, v->tz_min, v->day_shift, v->shift_unit,
                        out, cap);
}
static int hp_has_date_token(const char *s) { return datetok_present(s); }

/* ── {wstart} / {wend}: the ends of THIS run's date window (window_days).
 *
 * Rendered in the row's own timezone, like every other date here, and through
 * strftime so an upstream that wants `20260101` gets it: `{wstart:%Y%m%d}`.
 * Deliberately NOT routed through datetok — a datetok spec is relative to
 * `now`, and these two are absolute instants the cycle chose. */
static int hp_render_window(const char *spec, size_t n, const hp_vars *v,
                            char *out, size_t cap) {
  time_t when;
  size_t name;
  if (n >= 6 && !strncmp(spec, "wstart", 6))    { when = v->win_start; name = 6; }
  else if (n >= 4 && !strncmp(spec, "wend", 4)) { when = v->win_end;   name = 4; }
  else return 0;
  const char *fmt = "%Y-%m-%d";
  char fbuf[64];
  if (n > name) {
    if (spec[name] != ':' || n - name - 1 >= sizeof fbuf) return 0;
    memcpy(fbuf, spec + name + 1, n - name - 1);
    fbuf[n - name - 1] = 0;
    fmt = fbuf;
  }
  time_t shifted = when + (time_t)v->tz_min * 60;
  struct tm tmv;
  if (!gmtime_r(&shifted, &tmv)) return 0;
  return strftime(out, cap, fmt, &tmv) > 0;
}
/* Does `s` ask for a window at all? Without this a window_days row with no
 * token would read one window's worth and look exactly like a row that read
 * the whole collection. */
static int hp_has_window_token(const char *s) {
  return s && (strstr(s, "{wstart") || strstr(s, "{wend"));
}

/* The first {date…} token of `tmpl` as this run renders it (date_field). */
static void hp_first_date(const char *tmpl, const hp_vars *v, char *out, size_t cap) {
  out[0] = 0;
  for (const char *p = tmpl ? strstr(tmpl, "{date") : NULL; p; p = strstr(p + 1, "{date")) {
    const char *close = strchr(p, '}');
    if (close && strchr("}+-:", p[5]) &&
        hp_render_date(p + 1, (size_t)(close - p - 1), v, out, cap))
      return;
  }
  out[0] = 0;
}

/* date_field: stamp the record before it is keyed. Called from BOTH the
 * collision map and the emitter so the two derive the same uid. A record that
 * already carries the field keeps its own value. */
static void hp_stamp_date(const hp_source *s, const hp_vars *v, cJSON *flat) {
  if (!s->date_field || !*s->date_field || !v->date_stamp[0] || !cJSON_IsObject(flat)) return;
  if (cJSON_GetObjectItemCaseSensitive(flat, s->date_field)) return;
  cJSON_AddStringToObject(flat, s->date_field, v->date_stamp);
}

/* {page} {offset} {offset1} {offset_end} {size}: the per-page values of a walk
 * whose page lives in the PATH (EPA Envirofacts `rows/{offset}:{offset_end}`)
 * or in a POST BODY (`{"pageNum":{page}}`), where no query parameter reaches. */
static char *hp_jsonp_inner(const char *body);   /* defined beside hp_run_json */

static int hp_has_page_token(const char *s) {
  return s && (strstr(s, "{page}") || strstr(s, "{offset}") ||
               strstr(s, "{offset1}") || strstr(s, "{offset_end}") ||
               strstr(s, "{size}"));
}

static void hp_vars_free(hp_vars *v) {
  free(v->raw); free(v->enc); free(v->digits); free(v->cik10); free(v->host);
  free(v->user); free(v->lower); free(v->upper); free(v->nospace);
  free(v->key); free(v->keyb64);
  free(v->lat); free(v->lon); free(v->ptr); free(v->addr); free(v->bin); free(v->path);
  free(v->key1); free(v->key2); free(v->keybasic); free(v->token);
  free(v->idx); free(v->sqls); free(v->jsons);
  free(v->pa); free(v->pb);
  hp_form_free(v->form);
  memset(v, 0, sizeof *v);
}

/* Host of a URL: lib/pagewalk.c owns it (the cross-host rule is the paging core's). */
static char *hp_host_of(const char *s) { return pw_host_of(s); }







static char *hp_user_of(const char *s) {
  const char *at = s ? strchr(s, '@') : NULL;
  if (!at || at == s) return NULL;
  size_t n = (size_t)(at - s);
  char *out = malloc(n + 1);
  if (!out) return NULL;
  memcpy(out, s, n);
  out[n] = 0;
  return out;
}

static char *hp_digits_of(const char *s) {
  if (!s) return NULL;
  char *out = malloc(strlen(s) + 1);
  if (!out) return NULL;
  size_t j = 0;
  for (const char *p = s; *p; p++) if (isdigit((unsigned char)*p)) out[j++] = *p;
  out[j] = 0;
  if (!j) { free(out); return NULL; }
  return out;
}

static char *hp_case_of(const char *s, int up) {
  if (!s) return NULL;
  char *out = strdup(s);
  if (!out) return NULL;
  for (char *p = out; *p; p++)
    *p = up ? (char)toupper((unsigned char)*p) : (char)tolower((unsigned char)*p);
  return out;
}

static char *hp_nospace_of(const char *s) {
  if (!s) return NULL;
  char *out = malloc(strlen(s) + 1);
  if (!out) return NULL;
  size_t j = 0;
  for (const char *p = s; *p; p++) if (!isspace((unsigned char)*p)) out[j++] = *p;
  out[j] = 0;
  return out;
}

static void hp_vars_build(hp_vars *v, const char *entity, const char *key) {
  memset(v, 0, sizeof *v);
  v->raw = hp_dup(entity);
  v->enc = hp_urlenc(entity);
  char *d = hp_digits_of(entity);
  if (d) {
    v->digits = d;
    /* {qbin}: a card's issuer is named by its first 6 to 8 digits (the BIN/
     * IIN), so a row asking an issuer lookup never needs more. Sending a
     * whole card number to a third party for an answer its prefix gives
     * would be a leak the row's description could only warn about; this
     * token makes it impossible. Fewer than 6 digits is not a BIN at all. */
    if (strlen(d) >= 6) {
      size_t bn = strlen(d) > 8 ? 8 : strlen(d);
      v->bin = malloc(bn + 1);
      if (v->bin) { memcpy(v->bin, d, bn); v->bin[bn] = 0; }
    }
    size_t n = strlen(d);
    if (n <= 10) {
      v->cik10 = malloc(11);
      if (v->cik10) snprintf(v->cik10, 11, "%010llu", strtoull(d, NULL, 10));
    } else {
      v->cik10 = strdup(d);
    }
  }
  char *h = hp_host_of(entity); if (h) { v->host = hp_urlenc(h); free(h); }
  char *u = hp_user_of(entity); if (u) { v->user = hp_urlenc(u); free(u); }
  char *l = hp_case_of(entity, 0); if (l) { v->lower = hp_urlenc(l); free(l); }
  char *U = hp_case_of(entity, 1); if (U) { v->upper = hp_urlenc(U); free(U); }
  char *ns = hp_nospace_of(entity); if (ns) { v->nospace = hp_urlenc(ns); free(ns); }
  hp_latlon_of(entity, &v->lat, &v->lon);
  v->ptr = hp_ptr_of(entity);
  /* {qpath}: "gb/00102498" for an API that names a record by two path
   * segments (OpenCorporates' jurisdiction and number). Each segment is
   * percent-encoded and the '/' between them kept. An empty segment, a "."
   * or ".." segment, or a leading/trailing '/' leaves it NULL, so the entity
   * can never walk the URL out of the path the row wrote. */
  if (entity && *entity && entity[0] != '/' && entity[strlen(entity) - 1] != '/' &&
      !strstr(entity, "//")) {
    int bad = 0;
    for (const char *p = entity; *p && !bad; ) {
      const char *e = strchr(p, '/'); size_t n = e ? (size_t)(e - p) : strlen(p);
      if ((n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) bad = 1;
      p = e ? e + 1 : p + n;
    }
    if (!bad) {
      char *enc = hp_urlenc(entity);
      if (enc) {
        char *w = enc;
        for (char *r = enc; *r; ) {
          if (r[0] == '%' && r[1] == '2' && (r[2] == 'F' || r[2] == 'f')) { *w++ = '/'; r += 3; }
          else *w++ = *r++;
        }
        *w = 0;
        v->path = enc;
      }
    }
  }
  if (key) {
    v->key = hp_urlenc(key); v->keyb64 = hp_b64_userpass(key);
    v->keybasic = hp_b64_raw(key);
    /* Two credentials in one variable, "first:second" — a client id and its
     * secret, an account e-mail and its password. Split at the FIRST ':' so a
     * secret may contain one; with no ':' both stay NULL and a row naming them
     * does not fire (hp_needs_missing). */
    const char *c = strchr(key, ':');
    if (c && c > key && c[1]) {
      char *a = hp_dup(key); if (a) { a[c - key] = 0; v->key1 = hp_urlenc(a); free(a); }
      v->key2 = hp_urlenc(c + 1);
    }
  }
  hp_pair_of(entity, &v->pa, &v->pb);
  /* {qsql}: for an entity placed INSIDE a quoted SQL string ('{qsql}'). A
   * quote or backslash is backslash-escaped (BigQuery and MySQL string
   * syntax), control characters are dropped, then the whole is URL-encoded
   * like {q}. Without it an entity carrying an apostrophe - "ST. LUKE'S
   * SURGERY", O'Brien - ended the literal and the query failed, or worse,
   * read the rest of the entity as SQL. */
  if (entity) {
    size_t n = strlen(entity);
    char *e = malloc(n * 2 + 1);
    if (e) {
      char *o = e;
      for (const unsigned char *p = (const unsigned char *)entity; *p; p++) {
        if (*p < 0x20 || *p == 0x7f) continue;
        if (*p == '\'' || *p == '\\') *o++ = '\\';
        *o++ = (char)*p;
      }
      *o = 0;
      v->sqls = hp_urlenc(e);
      free(e);
    }
  }
  /* {qjson}: for an entity placed INSIDE a quoted JSON string in a POST body
   * ("{\"email\":\"{qjson}\"}"). A quote or backslash is backslash-escaped
   * and a control character becomes \u00XX; nothing is URL-encoded, because a
   * JSON body is not a URL. {Q} is inserted raw, so an entity carrying a
   * quote ended the string and the body no longer parsed - or, worse, the
   * rest of the entity was read as JSON keys. */
  if (entity) {
    size_t n = strlen(entity);
    char *e = malloc(n * 6 + 1);
    if (e) {
      char *o = e;
      for (const unsigned char *p = (const unsigned char *)entity; *p; p++) {
        if (*p < 0x20 || *p == 0x7f) { o += sprintf(o, "\\u%04x", *p); continue; }
        if (*p == '"' || *p == '\\') *o++ = '\\';
        *o++ = (char)*p;
      }
      *o = 0;
      v->jsons = e;
    }
  }
}

/* A URL as it may be STORED in a record (endpoint, detail_url, a notice's
 * failed_page_url): the row's expanded {key} (and {keyb64}) put back as the
 * literal tokens, credential-named query values and userinfo replaced
 * (pw_url_redact). Every hpengine record stored the expanded key in
 * properties_json under "endpoint" — 143 keyed rows' API keys readable by
 * anyone who could read the record (review 2026-12-13). malloc'd. */
static char *hp_str_replace_tok(const char *s, const char *tok, const char *val);
static char *hp_url_redact(const char *url, const hp_vars *v) {
  if (!url) return NULL;
  char *a = pw_url_redact(url, v && v->key && *v->key ? v->key : NULL);
  if (a && v && v->keyb64 && *v->keyb64 && strstr(a, v->keyb64)) {
    char *b = hp_str_replace_tok(a, v->keyb64, "{keyb64}");
    if (b) { free(a); a = b; }
  }
  return a;
}

/* Set `key=value` in a URL's query string: REPLACE an existing occurrence,
 * append only when there is none. This is lib/pagewalk.c's pw_url_set (the one
 * URL-parameter setter; a second copy here appended after a `#fragment`).
 *
 * WHY REPLACE AND NOT snprintf("%s&%s=%ld"): a row whose URL already named its
 * own page parameter got `...&pagina=1&pagina=2`, and a server that binds the
 * FIRST occurrence of a repeated parameter (Spring, JAX-RS) served page 1 for
 * every page of the walk: BR_PNCP_CONTRATOS lost 4,499 of 5,000 records with
 * every gate green. The URL is also where some upstreams REQUIRE the parameter
 * (PNCP answers 400 without `pagina`). Matching is on a real parameter
 * boundary, so paging on `page` does not rewrite `?homepage=x`. */
static char *hp_url_set_param(const char *url, const char *key, long value) {
  if (!url || !key || !*key) return NULL;
  return pw_url_set(url, key, value);
}

/* Read the integer the URL already binds to `key` (pw_url_int, the one reader):
 * 1 and *out only when the WHOLE value is an integer (a date or a composite is
 * not an offset); 0 otherwise, leaving *out untouched. */
static int hp_url_num_param(const char *url, const char *key, long *out) {
  if (!url || !key || !*key || !out) return 0;
  long v = pw_url_int(url, key);
  if (v < 0) return 0;
  *out = v;
  return 1;
}

/* THE PAGE SIZE A ROW'S OWN URL ASKS FOR, when the row does not declare one in
 * `page_size`. That is the usual case rather than the exception: on a
 * page-NUMBER API `page_size` would make the parameter an offset, so CLAUDE.md
 * says to put the size in the URL — and then the engine could not see it.
 *
 * The cost of not seeing it is that `yard` below is 0 on the SECOND request of
 * such a row, so "was the previous page short?" is unanswerable exactly when
 * it is first asked. Two rules that depend on it then could not apply:
 * pw_later_page_cut()'s (a failure after a short page is the end of the data,
 * not a truncation) and the byte-identical-repeat diagnosis (a repeat after a
 * short page is most likely the end of the feed, not an ignored parameter).
 * WordPress is the measured case: a site with 30 pages answers
 * `per_page=100&page=2` with the same 30 instead of the 400 the REST API
 * normally gives, so the row was told its page parameter was being ignored and
 * that pages had been skipped, while the site's own `x-wp-totalpages` said 1.
 *
 * The list is deliberately short and explicit. A parameter wrongly read as a
 * page size makes a cut walk look like a complete one, which is the direction
 * that loses data, so nothing is guessed from shape. */
static int hp_url_declared_size(const char *url) {
  /* The spellings are PW_PAGERS rows flagged PWP_HP: one table, not a list of
   * this engine's own. */
  long v = pw_declared_size_below(url, PWP_HP, 1000000);
  return v > 0 ? (int)v : 0;
}

/* {token} expansion. An unknown token is left verbatim so a typo shows up in
 * the logged URL instead of silently vanishing. `extra_name`/`extra_val`
 * inject the second-hop {v}. Returns malloc'd.
 *
 * {ago:<seconds>} is the only token that is not derived from the entity: it
 * expands to RFC 3339 UTC of (now - seconds), for an upstream whose only
 * ordering is "everything at or after this instant". The Go module index is
 * that shape — append-only from 2019-04-10, no reverse order and no "latest"
 * parameter — so a row without it walks forward from 2019 on every run and
 * never reaches today, which is a source that emits 40,000 records an hour
 * and tells you nothing new. `since={ago:7200}` makes the same row the live
 * publish tail. Evaluated once per run when the URL is expanded, not per
 * page, so a walk cannot slide out from under its own cursor. */
/* Every literal `tok` in `s` replaced by `val`; a new string, or NULL. */
static char *hp_str_replace_tok(const char *s, const char *tok, const char *val) {
  if (!s || !tok || !*tok || !val) return NULL;
  size_t tl = strlen(tok), vl = strlen(val), n = 0;
  for (const char *p = strstr(s, tok); p; p = strstr(p + tl, tok)) n++;
  char *out = malloc(strlen(s) + n * vl + 1), *o = out;
  if (!out) return NULL;
  for (const char *p = s;;) {
    const char *h = strstr(p, tok);
    if (!h) { strcpy(o, p); break; }
    memcpy(o, p, (size_t)(h - p)); o += h - p;
    memcpy(o, val, vl); o += vl;
    p = h + tl;
  }
  return out;
}

/* {Q}, the RAW entity, made safe for the place it lands (review 2026-12-13).
 * It was substituted byte for byte everywhere, so an entity carrying a quote
 * broke out of a JSON POST body ({"q":"{Q}"} with `a"}`), a CR/LF reached a
 * header, and "../x" or "a?b#c" rewrote a URL path. Raw is still what a URL
 * path needs (owner/repo, a DOI keeps its slash), so the URL form keeps
 * `/ : @` and every unreserved character and percent-encodes the rest; a JSON
 * body gets JSON string escaping, an XML body XML escaping, and anything else
 * loses its control characters. */
#define HP_CTX_URL  0
#define HP_CTX_BODY 1
#define HP_CTX_HDR  2
static char *hp_q_for(const char *raw, const char *tmpl, int ctx) {
  if (!raw) return NULL;
  size_t n = strlen(raw);
  char *o = malloc(n * 6 + 1), *w = o;
  if (!o) return NULL;
  static const char hex[] = "0123456789ABCDEF";
  const char *t = tmpl;
  while (t && isspace((unsigned char)*t)) t++;
  int json = ctx == HP_CTX_BODY && t && (*t == '{' || *t == '[');
  int xml  = ctx == HP_CTX_BODY && t && *t == '<';
  for (const unsigned char *p = (const unsigned char *)raw; *p; p++) {
    unsigned char c = *p;
    if (ctx == HP_CTX_URL) {
      if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' ||
          c == '/' || c == ':' || c == '@') *w++ = (char)c;
      else { *w++ = '%'; *w++ = hex[c >> 4]; *w++ = hex[c & 15]; }
    } else if (json) {
      if (c == '"' || c == '\\') { *w++ = '\\'; *w++ = (char)c; }
      else if (c < 0x20) { w += sprintf(w, "\\u%04x", c); }
      else *w++ = (char)c;
    } else if (xml) {
      const char *ent = c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;"
                      : c == '"' ? "&quot;" : c == '\'' ? "&apos;" : NULL;
      if (ent) { size_t el = strlen(ent); memcpy(w, ent, el); w += el; }
      else if (c >= 0x20 || c == '\t') *w++ = (char)c;
    } else {
      if (c >= 0x20 && c != 0x7f) *w++ = (char)c;   /* no CR/LF into a header or form */
    }
  }
  *w = 0;
  return o;
}

/* Does `url` place {Q} in its PATH (before any '?') while the entity holds
 * "..", '?', '#' or whitespace? Such an entity would climb the path or start
 * a query of its own; the row is not asked rather than fired at a URL the
 * entity rewrote. */
static int hp_q_path_refused(const char *url, const hp_vars *v) {
  const char *q = url ? strstr(url, "{Q}") : NULL;
  if (!q || !v->raw) return 0;
  const char *qm = strchr(url, '?');
  if (qm && qm < q) return 0;                      /* in the query: encoded, fine */
  const char *r = v->raw;
  if (strstr(r, "..") || strpbrk(r, "?#")) return 1;
  for (; *r; r++) if (isspace((unsigned char)*r)) return 1;
  return 0;
}

static char *hp_expand_ctx(const char *tmpl, const hp_vars *v,
                           const char *extra_name, const char *extra_val, int ctx);
static char *hp_expand(const char *tmpl, const hp_vars *v,
                       const char *extra_name, const char *extra_val) {
  return hp_expand_ctx(tmpl, v, extra_name, extra_val, HP_CTX_URL);
}

static char *hp_expand_ctx(const char *tmpl, const hp_vars *v,
                           const char *extra_name, const char *extra_val, int ctx) {
  if (!tmpl) return NULL;
  size_t cap = strlen(tmpl) + 512, len = 0;
  char *out = malloc(cap);
  if (!out) return NULL;
  char dbuf[128], nbuf[32];
  char *qsub = NULL;                    /* {Q} for this context, built once */
  for (const char *p = tmpl; *p; ) {
    const char *sub = NULL;
    size_t skip = 0;
    if (*p == '{' && !strncmp(p + 1, "ago:", 4)) {
      const char *close = strchr(p, '}');
      if (close && close - p < 12 &&    /* main's token-length bound */
          !memchr(p + 1, '{', (size_t)(close - p - 1)) &&   /* unterminated */
          datetok_render_any(p + 1, (size_t)(close - p - 1), v->now, 0, 0, 'd', dbuf, sizeof dbuf)) {
        sub = dbuf;
        skip = (size_t)(close - p) + 1;
      }
    } else if (*p == '{' && !strncmp(p + 1, "quarter}", 8)) {
      /* {quarter}: the calendar quarter of the day {date} renders (datetok). */
      if (datetok_render_any("quarter", 7, v->now, v->tz_min, v->day_shift,
                             v->shift_unit, dbuf, sizeof dbuf)) {
        sub = dbuf;
        skip = 9;
      }
    } else if (*p == '{' && !strncmp(p + 1, "epoch", 5) && p[6] && strchr("}+-:", p[6])) {
      /* {epoch}, {epoch-7d}, {epoch-6h:ms}: epoch instants relative to the
       * run's one `now` (lib/datetok.c datetok_epoch). For a windowed upstream
       * that takes from=/until= as Unix seconds (IODA), whose window was
       * otherwise frozen at authoring. UTC and not stepped by date_back. */
      const char *close = strchr(p, '}');
      if (close && close - p < 24 &&
          !memchr(p + 1, '{', (size_t)(close - p - 1)) &&
          datetok_epoch(p + 1, (size_t)(close - p - 1), v->now, dbuf, sizeof dbuf)) {
        sub = dbuf;
        skip = (size_t)(close - p) + 1;
      }
    } else if (*p == '{' && !strncmp(p + 1, "date", 4) && p[5] && strchr("}+-:", p[5])) {
      const char *close = strchr(p, '}');
      /* A '{' in the body: this token was never closed and the '}' is the
       * next token's ("{date:%Y&b={q}") — leave it verbatim. */
      if (close && close - p < 112 &&
          !memchr(p + 1, '{', (size_t)(close - p - 1)) &&
          hp_render_date(p + 1, (size_t)(close - p - 1), v, dbuf, sizeof dbuf)) {
        sub = dbuf;
        skip = (size_t)(close - p) + 1;
      }
    } else if (*p == '{' && v->win_set &&
               (!strncmp(p + 1, "wstart", 6) || !strncmp(p + 1, "wend", 4))) {
      const char *close = strchr(p, '}');
      if (close && close - p < 112 &&
          !memchr(p + 1, '{', (size_t)(close - p - 1)) &&
          hp_render_window(p + 1, (size_t)(close - p - 1), v, dbuf, sizeof dbuf)) {
        sub = dbuf;
        skip = (size_t)(close - p) + 1;
      }
    } else if (*p == '{' && v->form && !strncmp(p + 1, "form", 4) &&
               (p[5] == '}' || p[5] == ':')) {
      /* {form} and {form:NAME}: the run's form page (hpengine.h form_url).
       * A name the page does not carry stays verbatim — hp_form_check()
       * refuses the run before any such template is sent. */
      if (p[5] == '}') {
        sub = v->form->all;
        skip = 6;
      } else {
        const char *close = strchr(p + 6, '}');
        if (close && close > p + 6 && !memchr(p + 6, '{', (size_t)(close - p - 6))) {
          int i = hp_form_find(v->form, p + 6, (size_t)(close - p - 6));
          if (i >= 0) {
            sub = ctx == HP_CTX_HDR ? v->form->hv[i] : v->form->enc[i];
            skip = (size_t)(close - p) + 1;
          }
        }
      }
    } else if (*p == '{' && v->pg_set) {
      const char *close = strchr(p, '}');
      size_t tn = close ? (size_t)(close - p - 1) : 0;
      long val = 0; int hit = 1;
      if      (tn == 4  && !strncmp(p + 1, "page", 4))        val = v->pg_page;
      else if (tn == 6  && !strncmp(p + 1, "offset", 6))      val = v->pg_offset;
      else if (tn == 7  && !strncmp(p + 1, "offset1", 7))     val = v->pg_offset + 1;
      else if (tn == 10 && !strncmp(p + 1, "offset_end", 10)) val = v->pg_offset + v->pg_size - 1;
      else if (tn == 4  && !strncmp(p + 1, "size", 4))        val = v->pg_size;
      else hit = 0;
      if (hit) {
        snprintf(nbuf, sizeof nbuf, "%ld", val);
        sub = nbuf;
        skip = tn + 2;
      }
    }
    if (!sub && *p == '{') {
      const char *close = strchr(p, '}');
      if (close && close - p < 12) {
        size_t tn = (size_t)(close - p - 1);
        char tok[12] = {0};
        memcpy(tok, p + 1, tn);
        if      (!strcmp(tok, "q"))      sub = v->enc;
        else if (!strcmp(tok, "Q"))      sub = qsub ? qsub : (qsub = hp_q_for(v->raw, tmpl, ctx));
        else if (!strcmp(tok, "qd"))     sub = v->digits;
        else if (!strcmp(tok, "qc"))     sub = v->cik10;
        else if (!strcmp(tok, "qh"))     sub = v->host;
        else if (!strcmp(tok, "qu"))     sub = v->user;
        else if (!strcmp(tok, "ql"))     sub = v->lower;
        else if (!strcmp(tok, "qU"))     sub = v->upper;
        else if (!strcmp(tok, "qn"))     sub = v->nospace;
        else if (!strcmp(tok, "qlat"))   sub = v->lat;
        else if (!strcmp(tok, "qlon"))   sub = v->lon;
        else if (!strcmp(tok, "qa"))     sub = v->pa;
        else if (!strcmp(tok, "qb"))     sub = v->pb;
        else if (!strcmp(tok, "key"))    sub = v->key;
        else if (!strcmp(tok, "keyb64")) sub = v->keyb64;
        else if (!strcmp(tok, "qptr"))     sub = v->ptr;
        else if (!strcmp(tok, "qaddr"))    sub = v->addr;
        else if (!strcmp(tok, "qbin"))     sub = v->bin;
        else if (!strcmp(tok, "qpath"))    sub = v->path;
        else if (!strcmp(tok, "key1"))     sub = v->key1;
        else if (!strcmp(tok, "key2"))     sub = v->key2;
        else if (!strcmp(tok, "keybasic")) sub = v->keybasic;
        else if (!strcmp(tok, "token"))    sub = v->token;
        else if (!strcmp(tok, "idx"))    sub = v->idx;
        else if (!strcmp(tok, "qsql"))   sub = v->sqls;
        else if (!strcmp(tok, "qjson"))  sub = v->jsons;
        else if (extra_name && !strcmp(tok, extra_name)) sub = extra_val;
        if (sub) skip = tn + 2;
      }
    }
    size_t add = sub ? strlen(sub) : 1;
    if (len + add + 1 > cap) {
      cap = (len + add + 1) * 2;
      char *n = realloc(out, cap);
      if (!n) { free(out); free(qsub); return NULL; }
      out = n;
    }
    if (sub) { memcpy(out + len, sub, add); len += add; p += skip; }
    else     { out[len++] = *p++; }
  }
  out[len] = 0;
  free(qsub);
  return out;
}

/* Does a template need a token we could not derive? (e.g. {qh} on a person's
 * name). Such a row must not fire a request against a half-built URL. */
static int hp_needs_missing(const char *tmpl, const hp_vars *v) {
  static const char *toks[] = { "{qd}", "{qc}", "{qh}", "{qu}", "{qlat}", "{qlon}",
                                "{qptr}", "{qpath}", "{key1}", "{key2}", "{qaddr}", "{qbin}",
                                "{qa}", "{qb}", NULL };
  const char *vals[] = { v->digits, v->cik10, v->host, v->user, v->lat, v->lon,
                         v->ptr, v->path, v->key1, v->key2, v->addr, v->bin,
                         v->pa, v->pb };
  if (!tmpl) return 0;
  for (int i = 0; toks[i]; i++)
    if (strstr(tmpl, toks[i]) && !vals[i]) return 1;
  return 0;
}

/* Does a template reference the pivot entity at all? Every entity token starts
 * "{q" ({q} {qd} {qc} {qh} {qu} {ql} {qU} {qn}) except the raw POST form {Q}.
 * A row whose URL and body name none of them describes a fixed endpoint, and
 * so is meaningful on a scheduled run where there is no entity — see hp_run. */
static int hp_uses_entity(const char *tmpl) {
  if (!tmpl) return 0;
  /* {quarter} starts "{q" too and is a DATE token, not the entity. */
  for (const char *p = strstr(tmpl, "{q"); p; p = strstr(p + 2, "{q"))
    if (strncmp(p, "{quarter}", 9) != 0) return 1;
  return strstr(tmpl, "{Q}") != NULL;
}

/* ── entity shape gate ───────────────────────────────────────────────────── */

static int hp_is_hex(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) if (!isxdigit((unsigned char)s[i])) return 0;
  return 1;
}

static int hp_matches(hp_want w, const char *e) {
  if (!e || !*e) return 0;
  size_t n = strlen(e);
  switch (w) {
    case HP_ANY: return 1;
    case HP_DOMAIN: {
      char *h = hp_host_of(e);
      int ok = h && strchr(h, '.') && !strchr(h, ' ');
      free(h);
      return ok;
    }
    case HP_IP: {
      int dots = 0, dig = 0;
      for (const char *p = e; *p; p++) {
        if (*p == '.') dots++;
        else if (isdigit((unsigned char)*p)) dig++;
        else if (*p == ':' || isxdigit((unsigned char)*p)) continue;   /* v6 */
        else return 0;
      }
      return (dots == 3 && dig >= 4) || strchr(e, ':') != NULL;
    }
    case HP_EMAIL: {
      const char *at = strchr(e, '@');
      return at && at != e && strchr(at, '.') != NULL;
    }
    case HP_NUMERIC: {
      int dig = 0;
      for (const char *p = e; *p; p++) if (isdigit((unsigned char)*p)) dig++;
      return dig >= 4;
    }
    case HP_HASH:
      return (n == 32 || n == 40 || n == 64) && hp_is_hex(e, n);
    case HP_ICAO24:
      return n == 6 && hp_is_hex(e, 6);
    case HP_ETH:
      return n == 42 && e[0] == '0' && (e[1] == 'x' || e[1] == 'X') &&
             hp_is_hex(e + 2, 40);
    case HP_BTC:
      if (n < 26 || n > 62) return 0;
      if (!strncmp(e, "bc1", 3)) return 1;
      if (e[0] != '1' && e[0] != '3') return 0;
      for (const char *p = e; *p; p++) if (!isalnum((unsigned char)*p)) return 0;
      return 1;
    case HP_ASN: {
      const char *p = e;
      if ((p[0] == 'A' || p[0] == 'a') && (p[1] == 'S' || p[1] == 's')) p += 2;
      if (!*p) return 0;
      for (; *p; p++) if (!isdigit((unsigned char)*p)) return 0;
      return 1;
    }
  }
  return 1;
}

/* ── JSON walking ────────────────────────────────────────────────────────── */

/* Follow a dotted path. Numeric segments index arrays. A segment of the form
 * `key=value` selects the first array element whose `key` equals `value`.
 * NULL when absent.
 *
 * The selector form exists because indexing a link array positionally is a
 * silent trap. STAC and other hypermedia APIs return
 *   "links": [ {"rel":"self",...}, {"rel":"next","href":...} ]
 * and the position of `next` is not stable — it is first on some servers,
 * third on others, and nothing stops a server reordering it between releases.
 * A row written as `links.1.href` that one day resolves to the `self` link
 * makes the engine refetch the same page until the page ceiling stops it:
 * every page after the first is lost, and the run looks successful because
 * records keep arriving. `links.rel=next.href` says what is meant and cannot
 * drift. */
static cJSON *hp_path(cJSON *root, const char *path) {
  if (!root || !path || !*path) return root;
  cJSON *cur = root;
  const char *p = path;
  char seg[96];
  while (*p && cur) {
    size_t n = 0;
    while (p[n] && p[n] != '.' && n < sizeof seg - 1) n++;
    memcpy(seg, p, n);
    seg[n] = 0;
    p += n;
    if (*p == '.') p++;
    if (!*seg) continue;

    char *eq = strchr(seg, '=');
    if (eq && cJSON_IsArray(cur)) {
      *eq = 0;
      const char *want = eq + 1;
      cJSON *hit = NULL, *it = NULL;
      cJSON_ArrayForEach(it, cur) {
        cJSON *f = cJSON_GetObjectItem(it, seg);
        if (f && cJSON_IsString(f) && f->valuestring &&
            !strcmp(f->valuestring, want)) { hit = it; break; }
      }
      cur = hit;
      continue;
    }

    /* `$last` is the final element of an array. A cursor is frequently the
     * last record's own key rather than anything in an envelope —
     * index.golang.org pages by `since=<Timestamp of the last record it gave
     * you>` and publishes no next link at all — and the array's length is not
     * known when the row is written, so no numeric index can name it. The `$`
     * keeps it from colliding with a real object key spelled "last", and the
     * array test means an object carrying a `$last` member is still read as a
     * member. */
    if (!strcmp(seg, "$last") && cJSON_IsArray(cur)) {
      int n_arr = cJSON_GetArraySize(cur);
      cur = n_arr > 0 ? cJSON_GetArrayItem(cur, n_arr - 1) : NULL;
      continue;
    }

    int allnum = 1;
    for (char *q = seg; *q; q++) if (!isdigit((unsigned char)*q)) allnum = 0;
    if (allnum && cJSON_IsArray(cur)) cur = cJSON_GetArrayItem(cur, atoi(seg));
    else                              cur = cJSON_GetObjectItem(cur, seg);
  }
  /* A KEY MAY CONTAIN A LITERAL DOT. OData names its envelope fields
   * `odata.count` and `@odata.nextLink` — single keys, dots and all — so a row
   * declaring `next_path = "@odata.nextLink"` would have had it split into
   * `["@odata"]["nextLink"]`, which no OData server publishes. The same defect
   * was live in lib/jsonlist.c's dotted(), where it had kept the OData next
   * link unreachable since that key list was written; this is the OTHER COPY,
   * fixed in the same change rather than left to be found later.
   *
   * Only after the split fails, and only when there was a dot to split, so it
   * is strictly additive: every path that resolves today resolves to the same
   * node. */
  if (!cur && strchr(path, '.')) cur = cJSON_GetObjectItem(root, path);
  return cur;
}

/* ── legacy Japanese encodings ───────────────────────────────────────────
 *
 * lib/feedlib.c transcodes a non-UTF-8 body from a .jp host, with a documented
 * rationale: customs.go.jp and soumu.go.jp serve Shift_JIS with no charset
 * header, and those bytes were being persisted verbatim into TEXT columns and
 * their FTS mirror. hpengine never used that path, so every hp row on a legacy
 * .jp host stored mojibake — which is why the 2ch-family boards (subject.txt
 * is Shift_JIS on all of them) could not be registered at all.
 *
 * The gate is duplicated rather than shared on purpose: tests/hpengine_test.c
 * links this file WITHOUT feedlib.c, precisely so the engine test does not drag
 * in OpenSSL. lib/csv.c is already on that link line, so csv_is_utf8() and
 * csv_decode_sjis() are reachable and feed_url_host_is_jp() is not.
 *
 * The host test is the whole point. csv_decode_sjis is willing to transcode
 * anything, and Latin-1 is also invalid UTF-8 — the byte pair `FC 72` in
 * "Zürich" is perfectly good Shift_JIS — so a blanket transcode would turn
 * European feeds into kanji. */
static int hp_host_is_jp(const char *url) {
  if (!url) return 0;
  const char *h = strstr(url, "://");
  h = h ? h + 3 : url;
  /* userinfo: "user.jp@evil.com" must resolve to evil.com, not to .jp */
  const char *scan = h, *at = NULL;
  while (*scan && *scan != '/' && *scan != '?' && *scan != '#') {
    if (*scan == '@') at = scan;
    scan++;
  }
  if (at) h = at + 1;
  const char *end = h;
  while (*end && *end != '/' && *end != '?' && *end != '#' && *end != ':') end++;
  size_t n = (size_t)(end - h);
  return n >= 3 && end[-3] == '.' &&
         (end[-2] == 'j' || end[-2] == 'J') &&
         (end[-1] == 'p' || end[-1] == 'P');
}

/* -> a malloc'd UTF-8 copy the caller frees, or NULL meaning "use body as-is".
 * csv_decode_sjis fails closed (it returns a verbatim copy) when the bytes are
 * not decodable, so a host serving something else is safe.
 *
 * Two ways in. A row that DECLARES `charset` is transcoded whatever its host —
 * the encoding belongs to the endpoint, and the 2ch-family boards are Japanese
 * sites on .to and .net, which the host gate rightly refuses. Everything else
 * falls back to the .jp host heuristic, which is what catches the government
 * sites that serve Shift_JIS with no charset header and never declared
 * anything. Either way the body must actually not be valid UTF-8: a correctly
 * encoded response is never touched. */
static char *hp_body_to_utf8(const hp_source *s, const char *url,
                             const char *body, size_t body_len) {
  if (!body || !*body) return NULL;
  /* The caller's length, not strlen(). A UTF-16 body is half NUL bytes, so
   * strlen() would measure it as one character and hand iconv a single glyph;
   * the Statistics Bureau's CPI calendar is UTF-16 and reads as empty that way.
   * An embedded NUL in any other body truncated it just as silently. */
  size_t n = body_len ? body_len : strlen(body);
  if (csv_is_utf8(body, n)) return NULL;
  int declared = s && s->charset && s->charset[0];
  if (!declared && !hp_host_is_jp(url)) return NULL;
  if (declared) {
    /* The sjis family is spelled several ways in practice and all of them mean
     * CP932 here (see below). Anything else is handed to iconv verbatim, so a
     * row can name EUC-JP, or UTF-16 — the Statistics Bureau ships its CPI
     * release calendar as UTF-16, which no amount of Shift_JIS handling would
     * have read. */
    const char *cs = s->charset;
    if (strcasecmp(cs, "sjis") && strcasecmp(cs, "shift_jis") &&
        strcasecmp(cs, "shift-jis") && strcasecmp(cs, "cp932") &&
        strcasecmp(cs, "windows-31j"))
      return csv_decode_charset(body, n, cs);
  }
  /* CP932, not SHIFT_JIS. glibc's "SHIFT_JIS" is strict JIS X 0208 and REJECTS
   * the NEC/IBM extension rows that Japanese web content is full of — ■ ★ ☆ ①
   * and the rest all live at 0x81A1..0x879C. csv_decode_charset fails closed,
   * so a single such byte pair anywhere in the document made the whole
   * transcode return a verbatim copy and the record stored as mojibake. That
   * is exactly what happened to the Machi BBS boards, whose thread titles are
   * decorated with ★ and ■: open2ch transcoded cleanly and machi.to did not,
   * from the same code path. CP932 is a strict superset of Shift_JIS, so this
   * can only turn a failure into a success. */
  return csv_decode_charset(body, n, "CP932");
}

/* ── array-descending path resolution ────────────────────────────────────
 *
 * hp_path() walks each segment with cJSON_GetObjectItem(), which returns NULL
 * on an ARRAY. So a document whose records live under a path that crosses an
 * array is unreachable: the JMA district forecast is a top-level array of two
 * blocks, each holding `timeSeries[]`, each holding `areas[]`, and
 * `array_path=timeSeries.areas` resolves to nothing at all. The only thing
 * hp_path could express was a positional index (`0.timeSeries.0.areas`), which
 * reaches ONE block and silently discards every other — the exact discard
 * house rule 2 forbids. 56 verified forecast offices were dropped rather than
 * registered that way.
 *
 * hp_path_multi walks the same segments, but when the current node is an array
 * and the segment is neither an index nor a `key=value` selector, it MAPS the
 * segment across every element and concatenates the results. Nothing is
 * chosen; everything at that path is taken.
 *
 * The return is a cJSON array of REFERENCES into `root` — the caller must
 * cJSON_Delete() the wrapper, and doing so does not touch the borrowed nodes.
 * hp_path() itself is deliberately left alone: it returns a borrowed pointer
 * that three call sites do not free, and it is the right function for the
 * single-node resolutions (`next_path`, `detail_path`). */
static void hp_seg_step(cJSON *node, char *seg, cJSON *out) {
  if (!node || !out) return;

  char *eq = strchr(seg, '=');
  if (eq && cJSON_IsArray(node)) {              /* key=value selector */
    *eq = 0;
    const char *want = eq + 1;
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, node) {
      cJSON *f = cJSON_GetObjectItem(it, seg);
      if (f && cJSON_IsString(f) && f->valuestring &&
          !strcmp(f->valuestring, want)) { cJSON_AddItemReferenceToArray(out, it); break; }
    }
    *eq = '=';                                  /* seg is reused by the caller */
    return;
  }

  if (cJSON_IsArray(node)) {
    int allnum = *seg ? 1 : 0;
    for (char *q = seg; *q; q++) if (!isdigit((unsigned char)*q)) allnum = 0;
    if (allnum) {                               /* positional, as hp_path */
      cJSON *x = cJSON_GetArrayItem(node, atoi(seg));
      if (x) cJSON_AddItemReferenceToArray(out, x);
    } else {                                    /* THE FIX: map across elements */
      cJSON *it = NULL;
      cJSON_ArrayForEach(it, node) hp_seg_step(it, seg, out);
    }
    return;
  }

  cJSON *hit = cJSON_GetObjectItem(node, seg);
  if (hit) cJSON_AddItemReferenceToArray(out, hit);
}

/* -> a NEW reference array the caller must delete, holding every node the path
 * reaches. A node that is itself an array is SPLICED, so the result is a flat
 * record list rather than a list of lists — which is what array_path means. */
static cJSON *hp_path_multi(cJSON *root, const char *path) {
  cJSON *cur = cJSON_CreateArray();
  if (!cur) return NULL;
  cJSON_AddItemReferenceToArray(cur, root);

  const char *p = path;
  char seg[96];
  while (*p && cur) {
    size_t n = 0;
    while (p[n] && p[n] != '.' && n < sizeof seg - 1) n++;
    memcpy(seg, p, n);
    seg[n] = 0;
    p += n;
    if (*p == '.') p++;
    if (!*seg) continue;

    cJSON *next = cJSON_CreateArray();
    if (!next) { cJSON_Delete(cur); return NULL; }
    cJSON *node = NULL;
    cJSON_ArrayForEach(node, cur) hp_seg_step(node, seg, next);
    cJSON_Delete(cur);
    cur = next;
  }
  if (!cur) return NULL;

  cJSON *flat = cJSON_CreateArray();
  if (!flat) { cJSON_Delete(cur); return NULL; }
  cJSON *it = NULL;
  cJSON_ArrayForEach(it, cur) {
    if (cJSON_IsArray(it)) {
      cJSON *e = NULL;
      cJSON_ArrayForEach(e, it) cJSON_AddItemReferenceToArray(flat, e);
    } else {
      cJSON_AddItemReferenceToArray(flat, it);
    }
  }
  cJSON_Delete(cur);
  return flat;
}

/* Densest array of objects anywhere in the document (depth-limited). Lets a
 * row work without hardcoding a envelope key — and keeps working when the
 * upstream renames it. */
/*
 * It also REPORTS what the guess was made between. A document with one array
 * of objects leaves no choice; a document with several does, and an upstream
 * that adds a `related` block or reorders its envelope can flip the pick
 * without changing a single record count. That is why the walk records the
 * chosen path, the number of candidates and the runner-up: hp_run turns an
 * ambiguous guess into a `collector-shape-notice` (condition
 * `densest-array-fallback`) so the choice is data, not a silent heuristic. */
typedef struct {
  cJSON *best;
  int    best_n;
  char   best_path[128];
  int    cands;             /* arrays of objects seen anywhere in the doc  */
  int    alt_n;             /* size of the runner-up, 0 when there is none */
  char   alt_path[128];
} hp_arrfind;

static void hp_find_array(cJSON *node, int depth, const char *path, hp_arrfind *f) {
  if (!node || depth > 5) return;
  if (cJSON_IsArray(node)) {
    int n = 0, objs = 0;
    cJSON *it;
    cJSON_ArrayForEach(it, node) { n++; if (cJSON_IsObject(it)) objs++; }
    if (objs > 0) {
      f->cands++;
      if (n > f->best_n) {
        if (f->best) {
          f->alt_n = f->best_n;
          snprintf(f->alt_path, sizeof f->alt_path, "%s", f->best_path);
        }
        f->best = node;
        f->best_n = n;
        snprintf(f->best_path, sizeof f->best_path, "%s", path);
      } else if (n > f->alt_n) {
        f->alt_n = n;
        snprintf(f->alt_path, sizeof f->alt_path, "%s", path);
      }
    }
  }
  cJSON *ch;
  int idx = 0;
  cJSON_ArrayForEach(ch, node) {
    if (cJSON_IsObject(ch) || cJSON_IsArray(ch)) {
      char sub[128];
      if (cJSON_IsArray(node)) snprintf(sub, sizeof sub, "%s[%d]", path, idx);
      else if (*path)          snprintf(sub, sizeof sub, "%s.%s", path, ch->string ? ch->string : "?");
      else                     snprintf(sub, sizeof sub, "%s", ch->string ? ch->string : "?");
      hp_find_array(ch, depth + 1, sub, f);
    }
    idx++;
  }
}

/* Flatten every scalar under `node` into `out` with dotted keys.
 *
 * "Every" is the point: a record is emitted whole, not reduced to the handful
 * of fields a row happens to name, and since 2026-12-06 nothing in it is
 * dropped by a bound (the note at the top of this file). `*drops` counts only
 * an allocation that failed, and the caller stamps the record when it does. */
/* How many numbers a nested array holds, when it holds NOTHING ELSE: -1 as
 * soon as a string, object, bool or null turns up, or past eight levels. Sets
 * *too_long when any level has more than HP_WHOLE_NUM_ELEMS elements. */
static long hp_matrix_leaves(const cJSON *a, int depth, int *too_long) {
  if (depth > 8 || !cJSON_IsArray(a)) return -1;
  long n = 0; int len = 0;
  const cJSON *ch;
  cJSON_ArrayForEach(ch, a) {
    len++;
    if (cJSON_IsNumber(ch)) n++;
    else if (cJSON_IsArray(ch)) {
      long m = hp_matrix_leaves(ch, depth + 1, too_long);
      if (m < 0) return -1;
      n += m;
    } else return -1;
  }
  if (len > HP_WHOLE_NUM_ELEMS) *too_long = 1;
  return n;
}

/* Is `a` a numeric array the flatten cannot hold whole? */
static int hp_keep_whole(const cJSON *a) {
  int too_long = 0;
  long n = hp_matrix_leaves(a, 0, &too_long);
  return n > 0 && (too_long || n > HP_MAT_FLAT_LEAVES);
}

/* The record's own GeoJSON geometry, when it has one that places on Earth.
 *
 * A VGEO row has always stored a feature's geometry whole in the item's
 * `geometry` column (lib/geojson.c); an hpengine row reading the same
 * FeatureCollection flattened it into `geometry.coordinates.0.0.N.0` and cut
 * each ring at 256 elements. The geometry goes to the column here too, whole,
 * and gives the record its representative point when the row declares no
 * `lat_key`/`lon_key` of its own.
 *
 * Narrow on purpose: a top-level `geometry` OBJECT whose `type` is one of the
 * six coordinate-bearing GeoJSON types, whose representative point computes,
 * and whose point is inside lon +-180 / lat +-90. A projected CRS served as
 * GeoJSON fails the last test and stays out of the column, as it does in
 * lib/geojson.c (a wrong shape on the map is worse than none); its
 * coordinates are then kept whole in the properties by hp_keep_whole().
 *
 * These point INTO the record being flattened, so they are valid from the
 * flatten to the emit that follows it and no longer: hp_flat_reset() clears
 * them, and so do hp_emit_record() and hp_collision_map() on the way out.
 * _Thread_local for the reason g_flat_drops is. */
static _Thread_local const cJSON *g_kept_geom = NULL;
static _Thread_local double g_kept_lat = 0, g_kept_lon = 0;
static _Thread_local int g_in_kept_geom = 0;   /* the walk is inside that geometry      */
static _Thread_local int g_geom_omitted = 0;   /* its coordinates are NOT in the flat   */

static void hp_geom_clear(void) {
  g_kept_geom = NULL; g_kept_lat = g_kept_lon = 0;
  g_in_kept_geom = 0; g_geom_omitted = 0;
}

static void hp_geom_capture(const cJSON *rec) {
  hp_geom_clear();
  if (!cJSON_IsObject(rec)) return;
  cJSON *g = cJSON_GetObjectItemCaseSensitive((cJSON *)rec, "geometry");
  if (!cJSON_IsObject(g)) return;
  const cJSON *t = cJSON_GetObjectItemCaseSensitive(g, "type");
  if (!cJSON_IsString(t) || !t->valuestring) return;
  static const char *TYPES[] = { "Point", "MultiPoint", "LineString",
                                 "MultiLineString", "Polygon", "MultiPolygon", NULL };
  int known = 0;
  for (int i = 0; TYPES[i] && !known; i++) known = !strcmp(t->valuestring, TYPES[i]);
  if (!known) return;
  if (!cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(g, "coordinates"))) return;
  double lat = 0, lon = 0;
  if (!geo_representative_point(g, &lat, &lon)) return;
  if (lat < -90 || lat > 90 || lon < -180 || lon > 180) return;
  g_kept_geom = g; g_kept_lat = lat; g_kept_lon = lon;
}

/* `prefix.seg`, or `prefix.N` for an array element (an EMPTY prefix still
 * gives `.N`, as it always has), into `buf` when it fits and into a heap
 * string otherwise. A key used to be cut at 255 bytes by snprintf, and two
 * long paths cut to one prefix then shared a key. The caller frees a result
 * that is not `buf`. */
static char *hp_key_make(char *buf, size_t cap, const char *prefix,
                         const char *seg, int idx) {
  char num[24];
  int is_idx = (seg == NULL);
  if (is_idx) { snprintf(num, sizeof num, "%d", idx); seg = num; }
  size_t pl = prefix ? strlen(prefix) : 0;
  int dot = is_idx || pl > 0;
  size_t need = pl + (size_t)dot + strlen(seg) + 1;
  char *k = need <= cap ? buf : malloc(need);
  if (!k) return NULL;
  if (pl) memcpy(k, prefix, pl);
  if (dot) k[pl] = '.';
  memcpy(k + pl + (size_t)dot, seg, strlen(seg) + 1);
  return k;
}

/* A subtree stored whole as its JSON text under `key`; on an allocation
 * failure it is counted into *drops, the one thing that stamp means now. */
static void hp_put_whole(cJSON *out, const char *key, const cJSON *node, int *drops) {
  char *js = cJSON_PrintUnformatted(node);
  if (js) { cJSON_AddStringToObject(out, key, js); free(js); }
  else if (drops) (*drops)++;
}

/* Set only around a CSV row's flatten (hp_csv_flat): there "" may be a cell
 * the parser padded, not one the upstream sent. */
static _Thread_local int g_flat_drop_blank = 0;

static void hp_flatten_c(const cJSON *node, const char *prefix, cJSON *out,
                         int depth, int *drops, int *trunc) {
  (void)trunc;
  if (!node) return;
  char kbuf[512];
  const cJSON *ch;
  int idx = 0;
  int is_arr = cJSON_IsArray(node);
  cJSON_ArrayForEach(ch, node) {
    char *key;
    if (is_arr)          key = hp_key_make(kbuf, sizeof kbuf, prefix, NULL, idx++);
    else if (ch->string) key = hp_key_make(kbuf, sizeof kbuf, prefix, ch->string, 0);
    else continue;
    if (!key) { if (drops) (*drops)++; continue; }
    /* null and "" are values the upstream SENT ("no end date", "no middle
     * name") and are stored as such; they were dropped, so a record could not
     * say a field was present-and-empty rather than absent (review
     * 2026-12-13). They take no part in the content hash (hp_content_hash)
     * or in the empty-slot test (hp_flat_has_value), so no uid moves. */
    if (cJSON_IsString(ch) && ch->valuestring) {
      if (ch->valuestring[0] || !g_flat_drop_blank)
        cJSON_AddStringToObject(out, key, ch->valuestring);
    }
    else if (cJSON_IsNull(ch)) {
      if (!g_flat_drop_blank) cJSON_AddNullToObject(out, key);
    }
    else if (cJSON_IsNumber(ch))
      cJSON_AddNumberToObject(out, key, ch->valuedouble);
    else if (cJSON_IsBool(ch))
      cJSON_AddBoolToObject(out, key, cJSON_IsTrue(ch));
    else if (cJSON_IsArray(ch) && hp_keep_whole(ch)) {
      /* Kept whole, never cut. Inside the geometry that is going to the
       * item's `geometry` column the coordinates are already kept there, so
       * they are not copied into the properties a second time; anywhere else
       * the array is stored under its own key as the JSON text it arrived as. */
      if (g_in_kept_geom) g_geom_omitted = 1;
      else hp_put_whole(out, key, ch, drops);
    }
    else if ((cJSON_IsObject(ch) || cJSON_IsArray(ch)) && depth + 1 > HP_FLAT_DEPTH)
      hp_put_whole(out, key, ch, drops);      /* deeper than the walk goes: whole */
    else if (cJSON_IsObject(ch) || cJSON_IsArray(ch)) {
      int kept = (g_kept_geom && ch == g_kept_geom);
      if (kept) g_in_kept_geom++;
      hp_flatten_c(ch, key, out, depth + 1, drops, trunc);
      if (kept) g_in_kept_geom--;
    }
    if (key != kbuf) free(key);
  }
}

/* Per-record accounting for the flatten bounds, so a truncated record is
 * always labelled as one. Reset by hp_flatten() at each record.
 *
 * _Thread_local, because "per-record" is only true per THREAD: pipeline.c
 * dispatches up to 16 collectors concurrently and scheduler.c runs 8 more, so
 * as plain globals two workers interleaved one's reset with the other's
 * increments. The visible consequence was the wrong one to have — a record
 * that WAS truncated could ship stamped 0, i.e. presented as complete. That
 * stamp is exactly what the exhaustive-use rule relies on. (lib/jsonlist.c:207
 * already uses _Thread_local for its scratch buffer, same reason.) */
static _Thread_local int g_flat_drops = 0, g_flat_trunc = 0;

static void hp_flatten(const cJSON *node, const char *prefix, cJSON *out, int depth) {
  /* Depth 0 is a new record: its counters start at zero and its geometry, if
   * it has one, is found before the walk so the walk knows not to cut it. */
  if (depth == 0) { g_flat_drops = 0; g_flat_trunc = 0; hp_geom_capture(node); }
  hp_flatten_c(node, prefix, out, depth, &g_flat_drops, &g_flat_trunc);
}

/* A record built WITHOUT hp_flatten — XML elements, record-jar stanzas, HTML
 * anchors, headerless CSV cells — must start its accounting at zero too.
 * Those paths never reset the counters, so hp_emit_record read whatever the
 * last JSON record flattened on this thread had left there: an XML or IANA
 * record was stamped `_fields_dropped` it never had and filed a false
 * id-keys-truncated notice. Called per record, before hp_emit_record. */
static void hp_flat_reset(void) { g_flat_drops = 0; g_flat_trunc = 0; hp_geom_clear(); }

/* Value for `name` in a flattened map: exact dotted key first, then any key
 * whose last segment matches (so "siege.nom" answers a "nom" request).
 *
 * An XML attribute is flattened as `@id` / `Codelist.@agencyID` (see
 * hp_xml_attrs()), and the `@` is stripped before the last-segment compare so
 * that a row declaring `id_keys=id` finds the identity whether the upstream
 * spells it as an attribute or as a child element — which is the whole point
 * of putting attributes in the same keyspace. Writing `id_keys=@id` still
 * selects the attribute specifically, via the exact-key hit above. Exact
 * matches are tried first, so a record carrying BOTH `@id` and `id` resolves
 * `id` to the element and `@id` to the attribute, never one for the other. */
static const cJSON *hp_flat_get(const cJSON *flat, const char *name) {
  if (!flat || !name || !*name) return NULL;
  /* A stored null / "" is not a value to key, title or hop on: skipped, so
   * every lookup resolves exactly as it did when the flatten dropped them. */
  const cJSON *ex = cJSON_GetObjectItem(flat, name);
  if (ex && !(cJSON_IsNull(ex) || (cJSON_IsString(ex) && (!ex->valuestring || !ex->valuestring[0]))))
    return ex;
  const cJSON *it;
  cJSON_ArrayForEach(it, flat) {
    if (!it->string) continue;
    if (cJSON_IsNull(it) || (cJSON_IsString(it) && (!it->valuestring || !it->valuestring[0])))
      continue;
    const char *dot = strrchr(it->string, '.');
    const char *last = dot ? dot + 1 : it->string;
    if (*last == '@' && name[0] != '@') last++;
    if (!strcasecmp(last, name)) return it;
  }
  return NULL;
}

/* Render a scalar as text for keying purposes. Numbers are identifiers just as
 * often as strings are -- SEC's `cik`, RIPEstat's `number`, BrandMeister's `id`
 * are all JSON numbers -- and testing cJSON_IsString alone made the engine
 * blind to them. It reported "emitted 0 of 2677" for a source whose every
 * record carried a perfectly good primary key.
 *
 * The text goes in a caller-owned buffer because cJSON holds no string form of
 * a number. Returns NULL for anything with no scalar value (objects, arrays,
 * null, empty strings). */
static const char *hp_scalar_str(const cJSON *v, char *buf, size_t cap) {
  if (!v) return NULL;
  if (cJSON_IsString(v)) return v->valuestring[0] ? v->valuestring : NULL;
  if (cJSON_IsNumber(v)) {
    double d = v->valuedouble;
    /* Range-check BEFORE the cast: (long long)d is undefined outside long
     * long's range (an upstream only has to send 1e308), as lib/jsonlist.c
     * already guards. (double)LLONG_MAX is 2^63, so `<` excludes it. */
    if (d >= (double)LLONG_MIN && d < (double)LLONG_MAX && d == (double)(long long)d)
      snprintf(buf, cap, "%lld", (long long)d);
    else
      snprintf(buf, cap, "%.10g", d);
    return buf[0] ? buf : NULL;
  }
  if (cJSON_IsBool(v)) { snprintf(buf, cap, "%s", cJSON_IsTrue(v) ? "true" : "false"); return buf; }
  return NULL;
}

/* The record's first non-empty scalar, in document order — the last-resort
 * identifier for a record that carries real content under names no fallback
 * list knows. Skips the engine's own `_`-prefixed annotations, which are
 * metadata about the record rather than anything the upstream said. */
static const char *hp_first_scalar(const cJSON *flat, char *buf, size_t cap) {
  const cJSON *it;
  cJSON_ArrayForEach(it, flat) {
    if (it->string && it->string[0] == '_') continue;
    const char *r = hp_scalar_str(it, buf, cap);
    if (r) return r;
  }
  return NULL;
}

/* First candidate from a comma-separated list that resolves to a non-empty
 * scalar in the flattened record. `scratch` receives the text of a numeric or
 * boolean hit and must outlive the returned pointer. */
static void hp_fnv_hex(const char *s, char out[17]);   /* defined below; the
                                                          composite path in
                                                          hp_pick_s hashes an
                                                          over-long key */

/* `ident` says what the pick is FOR. An identity (id_keys) that outgrows its
 * scratch is replaced by its hash — fixed width, still unique per content —
 * because a cut identity manufactures collisions. A DISPLAY field (title,
 * body, date, link) is cut instead, on a UTF-8 boundary: its whole value is
 * still in the record's properties, and a 16-hex-digit hash shown as a
 * record's TITLE is a label nobody can read (58 rows compose their title with
 * `+`, e.g. `side+price+size`). */
#define HP_PICK_DISPLAY 0
#define HP_PICK_IDENT   1
#define HP_PICK_TEXT_CAP 512    /* scratch for a display pick (title/body/date/link) */
/* `buf` is the caller's mutable copy of the key list (or NULL). */
static const char *hp_pick_s_in(const cJSON *flat, char *buf,
                                const char *const *fallback,
                                char *scratch, size_t cap, int ident) {
  if (buf && *buf) {
    /* strtok_r: hp_pick runs for every record on every concurrent dispatch
     * worker, and strtok's cursor is a process-global (see jsonlist.c:246). */
    char *save = NULL;
    for (char *tok = strtok_r(buf, ",", &save); tok;
         tok = strtok_r(NULL, ",", &save)) {
      while (*tok == ' ') tok++;
      /* `$record` (identity picks only): the key is a hash of the record's OWN
       * fields. For a register that publishes no identifier AND is replaced
       * wholesale on each refresh — where the platform's row id (Socrata's
       * `:id`) is minted anew for every row, so a row keyed on it stores the
       * whole dataset again each time. Skipped: a name beginning with ':' (the
       * platform's system fields), '_' (engine annotations) and `detail.` (a
       * merged second hop). Two byte-identical rows are one record under this
       * key, which is the ceiling any key has. */
      if (ident && (!strcmp(tok, "$record") || !strncmp(tok, "$record-", 8))) {
        /* jo_record_key_ex() (lib/jocore.h) is the one copy; the VJSON_IDKEYS
         * shim reads it too. `$record-A-B` also leaves out fields A and B
         * (see jocore.h for why a per-request id has to be left out). */
        if (!jo_record_key_ex(flat, scratch, cap, tok[7] == '-' ? tok + 8 : "")) continue;
        return scratch;
      }
      /* `a+b+c` is a COMPOSITE: every named part joined with '|', in order.
       * `,` remains a PRECEDENCE list (first present wins) because ~existing
       * rows rely on it as a fallback chain (`id,uid,code`), so the two
       * cannot share one separator. They combine: `a+b,c` = try a+b, else c.
       *
       * Why this exists: 26 rows written in the 2026-09 fix pass declared
       * dimension tuples — `year,quarter,item`, `mcc,mnc`,
       * `COUNTRY_CODE,ISO_YEAR,ISO_WEEK,AGEGROUP_CODE` — as commas, believing
       * that meant a composite. It meant "key on `year`". They only appeared
       * to work because the in-page collision guard content-hashes rows that
       * collide within ONE page; the same key recurring across pages still
       * collapsed at the sink (FINRA_OTC_BLOCKS: 476 stored = distinct
       * crdFirmName, the first token). A missing part joins as "" rather than
       * failing the whole key, because a dimension may legitimately be null
       * (an "all ages" row); at least one part must be present. A composite
       * longer than the caller's scratch is replaced by its FNV hex — fixed
       * width and still unique per content — never truncated, which would
       * manufacture collisions in the very field meant to prevent them. */
      if (strchr(tok, '+')) {
        char joined[1024]; size_t jl = 0; int present = 0;
        char *save2 = NULL;
        for (char *part = strtok_r(tok, "+", &save2); part;
             part = strtok_r(NULL, "+", &save2)) {
          while (*part == ' ') part++;
          char ps[64];
          const char *v = hp_scalar_str(hp_flat_get(flat, part), ps, sizeof ps);
          if (v) present++;
          int n = snprintf(joined + jl, sizeof joined - jl, "%s%s",
                           jl ? "|" : "", v ? v : "");
          if (n < 0 || (size_t)n >= sizeof joined - jl) { jl = sizeof joined - 1; break; }
          jl += (size_t)n;
        }
        if (!present) continue;
        if (jl < cap) { memcpy(scratch, joined, jl + 1); return scratch; }
        if (!ident) {
          size_t n = cap - 1;
          while (n > 0 && ((unsigned char)joined[n] & 0xC0) == 0x80) n--;
          memcpy(scratch, joined, n);
          scratch[n] = 0;
          return scratch;
        }
        char hx[17]; hp_fnv_hex(joined, hx);
        snprintf(scratch, cap, "%s", hx);
        return scratch;
      }
      const char *r = hp_scalar_str(hp_flat_get(flat, tok), scratch, cap);
      if (r) return r;
    }
  }
  for (int i = 0; fallback && fallback[i]; i++) {
    const char *r = hp_scalar_str(hp_flat_get(flat, fallback[i]), scratch, cap);
    if (r) return r;
  }
  return NULL;
}

/* A key list is split in a mutable copy. It used to be a 512-byte stack copy,
 * so a longer list (a 553-byte FPDS composite, 2026-11-23) was CUT mid-token
 * and the row keyed on whatever the cut left, said only on stderr at
 * registration (audit 2026-12-12). A longer list is now copied to the heap
 * whole. Nothing returned points into the copy (only into `scratch` or the
 * record), so it is freed here. */
static const char *hp_pick_s(const cJSON *flat, const char *csv_keys,
                             const char *const *fallback,
                             char *scratch, size_t cap, int ident) {
  char sbuf[512], *heap = NULL, *b = NULL;
  if (csv_keys && *csv_keys) {
    size_t n = strlen(csv_keys);
    if (n < sizeof sbuf) { memcpy(sbuf, csv_keys, n + 1); b = sbuf; }
    else if ((heap = strdup(csv_keys)) != NULL) b = heap;
    else {                                                            /* OOM only */
      memcpy(sbuf, csv_keys, sizeof sbuf - 1); sbuf[sizeof sbuf - 1] = 0; b = sbuf;
    }
  }
  const char *r = hp_pick_s_in(flat, b, fallback, scratch, cap, ident);
  free(heap);
  return r;
}

static const char *TITLE_FALLBACK[] = {
  "name", "title", "legalName", "legal_name", "companyName", "company_name",
  "fullName", "full_name", "display_name", "displayName", "label", "caption",
  "nom", "nom_complet", "navn", "nome", "nombre", "denomination", "subject",
  "headline", "description", "summary", NULL
};
static const char *ID_FALLBACK[] = {
  "id", "uid", "uuid", "number", "company_number", "companyNumber", "lei",
  "cik", "siren", "registrationNumber", "registration_number", "organisasjonsnummer",
  "businessId", "doc_id", "docId", "accession", "identifier", "key", "code", NULL
};
static const char *LINK_FALLBACK[] = {
  "url", "link", "html_url", "web_url", "permalink", "landingPage", "uri", NULL
};
static const char *DATE_FALLBACK[] = {
  "date", "published", "published_at", "publishedAt", "created", "created_at",
  "createdAt", "updated_at", "updatedAt", "last_modified", "filing_date",
  "filingDate", "registration_date", "registrationDate", "date_creation",
  "timestamp", NULL
};

/* ── emission ────────────────────────────────────────────────────────────── */

typedef struct {
  const hp_source *s;
  const source_ctx *ctx;
  intel_sink *sink;
  const hp_vars *vars;
  const char *url;
  int emitted;
  /* Exhaustive-use accounting, stamped onto every record so a consumer can
   * always tell a complete result from a bounded one. */
  int   available;        /* array slots the upstream handed over            */
  /* Slots that held no content at all — a trailing blank line in a CSV, a null
   * or a bare scalar in a JSON array. They are counted separately because they
   * are not records, and folding them into `available` made the run report a
   * shortfall that never happened: IAEA_NDS_LEVELS said "emitted 197 of 198"
   * forever, the 198th being the newline at the end of the file. 87 rows of
   * batch 19 reported exactly that phantom -1. A disclosure that cries wolf on
   * every trailing newline is one nobody will read when a real discard happens. */
  int   empty;
  /* NDJSON lines that are not valid JSON. Distinct from `empty` on purpose: an
   * empty slot held nothing, whereas a malformed line held a record we could
   * not read, which is a discard and is disclosed as one. */
  int   malformed;
  int   refused;          /* the sink declined it — a discard with a cause    */
  int   filtered;         /* filter_query excluded it — the row asked for that */
  int   duplicate;        /* the same href twice on one page — one record     */
  int   truncated;        /* a declared cap or a cancel stopped the walk     */
  int   page;             /* 1-based page currently being read               */
  int   page_records;     /* records in the page just read (paging stop test) */
  /* Second-hop budget for the WHOLE run, not per page. It used to be a local
   * of hp_run_json, so it was re-initialised on every page: a row with
   * page_max 10 could fire 10 x JO_HP_DETAIL_MAX (250) detail requests, which
   * is exactly the runaway hpengine.h promises the budget prevents. */
  int   deep_left;
  /* What the second hop actually did this run, for the detail truncation
   * notice: hops made, hops that failed, and records the budget did not
   * reach. `deep_deadline` is the time budget, armed at the FIRST hop (the
   * list fetch is not the detail host's time) — 0 until then, -1 = no clock. */
  int   deep_done, deep_failed, deep_pending;
  int   deep_by_time;       /* the clock, not the count, stopped the hops    */
  double deep_deadline;
  /* THE ROTATION (hpengine.h, detail_url). `deep_seq` numbers every record
   * that reaches the second-hop decision, in walk order; `deep_from` is where
   * this run's hops START (the previous run's stopping point, read back from
   * the stored position); `deep_before` counts the records ahead of it, which
   * an earlier run of the rotation deepened and this one emits pending; and
   * `deep_cut` is 1 + the index of the first record the BUDGET refused (0 =
   * the budget never ran out), which is where the next run starts. */
  int   deep_seq, deep_from, deep_before, deep_cut;
  /* Detail URLs already fetched successfully this run → the fields that hop
   * merged. Many list records can point at ONE detail record (every DHS data
   * point names its indicator; 17,451 Ethiopian values share a few hundred
   * indicator definitions), and the hop used to re-fetch it per record —
   * spending the run's whole budget on duplicates and stamping the rest
   * _detail_pending. A cache hit merges the same bytes the fetch would have
   * and spends no budget. Bounded by HP_DETAIL_CACHE_MAX entries. */
  cJSON *dcache;
  int    dcache_n, dcache_hits;
  char *next_url;      /* next-page URL from the response, when declared  */
  /* HTML mode: the href dedupe set spans the WHOLE walk, not one page. Per
   * page it could not tell "page 2 is new content" from "the site ignored our
   * page param and re-served page 1", so the walk had no honest stop signal. */
  html_seen hseen;
  /* `$record` + occurrence_rows: "content-hash#n" for every record emitted this
   * run, so the n-th identical row is numbered n across pages (hp_emit_record). */
  seen_set occ_seen;
  /* uid collision guard — see hp_collision_map(). `dup_map` is one byte per
   * element of the array currently being emitted, non-zero where that record's
   * fallback key is shared with a sibling; `rec_idx` is the element being
   * emitted right now. NULL/0 everywhere else, which is the old behaviour. */
  const unsigned char *dup_map;
  int   rec_idx;
  /* occurrence_rows=1 only: the record's 1-based occurrence number within its
   * BYTE-IDENTICAL group, or 0 when nothing on this page shares its content.
   * Built by the same pre-pass as dup_map, and read only to disambiguate rows
   * an occurrence register publishes more than once — see
   * hp_source.occurrence_rows. NULL for every other row, which is the old
   * behaviour exactly. */
  const int *dup_ord;
  /* The response was HTTP 200 but its BODY said the request failed — see
   * hp_json_error_doc(). Set by the mode driver, read by hp_run so the walk
   * stops and the run reports the same thing an HTTP failure reports.
   * `err_code` is the code the document carried, when it carried a numeric
   * one, so the transport rule (>=500 is a hard error, everything else is an
   * honest empty) can be applied to it unchanged. */
  int   upstream_error;
  int   xml_unclosed;       /* an XML record element never closed: the body was cut */
  long  err_code;
  char  err_msg[256];       /* the document's own message, quoted in the notice */
  /* The response was HTTP 200 but its body could not be read in the row's
   * declared mode at all (a JSON row handed an HTML error or challenge page).
   * On page 1 that is the honest empty it always was; on a LATER page it is a
   * page that did not deliver its records, and hp_run judges it exactly as it
   * judges a page that answered an error status. */
  int   unreadable;
  /* page_walk rows only (see hpengine.h): the next URL jsonlist_next_page()
   * chose for the page just read, and whether it stopped at a full page. */
  int   pw;
  char *pw_next;
  int   pw_full;
  /* What the upstream itself said exists, from its own count field; -1 when
   * it said nothing. A page-ceiling stop can otherwise only report the
   * records already counted, which reads as "nothing was missed". */
  long  declared_total;

  /* ── schema-drift tally, disclosed by hp_shape_notices() ────────────────
   * Each of these is a run that "succeeded" while the upstream's shape had
   * stopped matching the row's declaration. They are counted here and emitted
   * ONCE per run per condition as a `collector-shape-notice` record — house
   * rule 2 says a shortfall is data, not a log line — and never when the
   * condition did not occur. */
  int   sh_path_missing;    /* pages where the declared array_path resolved to nothing */
  int   sh_unlabelled;      /* anchors that matched href_must and had no label >=3 ch */
  char  sh_redirect_host[128]; /* page 1 was answered by ANOTHER host ("" = no) */
  char  sh_path_kind[96];   /* what it resolved to instead ("absent", "string", …) */
  int   sh_fb_pages;        /* pages where the densest-array guess had ≥2 candidates */
  hp_arrfind sh_fb;         /* the last such guess, for the notice's numbers    */
  int   pg_n, pg_title, pg_id;   /* THIS page: records seen / declared key hits */
  int   sh_title_pages, sh_title_n;  /* pages where title_keys matched 0 of N   */
  int   sh_id_pages,    sh_id_n;     /* same for id_keys                        */
  /* Records whose DECLARED id_keys resolved to nothing AND whose flatten hit
   * a failed allocation (it was HP_MAX_PROPS / the array bound until
   * 2026-12-06, when the flatten stopped dropping). These are not "the field
   * is gone" — the field may be sitting just past where hp_flatten stopped —
   * so they do not belong in sh_id_pages, which reports a schema change. They
   * matter because the record then falls back to the generic id list and, at
   * the end of that list, to its first scalar: for a statistical document
   * that first scalar is a DIMENSION LABEL, identical across every record, so
   * a handful of oversized records key onto one string and collapse at the
   * sink. Found on IE_CSO_COLLECTION (2026-09-11): 13,008 records, 13,008
   * distinct declared keys, 9 lost — the declaration was right and the run
   * reported an ordinary uid collision. */
  int   sh_id_trunc;
  /* CSV rows the parser had to repair because a quoted field ran past the end
   * of its line (lib/csv.c csv_quote_repairs). Each repair is a malformed
   * upstream row that would otherwise have swallowed the lines after it. */
  int   sh_csv_repairs;
  int   sh_zip_extra;       /* the ZIP body held more than the one entry we read */
  /* HP_XLSX with xlsx_sheet_all: sheets the workbook declared, sheets that
   * would not convert, and the first few of their names. A sheet that fails is
   * a whole month of records lost from a workbook we already paid to fetch, so
   * it is disclosed rather than logged. */
  int   sh_xlsx_sheets, sh_xlsx_sheets_failed;
  char  sh_xlsx_failed[256];
  /* The same, for a ZIP read with zip_all_entries: members the archive
   * declared, members that would not inflate, and the first few indexes. */
  int   sh_zip_entries, sh_zip_entries_failed;
  char  sh_zip_failed[256];
  int   sh_table_capped;    /* HP_TABLE: 1 = rows, 2 = width, 3 = both hit a parser bound */
  int   sh_repeat_page;     /* 1-based page whose bytes equalled the previous page's */
  int   sh_repeat_skipped;  /* pages the walk would still have requested       */
  /* sh_repeat_page was set by the RECORDS guard below rather than by the
   * byte-identical body test, so the notice says which it was. */
  int   sh_repeat_records;
  /* The page BEFORE the repeat came back short of what the URL asked for, so
   * the collection had already said where it ends. The notice must not then
   * assert that the page parameter is ignored and that N pages were skipped —
   * both readings fit the same two bodies, and a short page is evidence for
   * the harmless one. WordPress is the measured case: a site with 30 pages
   * answers `per_page=100&page=2` with the same 30 instead of the 400 the REST
   * API normally gives, and its own `x-wp-totalpages` header says 1. */
  int   sh_repeat_after_short;
  /* A non-parsing 200 body that is a RATE-LIMIT page. Archive-It answers
   * `<title>Rate limit reached</title>` with HTTP 200, so the fetch-failure
   * notice called it "the endpoint may have moved" and sent the reader looking
   * for a move that never happened; the remedy is a per-host gap. Reproducible
   * an hour apart, which is why this is named rather than guessed at. */
  int   unreadable_ratelimit;
  /* A non-parsing 200 body that is a BOT WALL. The same shape as the rate-limit
   * page above and a different remedy, which is why it is a different flag:
   * `catalogue.data.govt.nz` answers its CKAN bulk endpoint with HTTP 200 and
   * Imperva's `<title>Pardon Our Interruption</title>` (measured 2026-10-20,
   * 6,183 bytes), so the note again said "the endpoint may have moved". It has
   * not moved and it is not pacing: a per-host gap in core/hostgate.c would
   * change nothing, because the wall is refusing an automated client at any
   * rate. Naming it keeps a reader from spending the afternoon on the wrong
   * two remedies. */
  int   unreadable_botwall;
  /* A body whose own `<title>` says the SITE IS IN MAINTENANCE. Third remedy,
   * third flag, and this one is "wait and re-read" rather than any change to
   * the row — which is why it must not be folded into either of the two above.
   * Measured on www.finmac.or.jp: one 7,249-byte page served to `/news/` and
   * `/tokei-siryo/index_03/` at 200 and to an impossible path at 404, all three
   * byte-identical. See hp_title_says_maintenance for why the test reads the
   * title and not the body. */
  int   unreadable_maintenance;
  /* Cloudflare's `error code: 1005`, an ASN-level block. Named apart from the
   * bot wall because it is the one refusal here with no remedy: see
   * hp_body_refusal. */
  int   unreadable_ipblock;
  /* The wall is specifically a JavaScript CHALLENGE (hp_body_is_challenge):
   * no User-Agent reaches it, so its remedy is the opposite of an Imperva-style
   * agent wall's. Set beside unreadable_botwall, never instead of it. */
  int   unreadable_challenge;
  int   refusal_wants_key;    /* a 401/403/429 body that names a credential  */

  /* Repeat guard on the RECORDS of a paged JSON walk (see hp_run_json).
   * Hashing the whole body could not see an ignored cursor when the envelope
   * changes per request — a `took` time, a timestamp, a request id — so the
   * same records were re-emitted to the page ceiling and a truncation notice
   * claimed pages were pending. `rec_fp` is jsonlist_page_fp() of the previous
   * page's record array, the fingerprint VJSON's own walk stops on. */
  int   rec_guard;          /* this run walks pages in HP_JSON mode              */
  int   rec_fp_set;
  unsigned long long rec_fp;
  int   rec_repeat;         /* this page repeated the previous one: stop, emit nothing */
  /* page_walk's page-1 probe (jsonlist_next_page): a page-numbered walk whose
   * first URL carried no page (or page=0) asks for page 1 next, because a
   * 0-based API's page 1 is new data. If it repeats the first page the API is
   * 1-based, and `pw_probe` asks hp_run to continue at page 2 without counting
   * the probe as a page. Once per run. */
  const char *prev_url;     /* the URL of the page read before this one      */
  int   pw_probe, pw_probed;
  /* Page 1's record identities, so the probe's response can be emitted MINUS
   * the records we already have. The ordered hash above cannot do it here: the
   * detail hops of page 1 run between the probe's two requests, which is what
   * jsonlist_page_fps()'s comment is about. */
  unsigned long long *probe_fps;
  int   probe_nfps;
  /* What a detail hop is sent with: the row's own headers (token, UA, Accept,
   * Content-Type, {key} expanded) minus conditional ones and minus the
   * content type the engine itself adds for a POST body — plus the JSON Accept
   * default the hop's parser needs, also for a row whose list is
   * XML/CSV/HTML. NULL-ended. hptest 2b (a POST row: no engine content type
   * on the hop), 2c (a GET row that declares one: kept) and the UK_CQC case. */
  const char *const *detail_hdrs;
  /* The row's own expanded URL: the host everything this run is ENTITLED to
   * send the row's credentials to. An upstream-supplied URL (a next link, a
   * "{v}"-whole detail URL) on any other host is followed without them. */
  const char *home_url;
} hp_run_state;

/* 0 = no cap (every record). A row's non-zero max_items is its author's
 * explicit choice; the engine never invents one. */
static int hp_record_cap(const hp_source *s) {
  return s->max_items > 0 ? s->max_items : 0;
}

/* How many second hops this run may make: the row's declared detail_max, else
 * every record up to the operational ceiling $JO_HP_DETAIL_MAX. */
static int hp_detail_budget(const hp_source *s) {
  if (!s->detail_url) return 0;
  if (s->detail_max > 0) return s->detail_max;
  return jo_env_int_strict("JO_HP_DETAIL_MAX", HP_DETAIL_MAX_DEF, 1, INT_MAX);
}

/* Seconds of detail fetching one run may spend; 0 = no clock. Applies to a
 * row's explicit detail_max too: that is the author's ceiling on COUNT, and
 * says nothing about how long a slow host may hold the run. */
static int hp_detail_secs(void) {
  return jo_env_int("JO_HP_DETAIL_SEC", HP_DETAIL_SEC_DEF, 0, INT_MAX);
}

static double hp_mono_sec(void) { return (double)jo_mono_ms() / 1000.0; }

/* May THIS record take a second hop? Spends the budget when it says yes, and
 * counts the record as pending when it says no — the one place the decision
 * is made, so no mode path can forget either half (four of them used to
 * decrement the count themselves and two never deepened at all). */
static int hp_detail_admit(hp_run_state *st) {
  if (!st->s->detail_url) return 0;
  int ok = st->deep_left > 0;
  if (ok && st->deep_deadline > 0 && hp_mono_sec() >= st->deep_deadline) {
    ok = 0;
    st->deep_by_time = 1;
  }
  if (!ok) { st->deep_pending++; return 0; }
  if (st->deep_deadline == 0) {
    int secs = hp_detail_secs();
    st->deep_deadline = secs > 0 ? hp_mono_sec() + secs : -1;
  }
  st->deep_left--;
  st->deep_done++;
  return 1;
}

/* The window a run's detail hops read, as people read it: 1-based, inclusive.
 * `from` is where the hops were to start (the stored rotation position, 0 when
 * none), `end` the 0-based exclusive end of what they reached, `seen` the
 * records that came to the hop decision. A start past the end of a list that
 * shrank reads nothing, and says so rather than naming a window of one. */
static void hp_deep_window_text(char *buf, size_t n, int from, int end, int seen) {
  int ws = from < seen ? from : seen;
  if (end == ws + 1)
    snprintf(buf, n, "record %d of %d", end, seen);
  else if (end > ws)
    snprintf(buf, n, "records %d-%d of %d", ws + 1, end, seen);
  else if (from > 0 && from >= seen)
    snprintf(buf, n, "no record (the stored start, record %d, is past the end "
                     "of %d)", from + 1, seen);
  else
    snprintf(buf, n, "no record of %d", seen);
}

static double hp_num(const cJSON *flat, const char *key) {
  if (!key || !*key) return 0;
  const cJSON *v = hp_flat_get(flat, key);
  if (!v) return 0;
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v)) return atof(v->valuestring);
  return 0;
}

/* Case-insensitive substring, for filter_query. */
static int hp_icontains(const char *hay, const char *needle) {
  if (!hay || !needle || !*needle) return 1;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++)
    if (!strncasecmp(p, needle, nl)) return 1;
  return 0;
}

/* detail_html_kv: one label/value pair into the record as "detail.<label>",
 * indexed when the label is already there (".1", ".2" …) — a repeated label is
 * a second field, never a replacement of the first. */
static void hp_html_kv_put(cJSON *flat, const char *label, const char *value) {
  char key[320];
  snprintf(key, sizeof key, "detail.%s", label);
  for (int i = 1; hp_flat_get(flat, key) && i < 1000; i++)
    snprintf(key, sizeof key, "detail.%s.%d", label, i);
  cJSON_AddStringToObject(flat, key, value);
}

/* Where a <td>/<th> opened at `c` (just past its '>') ends: its own close
 * tag, else the next cell or row boundary (HTML lets both be omitted). */
static const char *hp_html_cell_end(const char *c) {
  for (const char *q = c; (q = strchr(q, '<')); q++) {
    const char *t = q + 1 + (q[1] == '/');
    if ((!strncasecmp(t, "td", 2) || !strncasecmp(t, "th", 2) ||
         !strncasecmp(t, "tr", 2)) && !isalnum((unsigned char)t[2]))
      return q;
    if (!strncasecmp(q, "</table", 7)) return q;
  }
  return c + strlen(c);
}

/* Harvest an HTML record page's label/value cells into `flat` (see
 * hp_source.detail_html_kv). A cell with a non-empty data-label is a value
 * under that label; a cell with an EMPTY data-label is the visible label
 * column of the same pattern and is skipped (the value cell names itself); in
 * cells without the attribute a <th> pairs with the next <td> in its row.
 * Text has tags stripped and entities decoded. Returns the pairs merged. */
static int hp_html_kv(const char *html, cJSON *flat) {
  int n = 0;
  char *th = NULL;                       /* a <th> waiting for its <td> */
  for (const char *p = html; (p = strchr(p, '<')); ) {
    const char *t = p + 1 + (p[1] == '/');
    int close = p[1] == '/';
    if (!strncasecmp(t, "tr", 2) && !isalnum((unsigned char)t[2])) {
      free(th); th = NULL; p = t + 2; continue;
    }
    int is_th = !strncasecmp(t, "th", 2) && !isalnum((unsigned char)t[2]);
    int is_td = !strncasecmp(t, "td", 2) && !isalnum((unsigned char)t[2]);
    const char *gt = strchr(t, '>');
    if (close || !(is_th || is_td) || !gt) { p = t; continue; }
    char tag[1024];
    size_t tl = (size_t)(gt - p) < sizeof tag - 1 ? (size_t)(gt - p) : sizeof tag - 1;
    memcpy(tag, p, tl); tag[tl] = 0;
    char label[256] = "";
    int has_label = 0;
    for (const char *q = tag; *q && !has_label; q++)
      has_label = !strncasecmp(q, "data-label=", 11);
    if (has_label) { html_attr(tag, "data-label", label, sizeof label); hp_xml_decode(label); }
    const char *e = hp_html_cell_end(gt + 1);
    size_t rl = (size_t)(e - (gt + 1));
    char *raw = malloc(rl + 1);
    if (raw) { memcpy(raw, gt + 1, rl); raw[rl] = 0; }
    char *text = raw ? html_strip(raw) : NULL;
    free(raw);
    if (text) hp_xml_decode(text);
    if (text && label[0]) {
      hp_html_kv_put(flat, label, text); n++;
      free(th); th = NULL;
    } else if (text && !has_label) {
      if (is_th) { free(th); th = text; text = NULL; }
      else if (th) {
        if (th[0]) { hp_html_kv_put(flat, th, text); n++; }
        free(th); th = NULL;
      }
    }
    free(text);
    p = e;
  }
  free(th);
  return n;
}

/* Second hop: pull the full record behind a list hit and merge it in under
 * "detail.". Never silent: a missing id, a failed fetch or an un-reached record
 * is stamped on the record (`_detail_error`, `_detail_pending`) so an absent
 * detail block is distinguishable from a detail block that came back empty. */
#define HP_DETAIL_CACHE_MAX 4096
static int hp_json_error_doc(cJSON *doc, char *msg, size_t cap, long *code);
static int hp_json_refusal_doc(const cJSON *doc, char *msg, size_t cap);

/* The detail key's value as text, whole (heap). It was copied into a
 * 256-byte buffer, so a longer id — a URL, a composite key — was cut and the
 * hop fetched a different, usually missing, record (review 2026-12-13). NULL
 * for a non-scalar or an empty value. */
static char *hp_detail_id(const cJSON *idv) {
  char nb[64];
  const char *v = NULL;
  if (cJSON_IsString(idv)) v = idv->valuestring;
  else if (cJSON_IsNumber(idv)) { snprintf(nb, sizeof nb, "%.0f", idv->valuedouble); v = nb; }
  if (!v || !v[0]) return NULL;
  return strdup(v);
}

/* The detail URL this record's hop would fetch, or NULL (no key on the record,
 * or a key that is not a scalar). Shared by the cache lookup and the hop. */
static char *hp_detail_url_for(hp_run_state *st, const cJSON *flat) {
  const hp_source *s = st->s;
  if (!s->detail_url || !s->detail_key) return NULL;
  const cJSON *idv = hp_flat_get(flat, s->detail_key);
  if (!idv) return NULL;
  char *idbuf = hp_detail_id(idv);
  if (!idbuf) return NULL;
  int whole = !strncmp(s->detail_url, "{v}", 3) &&
              (!strncmp(idbuf, "https://", 8) || !strncmp(idbuf, "http://", 7));
  char *enc = whole ? NULL : hp_urlenc(idbuf);
  char *url = hp_expand(s->detail_url, st->vars, "v", enc ? enc : idbuf);
  free(enc);
  free(idbuf);
  return url;
}

/* Merge a cached hop into `flat`. Returns 1 on a hit. */
static int hp_detail_from_cache(hp_run_state *st, cJSON *flat) {
  if (!st->dcache) return 0;
  char *url = hp_detail_url_for(st, flat);
  if (!url) return 0;
  const cJSON *hit = cJSON_GetObjectItemCaseSensitive(st->dcache, url);
  free(url);
  if (!cJSON_IsObject(hit)) return 0;
  const cJSON *f;
  cJSON_ArrayForEach(f, hit)
    if (!cJSON_GetObjectItemCaseSensitive(flat, f->string))
      cJSON_AddItemToObject(flat, f->string, cJSON_Duplicate(f, 1));
  st->dcache_hits++;
  return 1;
}

static void hp_deepen(hp_run_state *st, cJSON *flat) {
  const hp_source *s = st->s;
  if (!s->detail_url || !s->detail_key) return;
  const cJSON *idv = hp_flat_get(flat, s->detail_key);
  if (!idv) {
    st->deep_failed++;
    cJSON_AddStringToObject(flat, "_detail_error", "list record carries no detail key");
    return;
  }
  char *idbuf = hp_detail_id(idv);   /* whole, heap: see hp_detail_id() */
  if (!idbuf) return;
  /* The keys `flat` held before the hop, so a success can cache exactly what
   * the hop merged and nothing of the list record. */
  int before = cJSON_GetArraySize(flat);

  /* A template that IS the value ("{v}") hands over a whole URL — GBFS's
   * systems.csv publishes each system's Auto-Discovery URL and the hop is
   * that URL. Percent-encoding it made "https%3A%2F%2F…", which no client can
   * fetch; every other position is a path or query component and is encoded. */
  int whole = !strncmp(s->detail_url, "{v}", 3) &&
              (!strncmp(idbuf, "https://", 8) || !strncmp(idbuf, "http://", 7));
  char *enc = whole ? NULL : hp_urlenc(idbuf);
  /* A value that is a site-relative PATH ("/cma-cases/some-case" — GOV.UK's
   * search hands back each hit's `link` that way and its content API is
   * /api/content<that path>) keeps its slashes. Encoded whole it became
   * "content%2Fcma-cases%2F…", which is a different resource and a 404 on
   * every hop: eight uk-govuk-search-* rows, measured 2026-11-16. Each
   * SEGMENT is still encoded, so nothing but `/` passes through. */
  if (enc && idbuf[0] == '/') {
    size_t n = strlen(idbuf);
    char *penc = malloc(n * 3 + 1);
    if (penc) {
      size_t j = 0;
      const char *seg = idbuf;
      while (*seg) {
        const char *sl = strchr(seg, '/');
        size_t sn = sl ? (size_t)(sl - seg) : strlen(seg);
        char *one = malloc(sn + 1);          /* whole segment: never cut */
        if (one) { memcpy(one, seg, sn); one[sn] = 0; }
        char *e1 = one ? hp_urlenc(one) : NULL;
        free(one);
        if (e1) { size_t el = strlen(e1); memcpy(penc + j, e1, el); j += el; free(e1); }
        if (!sl) break;
        penc[j++] = '/';
        seg = sl + 1;
      }
      penc[j] = 0;
      free(enc);
      enc = penc;
    }
  }
  char *url = hp_expand(s->detail_url, st->vars, "v", enc ? enc : idbuf);
  free(enc);
  free(idbuf);
  if (!url) return;

  /* With the row's headers. This used to send none, so every detail hop on a
   * row that authenticates by header (gBizINFO's X-hojinInfo-api-token,
   * UK_CQC_PROVIDERS' Ocp-Apim-Subscription-Key; 26 rows with headers and a
   * detail_url) or needs a UA the firewall accepts (sec.gov) got 401/403/500,
   * and each record carried _detail_error with the run green. */
  /* A "{v}"-whole hop's URL came out of the UPSTREAM's record, so its host is
   * the upstream's choice, not the row author's. On any host but the row's own
   * it is followed WITHOUT the row's headers (token, key) and with the row's
   * key stripped from the URL — a record naming http://evil.test/x must not be
   * handed the Authorization header. A URL the author's template builds keeps
   * its headers: its host was written by the author. */
  const char *const *dhdrs = st->detail_hdrs;
  static const char *const no_cred_hdrs[] = { "Accept: application/json", NULL };
  if (whole && st->home_url && !pw_same_host(st->home_url, url)) {
    dhdrs = no_cred_hdrs;
    if (st->vars && st->vars->key && *st->vars->key) {
      char *enc = hp_urlenc(st->vars->key);
      pw_strip_secret(url, st->vars->key);
      if (enc) { pw_strip_secret(url, enc); free(enc); }
    }
    fprintf(stderr, "[hp:%s] detail URL is on another host than the row's — "
                    "fetched without the row's headers or key: %.*s%s\n", s->id, HP_LOGURL(url));
  }
  http_response hr = {0};
  int rc = http_request(st->ctx->http, "GET", url, dhdrs, NULL, 0,
                        s->timeout_ms > 0 ? s->timeout_ms : HP_HTTP_TIMEOUT,
                        0, &hr);
  if (rc == 0 && http_status_complete(&hr) && hr.body) {
    /* Same gate as the page fetch: a detail endpoint on a .jp host serving
     * Shift_JIS would otherwise merge mojibake into the record it enriches. */
    char *dutf8 = hp_body_to_utf8(s, url, hr.body, hr.body_len);
    char *djp = hp_jsonp_inner(dutf8 ? dutf8 : hr.body);
    cJSON *doc = s->detail_html_kv ? NULL
                                   : jo_json_parse(djp ? djp : dutf8 ? dutf8 : hr.body);
    int kv = s->detail_html_kv ? hp_html_kv(dutf8 ? dutf8 : hr.body, flat) : 0;
    int parsed = (doc != NULL);
    free(djp);
    free(dutf8);
    /* A detail hop answering 200 with an ERROR document, or whose detail_path
     * resolves to nothing, merged nothing — and was CACHED as a successful
     * hop and stamped with no error, so "the detail came back empty" was what
     * every record behind that id read (review 2026-12-13). Now it is a failed
     * hop: _detail_error, deep_failed, and no cache entry. */
    const char *derr = NULL;
    int derr_doc = 0;
    char demsg[256] = ""; long decode = -1;
    if (doc) {
      int rd = 0;
      if (hp_json_error_doc(doc, demsg, sizeof demsg, &decode) ||
          (rd = hp_json_refusal_doc(doc, demsg, sizeof demsg)) == 1) {
        derr = "detail answered an error document; nothing merged";
        derr_doc = 1;
      } else if (rd == 2) {
        derr = "detail answered an empty success envelope; nothing merged";
      } else {
        cJSON *node = s->detail_path ? hp_path(doc, s->detail_path) : doc;
        if (node) hp_flatten(node, "detail", flat, 1);
        else      derr = "detail_path did not resolve in the detail answer; nothing merged";
      }
      cJSON_Delete(doc);
      if (derr) {
        parsed = 0;
        st->deep_failed++;
        cJSON_AddStringToObject(flat, "_detail_error", derr);
        if (derr_doc && demsg[0])
          cJSON_AddStringToObject(flat, "_detail_error_message", demsg);
      }
    }
    if (derr) {
      /* stamped above; not cached, not merged */
    } else if (parsed || (s->detail_html_kv && kv > 0)) {
      /* Cache what this hop merged (the members appended after `before`). */
      if (st->dcache_n < HP_DETAIL_CACHE_MAX) {
        if (!st->dcache) st->dcache = cJSON_CreateObject();
        cJSON *entry = st->dcache ? cJSON_CreateObject() : NULL;
        if (entry) {
          int i = 0; const cJSON *f;
          cJSON_ArrayForEach(f, flat) {
            if (i++ >= before && f->string)
              cJSON_AddItemToObject(entry, f->string, cJSON_Duplicate(f, 1));
          }
          { char *ru = hp_url_redact(url, st->vars);
            cJSON_AddStringToObject(entry, "detail_url", ru ? ru : "");
            free(ru); }
          cJSON_AddItemToObject(st->dcache, url, entry);
          st->dcache_n++;
        }
      }
    }
    if (parsed || derr) {
      /* merged above, or the failure already stamped */
    } else if (s->detail_html_kv) {
      if (kv == 0) {
        st->deep_failed++;
        cJSON_AddStringToObject(flat, "_detail_error",
                                "detail page carries no label/value cells; nothing merged");
      }
    } else {
      /* A 200 whose body is not JSON (an HTML profile page behind an HTML
       * row's anchor) used to merge nothing and stamp only `detail_url` — read
       * as "the detail came back empty", which is not what happened. */
      st->deep_failed++;
      cJSON_AddStringToObject(flat, "_detail_error",
                              "detail body is not JSON; nothing merged");
    }
    { char *ru = hp_url_redact(url, st->vars);
      cJSON_AddStringToObject(flat, "detail_url", ru ? ru : "");
      free(ru); }
  } else {
    fprintf(stderr, "[hp:%s] detail status=%ld %.*s%s\n", s->id, hr.status, HP_LOGURL(url));
    st->deep_failed++;
    cJSON_AddStringToObject(flat, "_detail_error",
                            rc != 0 ? "detail fetch transport failure"
                                    : "detail fetch returned non-200");
    cJSON_AddNumberToObject(flat, "_detail_status", (double)hr.status);
  }
  http_response_free(&hr);
  free(url);
}

/* One flattened record → one intel_item. Takes ownership of nothing. */
/* FNV-1a 64, as lowercase hex.
 *
 * Deliberately not feed_hash_key(): tests/hpengine_test.c links this file
 * without lib/feedlib.c (and so without OpenSSL), and adding that dependency to
 * make an offline engine test build is a bad trade. Nothing here needs a
 * cryptographic digest — the hash only has to distinguish records inside one
 * page from each other. */
static void hp_fnv_hex(const char *s, char out[17]) {
  unsigned long long h = 1469598103934665603ULL;
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    h ^= (unsigned long long)*p;
    h *= 1099511628211ULL;
  }
  snprintf(out, 17, "%016llx", h);
}

/* The content hash of the record just flattened: its flattened JSON, plus its
 * geometry when the coordinates were kept out of the flat (hp_geom_capture).
 * Without the second half two features sharing a key and differing only in a
 * large shape would hash alike and collapse as "byte-identical". A record
 * whose coordinates ARE in the flat hashes exactly as it always did. Used by
 * the collision guard and by the emitter, which must agree. */
/* Is the member a stored "nothing" — null or ""? */
static int hp_flat_blank(const cJSON *m) {
  return cJSON_IsNull(m) || (cJSON_IsString(m) && (!m->valuestring || !m->valuestring[0]));
}
/* Does the flattened record hold any value at all (beyond null / "")? */
static int hp_flat_has_value(const cJSON *flat) {
  for (const cJSON *m = flat ? flat->child : NULL; m; m = m->next)
    if (!hp_flat_blank(m)) return 1;
  return 0;
}

static void hp_content_hash(const cJSON *flat, const char *fallback, char out[17]) {
  /* Hashed WITHOUT the null and "" members the flatten now keeps, so a
   * record's content hash (and the collided uid built on it) is what it was
   * when those were dropped. */
  cJSON *slim = NULL;
  for (const cJSON *m = flat ? flat->child : NULL; m; m = m->next)
    if (hp_flat_blank(m)) { slim = cJSON_Duplicate(flat, 1); break; }
  if (slim) {
    cJSON *m = slim->child;
    while (m) {
      cJSON *nx = m->next;
      if (hp_flat_blank(m)) cJSON_Delete(cJSON_DetachItemViaPointer(slim, m));
      m = nx;
    }
    flat = slim;
  }
  char *js = cJSON_PrintUnformatted(flat);
  cJSON_Delete(slim);
  if (js && g_geom_omitted && g_kept_geom) {
    char *gs = cJSON_PrintUnformatted(g_kept_geom);
    if (gs) {
      size_t a = strlen(js), b = strlen(gs);
      char *cat = malloc(a + b + 2);
      if (cat) {
        memcpy(cat, js, a); cat[a] = '\n'; memcpy(cat + a + 1, gs, b + 1);
        free(js); js = cat;
      }
      free(gs);
    }
  }
  hp_fnv_hex(js ? js : (fallback ? fallback : ""), out);
  free(js);
}

/* ── the uid collision guard ──────────────────────────────────────────────
 *
 * `records=N` in a run line counts emit() CALLS. It says nothing about how many
 * rows were STORED, because the sink upserts on remote_key — so a source whose
 * records key onto each other reports a healthy N and stores one row. That is
 * the same invisible loss as an emit-zero source, and the metric normally used
 * to find those cannot see it.
 *
 * Below, a record with no `rkey` is keyed on its TITLE, so every record sharing
 * a title collapses onto one row. Measured over a 1,197-source sweep: 46 rows
 * losing 114,795 records per pass. ECDC_RESPIRATORY emits 12,648 and stores 31;
 * four rows (three WHO_XMART_… and NY_AUTHORITY_PROCUREMENT) each emit 10,001
 * and store between 2 and 9. lib/jsonlist.c had the identical defect and this
 * mirrors the guard written there.
 *
 * The map is built by deriving every record's fallback key FIRST and flagging
 * only the ones about to collide. That precision is the point: a record whose
 * key was already unique keeps the remote_key it has, so this re-emits nothing
 * that was being stored correctly. The colliding groups do change key — but
 * n-1 of every such group was being overwritten and never stored, so the only
 * residue is one stale row per group under the old shared key.
 *
 * Records that DO carry an rkey are covered too, and the reason is worth
 * stating because the opposite looked right at first. "Two records share an id,
 * so the upstream says they are the same record" only holds when the id is the
 * upstream's. Here it is usually OURS: `id_keys` is declared in the manifest,
 * and a wrong declaration is a very ordinary mistake. ECDC_RESPIRATORY declares
 * `id_keys=country_code` on a weekly time series — a country code is a
 * DIMENSION, not a record identity — so 12,648 observations keyed onto 438
 * rows. Restricting the guard to title-keyed records left that untouched.
 *
 * What keeps this honest is that disambiguation is by CONTENT hash. Two records
 * sharing a key and byte-identical stay one row, which is real deduplication.
 * Two sharing a key while differing are two records behind a bad identity
 * declaration, and both are kept. So the engine never fabricates a distinction
 * the data does not contain, and never merges records that differ.
 *
 * Scope is one array — one page of one response. A record on page 2 that keys
 * onto one from page 1 is not caught, because page 1 is already emitted by
 * then; catching it would mean buffering the whole walk. Stated plainly rather
 * than papered over.
 *
 * ONE implementation for all three record paths. The guard was first written
 * into hp_run_json only, and CSV and XML went on collapsing: JPCERT's monthly
 * phishing-URL files list a re-confirmed URL as a legitimate second row, so
 * 202401 emitted 5,772 and stored 5,646 — 1–4 % of every file, silently. That
 * is the "other copies of the bug" trap CLAUDE.md §4b warns about, and the
 * cure is to have no copies: each path hands this function the array it is
 * about to emit plus the SAME flatten step it will use for the real emit
 * (`flat_fn`; NULL means the elements are already flat objects), and the key
 * derivation lives here once.
 *
 * The pre-pass flattens each record a second time. hp_flatten() resets its
 * depth-0 accounting globals on every call, so the real pass is unaffected. */
typedef struct { char key[17]; int idx; } hp_keyed_row;

static int hp_keyed_cmp(const void *a, const void *b) {
  return strcmp(((const hp_keyed_row *)a)->key, ((const hp_keyed_row *)b)->key);
}

/* Per-mode flatten steps. Each is used BOTH by the collision pre-pass and by
 * the real emit loop of its path, so the key the guard derives is the key the
 * emitter derives — the pre-pass cannot drift from the pass it guards. */
typedef cJSON *(*hp_flat_fn)(const hp_source *s, cJSON *rec);

/* Put the keys this ROW declares into `flat` when the flatten budget did not
 * reach them.
 *
 * hp_flatten walked a record in document order and stopped at HP_MAX_PROPS
 * until 2026-12-06 (it no longer stops; this stays as the guarantee for a
 * flatten an allocation failure cut short). A record that hit it was stamped — but the id is
 * resolved from the flattened map afterwards, so when one huge unrelated field
 * exhausts the budget first, the DECLARED key is simply absent and the record
 * falls back to its first scalar. Measured on IE_CSO_COLLECTION: twelve PxStat
 * items carry 140-280 KB of `dimension` categories before `extension.matrix`,
 * so all twelve keyed on the literal "STATISTIC" and collapsed into three rows
 * (13,008 items, 13,008 distinct matrices upstream — nothing collided there).
 *
 * The declared keys are a handful of dotted paths. Resolving them straight from
 * the record costs one lookup each, adds no field the upstream did not send,
 * and cannot overflow the guard. `+` composites and `,` fallback lists are
 * split the same way hp_pick_s splits them. */
static void hp_seed_declared_keys(const hp_source *s, cJSON *rec, cJSON *flat) {
  if (!s || !rec || !flat || !cJSON_IsObject(rec)) return;
  const char *lists[] = { s->id_keys, s->title_keys, s->date_keys,
                          s->link_keys, s->detail_key };
  for (size_t li = 0; li < sizeof lists / sizeof lists[0]; li++) {
    if (!lists[li] || !*lists[li]) continue;
    char *buf = strdup(lists[li]);      /* whole: a 512-byte copy cut long lists */
    if (!buf) continue;
    for (char *tok = buf; tok && *tok; ) {
      char *end = tok + strcspn(tok, ",+");
      char saved = *end;
      *end = 0;
      while (*tok == ' ') tok++;
      if (*tok && !cJSON_GetObjectItemCaseSensitive(flat, tok)) {
        const cJSON *v = hp_path(rec, tok);
        if (cJSON_IsString(v) && v->valuestring && v->valuestring[0])
          cJSON_AddStringToObject(flat, tok, v->valuestring);
        else if (cJSON_IsNumber(v))
          cJSON_AddNumberToObject(flat, tok, v->valuedouble);
        else if (cJSON_IsBool(v))
          cJSON_AddBoolToObject(flat, tok, cJSON_IsTrue(v));
      }
      tok = saved ? end + 1 : NULL;
    }
    free(buf);
  }
}

/* The column names for a record that is an ARRAY, resolved once per page from
 * the row's `row_header_path`.
 *
 * A JSON "table" — an array of arrays, with the column names in a SIBLING
 * array — is the CSV `csv_no_header` shape in JSON clothing, and two unrelated
 * national parliaments publish it: Finland's Eduskunta answers
 * {columnNames:[...], rowData:[[...],[...]]} and the Austrian Parliament
 * {header:[{label,...}], rows:[[...]]}. Without this the engine flattens such
 * a record POSITIONALLY (".0", ".1", …), so a row's title_keys and id_keys
 * would be POSITIONS whose meaning the upstream can change without anything
 * here noticing — the hazard this file records for batch 46's generator and
 * for the ECB workbook, where two sheets of one file have different geometry.
 *
 * _Thread_local for exactly the reason g_flat_drops below is: "per page" is
 * only true per THREAD, because pipeline.c dispatches collectors concurrently.
 * It is set before a page's records are touched and cleared after, so a row
 * that declares no header path behaves byte for byte as before.
 *
 * Kept out of hp_flat_fn's signature deliberately: hp_collision_map() takes
 * that function pointer, and widening it would mean changing a callback shape
 * for a field almost no row uses. */
static _Thread_local const cJSON *g_row_header = NULL;

/* The header's name for column `i`, or NULL when the header does not reach
 * that far. A cell past the end is still kept, under its positional name:
 * dropping it would be a discard, and a table whose rows are longer than its
 * header is the upstream's business, not ours (house rule 2). */
static const char *hp_header_name(int i) {
  if (!g_row_header) return NULL;
  const cJSON *h = cJSON_GetArrayItem((cJSON *)g_row_header, i);
  if (!h) return NULL;
  if (cJSON_IsString(h) && h->valuestring && h->valuestring[0]) return h->valuestring;
  /* Austria names its columns as objects: {"label":"GP_CODE", ...}. `label` is
   * the human name and `feld_name` the short one; label first, because that is
   * what the publisher shows a reader. */
  if (cJSON_IsObject(h)) {
    const cJSON *v = cJSON_GetObjectItem((cJSON *)h, "label");
    if (!cJSON_IsString(v) || !v->valuestring[0]) v = cJSON_GetObjectItem((cJSON *)h, "feld_name");
    if (!cJSON_IsString(v) || !v->valuestring[0]) v = cJSON_GetObjectItem((cJSON *)h, "name");
    /* CKAN's /datastore/dump/<id>?format=json: {"fields":[{"type":"int",
     * "id":"_id"},…],"records":[[1,…],…]} — the one read of a datastore
     * table that carries `_id`, which datastore_search hides on some hosts. */
    if (!cJSON_IsString(v) || !v->valuestring[0]) v = cJSON_GetObjectItem((cJSON *)h, "id");
    if (cJSON_IsString(v) && v->valuestring[0]) return v->valuestring;
  }
  return NULL;
}

/* An array record whose columns the header names. Falls through to the ordinary
 * flatten when there is no header, so this is strictly additive. */
static int hp_flat_table_row(cJSON *rec, cJSON *flat) {
  if (!g_row_header || !cJSON_IsArray(rec)) return 0;
  int i = 0;
  cJSON *cell;
  char key[128];
  cJSON_ArrayForEach(cell, rec) {
    const char *nm = hp_header_name(i);
    if (nm) snprintf(key, sizeof key, "%s", nm);
    else    snprintf(key, sizeof key, "col%d", i);   /* past the header's end */
    i++;
    if (cJSON_IsString(cell) && cell->valuestring)
      cJSON_AddStringToObject(flat, key, cell->valuestring);
    else if (cJSON_IsNumber(cell))
      cJSON_AddNumberToObject(flat, key, cell->valuedouble);
    else if (cJSON_IsBool(cell))
      cJSON_AddBoolToObject(flat, key, cJSON_IsTrue(cell));
    else if (cJSON_IsNull(cell))
      cJSON_AddNullToObject(flat, key);
    else if (cJSON_IsObject(cell) || cJSON_IsArray(cell))
      hp_flatten(cell, key, flat, 1);
    /* null and "" are values a JSON table row SENT: kept, as hp_flatten_c
     * keeps them (they take no part in keys or the content hash) */
  }
  return 1;
}

static cJSON *hp_json_flat(const hp_source *s, cJSON *rec) {
  cJSON *flat = cJSON_CreateObject();
  if (!flat) return NULL;
  hp_flat_reset();          /* a bare-string element never reaches hp_flatten */
  if (hp_flat_table_row(rec, flat)) {
    hp_seed_declared_keys(s, rec, flat);
  } else if (cJSON_IsObject(rec) || cJSON_IsArray(rec)) {
    hp_flatten(rec, "", flat, 0);
    hp_seed_declared_keys(s, rec, flat);
  } else if (cJSON_IsString(rec) && rec->valuestring[0])
    cJSON_AddStringToObject(flat, "value", rec->valuestring);
  return flat;
}

static cJSON *hp_csv_flat(const hp_source *s, cJSON *row) {
  cJSON *flat = cJSON_CreateObject();
  if (!flat) return NULL;
  hp_flat_reset();          /* the headerless branch never reaches hp_flatten */
  if (s->csv_no_header && cJSON_IsArray(row)) {
    /* Headerless: name the columns positionally, col0..colN. */
    int i = 0;
    cJSON *cell;
    char key[16];
    cJSON_ArrayForEach(cell, row) {
      snprintf(key, sizeof key, "col%d", i++);
      if (cJSON_IsString(cell) && cell->valuestring[0])
        cJSON_AddStringToObject(flat, key, cell->valuestring);
    }
  } else {
    /* A CSV row from csv_parse pads a SHORT row's missing cells with "", so
     * here an empty cell and a cell the upstream never sent look the same:
     * blanks stay out of a CSV record, as they always did (hptest 20a). */
    g_flat_drop_blank = 1;
    hp_flatten(row, "", flat, 0);
    g_flat_drop_blank = 0;
  }
  return flat;
}

/* Release the occurrence-number array and clear it, so a later emit cannot
 * read a dangling pointer. Paired with every hp_collision_map() call. */
static void hp_collision_ord_free(hp_run_state *st) {
  free((void *)st->dup_ord);
  st->dup_ord = NULL;
}

/* The collision map is built INCREMENTALLY so a page that is read record by
 * record (hp_run_json_stream) and a page held as a tree (everything else) run
 * the SAME code: hp_cmap_add() is the per-record body, hp_cmap_finish() the
 * sort-and-flag, and hp_collision_map() below is the tree caller. */
typedef struct {
  hp_keyed_row *k;  int m,  kcap;     /* one key per keyable record          */
  hp_keyed_row *ck; int cm, ckcap;    /* occurrence_rows: content hashes     */
  int n;                              /* records offered (the page's size)   */
  int oom;                            /* degrade to "no guard", never abort  */
} hp_cmap;

static int hp_cmap_grow(hp_keyed_row **a, int *cap, int need) {
  if (need <= *cap) return 1;
  int nc = *cap ? *cap * 2 : 256;
  while (nc < need) nc *= 2;
  hp_keyed_row *x = realloc(*a, (size_t)nc * sizeof **a);
  if (!x) return 0;
  *a = x; *cap = nc;
  return 1;
}

/* One record, already flattened (NULL = nothing to key, still counted). `flat`
 * is borrowed; the caller owns and frees it. */
static void hp_cmap_add(hp_run_state *st, hp_cmap *cm, cJSON *flat) {
  const hp_source *s = st->s;
  int i = cm->n++;
  if (!flat || cm->oom) return;
  hp_stamp_date(s, st->vars, flat);
  /* The content hash the emitter will compute, computed here so the
   * occurrence numbers can be assigned in one pass over the page. Same
   * input (the flattened record's JSON) and same function, for the reason
   * the note below gives about deriving a key twice. */
  if (s->occurrence_rows) {
    if (hp_cmap_grow(&cm->ck, &cm->ckcap, cm->cm + 1)) {
      hp_content_hash(flat, NULL, cm->ck[cm->cm].key); cm->ck[cm->cm].idx = i; cm->cm++;
    } else cm->oom = 1;
  }
  /* Buffer sizes and pick modes IDENTICAL to hp_emit_record's, so the key
   * this guard derives is the key the emitter derives. */
  char sc_t[HP_PICK_TEXT_CAP], sc_r[64], lastbuf[64];
  const char *title = hp_pick_s(flat, s->title_keys, TITLE_FALLBACK, sc_t, sizeof sc_t, HP_PICK_DISPLAY);
  const char *rkey  = hp_pick_s(flat, s->id_keys,    ID_FALLBACK,    sc_r, sizeof sc_r, HP_PICK_IDENT);
  /* THIS FALLBACK MUST MIRROR hp_emit_record() EXACTLY.
   *
   * The emitter, a few dozen lines below, does `if (!title) { if (!rkey)
   * rkey = hp_first_scalar(...); }` — so a record with NEITHER a title nor an
   * id is keyed on its first non-empty scalar. This map originally computed
   * `rkey ? rkey : title` and SKIPPED the record when both were NULL, which
   * made that one shape — a row declaring neither `id_keys` nor `title_keys`
   * — the single case the guard could not see. Every such record whose first
   * scalar happened to be a dimension constant then collapsed onto one uid,
   * unguarded.
   *
   * Measured over the full registry: 1,818 registered hp rows are in that
   * shape. WHO_XMART_NCD_MORTALITY emitted 10,001 and stored 2, both keyed on
   * an indicator code, with no content-hash suffix because the map never
   * flagged them.
   *
   * A collision guard that derives its key differently from the code it is
   * guarding is not a guard. If the emitter's key derivation ever changes,
   * this must change with it. */
  if (!title && !rkey) rkey = hp_first_scalar(flat, lastbuf, sizeof lastbuf);
  const char *kp = rkey ? rkey : title;
  if (kp) {
    if (hp_cmap_grow(&cm->k, &cm->kcap, cm->m + 1)) {
      hp_fnv_hex(kp, cm->k[cm->m].key); cm->k[cm->m].idx = i; cm->m++;
    } else cm->oom = 1;
  }
}

/* Sort, flag, free. Same result as the single-pass original: NULL when no
 * record shares a key (and when fewer than two were offered). */
static unsigned char *hp_cmap_finish(hp_run_state *st, hp_cmap *cm) {
  const hp_source *s = st->s;
  int n = cm->n, m = cm->m, cmn = cm->cm;
  hp_keyed_row *k = cm->k, *ck = cm->ck;
  unsigned char *dup = NULL;
  int *ord = NULL;
  if (n < 2 || cm->oom) goto out;
  /* Out of memory must degrade to the old behaviour, not abort the run: a
   * colliding row is worse than no guard, but losing the SOURCE is worse than
   * both. */
  dup = calloc((size_t)n, 1);
  if (!dup) goto out;
  /* occurrence_rows only: the same records' CONTENT hashes, so a row that
   * publishes the same event tuple many times can key each occurrence apart. */
  if (s->occurrence_rows) {
    ord = calloc((size_t)n, sizeof *ord);
    if (!ord) { free(ck); ck = NULL; cm->ck = NULL; }
  }
  qsort(k, (size_t)m, sizeof *k, hp_keyed_cmp);
  int flagged = 0;
  for (int a = 0; a < m; ) {
    int b = a + 1;
    while (b < m && !strcmp(k[a].key, k[b].key)) b++;
    if (b - a > 1) for (int j = a; j < b; j++) { dup[k[j].idx] = 1; flagged++; }
    a = b;
  }
  /* Occurrence numbers, within each byte-identical group, in the order the
   * upstream published them. The FIRST of a group gets 0 and so keeps the uid
   * it already has — turning occurrence_rows on adds rows and re-keys none —
   * and a record nothing else matches stays 0 too. qsort is not stable, so the
   * group is ordered by the record's own index rather than by where the sort
   * happened to put it: the 2nd row of the file is occurrence 2 on every run. */
  if (ck && ord) {
    qsort(ck, (size_t)cmn, sizeof *ck, hp_keyed_cmp);
    for (int a = 0; a < cmn; ) {
      int b = a + 1;
      while (b < cmn && !strcmp(ck[a].key, ck[b].key)) b++;
      if (b - a > 1) {
        /* Index order within the group. n is the page, so an insertion sort
         * over a group of identical rows is bounded by the group's own size. */
        for (int x = a + 1; x < b; x++) {
          hp_keyed_row t = ck[x];
          int y = x - 1;
          while (y >= a && ck[y].idx > t.idx) { ck[y + 1] = ck[y]; y--; }
          ck[y + 1] = t;
        }
        for (int j = a; j < b; j++) ord[ck[j].idx] = j - a + 1;
        flagged++;   /* a byte-identical group is a reason to keep the map */
      }
      a = b;
    }
    st->dup_ord = ord;      /* owned by the caller's dupmap lifetime */
    ord = NULL;
  }
  if (!flagged) {
    free(dup); dup = NULL;
    free((void *)st->dup_ord); st->dup_ord = NULL;
  }
out:
  free(k); free(ck); free(ord);
  memset(cm, 0, sizeof *cm);
  hp_geom_clear();   /* the last record's geometry pointer must not outlive this pass */
  return dup;
}

/* outcome_when (hp_source, 2026-12-07). One parser for the matcher and the
 * checker, so a spec the checker accepts is a spec the matcher reads.
 * Calls `fn` per entry with path/value/outcome as (pointer, length) pairs;
 * returns 0 on the first malformed entry with the reason in `why`. */
typedef int (*hp_ow_fn)(const char *path, size_t pn, const char *val, size_t vn,
                        const char *oc, size_t on, void *u);
static int hp_ow_walk(const char *spec, hp_ow_fn fn, void *u, char *why, size_t cap) {
  if (!spec || !*spec) return 1;
  const char *p = spec;
  while (*p) {
    size_t n = strcspn(p, ",");
    const char *eq = memchr(p, '=', n);
    const char *co = NULL;
    for (const char *q = p + n; q > p; q--) if (q[-1] == ':') { co = q - 1; break; }
    if (!eq || eq == p || !co || co < eq) {
      if (why) snprintf(why, cap, "entry \"%.*s\" is not path=value:outcome", (int)n, p);
      return 0;
    }
    size_t on = (size_t)(p + n - (co + 1));
    if (!((on == 4 && !strncmp(co + 1, "data", 4)) ||
          (on == 5 && !strncmp(co + 1, "empty", 5)) ||
          (on == 12 && !strncmp(co + 1, "not_obtained", 12)))) {
      if (why) snprintf(why, cap, "outcome \"%.*s\" is not data, empty or not_obtained",
                        (int)on, co + 1);
      return 0;
    }
    if (fn && fn(p, (size_t)(eq - p), eq + 1, (size_t)(co - eq - 1), co + 1, on, u))
      return 1;                               /* matched: stop */
    p += n;
    if (*p == ',') p++;
  }
  return 1;
}

int hp_outcome_when_check(const char *spec, char *why, size_t cap) {
  if (why && cap) why[0] = 0;
  return hp_ow_walk(spec, NULL, NULL, why, cap);
}

typedef struct { const cJSON *flat; const char *hit; } hp_ow_ctx;

static int hp_ow_try(const char *path, size_t pn, const char *val, size_t vn,
                     const char *oc, size_t on, void *u) {
  hp_ow_ctx *c = u;
  char key[256], buf[64];
  if (pn >= sizeof key) return 0;
  memcpy(key, path, pn); key[pn] = 0;
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(c->flat, key);
  if (!v) return 0;
  const char *txt = cJSON_IsNull(v) ? "null" : hp_scalar_str(v, buf, sizeof buf);
  if (!txt || strlen(txt) != vn || strncmp(txt, val, vn)) return 0;
  c->hit = on == 4 ? "data" : on == 5 ? "empty" : "not_obtained";
  (void)oc;
  return 1;
}

/* The declared outcome for this record, or NULL (no spec, no match, or a
 * malformed spec — which hptest's registry walk refuses to let ship). The
 * engine does not call it: the record is stored as the upstream gave it and
 * the dispatcher hands the row's spec to the judge (rj_declared). Kept public
 * so hptest pins what a spec matches. */
const char *hp_outcome_when_match(const char *spec, const cJSON *flat) {
  if (!spec || !*spec || !flat) return NULL;
  hp_ow_ctx c = { flat, NULL };
  hp_ow_walk(spec, hp_ow_try, &c, NULL, 0);
  return c.hit;
}

static unsigned char *hp_collision_map(hp_run_state *st, cJSON *arr, int n,
                                       hp_flat_fn flat_fn) {
  if (n < 2) return NULL;
  hp_cmap cm;
  memset(&cm, 0, sizeof cm);
  cJSON *rec;
  cJSON_ArrayForEach(rec, arr) {
    cJSON *flat = flat_fn ? flat_fn(st->s, rec) : rec;
    hp_cmap_add(st, &cm, flat);
    if (flat_fn && flat) cJSON_Delete(flat);
  }
  return hp_cmap_finish(st, &cm);
}

/* The coordinates a record carries in a sibling latitude/longitude pair,
 * for rows that declared no coordinate key (layer-coverage audit
 * 2026-12-09: 103 of the 600 largest ungeocoded sources hold WGS84 pairs —
 * Opendatasoft `geo_point_2d.lat/.lon`, ArcGIS `attributes.Latitude/
 * .Longitude`, `coordonnees.lat/.lon` … — that no row had named, so ~5 M
 * rows never reached a map).
 *
 * Strict on purpose; a false positive puts a pin somewhere wrong:
 *   - the last segment of the latitude key is lat|latitude|y_latitude and a
 *     key with the SAME prefix ends lon|lng|long|longitude|x_longitude;
 *   - both values are numbers, or strings that parse WHOLLY as one number;
 *   - |lat| <= 90, |lon| <= 180, and not (0,0) — a projected easting/northing
 *     or a null-island placeholder is refused, never reprojected or guessed.
 * First matching pair in record order wins. `keys` gets "latkey,lonkey". */
static int hp_geo_num(const cJSON *v, double *out) {
  if (!v) return 0;
  if (cJSON_IsNumber(v)) { *out = v->valuedouble; return isfinite(*out); }
  if (!cJSON_IsString(v) || !v->valuestring) return 0;
  const char *p = v->valuestring;
  while (*p == ' ') p++;
  if (!*p) return 0;
  char *end = NULL;
  double d = strtod(p, &end);
  if (!end || end == p) return 0;
  while (*end == ' ') end++;
  if (*end) return 0;
  *out = d;
  return isfinite(d);
}
static int hp_auto_geo(const cJSON *flat, double *lat, double *lon,
                       char *keys, size_t kcap) {
  static const char *LATN[] = { "lat", "latitude", "y_latitude", NULL };
  static const char *LONN[] = { "lon", "lng", "long", "longitude", "x_longitude", NULL };
  const cJSON *a;
  cJSON_ArrayForEach(a, flat) {
    if (!a->string) continue;
    const char *dot = strrchr(a->string, '.');
    const char *last = dot ? dot + 1 : a->string;
    int isl = 0;
    for (int i = 0; LATN[i]; i++) if (!strcasecmp(last, LATN[i])) isl = 1;
    if (!isl) continue;
    size_t plen = (size_t)(last - a->string);
    double la;
    if (!hp_geo_num(a, &la)) continue;
    const cJSON *b;
    cJSON_ArrayForEach(b, flat) {
      if (!b->string || strlen(b->string) <= plen ||
          strncmp(b->string, a->string, plen) != 0) continue;
      const char *bl = b->string + plen;
      if (strchr(bl, '.')) continue;
      int isn = 0;
      for (int i = 0; LONN[i]; i++) if (!strcasecmp(bl, LONN[i])) isn = 1;
      double lo;
      if (!isn || !hp_geo_num(b, &lo)) continue;
      if (fabs(la) > 90 || fabs(lo) > 180 || (la == 0 && lo == 0)) continue;
      *lat = la; *lon = lo;
      snprintf(keys, kcap, "%s,%s", a->string, b->string);
      return 1;
    }
  }
  return 0;
}

static void hp_emit_record(hp_run_state *st, cJSON *flat) {
  const hp_source *s = st->s;
  /* Nothing survived flattening — an array slot that held no value at all. The
   * trailing newline of a CSV is the common case: every field maps to "" and
   * hp_flatten keeps none of them. Counted, not silently returned, because the
   * caller has already added this slot to `available` and the difference read
   * as a one-record shortfall that never happened. */
  if (!hp_flat_has_value(flat)) { st->empty++; return; }
  /* require_keys: a placeholder row the upstream serves while a period is
   * unpublished carries none of a record's identifying fields. */
  if (s->require_keys && *s->require_keys) {
    char tok[128];
    const char *p = s->require_keys;
    while (*p) {
      size_t n = strcspn(p, "+");
      if (n > 0 && n < sizeof tok) {
        memcpy(tok, p, n); tok[n] = 0;
        const cJSON *v = hp_flat_get(flat, tok);
        if (!v || cJSON_IsNull(v) ||
            (cJSON_IsString(v) && (!v->valuestring || !v->valuestring[0]))) {
          st->empty++;
          return;
        }
      }
      p += n;
      if (*p == '+') p++;
    }
  }
  hp_stamp_date(s, st->vars, flat);
  /* outcome_when is NOT stamped into the record (2026-12-12: a collector
   * does not judge itself). The dispatcher passes the row's spec to the
   * judge, which reads it against the stored record (core/result_judge.c
   * rj_declared). */

  if (s->filter_query && st->vars->raw) {
    char *txt = cJSON_PrintUnformatted(flat);
    int hit = txt ? hp_icontains(txt, st->vars->raw) : 0;
    free(txt);
    /* A filter miss is the row doing exactly what it asked for, so it is not a
     * shortfall either — but it is still not a record we kept, and lumping it
     * in with `available` overstated what the endpoint offered for this query. */
    if (!hit) { st->filtered++; return; }
  }
  /* THE RECORD'S IDENTITY IS TAKEN HERE, BEFORE THE DETAIL HOP, exactly as
   * hp_collision_map() takes it (same keys, fallbacks, buffer sizes, modes).
   * It used to be derived after the merge, so on a row with no id in its list
   * record a fallback could resolve to a `detail.*` field (hp_flat_get's
   * last-segment match: `id` finds `detail.id`, a title finds detail.Label):
   * the uid then depended on whether THIS run's hop budget reached the record
   * — a deepened run and a pending run stored the same record twice — and the
   * guard, keyed on the list record, never saw the key the emitter used, so
   * two DHS indicators sharing a detail label collapsed unguarded (measured
   * 2026-11-08). The hop still enriches the record and its DISPLAY title. */
  char idk_t[HP_PICK_TEXT_CAP], idk_r[64], idk_last[64], idkey[HP_PICK_TEXT_CAP];
  {
    const char *it_ = hp_pick_s(flat, s->title_keys, TITLE_FALLBACK, idk_t, sizeof idk_t, HP_PICK_DISPLAY);
    const char *ir_ = hp_pick_s(flat, s->id_keys,    ID_FALLBACK,    idk_r, sizeof idk_r, HP_PICK_IDENT);
    if (!it_ && !ir_) ir_ = hp_first_scalar(flat, idk_last, sizeof idk_last);
    snprintf(idkey, sizeof idkey, "%s", ir_ ? ir_ : it_ ? it_ : "");
  }

  /* The record's place in this run's walk, for the rotation (hpengine.h). */
  int deep_idx = s->detail_url ? st->deep_seq++ : -1;
  if (hp_detail_from_cache(st, flat)) { /* merged from this run's earlier hop */ }
  else if (s->detail_url && deep_idx < st->deep_from) {
    /* Ahead of where this run's hops start: an earlier run of the rotation
     * deepened it, and the sink keeps that run's detail fields when this
     * pending copy is stored (core/intel.c, DETAIL CARRIED OVER). Pending
     * here all the same — this run did not fetch it — and counted. */
    st->deep_before++;
    st->deep_pending++;
    cJSON_AddBoolToObject(flat, "_detail_pending", 1);
  }
  else if (hp_detail_admit(st)) hp_deepen(st, flat);
  else if (s->detail_url) {
    /* The row has a second hop but this record was past the per-run detail
     * budget. Say so — an un-fetched detail is not an absent detail — and
     * hp_detail_admit() has counted it for the run's truncation notice. The
     * first such record is where the next run's hops start. */
    if (!st->deep_cut) st->deep_cut = deep_idx + 1;
    cJSON_AddBoolToObject(flat, "_detail_pending", 1);
  }

  /* Flatten bounds are memory guards, not filters: if one bit, the record is
   * labelled incomplete rather than shipped as if it were whole. */
  if (g_flat_drops)  cJSON_AddNumberToObject(flat, "_fields_dropped", g_flat_drops);
  if (g_flat_trunc)  cJSON_AddNumberToObject(flat, "_array_truncated", g_flat_trunc);

  /* One scratch buffer per pick: the five results coexist, so they cannot
   * share one. A plain string hit is returned in place; a buffer is used by a
   * numeric or boolean hit, and by a `+` composite. The display buffers are
   * HP_PICK_TEXT_CAP so a composite title is shown, not hashed; the id buffer
   * stays 64 so every uid is exactly what it was. hp_collision_map() uses the
   * same sizes and modes — it must derive the same key. */
  char sc_t[HP_PICK_TEXT_CAP], sc_r[64], sc_d[HP_PICK_TEXT_CAP],
       sc_b[HP_PICK_TEXT_CAP], sc_l[HP_PICK_TEXT_CAP];
  /* The DECLARED keys are tried on their own first, so a page on which they
   * matched nothing is visible as such (shape notice `title-keys-unmatched` /
   * `id-keys-unmatched`). The fallback lists then run exactly as before, so a
   * record resolves to the same title and key it always did. */
  const char *title = hp_pick_s(flat, s->title_keys, NULL, sc_t, sizeof sc_t, HP_PICK_DISPLAY);
  const char *rkey  = hp_pick_s(flat, s->id_keys,    NULL, sc_r, sizeof sc_r, HP_PICK_IDENT);
  st->pg_n++;
  if (title) st->pg_title++;
  if (rkey)  st->pg_id++;
  /* The declared key missed on a record we did not finish flattening: count it
   * separately (see sh_id_trunc) so the fallback that follows is disclosed
   * rather than silently changing this record's identity. */
  if (!rkey && s->id_keys && *s->id_keys && (g_flat_drops || g_flat_trunc))
    st->sh_id_trunc++;
  if (!title) title = hp_pick_s(flat, NULL, TITLE_FALLBACK, sc_t, sizeof sc_t, HP_PICK_DISPLAY);
  if (!rkey)  rkey  = hp_pick_s(flat, NULL, ID_FALLBACK,    sc_r, sizeof sc_r, HP_PICK_IDENT);
  const char *date  = hp_pick_s(flat, s->date_keys,  DATE_FALLBACK,  sc_d, sizeof sc_d, HP_PICK_DISPLAY);
  const char *body  = hp_pick_s(flat, s->body_keys,  NULL,           sc_b, sizeof sc_b, HP_PICK_DISPLAY);
  const char *lnk   = hp_pick_s(flat, s->link_keys,  LINK_FALLBACK,  sc_l, sizeof sc_l, HP_PICK_DISPLAY);

  char linkbuf[1024] = {0};
  /* hp_source.link_digits: {v} is the value's first run of digits, padded. */
  char digbuf[64];
  int no_number = 0;
  if (s->link_tmpl && lnk && s->link_digits > 0) {
    const char *d = lnk;
    while (*d && !isdigit((unsigned char)*d)) d++;
    size_t dl = 0;
    while (isdigit((unsigned char)d[dl])) dl++;
    int pad = s->link_digits < (int)sizeof digbuf - 1 ? s->link_digits : (int)sizeof digbuf - 1;
    if (dl == 0 || dl >= sizeof digbuf) { lnk = NULL; no_number = 1; }   /* no link */
    else {
      size_t z = (size_t)pad > dl ? (size_t)pad - dl : 0;
      memset(digbuf, '0', z);
      memcpy(digbuf + z, d, dl);
      digbuf[z + dl] = 0;
      lnk = digbuf;
    }
  }
  if (s->link_tmpl && lnk) {
    /* {v} in the path keeps the value's own `/`; in a query it is one
     * parameter and is fully encoded (see hp_urlenc_path). */
    const char *vpos = strstr(s->link_tmpl, "{v}");
    const char *qpos = strchr(s->link_tmpl, '?');
    int in_path = vpos && (!qpos || vpos < qpos);
    char *enc = in_path ? hp_urlenc_path(lnk) : hp_urlenc(lnk);
    char *l = hp_expand(s->link_tmpl, st->vars, "v", enc ? enc : lnk);
    free(enc);
    if (l) { snprintf(linkbuf, sizeof linkbuf, "%s", l); free(l); }
  } else if (s->link_tmpl && !no_number) {
    char *l = hp_expand(s->link_tmpl, st->vars, "v", "");
    if (l) { snprintf(linkbuf, sizeof linkbuf, "%s", l); free(l); }
  } else if (lnk && !strncmp(lnk, "http", 4)) {
    snprintf(linkbuf, sizeof linkbuf, "%s", lnk);
  }

  /* A record with no content at all is shape noise, not a finding — but "no
   * CONVENTIONALLY NAMED field" is not the same as "no content", and treating
   * the two as one was silently destroying whole sources.
   *
   * The fallback lists know `name`/`title`/`id`. They do not know DataPlane's
   * headerless columns (parsed as col0..colN, so NOTHING matches and every
   * headerless CSV in the tree emitted zero, forever), CelesTrak's OBJECT_NAME,
   * RIPEstat's `prefix`, or USGS's SiteName. Measured on batch 18: 59 of 223
   * rows fetched records and stored none — 36,166 records discarded per run by
   * DATAPLANE_TELNET alone, with the run reporting success.
   *
   * So the test is now "did the upstream give us anything real", and a record
   * that did is keyed on its first non-empty scalar. That is a worse label than
   * a declared title_keys — which is why the high-volume rows also declare one
   * — but it is not a reason to throw the record away. */
  char titlebuf[512], lastbuf[64];
  if (!title) {
    if (!rkey) rkey = hp_first_scalar(flat, lastbuf, sizeof lastbuf);
    if (!rkey) { st->empty++; return; }
    snprintf(titlebuf, sizeof titlebuf, "%s %s", s->record_type ? s->record_type : "record", rkey);
    title = titlebuf;
  }

  /* The remote_key is the sink's upsert key, so anything that makes two
   * different records produce the same string silently discards one of them.
   * Two things did:
   *
   *   - `%.120s` TRUNCATES. Two ids sharing a 120-character prefix — long
   *     URI-shaped identifiers, an SDMX key, a path — collapsed onto one row.
   *     A key that is too long is now hashed instead of cut, so it stays a
   *     function of the whole identifier.
   *   - records sharing a key COLLAPSED onto one row, whether that key came
   *     from a title (no rkey) or from an `id_keys` declaration that turned out
   *     not to be a record identity. hp_collision_map() above marks exactly the
   *     ones that collide on this page, and only the marked ones get a content
   *     suffix — see the note there on why the precision, and the choice of a
   *     content hash, matter. */
  char keybuf[320];
  const char *kpart = idkey[0] ? idkey : rkey ? rkey : title;
  char khash[17];
  if (strlen(kpart) > 120) { hp_fnv_hex(kpart, khash); kpart = khash; }

  /* A row keyed on `$record` alone: two records sharing that key ARE the same
   * record by construction (every field but the platform's own agrees), so the
   * guard's content suffix must not be added — it hashes the whole flattened
   * record, platform row id included, and would re-key those rows on every
   * dataset replace, which is the defect the token exists to end. Measured
   * 2026-12-01 before this line: Hawaii's non-candidate expenditures stored
   * 28,329 for 24,889 distinct records.
   *
   * WITH `occurrence_rows` (2026-12-13): the row says identical rows are
   * separate rows, so the 2nd, 3rd … copy of one content gets its occurrence
   * number and the first keeps its uid. The numbers come from the WHOLE
   * flattened record, platform row id included, so a Socrata replace (same
   * content, new `:id`) still numbers nothing and keys as before; only rows
   * identical in every field are told apart. A CKAN datastore that hides
   * `_id` is the measured case: ANAC's 2022 flights table holds rows identical
   * in every field (29 in its first 32,000), and $record alone stored 477,136
   * of its 477,903.
   *
   * Counted over the WHOLE RUN (st->occ_seen), not the page as dup_ord is:
   * that table is read in 15 pages of 32,000, and a per-page count would give
   * a repeat on page 2 the same "#2" as one on page 1, merging them again. The
   * count is "the first n whose content#n is not yet taken", in the order the
   * upstream publishes, so a stream-parsed page and a tree page number alike.
   * With `$record-A` the hash still covers A: two rows that differ only in
   * the left-out field stay one record, as that key declares; only rows
   * identical in EVERY field are numbered apart. */
  int record_keyed = s->id_keys &&
                     (!strcmp(s->id_keys, "$record") || !strncmp(s->id_keys, "$record-", 8)) &&
                     !strchr(s->id_keys, ',') && !strncmp(kpart, "r:", 2);
  int rk_occ = 0;
  if (record_keyed && s->occurrence_rows) {
    char ch[17], ok[40];
    hp_content_hash(flat, NULL, ch);
    /* seen_add returns 1 also when it cannot record (out of memory), so the
     * loop always ends; the cost there is a repeat keyed as an earlier one. */
    for (rk_occ = 1;; rk_occ++) {
      snprintf(ok, sizeof ok, "%s#%d", ch, rk_occ);
      if (seen_add(&st->occ_seen, ok)) break;
    }
  }
  if (rk_occ > 1) {
    snprintf(keybuf, sizeof keybuf, "%.180s|%.120s|#%d", s->id, kpart, rk_occ);
  } else if (!record_keyed && st->dup_map && st->dup_map[st->rec_idx]) {
    char chash[17];
    hp_content_hash(flat, title, chash);
    /* A content hash separates records that merely SHARE a key. It cannot
     * separate records that share their content, and on an occurrence register
     * those are different events — see hp_source.occurrence_rows. The
     * occurrence number is appended only from the second one onward, so the
     * first keeps the uid it already had. */
    int occ = (s->occurrence_rows && st->dup_ord) ? st->dup_ord[st->rec_idx] : 0;
    if (occ > 1)
      snprintf(keybuf, sizeof keybuf, "%.180s|%.120s|%s|#%d", s->id, kpart, chash, occ);
    else
      snprintf(keybuf, sizeof keybuf, "%.180s|%.120s|%s", s->id, kpart, chash);
  } else {
    snprintf(keybuf, sizeof keybuf, "%.180s|%.120s", s->id, kpart);
  }

  cJSON_AddStringToObject(flat, "service", s->name ? s->name : s->id);
  cJSON_AddStringToObject(flat, "source_id", s->id);
  if (st->vars->raw) cJSON_AddStringToObject(flat, "query", st->vars->raw);
  { char *ep = hp_url_redact(st->url ? st->url : "", st->vars);
    cJSON_AddStringToObject(flat, "endpoint", ep ? ep : "");
    free(ep); }
  /* hp_source.link_prop: the link this row BUILT is part of the record too. */
  if (s->link_prop && *s->link_prop && linkbuf[0] &&
      !cJSON_GetObjectItemCaseSensitive(flat, s->link_prop))
    cJSON_AddStringToObject(flat, s->link_prop, linkbuf);
  cJSON_AddBoolToObject(flat, "real_fetch", 1);
  if (st->page > 1) cJSON_AddNumberToObject(flat, "_page", st->page);

  /* A row that declares no coordinate key at all still gets the coordinates
   * its record CARRIES (hp_auto_geo: a sibling latitude/longitude pair, WGS84
   * range-checked). Read before `props` is printed so the record says which
   * fields placed it (`geo_from_fields`) — provenance in-band, never a
   * coordinate made up (rule 1). */
  double alat = 0, alon = 0;
  int auto_geo = 0;
  if (!s->lat_key && !s->lon_key && !s->latlon_key && !s->lonlat_key) {
    char gk[300];
    if (hp_auto_geo(flat, &alat, &alon, gk, sizeof gk)) {
      cJSON_AddStringToObject(flat, "geo_from_fields", gk);
      auto_geo = 1;
    }
  }

  char *props = cJSON_PrintUnformatted(flat);
  char tags[256];
  snprintf(tags, sizeof tags, "[\"osint-search\",\"high-penetrancy\"%s%s]",
           s->tags ? "," : "", s->tags ? s->tags : "");

  double lat = hp_num(flat, s->lat_key), lon = hp_num(flat, s->lon_key);
  int geo_named = s->lat_key && s->lon_key;
  if (auto_geo) { lat = alat; lon = alon; geo_named = 1; }
  /* A single "a,b" field: split it here rather than asking every row to
   * pre-process upstream data it cannot touch. Either order, declared. */
  if (!geo_named && (s->latlon_key || s->lonlat_key)) {
    const cJSON *pv = hp_flat_get(flat, s->latlon_key ? s->latlon_key : s->lonlat_key);
    if (pv && cJSON_IsString(pv) && pv->valuestring) {
      const char *sp = pv->valuestring;
      char *endp = NULL;
      double a = strtod(sp, &endp);
      if (endp && endp != sp) {
        while (*endp == ',' || *endp == ' ' || *endp == '\t') endp++;
        char *endq = NULL;
        double b = strtod(endp, &endq);
        if (endq && endq != endp) {
          if (s->latlon_key) { lat = a; lon = b; } else { lon = a; lat = b; }
          geo_named = 1;
        }
      }
    }
  }

  intel_item it = {0};
  it.remote_key      = keybuf;
  it.title           = title;
  it.body            = body;
  it.summary         = body;
  it.link            = linkbuf[0] ? linkbuf : (s->portal ? s->portal : NULL);
  /* The row's own language, when it declared one. NULL still means English,
   * which is what every row used to be stamped regardless of what it fetched —
   * a false claim about the content that translate and search both read. */
  it.lang            = s->lang ? s->lang : "en";
  it.published_at    = date;
  it.record_type     = s->record_type ? s->record_type : "record";
  it.properties_json = props ? props : "{}";
  it.tags_json       = tags;
  if (geo_named && (lat != 0.0 || lon != 0.0)) {
    it.has_geo = 1; it.lat = lat; it.lon = lon;
  }
  /* The record's own GeoJSON geometry, whole (hp_geom_capture). The row's
   * declared coordinates win when it has them; otherwise the geometry's
   * representative point places the record, as it does for a VGEO row. */
  char *geomtxt = NULL;
  if (g_kept_geom) {
    geomtxt = cJSON_PrintUnformatted(g_kept_geom);
    if (geomtxt) {
      it.geometry_geojson = geomtxt;
      if (!it.has_geo) { it.has_geo = 1; it.lat = g_kept_lat; it.lon = g_kept_lon; }
    }
  }
  /* A record the SINK refused is a discard too, and it was invisible: the run
   * line just showed a smaller `emitted` and looked like a shortfall with no
   * cause. Counted so the two reasons a record does not land — no content, and
   * the store declined it — can be told apart. */
  if (st->sink->emit(st->sink, &it) >= 0) st->emitted++;
  else                                    st->refused++;
  free(props);
  free(geomtxt);
  hp_geom_clear();
}

/* ── per-mode drivers ────────────────────────────────────────────────────── */

/* Is this 200-OK document an ERROR REPORT rather than a payload?
 *
 * Batch 20, live: ArcGIS answers an over-quota query with HTTP 200 and a body
 * of {"error":{"code":429,"message":"..."}}. Nothing in the engine looked at
 * that. `array_path` ("features") did not resolve, hp_find_array() found no
 * array of objects — `details` is an array of STRINGS — and the "root IS the
 * record" fallback then flattened the error envelope into a record. `code`
 * matched ID_FALLBACK through hp_flat_get()'s last-segment rule, so the engine
 * filed a finding titled `airway-record 429`: a number lifted out of an error
 * message, stored and served as if the upstream had reported it as data. That
 * is fabricated content, which house rule 1 forbids outright.
 *
 * tools/probe_hp_batch.py already rejects this shape ("HTTP-200 refusals"), so
 * the batch verifier caught it and the ENGINE did not — the gap this closes.
 *
 * What counts as an error report is kept deliberately narrow, because a false
 * positive here silently deletes a real source:
 *
 *   - only a root-level `error` / `errors` / `fault` member is considered;
 *   - only when it holds an OBJECT, a non-empty ARRAY or a non-empty STRING.
 *     `"error": null`, `"error": 0` and `"error": false` are how a great many
 *     APIs spell SUCCESS, and an envelope that carries records alongside one
 *     of those must keep working exactly as before;
 *   - and the caller only asks once no records array has been found at all, so
 *     a document that did hand over records is never reclassified.
 *
 * Returns 1 and fills `msg`/`code` when the document is an error report.
 * `code` is left at -1 when the document carried no numeric code. */
static int hp_json_error_doc(cJSON *doc, char *msg, size_t cap, long *code) {
  static const char *ERR_KEYS[] = { "error", "errors", "fault", NULL };
  if (!cJSON_IsObject(doc)) return 0;
  cJSON *node = NULL;
  for (int i = 0; ERR_KEYS[i] && !node; i++) {
    cJSON *e = cJSON_GetObjectItem(doc, ERR_KEYS[i]);
    if (!e) continue;
    if (cJSON_IsObject(e) && cJSON_GetArraySize(e) > 0)                node = e;
    /* Element 0 of an `errors` array only. This reads as a first-only discard
     * to the exhaustiveness scanner and is not one: nothing from this document
     * is stored under ANY branch of this function — the whole point of it is
     * that the response carried no records — so element 0 is a representative
     * message for the log line and a place to look for a status code, not a
     * record we are choosing over its siblings. Walking the rest would add log
     * noise and change nothing about what is kept, which is nothing. */
    else if (cJSON_IsArray(e)  && cJSON_GetArraySize(e) > 0)           node = cJSON_GetArrayItem(e, 0);   /* exhaustive-ok: error report, not records — nothing here is ever stored */
    else if (cJSON_IsString(e) && e->valuestring && e->valuestring[0]) node = e;
  }
  if (!node) return 0;

  *code = -1;
  msg[0] = 0;
  if (cJSON_IsString(node)) {
    snprintf(msg, cap, "%.200s", node->valuestring);
  } else if (cJSON_IsObject(node)) {
    static const char *MSG_KEYS[] = { "message", "msg", "description", "detail",
                                      "details", "reason", "title", NULL };
    for (int i = 0; MSG_KEYS[i] && !msg[0]; i++) {
      cJSON *m = cJSON_GetObjectItem(node, MSG_KEYS[i]);
      if (m && cJSON_IsString(m) && m->valuestring[0])
        snprintf(msg, cap, "%.200s", m->valuestring);
    }
    static const char *CODE_KEYS[] = { "code", "status", "statusCode", NULL };
    for (int i = 0; CODE_KEYS[i] && *code < 0; i++) {
      cJSON *v = cJSON_GetObjectItem(node, CODE_KEYS[i]);
      if (v && cJSON_IsNumber(v))                    *code = (long)v->valuedouble;
      else if (v && cJSON_IsString(v) && isdigit((unsigned char)v->valuestring[0]))
        *code = strtol(v->valuestring, NULL, 10);
    }
  }
  if (!msg[0]) snprintf(msg, cap, "(no message)");
  return 1;
}

/* Is this 200-OK OBJECT a refusal in one of the shapes hp_json_error_doc()
 * does not cover — no `error` member, but the whole document says "no"?
 *
 *   {"message":"API rate limit exceeded"}         (GitHub)
 *   {"detail":"Not found."}                       (DRF)
 *   {"status":"error","message":"…"}             (many)
 *   {"success":false,"error_description":"…"}
 *   {"ok":false,"msg":"…"}
 *
 * The root-is-the-record fallback stored each of these as a record — a
 * refusal filed as data (review 2026-12-13). Deliberately narrow, because a
 * false positive deletes a real single-object record. EVERY root member must
 * be an envelope word (message, msg, detail, code, status, statusCode,
 * error_description, success, ok, error, errors, data/result/results when
 * null or empty, request_id, timestamp, path) — a record has fields of its
 * own (a launch record with "success": false also has an id, a name, a date),
 * a refusal has only these — and then one of:
 *   - `success` or `ok` is boolean false (or the string "false");
 *   - `status` is a STRING reading error / fail / failed / false;
 *   - a message string (message, msg, detail, error_description) is present.
 * Returns 1 and fills `msg` with the message when it is a refusal; 2 when the
 * envelope affirms success and carries nothing (the upstream's own empty);
 * 0 when it is not an envelope at all (a record). */
static int hp_json_refusal_doc(const cJSON *doc, char *msg, size_t cap) {
  if (!cJSON_IsObject(doc) || !doc->child) return 0;
  static const char *const ENVELOPE[] = { "message", "msg", "detail", "code",
    "status", "statusCode", "error_description", "success", "ok", "error",
    "errors", "data", "result", "results", "request_id", "requestId",
    "timestamp", "path", NULL };
  for (const cJSON *m = doc->child; m; m = m->next) {
    int in = 0;
    for (int i = 0; ENVELOPE[i]; i++)
      if (m->string && !strcmp(m->string, ENVELOPE[i])) { in = 1; break; }
    if (!in) return 0;
    if (m->string && (!strcmp(m->string, "data") || !strcmp(m->string, "result") ||
                      !strcmp(m->string, "results")) &&
        !cJSON_IsNull(m) && cJSON_GetArraySize(m) > 0)
      return 0;                                  /* it carries a payload */
  }
  msg[0] = 0;
  static const char *const MSG_KEYS[] = { "message", "msg", "detail",
                                          "error_description", NULL };
  for (int i = 0; MSG_KEYS[i] && !msg[0]; i++) {
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(doc, MSG_KEYS[i]);
    if (cJSON_IsString(m) && m->valuestring && m->valuestring[0])
      snprintf(msg, cap, "%.200s", m->valuestring);
  }
  int refused = 0;
  static const char *const FLAG_KEYS[] = { "success", "ok", NULL };
  for (int i = 0; FLAG_KEYS[i] && !refused; i++) {
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(doc, FLAG_KEYS[i]);
    if (cJSON_IsFalse(f) ||
        (cJSON_IsString(f) && f->valuestring && !strcasecmp(f->valuestring, "false")))
      refused = 1;
  }
  if (!refused) {
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(doc, "status");
    if (cJSON_IsString(st) && st->valuestring &&
        (!strcasecmp(st->valuestring, "error") || !strcasecmp(st->valuestring, "fail") ||
         !strcasecmp(st->valuestring, "failed") || !strcasecmp(st->valuestring, "false")))
      refused = 1;
  }
  /* An envelope that AFFIRMS success and carries nothing ({"status":"ok",
   * "message":"no results"}) is the upstream's own empty: 2 — emit nothing,
   * and it is not a failure either. */
  if (!refused) {
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(doc, "status");
    const cJSON *sc = cJSON_GetObjectItemCaseSensitive(doc, "success");
    const cJSON *okk = cJSON_GetObjectItemCaseSensitive(doc, "ok");
    if (cJSON_IsTrue(sc) || cJSON_IsTrue(okk) ||
        (cJSON_IsString(st) && st->valuestring &&
         (!strcasecmp(st->valuestring, "ok") || !strcasecmp(st->valuestring, "success"))))
      return 2;
  }
  if (!refused && msg[0]) refused = 1;
  if (refused && !msg[0]) snprintf(msg, cap, "(no message)");
  return refused;
}

/* ── JSONP ───────────────────────────────────────────────────────────────
 *
 * `cb({...})`, `null([...]);`, `({...})`, a callback behind an empty block
 * comment, and an XSSI guard
 * line (`)]}'`) are JSON wrapped for a <script> tag. cJSON reads none of them,
 * so every such upstream was rejected outright: NMC typhoon tracks, the BSE and
 * NEEQ disclosure APIs (`null([...])`), Sabae's bus feed (`({...})`).
 *
 * -> a malloc'd copy of the JSON inside, or NULL when `body` is not wrapped.
 * Valid JSON can never be mistaken for it: a JSON text does not begin with an
 * identifier followed by `(`, and the inside must itself open with { or [. */
static char *hp_jsonp_inner(const char *body) {
  if (!body) return NULL;
  const char *p = body;
  if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
  while (isspace((unsigned char)*p)) p++;
  if (!strncmp(p, ")]}'", 4)) {                       /* XSSI guard line */
    const char *nl = strchr(p, '\n');
    if (!nl) return NULL;
    return hp_dup(nl + 1);
  }
  if (!strncmp(p, "/**/", 4)) { p += 4; while (isspace((unsigned char)*p)) p++; }
  if (isalpha((unsigned char)*p) || *p == '_' || *p == '$') {      /* callback name */
    while (isalnum((unsigned char)*p) || *p == '_' || *p == '$' || *p == '.') p++;
  }
  while (isspace((unsigned char)*p)) p++;
  if (*p != '(') return NULL;
  const char *in = p + 1;
  const char *end = body + strlen(body);
  while (end > in && isspace((unsigned char)end[-1])) end--;
  if (end > in && end[-1] == ';') { end--; while (end > in && isspace((unsigned char)end[-1])) end--; }
  if (end <= in || end[-1] != ')') return NULL;
  end--;
  const char *q = in;
  while (q < end && isspace((unsigned char)*q)) q++;
  /* cb(({...})): a second pair of parens around the payload (NMC typhoons). */
  while (q < end && *q == '(') {
    const char *e2 = end;
    while (e2 > q && isspace((unsigned char)e2[-1])) e2--;
    if (e2 <= q + 1 || e2[-1] != ')') break;
    q++; end = e2 - 1;
    while (q < end && isspace((unsigned char)*q)) q++;
  }
  if (q >= end || (*q != '{' && *q != '[')) return NULL;
  size_t n = (size_t)(end - q);
  char *out = malloc(n + 1);
  if (!out) return NULL;
  memcpy(out, q, n);
  out[n] = 0;
  return out;
}

/* THE WALL VOCABULARY, one phrase list per shape, each in its own function
 * because TWO readers parse them: hp_body_refusal_at below, and the probe
 * tools, which read these very lists out of this file (tools/jo_http.py,
 * `_c_markers`) so the probe and the engine cannot disagree about what a wall
 * says. Keep each phrase a `jo_strcasestr(body, "...")` call on its own.
 *
 * Only words a vendor puts in the page it serves INSTEAD of the data. Not
 * "limit" (a legitimate parameter name, in half the URLs in this tree) and not
 * "access denied" (a phrase permit decisions and FOI logs really carry). */
static int hp_body_is_ratelimit(const char *body) {
  return body && (jo_strcasestr(body, "rate limit") ||
                  jo_strcasestr(body, "rate-limit") ||
                  jo_strcasestr(body, "too many requests"));
}

static int hp_body_is_botwall(const char *body) {
  return body && (jo_strcasestr(body, "Pardon Our Interruption") ||
                  /* What Cloudflare serves TODAY (measured 2026-11-03 on two
                   * UK parish-council feeds); the two spellings below it are
                   * its older interstitial. */
                  jo_strcasestr(body, "Just a moment") ||
                  jo_strcasestr(body, "Checking your browser") ||
                  jo_strcasestr(body, "Attention Required") ||
                  jo_strcasestr(body, "cf-browser-verification") ||
                  /* Imperva's block page, measured 2026-11-07 on
                   * wl-api.mf.gov.pl. Keyed on the incident TEXT, not on the
                   * `_Incapsula_Resource` script, which harp.lg.jp also
                   * serves on an ordinary 404 page. */
                  jo_strcasestr(body, "Incapsula incident ID") ||
                  /* The <noscript> text of the cookie wall
                   * archives.meurthe-et-moselle.fr answers rss.xml with
                   * (measured 2026-11-24: 229 bytes of text/html, a
                   * bot_mitigation_cookie, a script redirecting to a token
                   * URL). A vendor's own interstitial wording. */
                  jo_strcasestr(body, "JS enabled and cookies") ||
                  jo_strcasestr(body, "captcha"));
}

/* A refusal whose body says a CREDENTIAL lifts it. OpenAlex answers 429 with
 * "no API key … free daily budget shared by everyone on your network's IP":
 * a hostgate gap cannot help a budget measured in a day, a key does. */
static int hp_body_wants_key(const char *body) {
  return body && (jo_strcasestr(body, "api key") || jo_strcasestr(body, "api_key") ||
                  jo_strcasestr(body, "apikey") || jo_strcasestr(body, "access token"));
}

/* A CHALLENGE specifically: the vendor wants JavaScript EXECUTED, so no agent
 * reaches it and the agent ladder is the wrong advice. That is a narrower
 * claim than "a wall", and it had to be, because the obvious marker is a FALSE
 * POSITIVE on exactly the hosts the ladder does fix.
 *
 * Measured 2026-11-05, two groups: 50 hosts that refused all five agents in
 * the ladder, against the 6 an agent recovered over two readings each.
 *
 *     marker                        refused-all   agent-fixable
 *     cf_chl_opt                       45/50          0/6     <- discriminates
 *     cdn-cgi/challenge-platform       46/50          1/6     <- does NOT
 *     cf-browser-verification           0/50          0/6
 *
 * Cloudflare injects the `challenge-platform` script into ORDINARY error
 * pages too: www.salemcountynj.gov serves a plain 1,901-byte "403 Forbidden"
 * carrying that tag, and the agent minus the word "collector" fetches its feed
 * 200 twice over. Keying on it would have told the reader not to try the one
 * thing that works. `cf_chl_opt` is the challenge's own options variable and
 * appeared in none of the six. The old `cf-browser-verification` is kept for
 * Cloudflare's previous generation, measured at 0/50 today. */
static int hp_body_is_challenge(const char *body) {
  return body && (jo_strcasestr(body, "cf_chl_opt") ||
                  jo_strcasestr(body, "cf-browser-verification"));
}


/* ── a 200 whose body is a REFUSAL rather than the data ───────────────────
 *
 * Two shapes, named apart because their remedies are opposite: a rate limiter
 * (a per-host gap in core/hostgate.c, budget measured first) and a bot wall
 * (an agent in core/host_agents.def; pacing cannot reach a wall that refuses
 * an automated client at any rate). Both are set from the words the page
 * carries INSTEAD of the data, never from the status, which says 200.
 *
 * THIS LIVED INSIDE hp_run_json AND NOWHERE ELSE, which is this tree's
 * recurring defect rather than a new one. rule 1 records the bot-wall shape as
 * fixed on 2026-10-20 and the rate-limit shape on 2026-10-06; both fixes went
 * into ONE of the five mode drivers. An HP_XML row handed a challenge page
 * found no records, filed at most an `array-path-missing` notice whose remedy
 * says RE-POINT THE PATH, and returned 0 — the third reader sent hunting a
 * move that never happened, which is the exact mistake those two notes exist
 * to prevent. Measured 2026-11-03 on the 2026-10-25 sweep's largest remaining
 * family: 15 UK parish-council `/feed` rows, all HP_XML, whose bodies were
 * byte-identical at 33,245 bytes across 15 unrelated domains.
 *
 * `Just a moment` is in the list because that is what Cloudflare serves TODAY
 * — measured the same day on bosham-pc.gov.uk and branstonparishcouncil.gov.uk,
 * both `<title>Just a moment...</title>` — while the two spellings this list
 * already had (`Checking your browser`, `cf-browser-verification`) are its
 * older interstitial. So a JSON row behind current Cloudflare was getting the
 * wrong remedy too. A wall's wording is a dated reading, like everything else
 * in this file.
 *
 * The narrowness is the whole reason the test is trustworthy and must not be
 * widened: each phrase is a vendor's own interstitial, not something a data
 * body carries. NOT "access denied" (permit decisions and FOI logs are full of
 * it) and NOT a bare "limit" (a legitimate parameter name, in half the URLs in
 * this tree).
 *
 * A FOURTH SHAPE, AND IT IS THE ONLY ONE THAT READS ITS PHRASE OUT OF THE
 * `<title>` RATHER THAN THE WHOLE BODY (2026-11-07). A SITE IN MAINTENANCE
 * MODE SERVES ONE PAGE TO EVERY PATH. Measured on `www.finmac.or.jp`, the
 * securities-ADR centre: `/news/` answers HTTP **200**,
 * `/tokei-siryo/index_03/` answers **200**, and a path that cannot exist
 * answers **404** — and all three bodies are the same 7,249 bytes, md5
 * d5b3d549, `<title>メンテナンス中｜FINMAC</title>`. So the two registered rows
 * on those paths read `rc=0 records=0` with no notice, and the identical byte
 * count was the only hint that it was one host-level cause rather than two row
 * bugs. The 404 control is what makes it certain: a real 404 serves the same
 * page, so nothing about the status distinguishes a live path from a dead one
 * while the site is down. rule 1 has met this before without naming it —
 * `il-knesset-dates` returning "131,618 bytes of the OData service's HTML
 * maintenance page" — and there it was only caught because the row returned
 * non-zero.
 *
 * THE REMEDY IS THE OPPOSITE OF EVERY OTHER SHAPE HERE: not a gap, not an
 * agent, not a re-point. It is to WAIT and read the row again, which is why
 * naming it matters — a reader told "the endpoint may have moved" re-points a
 * row whose publisher is back the next morning, and that is a validated row
 * made unvalidated.
 *
 * WHY THE TITLE AND NOT THE BODY. "Maintenance" is ordinary data in this tree:
 * road maintenance, aircraft maintenance, maintenance of a register. A
 * substring test over the whole body would read a works register as a refusal,
 * which is the mistake 45b already blocks for "access denied". A page whose
 * TITLE says it is under maintenance is making the statement ABOUT ITSELF,
 * which is exactly the "the body's own words" principle this comment opens
 * with, sharpened to the one element that is never data. `hptest` 59-59e, with
 * 59c the control that matters: a body carrying the word in its data and a
 * data-shaped title stays silent. */
/* One definition, in lib/jocore.h: the second sighting was a bespoke
 * collector, which no engine-only test can reach (rule 4c). */
#define hp_title_says_maintenance(b) jo_title_says_maintenance(b)

/* THE ONE WORD TEST, and it takes the STATUS because one of its five shapes
 * may only be looked for once the status has already failed. Every mode driver
 * reaches this with a body the engine chose to parse, so they go through the
 * `hp_body_refusal` macro below and pass 200; the refusing-status arm in
 * hp_run passes what the server said. See jo_body_says_maintenance for why
 * that distinction is the whole safety argument for reading the body there. */
enum { HPR_NONE = 0, HPR_RATELIMIT, HPR_CHALLENGE, HPR_BOTWALL,
       HPR_MAINT_TITLE, HPR_MAINT_BODY, HPR_IPBLOCK };

/* Which refusal shape `body` wears, or HPR_NONE: the classification alone, so
 * a caller can ask without filing anything (empty_when asks before it lets a
 * page's own "nothing matched" words stand: hp_body_says_empty_ok). */
static int hp_body_refusal_kind(const char *body, long status) {
  if (!body) return HPR_NONE;
  if (hp_body_is_ratelimit(body))
    return HPR_RATELIMIT;
  /* A CHALLENGE is a bot wall whose remedy is NOT the agent ladder: see
   * hp_body_is_challenge for the marker and the measurement behind it. */
  if (hp_body_is_challenge(body))
    return HPR_CHALLENGE;
  if (hp_body_is_botwall(body))
    return HPR_BOTWALL;
  if (hp_title_says_maintenance(body))
    return HPR_MAINT_TITLE;
  /* The SAME finding by its second route: a maintenance notice with no
   * <title> at all, read only because the caller already has a refusing
   * status. jo_body_says_maintenance's comment carries the measurement (164
   * `*.repo.nii.ac.jp` rows, one 690-byte 503) and the argument for why the
   * body may be read here when it may not on a 200. The value is 2 rather
   * than 1 so every notice below can say which route found it: a record that
   * claimed "the page's own <title> says" of a body with no title would be
   * this disclosure inventing its own evidence. */
  if (status >= 400 && jo_body_says_maintenance(body))
    return HPR_MAINT_BODY;
  /* A FIFTH shape, and it is the one case here with NO remedy at all, which is
   * why it is named apart from the bot wall it otherwise resembles.
   * Cloudflare's `error code: 1005` is an ASN block — the whole datacenter
   * range is refused before any request detail is looked at — so neither an
   * agent nor a gap nor a browser profile reaches it. The tree has met it
   * before: collectors/sources/cam_webcamtaxi.c records webcamtaxi.com
   * answering "error 1005, a hard IP block, NOT a JS challenge" to cloud
   * hosts. Measured again 2026-11-11 on machi.to: HTTP 403 with a
   * SEVENTEEN-BYTE body, `error code: 1005`, under all four agent rungs.
   * Telling it apart from a challenge matters because the challenge's remedy
   * is an agent to try and this one's is "record it as unmeasurable". */
  if (jo_strcasestr(body, "error code: 1005") ||
      jo_strcasestr(body, "error 1005"))
    return HPR_IPBLOCK;
  return HPR_NONE;
}

static void hp_body_refusal_at(hp_run_state *st, const char *body,
                               long status) {
  switch (hp_body_refusal_kind(body, status)) {
    case HPR_RATELIMIT:   st->unreadable_ratelimit = 1; break;
    case HPR_CHALLENGE:   st->unreadable_botwall = 1;
                          st->unreadable_challenge = 1; break;
    case HPR_BOTWALL:     st->unreadable_botwall = 1; break;
    case HPR_MAINT_TITLE: st->unreadable_maintenance = 1; break;
    case HPR_MAINT_BODY:  st->unreadable_maintenance = 2; break;
    case HPR_IPBLOCK:     st->unreadable_ipblock = 1; break;
    default: break;
  }
}

/* A body the engine chose to parse: the five mode drivers' case. */
#define hp_body_refusal(st, body) hp_body_refusal_at((st), (body), 200)

/* ── empty_when: the upstream's OWN "nothing matched" page ────────────────
 *
 * hp_body_refusal's mirror image: the body's words say the request was
 * SERVED and held nothing. Measured 2026-12-21 (hptest 101): today an HTML
 * row handed its site's no-results page is already the honest empty (no
 * anchor matched, nothing filed), but the same page on a JSON, XML or CSV row
 * files a collector-fetch-failure ("the body is an HTML document"), and a
 * JSON `{"message":"No results found"}` files array-path-missing whose remedy
 * is RE-POINT THE PATH — the drift reading of an answer that is correct.
 *
 * ONE test, applied in hp_run after whichever mode driver read the page, so
 * it reaches every driver at once (the defect hp_body_refusal's history
 * records: a fix that went into one driver of five). The drivers stay as they
 * are; what a page's parse filed is snapshotted before it and put back when
 * the page emitted nothing and its body says empty_when. */
static int hp_empty_when_in(const char *spec, const char *body) {
  for (const char *p = spec; p && *p; ) {
    const char *e = strchr(p, ',');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    const char *a = p;
    while (n && *a == ' ') { a++; n--; }
    while (n && a[n - 1] == ' ') n--;
    if (n && jo_memmem(body, strlen(body), a, n)) return 1;
    if (!e) break;
    p = e + 1;
  }
  return 0;
}

/* 1 when `body` carries any alternative of `spec` (see hp_source.empty_when),
 * as served or after hp_xml_decode (entities, numeric references, CDATA). */
static int hp_body_says_empty(const char *spec, const char *body) {
  if (!spec || !*spec || !body) return 0;
  if (hp_empty_when_in(spec, body)) return 1;
  if (!strpbrk(body, "&<")) return 0;          /* nothing to decode */
  char *d = strdup(body);
  if (!d) return 0;
  hp_xml_decode(d);
  int hit = hp_empty_when_in(spec, d);
  free(d);
  return hit;
}

/* hp_body_says_empty, but never over a REFUSAL. A rate-limit page, a bot wall
 * or challenge, a maintenance notice or an ASN block is a fetch that did not
 * happen, whatever else it prints: a site's search template can carry its
 * "No results found" line on the very page that says the site is down for
 * maintenance, and reading that as an honest empty would be fabrication by
 * omission (rule 1: never decide a row's fate on a reading taken while its
 * publisher is down). So the refusal test every driver files from,
 * hp_body_refusal_kind, runs first and wins; `status` is what the server said
 * (200 for a page the engine parsed). hptest 101d. */
static int hp_body_says_empty_ok(const char *spec, const char *body,
                                 long status) {
  if (!hp_body_says_empty(spec, body)) return 0;
  return hp_body_refusal_kind(body, status) == HPR_NONE;
}

/* What ONE page's parse may file, so an empty_when page can take it back. */
typedef struct {
  int  path_missing, unlabelled, upstream_error;
  int  ratelimit, botwall, maintenance, ipblock, challenge;
  long err_code;
  char path_kind[96], err_msg[256];
} hp_empty_snap;

static void hp_empty_snap_take(const hp_run_state *st, hp_empty_snap *k) {
  k->path_missing = st->sh_path_missing;  k->unlabelled = st->sh_unlabelled;
  k->upstream_error = st->upstream_error; k->err_code = st->err_code;
  k->ratelimit = st->unreadable_ratelimit; k->botwall = st->unreadable_botwall;
  k->maintenance = st->unreadable_maintenance;
  k->ipblock = st->unreadable_ipblock;   k->challenge = st->unreadable_challenge;
  memcpy(k->path_kind, st->sh_path_kind, sizeof k->path_kind);
  memcpy(k->err_msg, st->err_msg, sizeof k->err_msg);
}

static void hp_empty_snap_put(hp_run_state *st, const hp_empty_snap *k) {
  st->sh_path_missing = k->path_missing;  st->sh_unlabelled = k->unlabelled;
  st->upstream_error = k->upstream_error; st->err_code = k->err_code;
  st->unreadable_ratelimit = k->ratelimit; st->unreadable_botwall = k->botwall;
  st->unreadable_maintenance = k->maintenance;
  st->unreadable_ipblock = k->ipblock;   st->unreadable_challenge = k->challenge;
  memcpy(st->sh_path_kind, k->path_kind, sizeof k->path_kind);
  memcpy(st->err_msg, k->err_msg, sizeof k->err_msg);
  st->unreadable = 0;
  st->page_records = 0;
}

/* Is this body an HTML DOCUMENT? For every mode whose data is not HTML — JSON,
 * XML, CSV, NDJSON — a body that is one is a redirect to a notice, a wall, or
 * an endpoint that has stopped serving data, and never an empty result set.
 * lib/rss_atom.c makes the same argument for the RSS collectors ("a 2xx body
 * that is not a feed AT ALL is not an empty feed either"); this is that rule
 * reaching the engine's own mode drivers. It is only ever consulted when the
 * parse found NO records, so it cannot change a run that emitted anything.
 *
 * TWO conditions, and the second one is here because the first version of this
 * failed its own control (hptest 58f): a body is an HTML document when it
 * BEGINS with markup — not merely when it contains some. `ward,method` /
 * `Ogaki,"<html>bicycle</html>"` is a CSV, and a register of web pages is an
 * ordinary thing to publish; reading it as a refusal would discard real
 * records, which is worse than the silence this test exists to end. A CSV
 * never opens with `<`, a JSON body never does, and an XML document opens with
 * `<?xml` or its root element and carries no html doctype.
 *
 * Only the LEADING bytes are read for the second condition, which is a
 * correctness choice before it is a cost one — a document says what it is in
 * its first bytes — and a cost one too, since this runs per page and these
 * bodies reach 111 MB. 2 KB is generous for a doctype, an XML declaration and
 * a comment ahead of the root element. */
/* ONE stderr phrase for "this body was not readable in the row's mode", shared
 * by every driver below, because two tools read these lines to corroborate a
 * verdict (`audit_registry_emit.py`'s FETCH_FAILED and `audit_batch_emit.py`'s
 * UNPARSEABLE) and four wordings would mean four patterns in each of them —
 * the drift this whole change is about, moved one layer out into the gates.
 * Measured: the first version of these sites printed a phrase per mode and
 * `audit_registry_emit.py` filed 25 of 89 correctly-disclosing rows as
 * SINK_MISMATCH, "a collector emitting under another id, or a bug".
 *
 * hp_run_json keeps its own historical `non-JSON body`, which both tools
 * already match and which appears in this tree's written record; adding a
 * second phrase there would be churn without a reader. */
static void hp_unreadable_log(hp_run_state *st, const char *detail) {
  fprintf(stderr, "[hp:%s] unreadable body: %s%s\n", st->s->id, detail,
          st->unreadable_ratelimit   ? " — it is a RATE-LIMIT page served as 200"
        : st->unreadable_botwall     ? " — it is a BOT-WALL page served as 200"
        : st->unreadable_maintenance == 2
                                     ? " — the body says the SITE IS IN MAINTENANCE; wait and re-read the row rather than re-pointing it"
        : st->unreadable_maintenance ? " — the page's own <title> says the "
                                       "SITE IS IN MAINTENANCE; wait and re-read the row rather than re-pointing it"
        : st->unreadable_ipblock     ? " — it is Cloudflare 1005, an ASN block: "
                                       "no agent or gap reaches it"
                                     : "");
}

/* One definition, in lib/jocore.h, for the reason the maintenance tests live
 * there: three phrase tests depend on knowing what kind of body they read, and
 * the newest of them is consulted by a bespoke collector's path too. */
#define hp_body_is_html(b) jo_body_is_html(b)

/* What a page decides AFTER its records are emitted: the upstream's declared
 * total, the next page, the page's record count. Shared by the tree path
 * (hp_run_json) and the incremental path (hp_run_json_stream) so the two cannot
 * decide differently. `doc` need only carry the envelope: nothing here reads
 * the record array itself, only `arr_n`, its length. */
static void hp_json_page_tail(hp_run_state *st, cJSON *doc, int arr_n) {
  const hp_source *s = st->s;
  /* The upstream's own count of what exists, read the way jsonlist reads it
   * (first page), so a truncation notice can report the real remainder and a
   * page_walk row stops exactly where its VJSON form stopped. */
  /* The one declared-total reader (lib/pagewalk.c). Bare root `count` is a
   * total only when it exceeds this page's records — a page-size `count` read
   * as the total makes a cut-short walk look complete (audit 2026-11-07). */
  /* A row's own total_path (CKAN `result.total`) wins over the shared
   * reader: the row says where its upstream states the count. */
  if (st->declared_total < 0 && s->total_path && *s->total_path) {
    const cJSON *tv = hp_path(doc, s->total_path);
    if (cJSON_IsNumber(tv) && tv->valuedouble >= 0 && tv->valuedouble < 9.0e15 &&
        tv->valuedouble == (double)(long long)tv->valuedouble)
      st->declared_total = (long)tv->valuedouble;
  }
  if (st->declared_total < 0)
    st->declared_total = jo_declared_total(doc, (long)arr_n,
                                           NULL, 0);
  /* `total` is what the walk has FETCHED, not what it emitted: the decision
   * compares it with the upstream's declared total, and a row whose
   * filter_query drops records (or whose sink refuses one) emits fewer than
   * the upstream handed over — which read as "the upstream holds more" and
   * filed a truncation notice on a walk that had read everything. */
  if (st->pw && !st->pw_next) {
    st->pw_next = pw_next_page(doc, st->url, arr_n, st->declared_total,
                                     st->available, &st->pw_full);
  }
  /* Hand the caller the next page URL when the row declared one, so the walk
   * continues instead of stopping at page 1. */
  if (s->next_path && !st->next_url) {
    cJSON *nx = hp_path(doc, s->next_path);
    if (nx && cJSON_IsString(nx) && nx->valuestring[0] &&
        /* a 16+ digit integer that jo_json_quote_bigints() turned into text is
         * still a NUMBER cursor: without a next_tmpl it is not a URL */
        !(!(s->next_tmpl && *s->next_tmpl) && strspn(nx->valuestring, "-0123456789") == strlen(nx->valuestring) && strlen(nx->valuestring) >= 16))
      st->next_url = strdup(nx->valuestring);
    /* A NUMERIC cursor. `cJSON_IsString` alone was blind to it, which is the
     * same defect this engine already records for identifier FIELDS ("SEC's
     * cik, RIPEstat's number, BrandMeister's id ... cJSON_IsString alone was
     * blind to every one of them", hptest T_NUM_ID) — and the commonest keyset
     * cursor there is, is an auto-increment row id.
     *
     * TWO SESSIONS FOUND THIS INDEPENDENTLY ON 2026-10-25, on two unrelated
     * APIs, which is what makes it a family rather than one upstream's quirk —
     * and both found it the same way, by watching a walk that should have
     * paged make ONE request:
     *
     *   - iNaturalist pages 385 million observations by `id_below=<the last id
     *     of the page>`; the row declared `next_path = "results.$last.id"` and
     *     got one request, storing 200 of a declared 385,217,394.
     *   - LegCo's votes reported "emitted 1000 of 1000 available" with no
     *     notice at all, having stored 1,000 of 542,997.
     *
     * Only with a `next_tmpl`, and that is not a nicety: without one the value
     * is used AS the next URL, and a bare number is not a URL. So a row that
     * states how to spend a cursor (`$filter=id gt {v}`) can use a numeric
     * one, and a row that expects the upstream to hand back a link is
     * unchanged. Integral values print as integers — "410612173", never
     * "410612173.0" or "4.1e+08", either of which the upstream would reject
     * or, worse, silently read as a different cursor. */
    else if (nx && cJSON_IsNumber(nx) && s->next_tmpl && *s->next_tmpl) {
      char nb[64];
      double v = nx->valuedouble;
      if (v >= (double)LLONG_MIN && v < (double)LLONG_MAX && v == (double)(long long)v)
        snprintf(nb, sizeof nb, "%lld", (long long)v);
      else
        snprintf(nb, sizeof nb, "%.17g", v);
      st->next_url = strdup(nb);
    }
  }
  st->page_records = arr_n;
}

/* ── Large JSON arrays read ONE RECORD AT A TIME ─────────────────────────────
 *
 * WHY. hp_run_json used to parse every body into one cJSON tree. A tree costs
 * ~20x the text (measured 2026-12-06: JO65_EUODS_772353EE41, a 23.3 MB OpenDataSoft
 * `exports/json`, 134,316 records, peaked at 467 MB RSS), and with the
 * scheduler's 40 workers the peak is the SUM of every tree in flight: a
 * 15-minute boot from an empty DB was killed by the kernel OOM killer at 12.5 GB
 * with five such exports running. 552 rows read whole-dataset exports.
 *
 * WHAT STREAMS. The raw body stays in memory (it is already there: the HTTP
 * layer buffers it) but no tree of it is ever built. Memory is the body plus
 * ONE record plus the collision map's 24 bytes per record. Exactly two shapes:
 *
 *   - the document IS the array, `array_path=.`   ([ {..}, {..}, ... ])
 *   - the array is ONE TOP-LEVEL KEY of the document, `array_path=features`
 *     ({ "total_count": N, "results": [ ... ], "next": ".." } — siblings before
 *     AND after the array, so a total that follows the records still reads)
 *
 * WHAT STILL BUILDS A TREE (each falls back, byte-for-byte the old path):
 *   - no declared array_path (densest-array mining needs the whole document),
 *   - `a+b+c` sibling arrays, dotted/crossing paths (`a.b`, `a.x=y`),
 *   - row_header_path (the header array is read per record),
 *   - next_path that reaches into the array (`$last`, the array's own key) or
 *     any next_path on a root array,
 *   - page_walk rows (the page-1 probe compares record identity SETS),
 *   - JSONP, a body under JO_HP_STREAM_MIN_BYTES (1 MiB: below it a tree is
 *     cheap and one path is the better-tested one),
 *   - ANY anomaly found before the first record is emitted: a body that is not
 *     an array at the declared place (an HTML error page, `{"error":..}`, the
 *     key gone), a separator the strict scan does not like, an element cJSON
 *     refuses, a truncated body. The old path then reads, refuses and DISCLOSES
 *     it exactly as before (hp_body_refusal, `non-JSON body`, array-path
 *     notices); streaming is only ever an optimisation of a body that was
 *     going to parse.
 *
 * WHY TWO PASSES. The uid collision guard (hp_collision_map) must know every
 * record's key BEFORE the first record is emitted, so a record's content-hash
 * suffix does not depend on whether its twin was already seen. Pass 1 parses
 * each record, derives its key and drops it; pass 2 parses it again to emit.
 * Parsing a record twice is cheap next to the network and the DB, and it keeps
 * "same records, same order, same keys" a property of one shared code path
 * (hp_cmap_add / hp_emit_record) rather than of two copies. Streaming straight
 * off the socket would need the keys first, so it would change that guarantee;
 * this is the buffered-body variant. */
typedef struct {
  const char *open;     /* the '[' */
  const char *first;    /* one past it */
  const char *close;    /* the ']' */
  const char *after;    /* one past the ']' */
  long        n;        /* elements, counted by a strict scan */
} hp_jsarr;

static const char *hp_js_ws(const char *p, const char *e) {
  while (p < e && (unsigned char)*p <= 32) p++;
  return p;
}

/* One past the JSON value that starts at `p` (no whitespace before it), or NULL
 * when it does not end before `e`. Finds a BOUNDARY only: whether the bytes are
 * valid JSON is cJSON's call, on each record, before anything is emitted. */
static const char *hp_js_skip(const char *p, const char *e) {
  if (p >= e) return NULL;
  if (*p == '"') {
    for (p++; p < e; p++) {
      if (*p == '\\') { p++; continue; }
      if (*p == '"') return p + 1;
    }
    return NULL;
  }
  if (*p == '{' || *p == '[') {
    int depth = 0;
    for (; p < e; p++) {
      char c = *p;
      if (c == '"') {
        for (p++; p < e; p++) {
          if (*p == '\\') { p++; continue; }
          if (*p == '"') break;
        }
        if (p >= e) return NULL;
        continue;
      }
      if (c == '{' || c == '[') depth++;
      else if (c == '}' || c == ']') { if (--depth == 0) return p + 1; }
    }
    return NULL;
  }
  const char *q = p;
  while (q < e && *q != ',' && *q != ']' && *q != '}' && (unsigned char)*q > 32) q++;
  return q > p ? q : NULL;
}

/* Count and bound the array whose '[' is `open`. Strict about separators (one
 * ',' between elements, none trailing) because cJSON is, and a body this scan
 * accepts and cJSON rejects would be emitted as a prefix. */
static int hp_jsarr_walk(const char *open, const char *e, hp_jsarr *a) {
  const char *p = hp_js_ws(open + 1, e);
  long n = 0;
  if (p < e && *p != ']') {
    for (;;) {
      const char *v = hp_js_skip(p, e);
      if (!v) return 0;
      n++;
      p = hp_js_ws(v, e);
      if (p >= e) return 0;
      if (*p == ',') { p = hp_js_ws(p + 1, e); continue; }
      if (*p == ']') break;
      return 0;
    }
  }
  if (p >= e || *p != ']') return 0;
  a->open = open; a->first = open + 1; a->close = p; a->after = p + 1; a->n = n;
  return 1;
}

/* Where the array is. key == NULL: the document is the array. Otherwise the
 * FIRST top-level member whose name matches `key` (cJSON_GetObjectItem's rule:
 * first, case-insensitive) must hold an array. Anything else: 0, and the caller
 * reads the body as a tree. */
static int hp_jsarr_locate(const char *body, const char *e, const char *key,
                           hp_jsarr *a) {
  const char *p = hp_js_ws(body, e);
  if (p >= e) return 0;
  if (!key) return *p == '[' && hp_jsarr_walk(p, e, a);
  if (*p != '{') return 0;
  size_t kl = strlen(key);
  for (p++;;) {
    p = hp_js_ws(p, e);
    if (p >= e || *p != '"') return 0;            /* `}` = key absent, too */
    const char *ks = p + 1;
    const char *kend = hp_js_skip(p, e);
    if (!kend) return 0;
    size_t kn = (size_t)(kend - 1 - ks);
    if (memchr(ks, '\\', kn)) return 0;           /* escaped name: let cJSON decode it */
    p = hp_js_ws(kend, e);
    if (p >= e || *p != ':') return 0;
    p = hp_js_ws(p + 1, e);
    if (kn == kl && strncasecmp(ks, key, kn) == 0)
      return *p == '[' && hp_jsarr_walk(p, e, a);
    const char *v = hp_js_skip(p, e);
    if (!v) return 0;
    p = hp_js_ws(v, e);
    if (p < e && *p == ',') { p++; continue; }
    return 0;
  }
}

typedef struct {
  const char *p, *close;
  char *buf; size_t cap;
} hp_jsit;

static void hp_jsit_init(hp_jsit *it, const hp_jsarr *a) {
  it->p = a->first; it->close = a->close; it->buf = NULL; it->cap = 0;
}
static int hp_jsit_more(hp_jsit *it) {
  it->p = hp_js_ws(it->p, it->close);
  return it->p < it->close;
}
/* The next element, parsed on its own by the SAME reader the tree path uses
 * (big integers quoted, whole element must parse). 1 = *out is a record the
 * caller deletes; 0 = no more; -1 = an element cJSON would not take. */
static int hp_jsit_next(hp_jsit *it, cJSON **out) {
  *out = NULL;
  if (!hp_jsit_more(it)) return 0;
  const char *v = hp_js_skip(it->p, it->close);
  if (!v) return -1;
  size_t n = (size_t)(v - it->p);
  if (n + 1 > it->cap) {
    size_t nc = it->cap ? it->cap : 4096;
    while (nc < n + 1) nc *= 2;
    char *nb = realloc(it->buf, nc);
    if (!nb) return -1;
    it->buf = nb; it->cap = nc;
  }
  memcpy(it->buf, it->p, n);
  it->buf[n] = 0;
  char *q = jo_json_quote_bigints(it->buf);
  cJSON *r = cJSON_ParseWithOpts(q ? q : it->buf, NULL, 1);
  free(q);
  it->p = hp_js_ws(v, it->close);
  if (it->p < it->close && *it->p == ',') it->p++;
  if (!r) return -1;
  *out = r;
  return 1;
}

static long g_hp_streamed_pages = 0;    /* pages read by hp_run_json_stream */
long hp_json_streamed_pages(void) { return __atomic_load_n(&g_hp_streamed_pages, __ATOMIC_RELAXED); }

/* Returns the run's emitted count when it read the page, -1 when this body is
 * not one it streams (the caller then reads it as a tree). Nothing has been
 * emitted and no run state moved when it returns -1. */
static int hp_run_json_stream(hp_run_state *st, const char *body) {
  const hp_source *s = st->s;
  if (!body || st->pw) return -1;
  if (s->row_header_path && s->row_header_path[0]) return -1;
  /* object_map / string_path rewrite the tree before the records are read */
  if (s->object_map || (s->string_path && s->string_path[0])) return -1;
  const char *ap = s->array_path;
  if (!ap || !*ap || strchr(ap, '+')) return -1;
  int root = !strcmp(ap, ".");
  if (!root) {
    int digits = 1;
    for (const char *q = ap; *q; q++) if (!isdigit((unsigned char)*q)) digits = 0;
    if (digits || strpbrk(ap, ".=$") || strlen(ap) >= 96) return -1;
  }
  if (s->next_path && *s->next_path) {
    if (root) return -1;
    size_t kl = strlen(ap);
    if (!strncasecmp(s->next_path, ap, kl) &&
        (s->next_path[kl] == '.' || !s->next_path[kl])) return -1;
  }
  size_t blen = strlen(body);
  if ((long long)blen < jo_env_long_strict("JO_HP_STREAM_MIN_BYTES", 1024 * 1024, 0, LONG_MAX))
    return -1;

  const char *e = body + blen;
  hp_jsarr a;
  if (!hp_jsarr_locate(body, e, root ? NULL : ap, &a)) return -1;
  if (a.n > INT_MAX / 2) return -1;
  int arr_n = (int)a.n;

  /* The envelope: everything but the records, with the array emptied. This is
   * what pw_next_page / jo_declared_total / next_path read, and it is what a
   * total AFTER the array (`"results":[...],"total_count":N`) lives in. */
  size_t pre = root ? 0 : (size_t)(a.open - body);
  size_t post = root ? 0 : (size_t)(e - a.after);
  char *skel_txt = malloc(pre + 2 + post + 1);
  if (!skel_txt) return -1;
  memcpy(skel_txt, body, pre);
  memcpy(skel_txt + pre, "[]", 2);
  if (post) memcpy(skel_txt + pre + 2, a.after, post);
  skel_txt[pre + 2 + post] = 0;
  cJSON *skel = jo_json_parse(skel_txt);
  free(skel_txt);
  if (!skel) return -1;
  if (!root) {
    const cJSON *ph = hp_path(skel, ap);
    if (!cJSON_IsArray(ph) || cJSON_GetArraySize((cJSON *)ph) != 0) {
      cJSON_Delete(skel); return -1;
    }
  }

  /* Pass 1: every record's key, and the page fingerprint's first eight. */
  hp_cmap cm;
  memset(&cm, 0, sizeof cm);
  cJSON *head = cJSON_CreateArray();
  hp_jsit it;
  hp_jsit_init(&it, &a);
  cJSON *rec = NULL;
  long cnt = 0;
  int rc;
  while ((rc = hp_jsit_next(&it, &rec)) == 1) {
    cJSON *flat = hp_json_flat(s, rec);
    hp_cmap_add(st, &cm, flat);
    if (flat) cJSON_Delete(flat);
    if (head && cnt < 8) cJSON_AddItemToArray(head, rec);   /* pw_page_fp reads 8 */
    else cJSON_Delete(rec);
    cnt++;
  }
  if (rc < 0 || cnt != a.n || !head) {
    free(it.buf); cJSON_Delete(head); cJSON_Delete(skel);
    free(cm.k); free(cm.ck);
    return -1;
  }

  /* Did the upstream actually move? (hp_run_json, same test, same place.) */
  if (st->rec_guard && arr_n > 0) {
    unsigned long long fp = pw_page_fp(head);
    if (st->page > 1 && st->rec_fp_set && fp == st->rec_fp) {
      st->rec_repeat = 1;
      st->page_records = 0;
      free(it.buf); cJSON_Delete(head); cJSON_Delete(skel);
      free(cm.k); free(cm.ck);
      __atomic_add_fetch(&g_hp_streamed_pages, 1, __ATOMIC_RELAXED);
      return st->emitted;
    }
    st->rec_fp = fp;
    st->rec_fp_set = 1;
  }
  cJSON_Delete(head);
  st->available += arr_n;
  unsigned char *dupmap = hp_cmap_finish(st, &cm);
  st->dup_map = dupmap;

  /* Pass 2: emit, in the order the upstream published. */
  int max = hp_record_cap(s);
  free(it.buf);
  hp_jsit_init(&it, &a);
  int ri = 0;
  while (hp_jsit_more(&it)) {
    if (max && st->emitted >= max) { st->truncated = 1; break; }
    if (st->ctx->cancel && *st->ctx->cancel) { st->truncated = 1; break; }
    rc = hp_jsit_next(&it, &rec);
    if (rc != 1) {                 /* parsed in pass 1; only an allocation failure */
      fprintf(stderr, "[hp:%s] record %d of the stream could not be re-read "
                      "(out of memory) — the rest of this page is not emitted\n",
              s->id, ri);
      st->truncated = 1;
      break;
    }
    cJSON *flat = hp_json_flat(s, rec);
    /* `rec` lives until the emit: hp_geom_capture() keeps a pointer to the
     * record's geometry, which hp_emit_record() prints whole. Freeing it
     * first was a use-after-free on every streamed GeoJSON page (bodies of
     * 1 MiB or more): 119 of 564 batch-87 WFS rows segfaulted. */
    if (!flat) { cJSON_Delete(rec); ri++; continue; }
    st->rec_idx = ri;
    hp_emit_record(st, flat);     /* spends the detail budget itself */
    cJSON_Delete(flat);
    cJSON_Delete(rec);
    ri++;
  }
  free(it.buf);
  st->dup_map = NULL;
  st->rec_idx = 0;
  free(dupmap);
  hp_collision_ord_free(st);
  hp_json_page_tail(st, skel, arr_n);
  cJSON_Delete(skel);
  __atomic_add_fetch(&g_hp_streamed_pages, 1, __ATOMIC_RELAXED);
  return st->emitted;
}

/* hp_source.string_path, HP_JSON (see hpengine.h): the string at the path is
 * parsed and takes the string's place in `doc`, so array_path, next_path and
 * total_path resolve through it as if the upstream had nested it. The node is
 * converted in place (its key, siblings and parent untouched) because hp_path
 * hands back the node and not its parent.
 * 0 = applied, or nothing to apply (absent, null, already structured: the
 * array_path rules decide); -1 = the string is not JSON, a FAILED fetch. */
static int hp_string_path_json(hp_run_state *st, cJSON *doc) {
  const hp_source *s = st->s;
  cJSON *n = hp_path(doc, s->string_path);
  if (!cJSON_IsString(n) || !n->valuestring) return 0;
  const char *v = n->valuestring;
  while (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n') v++;
  if (!*v) {                       /* "" carries nothing: read it as null */
    cJSON_free(n->valuestring);
    n->valuestring = NULL;
    n->type = (n->type & cJSON_StringIsConst) | cJSON_NULL;
    return 0;
  }
  cJSON *in = jo_json_parse(v);
  if (!in) {
    hp_body_refusal(st, v);
    fprintf(stderr, "[hp:%s] non-JSON body: the string at string_path \"%s\" "
                    "is not JSON (%.80s)%s\n", s->id, s->string_path, v,
            st->unreadable_ratelimit ? " — it is a RATE-LIMIT page"
          : st->unreadable_botwall   ? " — it is a BOT-WALL page" : "");
    st->unreadable = 1;
    return -1;
  }
  char *old = n->valuestring;
  n->type = (n->type & cJSON_StringIsConst) | (in->type & 0xFF);
  n->child = in->child;
  n->valuestring = in->valuestring;
  n->valueint = in->valueint;
  n->valuedouble = in->valuedouble;
  in->child = NULL;
  in->valuestring = NULL;
  in->type = cJSON_NULL;
  cJSON_Delete(in);
  cJSON_free(old);
  return 0;
}

/* hp_source.object_map (see hpengine.h): the object `node` becomes an array
 * of its members, in order, each object member gaining `_key` (or
 * `_member_key` when it has a `_key` of its own) and each other member
 * wrapped as {"_key":<name>,"value":<member>}. In place, as above.
 * -> members converted (0 for an empty object); -1 when `node` is not an
 * object (nothing changed); -2 when it has members and none is an object
 * (not a map of records; nothing changed); -3 out of memory. */
static int hp_object_map_apply(cJSON *node, int *wrapped) {
  *wrapped = 0;
  if (!cJSON_IsObject(node)) return -1;
  int n = 0, objs = 0;
  for (cJSON *m = node->child; m; m = m->next) {
    n++;
    if (cJSON_IsObject(m)) objs++;
  }
  if (n > 0 && objs == 0) return -2;
  for (cJSON *m = node->child; m; ) {
    cJSON *next = m->next;
    const char *k = m->string ? m->string : "";
    if (cJSON_IsObject(m)) {
      const char *kn = cJSON_GetObjectItemCaseSensitive(m, "_key") ? "_member_key" : "_key";
      if (!cJSON_AddStringToObject(m, kn, k)) return -3;
    } else {
      cJSON *w = cJSON_CreateObject();
      cJSON *v = cJSON_Duplicate(m, 1);
      if (!w || !v || !cJSON_AddStringToObject(w, "_key", k)) {
        cJSON_Delete(w); cJSON_Delete(v);
        return -3;
      }
      cJSON_AddItemToObject(w, "value", v);
      cJSON_ReplaceItemViaPointer(node, m, w);   /* frees `m` and its name */
      (*wrapped)++;
    }
    m = next;
  }
  /* The members' names are now fields; an array element carries none. */
  for (cJSON *m = node->child; m; m = m->next) {
    if (m->string && !(m->type & cJSON_StringIsConst)) cJSON_free(m->string);
    m->string = NULL;
    m->type &= ~cJSON_StringIsConst;
  }
  node->type = (node->type & ~0xFF) | cJSON_Array;
  return n;
}

static int hp_run_json_strict(hp_run_state *st, const char *body) {
  const hp_source *s = st->s;
  /* Every leading UTF-8 BOM, not one: cJSON skips a single BOM itself, and a
   * WordPress install whose theme and a plugin each emit one serves TWO —
   * JO41_WP_CORP_4012 answered 100 posts behind `EF BB BF EF BB BF` and the
   * row read "non-JSON body" every run (measured 2026-11-08). */
  while (body && (unsigned char)body[0] == 0xEF && (unsigned char)body[1] == 0xBB &&
         (unsigned char)body[2] == 0xBF) {
    body += 3;
    while (*body == ' ' || *body == '\t' || *body == '\r' || *body == '\n') body++;
  }
  { int sr = hp_run_json_stream(st, body);             /* big array: no tree */
    if (sr >= 0) return sr; }
  char *jsonp = hp_jsonp_inner(body);                  /* see hp_jsonp_inner */
  cJSON *doc = jo_json_parse(jsonp ? jsonp : body);
  free(jsonp);
  if (!doc) {
    /* A 200 that is really a refusal — the shared test, see hp_body_refusal. */
    hp_body_refusal(st, body);
    fprintf(stderr, "[hp:%s] non-JSON body%s\n", s->id,
            st->unreadable_ratelimit   ? " — it is a RATE-LIMIT page served as 200"
          : st->unreadable_botwall     ? " — it is a BOT-WALL page served as 200"
          : st->unreadable_maintenance ? " — the page says the SITE IS IN "
                                         "MAINTENANCE; wait and re-read the row rather than re-pointing it"
                                       : "");
    st->unreadable = 1;
    return st->emitted;
  }

  /* The records are a STRING inside the JSON (hp_source.string_path): parse
   * it into the tree before anything resolves a path. */
  if (s->mode == HP_JSON && s->string_path && s->string_path[0] &&
      hp_string_path_json(st, doc) < 0) {
    cJSON_Delete(doc);
    return st->emitted;
  }
  /* The array_path this page resolves. object_map without one means the root. */
  const char *ap = s->array_path;
  if (s->mode == HP_JSON && s->object_map) {
    if (!ap || !*ap) ap = ".";
    /* A root envelope is judged before it is read as a map: an error or a
     * refusal is a failed fetch, an empty success envelope the upstream's own
     * empty — never one "record" per envelope word. */
    cJSON *root_map = hp_path(doc, ap);
    if (root_map == doc && cJSON_IsObject(doc)) {
      char emsg[256]; long ecode = -1;
      int rd = 0;
      if (hp_json_error_doc(doc, emsg, sizeof emsg, &ecode) ||
          (rd = hp_json_refusal_doc(doc, emsg, sizeof emsg)) == 1) {
        st->upstream_error = 1;
        st->err_code = ecode;
        snprintf(st->err_msg, sizeof st->err_msg, "%s", emsg);
        fprintf(stderr, "[hp:%s] HTTP 200 carrying an error document where an "
                        "object map was declared: %s\n", s->id, emsg);
        cJSON_Delete(doc);
        return st->emitted;
      }
      if (rd == 2) {
        fprintf(stderr, "[hp:%s] HTTP 200 success envelope with no records: the "
                "upstream's own empty\n", s->id);
        cJSON_Delete(doc);
        return st->emitted;
      }
    }
    /* Every alternative of an `a+b` path is a map of its own. */
    char *dup = strdup(ap);
    char *save = NULL;
    for (char *alt = dup ? strtok_r(dup, "+", &save) : NULL; alt;
         alt = strtok_r(NULL, "+", &save)) {
      while (*alt == ' ') alt++;
      if (!*alt) continue;
      int wrapped = 0;
      int mr = hp_object_map_apply(hp_path(doc, alt), &wrapped);
      if (mr == -2 || mr == -3) {
        /* Not a map of records (or no memory to read it as one): what the row
         * declared is not what came back. Filed as the path not resolving —
         * a shape notice and no records — never as an empty answer. */
        st->sh_path_missing++;
        snprintf(st->sh_path_kind, sizeof st->sh_path_kind, "%s",
                 mr == -2 ? "an object none of whose members is an object (object_map)"
                          : "an object map that could not be converted (out of memory)");
        fprintf(stderr, "[hp:%s] object_map: \"%s\" is %s, emitting nothing\n",
                s->id, alt, st->sh_path_kind);
        free(dup);
        cJSON_Delete(doc);
        return st->emitted;
      }
      if (wrapped > 0)
        fprintf(stderr, "[hp:%s] object_map: %d of %d member(s) of \"%s\" were "
                        "not objects; each is kept as {_key, value}\n",
                s->id, wrapped, mr, alt);
    }
    free(dup);
  }

  cJSON *arr = NULL;
  /* Set when `arr` is a hp_path_multi() reference wrapper rather than a node
   * borrowed from `doc`. It must be deleted on EVERY exit below — deleting it
   * frees the wrapper only, never the records it points at. */
  cJSON *arr_owned = NULL;
  if (ap && strchr(ap, '+')) {
    /* `a+b+c`: the records live in SEVERAL sibling arrays of one response —
     * SIDOF answers one date with NotasMatutinas, NotasVespertinas and
     * NotasExtraordinarias, and a row that names one of them discards the
     * other editions. Every alternative that resolves contributes its records,
     * in the order written; one that is absent (no extraordinary edition that
     * day) is not an error. If NONE resolves, the declared path is missing and
     * the row says so below, exactly as for a single path. `+` and not `|`
     * because the batch manifests are pipe-delimited, and because `+` already
     * means "this AND that" in id_keys. */
    cJSON *u = cJSON_CreateArray();
    char *dup = u ? strdup(ap) : NULL;
    char *save = NULL;
    for (char *alt = dup ? strtok_r(dup, "+", &save) : NULL; alt;
         alt = strtok_r(NULL, "+", &save)) {
      while (*alt == ' ') alt++;
      if (!*alt) continue;
      cJSON *n = hp_path(doc, alt);
      if (n && cJSON_IsArray(n)) {
        cJSON *e = NULL;
        cJSON_ArrayForEach(e, n) cJSON_AddItemReferenceToArray(u, e);
      } else if (n && cJSON_IsObject(n)) {
        cJSON_AddItemReferenceToArray(u, n);
      } else if (!n) {
        cJSON *multi = hp_path_multi(doc, alt);
        while (multi && cJSON_GetArraySize(multi) > 0)
          cJSON_AddItemToArray(u, cJSON_DetachItemFromArray(multi, 0));
        cJSON_Delete(multi);
      }
    }
    free(dup);
    if (u && cJSON_GetArraySize(u) > 0) arr = arr_owned = u;
    else cJSON_Delete(u);
  } else if (ap && *ap) {
    cJSON *n = hp_path(doc, ap);
    if (!n) {
      /* hp_path cannot cross an array. Retry with the descending walk, which
       * takes EVERY node at this path rather than one. Only reached when the
       * plain walk already failed, so no row that resolves today changes. */
      cJSON *multi = hp_path_multi(doc, ap);
      if (multi && cJSON_GetArraySize(multi) > 0) { arr = arr_owned = multi; }
      else cJSON_Delete(multi);
    }
    if (!arr && n && cJSON_IsArray(n)) arr = n;
    else if (!arr && n && cJSON_IsObject(n)) {         /* single record */
      /* Count it, exactly as the root-record path below does: an endpoint that
       * answers with one object at array_path was reporting "emitted 1 of 0
       * available", which reads as a discard when nothing was discarded. */
      st->available += 1;
      cJSON *flat = cJSON_CreateObject();
      hp_flatten(n, "", flat, 0);
      hp_emit_record(st, flat);
      cJSON_Delete(flat);
      cJSON_Delete(doc);
      return st->emitted;
    }
  }
  /* A DECLARED array_path that did not resolve means this response is not the
   * shape the row expects, so neither of the two guesses below is safe: the
   * densest-array heuristic would mine whatever other array the document
   * happens to contain, and the root-record fallback would file the envelope
   * itself as a finding (the ArcGIS 429 above). Emit nothing and say why.
   *
   * The row that declares NO array_path is untouched — it never told us where
   * its records live, so discovery and the single-object case are the only
   * things it can be served by, and tests 3 / 11 / 12 cover them. */
  int path_declared_missing = 0;
  if (!arr && ap && *ap) path_declared_missing = 1;

  if (!arr && !path_declared_missing) {
    hp_arrfind f = { 0 };
    hp_find_array(doc, 0, "", &f);
    arr = f.best;
    /* Discovery must not mine an ERROR REPORT as the record set. BuiltWith
     * answers a bad key with HTTP 200 and {"Errors":[{"Message":…,"Code":-2}]}
     * (measured 2026-12-07 with a dummy key): an array of objects, so on a row
     * that declares no array_path it was the only candidate and its one error
     * object was stored as a finding. When the sole candidate IS the root's
     * error/errors/fault member, there are no records, and the error-document
     * check below names the refusal. With another candidate beside it the
     * guess is left alone, so a document that carries records and a list of
     * partial errors keeps its records. */
    if (arr && f.cands == 1 && cJSON_IsObject(doc)) {
      static const char *EK[] = { "error", "errors", "fault", NULL };
      for (int i = 0; EK[i]; i++)
        if (cJSON_GetObjectItem(doc, EK[i]) == arr) { arr = NULL; break; }
    }
    /* Shape notice (b): the guess was made between several arrays. One
     * candidate is not a guess; a root array is the document itself. */
    if (arr && arr != doc && f.cands >= 2) {
      st->sh_fb_pages++;
      st->sh_fb = f;
    }
  }
  int max = hp_record_cap(s);

  if (!arr) {
    /* HTTP 200 with an error DOCUMENT. Checked here and not at parse time so
     * that an envelope carrying BOTH records and an `error` member keeps its
     * records: by this point we know the response handed over none. */
    char emsg[256]; long ecode = -1;
    if (hp_json_error_doc(doc, emsg, sizeof emsg, &ecode)) {
      st->upstream_error = 1;
      st->err_code = ecode;
      snprintf(st->err_msg, sizeof st->err_msg, "%s", emsg);
      fprintf(stderr, "[hp:%s] HTTP 200 carrying an error document: code=%ld %s\n",
              s->id, ecode, emsg);
      cJSON_Delete(doc);
      return st->emitted;
    }
    if (path_declared_missing) {
      /* Shape notice (a). Tallied HERE, after the error-document check: a
       * refusal is a failed fetch, not drift. Say what the path DID resolve
       * to, so the notice tells "the key is gone" from "the key now holds a
       * string". (An object at the path was filed as a single record above,
       * and an array — even an empty one — resolved, so neither reaches this.) */
      cJSON *n = hp_path(doc, ap);
      const char *kind = !n ? "absent"
                       : cJSON_IsString(n) ? "a string" : cJSON_IsNumber(n) ? "a number"
                       : cJSON_IsBool(n)   ? "a boolean" : cJSON_IsNull(n) ? "null"
                       : "a node of another type";
      /* Past the end is not drift. Eastmoney's data centre answers the page
       * after the last with {"result":null,"code":9201}, so every walk filed
       * an array-path-missing notice telling the analyst to re-point a path
       * that was fine on all the pages before it (batch 40, 2026-10-05). A
       * LATER page whose path is null or gone, after this walk has emitted,
       * is the upstream's end of data: the walk stops on page_records == 0 as
       * for an empty array. Page 1, or a path now holding a string or a
       * number, is still drift and still a notice. */
      if (st->page > 1 && st->emitted > 0 && (!n || cJSON_IsNull(n))) {
        fprintf(stderr, "[hp:%s] page %d: array_path \"%s\" is %s after %d "
                "record(s) — the upstream's end of data\n",
                s->id, st->page, ap, kind, st->emitted);
        cJSON_Delete(doc);
        return st->emitted;
      }
      st->sh_path_missing++;
      snprintf(st->sh_path_kind, sizeof st->sh_path_kind, "%s", kind);
      fprintf(stderr,
              "[hp:%s] array_path \"%s\" did not resolve — response is not the "
              "declared shape, emitting nothing\n", s->id, ap);
      cJSON_Delete(doc);
      return st->emitted;
    }
  }

  if (!arr) {                                          /* root IS the record */
    /* ...unless the root is a refusal envelope ({"message":"API rate limit
     * exceeded"}, {"status":"error",…}, {"success":false,…}) — a failed
     * fetch, never a record — or a success envelope that carries nothing
     * (the upstream's own empty). hp_json_refusal_doc() is the narrow test. */
    char rmsg[256];
    int rd = hp_json_refusal_doc(doc, rmsg, sizeof rmsg);
    if (rd == 1) {
      st->upstream_error = 1;
      st->err_code = -1;
      snprintf(st->err_msg, sizeof st->err_msg, "%s", rmsg);
      fprintf(stderr, "[hp:%s] HTTP 200 carrying a refusal envelope: %s\n", s->id, rmsg);
      cJSON_Delete(doc);
      return st->emitted;
    }
    if (rd == 2) {
      fprintf(stderr, "[hp:%s] HTTP 200 success envelope with no records: the "
              "upstream's own empty\n", s->id);
      cJSON_Delete(doc);
      return st->emitted;
    }
    /* Count it. The availability tally is the in-band "N of M" disclosure the
     * exhaustive-use rule requires, and this path used to skip it — a
     * single-object endpoint reported "emitted 1 of 0 available", which reads
     * as a discard when nothing was discarded. */
    st->available += 1;
    cJSON *flat = cJSON_CreateObject();
    hp_flatten(doc, "", flat, 0);
    hp_emit_record(st, flat);
    cJSON_Delete(flat);
    cJSON_Delete(doc);
    return st->emitted;
  }

  int arr_n = cJSON_GetArraySize(arr);
  /* Overpass: a query that timed out or ran out of memory answers HTTP 200
   * with an EMPTY `elements` and the cause in a root `remark` (measured
   * 2026-11-29, lib/jocore.h). The error-document check above cannot see it,
   * because the records array resolved — to nothing. Judged like an error
   * document that carried no code: an errored run, not a successful empty
   * one. Only an empty array reaches the test, so a response that handed over
   * records is never reclassified. */
  if (arr_n == 0) {
    const char *rm = jo_overpass_runtime_error(doc);
    if (rm) {
      st->upstream_error = 1;
      st->err_code = -1;
      fprintf(stderr, "[hp:%s] HTTP 200 carrying an Overpass runtime error: %.200s\n",
              s->id, rm);
      cJSON_Delete(doc);
      return st->emitted;
    }
  }
  /* Did the upstream actually move? Checked on the RECORDS, before anything is
   * counted or emitted, exactly as jsonlist_emit_paged() checks a VJSON walk.
   * hp_run's byte-identical test cannot see a server that ignores the cursor
   * but stamps each response with a fresh `took` / timestamp / request id: the
   * same records came back on every page, were re-emitted onto their own uids
   * to the page ceiling, and the ceiling then filed a truncation notice
   * claiming pages were pending. A repeat is the end of what this URL can
   * reach, not a page of records. */
  /* On the page-1 probe's response: which of its records page 1 did NOT
   * carry. NULL on every other page. */
  unsigned char *probe_new = NULL;
  int probe_new_n = 0;
  if (st->rec_guard && arr_n > 0) {
    unsigned long long fp = pw_page_fp(arr);
    /* page_walk's page-1 probe: the first URL had no page number (or 0), so
     * the walk asked for page 1 in case the API is 0-based. Whether this
     * response IS that probe is a question about the URL PAIR, and it is asked
     * that way — it used to be asked only when the ordered hash of the first
     * eight records matched, which a collection that moves between the two
     * requests defeats, and this engine's own detail hops put ~70 s between
     * them (jsonlist_page_fps(), hptest 28c/28d). On a 1-based API the records
     * are page 1's again, so the page is emitted MINUS the ones we hold:
     * whatever is left ARRIVED in between and is on this response alone, and
     * dropping the page would discard it. */
    char *p2 = (st->pw && !st->pw_probed && st->prev_url && st->page > 1)
                 ? pw_page_one_retry(st->prev_url, st->url) : NULL;
    if (p2) {
      free(st->pw_next);
      st->pw_next = p2;
      st->pw_probe = st->pw_probed = 1;
      st->page_records = arr_n;              /* keep walking */
      probe_new = calloc((size_t)arr_n, 1);
      if (probe_new) {
        int pi = 0;
        cJSON *pr;
        cJSON_ArrayForEach(pr, arr) {
          if (pi >= arr_n) break;
          if (!pw_fps_has(st->probe_fps, st->probe_nfps, pr)) {
            probe_new[pi] = 1;
            probe_new_n++;
          }
          pi++;
        }
      }
    } else if (st->page > 1 && st->rec_fp_set && fp == st->rec_fp) {
      /* Not the probe, and the same records again: a cursor being ignored. */
      st->rec_repeat = 1;
      st->page_records = 0;                  /* stop: nothing new */
      cJSON_Delete(arr_owned);
      cJSON_Delete(doc);
      return st->emitted;
    }
    st->rec_fp = fp;
    st->rec_fp_set = 1;
    /* A probe can only follow the first page; keep that page's identities. */
    if (st->pw && !st->pw_probed && st->page == 1) {
      free(st->probe_fps);
      st->probe_fps = pw_page_fps(arr, &st->probe_nfps);
    }
  }
  /* What the upstream HANDED OVER: a record the probe re-served is not a
   * second record, exactly as the whole page was not counted before. */
  st->available += probe_new ? probe_new_n : arr_n;
  /* The column names for this page, if the row declares where they are. Set
   * BEFORE hp_collision_map, because that function flattens every record to
   * compute its fallback key: a header visible to the emit loop but not to the
   * collision map would key records one way and emit them another. */
  if (s->row_header_path && s->row_header_path[0]) {
    cJSON *hdr = hp_path(doc, s->row_header_path);
    g_row_header = cJSON_IsArray(hdr) ? hdr : NULL;
    if (!g_row_header)
      fprintf(stderr, "[hp:%s] row_header_path '%s' is not an array in this "
                      "response — records keep their positional names\n",
              s->id, s->row_header_path);
  }
  /* Flag the records whose fallback key is shared with a sibling on this page,
   * before any of them is emitted — see hp_collision_map(). */
  unsigned char *dupmap = hp_collision_map(st, arr, arr_n, hp_json_flat);
  st->dup_map = dupmap;
  cJSON *rec;
  int ri = 0;
  cJSON_ArrayForEach(rec, arr) {
    if (max && st->emitted >= max) { st->truncated = 1; break; }
    if (st->ctx->cancel && *st->ctx->cancel) { st->truncated = 1; break; }
    if (probe_new && !probe_new[ri]) { ri++; continue; }   /* already held */
    cJSON *flat = hp_json_flat(s, rec);
    if (!flat) { ri++; continue; }
    st->rec_idx = ri;
    hp_emit_record(st, flat);     /* spends the detail budget itself */
    cJSON_Delete(flat);
    ri++;
  }
  /* The map describes THIS array only; a later single-record or detail emit
   * must not read it. */
  st->dup_map = NULL;
  st->rec_idx = 0;
  free(dupmap);
  free(probe_new);
  /* The occurrence numbers hp_collision_map may have allocated share the
   * map's lifetime, and there are four of these sites — freeing in three
   * of them is the shape this tree keeps finding, so it is one call. */
  hp_collision_ord_free(st);
  /* The header described THIS page's `doc`, which is freed below. Clearing it
   * here is what keeps a detail hop, a later page or the next row from reading
   * a dangling pointer — the same reason dup_map is cleared one line up. */
  g_row_header = NULL;
  hp_json_page_tail(st, doc, arr_n);
  /* The only exit that can hold a hp_path_multi wrapper: `arr_owned` is set
   * only together with `arr`, and every earlier return above it is on a path
   * where `arr` is NULL. Deleting the wrapper frees the reference array, not
   * the records inside `doc` that it points at. */
  cJSON_Delete(arr_owned);
  cJSON_Delete(doc);
  return st->emitted;
}

/* hp_source.json_attr (see hpengine.h): the value of EVERY `name="…"` /
 * `name='…'` attribute in `html` whose name sits on a whitespace boundary,
 * character references decoded, as ONE malloc'd JSON text — the value itself
 * when there is one; the arrays concatenated when there are several and all
 * are arrays; else a list holding each value. NULL when the page carries no
 * such attribute (or memory ran out); *found is how many were read. */
static char *hp_attr_json(const char *html, const char *name, int *found) {
  *found = 0;
  size_t nl = name ? strlen(name) : 0;
  if (!html || !nl) return NULL;
  char **vals = NULL;
  int nv = 0, cv = 0;
  const char *p = html, *hit;
  while ((hit = jo_strcasestr(p, name)) != NULL) {
    p = hit + nl;
    if (hit == html || !isspace((unsigned char)hit[-1])) continue;
    const char *q = p;
    while (isspace((unsigned char)*q)) q++;
    if (*q != '=') continue;
    q++;
    while (isspace((unsigned char)*q)) q++;
    char quote = *q;
    if (quote != '"' && quote != '\'') continue;
    const char *vs = q + 1, *ve = strchr(vs, quote);
    if (!ve) break;                              /* unterminated: no value */
    p = ve + 1;
    if (nv == cv) {
      int nc = cv ? cv * 2 : 4;
      char **nvals = realloc(vals, (size_t)nc * sizeof *nvals);
      if (!nvals) break;
      vals = nvals; cv = nc;
    }
    char *v = malloc((size_t)(ve - vs) + 1);
    if (!v) break;
    memcpy(v, vs, (size_t)(ve - vs));
    v[ve - vs] = 0;
    hp_xml_decode(v);
    vals[nv++] = v;
  }
  *found = nv;
  if (nv == 0) { free(vals); return NULL; }
  if (nv == 1) { char *one = vals[0]; free(vals); return one; }
  int all_arr = 1;
  size_t total = 3;
  for (int i = 0; i < nv; i++) {
    const char *b = vals[i], *e = b + strlen(b);
    while (b < e && isspace((unsigned char)*b)) b++;
    while (e > b && isspace((unsigned char)e[-1])) e--;
    if (e - b < 2 || *b != '[' || e[-1] != ']') all_arr = 0;
    total += (size_t)(e - b) + 1;
  }
  char *out = malloc(total);
  size_t w = 0;
  if (out) {
    out[w++] = '[';
    int first = 1;
    for (int i = 0; i < nv; i++) {
      const char *b = vals[i], *e = b + strlen(b);
      while (b < e && isspace((unsigned char)*b)) b++;
      while (e > b && isspace((unsigned char)e[-1])) e--;
      if (all_arr) {                             /* splice the elements */
        b++; e--;
        while (b < e && isspace((unsigned char)*b)) b++;
        while (e > b && isspace((unsigned char)e[-1])) e--;
      }
      if (b >= e) continue;                      /* [] or an empty value */
      if (!first) out[w++] = ',';
      memcpy(out + w, b, (size_t)(e - b));
      w += (size_t)(e - b);
      first = 0;
    }
    out[w++] = ']';
    out[w] = 0;
  }
  for (int i = 0; i < nv; i++) free(vals[i]);
  free(vals);
  return out;
}

/* A row that says its body is a JavaScript literal (hp_source.json_lenient)
 * has it re-spelled as strict JSON first — lib/json5.h. Spelling only: what
 * is not a literal still fails the parse inside and is reported there.
 * A row whose JSON lives in an HTML attribute (hp_source.json_attr) has it
 * taken out of the page first; a page without it is a failed fetch. */
static int hp_run_json(hp_run_state *st, const char *body) {
  char *attr = NULL;
  if (st->s->mode == HP_JSON && st->s->json_attr && st->s->json_attr[0] && body) {
    int found = 0;
    attr = hp_attr_json(body, st->s->json_attr, &found);
    if (!attr) {
      hp_body_refusal(st, body);
      char what[200];
      snprintf(what, sizeof what, "%s %.80s=\"…\" attribute in the page (json_attr)",
               found ? "out of memory reading the" : "no", st->s->json_attr);
      hp_unreadable_log(st, what);
      st->unreadable = 1;
      st->page_records = 0;
      return st->emitted;
    }
    if (found > 1)
      fprintf(stderr, "[hp:%s] json_attr: %d %s attributes in the page, all read\n",
              st->s->id, found, st->s->json_attr);
    body = attr;
  }
  int out;
  if (!st->s->json_lenient || !body) out = hp_run_json_strict(st, body);
  else {
    char *strict = json5_to_json(body);
    out = hp_run_json_strict(st, strict ? strict : body);
    free(strict);
  }
  free(attr);
  return out;
}

/* hp_source.string_path on an HP_HTML row (see hpengine.h): the body is JSON
 * and the page to read is the HTML string at the path. Everything after that
 * is hp_run_html — anchors, table_must, img_must — on the fragment. */
static int hp_run_html(hp_run_state *st, const char *html);
static int hp_run_html_in_json(hp_run_state *st, const char *body) {
  const hp_source *s = st->s;
  while (body && (unsigned char)body[0] == 0xEF && (unsigned char)body[1] == 0xBB &&
         (unsigned char)body[2] == 0xBF) body += 3;
  char *jsonp = hp_jsonp_inner(body);
  cJSON *doc = body ? jo_json_parse(jsonp ? jsonp : body) : NULL;
  free(jsonp);
  st->page_records = 0;
  if (!doc) {
    hp_body_refusal(st, body);
    hp_unreadable_log(st, "the body is not JSON, so no string_path HTML in it");
    st->unreadable = 1;
    return st->emitted;
  }
  cJSON *n = hp_path(doc, s->string_path);
  if (cJSON_IsString(n) && n->valuestring) {
    hp_run_html(st, n->valuestring);
    cJSON_Delete(doc);
    return st->emitted;
  }
  char emsg[256]; long ecode = -1;
  int rd = 0;
  if (hp_json_error_doc(doc, emsg, sizeof emsg, &ecode) ||
      (rd = hp_json_refusal_doc(doc, emsg, sizeof emsg)) == 1) {
    st->upstream_error = 1;
    st->err_code = ecode;
    snprintf(st->err_msg, sizeof st->err_msg, "%s", emsg);
    fprintf(stderr, "[hp:%s] HTTP 200 carrying an error document: code=%ld %s\n",
            s->id, ecode, emsg);
  } else if (rd == 2) {
    fprintf(stderr, "[hp:%s] HTTP 200 success envelope with no records: the "
            "upstream's own empty\n", s->id);
  } else if (st->page > 1 && st->emitted > 0 && (!n || cJSON_IsNull(n))) {
    fprintf(stderr, "[hp:%s] page %d: string_path \"%s\" is %s after %d "
            "record(s) — the upstream's end of data\n", s->id, st->page,
            s->string_path, n ? "null" : "absent", st->emitted);
  } else {
    char what[200];
    snprintf(what, sizeof what, "string_path \"%.80s\" is %s, not an HTML string",
             s->string_path, !n ? "absent" : cJSON_IsNull(n) ? "null"
             : cJSON_IsObject(n) ? "an object" : cJSON_IsArray(n) ? "an array"
             : "a scalar");
    hp_unreadable_log(st, what);
    st->unreadable = 1;
  }
  cJSON_Delete(doc);
  return st->emitted;
}

static int hp_emit_rows(hp_run_state *st, cJSON *rows);

static int hp_run_csv(hp_run_state *st, const char *body) {
  const hp_source *s = st->s;
  /* Headerless files (OFAC's sdn.csv and friends) must NOT be parsed with
   * headers=1: the first data row would become the column names and that row
   * would vanish. Parse positionally and name the columns col0..colN instead —
   * honest about what is known, and nothing is dropped. */
  /* Named forms exist because the manifest these rows are authored in is itself
   * pipe-delimited: writing `csv_delim=|` there produces a 14-field line and
   * fails the row rather than configuring it. */
  /* The delimiter is a STRING now: "ws" (a run of blanks) and "lit:<token>"
   * (any literal, any length) are what a fixed-width table and the 2ch-family
   * subject.txt need, and neither is a character. The single-character forms
   * resolve exactly as they always did. */
  char delim[64] = ",";
  if (s->csv_delim && s->csv_delim[0]) {
    if      (!strcmp(s->csv_delim, "tab")  || !strcmp(s->csv_delim, "\\t")) snprintf(delim, sizeof delim, "\t");
    else if (!strcmp(s->csv_delim, "pipe")) snprintf(delim, sizeof delim, "|");
    else if (!strcmp(s->csv_delim, "semi")) snprintf(delim, sizeof delim, ";");
    /* `comma` — the obvious spelling of the default, and 87 rows used it while
     * nothing accepted it. The `else` below takes the FIRST CHARACTER of an
     * unrecognised value, so those rows split their files on the letter **c**:
     * Japanese crime and accident CSVs contain no ASCII c at all, so every line
     * became ONE field whose NAME was the entire header line and whose value
     * was the entire row. Exactly the FDSN pipe defect this engine already
     * records — "the record COUNT was real, which is precisely why it read as
     * healthy for weeks" — and it was healthy-looking for longer: the
     * 2026-09-08 triage of the same rows reasoned about "two incidents that
     * match on all thirteen columns" while the engine was reading one. */
    else if (!strcmp(s->csv_delim, "comma") || !strcmp(s->csv_delim, ","))
                                            snprintf(delim, sizeof delim, ",");
    else if (!strcmp(s->csv_delim, "ws"))   snprintf(delim, sizeof delim, "ws");
    else if (!strncmp(s->csv_delim, "lit:", 4) && s->csv_delim[4])
                                            snprintf(delim, sizeof delim, "%s", s->csv_delim + 4);
    else if (!s->csv_delim[1])              snprintf(delim, sizeof delim, "%c", s->csv_delim[0]);
    /* A WORD that names nothing is a declaration error, and its first letter is
     * never what the author meant. Degrade to the default rather than to that
     * letter — a comma-separated file read with the right delimiter is the
     * likeliest recovery — and say so, loudly enough to be found. `lit:` is
     * how a multi-character delimiter is declared deliberately, and
     * `make lint-sources` fails the build on this shape so it cannot ship
     * again. */
    else {
      fprintf(stderr, "[hp] %s: csv_delim '%s' names nothing — reading as "
                      "comma. Known: comma, tab, pipe, semi, ws, lit:<token>\n",
              s->id, s->csv_delim);
    }
  }
  /* A title line above the header is dropped BEFORE the comment strip and the
   * parse, as physical lines: the header that follows it is still read with
   * full quoting (MEXT's header cells contain quoted line breaks). A row that
   * declares no skip enters here with body unchanged. */
  for (int i = 0; i < s->csv_skip_lines && *body; i++) {
    const char *eol = strchr(body, '\n');
    body = eol ? eol + 1 : body + strlen(body);
  }
  /* A comment banner is stripped BEFORE the parse, not filtered after it. With
   * headers=1 the parser takes row 0 as the column names, and URLhaus's row 0
   * is `# id,dateadded,url,...` — so post-filtering would have named every
   * column after a comment line, and the real header would have been read as a
   * record. */
  char *stripped = NULL;
  if (s->csv_comment && s->csv_comment[0]) {
    size_t n = strlen(body);
    stripped = malloc(n + 1);
    if (stripped) {
      size_t w = 0, clen = strlen(s->csv_comment);
      const char *p = body;
      while (*p) {
        const char *eol = strchr(p, '\n');
        size_t linelen = eol ? (size_t)(eol - p) + 1 : strlen(p);
        const char *t = p;
        while (*t == ' ' || *t == '\t') t++;
        if (strncmp(t, s->csv_comment, clen) != 0) {
          memcpy(stripped + w, p, linelen);
          w += linelen;
        }
        if (!eol) break;
        p = eol + 1;
      }
      stripped[w] = 0;
      body = stripped;
    }
  }
  /* An xlsx body arrives here as CSV that lib/xlsx.c wrote itself, so its
   * quoting is right by construction and the unterminated-quote repair must
   * not second-guess it: that repair splits every cell longer than its line
   * bound into junk records (lib/csv.c, csv_parse_wellformed). */
  cJSON *rows = s->mode == HP_XLSX
    ? csv_parse_wellformed(body, s->csv_no_header ? 0 : 1, delim, 0, NULL)
    : csv_parse_x(body, s->csv_no_header ? 0 : 1, delim, 0, NULL);
  /* Malformed rows the parser had to close at their own line end. Counted here
   * and disclosed once per run by hp_shape_notices: without it a file whose
   * quoting is broken parses to a different set of records than the upstream
   * served, and the run reports that smaller number as the whole truth. */
  st->sh_csv_repairs += csv_quote_repairs();
  /* An HTML page "parses" as CSV — every line becomes one unqueryable cell, so
   * the parse CANNOT refuse it and the row would report records it does not
   * have. Judged only for a body that is a DOCUMENT: a CSV whose cells happen
   * to contain markup is not one, because the test wants `<!doctype html` or
   * `<html`. An xlsx body reaching here was written by lib/xlsx.c and cannot
   * be a web page, so it is exempt. Read BEFORE `stripped` is freed, because
   * `body` may be pointing at it. */
  int served_html = s->mode != HP_XLSX && hp_body_is_html(body);
  if (served_html) hp_body_refusal(st, body);
  free(stripped);
  if (served_html) {
    hp_unreadable_log(st, "an HTML page, not CSV");
    st->unreadable = 1;
    cJSON_Delete(rows);
    return st->emitted;
  }
  return hp_emit_rows(st, rows);
}

/* Named rows (an array of {column: text} objects) -> records: availability,
 * page_records, the uid collision guard, the emit loop. Shared by the CSV/XLSX
 * path and the HTML table path so the two key and dedupe identically.
 * Consumes `rows`. */
static int hp_emit_rows(hp_run_state *st, cJSON *rows) {
  const hp_source *s = st->s;
  if (!rows) return 0;
  int max = hp_record_cap(s);
  st->available += cJSON_GetArraySize(rows);
  /* The page walk stops on `page_records <= 0`. Leaving it at 0 here meant a
   * paged CSV row read page 1 and silently discarded every page after it —
   * with no truncation notice either, since nothing set `truncated`. */
  st->page_records = cJSON_GetArraySize(rows);
  /* uid collision guard, same as the JSON path — a CSV with no row id whose
   * `id_keys` repeats (a phishing URL re-confirmed on a later date is a second
   * row in JPCERT's monthly files) must not collapse the differing rows. */
  unsigned char *dupmap = hp_collision_map(st, rows, cJSON_GetArraySize(rows), hp_csv_flat);
  st->dup_map = dupmap;
  cJSON *row;
  int ri = 0;
  cJSON_ArrayForEach(row, rows) {
    if (max && st->emitted >= max) { st->truncated = 1; break; }
    if (st->ctx->cancel && *st->ctx->cancel) { st->truncated = 1; break; }
    cJSON *flat = hp_csv_flat(s, row);
    if (!flat) { ri++; continue; }
    st->rec_idx = ri;
    /* CSV records take the detail hop too, keyed on a column name exactly as
     * a JSON record is keyed on a field. This path passed deepen=0, so a CSV
     * row declaring detail_url stamped EVERY record `_detail_pending` and
     * never made one hop — "pending" for a fetch that could never happen. */
    hp_emit_record(st, flat);
    cJSON_Delete(flat);
    ri++;
  }
  st->dup_map = NULL;
  st->rec_idx = 0;
  free(dupmap);
  /* The occurrence numbers hp_collision_map may have allocated share the
   * map's lifetime, and there are four of these sites — freeing in three
   * of them is the shape this tree keeps finding, so it is one call. */
  hp_collision_ord_free(st);
  cJSON_Delete(rows);
  return st->emitted;
}

/* ── XML ─────────────────────────────────────────────────────────────────── */

/* Tag name starting just past '<'. Stops at whitespace, '/' or '>'. */
static size_t hp_xml_name(const char *p, char *buf, size_t cap) {
  size_t n = 0;
  while (p[n] && !isspace((unsigned char)p[n]) && p[n] != '>' && p[n] != '/' &&
         n + 1 < cap) { buf[n] = p[n]; n++; }
  buf[n] = 0;
  return n;
}

/* Skip one `<!...>` construct that `p` points at (p[0]=='<', p[1]=='!'):
 * a CDATA section runs to its `]]>`, a comment to its `-->`, anything else
 * (DOCTYPE) to the next '>'. Returns the first byte AFTER it, or `end`.
 * Every scanner below uses this rather than a bare memchr('>') because a
 * CDATA payload is arbitrary text: NICT's feeds put HTML in it, so the first
 * '>' inside is a `<br>`'s, not the section's. */
static const char *hp_xml_skip_bang(const char *p, const char *end) {
  const char *needle; size_t nn;
  if (end - p >= 9 && !strncmp(p, "<![CDATA[", 9)) { needle = "]]>"; nn = 3; p += 9; }
  else if (end - p >= 4 && !strncmp(p, "<!--", 4))  { needle = "-->"; nn = 3; p += 4; }
  else                                              { needle = ">";   nn = 1; p += 2; }
  while (p < end) {
    const char *c = memchr(p, needle[0], (size_t)(end - p));
    if (!c || (size_t)(end - c) < nn) return end;
    if (!strncmp(c, needle, nn)) return c + nn;
    p = c + 1;
  }
  return end;
}

/* Does [p,end) contain a '<' that opens MARKUP — i.e. not one sitting inside
 * a CDATA section or a comment? Decides whether an element's content is text
 * or child elements. `<title><![CDATA[…]]></title>` used to answer yes (the
 * CDATA opener is a '<'), the recursion then treated `<![CDATA[` as a
 * declaration and skipped to the first '>', and the title was gone — the
 * record fell back to its <link> as a title on every IPA/NICT/MHLW feed. */
static int hp_xml_has_markup(const char *p, const char *end) {
  while (p < end && (p = memchr(p, '<', (size_t)(end - p))) != NULL) {
    if (p + 1 < end && p[1] == '!') { p = hp_xml_skip_bang(p, end); continue; }
    return 1;
  }
  return 0;
}

/* Encode one code point as UTF-8 into w; returns bytes written (1..4). */
static size_t hp_put_utf8(char *w, unsigned long cp) {
  if (cp < 0x80)         { w[0] = (char)cp; return 1; }
  if (cp < 0x800)        { w[0] = (char)(0xC0 | (cp >> 6));  w[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
  if (cp < 0x10000)      { w[0] = (char)(0xE0 | (cp >> 12)); w[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
                           w[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
  w[0] = (char)(0xF0 | (cp >> 18)); w[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  w[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); w[3] = (char)(0x80 | (cp & 0x3F)); return 4;
}

/* XML text → the characters it denotes, in place. Declared in hpengine.h so
 * the hand-written feed parsers (lib/rss_atom.c has its own five-entity,
 * first-CDATA-only copy of this) can share it instead of drifting.
 *
 * What it does:
 *   - unwraps every `<![CDATA[ … ]]>` section, however many, mixed with text
 *     in any order; the payload is copied VERBATIM, because inside CDATA an
 *     `&amp;` is four literal characters;
 *   - decodes the five predefined entities and `&#NNN;` / `&#xHHH;` numeric
 *     references to UTF-8. The old version stopped at code point 127, and on
 *     14 live NDL feeds — whose titles are written entirely as `&#x6b74;…` —
 *     every title was stored as its escape sequence, byte for byte;
 *   - leaves anything it cannot decode LITERAL: an unknown entity, a
 *     reference with no ';' within 12 bytes, a code point of 0 (a NUL would
 *     truncate the string), a surrogate, or one above U+10FFFF. Literal is
 *     visible in a read-back; a guessed character is not.
 * Never grows the string (the shortest reference, `&#N;`, is 4 bytes for 1;
 * a 4-byte UTF-8 sequence needs `&#65536;` = 8), so in-place is safe.
 * Text with no '&' and no '<' is copied byte-identically. */
void hp_xml_decode(char *s) {
  if (!s || !strpbrk(s, "&<")) return;
  char *w = s;
  for (char *r = s; *r; ) {
    if (*r == '<' && !strncmp(r, "<![CDATA[", 9)) {
      char *e = strstr(r + 9, "]]>");
      if (!e) { size_t n = strlen(r + 9); memmove(w, r + 9, n); w += n; break; }
      memmove(w, r + 9, (size_t)(e - (r + 9))); w += e - (r + 9);
      r = e + 3;
      continue;
    }
    if (*r != '&') { *w++ = *r++; continue; }
    if      (!strncmp(r, "&amp;", 5))  { *w++ = '&';  r += 5; continue; }
    else if (!strncmp(r, "&lt;", 4))   { *w++ = '<';  r += 4; continue; }
    else if (!strncmp(r, "&gt;", 4))   { *w++ = '>';  r += 4; continue; }
    else if (!strncmp(r, "&quot;", 6)) { *w++ = '"';  r += 6; continue; }
    else if (!strncmp(r, "&apos;", 6)) { *w++ = '\''; r += 6; continue; }
    if (r[1] == '#') {
      int hex = (r[2] == 'x' || r[2] == 'X');
      const char *d = r + 2 + hex;
      if (hex ? isxdigit((unsigned char)*d) : isdigit((unsigned char)*d)) {
        char *end = NULL;
        errno = 0;
        unsigned long cp = strtoul(d, &end, hex ? 16 : 10);
        if (end && *end == ';' && end - r <= 12 && errno == 0 &&
            cp > 0 && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF)) {
          w += hp_put_utf8(w, cp);
          r = end + 1;
          continue;
        }
      }
    }
    *w++ = *r++;                                  /* not decodable — literal */
  }
  *w = 0;
}

/* Flatten the ATTRIBUTES of one start tag into the same dotted keyspace its
 * child elements use, under an `@` prefix on the last segment: `@id`,
 * `Codelist.@agencyID`.
 *
 * They used to be dropped outright — hp_xml_flatten() walked child ELEMENTS
 * only — and the cost of that was a whole family of live sources. In SDMX
 * structural metadata the identity IS the attribute:
 *
 *   <str:Codelist id="CL_FREQ" agencyID="ILO" version="1.0">
 *
 * so ILO / OECD / ABS / Istat / ECB / Eurostat / IMF all parsed into records
 * that carried the human-readable <com:Name> and nothing to key it on. Two
 * live WITS endpoints were rejected in batch 20 rather than shipped as silent
 * partials, and the rest of the family was simply unreachable.
 *
 * `@` is the disambiguator because it is the one character an XML Name cannot
 * begin with, so `Codelist.@id` can never collide with a child element named
 * `id` under the same parent — the same property the JSON flattener gets from
 * dotting (`address.city` cannot collide with a member literally named
 * "address.city", since it builds every key itself). hp_flat_get() strips a
 * leading `@` when it compares last segments, so a row that declares
 * `id_keys=id` finds `@id` without knowing whether the upstream spells its
 * identity as an attribute or an element; `id_keys=@id` still selects the
 * attribute specifically.
 *
 * `p` points just past the tag NAME, `gt` at the closing '>' (or at the '/' of
 * a self-closing tag — a trailing slash carries no '=' and is skipped). */
/* One XML record's flatten state. `nfields` mirrors the object's size;
 * `drops` counts only an allocation that failed (nothing is dropped by a
 * bound since 2026-12-06) and becomes the record's `_fields_dropped` stamp,
 * exactly as the JSON flattener's does. */
/* `keys` indexes the keys already in `flat`: with no field bound a record of
 * N fields would otherwise cost N object scans per field. */
typedef struct { cJSON *flat; int nfields; int drops; seen_set keys; int noindex; } hp_xml_ctx;

/* Recursion guard for hp_xml_flatten. It was 4, which real records exceed —
 * a MODS name part, a DataCite affiliation identifier, an EAD component —
 * and everything below it vanished with no stamp. 32 is a stack bound, not
 * an editorial one. Past it the subtree's markup is stored whole under
 * `<key>.#xml` (2026-12-06); it used to be dropped and counted. */
#define HP_XML_MAX_DEPTH   32   /* exhaustive-ok: recursion bound; deeper markup is stored whole, not dropped */
/* An element name or a dotted key. 96 and 256 bytes used to cut them, and a
 * cut NAME broke the close-tag match it is also used to build. */
#define HP_XML_NAME 512
#define HP_XML_KEY 4096

/* Add `val` under `key`, or under the first free `key.N` when `key` is taken.
 * A taken key used to drop the second value in silence; two distinct XML
 * paths can flatten to one dotted string (`<a.b>` beside `<a><b>`), and a
 * repeated leaf that reaches here must not lose its value either. */
static int hp_xml_key_free(hp_xml_ctx *x, const char *k) {
  return x->noindex ? !cJSON_GetObjectItem(x->flat, k) : !seen_has(&x->keys, k);
}
static void hp_xml_key_take(hp_xml_ctx *x, const char *k, const char *val) {
  cJSON_AddStringToObject(x->flat, k, val);
  x->nfields++;
  if (!x->noindex) {
    seen_add(&x->keys, k);
    /* The index could not grow: scan the object from here on, which is
     * slower and still keeps every value. */
    if (!seen_has(&x->keys, k)) { x->noindex = 1; seen_free(&x->keys); }
  }
}
static void hp_xml_put(hp_xml_ctx *x, const char *key, const char *val) {
  if (hp_xml_key_free(x, key)) { hp_xml_key_take(x, key, val); return; }
  char alt[HP_XML_KEY + 16];
  for (int i = 1; ; i++) {             /* no bound: every value is kept */
    snprintf(alt, sizeof alt, "%s.%d", key, i);
    if (hp_xml_key_free(x, alt)) { hp_xml_key_take(x, alt, val); return; }
  }
}

/* Decode, trim and add one text value (element text or attribute value). */
static void hp_xml_put_text(hp_xml_ctx *x, const char *key, const char *vs, size_t vl) {
  char *val = (char *)malloc(vl + 1);
  if (!val) { x->drops++; return; }
  memcpy(val, vs, vl); val[vl] = 0;
  hp_xml_decode(val);
  /* trim AFTER decoding: `<title>\n <![CDATA[ x ]]>\n</title>` carries
   * padding inside the wrapper as well as around it */
  char *t = val;
  while (*t && isspace((unsigned char)*t)) t++;
  size_t tl = strlen(t);
  while (tl && isspace((unsigned char)t[tl - 1])) t[--tl] = 0;
  if (tl) hp_xml_put(x, key, t);
  free(val);
}

static void hp_xml_attrs(const char *p, const char *gt, const char *prefix,
                         hp_xml_ctx *x) {
  char key[HP_XML_KEY];
  /* A byte past ASCII is a name character: XML names are Unicode, and an
   * ASCII-only class cut althingi.is's `númer='28762' þingnúmer='158'` into
   * `@mer` twice (the `n`/`þingn` heads read as stray words) — measured
   * 2026-12-22. The bytes are UTF-8 by now (hp_body_to_utf8). */
#define HP_XML_NAME_START(c) (isalpha(c) || (c) == '_' || (c) == ':' || (c) >= 0x80)
#define HP_XML_NAME_CHAR(c)  (HP_XML_NAME_START(c) || isdigit(c) || (c) == '-' || (c) == '.')
  while (p < gt) {
    while (p < gt && !HP_XML_NAME_START((unsigned char)*p)) p++;
    const char *ns = p;
    while (p < gt && HP_XML_NAME_CHAR((unsigned char)*p)) p++;
    size_t nl = (size_t)(p - ns);
    if (!nl) return;
    while (p < gt && isspace((unsigned char)*p)) p++;
    if (p >= gt || *p != '=') continue;         /* not an attribute — skip it */
    p++;
    while (p < gt && isspace((unsigned char)*p)) p++;
    if (p >= gt) return;
    const char *vs; size_t vl;
    if (*p == '"' || *p == '\'') {
      char q = *p++;
      const char *e = memchr(p, q, (size_t)(gt - p));
      if (!e) return;                            /* unterminated — stop here  */
      vs = p; vl = (size_t)(e - p); p = e + 1;
    } else {
      vs = p;
      while (p < gt && !isspace((unsigned char)*p) && *p != '/') p++;
      vl = (size_t)(p - vs);
    }
    /* No length bound: a value of 4 KB or more used to be dropped with no
     * trace (the JSON path has never bounded a string). */
    if (!vl) continue;
    if (prefix && *prefix) snprintf(key, sizeof key, "%s.@%.*s", prefix, (int)nl, ns);
    else                   snprintf(key, sizeof key, "@%.*s", (int)nl, ns);
    if (cJSON_GetObjectItem(x->flat, key)) continue;   /* a duplicated attribute is malformed XML */
    hp_xml_put_text(x, key, vs, vl);
  }
}

/* Flatten one record element's children into `flat` with dotted keys, so an
 * XML record reaches hp_emit_record in exactly the shape a JSON one does and
 * every downstream field selector (title_keys, id_keys, lat_key…) works
 * unchanged.
 *
 * Nothing in it is dropped any more without a count. What used to be:
 *   - anything below depth 4, and every field past the 400th — now no field
 *     bound at all, and below HP_XML_MAX_DEPTH the markup stored whole;
 *   - a value of 4 KB or more (an abstract, a description) — now kept whole;
 *   - a REPEATED child — the second <dc:subject>, the second <author> and
 *     every field under it — because its key already existed. The first
 *     occurrence keeps the plain key, so every title_keys/id_keys declared
 *     against it still resolves to what it always did; the second is `name.1`,
 *     the third `name.2` (`author.1.name`, `author.1.@id`), the 0-based index
 *     the JSON flattener gives the same position;
 *   - an element's OWN text when it also has children (`<p>Hello <b>x</b></p>`
 *     kept "x" and lost "Hello") — now `<key>.#text`, the segments in order.
 *     `#` cannot begin an XML name, so it cannot collide with a child. */
/* Append `n` bytes to a growable text buffer. On allocation failure the text
 * is not appended and the caller's own-text value is simply shorter — never a
 * crash; it is the record's own prose, not a field the row keys on. */
static void hp_buf_add(char **b, size_t *n, size_t *cap, const char *s, size_t sl) {
  if (*n + sl + 1 > *cap) {
    size_t nc = (*n + sl + 1) * 2;
    char *g = realloc(*b, nc);
    if (!g) return;
    *b = g; *cap = nc;
  }
  memcpy(*b + *n, s, sl);
  *n += sl;
  (*b)[*n] = 0;
}

static void hp_xml_flatten(const char *p, const char *end, const char *prefix,
                           hp_xml_ctx *x, int depth) {
  if (depth > HP_XML_MAX_DEPTH) {
    /* Deeper than the walk goes: the subtree's markup, whole. */
    char k[HP_XML_KEY];
    snprintf(k, sizeof k, "%s%s#xml", prefix && *prefix ? prefix : "", prefix && *prefix ? "." : "");
    char *raw = (char *)malloc((size_t)(end - p) + 1);
    if (!raw) { x->drops++; return; }
    memcpy(raw, p, (size_t)(end - p)); raw[end - p] = 0;
    hp_xml_put(x, k, raw);
    free(raw);
    return;
  }
  char name[HP_XML_NAME], key[HP_XML_KEY];
  /* Child names seen at THIS level, for the repeat index. Grown on demand. */
  struct hp_xml_seen { char name[HP_XML_NAME]; int n; } *seen = NULL;
  int nseen = 0, cseen = 0;
  /* This element's own text: its content with every child element replaced
   * by one space and comments removed. CDATA stays raw for hp_xml_decode. */
  char *own = NULL; size_t own_n = 0, own_cap = 0;
  int own_text = 0;                           /* a non-blank byte was seen   */
  while (p < end) {
    const char *lt = memchr(p, '<', (size_t)(end - p));
    const char *run_end = lt ? lt : end;
    for (const char *q = p; q < run_end && !own_text; q++)
      if (!isspace((unsigned char)*q)) own_text = 1;
    hp_buf_add(&own, &own_n, &own_cap, p, (size_t)(run_end - p));
    if (!lt) break;
    p = lt + 1;
    if (p >= end) break;
    if (*p == '!') {                                       /* CDATA / comment / decl */
      const char *after = hp_xml_skip_bang(lt, end);
      if (end - lt >= 9 && !strncmp(lt, "<![CDATA[", 9)) {
        own_text = 1;
        hp_buf_add(&own, &own_n, &own_cap, lt, (size_t)(after - lt));
      }
      p = after;
      continue;
    }
    if (*p == '/' || *p == '?') {                          /* close / PI */
      const char *gt = memchr(p, '>', (size_t)(end - p));
      if (!gt) break;
      p = gt + 1;
      continue;
    }
    size_t nl = hp_xml_name(p, name, sizeof name);
    if (!nl) break;
    const char *gt = memchr(p, '>', (size_t)(end - p));
    if (!gt) break;
    hp_buf_add(&own, &own_n, &own_cap, " ", 1);          /* the child's place */
    /* The repeat index: 0 for the first child of this name, then 1, 2 … */
    int occ = 0, i = 0;
    for (; i < nseen; i++) if (!strcmp(seen[i].name, name)) { occ = ++seen[i].n; break; }
    if (i == nseen) {
      if (nseen == cseen) {
        int nc = cseen ? cseen * 2 : 16;
        struct hp_xml_seen *g = realloc(seen, (size_t)nc * sizeof *g);
        if (g) { seen = g; cseen = nc; }
      }
      if (nseen < cseen) {
        snprintf(seen[nseen].name, sizeof seen[nseen].name, "%s", name);
        seen[nseen].n = 0;
        nseen++;
      }
    }
    /* Build this child's key BEFORE the self-closing test, because a
     * self-closing element is not an empty element: `<Ref id="X" agencyID="Y"/>`
     * is pure attribute payload, and skipping the tag threw all of it away. */
    char idx[16] = "";
    if (occ) snprintf(idx, sizeof idx, ".%d", occ);
    if (prefix && *prefix) snprintf(key, sizeof key, "%s.%s%s", prefix, name, idx);
    else                   snprintf(key, sizeof key, "%s%s", name, idx);
    if (gt > p && gt[-1] == '/') {                         /* self-closing */
      hp_xml_attrs(p + nl, gt, key, x);
      p = gt + 1;
      continue;
    }
    char close[HP_XML_NAME + 4];
    int cl = snprintf(close, sizeof close, "</%s>", name);
    const char *vs = gt + 1, *ve = vs;
    /* find this element's matching close, allowing one level of same-name nest */
    int nest = 1;
    while (ve < end) {
      const char *l2 = memchr(ve, '<', (size_t)(end - ve));
      if (!l2) { ve = end; break; }
      if (l2 + 1 < end && l2[1] == '!') {     /* a `</x>` inside CDATA is text */
        ve = hp_xml_skip_bang(l2, end);
        continue;
      }
      if (!strncmp(l2, close, (size_t)cl)) {
        if (--nest == 0) { ve = l2; break; }
        ve = l2 + cl;
      } else if (l2[1] != '/' && !strncmp(l2 + 1, name, nl) &&
                 (isspace((unsigned char)l2[1 + nl]) || l2[1 + nl] == '>')) {
        nest++; ve = l2 + 1;
      } else {
        ve = l2 + 1;
      }
    }
    const char *eend = (ve < end) ? ve + cl : end;
    hp_xml_attrs(p + nl, gt, key, x);
    if (hp_xml_has_markup(vs, ve))
      hp_xml_flatten(vs, ve, key, x, depth + 1);           /* nested element */
    else if (ve > vs)
      hp_xml_put_text(x, key, vs, (size_t)(ve - vs));
    p = eend;
  }
  /* Own text beside (or instead of) children. This function only runs on
   * content that holds markup, or on a RECORD element's content — a leaf's
   * text is stored under its key by the caller — so any non-blank text here
   * would otherwise be lost: the prose around child elements, or the whole
   * value of a record element that holds only text (`<string>a</string>`),
   * which used to flatten to nothing and was never emitted. Whitespace runs
   * are collapsed: each removed child left a space, and the result is a
   * reconstruction of the element's prose, not a copy of its bytes. */
  if (own_text && own) {
    hp_xml_decode(own);
    size_t w = 0; int sp = 0;
    for (size_t r = 0; own[r]; r++) {
      if (isspace((unsigned char)own[r])) { sp = w > 0; continue; }
      if (sp) { own[w++] = ' '; sp = 0; }
      own[w++] = own[r];
    }
    own[w] = 0;
    if (w) {
      char okey[300];
      if (prefix && *prefix) snprintf(okey, sizeof okey, "%s.#text", prefix);
      else                   snprintf(okey, sizeof okey, "#text");
      hp_xml_put(x, okey, own);
    }
  }
  free(own);
  free(seen);
}

/* The element that repeats most often is the record. An explicit array_path
 * overrides it, because auto-detection picks the wrong element on a schema
 * whose leaf field is more numerous than its record (a list of <target>s each
 * holding many <name>s). */
static int hp_xml_record_tag(const char *body, char *out, size_t cap) {
  struct { char n[HP_XML_NAME]; int c; } tally[64];
  int nt = 0;
  char name[HP_XML_NAME];
  const char *bend = body + strlen(body);
  for (const char *p = body; (p = strchr(p, '<')) != NULL; ) {
    if (p[1] == '!') { p = hp_xml_skip_bang(p, bend); continue; } /* CDATA payload is not markup */
    p++;
    if (*p == '/' || *p == '?') continue;
    if (!hp_xml_name(p, name, sizeof name)) continue;
    int i = 0;
    for (; i < nt; i++) if (!strcmp(tally[i].n, name)) { tally[i].c++; break; }
    if (i == nt && nt < 64) { snprintf(tally[nt].n, sizeof tally[nt].n, "%s", name); tally[nt].c = 1; nt++; }
  }
  int best = -1;
  for (int i = 0; i < nt; i++)
    if (tally[i].c >= 2 && (best < 0 || tally[i].c > tally[best].c)) best = i;
  if (best < 0) return 0;
  snprintf(out, cap, "%s", tally[best].n);
  return 1;
}


/* Is this 200-OK XML body that yielded no record a protocol ERROR rather
 * than an empty page? Three shapes are read as such (review 2026-12-13):
 *   - OAI-PMH <error code="…">: an error, EXCEPT code="noRecordsMatch", which
 *     is the protocol's own honest empty;
 *   - a SOAP <Fault> (any prefix: <soap:Fault>, <S:Fault>, <env:Fault>);
 *   - SRU <diagnostics> holding a <diagnostic> (any prefix).
 * Returns 1 (error, `msg` filled), 2 (the upstream's own "nothing matched"),
 * or 0. Asked only when the page held no record, so a body carrying records
 * beside a warning is never reclassified. */
static int hp_xml_error_doc(const char *body, char *msg, size_t cap) {
  msg[0] = 0;
  if (!body) return 0;
  const char *e = strstr(body, "<error");
  while (e && !(e[6] == ' ' || e[6] == '>' || e[6] == '\t' || e[6] == '\n' || e[6] == '\r'))
    e = strstr(e + 6, "<error");
  if (e) {
    const char *gt = strchr(e, '>');
    const char *code = strstr(e, "code=");
    char cbuf[64] = "";
    if (code && gt && code < gt) {
      char q = code[5];
      const char *v = code + 6, *ve = (q == '"' || q == '\'') ? strchr(v, q) : NULL;
      if (ve && ve - v < (long)sizeof cbuf) { memcpy(cbuf, v, (size_t)(ve - v)); cbuf[ve - v] = 0; }
    }
    if (!strcmp(cbuf, "noRecordsMatch")) return 2;
    const char *txt = gt ? gt + 1 : e;
    const char *te = strchr(txt, '<');
    snprintf(msg, cap, "OAI-PMH error %s: %.*s", cbuf[0] ? cbuf : "(no code)",
             te ? (int)(te - txt > 180 ? 180 : te - txt) : 0, txt);
    return 1;
  }
  const char *f = strstr(body, "Fault>");
  if (f && f > body && (f[-1] == ':' || f[-1] == '<')) {
    const char *fs = strstr(body, "faultstring>");
    if (!fs) fs = strstr(body, "Text");            /* SOAP 1.2 <env:Text> */
    const char *t = fs ? strchr(fs, '>') : NULL;
    const char *te = t ? strchr(t + 1, '<') : NULL;
    snprintf(msg, cap, "SOAP Fault: %.*s", (t && te) ? (int)(te - t - 1 > 180 ? 180 : te - t - 1) : 0,
             t ? t + 1 : "");
    return 1;
  }
  const char *d = strstr(body, "diagnostics");
  if (d && strstr(d, "diagnostic>") ) {
    const char *m = strstr(d, "message>");
    const char *t = m ? m + 8 : NULL;
    const char *te = t ? strchr(t, '<') : NULL;
    snprintf(msg, cap, "SRU diagnostic: %.*s", te ? (int)(te - t > 180 ? 180 : te - t) : 0,
             t ? t : "");
    return 1;
  }
  return 0;
}

static int hp_run_xml(hp_run_state *st, const char *body) {
  const hp_source *s = st->s;
  char tag[96];
  if (s->array_path && *s->array_path) {
    snprintf(tag, sizeof tag, "%s", s->array_path);
    /* array_path here is an ELEMENT NAME, not a path — but every other
     * array_path in this engine is dotted, tools/probe_hp_batch.py resolves a
     * dotted XML path, and so 30 batch-30 rows declared `channel.item`,
     * probed PASS, and emitted nothing (a tag literally named "channel.item"
     * repeats zero times). When the declared name does not occur as a tag and
     * carries a dot, its last segment is what was meant. */
    char open[100];
    snprintf(open, sizeof open, "<%s", tag);
    const char *dot = strrchr(tag, '.');
    if (dot && dot[1] && !strstr(body, open)) memmove(tag, dot + 1, strlen(dot + 1) + 1);
  } else if (!hp_xml_record_tag(body, tag, sizeof tag)) {
    /* No repeated element AND the body is an HTML document: this is not an
     * empty page, it is a page. See hp_body_is_html. */
    if (hp_body_is_html(body)) {
      hp_body_refusal(st, body);
      hp_unreadable_log(st, "an HTML page, not XML");
      st->unreadable = 1;
      return st->emitted;
    }
    /* An OAI-PMH <error>, a SOAP Fault or SRU diagnostics is a refused
     * request, not an empty page (noRecordsMatch is the honest empty). */
    char xm[256];
    if (hp_xml_error_doc(body, xm, sizeof xm) == 1) {
      st->upstream_error = 1;
      st->err_code = -1;
      snprintf(st->err_msg, sizeof st->err_msg, "%s", xm);
      fprintf(stderr, "[hp:%s] HTTP 200 carrying an XML error: %s\n", s->id, xm);
      return st->emitted;
    }
    fprintf(stderr, "[hp:%s] XML with no repeated element\n", s->id);
    return 0;
  }
  /* A cursor element the page walk continues from — OAI-PMH's
   * <resumptionToken>. hp_run_json has resolved next_path since it was added;
   * the XML path never did, so an XML row that declared it paged not at all. */
  if (s->next_path && *s->next_path && !st->next_url) {
    char nopen[100], nclose[100];
    snprintf(nopen, sizeof nopen, "<%s", s->next_path);
    snprintf(nclose, sizeof nclose, "</%s>", s->next_path);
    const char *np = strstr(body, nopen);
    const char *ngt = np ? strchr(np, '>') : NULL;
    const char *nend = ngt ? strstr(ngt, nclose) : NULL;
    if (ngt && nend && nend > ngt + 1) {
      size_t vn = (size_t)(nend - (ngt + 1));
      char *v = malloc(vn + 1);
      if (v) {
        memcpy(v, ngt + 1, vn);
        v[vn] = 0;
        hp_xml_decode(v);            /* a token with '&' arrives as &amp; */
        /* An EMPTY <resumptionToken/> is the protocol saying "that was the
         * last page". Treating it as a cursor would refetch page 1 forever. */
        if (v[0]) st->next_url = v;
        else free(v);
      }
    }
  }
  char open[100], close[100];
  int ol = snprintf(open, sizeof open, "<%s", tag);
  /* Read once, on the first page, exactly as hp_run_json does. */
  if (st->declared_total < 0)
    st->declared_total = pw_declared_total_xml(body, open);
  int cl = snprintf(close, sizeof close, "</%s>", tag);
  int max = hp_record_cap(s);
  const char *p = body;
  int found = 0;
  cJSON *flats = cJSON_CreateArray();
  if (!flats) return 0;
  /* Per record, what a failed allocation kept out — the records are flattened
   * here and emitted below, so the count travels beside them and is handed to
   * hp_emit_record's `_fields_dropped` stamp at emit time. */
  int *drops = NULL, ndrops = 0, cdrops = 0;
  while ((p = strstr(p, open)) != NULL) {
    const char *after = p + ol;
    if (*after != '>' && !isspace((unsigned char)*after) && *after != '/') { p = after; continue; }
    const char *gt = strchr(p, '>');
    if (!gt) break;
    /* A self-closing record element is not necessarily empty: `<row id="1"
     * name="x"/>` is a whole record carried in attributes, and it used to be
     * skipped without being counted at all. One with no attributes is an
     * empty slot, counted as one by hp_emit_record. */
    int selfclose = gt[-1] == '/';
    const char *endrec = selfclose ? gt : strstr(gt, close);
    if (!endrec) {
      /* A record element that opens and never closes: the body was cut, and
       * this record and everything after it are unread. It used to end the
       * page in silence, looking complete. */
      st->truncated = 1;
      st->xml_unclosed = 1;
      fprintf(stderr, "[hp:%s] <%s> record opened and never closed after %d "
              "record(s): the body was cut\n", s->id, tag, found);
      break;
    }
    found++;
    st->available++;
    cJSON *flat = cJSON_CreateObject();
    if (flat) {
      hp_xml_ctx x = { .flat = flat };
      /* The RECORD element's own attributes, before its children. In SDMX
       * these are the whole identity — <str:Codelist id=".." agencyID=".."> —
       * and hp_xml_flatten() starts at gt+1, so nothing on the start tag was
       * ever seen. First in the object as well as first on the tag, so
       * hp_first_scalar()'s last-resort key lands on the identifier rather
       * than on the first prose field. */
      hp_xml_attrs(after, gt, "", &x);
      if (!selfclose) hp_xml_flatten(gt + 1, endrec, "", &x, 0);
      seen_free(&x.keys);
      /* Collected rather than emitted here: the collision guard needs every
       * record of the page keyed BEFORE the first one is emitted, exactly as
       * the JSON and CSV paths do it. */
      if (ndrops == cdrops) {
        int nc = cdrops ? cdrops * 2 : 64;
        int *g = realloc(drops, (size_t)nc * sizeof *g);
        if (g) { drops = g; cdrops = nc; }
      }
      if (ndrops < cdrops) {
        drops[ndrops++] = x.drops;
        cJSON_AddItemToArray(flats, flat);
      } else {
        /* Out of memory for one int: the record cannot be stamped, so it is
         * not shipped as if complete — it is counted as refused. */
        st->refused++;
        cJSON_Delete(flat);
      }
    }
    p = selfclose ? gt + 1 : endrec + cl;
  }
  /* uid collision guard — the elements are already flat, so no flatten step. */
  int flats_n = cJSON_GetArraySize(flats);
  unsigned char *dupmap = hp_collision_map(st, flats, flats_n, NULL);
  st->dup_map = dupmap;
  cJSON *flat;
  int ri = 0;
  cJSON_ArrayForEach(flat, flats) {
    /* `found`/available already counted the rest; the notice states it. */
    if (max && st->emitted >= max) { st->truncated = 1; break; }
    st->rec_idx = ri;
    hp_flat_reset();
    g_flat_drops = ri < ndrops ? drops[ri] : 0;
    /* An element that flattened to nothing (`<row/>`) is counted as an empty
     * slot there, not passed over in silence; hp_emit_record spends the detail
     * budget per record that hops (this path once deepened every record on
     * every page, then decremented the budget itself). */
    hp_emit_record(st, flat);
    ri++;
  }
  hp_flat_reset();
  free(drops);
  st->dup_map = NULL;
  st->rec_idx = 0;
  free(dupmap);
  /* The occurrence numbers hp_collision_map may have allocated share the
   * map's lifetime, and there are four of these sites — freeing in three
   * of them is the shape this tree keeps finding, so it is one call. */
  hp_collision_ord_free(st);
  cJSON_Delete(flats);
  /* A declared record element that is absent from a body which is an HTML
   * DOCUMENT is not schema drift and must not be reported as it: the remedy
   * for drift is "re-point the path", and there is no path to re-point when
   * the endpoint has stopped serving XML. This is checked BEFORE the
   * path-missing notice because an HTML page repeats <div> and <script>
   * readily, so the notice below would otherwise fire and name one of them as
   * "the most repeated element" — a true observation and the wrong diagnosis,
   * the Archive-It shape one engine over. The 15 UK parish `/feed` rows of the
   * 2026-10-25 sweep are the measured case; see hp_body_refusal. */
  if (!found && hp_body_is_html(body)) {
    hp_body_refusal(st, body);
    hp_unreadable_log(st, "an HTML page, not XML");
    st->unreadable = 1;
    st->page_records = 0;
    return st->emitted;
  }
  if (!found) {
    char xm[256];
    if (hp_xml_error_doc(body, xm, sizeof xm) == 1) {
      st->upstream_error = 1;
      st->err_code = -1;
      snprintf(st->err_msg, sizeof st->err_msg, "%s", xm);
      fprintf(stderr, "[hp:%s] HTTP 200 carrying an XML error: %s\n", s->id, xm);
      st->page_records = 0;
      return st->emitted;
    }
  }
  /* Shape notice (a), XML form: the declared record element is nowhere in a
   * body that DOES repeat some other element. A body with no repeated element
   * at all is an empty page, which is the walk ending normally, not drift. */
  if (!found && s->array_path && *s->array_path) {
    char other[96];
    if (hp_xml_record_tag(body, other, sizeof other) && strcmp(other, tag)) {
      st->sh_path_missing++;
      snprintf(st->sh_path_kind, sizeof st->sh_path_kind,
               "absent; the most repeated element is <%.48s>", other);
    }
  }
  st->page_records = found;
  return st->emitted;
}

/* ── record-jar (IANA registry) ───────────────────────────────────────────
 *
 * `Key: Value` lines; a line of exactly `%%` separates records; a line
 * beginning with whitespace CONTINUES the previous field. See hpengine.h
 * (HP_RECJAR) for why this exists rather than being forced through HP_CSV.
 *
 * Everything after the parse is the shared path: one flat cJSON object per
 * record, the same collision guard the JSON/CSV/XML paths use (with a NULL
 * flat_fn, since these objects are already flat), and hp_emit_record. So
 * title_keys/id_keys, the `+` composite, geo, dedupe and the availability
 * tally behave exactly as they do everywhere else. */
static void hp_recjar_put(cJSON *rec, const char *key, const char *val) {
  if (!*key) return;
  cJSON *ex = cJSON_GetObjectItemCaseSensitive(rec, key);
  if (ex && cJSON_IsString(ex) && ex->valuestring) {
    /* Repeated key: join, never overwrite — the later values are real content
     * (a subtag with three Description lines has three names). */
    size_t n = strlen(ex->valuestring) + 2 + strlen(val) + 1;
    char *j = malloc(n);
    if (!j) return;
    snprintf(j, n, "%s; %s", ex->valuestring, val);
    cJSON_SetValuestring(ex, j);
    free(j);
    return;
  }
  cJSON_AddStringToObject(rec, key, val);
}

/* NDJSON / JSON Lines -> one JSON array, then the HP_JSON path.
 *
 * Delegating rather than writing a second record loop is the whole point: see
 * HP_NDJSON in hpengine.h. Everything hp_run_json does — array_path, the key
 * lists, the collision guard, detail hops, caps, next_path cursors — applies
 * to an NDJSON row for free, and there is no second copy of any of it to drift.
 *
 * Each line is parsed once to decide whether it is a record, then its TEXT is
 * copied into the array. Parsing twice is deliberate: the alternative is to
 * wrap every line blind and let one malformed line take the whole array's
 * parse down with it, which would turn a feed that half-broke upstream into a
 * row that reports nothing at all. A line we cannot read is counted and
 * disclosed; the lines around it are still used. */
static int hp_run_ndjson(hp_run_state *st, const char *body) {
  const hp_source *s = st->s;
  size_t blen = strlen(body);
  /* "[" + body + "]" + one comma per line, worst case. */
  size_t cap = blen + (blen / 2) + 64;
  char *buf = malloc(cap);
  if (!buf) return st->emitted;
  size_t w = 0;
  buf[w++] = '[';
  int kept = 0;

  const char *p = body;
  while (*p) {
    const char *nl = strchr(p, '\n');
    size_t llen = nl ? (size_t)(nl - p) : strlen(p);
    /* Trim CR and trailing blanks; a trailing newline is an empty slot, not a
     * malformed record, and is not counted at all. */
    while (llen && (p[llen - 1] == '\r' || p[llen - 1] == ' ' ||
                    p[llen - 1] == '\t')) llen--;
    size_t off = 0;
    while (off < llen && (p[off] == ' ' || p[off] == '\t')) off++;

    if (off < llen) {
      size_t n = llen - off;
      char *line = malloc(n + 1);
      if (!line) { free(buf); return st->emitted; }
      memcpy(line, p + off, n);
      line[n] = 0;
      /* require_null_terminated, NOT cJSON_Parse. cJSON_Parse stops after the
       * first complete value and does not object to anything following it, so
       * `{"Path":"x"} oops` parses as an object — and copying that line's TEXT
       * into the array then makes the WHOLE array unparseable, taking every
       * good line down with the one bad one. A line with trailing content is
       * not a valid JSON line, so it is counted as unreadable and disclosed. */
      cJSON *probe = cJSON_ParseWithOpts(line, NULL, 1);
      if (!probe) {
        st->malformed++;
      } else if (!cJSON_IsObject(probe) && !cJSON_IsArray(probe)) {
        /* A bare scalar on its own line. Not a record, exactly as a bare
         * scalar inside a JSON array is not one (see `empty`). */
        st->empty++;
      } else if (w + n + 2 < cap) {
        if (kept) buf[w++] = ',';
        memcpy(buf + w, line, n);
        w += n;
        kept++;
      } else {
        /* Cannot happen with the sizing above, but a silent drop here would be
         * the exact failure this mode exists to prevent, so it is a discard
         * with a cause rather than nothing. */
        st->malformed++;
      }
      cJSON_Delete(probe);
      free(line);
    }
    if (!nl) break;
    p = nl + 1;
  }
  buf[w++] = ']';
  buf[w] = 0;

  if (st->malformed)
    fprintf(stderr, "[hp:%s] ndjson: %d line(s) were not valid JSON and were "
                    "not used (disclosed as a truncation notice)\n",
            s->id, st->malformed);
  if (!kept && !st->malformed)
    fprintf(stderr, "[hp:%s] ndjson: no record lines in body\n", s->id);

  /* An HTML page reaches hp_run_json below as `[]`, which PARSES — so the JSON
   * path's own refusal test can never see it, and the row would report an
   * honest empty. Every line of the page is counted into `malformed` on the
   * way, which is true and is not the diagnosis a reader needs. */
  if (!kept && hp_body_is_html(body)) {
    hp_body_refusal(st, body);
    hp_unreadable_log(st, "an HTML page, not NDJSON");
    st->unreadable = 1;
    free(buf);
    return st->emitted;
  }

  int out = hp_run_json(st, buf);
  free(buf);
  return out;
}

static int hp_run_recjar(hp_run_state *st, const char *body) {
  cJSON *flats = cJSON_CreateArray();
  if (!flats) return st->emitted;
  cJSON *rec = cJSON_CreateObject();
  char key[128] = {0};
  char *val = NULL; size_t vlen = 0;

  const char *p = body;
  int records = 0;
  while (1) {
    const char *nl = strchr(p, '\n');
    size_t llen = nl ? (size_t)(nl - p) : strlen(p);
    while (llen && (p[llen-1] == '\r')) llen--;

    int is_sep  = (llen == 2 && p[0] == '%' && p[1] == '%');
    int is_cont = (llen > 0 && (p[0] == ' ' || p[0] == '\t'));

    if (is_sep || !nl) {
      if (!is_sep && llen && !is_cont) {
        /* final line, no trailing newline: fall through to normal handling */
      }
    }

    if (is_cont && key[0]) {
      /* Continuation: append with a single space, per the record-jar rule. */
      const char *q = p; size_t qn = llen;
      while (qn && (*q == ' ' || *q == '\t')) { q++; qn--; }
      size_t add = 1 + qn;
      char *nv = realloc(val, vlen + add + 1);
      if (nv) { val = nv; val[vlen] = ' '; memcpy(val + vlen + 1, q, qn);
                vlen += add; val[vlen] = 0; }
    } else if (is_sep) {
      if (key[0] && val) hp_recjar_put(rec, key, val);
      key[0] = 0; free(val); val = NULL; vlen = 0;
      if (cJSON_GetArraySize(rec) > 0) { cJSON_AddItemToArray(flats, rec); records++; }
      else cJSON_Delete(rec);
      rec = cJSON_CreateObject();
      if (!rec) break;
    } else if (llen) {
      const char *colon = memchr(p, ':', llen);
      if (colon) {
        if (key[0] && val) hp_recjar_put(rec, key, val);
        free(val); val = NULL; vlen = 0;
        size_t kn = (size_t)(colon - p);
        if (kn >= sizeof key) kn = sizeof key - 1;
        memcpy(key, p, kn); key[kn] = 0;
        const char *v = colon + 1; size_t vn = llen - (size_t)(colon - p) - 1;
        while (vn && (*v == ' ' || *v == '\t')) { v++; vn--; }
        val = malloc(vn + 1);
        if (val) { memcpy(val, v, vn); val[vn] = 0; vlen = vn; }
      }
    }

    if (!nl) break;
    p = nl + 1;
  }
  /* The last record: the file ends without a trailing `%%`. */
  if (key[0] && val) hp_recjar_put(rec, key, val);
  free(val);
  if (rec) {
    if (cJSON_GetArraySize(rec) > 0) { cJSON_AddItemToArray(flats, rec); records++; }
    else cJSON_Delete(rec);
  }

  st->available += records;
  int flats_n = cJSON_GetArraySize(flats);
  unsigned char *dupmap = hp_collision_map(st, flats, flats_n, NULL);
  st->dup_map = dupmap;
  cJSON *flat; int ri = 0;
  int max = hp_record_cap(st->s);
  cJSON_ArrayForEach(flat, flats) {
    if (max && st->emitted >= max) { st->truncated = 1; break; }
    if (st->ctx->cancel && *st->ctx->cancel) { st->truncated = 1; break; }
    st->rec_idx = ri;
    hp_flat_reset();
    hp_emit_record(st, flat);
    ri++;
  }
  st->dup_map = NULL;
  st->rec_idx = 0;
  free(dupmap);
  /* The occurrence numbers hp_collision_map may have allocated share the
   * map's lifetime, and there are four of these sites — freeing in three
   * of them is the shape this tree keeps finding, so it is one call. */
  hp_collision_ord_free(st);
  cJSON_Delete(flats);
  st->page_records = records;
  return st->emitted;
}

/* ── relative reference resolution (RFC 3986 §5.2) ───────────────────────
 *
 * The engine used to PREFIX a root-relative href with `base` and store every
 * other relative href as-is. A listing that links `../profile/7007006.htm`
 * (Sangiin), `./weakness.php?id=95` (EC-CUBE) or `CVE-2026-50751.html`
 * (Yamaha) therefore stored links that resolve nowhere, and batch 25 rejected
 * six live sources as RELATIVE_LINKS for that reason alone. This is the
 * resolver every browser applies, written out: scheme-relative, root-relative,
 * query-only, fragment-only and directory-relative references, with dot
 * segments removed. `out` always receives something — on a base that cannot
 * be parsed the reference is copied verbatim, never dropped. */
static void hp_remove_dots(char *path) {
  /* In place. `path` starts at the first character of the path component. */
  char *out = path;
  const char *in = path;
  size_t w = 0;
  size_t n = strlen(in);
  char *buf = malloc(n + 2);
  if (!buf) return;
  while (*in) {
    if (!strncmp(in, "../", 3))      { in += 3; continue; }
    if (!strncmp(in, "./", 2))       { in += 2; continue; }
    if (!strncmp(in, "/./", 3))      { in += 2; continue; }
    if (!strcmp(in, "/."))           { in += 1; buf[w++] = '/'; break; }
    if (!strncmp(in, "/../", 4) || !strcmp(in, "/..")) {
      in += 3;                     /* keep the '/' that follows, if any */
      while (w > 0 && buf[w - 1] != '/') w--;   /* pop the last segment */
      if (w > 0) w--;
      if (!*in) buf[w++] = '/';
      continue;
    }
    if (!strcmp(in, ".") || !strcmp(in, "..")) break;
    /* copy one segment, including its leading '/' */
    if (*in == '/') buf[w++] = *in++;
    while (*in && *in != '/') buf[w++] = *in++;
  }
  buf[w] = 0;
  memcpy(out, buf, w + 1);
  free(buf);
}

static int hp_has_scheme(const char *ref) {
  const char *p = ref;
  if (!isalpha((unsigned char)*p)) return 0;
  while (isalnum((unsigned char)*p) || *p == '+' || *p == '-' || *p == '.') p++;
  return *p == ':';
}

static void hp_url_resolve(const char *base, const char *ref, char *out, size_t cap) {
  if (!ref) ref = "";
  if (hp_has_scheme(ref) || !base || !*base || !hp_has_scheme(base)) {
    snprintf(out, cap, "%s", ref);
    return;
  }
  /* split the base: scheme "://" authority path ["?" query] ["#" fragment] */
  const char *auth = strstr(base, "://");
  const char *path = NULL, *pend = NULL;
  size_t auth_len = 0;
  if (auth) {
    auth += 3;
    path = auth;
    while (*path && *path != '/' && *path != '?' && *path != '#') path++;
    auth_len = (size_t)(path - base);          /* scheme://authority */
  } else {
    path = strchr(base, ':') + 1;
    auth_len = (size_t)(path - base);
  }
  pend = path;
  while (*pend && *pend != '?' && *pend != '#') pend++;
  const char *qend = pend;                     /* base query, up to '#' */
  while (*qend && *qend != '#') qend++;

  if (ref[0] == '/' && ref[1] == '/') {        /* scheme-relative */
    const char *colon = strchr(base, ':');
    snprintf(out, cap, "%.*s:%s", (int)(colon - base), base, ref);
    return;
  }
  /* Precisions on the tail formats: the caller's buffer is 2048 and these
   * pieces are bounded to fit it, so a pathological 4 KB href is cut, not
   * left to snprintf's truncation, which is the same result stated up front. */
  char tmp[2048];
  if (ref[0] == '/') {                          /* root-relative */
    snprintf(tmp, sizeof tmp, "%s", ref);
    char *q = tmp; while (*q && *q != '?' && *q != '#') q++;
    char tail[1024]; snprintf(tail, sizeof tail, "%.1000s", q); *q = 0;
    hp_remove_dots(tmp);
    snprintf(out, cap, "%.*s%.1500s%.500s", (int)auth_len, base, tmp, tail);
    return;
  }
  if (ref[0] == '?') {                          /* query-only: keep the path */
    snprintf(out, cap, "%.*s%s", (int)(pend - base), base, ref);
    return;
  }
  if (ref[0] == '#') {                          /* fragment-only */
    snprintf(out, cap, "%.*s%s", (int)(qend - base), base, ref);
    return;
  }
  if (!*ref) { snprintf(out, cap, "%.*s", (int)(qend - base), base); return; }
  /* directory-relative: merge with the base path up to its last '/' */
  const char *slash = NULL;
  for (const char *p = path; p < pend; p++) if (*p == '/') slash = p;
  size_t dir_len = slash ? (size_t)(slash + 1 - path) : 0;
  const char *rq = ref; while (*rq && *rq != '?' && *rq != '#') rq++;
  if (!slash && auth)                            /* empty base path: "/" + ref */
    snprintf(tmp, sizeof tmp, "/%.*s", (int)(rq - ref), ref);
  else
    snprintf(tmp, sizeof tmp, "%.*s%.*s", (int)dir_len, path, (int)(rq - ref), ref);
  hp_remove_dots(tmp);
  snprintf(out, cap, "%.*s%.1500s%.500s", (int)auth_len, base, tmp, rq);
}

/* `<base href="...">` in the page head, if any — the document's own statement
 * of what its relative links are relative to. Case-insensitive; the first one
 * wins, as in a browser. Returns 1 and fills `out`. */
static int hp_html_base_href(const char *html, char *out, size_t cap) {
  for (const char *p = html; (p = strchr(p, '<')) != NULL; p++) {
    if (strncasecmp(p, "<base", 5) || !(isspace((unsigned char)p[5]))) continue;
    const char *gt = strchr(p, '>');
    if (!gt) return 0;
    char tag[2048];
    snprintf(tag, sizeof tag, "%.*s", (int)(gt - p + 1), p);
    if (html_attr(tag, "href", out, cap) && out[0]) return 1;
    return 0;
  }
  return 0;
}

/* Label for an anchor whose parsed text came up short.
 *
 * html_anchor_next() strips tags but glues text across line breaks and keeps
 * runs of blanks, and it has no opinion about an anchor whose only label is an
 * image. Card layouts — a `<div class="card"><a href><img …><h3>\n Title\n
 * </h3></a>` — routinely fail its `text_len < 3` test that way and were
 * dropped, record and all. Tried in order, only when the parsed text is short
 * (so an anchor that already carries text is untouched):
 *
 *   1. the anchor's full descendant text, every whitespace run collapsed to
 *      one space, trimmed;
 *   2. the first <img>'s `alt`, then its `title`;
 *
 * and only then is the anchor dropped, as before. `inner`..`end` is the markup
 * between the start tag's `>` and `</a>`. Returns the label length. */
static size_t hp_anchor_label(const char *inner, const char *end, char *out, size_t cap,
                              int *strength) {
  size_t n = 0;
  *strength = HTML_LABEL_TEXT;
  int intag = 0, pend = 0;
  for (const char *q = inner; q < end && n + 1 < cap; q++) {
    if (*q == '<') { intag = 1; continue; }
    if (*q == '>') { intag = 0; continue; }
    if (intag) continue;
    if (isspace((unsigned char)*q)) { pend = n > 0; continue; }
    if (pend) { out[n++] = ' '; pend = 0; if (n + 1 >= cap) break; }
    out[n++] = *q;
  }
  n = utf8_complete_len(out, n);   /* a cut at `cap` never splits a character */
  out[n] = 0;
  if (n >= 3) return n;
  /* No usable text: the first image's alternative text is the label the
   * page itself offers a reader who cannot see the image. */
  for (const char *im = inner; (im = strstr(im, "<img")) != NULL && im < end; im += 4) {
    if (im[4] != ' ' && im[4] != '\t' && im[4] != '\n' && im[4] != '\r' && im[4] != '/') continue;
    const char *gt = strchr(im, '>');
    if (!gt || gt > end) break;
    size_t taglen = (size_t)(gt - im) + 1;
    /* Heap, any length: an <img> tag over 1 KB (a long srcset, inline data
     * URI) used to lose its alt text and with it the record's only label. */
    char *tag = malloc(taglen + 1);
    if (!tag) break;
    memcpy(tag, im, taglen);
    tag[taglen] = 0;
    *strength = HTML_LABEL_IMG;
    if ((html_attr(tag, "alt", out, cap) && strlen(out) >= 3) ||
        (html_attr(tag, "title", out, cap) && strlen(out) >= 3)) {
      free(tag);
      size_t ol = utf8_complete_len(out, strlen(out));
      out[ol] = 0;
      return ol;
    }
    free(tag);
    break;
  }
  out[0] = 0;
  return 0;
}

/* Collapse the text (tags stripped) of markup `from`..`to` into `out`.
 * Returns the length, 0 if under three characters. */
static size_t hp_text_collapse(const char *from, const char *to, char *out, size_t cap) {
  size_t n = 0;
  int intag = 0, pend = 0;
  for (const char *q = from; q < to && n + 1 < cap; q++) {
    if (*q == '<') { intag = 1; continue; }
    if (*q == '>') { intag = 0; continue; }
    if (intag) continue;
    if (isspace((unsigned char)*q)) { pend = n > 0; continue; }
    if (pend) { out[n++] = ' '; pend = 0; if (n + 1 >= cap) break; }
    out[n++] = *q;
  }
  n = utf8_complete_len(out, n);   /* a cut at `cap` never splits a character */
  out[n] = 0;
  if (n < 3) { out[0] = 0; return 0; }
  return n;
}

/* `q` opens the tag `name` (given with its `<` or `</`): case-insensitive, and
 * the name must end there, so `<p` does not match `<pre>`, `<param>` or
 * `<picture>`. */
static int hp_tag_is(const char *q, const char *name) {
  size_t n = strlen(name);
  if (strncasecmp(q, name, n)) return 0;
  char c = q[n];
  return c == '>' || c == '/' || c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* Paragraph and division boundaries. They end a run of sibling text in either
 * direction once that run has text in it; see hp_anchor_context_label() for
 * how a boundary met BEFORE any text is used instead. `<br>` is deliberately
 * not one: on the live camera rows it is a line break inside a caption far
 * more often than between captions (`<td><a><img></a><br>宇土市長浜</td>`,
 * `<span>12.0k地点<br>桂大橋下流（右岸）</span>`). */
static int hp_block_stop(const char *q) {
  static const char *const tags[] = { "<p", "</p", "<div", "</div", NULL };
  for (int i = 0; tags[i]; i++)
    if (hp_tag_is(q, tags[i])) return 1;
  return 0;
}

/* How many VISIBLE characters (code points, counted up to `want`) markup
 * `from`..`to` holds. Tags, whitespace, a no-break space (`&nbsp;`, `&#160;`,
 * `&#xa0;`, U+00A0) and the ideographic space U+3000 are not visible. Used to
 * decide whether a run of sibling text has started — a spacer `&nbsp;` before
 * a caption is layout, and counting it as text made the scan stop at the next
 * boundary with a label of "&nbsp; &nbsp;". */
static int hp_visible_chars(const char *from, const char *to, int want) {
  int intag = 0, n = 0;
  for (const char *q = from; q < to && *q && n < want; q++) {
    if (*q == '<') { intag = 1; continue; }
    if (*q == '>') { intag = 0; continue; }
    if (intag || isspace((unsigned char)*q)) continue;
    if (*q == '&') {
      static const char *const ents[] = { "&nbsp;", "&#160;", "&#xa0;", NULL };
      int hit = 0;
      for (int i = 0; ents[i]; i++) {
        size_t el = strlen(ents[i]);
        if ((size_t)(to - q) >= el && !strncasecmp(q, ents[i], el)) { q += el - 1; hit = 1; break; }
      }
      if (hit) continue;
    }
    if ((unsigned char)q[0] == 0xC2 && to - q >= 2 && (unsigned char)q[1] == 0xA0) { q += 1; continue; }
    if ((unsigned char)q[0] == 0xE3 && to - q >= 3 && (unsigned char)q[1] == 0x80 &&
        (unsigned char)q[2] == 0x80) { q += 2; continue; }
    if (((unsigned char)*q & 0xC0) != 0x80) n++;      /* a code point starts here */
  }
  return n;
}

/* Where a run of sibling text stops: the next anchor, or the end of the list
 * item / table row / definition that holds this one. `</td>` is deliberately
 * NOT a stop — an icon in one cell and the name in the next is the commonest
 * camera-table layout. (Paragraph/division boundaries: hp_block_stop.) */
static int hp_sibling_stop(const char *q) {
  static const char *const stops[] = { "<a", "<A", "</tr", "</TR", "</li", "</LI",
    "</ul", "</ol", "</table", "</dl", "</TABLE", "</nav", NULL };
  for (int i = 0; stops[i]; i++)
    if (!strncmp(q, stops[i], strlen(stops[i]))) return 1;
  return 0;
}

/* Label for an anchor that has none of its own — no text, no <img alt>.
 *
 * Measured 2026-09-21 while authoring batch 30's Japanese camera rows: seven
 * prefectural camera indexes probe PASS with hundreds of anchors each and
 * would emit zero, because every camera link is an image or a map pin and its
 * name lives beside the anchor rather than inside it — Niigata 442 cameras,
 * Mie 141, Hiroshima 120, Iwate 74, the Coast Guard's coastal index 67. About
 * 900 cameras behind rows that were, until this, silent-nothing.
 *
 * Tried in order, only after hp_anchor_label() came up short:
 *
 *   3. the anchor's own attributes: title, aria-label, data-name, data-title;
 *   4. the text that FOLLOWS `</a>` up to the next anchor or the end of the
 *      enclosing row/item (`<a><img></a> 加茂川橋<br>`, or an icon cell
 *      followed by a name cell);
 *   5. the text that PRECEDES `<a` back to the previous anchor or the start of
 *      the enclosing row/item (`加茂川橋 <a><img></a>`).
 *
 * Paragraph and division boundaries (<p>, </p>, <div>, </div>) end either run
 * once it holds text, so a label never runs on into a neighbouring block. A
 * boundary that CLOSES the anchor's own block before any following text — the
 * `</p>` in `<p>Minutes 2026-01 <a><img></a></p><p>Minutes 2026-02 …` — means
 * the text after it belongs to the next block: step 5 is then preferred when
 * it finds text inside the anchor's own block. Without that, every item of
 * such a list was labelled with its successor's caption. Step 4 stays first
 * otherwise; preferring the preceding text outright was measured and rejected:
 * in `<td><a><img></a><br>Name</td><td>&nbsp;</td><td><a>…` the text before
 * an icon is the PREVIOUS cell's name, and nine of Kumamoto R57's twelve
 * cameras took a neighbour's. A card whose icon and title sit in sibling
 * divs (`<div class=img><a><img></a></div><div class=txt><h3>Title</h3>`)
 * finds nothing before the icon, so it keeps the title that follows.
 *
 * A neighbour's text is context, not a guarantee, so a page can still label an
 * icon with the wrong caption when its layout puts unrelated text between two
 * anchors — the record keeps its resolved URL as identity either way, and a
 * label that is merely imperfect is better than a record that does not exist.
 * `tag` is the start tag `<a …>`; `after` is just past `</a>`; `html` is the
 * page start (the backward scan must not run off it). */
static size_t hp_anchor_context_label(const char *tag, size_t taglen, const char *after,
                                      const char *html, char *out, size_t cap) {
  char tbuf[2048];
  if (taglen < sizeof tbuf) {
    memcpy(tbuf, tag, taglen); tbuf[taglen] = 0;
    static const char *const attrs[] = { "title", "aria-label", "data-name", "data-title", NULL };
    for (int i = 0; attrs[i]; i++)
      if (html_attr(tbuf, attrs[i], out, cap) && strlen(out) >= 3) return strlen(out);
  }
  /* 3b: the anchor's PARENT, when the anchor is its first child — Hokkaido's
   * river-camera pages keep the name as `data-title` on the wrapping <div>
   * and give the anchor only empty spans (25 of 50 cameras per page). Only
   * whitespace may sit between the parent's `>` and our `<a`, so a stray
   * earlier sibling is never mistaken for a parent. */
  {
    const char *b = tag;
    while (b > html && isspace((unsigned char)b[-1])) b--;
    if (b > html && b[-1] == '>') {
      const char *lt = b - 1;
      while (lt > html && *lt != '<') lt--;
      size_t plen = (size_t)(b - lt);
      if (*lt == '<' && lt[1] != '/' && lt[1] != 'a' && lt[1] != 'A' && plen < sizeof tbuf) {
        memcpy(tbuf, lt, plen); tbuf[plen] = 0;
        static const char *const pattrs[] = { "title", "aria-label", "data-name", "data-title", NULL };
        for (int i = 0; pattrs[i]; i++)
          if (html_attr(tbuf, pattrs[i], out, cap) && strlen(out) >= 3) return strlen(out);
      }
    }
  }
  /* 4: following siblings, at most 600 bytes of markup. A paragraph/division
   * boundary ends the run once it has text; one met before any text is
   * passed, and a CLOSING one is remembered (`closed_first`). */
  const char *q = after, *lim = after + 600;
  int closed_first = 0;
  for (; *q && q < lim; q++) {
    if (*q != '<') continue;
    if (hp_sibling_stop(q)) break;
    if (hp_block_stop(q)) {
      if (hp_visible_chars(after, q, 1)) break;
      if (q[1] == '/') closed_first = 1;
    }
  }
  size_t fn = hp_text_collapse(after, q, out, cap);
  if (fn && !closed_first) return fn;
  /* 5: preceding siblings — back to the previous `</a>` or a row/item open
   * tag, bounded the same way; a paragraph/division boundary ends the run
   * once it has text (one directly before the anchor is passed, so a name in
   * the div before an icon's div is still found). */
  const char *b = tag, *floor_ = tag - 600 < html ? html : tag - 600;
  while (b > floor_) {
    b--;
    if (*b != '<') continue;
    if (!strncasecmp(b, "</a", 3) || !strncasecmp(b, "<tr", 3) ||
        !strncasecmp(b, "<li", 3) || !strncasecmp(b, "<ul", 3) ||
        !strncasecmp(b, "<ol", 3) || !strncasecmp(b, "<table", 6) ||
        !strncasecmp(b, "<dl", 3) || !strncasecmp(b, "<nav", 4) ||
        (hp_block_stop(b) && hp_visible_chars(b, tag, 1))) {
      const char *gt = strchr(b, '>');
      b = gt && gt < tag ? gt + 1 : tag;
      break;
    }
  }
  /* Visibility decides PREFERENCE only, never whether the anchor survives: a
   * preceding run of nothing but `&nbsp;`/U+3000 — or a lone `）` closing the
   * sentence before the icon — does not displace following text, but when it
   * is all there is it is still the label it always was: dropping the record
   * over a poor label would discard data. */
  char pre[512];
  size_t bn = b < tag ? hp_text_collapse(b, tag, pre, sizeof pre) : 0;
  if (bn && (!fn || hp_visible_chars(b, tag, 2) >= 2)) {
    snprintf(out, cap, "%s", pre);
    return strlen(out);
  }
  /* Otherwise the following text (still in `out`) is the label. */
  if (fn) return fn;
  out[0] = 0;
  return 0;
}

/* Real anchors out of a real listing page. JS-rendered or anti-bot pages
 * simply yield nothing. */
/* HTML table mode — see `table_must` in hpengine.h. */
/* hp_source.table_follow helpers. */
static const char *hp_cell_txt(const html_row *r, int k) {
  return (k < r->ncells && r->cells[k].text) ? r->cells[k].text : "";
}
static int hp_row_same(const html_row *a, const html_row *b) {
  int n = a->ncells > b->ncells ? a->ncells : b->ncells;
  for (int k = 0; k < n; k++)
    if (strcmp(hp_cell_txt(a, k), hp_cell_txt(b, k))) return 0;
  return 1;
}
/* `a+b` against already-merged values: every part names a column whose value
 * is non-empty. */
static int hp_vals_have_required(const char *req, char **names, int width,
                                 char **vals) {
  if (!req || !*req) return 1;
  const char *p = req;
  while (*p) {
    size_t l = strcspn(p, "+");
    int found = 0;
    for (int k = 0; k < width; k++)
      if (names[k] && strlen(names[k]) == l && !strncmp(names[k], p, l)) {
        found = vals[k] && *vals[k];
        break;
      }
    if (!found) return 0;
    p += l;
    if (*p == '+') p++;
  }
  return 1;
}

typedef struct {
  char  *section;       /* the current banner block, " / "-joined */
  size_t len, cap;
  int    after_record;  /* a record was read since the block began */
  int    banner_rows, trailing;
  char **prev;          /* the last record's cells, `width` of them */
  int    prev_w, carried;
  int   *tgt;           /* table_span_left: the column each column's text joins */
  int   *fill;          /* table_fill_down: 1 for a column filled down */
  char **fillv;         /* its value in the previous record */
  int    nfilled;
  int    hdr_from;      /* the header-table rows a repeat is checked against */
} hp_follow;

static void hp_follow_banner(hp_follow *f, const html_row *r, int width) {
  if (f->after_record) {
    f->len = 0; if (f->section) f->section[0] = 0; f->after_record = 0;
    if (f->fillv) for (int k = 0; k < width; k++) { free(f->fillv[k]); f->fillv[k] = NULL; }
  }
  for (int k = 0; k < r->ncells; k++) {
    const char *t = hp_cell_txt(r, k);
    if (!*t) continue;
    size_t tl = strlen(t), need = f->len + tl + 4;
    if (need > f->cap) {
      size_t nc = f->cap ? f->cap * 2 : 256;
      while (nc < need) nc *= 2;
      char *nb = realloc(f->section, nc);
      if (!nb) return;
      f->section = nb; f->cap = nc;
    }
    if (f->len) { memcpy(f->section + f->len, " / ", 3); f->len += 3; }
    memcpy(f->section + f->len, t, tl); f->len += tl;
    f->section[f->len] = 0;
  }
  f->banner_rows++;
  f->trailing++;
}

/* One row of a followed table: 1 = a record was added to `rows`. */
static int hp_follow_row(hp_run_state *st, hp_follow *f, const html_table *hdr_tb,
                         int hdr, char **names, int width, int has_link,
                         const html_table *tb, int r, cJSON *rows) {
  const hp_source *s = st->s;
  const html_row *row = &tb->rows[r];
  int nonempty = 0, past_width = 0;
  for (int k = 0; k < row->ncells; k++)
    if (*hp_cell_txt(row, k)) { nonempty = 1; if (k >= width) past_width = 1; }
  if (!nonempty) { st->empty++; return 0; }
  for (int h = f->hdr_from; h <= hdr && h < hdr_tb->nrows; h++)
    if (hp_row_same(row, &hdr_tb->rows[h])) return 0;     /* the header again */
  /* A rowspan carries a cell down into the rows it spans (html_table_parse),
   * so a row whose every non-empty cell is the previous record's own cell
   * adds nothing: it is that record's continuation, not another record —
   * and not a banner either, even though it lacks the record's key (a
   * Magistrates' case spans several grid rows with only its first holding
   * the case number). Checked first, on the raw cells. */
  if (f->prev && f->prev_w == width && f->after_record) {
    int same = 1;
    for (int k = 0; k < width && same; k++) {
      const char *c = hp_cell_txt(row, k);
      if (*c && strcmp(c, f->prev[k] ? f->prev[k] : "")) same = 0;
    }
    if (same) { f->carried++; return 0; }
  }
  /* The row's values: each column's own text, or (table_span_left) joined
   * onto the named column its text belongs to. */
  char **vals = calloc((size_t)width, sizeof *vals);
  if (!vals) return 0;
  for (int k = 0; k < width; k++) {
    const char *c = hp_cell_txt(row, k);
    int t = f->tgt ? f->tgt[k] : k;
    if (!*c) continue;
    if (!vals[t]) { vals[t] = strdup(c); continue; }
    size_t a = strlen(vals[t]), b = strlen(c);
    char *nv = realloc(vals[t], a + b + 2);
    if (nv) { nv[a] = ' '; memcpy(nv + a + 1, c, b + 1); vals[t] = nv; }
  }
  if (tb->width < width || past_width ||
      !hp_vals_have_required(s->require_keys, names, width, vals)) {
    for (int k = 0; k < width; k++) free(vals[k]);
    free(vals);
    hp_follow_banner(f, row, width);
    return 0;
  }
  /* table_fill_down: a blank in a filled column means "as above". */
  if (f->fill && f->fillv)
    for (int k = 0; k < width; k++) {
      if (!f->fill[k]) continue;
      if (vals[k] && *vals[k]) { free(f->fillv[k]); f->fillv[k] = strdup(vals[k]); }
      else if (f->fillv[k]) { free(vals[k]); vals[k] = strdup(f->fillv[k]); f->nfilled++; }
    }
  if (!f->prev || f->prev_w != width) {
    if (f->prev) for (int k = 0; k < f->prev_w; k++) free(f->prev[k]);
    free(f->prev);
    f->prev = calloc((size_t)width, sizeof *f->prev);
    f->prev_w = f->prev ? width : 0;
  }
  for (int k = 0; k < f->prev_w; k++) { free(f->prev[k]); f->prev[k] = strdup(hp_cell_txt(row, k)); }
  cJSON *o = cJSON_CreateObject();
  const char *first_href = NULL;
  for (int k = 0; k < width; k++) {
    cJSON_AddStringToObject(o, names[k], vals[k] ? vals[k] : "");
    if (!first_href && k < row->ncells && row->cells[k].href) first_href = row->cells[k].href;
  }
  for (int k = 0; k < width; k++) free(vals[k]);
  free(vals);
  if (f->len && !cJSON_GetObjectItemCaseSensitive(o, "section"))
    cJSON_AddStringToObject(o, "section", f->section);
  if (first_href && !has_link) {
    char abs[2048];
    hp_url_resolve(s->base && *s->base ? s->base : st->url, first_href, abs, sizeof abs);
    cJSON_AddStringToObject(o, "link", abs);
  }
  cJSON_AddItemToArray(rows, o);
  f->after_record = 1;
  f->trailing = 0;
  return 1;
}

/* The chosen table again, met while walking every table of the page. */
static int hp_table_same(const html_table *a, const html_table *b) {
  if (a->nrows != b->nrows || a->width != b->width) return 0;
  for (int r = 0; r < a->nrows; r++)
    if (!hp_row_same(&a->rows[r], &b->rows[r])) return 0;
  return 1;
}

static int hp_run_table(hp_run_state *st, const char *body) {
  const hp_source *s = st->s;
  html_table tb;
  if (!html_table_parse(body, s->table_must, s->table_index, &tb)) {
    fprintf(stderr, "[hp:%s] no <table> containing \"%s\" (index %d)\n",
            s->id, s->table_must, s->table_index);
    /* No table where one was declared: a rate-limit page, a wall or a
     * maintenance page served as 200 ends here too, so the one refusal test
     * runs (as in the anchor path) and a cause that fires makes this a failed
     * fetch, not `records=0 rc=0`. A quiet page with no table stays an honest
     * empty. */
    hp_body_refusal(st, body);
    if (st->unreadable_ratelimit || st->unreadable_botwall ||
        st->unreadable_maintenance || st->unreadable_ipblock) {
      hp_unreadable_log(st, "a page with no table where one was declared");
      st->unreadable = 1;
    }
    return 0;
  }
  /* A table cut at the parser's memory bound is said so (shape notice (g)). */
  st->sh_table_capped |= (tb.capped_rows ? 1 : 0) | (tb.capped_width ? 2 : 0);
  int hdr = s->table_skip_rows > 0 ? s->table_skip_rows : 0;
  int grid = s->table_follow || s->table_span_left ||
             (s->table_fill_down && *s->table_fill_down) ||
             (s->table_header_must && *s->table_header_must);
  if (grid && s->table_header_must && *s->table_header_must) {
    /* hp_source.table_header_must: the first row with a cell holding it. */
    hdr = -1;
    for (int r = 0; r < tb.nrows && hdr < 0; r++)
      for (int k = 0; k < tb.rows[r].ncells; k++)
        if (strstr(hp_cell_txt(&tb.rows[r], k), s->table_header_must)) { hdr = r; break; }
    if (hdr < 0) {
      fprintf(stderr, "[hp:%s] no row containing \"%s\" in the chosen table\n",
              s->id, s->table_header_must);
      hdr = tb.nrows;                       /* no header: no records */
    }
  }
  cJSON *rows = cJSON_CreateArray();
  if (!rows || hdr >= tb.nrows) { html_table_free(&tb); return hp_emit_rows(st, rows); }
  /* Column names: the header row's text; "" -> colN; a repeat gets _2, _3. */
  char **names = calloc((size_t)tb.width + 1, sizeof *names);
  int has_link = 0;
  for (int k = 0; names && k < tb.width; k++) {
    const char *h = tb.rows[hdr].cells[k].text;
    char nb[300];
    if (h && *h) snprintf(nb, sizeof nb, "%.250s", h); else snprintf(nb, sizeof nb, "col%d", k);
    int dup = 1;                           /* against the RAW header texts */
    for (int j = 0; j < k; j++) {
      const char *hj = tb.rows[hdr].cells[j].text;
      char rj[300];
      if (hj && *hj) snprintf(rj, sizeof rj, "%.250s", hj); else snprintf(rj, sizeof rj, "col%d", j);
      if (!strcmp(rj, nb)) dup++;
    }
    if (dup > 1) { char d[320]; snprintf(d, sizeof d, "%s_%d", nb, dup); names[k] = strdup(d); }
    else names[k] = strdup(nb);
    if (names[k] && !strcmp(names[k], "link")) has_link = 1;
  }
  if (names && grid) {
    /* hp_source.table_follow: this table's rows, then every later table's. */
    /* Every table in page order: those BEFORE the chosen one are banner text
     * only (the first courtroom's heading precedes the column header), the
     * chosen one is read past its header, later ones row by row. */
    hp_follow f = {0};
    int nrec = 0, ntab = 0, passed = 0;
    f.hdr_from = (s->table_header_must && *s->table_header_must) ? hdr : 0;
    if (s->table_span_left) {
      f.tgt = calloc((size_t)tb.width, sizeof *f.tgt);
      for (int k = 0, last = -1; f.tgt && k < tb.width; k++) {
        if (*hp_cell_txt(&tb.rows[hdr], k)) last = k;
        f.tgt[k] = last >= 0 ? last : k;
      }
    }
    if (s->table_fill_down && *s->table_fill_down) {
      f.fill = calloc((size_t)tb.width, sizeof *f.fill);
      f.fillv = calloc((size_t)tb.width, sizeof *f.fillv);
      const char *p = s->table_fill_down;
      while (f.fill && f.fillv && *p) {
        size_t l = strcspn(p, "+");
        for (int k = 0; k < tb.width; k++)
          if (names[k] && strlen(names[k]) == l && !strncmp(names[k], p, l)) f.fill[k] = 1;
        p += l;
        if (*p == '+') p++;
      }
    }
    /* A table that opens inside the last table read is NESTED: its text is
     * already in that table's cell (html_table_parse folds it in), and read
     * again it would be rows of its own — a report grid's cells are tables. */
    size_t *t_open = NULL, *t_end = NULL;
    size_t nspan = html_table_spans(body, &t_open, &t_end), skip_until = 0;
    int nnested = 0;
    for (int i = 0;; i++) {
      html_table t2;
      if ((size_t)i < nspan && t_open[i] < skip_until) { nnested++; continue; }
      if (!html_table_parse(body, NULL, i, &t2)) break;
      if ((size_t)i < nspan) skip_until = t_end[i];
      if (!passed) {
        if (hp_table_same(&t2, &tb)) {
          passed = 1;
          for (int r = 0; r < hdr && r < tb.nrows; r++) {   /* above the header */
            int ne = 0;
            for (int k = 0; k < tb.rows[r].ncells; k++) if (*hp_cell_txt(&tb.rows[r], k)) ne = 1;
            if (ne) hp_follow_banner(&f, &tb.rows[r], tb.width);
          }
          for (int r = hdr + 1; r < tb.nrows; r++)
            nrec += hp_follow_row(st, &f, &tb, hdr, names, tb.width, has_link, &tb, r, rows);
        } else if (s->table_follow) {
          for (int r = 0; r < t2.nrows; r++) {
            int ne = 0;
            for (int k = 0; k < t2.rows[r].ncells; k++) if (*hp_cell_txt(&t2.rows[r], k)) ne = 1;
            if (ne) hp_follow_banner(&f, &t2.rows[r], tb.width);
          }
        }
        html_table_free(&t2);
        continue;
      }
      if (!s->table_follow) { html_table_free(&t2); break; }   /* this table only */
      ntab++;
      st->sh_table_capped |= (t2.capped_rows ? 1 : 0) | (t2.capped_width ? 2 : 0);
      for (int r = 0; r < t2.nrows; r++)
        nrec += hp_follow_row(st, &f, &tb, hdr, names, tb.width, has_link, &t2, r, rows);
      html_table_free(&t2);
    }
    fprintf(stderr, "[hp:%s] table_follow: %d record(s) over %d later table(s); "
            "%d banner row(s) carried as `section`; %d trailing row(s) after the "
            "last record not stored; %d rowspan continuation row(s); %d cell(s) "
            "filled down; %d nested table(s) read as part of their cell\n",
            s->id, nrec, ntab, f.banner_rows, f.trailing, f.carried, f.nfilled, nnested);
    free(t_open);
    free(t_end);
    free(f.tgt);
    free(f.fill);
    if (f.fillv) for (int k = 0; k < tb.width; k++) free(f.fillv[k]);
    free(f.fillv);
    free(f.section);
    for (int k = 0; k < f.prev_w; k++) free(f.prev[k]);
    free(f.prev);
    for (int k = 0; k < tb.width; k++) free(names[k]);
    free(names);
    html_table_free(&tb);
    return hp_emit_rows(st, rows);
  }
  for (int r = hdr + 1; names && r < tb.nrows; r++) {
    html_row *row = &tb.rows[r];
    int nonempty = 0, same_as_header = 1;
    for (int k = 0; k < row->ncells; k++) {
      if (row->cells[k].text && *row->cells[k].text) nonempty = 1;
      if (strcmp(row->cells[k].text ? row->cells[k].text : "",
                 tb.rows[hdr].cells[k].text ? tb.rows[hdr].cells[k].text : "")) same_as_header = 0;
    }
    if (!nonempty) { st->empty++; continue; }
    if (same_as_header) continue;                 /* a header repeated mid-table */
    cJSON *o = cJSON_CreateObject();
    const char *first_href = NULL;
    for (int k = 0; k < row->ncells; k++) {
      cJSON_AddStringToObject(o, names[k], row->cells[k].text ? row->cells[k].text : "");
      if (!first_href && row->cells[k].href) first_href = row->cells[k].href;
    }
    if (first_href && !has_link) {
      char abs[2048];
      hp_url_resolve(s->base && *s->base ? s->base : st->url, first_href, abs, sizeof abs);
      cJSON_AddStringToObject(o, "link", abs);
    }
    cJSON_AddItemToArray(rows, o);
  }
  for (int k = 0; names && k < tb.width; k++) free(names[k]);
  free(names);
  html_table_free(&tb);
  return hp_emit_rows(st, rows);
}

/* Next `<img …>` start tag at/after `from`; NULL when there is none. `*end`
 * is set just past its `>`. */
static const char *hp_img_next(const char *from, const char **end) {
  for (const char *p = from; (p = strchr(p, '<')) != NULL; p++) {
    if (strncasecmp(p, "<img", 4) || (p[4] != ' ' && p[4] != '\t' && p[4] != '\n' &&
                                      p[4] != '\r' && p[4] != '/')) continue;
    const char *gt = strchr(p, '>');
    if (!gt) return NULL;
    *end = gt + 1;
    return p;
  }
  return NULL;
}

/* The image's source as the page wrote it: `src`, else the lazy-loading
 * spellings. 1 when one was found. */
static int hp_img_src(const char *tag, size_t taglen, char *out, size_t cap) {
  char tbuf[4096];
  if (taglen >= sizeof tbuf) return 0;
  memcpy(tbuf, tag, taglen); tbuf[taglen] = 0;
  static const char *const attrs[] = { "src", "data-src", "data-original", "data-lazy-src", NULL };
  for (int i = 0; attrs[i]; i++)
    if (html_attr(tbuf, attrs[i], out, cap) && *out && strncmp(out, "data:", 5)) return 1;
  out[0] = 0;
  return 0;
}

/* HP_HTML with `img_must`: one record per matching `<img>`. See hpengine.h.
 * Returns the number of records this page produced. */
static int hp_html_emit_imgs(hp_run_state *st, const char *html, const char *base_url,
                             int max) {
  const hp_source *s = st->s;
  int page_hits = 0;
  const char *end = NULL;
  for (const char *tag = hp_img_next(html, &end); tag; tag = hp_img_next(end, &end)) {
    char src[1024], link[2048];
    if (!hp_img_src(tag, (size_t)(end - tag), src, sizeof src)) continue;
    if (!strncmp(src, "http", 4)) snprintf(link, sizeof link, "%s", src);
    else hp_url_resolve(base_url, src, link, sizeof link);
    if (!strstr(src, s->img_must) && !strstr(link, s->img_must)) continue;

    char tbuf[4096], alt[512] = "", tattr[512] = "";
    size_t tl = (size_t)(end - tag);
    memcpy(tbuf, tag, tl); tbuf[tl] = 0;             /* hp_img_src bounded tl */
    html_attr(tbuf, "alt", alt, sizeof alt);
    html_attr(tbuf, "title", tattr, sizeof tattr);

    /* The page's own text up to the next matching image: the camera's name
     * sits there on every page of this shape. The window is the page's, not a
     * record's field, so it is bounded and says so when the bound bites. */
    const char *stop = NULL, *e2 = NULL;
    for (const char *nx = hp_img_next(end, &e2); nx; nx = hp_img_next(e2, &e2)) {
      char s2[1024], l2[2048];
      if (!hp_img_src(nx, (size_t)(e2 - nx), s2, sizeof s2)) continue;
      if (!strncmp(s2, "http", 4)) snprintf(l2, sizeof l2, "%s", s2);
      else hp_url_resolve(base_url, s2, l2, sizeof l2);
      if (strstr(s2, s->img_must) || strstr(l2, s->img_must)) { stop = nx; break; }
    }
    size_t win = stop ? (size_t)(stop - end) : strlen(end);
    int ctx_cut = 0;
    enum { HP_IMG_CTX_RAW = 8192 };                   /* exhaustive-ok: borrowed page text, stamped context_truncated */
    if (win > HP_IMG_CTX_RAW) { win = HP_IMG_CTX_RAW; ctx_cut = 1; }
    char *raw = malloc(win + 1), *ctx = NULL;
    if (raw) {
      memcpy(raw, end, win); raw[win] = 0;
      /* a cut may land inside a tag or a multi-byte character: drop the tail
       * back to the last complete tag boundary */
      if (ctx_cut) { char *lt = strrchr(raw, '<'); if (lt) *lt = 0; }
      /* scripts and styles are not text the page shows */
      for (char *sc = raw; (sc = strstr(sc, "<script")) != NULL; ) {
        char *se = strstr(sc, "</script>");
        if (!se) { *sc = 0; break; }
        memmove(sc, se + 9, strlen(se + 9) + 1);
      }
      ctx = html_strip(raw);
      free(raw);
    }

    const char *base = strrchr(link, '/');
    char fname[512];
    /* A file name longer than the slot is cut on purpose; the precision says
     * so to -Wformat-truncation. It is the label of last resort and, with
     * img_id_basename, the key: real camera file names are a few dozen bytes. */
    snprintf(fname, sizeof fname, "%.*s", (int)sizeof fname - 1, base ? base + 1 : link);
    fname[strcspn(fname, "?#")] = 0;

    const char *title = strlen(alt) >= 3 ? alt : strlen(tattr) >= 3 ? tattr
                      : (ctx && strlen(ctx) >= 3) ? ctx : fname;
    const char *id = (s->img_id_basename && *fname) ? fname : link;

    if (s->filter_query && st->vars->raw && !hp_icontains(title, st->vars->raw) &&
        !(ctx && hp_icontains(ctx, st->vars->raw)) && !hp_icontains(link, st->vars->raw)) {
      free(ctx);
      continue;
    }
    st->available++;
    if (!html_seen_add(&st->hseen, id)) { st->duplicate++; free(ctx); continue; }
    if (max && st->emitted >= max) { st->truncated = 1; free(ctx); continue; }
    page_hits++;
    cJSON *flat = cJSON_CreateObject();
    /* the title is a label, bounded like an anchor's; the whole text is `context` */
    char tshort[512];
    snprintf(tshort, sizeof tshort, "%s", title);
    if (strlen(title) >= sizeof tshort) {             /* cut: do not end inside a UTF-8 character */
      size_t n = strlen(tshort);
      while (n > 0 && ((unsigned char)tshort[n - 1] & 0xC0) == 0x80) n--;
      if (n > 0 && (unsigned char)tshort[n - 1] >= 0xC0) n--;
      tshort[n] = 0;
    }
    cJSON_AddStringToObject(flat, "title", tshort);
    cJSON_AddStringToObject(flat, "url", link);
    cJSON_AddStringToObject(flat, "id", id);
    cJSON_AddStringToObject(flat, "image_url", link);
    cJSON_AddStringToObject(flat, "image_file", fname);
    if (*alt)   cJSON_AddStringToObject(flat, "alt", alt);
    if (*tattr) cJSON_AddStringToObject(flat, "title_attr", tattr);
    if (ctx && *ctx) cJSON_AddStringToObject(flat, "context", ctx);
    if (ctx_cut) cJSON_AddTrueToObject(flat, "context_truncated");
    hp_flat_reset();
    hp_emit_record(st, flat);
    cJSON_Delete(flat);
    free(ctx);
  }
  return page_hits;
}

static int hp_run_html(hp_run_state *st, const char *html) {
  if (st->s->table_must && *st->s->table_must) return hp_run_table(st, html);
  const hp_source *s = st->s;
  int max = hp_record_cap(s);
  /* What a relative href is relative to: the row's override, else the page's
   * own <base href>, else the URL this page was fetched from — which is the
   * per-page URL, so page 2 of a walk resolves against page 2. (The http layer
   * does not expose the post-redirect URL; a listing that redirects across
   * directories can declare `base` to say where it really lives.) */
  char base_url[2048];
  if (s->base && s->base[0]) snprintf(base_url, sizeof base_url, "%s", s->base);
  else if (!hp_html_base_href(html, base_url, sizeof base_url))
    snprintf(base_url, sizeof base_url, "%s", st->url ? st->url : "");
  /* Scanning and dedupe come from lib/htmlparse (html_anchor_next /
   * html_seen_*) — the SAME code jo_emit_anchors() uses in the registry
   * sweeps. This function is now only the engine's policy: which anchors to
   * accept, and emitting them through the engine's record path so they carry
   * the endpoint / page / truncation provenance every hp row carries. */
  html_anchor a;
  const char *p = html;
  int page_hits = 0;
  /* A page whose records are its images (hp_source.img_must): no anchor is
   * read, and the loops below see an empty page. */
  if (s->img_must && *s->img_must) {
    page_hits = hp_html_emit_imgs(st, html, base_url, max);
    p = html + strlen(html);
  }
  /* The whole page is scanned before anything is emitted, so each link is
   * emitted once with the STRONGEST label any of its anchors carried — see
   * html_label_offer() in lib/htmlparse.h. It used to emit at the first
   * anchor, and an icon's borrowed caption beat the headline after it. */
  html_label_set labels = {0};
  /* Heap, sized per anchor: html_anchor_next() no longer skips an href over
   * 800 bytes (it did, in silence), so a fixed href[820] would now cut one. */
  char *href = NULL, *link = NULL, *full = NULL;
  while ((p = html_anchor_next(p, &a)) != NULL) {
    free(href); free(link); free(full);
    full = NULL;
    href = malloc(a.href_len + 1);
    size_t link_cap = a.href_len + strlen(base_url) + 16;
    if (link_cap < 2048) link_cap = 2048;
    link = malloc(link_cap);
    if (!href || !link) { st->sh_unlabelled++; continue; }
    memcpy(href, a.href, a.href_len);
    href[a.href_len] = 0;
    /* A label longer than html_anchor's buffer: the engine reads the whole
     * anchor text instead of storing a cut one (text_truncated). */
    if (a.text_truncated) {
      const char *in0 = strchr(a.href + a.href_len, '>');
      if (in0 && in0 < p - 4) {
        size_t fc = (size_t)(p - 4 - in0) + 1;
        full = malloc(fc);
        if (full && hp_text_collapse(in0 + 1, p - 4, full, fc) == 0) { free(full); full = NULL; }
      }
    }
    const char *label = full ? full : a.text;
    /* `href_must` is tested against the raw href AND the resolved link. It used
     * to see the raw href only, so a pattern written as the absolute URL a
     * reader sees ("https://www.caa.go.jp/notice/…") never matched a page that
     * links relatively ("/notice/…"): the row fetched a live index and emitted
     * nothing, run green. Seven batch-28 rows were in that state (fixed per row
     * 2026-09-15; this stops the next one). Resolving first is cheap and the
     * same resolution the record's uid uses below. */
    if (!strncmp(href, "http", 4)) snprintf(link, link_cap, "%s", href);
    else hp_url_resolve(base_url, href, link, link_cap);
    if (s->href_must && !strstr(href, s->href_must) && !strstr(link, s->href_must))
      continue;
    int strength = HTML_LABEL_TEXT;
    if (a.text_len < 3) {
      /* `p` is the resume point, just past `</a>`; the start tag's `>` is the
       * first one after the href value (the parser located `</a>` the same
       * way). See hp_anchor_label(). */
      const char *inner = strchr(a.href + a.href_len, '>');
      if (!inner || inner >= p - 4) { st->sh_unlabelled++; continue; }
      a.text_len = hp_anchor_label(inner + 1, p - 4, a.text, sizeof a.text, &strength);
      if (a.text_len < 3) {
        /* Nothing inside the anchor names it. Its own attributes, then the
         * text beside it. See hp_anchor_context_label(). The start tag begins
         * at the `<` before the href — walk back to it. */
        const char *tag = a.href;
        while (tag > html && *tag != '<') tag--;
        a.text_len = hp_anchor_context_label(tag, (size_t)(inner + 1 - tag), p,
                                             html, a.text, sizeof a.text);
        strength = HTML_LABEL_CONTEXT;
      }
      if (a.text_len < 3) { st->sh_unlabelled++; continue; }
    }
    /* Visible text that IS a URL does not name the record: CONSOB's search
     * prints each hit's own (truncated) link above its title, and the row
     * stored "https://www.consob.it/…port...COM_TOYOTA TSUSHO METALS LTD"
     * (2026-12-06, hptest 10f). The anchor's own title attribute, when it has
     * one, is the label the page gives it. */
    if (!strncasecmp(a.text, "http://", 7) || !strncasecmp(a.text, "https://", 8)) {
      const char *tag = a.href;
      while (tag > html && *tag != '<') tag--;
      const char *gt = strchr(a.href + a.href_len, '>');
      char t[sizeof a.text], ta[2048];
      size_t tl = gt ? (size_t)(gt - tag) + 1 : 0;
      if (tl > 0 && tl < sizeof ta) {
        memcpy(ta, tag, tl); ta[tl] = 0;
        if (html_attr(ta, "title", t, sizeof t) && strlen(t) >= 3) {
          snprintf(a.text, sizeof a.text, "%s", t);
          a.text_len = strlen(a.text);
          free(full); full = NULL;
        }
      }
    }
    label = full ? full : a.text;
    if (s->filter_query && st->vars->raw &&
        !hp_icontains(label, st->vars->raw) && !hp_icontains(href, st->vars->raw))
      continue;
    st->available++;

    /* `link` was resolved above, before the href_must test. */

    /* The same href twice on one page is one record, not a discard. Listings
     * routinely link each item from both an icon and its title, which made
     * ECMA's standards index report "emitted 295 of 590" and ITLOS "36 of 72" —
     * a perfect 50% shortfall that was really a perfect 2x duplication.
     * Dedupe on the RESOLVED link, not the raw href: the uid below is the
     * resolved link, and a page that links one item as both
     * "/x-roudoukyoku/home.html" and "https://jsite.mhlw.go.jp/x-roudoukyoku/home.html"
     * (all 47 MHLW prefectural labour-bureau homepages do) passed a raw-href
     * dedupe and then collided at the sink — 2-19 records per bureau reported
     * as UID-COLLISION that were really one record linked in two spellings. */
    /* A link emitted on an EARLIER page of the walk is a duplicate as before.
     * One seen earlier on THIS page is the same record, and its label is
     * upgraded if this anchor's is stronger. */
    if (html_seen_has(&st->hseen, link)) { st->duplicate++; continue; }
    int r = html_label_offer(&labels, link, label, strength);
    if (r == 0) { st->duplicate++; continue; }
    if (r < 0) {
      /* Out of memory for the label set: the anchor is still a record, so it
       * is emitted now with the label it has — the old first-anchor rule —
       * rather than lost. */
      if (!html_seen_add(&st->hseen, link)) { st->duplicate++; continue; }
      if (max && st->emitted >= max) { st->truncated = 1; continue; }
      page_hits++;
      cJSON *flat = cJSON_CreateObject();
      cJSON_AddStringToObject(flat, "title", label);
      cJSON_AddStringToObject(flat, "url", link);
      cJSON_AddStringToObject(flat, "id", link);
      hp_flat_reset();
      hp_emit_record(st, flat);
      cJSON_Delete(flat);
    }
  }
  free(href); free(link); free(full);
  for (int i = 0; i < labels.n; i++) {
    if (max && st->emitted >= max) { st->truncated = 1; break; }
    if (!html_seen_add(&st->hseen, labels.v[i].key)) { st->duplicate++; continue; }
    page_hits++;
    cJSON *flat = cJSON_CreateObject();
    cJSON_AddStringToObject(flat, "title", labels.v[i].label);
    cJSON_AddStringToObject(flat, "url", labels.v[i].key);
    cJSON_AddStringToObject(flat, "id", labels.v[i].key);
    /* What the link's OTHER anchors called it — a logo's alt behind a "ホーム"
     * link, an image caption beside a headline. Flattened the way hp_flatten
     * flattens an array, so a consumer reads it like any other record. */
    for (int j = 0; j < labels.v[i].nothers; j++) {
      char ok_[32];
      snprintf(ok_, sizeof ok_, "other_labels.%d", j);
      cJSON_AddStringToObject(flat, ok_, labels.v[i].others[j]);
    }
    hp_flat_reset();
    /* Deepens like every other mode (detail_key = "url" / "id" / "title"); it
     * used to pass deepen=0 and stamp each anchor pending forever. */
    hp_emit_record(st, flat);
    cJSON_Delete(flat);
  }
  html_label_free(&labels);
  if (max && st->emitted >= max) st->truncated = 1;
  /* An HTML row's body IS a page, so hp_body_is_html cannot discriminate here
   * and only the refusal's own WORDS can. A listing that matched no anchor is
   * ordinarily an honest empty (or the `anchors-unlabelled` case below it), so
   * `unreadable` is set only when a cause actually fired — a wall or a rate
   * limiter is named, and a quiet listing stays silent. */
  if (page_hits == 0) {
    hp_body_refusal(st, html);
    if (st->unreadable_ratelimit || st->unreadable_botwall ||
        st->unreadable_maintenance) {
      hp_unreadable_log(st, "a listing that matched no anchor");
      st->unreadable = 1;
    }
  }
  /* Same stop signal the JSON path publishes: without it the page walk read
   * page 1 and silently dropped every later page (EU_EUIPO_TRADEMARKS and
   * CA_CIPO_TRADEMARKS both declare page_param with mode = HP_HTML), and
   * `truncated` stayed 0 so not even a notice was emitted. */
  st->page_records = page_hits;
  return st->emitted;
}

/* ── the one run() every row shares ──────────────────────────────────────── */

/* The spec table is appended by constructors and read by every run and by
 * registry_is_entity_pivot(), which the OSINT dispatcher asks about all
 * 18,883 registered sources per catalogue build. A linear scan there is
 * 18,883 x 17,000 strcmp per search; so the table is sorted once, lazily, on
 * the first lookup after the last registration, and searched by bsearch. */
static int g_specs_sorted = 0;
static pthread_mutex_t g_specs_mu = PTHREAD_MUTEX_INITIALIZER;
static int hp_spec_cmp(const void *a, const void *b) {
  const hp_source *const *x = a, *const *y = b;
  return strcmp((*x)->id, (*y)->id);
}
static int hp_spec_key_cmp(const void *k, const void *e) {
  const hp_source *const *y = e;
  return strcmp((const char *)k, (*y)->id);
}
static const hp_source *hp_lookup(const char *id) {
  if (!id || g_nspecs == 0) return NULL;
  pthread_mutex_lock(&g_specs_mu);
  if (!g_specs_sorted) {
    qsort((void *)g_specs, (size_t)g_nspecs, sizeof *g_specs, hp_spec_cmp);
    g_specs_sorted = 1;
  }
  pthread_mutex_unlock(&g_specs_mu);
  const hp_source **hit = bsearch(id, g_specs, (size_t)g_nspecs, sizeof *g_specs,
                                  hp_spec_key_cmp);
  return hit ? *hit : NULL;
}

const hp_source *hp_source_get(const char *id) { return hp_lookup(id); }

const hp_source *hp_spec_get(const char *id) { return hp_lookup(id); }


/* ── schema drift, disclosed as data ─────────────────────────────────────
 *
 * Every counter below was accumulated during the walk; this turns each one
 * that is non-zero into ONE `collector-shape-notice` record for the run. A
 * counter that stayed at zero produces nothing — a notice is never invented
 * for a condition that did not occur — and the records the walk found have
 * already been emitted; a notice is in addition to them, never instead.
 * Keyed per (source, condition, day) by jo_shape_notice(), so a scheduled
 * row hitting the same drift every tick keeps one disclosure per day. */
static void hp_shape_notices(hp_run_state *st, intel_sink *sink,
                             const hp_vars *v, int emitted, int page_max) {
  const hp_source *s = st->s;
  const char *q = v->raw ? v->raw : "";
  static const char *TAGS = "[\"osint-search\",\"shape-notice\"]";
  char title[512];
  cJSON *p;

  if (st->sh_path_missing) {                                   /* (a) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "declared_array_path", s->array_path ? s->array_path : "");
    cJSON_AddStringToObject(p, "resolved_to", st->sh_path_kind);
    cJSON_AddNumberToObject(p, "pages_affected", st->sh_path_missing);
    cJSON_AddNumberToObject(p, "pages_read", st->page);
    cJSON_AddNumberToObject(p, "records_emitted", emitted);
    /* The body came from ANOTHER HOST: nine OpenGov-hosted CKAN portals
     * redirected every API call to the vendor's status page, which answers a
     * JSON client with well-formed JSON ("Major System Outage") of its own
     * shape (2026-12-02, 745 rows). That is not a changed envelope, and
     * "re-point array_path" sends the reader after a move that never
     * happened. */
    if (st->sh_redirect_host[0]) {
      cJSON_AddStringToObject(p, "redirected_to_host", st->sh_redirect_host);
      cJSON_AddStringToObject(p, "remedy",
        "the request was REDIRECTED to another host and that host's document "
        "is what was read: open the row's URL and read where it lands. A "
        "status or maintenance page means wait and re-read; do not re-point "
        "array_path on this reading");
    } else
    cJSON_AddStringToObject(p, "remedy",
      "the upstream's envelope changed: re-point array_path in the manifest "
      "(tools/diagnose_emit_keys.py), or the row is not a record source");
    snprintf(title, sizeof title,
             "%s: declared array_path \"%s\" resolved to %s on %d of %d page(s)%s%s; "
             "%d record(s) emitted",
             s->id, s->array_path ? s->array_path : "", st->sh_path_kind,
             st->sh_path_missing, st->page,
             st->sh_redirect_host[0] ? " — the request was redirected to " : "",
             st->sh_redirect_host, emitted);
    jo_shape_notice(sink, s->id, "array-path-missing", title, p, TAGS);
  }

  /* (a-bis) ANCHORS MATCHED THE ROW'S href_must AND EVERY ONE WAS DROPPED
   * FOR WANT OF A LABEL. The three-character minimum above is deliberate and
   * must stay: it is what keeps pagination digits and "»" out of the records
   * of every HTML row in the tree. But a page whose links are ALL labelled
   * that way is then read as a page with no records at all, and said nothing
   * — `rc=0 records=0 stored=0`, the invisible nothing rule 1 is about.
   *
   * Measured 2026-10-25 on the US NRC's event-notification year pages
   * (NRC_EVENT_REPORTS_2025/2026): the listing is a CALENDAR, 205 and 245 real
   * <a href> anchors whose visible text is the day of the month — "23", "22",
   * "1" — so every anchor matched href_must and every one was one or two
   * characters. 130,950 and 136,942 bytes fetched, nothing stored, nothing
   * disclosed. The JSON path has had `label-keys-unmatched` for exactly this
   * shape; the HTML path never got it, which is this file's own "look for the
   * other copies" lesson in the fourth record path. */
  if (st->sh_unlabelled && !emitted) {
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "href_must", s->href_must ? s->href_must : "");
    cJSON_AddNumberToObject(p, "anchors_matched_href_must", st->sh_unlabelled);
    cJSON_AddNumberToObject(p, "anchors_with_a_usable_label", 0);
    cJSON_AddNumberToObject(p, "pages_read", st->page);
    cJSON_AddStringToObject(p, "remedy",
      "the links are there and the row's href_must matches them, but none "
      "carries a label of 3+ characters (a calendar of day numbers does "
      "this), so the engine has nothing to title a record with. Either the "
      "page's own listing is not the record source — read the linked pages "
      "instead — or the row wants a shape that titles a record from its URL. "
      "Do NOT lower the 3-character minimum: it is what keeps pagination "
      "digits out of every other HTML row");
    snprintf(title, sizeof title,
             "%s: %d anchor(s) matched href_must \"%s\" on %d page(s) and none "
             "carried a label of 3+ characters, so nothing was emitted",
             s->id, st->sh_unlabelled, s->href_must ? s->href_must : "",
             st->page);
    jo_shape_notice(sink, s->id, "anchors-unlabelled", title, p, TAGS);
  }

  if (st->sh_fb_pages) {                                       /* (b) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "declared_array_path", "");
    cJSON_AddStringToObject(p, "mined_array_path", st->sh_fb.best_path);
    cJSON_AddNumberToObject(p, "mined_array_size", st->sh_fb.best_n);
    cJSON_AddNumberToObject(p, "candidate_arrays", st->sh_fb.cands);
    cJSON_AddStringToObject(p, "runner_up_path", st->sh_fb.alt_path);
    cJSON_AddNumberToObject(p, "runner_up_size", st->sh_fb.alt_n);
    cJSON_AddNumberToObject(p, "pages_affected", st->sh_fb_pages);
    cJSON_AddNumberToObject(p, "pages_read", st->page);
    cJSON_AddNumberToObject(p, "records_emitted", emitted);
    cJSON_AddStringToObject(p, "remedy",
      "declare array_path on this row so the record array is chosen by name, "
      "not by size — an upstream that grows another array will flip this guess");
    snprintf(title, sizeof title,
             "%s: no array_path declared; mined \"%s\" (%d records) out of %d "
             "candidate arrays, runner-up \"%s\" (%d), on %d of %d page(s)",
             s->id, st->sh_fb.best_path, st->sh_fb.best_n, st->sh_fb.cands,
             st->sh_fb.alt_path, st->sh_fb.alt_n, st->sh_fb_pages, st->page);
    jo_shape_notice(sink, s->id, "densest-array-fallback", title, p, TAGS);
  }

  if (st->sh_title_pages) {                                    /* (c) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "declared_title_keys", s->title_keys);
    cJSON_AddNumberToObject(p, "records_seen", st->sh_title_n);
    cJSON_AddNumberToObject(p, "records_matched", 0);
    cJSON_AddNumberToObject(p, "pages_affected", st->sh_title_pages);
    cJSON_AddNumberToObject(p, "pages_read", st->page);
    cJSON_AddNumberToObject(p, "records_emitted", emitted);
    cJSON_AddStringToObject(p, "remedy",
      "the records no longer carry this field: re-point title_keys in the "
      "manifest (tools/diagnose_emit_keys.py); until then records are titled "
      "from the fallback list or their first scalar");
    snprintf(title, sizeof title,
             "%s: title_keys \"%s\" matched 0 of %d record(s) on %d of %d page(s)",
             s->id, s->title_keys, st->sh_title_n, st->sh_title_pages, st->page);
    jo_shape_notice(sink, s->id, "title-keys-unmatched", title, p, TAGS);
  }

  if (st->sh_id_pages) {                                       /* (c) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "declared_id_keys", s->id_keys);
    cJSON_AddNumberToObject(p, "records_seen", st->sh_id_n);
    cJSON_AddNumberToObject(p, "records_matched", 0);
    cJSON_AddNumberToObject(p, "pages_affected", st->sh_id_pages);
    cJSON_AddNumberToObject(p, "pages_read", st->page);
    cJSON_AddNumberToObject(p, "records_emitted", emitted);
    cJSON_AddStringToObject(p, "remedy",
      "the records no longer carry this field: re-point id_keys in the "
      "manifest; until then records are keyed on the fallback list or their "
      "title, which is a different uid from the one they had");
    snprintf(title, sizeof title,
             "%s: id_keys \"%s\" matched 0 of %d record(s) on %d of %d page(s)",
             s->id, s->id_keys, st->sh_id_n, st->sh_id_pages, st->page);
    jo_shape_notice(sink, s->id, "id-keys-unmatched", title, p, TAGS);
  }

  if (st->sh_id_trunc) {                                       /* (c2) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "declared_id_keys", s->id_keys ? s->id_keys : "");
    cJSON_AddNumberToObject(p, "records_affected", st->sh_id_trunc);
    cJSON_AddNumberToObject(p, "pages_read", st->page);
    cJSON_AddNumberToObject(p, "records_emitted", emitted);
    cJSON_AddStringToObject(p, "remedy",
      "flattening these records was cut short by a failed allocation before "
      "it reached the declared key, so they were keyed on the fallback list "
      "instead — for a statistical document that is a dimension label shared "
      "by every record, and the sink then collapses them onto one row. The "
      "flatten drops nothing by design, so this is the machine's memory: "
      "re-run, and read the run's memory use if it repeats");
    snprintf(title, sizeof title,
             "%s: id_keys \"%s\" was unreachable on %d record(s) whose flatten "
             "failed part-way — those records were keyed on the fallback, not "
             "on the declaration",
             s->id, s->id_keys ? s->id_keys : "", st->sh_id_trunc);
    jo_shape_notice(sink, s->id, "id-keys-truncated", title, p, TAGS);
  }

  if (st->sh_repeat_page) {                                    /* (d) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "page_param", s->page_param ? s->page_param : "");
    cJSON_AddStringToObject(p, "next_path",  s->next_path  ? s->next_path  : "");
    cJSON_AddNumberToObject(p, "repeated_page", st->sh_repeat_page);
    cJSON_AddNumberToObject(p, "pages_read", st->page);
    cJSON_AddNumberToObject(p, "pages_skipped", st->sh_repeat_skipped);
    cJSON_AddNumberToObject(p, "page_ceiling", page_max);
    cJSON_AddNumberToObject(p, "records_emitted", emitted);
    cJSON_AddStringToObject(p, "repeat_detected_by",
      st->sh_repeat_records ? "the page's records (the envelope differed)"
                            : "the page's bytes");
    /* A repeat after a SHORT page fits two readings — an ignored parameter, or
     * a collection that simply ended where the short page said it did — and
     * nothing in two identical bodies tells them apart. Asserting the first
     * one, and a count of pages "skipped" that is only what the ceiling would
     * have allowed, made the disclosure itself the fabrication. */
    cJSON_AddBoolToObject(p, "previous_page_was_short",
                          st->sh_repeat_after_short ? 1 : 0);
    cJSON_AddStringToObject(p, "remedy",
      st->sh_repeat_after_short
        ? "probably nothing: the page before the repeat came back SHORT of "
          "what the URL asked for, which already said the collection ends "
          "there, and an upstream that answers a past-the-end page with the "
          "last page instead of an error looks exactly like this. Check the "
          "upstream's own total before re-pointing anything — pages_skipped "
          "below is what the ceiling would have allowed, not pages known to "
          "exist"
        : "the upstream ignores this page parameter: re-point "
          "page_param/next_path at one it honours (known-issue #54), or drop "
          "paging from the row");
    snprintf(title, sizeof title,
             st->sh_repeat_after_short
               ? "%s: page %d %s page %d after a short page — most likely the "
                 "end of the feed; stopped with %d page(s) of a %d-page "
                 "ceiling unused; %d record(s) emitted"
               : "%s: page %d %s page %d — page parameter "
                 "ignored; stopped and skipped %d further page(s) of a %d-page "
                 "ceiling; %d record(s) emitted",
             s->id, st->sh_repeat_page,
             st->sh_repeat_records ? "repeated the records of"
                                   : "was byte-identical to",
             st->sh_repeat_page - 1,
             st->sh_repeat_skipped, page_max, emitted);
    jo_shape_notice(sink, s->id, "page-param-ignored", title, p, TAGS);
  }

  if (st->sh_csv_repairs) {                                    /* (e) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddNumberToObject(p, "rows_repaired", st->sh_csv_repairs);
    cJSON_AddNumberToObject(p, "pages_read", st->page);
    cJSON_AddNumberToObject(p, "records_emitted", emitted);
    cJSON_AddStringToObject(p, "remedy",
      "the upstream published rows with an unterminated quoted field; the "
      "parser closed each at its own line end so the lines after it are read as "
      "the records they are (lib/csv.c). Report it upstream — until then the "
      "repaired rows keep the rest of their own line as that field's value");
    snprintf(title, sizeof title,
             "%s: %d malformed row(s) had an unterminated quoted field and were "
             "closed at their line end; %d record(s) emitted",
             s->id, st->sh_csv_repairs, emitted);
    jo_shape_notice(sink, s->id, "csv-quote-repaired", title, p, TAGS);
  }

  if (st->sh_zip_extra) {                                      /* (f) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "entries_read", "1 (the first)");
    cJSON_AddStringToObject(p, "reason",
      "the upstream body is a ZIP holding more than one entry and the engine "
      "reads only the first (lib/zipread.c zip_first_entry)");
    cJSON_AddStringToObject(p, "remedy",
      "if the other members carry records too, this row needs a named-entry "
      "read (zip_find_entry) or one row per member");
    cJSON_AddNumberToObject(p, "records_used", emitted);
    snprintf(title, sizeof title,
             "%s: the ZIP body holds more than one entry; only the first was "
             "read (%d record(s) emitted from it)", s->id, emitted);
    jo_shape_notice(sink, s->id, "zip-extra-entries", title, p, TAGS);
  }

  if (st->sh_xlsx_sheets_failed) {                             /* (f-bis) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddNumberToObject(p, "sheets_declared", st->sh_xlsx_sheets);
    cJSON_AddNumberToObject(p, "sheets_read",
                            st->sh_xlsx_sheets - st->sh_xlsx_sheets_failed);
    cJSON_AddNumberToObject(p, "sheets_failed", st->sh_xlsx_sheets_failed);
    cJSON_AddStringToObject(p, "failures", st->sh_xlsx_failed);
    cJSON_AddStringToObject(p, "reason",
      "the row reads every worksheet (xlsx_sheet_all) and at least one would "
      "not convert, so the records on it are missing from this run");
    cJSON_AddStringToObject(p, "remedy",
      "read the named failure: a sheet over JO_XLSX_MAX_CELLS needs its own "
      "row, a missing zip member or relationship means the publisher shipped a "
      "broken workbook, and either way the records on that sheet are not here");
    cJSON_AddNumberToObject(p, "records_used", emitted);
    snprintf(title, sizeof title,
             "%s: %d of %d worksheet(s) would not convert (%s); %d record(s) "
             "emitted from the rest", s->id, st->sh_xlsx_sheets_failed,
             st->sh_xlsx_sheets, st->sh_xlsx_failed, emitted);
    jo_shape_notice(sink, s->id, "xlsx-sheet-unreadable", title, p, TAGS);
  }

  if (st->sh_zip_entries_failed) {                             /* (f-ter) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddNumberToObject(p, "entries_declared", st->sh_zip_entries);
    cJSON_AddNumberToObject(p, "entries_read",
                            st->sh_zip_entries - st->sh_zip_entries_failed);
    cJSON_AddNumberToObject(p, "entries_failed", st->sh_zip_entries_failed);
    cJSON_AddStringToObject(p, "failures", st->sh_zip_failed);
    cJSON_AddStringToObject(p, "reason",
      "the row reads every archive member (zip_all_entries) and at least one "
      "would not inflate, so the records in it are missing from this run");
    cJSON_AddStringToObject(p, "remedy",
      "an unsupported compression method or a corrupt member: check the "
      "archive by hand before assuming the records are gone upstream");
    cJSON_AddNumberToObject(p, "records_used", emitted);
    snprintf(title, sizeof title,
             "%s: %d of %d archive member(s) would not inflate (%s); %d "
             "record(s) emitted from the rest", s->id, st->sh_zip_entries_failed,
             st->sh_zip_entries, st->sh_zip_failed, emitted);
    jo_shape_notice(sink, s->id, "zip-entry-unreadable", title, p, TAGS);
  }

  if (st->sh_table_capped) {                                   /* (g) */
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddBoolToObject(p, "rows_capped", (st->sh_table_capped & 1) != 0);
    cJSON_AddBoolToObject(p, "width_capped", (st->sh_table_capped & 2) != 0);
    cJSON_AddStringToObject(p, "reason",
      "the HTML table claimed more rows (HT_MAX_ROWS, the int overflow guard) or a wider row "
      "(HT_MAX_WIDTH, 65,536 cells) than lib/htmlparse.c will allocate for "
      "untrusted input, and was cut at that bound");
    cJSON_AddStringToObject(p, "remedy",
      "a real table this large wants a bulk download or an API, not a scraped "
      "page; re-point the row");
    cJSON_AddNumberToObject(p, "records_used", emitted);
    snprintf(title, sizeof title,
             "%s: the HTML table exceeded the parser's %s bound; %d record(s) "
             "emitted from what was parsed", s->id,
             st->sh_table_capped == 3 ? "row and width"
               : (st->sh_table_capped & 1) ? "row" : "width", emitted);
    jo_shape_notice(sink, s->id, "html-table-capped", title, p, TAGS);
  }
}

/* A conditional request header. The engine itself sends none — there is no
 * etag or last-modified cache anywhere in the fetch path — but a row may
 * declare one, and if it does it belongs to the FIRST request of a run only:
 * a later page carrying it can be answered 304, which has no body and no
 * records, and the walk would lose every page from there on. */
static int hp_header_is_conditional(const char *h) {
  static const char *const names[] = { "If-None-Match:", "If-Modified-Since:",
    "If-Match:", "If-Unmodified-Since:", "If-Range:", NULL };
  for (int i = 0; h && names[i]; i++)
    if (!strncasecmp(h, names[i], strlen(names[i]))) return 1;
  return 0;
}

/* The upstream's OWN way of saying "the query matched nothing", which is an
 * honest empty and not a refusal, measured rather than assumed.
 *
 * FDSN's `nodata` parameter exists for exactly this: it names the status the
 * service must use for an empty result, and every row in this tree's FDSN
 * beats passes `nodata=404`. So those rows ASK to be told "nothing" with a
 * 404, and then the fetch-failure notice read that 404 back as "the upstream
 * refused the request", remedy "re-run; if the status persists the endpoint
 * has moved or retired" — pointing a reader at a move that never happened, the
 * same defect as the rate-limit 200 above.
 *
 * `ws.icgc.cat` is the measured case (2026-10-20). Its event service is live —
 * `/fdsnws/event/1/version` answers `1.2.4` — and holds no events for any
 * window asked of it, including a whole year. The proof that this is empty and
 * not broken comes from the SAME endpoint: drop `nodata` and the identical
 * query answers **HTTP 204 with no body**, which is FDSN's documented empty.
 *
 * The discriminator is the body's own words, never the status and never the
 * row's URL. Both halves matter, and `eida.koeri.boun.edu.tr` is why: it
 * answers the same 404 to the same `nodata=404` row with "The requested
 * resource does not exist on this server" — a node that does not run the event
 * service at all (CLAUDE.md's own lesson). Keying on the status, or on the row
 * having asked for `nodata=404`, would file that dead service as a healthy
 * empty, which is the dangerous direction.
 *
 * AND IT WENT THAT DANGEROUS WAY ANYWAY, because the phrase was looked for in
 * a WEB PAGE (2026-11-05). `JO47_IT_AUSL_MO` reads an Italian health
 * authority's `/feed/`, which now answers **HTTP 404 with 604,031 bytes of a
 * React 404 page** — and that bundle carries the WordPress block editor's
 * translation table, in which sits the string `"No matching blocks"`. So
 * `jo_strcasestr(body, "no matching")` matched an i18n key inside a
 * half-megabyte document, and a dead feed was filed as a healthy empty: rc=0,
 * no records, no notice, exactly what this function exists to prevent for
 * koeri. The run line said `bytes=604031` the whole time.
 *
 * So the body must not be an HTML DOCUMENT. A service's declared-empty reply
 * is its own short message — FDSN's is about sixty bytes of text, koeri's is
 * one sentence — and no FDSN, OGC or OData service answers "nothing matched"
 * with a web page. That is the narrowest discriminator that covers the
 * measured cause, and it reuses hp_body_is_html rather than guessing a size
 * ceiling nobody has measured across services. */
/* One rule for every walker now (lib/feedlib.h): VJSON, VGEO and pw_walk
 * rows filed a quiet FDSN window as a fetch failure because only this engine
 * knew it (audit 2026-11-07). */
static int hp_status_is_declared_empty(long status, const char *body) {
  return feed_status_body_is_declared_empty(status, body);
}



/* See hp_run_key_set() in hpengine.h. Thread-local: the dispatcher runs the
 * pivot on its own thread, and the key is read once, at the top of hp_run(). */
static __thread const char *g_run_key_name, *g_run_key_val;
void hp_run_key_set(const char *name, const char *value) {
  g_run_key_name = (name && *name && value && *value) ? name : NULL;
  g_run_key_val  = g_run_key_name ? value : NULL;
}
void hp_run_key_get(const char **name, const char **value) {
  if (name)  *name  = g_run_key_name;
  if (value) *value = g_run_key_val;
}
static const char *hp_run_key_for(const char *name) {
  return (g_run_key_name && name && !strcmp(g_run_key_name, name))
         ? g_run_key_val : NULL;
}

/* See hp_run_derived_set() in hpengine.h. */
static __thread const char *g_drv_url, *g_drv_ap, *g_drv_ik, *g_drv_tk, *g_drv_pp;
static __thread int g_drv_ps;
void hp_run_derived_set(const char *url, const char *array_path,
                        const char *id_keys, const char *title_keys,
                        const char *page_param, int page_size) {
  g_drv_url = (url && *url) ? url : NULL;
  g_drv_ap = g_drv_url ? array_path : NULL;
  g_drv_ik = g_drv_url ? id_keys : NULL;
  g_drv_tk = g_drv_url ? title_keys : NULL;
  g_drv_pp = (g_drv_url && page_param && *page_param) ? page_param : NULL;
  g_drv_ps = g_drv_pp ? page_size : 0;
}

/* ── DATE SLICING (hpengine.h, `slice_from`) ───────────────────────────────
 * KKJ's procurement search is the measured case (2026-12-13): `Count` stops
 * at 1,000, no offset parameter of any name is honoured, and 清掃 holds 62,308
 * notices. What the upstream does honour is a date filter, CFT_Issue_Date, and
 * it declares its total (<SearchHits>) on every answer. So an entity run asks
 * that total over a date range, halves a range that holds more than one read
 * can take, and reads each range that fits — every record, no offset needed.
 *
 * The slice is handed to the run below through THIS thread, as a derived URL
 * is: hp_run renders {wstart}/{wend} from it exactly as a window row does. */
static __thread int  g_slice_on;
static __thread long g_slice_a, g_slice_b;   /* datetok day numbers, inclusive */

static int hp_run(const source_ctx *ctx, intel_sink *sink);

/* The row's cap, and the URL parameter that carries it (a PWP_HP spelling, the
 * same table hp_url_declared_size reads). NULL when the URL declares none. */
static const char *hp_slice_size_param(const char *url, long *size) {
  for (int i = 0; PW_PAGERS[i].size; i++) {
    if (!(PW_PAGERS[i].uses & PWP_HP)) continue;
    long v = pw_url_int(url, PW_PAGERS[i].size);
    if (v > 0) { *size = v; return PW_PAGERS[i].size; }
  }
  return NULL;
}

/* The upstream's declared total for the days [a, b], asked with the size
 * parameter set to 1 so the answer is the count and one record. -1 when an
 * answer declares no total: the caller then reads the range itself, and the
 * run's own truncation notice speaks for it. -2 when the request itself
 * failed (transport, or not a 200): the host is not answering, and the caller
 * stops rather than spend a timeout on every range left. Read the way the record loops read it — pw_declared_total(_xml) —
 * so a count can never be taken from inside a record. */
static long hp_slice_count(const hp_source *s, const source_ctx *ctx,
                           const char *size_name, long a, long b) {
  hp_vars v;
  hp_vars_build(&v, ctx->entity, NULL);
  v.now = time(NULL);
  v.tz_min = s->tz_minutes;
  v.win_set = 1;
  v.win_start = datetok_day_start(a, s->tz_minutes);
  v.win_end = datetok_day_start(b, s->tz_minutes);
  char *u = hp_expand(s->url, &v, NULL, NULL);
  hp_vars_free(&v);
  if (!u) return -1;
  char *cu = pw_url_set(u, size_name, 1);
  free(u);
  if (!cu) return -1;
  const char *hdrs[2] = { s->mode == HP_JSON ? "Accept: application/json" : NULL, NULL };
  http_response hr = {0};
  long total = -2;
  int rc = http_request(ctx->http, "GET", cu, hdrs, NULL, 0,
                        s->timeout_ms > 0 ? s->timeout_ms : HP_HTTP_TIMEOUT, 2, &hr);
  if (rc == 0 && http_status_complete(&hr) && hr.body) {
    total = -1;
    if (s->mode == HP_XML) {
      const char *tag = s->array_path ? s->array_path : "";
      for (const char *p = tag; *p; p++) if (*p == '.' || *p == '/') tag = p + 1;
      char open[100];
      snprintf(open, sizeof open, "<%s", tag);
      total = pw_declared_total_xml(hr.body, open);
    } else if (s->mode == HP_JSON) {
      cJSON *doc = cJSON_Parse(hr.body);
      if (doc) { total = pw_declared_total(doc, 0); cJSON_Delete(doc); }
    }
  }
  http_response_free(&hr);
  free(cu);
  return total;
}

/* page_delay_ms (hpengine.h) between the requests of a sliced walk, as between
 * a page walk's pages: KKJ answered a burst of ~30 slice requests by timing
 * out every connection (2026-12-14). */
static void hp_slice_pause(const hp_source *s, const source_ctx *ctx) {
  for (long left = s->page_delay_ms; left > 0 && !(ctx->cancel && *ctx->cancel); left -= 200)
    usleep((useconds_t)((left < 200 ? left : 200) * 1000));
}

/* "YYYY-MM-DD/YYYY-MM-DD" of the slice this thread is reading. */
static void hp_slice_label(char *out, size_t cap) {
  char d1[16], d2[16];
  datetok_iso_from_day(g_slice_a, d1, sizeof d1);
  datetok_iso_from_day(g_slice_b, d2, sizeof d2);
  snprintf(out, cap, "%s/%s", d1, d2);
}

static int hp_run_slice(const source_ctx *ctx, intel_sink *sink, long a, long b) {
  g_slice_on = 1;
  g_slice_a = a;
  g_slice_b = b;
  int rc = hp_run(ctx, sink);
  g_slice_on = 0;
  return rc;
}

static int hp_run_sliced(const hp_source *s, const source_ctx *ctx, intel_sink *sink) {
  long today = datetok_day_of(time(NULL), s->tz_minutes);
  /* A year past today: a notice dated ahead (a scheduled issue) is still in
   * the upstream's answer, and the range must hold everything it holds. One
   * empty range costs one count request. */
  long last = today + 366;
  long floor = datetok_day_from_iso(s->slice_from);
  if (floor == DATETOK_BAD_DAY || floor > today) {
    fprintf(stderr, "[hp:%s] slice_from \"%s\" is not a past YYYY-MM-DD — read "
                    "as today's range only\n", s->id, s->slice_from);
    floor = today;
  }
  long cap = 0;
  const char *size_name = hp_slice_size_param(s->url, &cap);
  if (!size_name || s->key_env || s->post_body || s->headers[0]) {
    fprintf(stderr, "[hp:%s] slice_from needs a keyless GET row with a size "
                    "parameter in its URL — read unsliced\n", s->id);
    return hp_run_slice(ctx, sink, floor, last);
  }
  /* Depth-first, NEWEST half first, on an explicit stack: halving the
   * ~46,000 days since 1900 reaches single days in 16 levels, so 64 slots never fill; if they
   * did, the range is read as it is and its notice states the cut. */
  long sa[64], sb[64];
  int top = 0, counts = 0, reads = 0, skipped = 0, over = 0, rc_out = 0;
  sa[top] = floor; sb[top] = last; top++;
  int whole = 1;                      /* the first range is the whole span */
  long declared = -1, got = 0;        /* the whole span's total; records read */
  const char *why = NULL;             /* set when the walk stopped early        */
  while (top > 0) {
    if (ctx->cancel && *ctx->cancel) { why = "the run was cancelled"; break; }
    top--;
    long a = sa[top], b = sb[top];
    if (!whole) hp_slice_pause(s, ctx);
    long t = hp_slice_count(s, ctx, size_name, a, b);
    counts++;
    if (whole) declared = t;
    /* The host stopped answering mid-walk (measured 2026-12-14: KKJ timed out
     * every connection after twelve slices of 測量, and the walk spent 20 s a
     * try on each of the 17 ranges left, past a 30-minute run limit). Stop and
     * say which ranges were not read. The WHOLE span still gets its one read,
     * so a host that is simply down gives the run's ordinary fetch failure. */
    if (t == -2 && !whole) {
      top++;                          /* this range is unread too */
      why = "the upstream stopped answering (a count request failed)";
      rc_out = -1;                    /* a refusal, never an honest empty */
      break;
    }
    /* Nothing in a sub-range: nothing to read. The WHOLE span is always read,
     * so an entity that matches nothing still gets the run's honest empty. */
    if (t == 0 && !whole) { skipped++; whole = 0; continue; }
    whole = 0;
    if (t > cap && a < b && top + 2 <= 64) {
      long mid = a + (b - a) / 2;
      sa[top] = a;       sb[top] = mid; top++;   /* older, popped second */
      sa[top] = mid + 1; sb[top] = b;   top++;   /* newer, popped first  */
      continue;
    }
    if (t > cap) over++;
    hp_slice_pause(s, ctx);
    int rc = hp_run_slice(ctx, sink, a, b);
    reads++;
    if (rc < 0) {
      /* That read stored its own fetch failure; the ranges after it are not
       * asked of a host that has just failed. */
      if (rc_out == 0) rc_out = rc;
      why = "the upstream stopped answering (a slice read failed)";
      break;
    }
    if (t > 0) got += t > cap ? cap : t;
  }
  if (why && top > 0) {
    /* Rule 2: what was not read is stated in-band, range by range. */
    cJSON *x = cJSON_CreateObject();
    cJSON *ra = x ? cJSON_AddArrayToObject(x, "date_ranges_not_read") : NULL;
    for (int i = top - 1; ra && i >= 0; i--) {
      char d1[16], d2[16], r[40];
      datetok_iso_from_day(sa[i], d1, sizeof d1);
      datetok_iso_from_day(sb[i], d2, sizeof d2);
      snprintf(r, sizeof r, "%s/%s", d1, d2);
      cJSON_AddItemToArray(ra, cJSON_CreateString(r));
    }
    if (x) cJSON_AddStringToObject(x, "entity", ctx->entity);
    char q[300];
    snprintf(q, sizeof q, "%.250s [date slices]", ctx->entity);
    jo_truncation_notice_ex(sink, s->id, q, got, declared >= 0 ? declared : -1, why,
      "run the pivot again later: every range is re-counted and read from the start", x);
    fprintf(stderr, "[hp:%s] sliced walk stopped: %s; %d date range(s) not read, "
                    "disclosed\n", s->id, why, top);
  }
  fprintf(stderr, "[hp:%s] sliced by date: %d count request(s), %d read(s), "
                  "%d empty range(s) skipped, %d single day(s) over the cap of %ld\n",
          s->id, counts, reads, skipped, over, cap);
  return rc_out;
}

/* See hp_last_not_asked() in hpengine.h. */
static __thread const char *g_not_asked;
const char *hp_last_not_asked(void) { return g_not_asked; }

/* ── SESSIONS AND FORMS (hpengine.h `session`, `form_url`, `form_fields`) ── */

/* The input names `t` asks for through {form:NAME}, added to `names` once
 * each; *all set when `t` uses {form}. */
static void hp_form_need_scan(const char *t, char ***names, int *n, int *cap,
                              int *all) {
  for (const char *p = t ? strstr(t, "{form") : NULL; p; p = strstr(p + 5, "{form")) {
    if (p[5] == '}') { *all = 1; continue; }
    if (p[5] != ':') continue;
    const char *close = strchr(p + 6, '}');
    if (!close || close == p + 6 || memchr(p + 6, '{', (size_t)(close - p - 6))) continue;
    size_t nl = (size_t)(close - p - 6);
    int dup = 0;
    for (int i = 0; i < *n && !dup; i++)
      dup = strlen((*names)[i]) == nl && !strncmp((*names)[i], p + 6, nl);
    if (dup) continue;
    if (*n == *cap) {
      int nc = *cap ? *cap * 2 : 8;
      char **g = realloc(*names, (size_t)nc * sizeof *g);
      if (!g) return;
      *names = g; *cap = nc;
    }
    char *nm = malloc(nl + 1);
    if (!nm) return;
    memcpy(nm, p + 6, nl);
    nm[nl] = 0;
    (*names)[(*n)++] = nm;
  }
}

/* A form hop that did not give the row what it needs: stored as the run's
 * collector-fetch-failure (the same record type and key as the walk's own, so
 * a permanently refused form is ONE row that updates), never an empty run. */
static void hp_form_notice(const hp_source *s, intel_sink *sink, const hp_vars *v,
                           const char *form_url, long status, int transport,
                           const char *const *missing, int nmissing,
                           int inputs_found, const char *body) {
  cJSON *p = cJSON_CreateObject();
  if (!p) return;
  cJSON_AddStringToObject(p, "source_id", s->id);
  cJSON_AddStringToObject(p, "query", v->raw ? v->raw : "");
  cJSON_AddStringToObject(p, "stage", "form_url");
  { char *ru = hp_url_redact(form_url ? form_url : "", v);
    cJSON_AddStringToObject(p, "url", ru ? ru : "");
    free(ru); }
  cJSON_AddNumberToObject(p, "http_status", transport ? -1 : (double)status);
  if (!transport && status >= 200 && status < 300) {
    cJSON_AddNumberToObject(p, "inputs_found", inputs_found);
    cJSON *m = cJSON_AddArrayToObject(p, "missing_fields");
    for (int i = 0; m && i < nmissing; i++)
      cJSON_AddItemToArray(m, cJSON_CreateString(missing[i]));
  }
  const int ok2xx = !transport && status >= 200 && status < 300;
  const int chal = body && hp_body_is_challenge(body);
  const int rate = body && !chal && hp_body_is_ratelimit(body);
  const int wall = body && !chal && !rate && hp_body_is_botwall(body);
  cJSON_AddStringToObject(p, "outcome",
    transport ? "the form page could not be fetched: the request failed at the "
                "transport level, so the search was never submitted"
    : !ok2xx  ? "the form page was refused (see http_status), so the search was "
                "never submitted"
    : chal    ? "the form page is a JavaScript CHALLENGE, not the form: the "
                "declared fields are not on it and the search was never submitted"
    : rate    ? "the form page is a RATE-LIMIT page, not the form: the search was "
                "never submitted"
    : wall    ? "the form page is a BOT-WALL interstitial, not the form: the "
                "search was never submitted"
              : "the form page answered but does not carry the input(s) named in "
                "missing_fields, so the search body could not be built and was "
                "never submitted");
  cJSON_AddStringToObject(p, "note",
    "NOTHING was stored for this run. A form whose state cannot be read is a "
    "failed fetch, not a search that found nothing.");
  cJSON_AddStringToObject(p, "remedy",
    transport || !ok2xx
      ? "re-run; if it persists, open form_url by hand — the portal may have "
        "moved or be in maintenance (then WAIT, do not re-point the row)"
    : chal || wall
      ? "the portal refuses automated clients at the form itself; nothing in "
        "this engine passes a challenge. Look for a documented API or bulk "
        "file, or record the row as unmeasurable from here"
    : rate
      ? "rate limited at the form: give the host a per-host gap in core/hostgate.c"
      : "open form_url by hand and read its <input> names: the portal was "
        "redesigned (rename the fields in form_fields / the {form:NAME} tokens) "
        "or form_url now lands on another page");
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char key[320], title[256];
  snprintf(key, sizeof key, "%.150s|fetch-failure:%.120s", s->id, v->raw ? v->raw : "");
  if (transport)
    snprintf(title, sizeof title, "%s stored nothing: its search form could not be "
             "fetched (transport failure)", s->id);
  else if (!ok2xx)
    snprintf(title, sizeof title, "%s stored nothing: its search form answered HTTP %ld",
             s->id, status);
  else
    snprintf(title, sizeof title, "%s stored nothing: its search form lacks %d declared "
             "field(s)%s%.80s", s->id, nmissing, nmissing ? ", first " : "",
             nmissing ? missing[0] : "");
  intel_item note = {0};
  note.remote_key      = key;
  note.title           = title;
  note.lang            = "en";
  note.record_type     = "collector-fetch-failure";
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = "[\"osint-search\",\"fetch-failure\"]";
  sink->emit(sink, &note);
  free(pj);
}

/* GET the row's form_url through the run's (session) client, read its inputs
 * and put them in v->form. 0 on success; -1 after filing hp_form_notice().
 * `hdrs` are the row's request headers: the form page gets them minus any
 * Accept and Content-Type (it is an HTML page fetched with a GET). */
static int hp_form_hop(const hp_source *s, const source_ctx *ctx, intel_sink *sink,
                       hp_vars *v, const char *const *hdrs) {
  char *fu = hp_expand(s->form_url, v, NULL, NULL);
  if (!fu) return -1;
  const char *fh[12];                 /* hdrs holds at most 8 (hp_run_body) */
  int nf = 0;
  for (int i = 0; hdrs && hdrs[i] && i < 8; i++) {
    if (!strncasecmp(hdrs[i], "Accept:", 7) || !strncasecmp(hdrs[i], "Content-Type:", 13))
      continue;
    fh[nf++] = hdrs[i];
  }
  fh[nf++] = "Accept: text/html,application/xhtml+xml;q=0.9,*/*;q=0.8";
  fh[nf] = NULL;
  http_response hr = {0};
  int rc = http_request(ctx->http, "GET", fu, fh, NULL, 0,
                        s->timeout_ms > 0 ? s->timeout_ms : HP_HTTP_TIMEOUT, 1, &hr);
  if (rc != 0 || hr.status < 200 || hr.status >= 300 || !hr.body) {
    fprintf(stderr, "[hp:%s] form %.*s%s: rc=%d status=%ld — search not submitted\n",
            s->id, HP_LOGURL(fu), rc, hr.status);
    hp_form_notice(s, sink, v, fu, hr.status, rc != 0 || hr.status == 0, NULL, 0, 0,
                   hr.body);
    http_response_free(&hr);
    free(fu);
    return -1;
  }
  hp_form *f = calloc(1, sizeof *f);
  int n = f ? html_inputs(hr.body, &f->in) : -1;
  if (n < 0) {
    free(f);
    http_response_free(&hr);
    free(fu);
    return -1;
  }
  f->n = n;
  f->enc = n ? calloc((size_t)n, sizeof *f->enc) : NULL;
  f->hv = n ? calloc((size_t)n, sizeof *f->hv) : NULL;
  int oom = n && (!f->enc || !f->hv);
  for (int i = 0; i < n && !oom; i++) {
    oom = !(f->enc[i] = hp_urlenc(f->in[i].value)) || !(f->hv[i] = strdup(f->in[i].value));
    if (!oom) {                      /* no CR/LF (or any control) into a header */
      char *w = f->hv[i];
      for (const unsigned char *r = (const unsigned char *)f->hv[i]; *r; r++)
        if (*r >= 0x20 && *r != 0x7f) *w++ = (char)*r;
      *w = 0;
    }
  }
  if (oom) {
    hp_form_free(f);
    http_response_free(&hr);
    free(fu);
    return -1;
  }

  /* What must be on the page: form_fields, every {form:NAME}, and for {form}
   * with no form_fields at least one hidden input. */
  char **need = NULL;
  int nneed = 0, cneed = 0, uses_all = 0;
  if (s->form_fields && s->form_fields[0]) {
    for (const char *p = s->form_fields; *p; ) {
      while (*p == ',' || *p == ' ') p++;
      size_t l = strcspn(p, ",");
      size_t t = l;
      while (t && p[t - 1] == ' ') t--;
      if (t) {
        char tok[300];
        snprintf(tok, sizeof tok, "{form:%.*s}", (int)(t > 280 ? 280 : t), p);
        hp_form_need_scan(tok, &need, &nneed, &cneed, &uses_all);
      }
      p += l;
    }
  }
  const int nff = nneed;            /* need[0..nff) are form_fields, in order */
  int ff_all = 0;
  hp_form_need_scan(s->url, &need, &nneed, &cneed, &ff_all);
  hp_form_need_scan(s->post_body, &need, &nneed, &cneed, &ff_all);
  hp_form_need_scan(s->next_body, &need, &nneed, &cneed, &ff_all);
  hp_form_need_scan(s->next_tmpl, &need, &nneed, &cneed, &ff_all);
  hp_form_need_scan(s->detail_url, &need, &nneed, &cneed, &ff_all);
  for (int i = 0; i < 5 && s->headers[i]; i++)
    hp_form_need_scan(s->headers[i], &need, &nneed, &cneed, &ff_all);
  const char **missing = malloc((size_t)(nneed + 1) * sizeof *missing);
  if (!missing) {
    for (int i = 0; i < nneed; i++) free(need[i]);
    free(need);
    hp_form_free(f);
    http_response_free(&hr);
    free(fu);
    return -1;
  }
  int nmiss = 0;
  for (int i = 0; i < nneed; i++)
    if (hp_form_find(f, need[i], strlen(need[i])) < 0) missing[nmiss++] = need[i];
  int hidden = 0;
  for (int i = 0; i < n; i++) hidden += f->in[i].hidden;
  const int have_ff = s->form_fields && s->form_fields[0];
  if (ff_all && !have_ff && !hidden)
    missing[nmiss++] = "(any <input type=\"hidden\">, for {form})";
  if (nmiss) {
    fprintf(stderr, "[hp:%s] form %.*s%s: %d input(s) on the page, %d declared "
                    "field(s) missing (first \"%s\") — search not submitted\n",
            s->id, HP_LOGURL(fu), n, nmiss, missing[0]);
    hp_form_notice(s, sink, v, fu, hr.status, 0, missing, nmiss, n, hr.body);
    free(missing);
    for (int i = 0; i < nneed; i++) free(need[i]);
    free(need);
    hp_form_free(f);
    http_response_free(&hr);
    free(fu);
    return -1;
  }

  /* {form}: the form_fields in their order, else every hidden input. */
  size_t cap = 1;
  for (int i = 0; i < n; i++)
    cap += strlen(f->in[i].name) * 3 + strlen(f->enc[i]) + 2;
  f->all = malloc(cap);
  if (f->all) {
    f->all[0] = 0;
    size_t len = 0;
    for (int k = 0; k < (have_ff ? nff : n); k++) {
      int i = have_ff ? hp_form_find(f, need[k], strlen(need[k])) : k;
      if (i < 0 || (!have_ff && !f->in[i].hidden)) continue;
      char *en = hp_urlenc(f->in[i].name);
      if (!en) continue;
      len += (size_t)snprintf(f->all + len, cap - len, "%s%s=%s", len ? "&" : "",
                              en, f->enc[i]);
      free(en);
    }
  }
  free(missing);
  fprintf(stderr, "[hp:%s] form %.*s%s: %d input(s) read, %d hidden\n",
          s->id, HP_LOGURL(fu), n, hidden);
  for (int i = 0; i < nneed; i++) free(need[i]);
  free(need);
  http_response_free(&hr);
  free(fu);
  hp_form_free(v->form);
  v->form = f;
  return 0;
}

/* THE SESSION WRAPPER: a row declaring session=1 (or form_url) runs on a
 * client of its own whose cookie jar is born here and dies here
 * (core/httpclient.h http_client_new_session) — so no cookie reaches another
 * row, another run, or the caller's client. What the run spent is folded
 * into the caller's client afterwards, so the run line, fetch_log and the
 * fetch-failure disclosure see every request. A date-sliced run re-enters
 * hp_run per slice: one jar for the whole run, not one per slice. */
static __thread int g_in_session;
static int hp_run_body(const source_ctx *ctx, intel_sink *sink);
static int hp_run(const source_ctx *ctx, intel_sink *sink) {
  const hp_source *s = ctx ? hp_lookup(ctx->source_id) : NULL;
  if (!s || g_in_session || !(s->session || (s->form_url && s->form_url[0])))
    return hp_run_body(ctx, sink);
  http_client *sc = http_client_new_session();
  if (!sc) {
    fprintf(stderr, "[hp:%s] session=1 but no cookie jar could be made (libcurl "
                    "without cookies, or out of memory) — not run\n", s->id);
    return -1;
  }
  source_ctx sx = *ctx;
  sx.http = sc;
  g_in_session = 1;
  int rc = hp_run_body(&sx, sink);
  g_in_session = 0;
  http_client_absorb(ctx->http, sc);
  http_client_free(sc);
  return rc;
}

static int hp_run_body(const source_ctx *ctx, intel_sink *sink) {
  g_not_asked = NULL;
  const hp_source *s = hp_lookup(ctx->source_id);
  if (!s) return -1;
  const char *e = ctx->entity;
  if (s->slice_from && s->slice_from[0] && e && *e && !g_slice_on && !g_drv_url)
    return hp_run_sliced(s, ctx, sink);
  /* A derived pivot: a temporary copy of the row, its URL replaced by the
   * search template and every scheduled-only mechanism off, so the run below
   * is an ordinary entity pivot of the same source. */
  hp_source drv;
  if (g_drv_url && e && *e) {
    drv = *s;
    drv.url = g_drv_url;
    drv.post_body = NULL;
    drv.interval = 0;
    drv.page_resume = 0;
    drv.window_days = 0;
    drv.index_url = NULL;
    drv.index_href_must = NULL;
    if (g_drv_ap) drv.array_path = g_drv_ap;
    if (g_drv_ik) drv.id_keys = g_drv_ik;
    if (g_drv_tk) drv.title_keys = g_drv_tk;
    if (g_drv_pp) {
      /* The derived endpoint's own paging (package_search start/100,
       * list=search sroffset/500): an OFFSET advanced by page_size from 0.
       * The row's continuation (next link, cursor, page walk) belongs to the
       * row's endpoint and means nothing here. */
      drv.page_param = g_drv_pp;
      drv.page_size = g_drv_ps;
      drv.page_start = 0;
      drv.page_zero_based = 1;
      drv.next_path = NULL;
      drv.next_tmpl = NULL;
      drv.next_body = NULL;
      drv.page_walk = 0;
    }
    s = &drv;
  }
  http_credential_refusal_reset();   /* this run's refusals only (httpclient.h) */

  /* Two ways in. A pivot run carries an entity. A SCHEDULED run does not, and
   * used to fall straight out of this early return — which meant a row that set
   * `interval` was registered with a live update_interval_sec, was picked up by
   * the scheduler, and then did nothing on every tick, forever, reporting
   * rc=0/records=0 as though the upstream had simply been quiet. That is the
   * failure mode the no-fabrication rule exists to prevent, one level up: a
   * source asserting an honest empty it never actually went and checked.
   *
   * A scheduled run is legitimate exactly when the row names a fixed endpoint —
   * no entity token in the URL or POST body — because then there is nothing an
   * entity would have supplied. A row that does reference {q…} genuinely has
   * nothing to fetch without one and still returns the honest empty. */
  int scheduled = (!e || !*e);
  if (scheduled) {
    if (s->interval <= 0) {
      /* An on-demand pivot asked with no entity. It used to return SILENTLY,
       * and silence here is not harmless: the run line then reads
       * `records=0 0ms stored=0` with nothing to explain it, which is
       * byte-identical to a row that went and fetched and found nothing.
       * audit_registry_emit.py reported 268 of batch 31's 295 rows as
       * EMITS_NOTHING on exactly that basis (2026-10-11) — 268 sources that
       * had never been asked anything. The tool's NEEDS_ENTITY verdict existed
       * and could not fire, because the engine gave it nothing to match. */
      fprintf(stderr, "[hp:%s] on-demand pivot and no entity was given — "
                      "nothing was fetched\n", s->id);
      g_not_asked = "no entity was given";
      return 0;
    }
    if (hp_uses_entity(s->url) || hp_uses_entity(s->post_body)) {
      fprintf(stderr, "[hp:%s] scheduled run but the row needs an entity — skipped\n",
              s->id);
      g_not_asked = "scheduled run, and the row needs an entity";
      return 0;
    }
    e = "";
  } else if (!hp_matches(s->want, e)) {
    fprintf(stderr, "[hp:%s] entity shape mismatch — skipped\n", s->id);
    g_not_asked = "the entity is not of the shape this row accepts";
    return 0;
  } else if (!hp_entity_has_suffix(e, s->entity_suffix)) {
    fprintf(stderr, "[hp:%s] entity shape mismatch — not under %s, skipped\n",
            s->id, s->entity_suffix);
    g_not_asked = "the entity is not under the suffix this row serves";
    return 0;
  }
  const char *key = NULL;
  if (s->key_env) {
    /* A workspace's own key first, when the dispatcher handed one down for
     * this pivot (hp_run_key_set, 2026-11-12), else the environment. */
    key = hp_run_key_for(s->key_env);
    /* Then the one credential reader: the per-thread resolver (a `lazy`
     * workspace dispatch) and only then the environment. A raw getenv here
     * meant a workspace key on that path never arrived. hp_run_key_set stays
     * because core/osint_dispatch.c (not lib/) sets it on the non-lazy path
     * and its call site is outside this change; it is a thin override ahead of
     * jo_getenv, not a second reader of the environment. */
    if (!key) key = jo_getenv(s->key_env);
    if (!key || !*key) {
      /* NOT a bare `return 0` with a log line. That is the invisible nothing
       * house rule 1 names: fetch_log status='ok' records=0, /api/status green,
       * indistinguishable from a source that spent a request and found nothing.
       * The twelve hand-written collectors were fixed by _credential_notice.inc
       * (audit item #29); the engine's own gate is the SAME defect in the other
       * copy of the code, which is the argument rule 4b makes about looking for
       * the other copies of any bug you fix. Constant remote_key, so a row
       * gated for a year holds one notice however often it ticks. */
      return jo_needs_credential(sink, s->id, s->name ? s->name : s->id,
                                 (const char *[]){ s->key_env, s->key_env2, NULL },
                                 s->url, NULL);
    }
  }
  /* key_env2: the second half of a two-value credential. jo_getenv() so a
   * workspace's own key reaches it the way it reaches a bespoke collector, and
   * is scrubbed from what the run stores (lib/joenv.c). */
  const char *key2v = NULL;
  if (s->key_env2 && *s->key_env2) {
    key2v = jo_getenv(s->key_env2);
    if (!key2v || !*key2v)
      return jo_needs_credential(sink, s->id, s->name ? s->name : s->id,
                                 (const char *[]){ s->key_env ? s->key_env : s->key_env2,
                                                   s->key_env ? s->key_env2 : NULL, NULL },
                                 s->url, NULL);
  }

  hp_vars vars;
  hp_vars_build(&vars, e, key);
  /* {qaddr} costs a DNS lookup, so only a row that names it pays for one. */
  if (vars.host && ((s->url && strstr(s->url, "{qaddr}")) ||
                    (s->post_body && strstr(s->post_body, "{qaddr}")))) {
    char *hn = hp_host_of(e);
    vars.addr = hp_addr_of(hn);
    free(hn);
  }
  if (key2v) {
    /* Two variables: {key1}/{key2} are theirs, not a split of the first. */
    free(vars.key1); free(vars.key2); free(vars.keybasic);
    vars.key1 = hp_urlenc(key ? key : "");
    vars.key2 = hp_urlenc(key2v);
    size_t pl = strlen(key ? key : "") + strlen(key2v) + 2;
    char *pair = malloc(pl);
    if (pair) { snprintf(pair, pl, "%s:%s", key ? key : "", key2v); vars.keybasic = hp_b64_raw(pair); free(pair); }
    else vars.keybasic = NULL;
  }
  vars.now = time(NULL);                 /* one instant for the whole run */
  vars.tz_min = s->tz_minutes;
  vars.shift_unit = (s->date_step && strchr("dwmy", s->date_step[0]) && s->date_step[0])
                    ? s->date_step[0] : 'd';
  /* A dated row whose index_url supplies the data URL has nothing to step. */
  int dated = !(s->index_url && s->index_url[0]) &&
              (hp_has_date_token(s->url) || hp_has_date_token(s->post_body));
  if (hp_needs_missing(s->url, &vars) || hp_needs_missing(s->post_body, &vars)) {
    fprintf(stderr, "[hp:%s] entity yields no value for a required token — skipped\n", s->id);
    g_not_asked = "the entity yields no value for a token the row's URL needs";
    hp_vars_free(&vars);
    return 0;
  }
  if (hp_q_path_refused(s->url, &vars)) {
    fprintf(stderr, "[hp:%s] the entity cannot be placed raw in a URL path "
                    "({Q}: it holds '..', '?', '#' or whitespace) — skipped\n", s->id);
    g_not_asked = "the entity cannot be placed in this row's URL path";
    hp_vars_free(&vars);
    return 0;
  }
  /* A key that must be "first:second" and is not: the operator stored one
   * value where the row needs two. That is a credential problem, and saying
   * so beats firing a token request that can only be refused. */
  if (s->token_url && hp_needs_missing(s->token_body, &vars)) {
    fprintf(stderr, "[hp:%s] %s must hold two values as \"first:second\" — "
                    "not run\n", s->id, s->key_env ? s->key_env : "the key");
    hp_vars_free(&vars);
    return -1;
  }
  if (s->token_url && s->token_url[0]) {
    /* ── OAUTH: exchange the credential for an access token, once a run ──
     * For an upstream that refuses the credential itself and wants a token
     * minted from it (OpenSky's client-credentials flow, ACLED's password
     * grant). The token goes in {token}; the row puts it in a HEADER, never
     * the URL, so it cannot reach a stored notice's failed_page_url. A body
     * starting with '{' is sent as JSON, anything else as a form, whose
     * values {key1}/{key2} are already percent-encoded for. */
    char *tb = hp_expand(s->token_body ? s->token_body : "", &vars, NULL, NULL);
    const char *th[3] = {
      (tb && tb[0] == '{') ? "Content-Type: application/json"
                           : "Content-Type: application/x-www-form-urlencoded",
      "Accept: application/json", NULL };
    http_response tr = {0};
    int trc = http_request(ctx->http, "POST", s->token_url, th, tb,
                           tb ? strlen(tb) : 0,
                           s->timeout_ms > 0 ? s->timeout_ms : HP_HTTP_TIMEOUT,
                           1, &tr);
    free(tb);
    char *tok = NULL;
    if (trc == 0 && tr.status >= 200 && tr.status < 300 && tr.body) {
      cJSON *tj = cJSON_Parse(tr.body);
      const cJSON *tn = tj ? hp_path(tj, s->token_path && s->token_path[0]
                                         ? s->token_path : "access_token") : NULL;
      if (cJSON_IsString(tn) && tn->valuestring[0]) tok = hp_dup(tn->valuestring);
      cJSON_Delete(tj);
    }
    if (!tok) {
      /* Never quote the body: a refused token endpoint can echo the
       * credential back. The status says which side to look at. */
      if (trc != 0 || tr.status == 0)
        /* No status: nothing was refused. In a proxied container a reset is
         * as likely our own egress as the publisher (CLAUDE.md, rule 1). */
        fprintf(stderr, "[hp:%s] token request to %s failed at the transport "
                        "level (rc=%d, no HTTP status) — nothing was judged, "
                        "the credential included; not run\n",
                s->id, s->token_url, trc);
      else if (tr.status >= 200 && tr.status < 300)
        fprintf(stderr, "[hp:%s] token endpoint %s answered HTTP %ld with no "
                        "string at \"%s\" — token_path is wrong or the endpoint "
                        "changed shape; not run\n", s->id, s->token_url, tr.status,
                s->token_path && s->token_path[0] ? s->token_path : "access_token");
      else
        fprintf(stderr, "[hp:%s] token endpoint %s refused the credential in %s%s%s: "
                        "HTTP %ld; not run\n", s->id, s->token_url,
                s->key_env ? s->key_env : "key_env",
                s->key_env2 ? " / " : "", s->key_env2 ? s->key_env2 : "", tr.status);
      http_response_free(&tr);
      hp_vars_free(&vars);
      return -1;
    }
    http_response_free(&tr);
    vars.token = tok;
  }

  /* ── THIS RUN'S DATE WINDOW (hpengine.h's window_days) ──────────────────
   * Decided before the URL is expanded, because {wstart}/{wend} are in it.
   * All arithmetic is in whole days in the row's own timezone: a window is a
   * range of calendar dates the upstream will compare against, not an instant.
   *
   * `win_floor` is the earliest day worth asking for, `win_tail` the start of
   * the trailing window — the one that covers today. The walk runs forward
   * from the floor and is CLAMPED at the tail, which is what makes a caught-up
   * row a live feed rather than a row that has run off the end of its
   * collection. */
  long win_floor = 0, win_tail = 0, win_at = 0, win_today = 0;
  int window_on = 0;
  if (s->window_days > 0) {
    if (ctx->entity && ctx->entity[0])
      fprintf(stderr, "[hp:%s] window_days ignored for the entity run \"%s\": a "
                      "pivot answers from the start of that entity's results\n",
              s->id, ctx->entity);
    else if (!hp_has_window_token(s->url) && !hp_has_window_token(s->post_body))
      fprintf(stderr, "[hp:%s] window_days with no {wstart}/{wend} token in the "
                      "url or body — there is nothing to slice; ignored\n", s->id);
    else
      window_on = 1;
  }
  if (window_on) {
    win_today = datetok_day_of(vars.now, s->tz_minutes);
    win_tail = win_today - s->window_days + 1;   /* the window covering today */
    win_floor = win_tail;
    if (s->window_from && s->window_from[0]) {
      long d = datetok_day_from_iso(s->window_from);
      if (d == DATETOK_BAD_DAY)
        fprintf(stderr, "[hp:%s] window_from \"%s\" is not YYYY-MM-DD — this "
                        "row starts at its trailing window\n",
                s->id, s->window_from);
      /* A floor AHEAD of the tail would have the row reading the future, so
       * the tail is also the latest a floor can put us. */
      else if (d < win_floor) win_floor = d;
    }
    win_at = win_floor;
    /* The stored position, when it is one of OURS. A token the engine does not
     * recognise is treated as absent — the contract source.h documents — so a
     * row switched from page_resume to window_days reads its old URL token as
     * "no position" and starts the cycle at the floor rather than somewhere
     * arbitrary. */
    if (ctx->resume_in && !strncmp(ctx->resume_in, "w=", 2)) {
      long d = datetok_day_from_iso(ctx->resume_in + 2);
      if (d != DATETOK_BAD_DAY) win_at = d;
    }
    if (win_at < win_floor) win_at = win_floor;
    if (win_at > win_tail) win_at = win_tail;  /* never read past the tail */
    long wend = win_at + s->window_days - 1;
    if (wend > win_today) wend = win_today;
    vars.win_set = 1;
    vars.win_start = datetok_day_start(win_at, s->tz_minutes);
    vars.win_end = datetok_day_start(wend, s->tz_minutes);
  }
  /* One date slice of an entity run (hp_run_sliced): the same two tokens. */
  if (g_slice_on) {
    vars.win_set = 1;
    vars.win_start = datetok_day_start(g_slice_a, s->tz_minutes);
    vars.win_end = datetok_day_start(g_slice_b, s->tz_minutes);
  }

  char *url  = hp_expand(s->url, &vars, NULL, NULL);
  char *body = s->post_body ? hp_expand_ctx(s->post_body, &vars, NULL, NULL, HP_CTX_BODY) : NULL;
  if (!url) { free(body); hp_vars_free(&vars); return 0; }
  hp_first_date(hp_has_date_token(s->url) ? s->url : s->post_body, &vars,
                vars.date_stamp, sizeof vars.date_stamp);
  /* The dates, not a window index: `win_at` is clamped to the tail rather than
   * stepped, so an index would be an arithmetic guess where the dates are the
   * thing that was actually asked for. */
  char win_lo[16] = "", win_hi[16] = "";
  if (window_on) {
    datetok_iso_from_day(win_at, win_lo, sizeof win_lo);
    datetok_iso_from_day(win_at + s->window_days - 1 > win_today
                           ? win_today : win_at + s->window_days - 1,
                         win_hi, sizeof win_hi);
    fprintf(stderr, "[hp:%s] window %s..%s%s\n", s->id, win_lo, win_hi,
            win_at >= win_tail ? " (the live tail)" : "");
  }

  /* Headers: the row's own templates plus a JSON Accept and, when posting, a
   * content type. Bounded, NULL-terminated for http_request. */
  char *hdr_store[8] = {0};
  const char *hdrs[9];
  int hdr_src[8];                     /* hdr_store[k] came from s->headers[hdr_src[k]] */
  int nh = 0;
  for (int i = 0; i < 5 && s->headers[i] && nh < 7; i++) {
    hdr_store[nh] = hp_expand_ctx(s->headers[i], &vars, NULL, NULL, HP_CTX_HDR);
    if (hdr_store[nh]) { hdrs[nh] = hdr_store[nh]; hdr_src[nh] = i; nh++; }
  }
  const int nh_row = nh;              /* hdr_store[0..nh_row) are the row's own */
  /* The forced Accept / Content-Type are DEFAULTS, not overrides: only add
   * one when the row has not already declared that header itself. This used
   * to append unconditionally, so a row that declared its own
   * `Accept: application/json` sent the header TWICE — and FINRA's gateway
   * answers a duplicated Accept with HTTP 400 (measured 2026-09-06:
   * FINRA_ATS_WEEKLY / FINRA_OTC_BLOCKS emitted 0 on two consecutive sweeps
   * for exactly that reason). It also meant a row could never send a
   * DIFFERENT Accept — application/geo+json, application/vnd.api+json —
   * without the JSON one riding along beside it. */
  int has_accept = 0, has_ctype = 0;
  for (int i = 0; i < nh; i++) {
    if (!strncasecmp(hdrs[i], "Accept:", 7)) has_accept = 1;
    if (!strncasecmp(hdrs[i], "Content-Type:", 13)) has_ctype = 1;
  }
  /* Not on a json_attr row: what it fetches is an HTML PAGE, and asking a page
   * for JSON can lose it — Hyogo's root answers `Accept: application/json`
   * with HTTP 500 (836 bytes, no attribute) and the bare request with the
   * 870 KB page (measured 2026-12-19). */
  if (s->mode == HP_JSON && !(s->json_attr && s->json_attr[0]) && !has_accept && nh < 7)
    hdrs[nh++] = "Accept: application/json";
  if (body && !has_ctype && nh < 7)
    /* A form row submits what the form does (hpengine.h form_url). */
    hdrs[nh++] = s->content_type ? s->content_type
               : (s->form_url && s->form_url[0])
                 ? "Content-Type: application/x-www-form-urlencoded"
                 : "Content-Type: application/json";
  hdrs[nh] = NULL;

  /* ── the search FORM, read before the search is sent ────────────────────
   * hpengine.h `form_url`: GET the form page on this run's session client,
   * read its inputs into {form…}, then expand url and body again — they were
   * expanded above with no form, so their {form…} tokens are still literal.
   * A form that cannot be read has filed its own fetch failure. */
  if (s->form_url && s->form_url[0]) {
    if (hp_form_hop(s, ctx, sink, &vars, hdrs) != 0) {
      for (int i = 0; i < nh; i++) free(hdr_store[i]);
      free(url);
      free(body);
      hp_vars_free(&vars);
      return -1;
    }
    char *u2 = hp_expand(s->url, &vars, NULL, NULL);
    if (u2) { free(url); url = u2; }
    if (s->post_body) {
      char *b2 = hp_expand_ctx(s->post_body, &vars, NULL, NULL, HP_CTX_BODY);
      if (b2) { free(body); body = b2; }
    }
    /* A header naming {form:…} (an anti-forgery token sent as a header). */
    for (int k = 0; k < nh_row; k++) {
      const char *ht = s->headers[hdr_src[k]];
      if (!strstr(ht, "{form") || !hdr_store[k]) continue;
      char *h2 = hp_expand_ctx(ht, &vars, NULL, NULL, HP_CTX_HDR);
      if (h2) { free(hdr_store[k]); hdr_store[k] = h2; hdrs[k] = h2; }
    }
  }

  /* ── the data URL may be PUBLISHED, not fixed ───────────────────────────
   *
   * See `index_url` in hpengine.h. Resolved here, before `st` is built and
   * before the walk, so everything downstream — including st.url, which the
   * shape notices quote — sees the URL actually fetched. One extra request.
   *
   * The row's own headers go with it: the index lives on the same host as the
   * data, so whatever the row needs to be served (a UA, an Accept-Language)
   * applies to both. */
  if (s->index_url && s->index_url[0] && s->index_href_must && s->index_href_must[0]) {
    http_response ir = {0};
    int irc = http_request(ctx->http, "GET", s->index_url, hdrs, NULL, 0,
                           s->timeout_ms > 0 ? s->timeout_ms : HP_HTTP_TIMEOUT,
                           1, &ir);
    char *found = NULL;
    if (irc == 0 && http_status_complete(&ir) && ir.body) {
      html_anchor a;
      for (const char *p = html_anchor_next(ir.body, &a); p;
           p = html_anchor_next(p, &a)) {
        if (!a.href || !a.href_len) continue;
        char href[2048];
        size_t hn = a.href_len < sizeof href - 1 ? a.href_len : sizeof href - 1;
        memcpy(href, a.href, hn);
        href[hn] = 0;
        if (!strstr(href, s->index_href_must)) continue;
        if (s->index_capture && s->index_capture[0]) {
          /* The edition, not a URL: see index_capture in hpengine.h. */
          const char *c = strstr(href, s->index_capture);
          if (!c) continue;
          c += strlen(s->index_capture);
          size_t cn = strspn(c, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
          if (!cn) continue;
          found = malloc(cn + 1);
          if (found) { memcpy(found, c, cn); found[cn] = 0; }
          break;
        }
        char abs[2048];
        hp_url_resolve(s->index_url, href, abs, sizeof abs);  /* RFC 3986 §5.2 */
        found = hp_dup(abs);
        break;
      }
    } else {
      fprintf(stderr, "[hp:%s] index %.*s%s: rc=%d status=%ld\n",
              s->id, HP_LOGURL(s->index_url), irc, ir.status);
    }
    http_response_free(&ir);
    if (!found) {
      /* Honest failure, naming the pattern that matched nothing. Falling back
       * to the declared `url` would re-fetch a stamp that is already stale —
       * exactly the silent staleness this opt exists to end. Unwound the same
       * way the normal exit below does. */
      fprintf(stderr, "[hp:%s] index %.*s%s: no href containing \"%s\" — no data "
                      "URL to fetch\n", s->id, HP_LOGURL(s->index_url), s->index_href_must);
      for (int i = 0; i < nh; i++) free(hdr_store[i]);
      free(url);
      free(body);
      hp_vars_free(&vars);
      return -1;
    }
    fprintf(stderr, "[hp:%s] index %.*s%s -> %.*s%s\n", s->id, HP_LOGURL(s->index_url),
            HP_LOGURL(found));
    if (s->index_capture && s->index_capture[0]) {
      /* `url` and `body` were expanded before the edition was known, so their
       * {idx} is still literal; expand just that token now. */
      vars.idx = found;
      char *u2 = hp_str_replace_tok(url, "{idx}", found);
      if (u2) { free(url); url = u2; }
      if (body) {
        char *b2 = hp_str_replace_tok(body, "{idx}", found);
        if (b2) { free(body); body = b2; }
      }
    } else {
      free(url);
      url = found;
    }
  }

  /* ── the page walk ──────────────────────────────────────────────────────
   * A paged endpoint read once has silently discarded every page after the
   * first, which is exactly what the exhaustive-use rule forbids. When a row
   * declares next_path or page_param we keep going until the upstream stops
   * producing records (or the page ceiling bites, which is stamped, not
   * silent). Rows that declare no paging do exactly one request, as before. */
  int out = 0, hard_error = 0;
  /* A LATER page that did not deliver its records, judged by
   * pw_later_page_cut(): either the upstream's end of data (silent, as it
   * should be) or a walk cut short, which is disclosed with the status, the
   * page and the URL that failed. It used to be cut short only on 429/5xx; a
   * 304, a 403, an unreadable body or a deep-paging 400 ended the walk with
   * rc=0 and no notice, indistinguishable from a complete collection. */
  int failed_midwalk = 0;
  /* The walk ended on a stop that is NOT the upstream's own end of data for
   * certain: a later page refused with no short page before it and no stated
   * total that the walk reached (ruled end of data, but with no evidence), or
   * a repeated page after a FULL page (the
   * page parameter ignored). Disclosed as before; and a snapshot row does
   * not supersede on it, because deleting the previous edition needs a
   * whole read (audit 2026-12-12: these stops set none of the guards). */
  int snap_unsure = 0;
  long failed_status = 0;           /* -1 = transport failure */
  int failed_unreadable = 0;        /* the failing page was a 200 we could not read */
  int failed_page = 0;              /* 1-based page that failed */
  char *failed_url = NULL;          /* the URL it was asked at */
  /* The headers a LATER page is sent with: the row's own, minus any
   * conditional header (see hp_header_is_conditional). `nocache_hdrs` adds
   * Cache-Control/Pragma for the one retry a 304 to an unconditional request
   * earns — it asks every cache on the path to go back to the origin. */
  const char *later_hdrs[12], *nocache_hdrs[14];
  int first_conditional = 0;
  {
    int nl = 0, has_cc = 0;
    for (int i = 0; i < nh; i++) {
      if (hp_header_is_conditional(hdrs[i])) { first_conditional = 1; continue; }
      if (!strncasecmp(hdrs[i], "Cache-Control:", 14)) has_cc = 1;
      later_hdrs[nl++] = hdrs[i];
    }
    later_hdrs[nl] = NULL;
    int nn = 0;
    for (int i = 0; i < nl; i++) nocache_hdrs[nn++] = later_hdrs[i];
    if (!has_cc) {
      nocache_hdrs[nn++] = "Cache-Control: no-cache";
      nocache_hdrs[nn++] = "Pragma: no-cache";
    }
    nocache_hdrs[nn] = NULL;
  }
  /* Detail hops (see hp_run_state.detail_hdrs): later_hdrs without the
   * content type the ENGINE added for a POST body, plus the JSON Accept the
   * hop's parser needs. A Content-Type the ROW declares is kept: some servers
   * demand it on a bodiless GET — PY_AIP's /detalle answers HTTP 500 without
   * `Content-Type: application/json` — and the 2026-10-12 merge that dropped
   * every Content-Type turned all of that row's hops into 500s. */
  const char *detail_hdrs[13];
  {
    int nd = 0;
    for (int i = 0; later_hdrs[i]; i++) {
      if (body && !has_ctype && !strncasecmp(later_hdrs[i], "Content-Type:", 13))
        continue;
      detail_hdrs[nd++] = later_hdrs[i];
    }
    if (!has_accept && s->mode != HP_JSON) detail_hdrs[nd++] = "Accept: application/json";
    detail_hdrs[nd] = NULL;
  }
  /* $JO_PAGE_MAX is the operator's brake and reaches a row that declares its
   * own ceiling too — see jo_page_max_for() in lib/pagewalk.c for why this
   * used to read `s->page_max > 0 ? s->page_max : jo_page_max(NULL)` and what
   * that cost. */
  int page_max = pw_page_ceiling(NULL, s->page_max);
  /* A `{page}` token left in the URL after entity expansion is path-segment
   * paging: the upstream numbers its pages in the path (kanpou.ai's
   * /tosan/p/N), which no query parameter can express. hp_expand leaves an
   * unknown token verbatim, so it survives to here untouched. */
  /* Extended 2026-10-06 to the POST body and to record offsets: {page},
   * {offset}, {offset1}, {offset_end} and {size} are re-expanded for every
   * page, in the url AND the body. EPA Envirofacts pages as rows/0:999 in the
   * path; flk.npc.gov.cn and CNINFO read the page only from a POST body; and
   * four pivots (USAspending x2, TED, NIH RePORTER) carried `"page":1` in a
   * body nothing could advance, so they fetched page 1 and nothing else. */
  int path_paged = hp_has_page_token(url) || hp_has_page_token(body);
  if (path_paged && s->page_param)
    fprintf(stderr, "[hp:%s] both {page} and page_param declared — {page} "
            "wins; the row should declare one\n", s->id);
  int paged = (s->next_path || s->page_param || path_paged) ? 1 : 0;
  /* page_walk: the row declared no paging of its own and asked to be walked
   * on the upstream's evidence, exactly as its VJSON form was. A row that
   * declares its own paging keeps it — the declaration names this upstream. */
  int page_walk = !paged && s->page_walk && s->mode == HP_JSON;
  if (page_walk && s->page_max <= 0) page_max = pw_page_ceiling("JO_JSONLIST_PAGE_MAX", s->page_max);
  if (!paged && !page_walk) page_max = 1;
  int pw_stuck = 0;       /* the walk could not continue past a full page */
  int pw_repeat = 0;      /* the server's next link pointed at this page  */

  hp_run_state st = { .s = s, .ctx = ctx, .sink = sink, .vars = &vars,
                      .detail_hdrs = detail_hdrs, .home_url = url,
                      .url = url, .emitted = 0,
                      .deep_left = hp_detail_budget(s),
                      .pw = page_walk, .declared_total = -1,
                      .rec_guard = (paged || page_walk) && s->mode == HP_JSON };
  int page_start = s->page_start;
  /* Is the page parameter a RECORD OFFSET? Matched case-insensitively: this
   * used to be strstr(…, "offset"), so ArcGIS's `resultOffset` (126 rows) and
   * `Start` (48) were not recognised as offsets at all. */
  int offset_named = s->page_param &&
                     (hp_icontains(s->page_param, "offset") ||
                      hp_icontains(s->page_param, "start") ||
                      hp_icontains(s->page_param, "skip"));
  /* An unset page_start (0) is resolved here, two different ways.
   *
   * OFFSET parameters start where the URL itself starts. The first request is
   * the URL verbatim, so if it binds `resultOffset=0` the walk is at record 0,
   * and the next page must be 0 + step. This used to coerce page_start to 1 for
   * every offset parameter not spelled with a lowercase "offset" — `start`,
   * `$skip`, `startIndex`, `resultOffset` — so a 0-based walk asked for 0, then
   * step+1, 2·step+1 …: ONE RECORD LOST AT EVERY PAGE BOUNDARY, every page
   * otherwise full, the run green. Found 2026-09-14 by replaying an ArcGIS
   * row's offsets (0, 1001, 2001) against its upstream. Reading the URL's own
   * value is right for 0-based APIs AND for 1-based ones (`startIndex=1` still
   * starts at 1), and a URL that binds no value starts at 0: at worst one
   * byte-identical overlap on a 1-based API, which the sink dedupes, never a
   * hole.
   *
   * PAGE-NUMBER parameters keep the old rule: coerce to 1 unless the row
   * declared the API 0-based. Without that exemption a 0-based API gets its
   * first extra page computed as page_start(1) + 0 + 1 = 2, and page 1 is never
   * fetched. (Page numbers are NOT read from the URL: many 1-based servers
   * answer page=0 as page 1, and the repeat detector would then stop the walk.) */
  if (!page_start && !s->page_zero_based && !path_paged && offset_named) {
    long v0 = 0;
    if (hp_url_num_param(url, s->page_param, &v0) && v0 > 0 && v0 < 100000000L)
      page_start = (int)v0;
  } else if (!page_start && !s->page_zero_based &&
             (s->page_param || path_paged)) {
    page_start = 1;
  }

  /* A page_walk row plans against the URL that is actually fetched, as
   * jsonlist_emit_paged does: http_request applies an operator-approved
   * override on the way out, and a cursor that exists only in the overridden
   * URL can only be advanced from it. Applying it twice is a no-op. */
  long tmpl_step = s->page_size > 0 ? s->page_size : 0;  /* {offset} stride */
  char *page_body = NULL;             /* the body for THIS page, when paged */
  /* Does this row read its collection over a CYCLE (hpengine.h's page_resume)?
   * Decided once, here, so the reasons are in one place and each refusal says
   * which one applied rather than silently doing nothing. */
  int resume_on = 0;
  if (s->page_resume) {
    if (window_on)
      /* One row, one reading position. The window is the OUTER axis — it
       * decides which slice of the collection exists at all — so it owns the
       * token, and a page position inside a window the next run will not read
       * again is meaningless. A window too wide to read in one ceiling still
       * discloses what it did not reach; the remedy there is a narrower
       * window_days, and the notice names the window so that is actionable. */
      fprintf(stderr, "[hp:%s] page_resume ignored: window_days owns this row's "
                      "reading position (narrow window_days if a window does "
                      "not fit in one walk)\n", s->id);
    else if (!paged && !page_walk)
      fprintf(stderr, "[hp:%s] page_resume on a row that declares no paging — "
                      "one request has nowhere to resume from; ignored\n", s->id);
    else if (ctx->entity && ctx->entity[0])
      fprintf(stderr, "[hp:%s] page_resume ignored for the entity run \"%s\": a "
                      "pivot answers from the start of that entity's results\n",
              s->id, ctx->entity);
    else if (datetok_moving_present(s->url) || datetok_moving_present(s->post_body))
      fprintf(stderr, "[hp:%s] page_resume with a {date…}/{ago…}/{epoch…} token — a "
                      "stored URL would pin one day forever; ignored\n", s->id);
    else if (path_paged)
      /* A {page}/{offset} token lives in the PATH or the body, so the position
       * cannot be read back out of a stored URL the way a query parameter can,
       * and without the number the walk would restart its arithmetic from
       * page_start and re-read what it just read. One registered row is this
       * shape; it keeps its ceiling until the token position is stored too. */
      fprintf(stderr, "[hp:%s] page_resume with a {page}/{offset} token is not "
                      "supported — the position is not readable from the URL; "
                      "ignored\n", s->id);
    else
      resume_on = 1;
  }
  /* WHERE THIS RUN'S DETAIL HOPS START (hpengine.h, detail_url). A row whose
   * budget runs out part-way used to start every run at record 0, so the same
   * head was deepened for ever and the tail never was (measured 2026-12-13:
   * vn-admin-districts 290 of 696 every run, ph-psgc-cities-municipalities
   * ~240 of 1,656). The position is `d=<record index>`, kept in the same
   * source_ctx resume_in / resume_out slot page_resume and window_days use —
   * and only when neither of them owns it: their runs each read a DIFFERENT
   * slice, so a record index carried from one slice to the next would name a
   * different record. Not on an entity run either, which answers from the
   * start of that entity's results (and the scheduler hands it no position).
   * A token of any other shape is not ours and reads as "start at 0". */
  int deep_rotate = s->detail_url && !(ctx->entity && ctx->entity[0]) &&
                    !resume_on && !window_on;
  int deep_from = 0;
  if (deep_rotate && ctx->resume_in && !strncmp(ctx->resume_in, "d=", 2)) {
    char *de = NULL;
    long dv = strtol(ctx->resume_in + 2, &de, 10);
    if (de && de != ctx->resume_in + 2 && !*de && dv > 0 && dv < INT_MAX)
      deep_from = (int)dv;
    if (deep_from)
      fprintf(stderr, "[hp:%s] detail hops start at record %d this run (the "
                      "previous run's budget stopped there)\n", s->id, deep_from);
  }
  st.deep_from = deep_from;
dated_restart:;
  char *page_url = strdup(page_walk ? url_override_apply(url) : url);
  if (path_paged) {
    vars.pg_set = 1;
    vars.pg_page = page_start;
    vars.pg_offset = 0;
    vars.pg_size = tmpl_step;
    free(page_url);
    page_url = hp_expand(url, &vars, NULL, NULL);
    if (hp_has_page_token(body)) page_body = hp_expand_ctx(body, &vars, NULL, NULL, HP_CTX_BODY);
  }
  /* Start where the previous run stopped. The token is a URL — the same URL
   * this engine would have requested next — so one stored string serves
   * page_param, {page}, next_path and page_walk alike, and no mechanism needs
   * its own arithmetic to be resumable.
   *
   * The host check is not paranoia about our own database: it is the rule that
   * a reading position can move us THROUGH a collection and never to a
   * different server. A token that fails it is dropped and the run starts from
   * the row's own URL, which is always safe. */
  int resumed_from_token = 0;
  /* A snapshot row's position is "s=<epoch> <url>": the instant its cycle
   * began, then the URL (hpengine.h's `snapshot`). Any other shape is a
   * position from before the row was a snapshot and starts a new cycle. */
  long long cycle_start = (long long)time(NULL);
  const char *resume_url = (resume_on && ctx->resume_in) ? ctx->resume_in : NULL;
  if (resume_url && s->snapshot) {
    char *sp = NULL;
    long long cs = 0;
    if (!strncmp(resume_url, "s=", 2) && (cs = strtoll(resume_url + 2, &sp, 10)) > 0 &&
        sp && *sp == ' ' && sp[1]) {
      resume_url = sp + 1;
      if (vars.idx && !strstr(resume_url, vars.idx)) {
        fprintf(stderr, "[hp:%s] stored position belongs to another edition "
                        "(not %s) — a new cycle starts\n", s->id, vars.idx);
        resume_url = NULL;
      } else {
        cycle_start = cs;
      }
    } else {
      resume_url = NULL;
    }
  }
  if (resume_on && resume_url && resume_url[0] && !vars.day_shift) {
    char *want = hp_host_of(url), *got = hp_host_of(resume_url);
    if (want && got && strcmp(want, got) == 0) {
      free(page_url);
      page_url = strdup(resume_url);
      resumed_from_token = 1;
      /* THE URL IS NOT ENOUGH ON ITS OWN for a page_param walk. The next page
       * is computed as page_start + (page+1)*step from the ROW's url, not from
       * the page just fetched — so a run resumed at `offset=4` with page_start
       * still 0 would ask for offset=2 next and walk BACKWARDS over ground it
       * had already covered, forever, with every page full and the run green.
       * The stored position carries the number; read it back. */
      long at = 0;
      if (s->page_param && hp_url_num_param(page_url, s->page_param, &at) &&
          at >= 0 && at < 1000000000L)
        page_start = (int)at;
      fprintf(stderr, "[hp:%s] resuming the walk at %.*s%s\n", s->id, HP_LOGURL(page_url));
    } else {
      fprintf(stderr, "[hp:%s] stored resume position is on host %s, not %s — "
                      "dropped; this run starts from the row's own URL\n",
              s->id, got ? got : "(none)", want ? want : "(none)");
    }
    free(want);
    free(got);
  }
  /* The first page's outcome, kept for the fetch-failure notice: 0 = never
   * asked, 200 = served, -1 = transport failure, otherwise the status. */
  long first_status = 0;
  int  first_nodata = 0;   /* page 1 was served and declared itself EMPTY */
  /* Page 1 arrived with HTTP 200 and was NOT the data: its body could not be
   * read in the row's mode, it was an error DOCUMENT (hp_json_error_doc), or
   * it was a ZIP whose first entry would not open. `first_status` is 200 for
   * all three, so nothing that keys on the status alone can see them. */
  int  first_unreadable = 0, first_errdoc = 0, first_zip_bad = 0;
  /* WHICH TLS failure, if page 1 failed at the transport level (open item
   * D1-bis). Captured here rather than read at notice time because
   * http_last_tls_cause() is the LAST attempt on this thread, and a detail hop
   * or a retry between the two would overwrite it. */
  int  first_tls = HTTP_TLS_NONE;
  unsigned long long prev_hash = 0;   /* previous page's body, for notice (d) */
  char *prev_url = NULL;              /* the page read before this one         */
  /* Page 1's record count, the yardstick for "was the previous page full?" in
   * the repeated-page diagnosis below, and the previous page's own count —
   * st.page_records is reset at the top of every page, so by the time the
   * repeat test runs it no longer holds the previous page's number. */
  int first_page_records = 0, prev_page_records = 0;
  /* The URL about to be fetched came from the upstream's own evidence that
   * more exists: a next link or cursor it published (next_path), or
   * jsonlist_next_page()'s decision for a page_walk row. */
  int next_evidence = 0;
  /* An upstream-supplied URL on ANOTHER host than the row's own (a next link,
   * a cursor spent through a "{v}" template, jsonlist's published link) is
   * followed WITHOUT the row's headers, body or key. Before, the walk sent the
   * row's Authorization header and POST body to whatever host the response
   * named. `xhost` is set where the next URL is chosen, below. */
  const char *xhost_hdrs[2] = { s->mode == HP_JSON && !(s->json_attr && s->json_attr[0])
                                  ? "Accept: application/json" : NULL, NULL };
  int xhost = 0;
  for (int page = 0; page < page_max && page_url; page++) {
    st.page = page + 1;
    st.url  = page_url;
    st.prev_url = prev_url;
    st.page_records = 0;
    st.unreadable = 0;

    /* Was the page before this one short or full? The yardstick is the
     * row's declared page size, else the size the row's own URL asks for,
     * else page 1's own count — which can only judge pages after the second
     * request, and was the only fallback until hp_url_declared_size() was
     * added, so both stayed 0 ("unknown") on the one request where the answer
     * matters most. See pw_later_page_cut(). */
    int prev_short = 0, prev_full = 0;
    if (page > 0) {
      int yard = s->page_size > 0 ? s->page_size
               : hp_url_declared_size(url) > 0 ? hp_url_declared_size(url)
               : page >= 2 ? first_page_records : 0;
      if (yard > 0) {
        prev_short = prev_page_records < yard;
        prev_full  = !prev_short;
      }
    }

    http_response hr = {0};
    if (page > 0 && s->page_delay_ms > 0) {        /* see hpengine.h */
      /* in slices: a cancelled walk must not sleep out its pacing */
      for (long left = s->page_delay_ms; left > 0 && !(ctx->cancel && *ctx->cancel); left -= 200)
        usleep((useconds_t)(left > 200 ? 200 : left) * 1000);
    }
    const char *req_body = xhost ? NULL : (page_body ? page_body : body);
    const char *const *req_hdrs = xhost ? xhost_hdrs : (page > 0 ? later_hdrs : hdrs);
    /* A later page gets five retries (0.25, 0.5, 1, 2, 4 s backoff on a 5xx,
     * a 429 or a dropped connection), not one: a 2,000-page walk that dies on
     * one transient 500 discards everything after it. Three (1.75 s) was not
     * enough: EPA's joined TRI walk met a 500 at row 440,000 that outlasted
     * them and answered 200 minutes later. The first page keeps one, so a dead
     * endpoint still fails fast. */
    int rc = http_request(ctx->http, req_body ? "POST" : "GET", page_url, req_hdrs,
                          req_body, req_body ? strlen(req_body) : 0,
                          s->timeout_ms > 0 ? s->timeout_ms : HP_HTTP_TIMEOUT,
                          page > 0 ? 5 : 1, &hr);
    /* 304 to a request that carried no condition is not the upstream's
     * answer: a cache on the path is answering for a page it never fetched.
     * One retry asks every cache to go back to the origin. */
    if (rc == 0 && hr.status == 304 && (page > 0 || !first_conditional)) {
      fprintf(stderr, "[hp:%s] page %d answered 304 to an unconditional request "
              "— retrying once with Cache-Control: no-cache\n", s->id, page + 1);
      http_response_free(&hr);
      hr = (http_response){0};
      rc = http_request(ctx->http, req_body ? "POST" : "GET", page_url,
                        xhost ? xhost_hdrs : nocache_hdrs,
                        req_body, req_body ? strlen(req_body) : 0,
                        s->timeout_ms > 0 ? s->timeout_ms : HP_HTTP_TIMEOUT,
                        1, &hr);
    }
    if (page == 0 && rc == 0) {
      /* Who answered page 1, read here — a detail hop inside the mode driver
       * overwrites it. "www." alone is not another host. */
      const char *eff = http_last_effective_host();
      char *want = hp_host_of(page_url);
      const char *e2 = eff && !strncmp(eff, "www.", 4) ? eff + 4 : eff;
      const char *w2 = want && !strncmp(want, "www.", 4) ? want + 4 : want;
      if (e2 && *e2 && w2 && *w2 && strcasecmp(e2, w2) != 0)
        snprintf(st.sh_redirect_host, sizeof st.sh_redirect_host, "%s", eff);
      free(want);
    }
    /* 200, or a 206 that is not a byte-range slice: Hub'Eau answers every
     * page of a multi-page result 206 to a GET that sent no Range (measured
     * 2026-12-22, http_status_complete() in core/httpclient.h). The body is
     * still judged below — a 206 that is not the feed is a failed fetch. */
    if (rc != 0 || !http_status_complete(&hr) || !hr.body) {
      long fst = rc != 0 ? -1 : hr.status;
      if (rc != 0) fprintf(stderr, "[hp:%s] transport failure %.*s%s\n", s->id, HP_LOGURL(page_url));
      else         fprintf(stderr, "[hp:%s] status=%ld %.*s%s\n", s->id, hr.status, HP_LOGURL(page_url));
      /* A dated row whose first page is a 4xx (today's file not published
       * yet, a holiday) steps its date back — see date_back in hpengine.h. */
      if (page == 0 && dated && vars.day_shift < s->date_back &&
          fst >= 400 && fst < 500) {
        http_response_free(&hr);
        goto date_step_back;
      }
      /* Page 1: a dead endpoint is a hard error; a 304 nobody asked for is
       * one too (the source was not actually checked); anything else is the
       * honest empty it always was. */
      /* Page 1's outcome, for the fetch-failure notice: main's machinery
       * below is about a LATER page cutting a walk short, which is a different
       * finding from a run that brought back nothing at all. */
      if (page == 0) {
        first_status = fst;
        if (fst < 0) first_tls = http_last_tls_cause();
        /* hp_status_is_declared_empty(): the upstream said "nothing matched"
         * in its own words. The request WAS served; it held no records. */
        first_nodata = hp_status_is_declared_empty(fst, hr.body);
        /* The row's own no-results text on a "not found" status (empty_when:
         * some search pages answer "no results" with a 404). */
        if (!first_nodata && s->empty_when && (fst == 404 || fst == 410) &&
            hr.body) {
          char *u8 = hp_body_to_utf8(s, page_url, hr.body, hr.body_len);
          first_nodata = hp_body_says_empty_ok(s->empty_when,
                                              u8 ? u8 : hr.body, fst);
          free(u8);
        }
        if (first_nodata)
          fprintf(stderr, "[hp:%s] the upstream answered HTTP %ld with its own "
                  "no-data wording: an EMPTY result, not a refusal\n", s->id, fst);
        /* THE WORDS TEST RAN ONLY ON A NON-PARSING 200, AND A WALL DOES NOT
         * ALWAYS PICK THAT STATUS. hp_body_refusal() reached all five mode
         * drivers on 2026-11-05, which fixed WHERE it runs and left WHEN:
         * every caller is a 2xx whose body would not parse. A 403 never got
         * the test at all, so its remedy came from the status alone — "check
         * whether the row needs a credential (key_env) or a User-Agent it is
         * not sending".
         *
         * Measured 2026-11-11 against the 738 rows whose fetch-failure record
         * carried exactly that remedy (docs/refused-403-sample-2026-11-11.tsv):
         * they sit on 555 hosts, 40 were sampled across the whole of
         * core/host_agents.def's own agent ladder — the engine agent, the
         * agent without "collector", a bare JapanOSINT/1.0, the compat prefix
         * — and **not one host was recovered by any rung**. Of the 27 that
         * refuse every agent, **22 answer 403 with a CLOUDFLARE CHALLENGE**
         * (`cf-mitigated: challenge`, `<title>Just a moment...</title>`), one
         * is a 1005 ASN block and only 4 are a plain server-level 403. So the
         * remedy the record gave was wrong for 23 of 27, and the row had
         * already tried the agent it was being told to try.
         *
         * So the test runs on a refusing status too. It cannot change an
         * honest empty: a declared no-data reply is settled above and keeps
         * its own path, and a body with none of the words sets no flag, which
         * leaves the status-based arms exactly as they were (hptest 60d). */
        if (!first_nodata && fst >= 400)
          hp_body_refusal_at(&st, hr.body, fst);
        /* A refusal whose body names a CREDENTIAL (OpenAlex's 429 says "no API
         * key"): a key lifts it and a hostgate gap cannot. */
        if ((fst == 401 || fst == 403 || fst == 429) && !first_nodata && hr.body)
          st.refusal_wants_key = hp_body_wants_key(hr.body);
      }
      if (page == 0 && (fst < 0 || fst >= 500 || (fst == 304 && !first_conditional)))
        hard_error = 1;
      /* A later page: pw_later_page_cut() rules end-of-data vs cut short.
       * 403 counts as cut short — NFRA's penalty registers (32,938 and 41,797
       * notices) met a burst-403 WAF on page 41 and page 6 and used to report
       * "emitted 800 of 800 available", rc=0 (batch 40, 2026-10-03). */
      if (page > 0) {
        if (pw_later_page_cut(fst, prev_short, prev_full, next_evidence,
                              st.declared_total, (long)st.available)) {
          failed_midwalk = 1;
          failed_status = fst;
          failed_page = page + 1;
          failed_url = strdup(page_url);
        } else {
          fprintf(stderr, "[hp:%s] page %d answered %ld after %s — end of data, "
                  "not a failed walk\n", s->id, page + 1, fst,
                  prev_short ? "a short page" : "no evidence of more");
          if (!prev_short && st.declared_total < 0) snap_unsure = 1;
        }
      }
      http_response_free(&hr);
      break;
    }
    /* Shape notice (d): the same bytes as the previous page. A server that
     * ignores the page parameter re-serves page 1 with HTTP 200, and the walk
     * used to parse it again and again up to the ceiling — every record
     * re-emitted onto its own uid, every real later page never asked for, and
     * the run looking perfectly healthy (known-issue #54: 86 rows). Identical
     * bytes cannot hold a new record, so the walk stops here and says so. */
    /* Not for a page_walk row: its repeat test is on the RECORDS (hp_run_json),
     * which also sees a repeat under a changing envelope, and which must be
     * allowed to see the page-1 probe come back byte-identical to an implicit
     * first page — that is how a 1-based API is recognised, not a stop. */
    unsigned long long bh = pw_text_hash(hr.body);
    if (page > 0 && bh == prev_hash && !page_walk) {
      /* Identical bytes always stop the walk — they cannot hold a new record —
       * but the DIAGNOSIS depends on how this row pages, and getting it wrong
       * is how a notice stops being read.
       *
       * "The parameter is being ignored" describes a server re-serving page 1
       * for a client-incremented page/offset, and the tell is that the page
       * before it came back FULL: a server that ignores the parameter keeps
       * handing over the same full first page. A row whose cursor comes out of
       * its own records instead (next_path) and whose previous page was SHORT
       * has simply reached the end of the feed — and for an INCLUSIVE cursor
       * that is the normal, every-run ending, because the last record of the
       * final page is the cursor that asks for the final page again.
       * index.golang.org is exactly that, so the old wording filed a
       * page-param-ignored notice on every single hourly run of a row that was
       * working perfectly. A notice that cries wolf on every run is one nobody
       * reads when something real happens. */
      int client_paged = (s->page_param != NULL) || path_paged;
      int prev_was_full = first_page_records > 0 &&
                          prev_page_records >= first_page_records;
      if (client_paged || prev_was_full) {
        if (!prev_short) snap_unsure = 1;
        st.sh_repeat_page    = page + 1;
        st.sh_repeat_skipped = page_max - (page + 1);
        st.sh_repeat_after_short = prev_short;
        fprintf(stderr, "[hp:%s] page %d is byte-identical to page %d — %s, "
                "stopping the walk\n", s->id, page + 1, page,
                prev_short ? "and page 1 came back short, so this is most "
                             "likely the end of the feed"
                           : "the page parameter is being ignored");
      } else {
        fprintf(stderr, "[hp:%s] page %d repeats page %d after a short page — "
                "end of feed, stopping the walk\n", s->id, page + 1, page);
      }
      http_response_free(&hr);
      break;
    }
    prev_hash = bh;
    /* Transcode BEFORE the parse, not after: a Shift_JIS title that has already
     * been through the JSON/XML/CSV reader is bytes nobody can recover a string
     * from, and the record would be stored as mojibake. */
    /* An .xlsx is a zip, not text: it must bypass the transcode and be handed
     * to the converter with its byte length, never strlen. */
    /* A ZIP body is inflated BEFORE anything reads it as text. Feeds do
     * distribute a single CSV inside an archive — the IRS Publication 78 file
     * moved to .zip and its old .txt path now 404s — and §6 of
     * docs/sweep-and-repair-2026-09-15.md lists "zip-only distributions
     * unreachable" as a standing engine limit. lib/zipread.c already exists for
     * gdelt-events; this is the same call one layer up, so any HP_CSV / HP_JSON
     * / HP_XML row can read one.
     *
     * HP_XLSX is excluded deliberately: an .xlsx IS a zip, and xlsx_to_csv
     * wants the archive itself, not its first member.
     *
     * Only the FIRST entry is read. An archive holding more is a discard, so a
     * second local-file-header signature is recorded and disclosed as a shape
     * notice rather than passed over in silence (house rule 2). */
    char *unz = NULL;
    const char *rawb = hr.body; size_t rawlen = hr.body_len;
    int zip_body = s->mode != HP_XLSX && hr.body_len >= 4 &&
                   memcmp(hr.body, "PK\x03\x04", 4) == 0;
    /* ── An archive whose ENTRIES ARE THE COLLECTION.
     *
     * The single-entry read below is right for a GDELT export (one ZIP, one
     * CSV) and wrong for a publisher who ships one file PER RECORD: the
     * Assemblée nationale's written questions are 19,165 JSON files in one
     * 50 MB ZIP, so reading the first entry is 19,164 records dropped at a
     * seam. The shape notice has been telling us so ("if the other members
     * carry records too, this row needs a named-entry read or one row per
     * member") — and neither of those remedies scales to 19,165 members.
     *
     * Each entry is parsed on its own, so the record keys, the collision guard
     * and the detail budget all behave as they do for one body; the records of
     * every entry land in ONE page, so the guard sees the whole archive. An
     * entry that will not inflate costs its records and is disclosed by name
     * rather than skipped. */
    if (zip_body && s->zip_all_entries && s->mode != HP_JSON &&
        s->mode != HP_NDJSON) {
      /* REFUSED LOUDLY rather than read as JSON anyway. Concatenating CSV
       * members would read the second member's header as a record (that is
       * xlsx_sheet_all's job, per sheet), and a row that declared this on the
       * wrong mode would otherwise emit nothing with rc=0 — the invisible
       * nothing rule 1 is about. */
      fprintf(stderr, "[hp:%s] zip_all_entries is HP_JSON/HP_NDJSON only; this "
                      "row declares another mode and reads NOTHING. Either "
                      "drop the flag (the first member is read) or convert the "
                      "row.\n", s->id);
      if (page == 0) hard_error = 1;
      http_response_free(&hr);
      break;
    }
    if (zip_body && s->zip_all_entries) {
      /* ONE walk of the central directory (zip_iter), not zip_entry_at(i) per
       * member, which restarts from entry 0 each time: 19,165 members was 183
       * million directory-record parses. ZIP64 archives (>65,535 members, or
       * members past 4 GiB) are read through the ZIP64 records; whatever the
       * directory declares and the walk could not reach is counted as
       * unreadable and disclosed below, never skipped silently. */
      zip_iter zit;
      int zi = 0;
      long long nent_walked = 0;
      if (zip_iter_open(&zit, hr.body, hr.body_len) == 0) {
        char zname[512]; size_t zn = 0; char *one = NULL; int zrc;
        while ((zrc = zip_iter_next(&zit, zname, sizeof zname, &one, &zn)) != 0) {
          zi = (int)(zit.walked - 1);
          nent_walked++;
          if (zrc < 0 || !one) {
            st.sh_zip_entries_failed++;
            size_t w = strlen(st.sh_zip_failed);
            if (w + 24 < sizeof st.sh_zip_failed)
              snprintf(st.sh_zip_failed + w, sizeof st.sh_zip_failed - w,
                       "%s#%d", w ? "; " : "", zi);
            continue;
          }
          /* A member that is a directory entry, or empty, is not a record. */
          if (zn == 0 || zname[strlen(zname) - 1] == '/') { free(one); continue; }
          char *eutf8 = hp_body_to_utf8(s, page_url, one, zn);
          const char *eb = eutf8 ? eutf8 : one;
          if (s->mode == HP_NDJSON) hp_run_ndjson(&st, eb);
          else                      hp_run_json(&st, eb);
          free(eutf8);
          free(one);
        }
        if (zit.declared > (unsigned long long)nent_walked) {
          /* The directory declared more members than it could be walked to:
           * those are unread, and said so (the failed list names where the
           * walk stopped). */
          long long missing = (long long)(zit.declared - (unsigned long long)nent_walked);
          st.sh_zip_entries_failed += (int)(missing > 0x7fffffff ? 0x7fffffff : missing);
          size_t w = strlen(st.sh_zip_failed);
          if (w + 40 < sizeof st.sh_zip_failed)
            snprintf(st.sh_zip_failed + w, sizeof st.sh_zip_failed - w,
                     "%s#%lld+ (directory not walkable)", w ? "; " : "", nent_walked);
        }
        nent_walked = nent_walked > (long long)zit.declared ? nent_walked : (long long)zit.declared;
      } else {
        fprintf(stderr, "[hp:%s] body is a ZIP but its central directory could not "
                        "be read (truncated or not an archive); zip_all_entries "
                        "reads NOTHING\n", s->id);
        if (page == 0) hard_error = 1;
      }
      int nent = nent_walked > 0x7fffffff ? 0x7fffffff : (int)nent_walked;
      st.sh_zip_entries = nent > 0 ? nent : 0;
      if (nent > 0 && st.sh_zip_entries_failed >= nent && page == 0) hard_error = 1;
      out = st.emitted;
      free(unz);
      http_response_free(&hr);
      if (page == 0) { first_page_records = st.page_records; first_status = 200; }
      prev_page_records = st.page_records;
      break;      /* one archive is one page; nothing here pages */
    }
    if (zip_body) {
      size_t unz_len = 0;
      unz = zip_first_entry(hr.body, hr.body_len, &unz_len);
      if (unz) {
        rawb = unz; rawlen = unz_len;
        /* The archive's OWN entry count, from its end-of-central-directory
         * record. This used to search the body for another "PK\3\4", and
         * those four bytes occur inside deflated data as readily as anywhere
         * else, so a one-entry archive could be disclosed as holding more. */
        if (zip_entry_count(hr.body, hr.body_len) > 1) st.sh_zip_extra = 1;
      } else {
        fprintf(stderr, "[hp:%s] body is a ZIP but its first entry could not be "
                        "inflated (unsupported compression or malformed)\n", s->id);
      }
    }
    /* A ZIP whose first entry would not open is a body we could not read. The
     * raw `PK..` bytes used to go on to the mode driver as text, where a CSV
     * row parsed archive bytes and a JSON row filed a shape notice about a
     * document that was never a document. */
    int zip_bad = zip_body && !unz;
    /* What this page's parse files, so empty_when can take it back below. */
    hp_empty_snap ew_snap;
    hp_empty_snap_take(&st, &ew_snap);
    int ew_before = st.emitted;
    char *utf8 = s->mode == HP_XLSX || zip_bad ? NULL
               : hp_body_to_utf8(s, page_url, rawb, rawlen);
    const char *pbody = utf8 ? utf8 : rawb;
    char *xcsv = NULL;
    /* A page served where a feed was expected: not parsed in the row's mode at
     * all, and flagged so a first-page run files the fetch-failure notice
     * (rate-limit / bot-wall named from the page's own words). */
    int html_for_feed = !zip_body &&
        (s->mode == HP_XML || s->mode == HP_CSV || s->mode == HP_NDJSON ||
         s->mode == HP_RECJAR) &&
        hp_body_is_html(pbody);
    if (zip_bad) {
      st.unreadable = 1;
      if (page == 0) first_zip_bad = 1;
    } else if (html_for_feed) {
      hp_body_refusal(&st, pbody);          /* main's one word test (all five shapes) */
      st.unreadable = 1;
      {
        char what[96];
        snprintf(what, sizeof what, "the body is an HTML document, not a %s feed",
                 s->mode == HP_XML ? "XML" : s->mode == HP_CSV ? "CSV"
                 : s->mode == HP_RECJAR ? "record-jar" : "NDJSON");
        hp_unreadable_log(&st, what);       /* the one `unreadable body:` phrase */
      }
      out = st.emitted;
    } else
    switch (s->mode) {
      case HP_HTML:
        out = (s->string_path && s->string_path[0]) ? hp_run_html_in_json(&st, pbody)
                                                    : hp_run_html(&st, pbody);
        break;
      case HP_CSV:  out = hp_run_csv(&st, pbody);  break;
      case HP_XML:  out = hp_run_xml(&st, pbody);  break;
      case HP_RECJAR: out = hp_run_recjar(&st, pbody); break;
      case HP_NDJSON: out = hp_run_ndjson(&st, pbody); break;
      case HP_XLSX: {
        char xerr[256]; size_t xn = 0;
        if (s->xlsx_sheet_all) {
          /* Every sheet, each with its own header. One fetch bought the whole
           * workbook; reading one sheet of it is a discard at a seam.
           *
           * The sheet COUNT comes from the workbook rather than from walking
           * the index until an error: xlsx_to_csv's out-of-range message and
           * its "this sheet is unreadable" message are both failures, and
           * telling them apart by their wording would make the end of the
           * workbook and a lost month of records the same event. */
          char nerr[256];
          char *names = xlsx_sheet_names(hr.body, hr.body_len, nerr, sizeof nerr);
          if (!names) {
            fprintf(stderr, "[hp] %s: xlsx: %s\n", s->id, nerr);
            if (page == 0) hard_error = 1;
            break;
          }
          int nsheets = 1;
          for (const char *p = names; *p; p++) if (*p == '\n') nsheets++;
          st.sh_xlsx_sheets = nsheets;
          for (int si = 0; si < nsheets; si++) {
            char *one = NULL; size_t onen = 0;
            if (xlsx_to_csv(hr.body, hr.body_len, si, NULL,
                            &one, &onen, xerr, sizeof xerr) != 0) {
              st.sh_xlsx_sheets_failed++;
              size_t w = strlen(st.sh_xlsx_failed);
              /* The reason is bounded explicitly: xlsx_to_csv's "sheet 'x' not
               * found (have: …)" lists every sheet name and is as long as this
               * whole field on a workbook with a dozen months in it. */
              if (w + 24 < sizeof st.sh_xlsx_failed)
                snprintf(st.sh_xlsx_failed + w, sizeof st.sh_xlsx_failed - w,
                         "%s#%d: %.180s", w ? "; " : "", si, xerr);
              fprintf(stderr, "[hp] %s: xlsx sheet %d of %d: %s\n",
                      s->id, si, nsheets, xerr);
              continue;
            }
            hp_run_csv(&st, one);
            free(one);
          }
          free(names);
          /* No sheet read at all is the single-sheet path's honest failure,
           * not a run that emitted nothing. */
          if (st.sh_xlsx_sheets_failed >= nsheets && page == 0) hard_error = 1;
          break;
        }
        if (xlsx_to_csv(hr.body, hr.body_len, s->xlsx_sheet_index, s->xlsx_sheet,
                        &xcsv, &xn, xerr, sizeof xerr) != 0) {
          /* Honest failure: an error line and no records, never a partial sheet.
           * `out = -1` here was NOT that failure — `out = st.emitted` below
           * overwrites every mode driver's return, deliberately, so that a
           * later page's failure cannot erase the earlier pages' count. So a
           * workbook that would not convert at all reported rc=0 records=0,
           * which is the invisible nothing rule 1 is about. The run's own
           * error flag is what survives. */
          fprintf(stderr, "[hp] %s: xlsx: %s\n", s->id, xerr);
          if (page == 0) hard_error = 1;
          break;
        }
        /* csv_skip_lines / csv_comment / title_keys apply to the converted text. */
        out = hp_run_csv(&st, xcsv);
        break;
      }
      case HP_JSON:
      default:      out = hp_run_json(&st, pbody); break;
    }
    /* empty_when: a page that emitted nothing and says, in the row's declared
     * words, that nothing matched is an honest empty — whatever its parse
     * filed is put back (hp_body_says_empty). */
    if (s->empty_when && s->mode != HP_XLSX && !zip_bad &&
        st.emitted == ew_before &&
        hp_body_says_empty_ok(s->empty_when, pbody, 200)) {
      hp_empty_snap_put(&st, &ew_snap);
      fprintf(stderr, "[hp:%s] page %d carries the upstream's own no-results "
              "text (empty_when): an EMPTY result, not drift or a refusal\n",
              s->id, page + 1);
    }
    free(xcsv);
    free(utf8);
    /* The run's running total, whatever the mode driver returned: an early
     * exit inside one (an unreadable page, a CSV that parsed to nothing)
     * returned 0, and a LATER page doing that rewrote `out` — the run line
     * and the truncation notice then said 0 records were used while the sink
     * held every record of the earlier pages. */
    out = st.emitted;
    /* The inflated ZIP entry — as large as the archive makes it ($JO_ZIP_MAX_OUT bounds it when set), and it
     * was never freed: 30 runs of a row serving a 2 MB entry held 60 MB. */
    free(unz);
    http_response_free(&hr);
    /* Page 1's size, for the repeated-page diagnosis. Captured after the parse
     * because only the parse knows how many records the page held. */
    if (page == 0) {
      first_page_records = st.page_records; first_status = 200;
      first_unreadable = st.unreadable;
      first_errdoc = st.upstream_error;
    }
    prev_page_records = st.page_records;

    /* The records guard in hp_run_json found this page repeating the last
     * one: disclosed exactly as a byte-identical page is (notice (d)). */
    if (st.rec_repeat) {
      st.rec_repeat        = 0;
      st.sh_repeat_page    = page + 1;
      st.sh_repeat_skipped = page_max - (page + 1);
      st.sh_repeat_records = 1;
      st.sh_repeat_after_short = prev_short;
      if (!prev_short) snap_unsure = 1;
      fprintf(stderr, "[hp:%s] page %d repeats the records of page %d — the "
              "cursor is being ignored, stopping the walk\n", s->id, page + 1, page);
    }

    /* Shape notice (c): the row DECLARED where the title / identity live and
     * this page had records, none of which carried it. The records were still
     * emitted (under the fallback lists or their first scalar), so nothing is
     * lost yet — but the declaration is dead, and that is how a rename
     * upstream turns a keyed source into a mislabelled one without a single
     * count changing. Tallied per page, disclosed once per run. */
    if (st.pg_n > 0) {
      if (s->title_keys && *s->title_keys && !st.pg_title) {
        st.sh_title_pages++; st.sh_title_n += st.pg_n;
      }
      if (s->id_keys && *s->id_keys && !st.pg_id) {
        st.sh_id_pages++; st.sh_id_n += st.pg_n;
      }
    }
    st.pg_n = st.pg_title = st.pg_id = 0;

    /* A 200 whose body is an error report is a FAILED fetch that happened to
     * arrive with a success status, so it is treated as one: the walk stops
     * (paging an endpoint that just refused us only multiplies the refusal)
     * and the run reports what the equivalent HTTP status would have reported.
     * The rule immediately above is reused verbatim rather than reinvented —
     * >=500 on the first page is a hard error, anything else is an honest
     * empty — so a `{"error":{"code":404}}` behaves like an HTTP 404 and a
     * `{"error":{"code":500}}` like an HTTP 500. A document that carried no
     * numeric code at all cannot be classified, and an unclassifiable failure
     * is reported as an error rather than as a successful empty run: that is
     * the difference between "this source found nothing" and "this source was
     * not actually checked", and collapsing the two is what house rule 1 is
     * about. Either way nothing is STORED, which is the part that matters. */
    if (page == 0 && dated && vars.day_shift < s->date_back &&
        st.page_records <= 0 && st.emitted == 0 &&
        (!st.upstream_error || (st.err_code >= 400 && st.err_code < 500)))
      goto date_step_back;

    /* A LATER page whose 200 could not be read at all is judged the same way:
     * a page that did not deliver its records. An error document keeps the
     * code it carried for the ruling (a `{"error":{"code":404}}` after a short
     * page is still the end); one with no code is judged as unreadable. */
    if (st.upstream_error || (st.unreadable && page > 0)) {
      if (page == 0 && (st.err_code < 0 || st.err_code >= 500)) hard_error = 1;
      if (page > 0) {
        int unread = !st.upstream_error || st.err_code <= 0;
        long fst = unread ? 200 : st.err_code;
        if (pw_later_page_cut(fst, prev_short, prev_full, next_evidence,
                              st.declared_total, (long)st.available)) {
          failed_midwalk = 1;
          failed_status = fst;
          failed_unreadable = unread;
          failed_page = page + 1;
          failed_url = strdup(page_url);
        } else {
          fprintf(stderr, "[hp:%s] page %d's body was an error report (%ld) "
                  "after %s — end of data, not a failed walk\n", s->id,
                  page + 1, fst, prev_short ? "a short page" : "no evidence of more");
          if (!prev_short && st.declared_total < 0) snap_unsure = 1;
        }
      }
      break;
    }

    if ((!paged && !page_walk) || st.truncated) break;
    /* Stop when this page produced nothing new — that is the upstream telling
     * us the collection is exhausted. */
    if (st.page_records <= 0) break;

    char *nextp = NULL;
    next_evidence = st.next_url != NULL || page_walk;
    if (st.next_url) {                       /* server-provided next link */
      if (s->next_tmpl && *s->next_tmpl) {
        /* The upstream handed back a cursor, not a URL. Build the continuation
         * request from the row's template — this is what makes OAI-PMH's
         * opaque resumptionToken pageable at all. */
        char *ev = hp_urlenc(st.next_url);
        nextp = hp_expand(s->next_tmpl, &vars, "v", ev ? ev : st.next_url);
        free(ev);
        if (s->next_body && *s->next_body && body) {
          free(page_body);
          page_body = hp_expand_ctx(s->next_body, &vars, "v", st.next_url, HP_CTX_BODY);
        }
        free(st.next_url);
      } else if (s->next_body && *s->next_body && body) {
        /* The cursor is spent in the BODY of the next POST and the URL does
         * not change (OSV: {"page_token":"…"}). {v} is the token as the
         * upstream sent it, not URL-encoded: it is going into a body. */
        free(page_body);
        page_body = hp_expand_ctx(s->next_body, &vars, "v", st.next_url, HP_CTX_BODY);
        nextp = strdup(page_url);
        free(st.next_url);
      } else {
        nextp = st.next_url;
      }
      st.next_url = NULL;
    } else if (path_paged) {                 /* {page}/{offset…} in path or body */
      if (tmpl_step <= 0) tmpl_step = st.page_records;   /* no page_size: page 1 sets it */
      vars.pg_page = (long)page_start + page + 1;
      vars.pg_offset = (long)(page + 1) * tmpl_step;
      vars.pg_size = tmpl_step;
      nextp = hp_expand(url, &vars, NULL, NULL);
      if (page_body) {
        free(page_body);
        page_body = hp_expand_ctx(body, &vars, NULL, NULL, HP_CTX_BODY);
      }
    } else if (s->page_param) {              /* offset/page arithmetic */
      /* Offset-style when the row declares page_size (or the param is named
       * like an offset); page-number style otherwise. */
      int step = s->page_size > 0 ? s->page_size : st.page_records;
      int offset_style = (s->page_size > 0) || offset_named;
      long value = offset_style ? ((long)page_start + ((long)page + 1) * (long)step)
                                : (long)(page_start + page + 1);
      nextp = hp_url_set_param(url, s->page_param, value);
    } else if (page_walk) {                  /* jsonlist_next_page's decision */
      if (st.pw_next && strcmp(st.pw_next, page_url) == 0) {
        free(st.pw_next);                    /* a link back to this page  */
        pw_repeat = 1;
      } else {
        nextp = st.pw_next;
        if (!nextp && st.pw_full) pw_stuck = 1;
      }
      st.pw_next = NULL;
    }
    /* Where the continuation points. A relative link is resolved against the
     * page it came from (it used to be requested as written, failed, and ended
     * the walk as a "failed page"); a link to another host is followed
     * without the row's credentials. */
    if (nextp) {
      char *abs = pw_resolve_url(page_url, nextp, PW_RESOLVE_PATHS);
      if (abs) { free(nextp); nextp = abs; }
      xhost = !pw_same_host(st.home_url, nextp);
      if (xhost) {
        if (vars.key && *vars.key) {
          char *kenc = hp_urlenc(vars.key);
          pw_strip_secret(nextp, vars.key);
          if (kenc) { pw_strip_secret(nextp, kenc); free(kenc); }
        }
        fprintf(stderr, "[hp:%s] next page is on another host than the row's — "
                        "followed without the row's headers, body or key: %.*s%s\n",
                s->id, HP_LOGURL(nextp));
      }
    }
    free(prev_url);
    prev_url = page_url;
    page_url = nextp;
    /* The page-1 probe that came back as the first page is not a page read:
     * re-use this page number for the next request (page 2). Once per run —
     * hp_run_json sets pw_probe at most once. */
    if (st.pw_probe) { st.pw_probe = 0; page--; continue; }
    if (page + 1 >= page_max && page_url) st.truncated = 1;   /* ceiling bit */
  }
  free(prev_url);
  /* Store where this run stopped when the walk was CUT, not ended: the
   * ceiling ("ceiling bit" above sets st.truncated with the next, never-fetched
   * page in hand) or a cancel (the scheduler's run window; the record loop
   * sets st.truncated and the page loop breaks with the CUT page still in
   * page_url, so the next run re-reads that page — its records after the cut
   * were never emitted). hptest 40-cancel pins the cancel case; this comment
   * said until 2026-12-07 that a cancel clears the position, which the code
   * never did. Every other exit means the walk ENDED: a short page, no next
   * link, a repeated page. Those clear the position so the next run starts the
   * cycle again — which is the point, not a loss.
   *
   * A later page that FAILED also clears it. Bookmarking a page that answered
   * 500 would make the row retry that one page every run forever; starting over
   * re-reads what we already have, which is cheap and self-healing, and the
   * fetch-failure notice names the status either way. */
  char *resume_next = NULL;        /* kept for the notice, which runs later */
  /* ── WHERE THE WINDOW CYCLE GOES NEXT.
   *
   * Forward one window, clamped at the trailing window. Unlike a page cycle
   * this position is never CLEARED: a window walk does not finish a collection
   * and start over, it catches up and then stays on the live tail, which is
   * the reason the walk goes forward at all (hpengine.h).
   *
   * It does not advance when the FETCH failed. Advancing past a window we were
   * refused would drop that window's records silently, and permanently —
   * nothing ever comes back for them. Re-reading a window we already have is
   * cheap and self-healing, and the fetch-failure notice names the status, so a
   * window that is permanently unreadable is visible rather than skipped. */
  char win_next_iso[16] = "";
  if (window_on) {
    /* `first_nodata` counts as SERVED, and must: the window was read and held
     * no records. Without it a window whose upstream answers its own "nothing
     * matched" status never advances, so the row re-reads that empty window
     * for ever and never reaches the records on the other side of it — the
     * exact opposite of the refusal case this clause exists for. */
    /* ...and a 200 is SERVED only when page 1 was the data. `first_status` is
     * 200 after any parse attempt, so a wall, a rate-limit or maintenance page
     * and an HTTP-200 error document all read as served, the window advanced,
     * and its records were never asked for again. */
    int served = (first_status == 200 || first_nodata) && !hard_error &&
                 !first_unreadable && !first_errdoc;
    long next = served ? win_at + s->window_days : win_at;
    /* The STORED position is clamped to today, not to this run's tail. The
     * tail moves a day every day, so a stored tail is behind it by the next
     * morning and that run would re-read yesterday's window, ending yesterday:
     * a daily row never saw today. The read side clamps a position past the
     * tail back onto it, so storing today lands the next run on ITS tail.
     * Today and not tomorrow, because today was read while incomplete: a row
     * idle for longer than its window then resumes from today, not after it. */
    long store = next > win_today ? win_today : next;
    if (next > win_tail) next = win_tail;
    /* Computed whether or not there is anywhere to store it, so the notice can
     * name the next window even on a caller that keeps no position (a bare
     * --run outside the scheduler). A disclosure that says `""` would be worse
     * than one that says where the cycle would go. */
    datetok_iso_from_day(next, win_next_iso, sizeof win_next_iso);
    if (ctx->resume_out) {
      char tok[32], store_iso[16];
      datetok_iso_from_day(store, store_iso, sizeof store_iso);
      snprintf(tok, sizeof tok, "w=%s", store_iso);
      ctx->resume_out(ctx, tok);
    }
    if (!served)
      fprintf(stderr, "[hp:%s] the window %s..%s was not served; the next run "
                      "re-reads it rather than skipping it\n",
              s->id, win_lo, win_hi);
    else
      fprintf(stderr, "[hp:%s] the next run reads the window beginning %s%s\n",
              s->id, win_next_iso,
              next >= win_tail ? " (caught up: the live tail from here)" : "");
  }
  if (resume_on && ctx->resume_out) {
    const char *keep = (st.truncated && !failed_midwalk && page_url)
                         ? page_url : NULL;
    /* A snapshot keeps the page that failed transiently: see hpengine.h. */
    int snap_retry = 0;
    if (s->snapshot && failed_midwalk && failed_url &&
        (failed_status < 0 || failed_status == 408 || failed_status == 409 ||
         failed_status == 429 || failed_status >= 500)) {
      keep = failed_url;
      snap_retry = 1;
    }
    if (s->snapshot && keep) {
      size_t n = strlen(keep) + 32;
      char *tok = malloc(n);
      if (tok) {
        snprintf(tok, n, "s=%lld %s", cycle_start, keep);
        ctx->resume_out(ctx, tok);
        free(tok);
      }
    } else {
      ctx->resume_out(ctx, keep);
    }
    if (keep) {
      resume_next = strdup(keep);
      fprintf(stderr, "[hp:%s] the next run %s at %.*s%s\n", s->id,
              snap_retry ? "retries the page that failed" : "resumes", HP_LOGURL(keep));
    } else if (resumed_from_token) {
      fprintf(stderr, "[hp:%s] the cycle completed; the next run starts over\n",
              s->id);
    }
    /* The edition is whole: replace the previous one. Only on the upstream's
     * own end of data — a ceiling, a cut page or a hard error is not a
     * complete read, and deleting on one would be deleting real records. */
    if (s->snapshot && !keep && !failed_midwalk && !hard_error && !st.truncated &&
        !snap_unsure && out > 0 && ctx->supersede) {
      /* The caller carries it out AFTER this run's batched writes are flushed
       * (core/scheduler.c sched_supersede_after_flush): deleting now would
       * catch this run's own records, still stamped with the previous run's
       * last_seen_at, and the flush would re-insert them. */
      long long r = ctx->supersede(ctx, cycle_start);
      fprintf(stderr, "[hp:%s] snapshot complete (cycle began %lld): the previous "
                      "edition's records are removed after this run's writes are "
                      "stored%s\n", s->id, cycle_start, r < 0 ? " (request refused)" : "");
    } else if (s->snapshot && !keep && snap_unsure && ctx->supersede) {
      fprintf(stderr, "[hp:%s] snapshot NOT superseded: the walk stopped on a refused "
                      "or repeated page with no short page before it, which is not "
                      "certainly the end of the edition; the previous edition is kept\n",
              s->id);
    }
  }
  /* ── WHERE THE NEXT RUN'S DETAIL HOPS START.
   *
   * At the first record the budget refused, when it ran out; otherwise the
   * hops reached the end of what this run read and the next run starts again
   * at 0 — which is also how the records ahead of this run's start get their
   * turn, since this run emitted them before it knew whether budget would be
   * left over (a walk is streamed; they cannot be held back for a second pass).
   * So a collection the budget covers in K runs is deepened whole every K or
   * K+1 runs, and one it covers in one run stores no position at all, exactly
   * as before.
   *
   * A walk that ended early (a failed page, a cancel) also starts over: as with
   * page_resume, re-deepening records we already have is cheap and
   * self-healing, and a page that fails every run cannot pin the rotation past
   * the only records it can reach. A run in which NO record reached the second
   * hop (page 1 refused) says nothing about where the rotation is, and leaves
   * the stored position untouched. `deep_next` is -1 then, for the notice. */
  int deep_next = -1;
  if (deep_rotate && st.deep_seq > 0) {
    deep_next = st.deep_cut ? st.deep_cut - 1 : 0;
    if (ctx->resume_out && (deep_next > 0 || ctx->resume_in)) {
      char dtok[32];
      snprintf(dtok, sizeof dtok, "d=%d", deep_next);
      ctx->resume_out(ctx, deep_next > 0 ? dtok : NULL);
    }
    if (st.deep_cut || deep_from) {
      char wtxt[128];
      hp_deep_window_text(wtxt, sizeof wtxt, deep_from,
                          st.deep_cut ? st.deep_cut - 1 : st.deep_seq, st.deep_seq);
      fprintf(stderr, "[hp:%s] detail hops this run read %s; the next run starts "
                      "at record %d%s\n", s->id, wtxt, deep_next + 1,
              deep_next ? "" : " (the rotation starts over)");
    }
  }
  free(page_url);
  free(page_body);
  free(st.next_url);
  free(st.pw_next);
  free(st.probe_fps);
  html_seen_free(&st.hseen);
  seen_free(&st.occ_seen);
  if (st.dcache_hits)
    fprintf(stderr, "[hp:%s] detail cache: %d record(s) merged from %d hop(s) "
            "already made this run, no request spent\n", s->id, st.dcache_hits,
            st.dcache_n);
  cJSON_Delete(st.dcache); st.dcache = NULL;
  if (0) {
date_step_back:
    /* The first request for a dated row found no data for that day: a
     * weekend, a holiday, or today's file not published yet. Step every
     * {date…} back one day and start the walk again from nothing — no record
     * was emitted, so no state carries over. Bounded by date_back. */
    vars.day_shift++;
    free(page_url); page_url = NULL;
    free(page_body); page_body = NULL;
    free(st.next_url); free(st.pw_next); free(st.probe_fps);
    html_seen_free(&st.hseen);
    seen_free(&st.occ_seen);
    vars.pg_set = 0;
    free(url); free(body);
    url  = hp_expand(s->url, &vars, NULL, NULL);
    body = s->post_body ? hp_expand_ctx(s->post_body, &vars, NULL, NULL, HP_CTX_BODY) : NULL;
    hp_first_date(hp_has_date_token(s->url) ? s->url : s->post_body, &vars,
                  vars.date_stamp, sizeof vars.date_stamp);
    if (!url) {
      for (int i = 0; i < nh; i++) free(hdr_store[i]);
      free(body);
      hp_vars_free(&vars);
      return -1;
    }
    fprintf(stderr, "[hp:%s] date_back %d/%d: no data on the first page, "
            "retrying %.*s%s\n", s->id, vars.day_shift, s->date_back, HP_LOGURL(url));
    /* Exactly the initialiser at the top of hp_run: a field left out here
     * would run the stepped-back date with that guarantee switched off. */
    st = (hp_run_state){ .s = s, .ctx = ctx, .sink = sink, .vars = &vars,
                         .detail_hdrs = detail_hdrs, .home_url = url,
                         .url = url, .emitted = 0,
                         .deep_left = hp_detail_budget(s),
                         .deep_from = deep_from,
                         .pw = page_walk, .declared_total = -1,
                         .rec_guard = (paged || page_walk) && s->mode == HP_JSON };
    out = 0; hard_error = 0; failed_midwalk = 0; failed_status = 0; snap_unsure = 0;
    failed_unreadable = 0; failed_page = 0; free(failed_url); failed_url = NULL;
    pw_stuck = 0; pw_repeat = 0;
    first_unreadable = 0; first_errdoc = 0; first_zip_bad = 0;
    tmpl_step = s->page_size > 0 ? s->page_size : 0;
    goto dated_restart;
  }

  /* `available` counts what the upstream handed over as records — array slots
   * that held nothing are reported separately rather than as a shortfall. */
  int real_available = st.available - st.empty - st.filtered - st.duplicate;
  if (real_available < out) real_available = out;
  if (out > 0 || st.available > 0) {
    char emptynote[128] = "";
    /* `malformed` is appended rather than inserted: eight parsers in
     * tests/audit/ and tools/ read this breakdown, and the four original
     * counters keep their order and wording. */
    char malnote[48] = "";
    if (st.malformed)
      snprintf(malnote, sizeof malnote, ", %d unreadable line(s)", st.malformed);
    if (st.empty || st.refused || st.filtered || st.duplicate || st.malformed)
      snprintf(emptynote, sizeof emptynote,
               " [%d empty, %d duplicate, %d filtered out, %d refused by sink%s]",
               st.empty, st.duplicate, st.filtered, st.refused, malnote);
    char failnote[96] = "";
    if (failed_midwalk)
      snprintf(failnote, sizeof failnote,
               " (TRUNCATED: a later page failed — page %d answered %ld%s)",
               failed_page, failed_status, failed_unreadable ? ", unreadable" : "");
    fprintf(stderr, "[hp:%s] emitted %d of %d available across %d page(s)%s%s\n",
            s->id, out, real_available, st.page,
            st.truncated ? " (TRUNCATED)" : failnote,
            emptynote);
  }

  /* If anything WAS left on the table, say so in the data itself — a log line
   * nobody reads is not a disclosure. One upsert-keyed notice row per
   * (source, entity) records exactly what was not used and why, so a partial
   * result can never be mistaken for a complete one downstream. */
  /* Note the condition: a page-ceiling stop leaves an UNKNOWN remainder (we
   * never fetched those pages), so `available == out` there. Disclose whenever
   * the walk stopped early, not only when we can count what was missed. */
  /* A page_walk row discloses what pw_walk disclosed for it as a VJSON
   * collector: a full last page it had no way to continue, a next link that
   * pointed back at itself, and an upstream that counted more than it gave. */
  /* Against what was FETCHED (`available`), not what survived filter_query or
   * the sink: a filtered-out record is one the upstream did hand over. */
  /* THE UPSTREAM'S OWN TOTAL EXCEEDING WHAT WE FETCHED, whatever paging the
   * row declares — including NONE. This used to be `page_walk && …`, so a row
   * that makes ONE request and is told by the upstream that it holds far more
   * disclosed nothing at all. CLAUDE.md already names this as the
   * authoritative signal ("records_available with basis 'upstream declared
   * this total' exceeding records_used"); the condition just did not match it.
   *
   * Found on Japan's KKJ procurement API, which honours `LG_Code` and `Count`
   * (capped at 1,000) and IGNORES every offset parameter tried — so 48
   * prefectural rows declared `page_param = "Start"`, walked 20 pages
   * re-emitting the same records, and stored 100 while `<SearchHits>` in the
   * same body said 50,530 for Hokkaido and 93,053 for Tokyo. With the dead
   * paging removed each row makes one request for 1,000, and without this
   * change the remaining shortfall would have been silent — trading a
   * re-emitting walk for a quiet one. */
  int pw_more = st.declared_total > (long)st.available;
  /* Whether this row has ANY way to ask for a second page. The remedy below
   * used to end at "raise max_items/page_max", which is the right advice for a
   * walk that stopped at a ceiling and useless for a row that never walked:
   * there is no ceiling to raise, and KKJ's `Start` is proof that adding a
   * page parameter is not automatically an option either. Naming a knob that
   * cannot move is the kind of tidy falsehood these notices exist to avoid. */
  int can_page = (s->page_param && *s->page_param) ||
                 (s->next_path && *s->next_path) || s->page_walk || path_paged;
  /* The upstream's own count, when it published one, is the honest size of
   * what was not used; the records we counted are only a floor on it. */
  long avail = st.declared_total > (long)real_available ? st.declared_total
                                                         : (long)real_available;
  /* `malformed` joins the trigger list: an NDJSON line we could not parse
   * is a record the upstream handed over and we did not use, which is
   * exactly what this notice exists to state. Without it the shortfall
   * would show only in the run line. */
  /* A WINDOW ROW THAT HAS NOT CAUGHT UP has a shortfall none of the six
   * triggers above can see: the walk ended cleanly, every page it asked for
   * was served, and the records it did not read are the ones OUTSIDE the
   * window — the rest of the collection, which this run never asked about.
   * ENA_PATHOGEN_SARSCOV2_RUNS reads a complete 7-day window of a 7,556,500
   * record collection and would otherwise file nothing at all, which is the
   * invisible nothing rule 1 names wearing a different hat: a row reading
   * 0.08% of its collection, reporting rc=0 and looking finished. */
  int win_behind = window_on && win_at < win_tail;
  /* A ONE-REQUEST ROW THAT CAME BACK EXACTLY FULL. No stated total, no way to
   * page, and the answer holds exactly the records the URL's size parameter
   * asks for (KKJ's Count=1000, a CKAN limit=32000): whether more exist is
   * not known, and a full page is the signature of a cut. Disclosed rather
   * than read as the whole collection (audit 2026-12-12). */
  long url_size = hp_url_full_size(url);
  int page_full = !can_page && st.declared_total < 0 && url_size > 0 &&
                  (long)st.available == url_size && !st.truncated && !failed_midwalk;
  if (st.truncated || failed_midwalk || pw_stuck || pw_repeat || pw_more ||
      st.malformed || win_behind || page_full) {
    /* The facts every paging engine states (source, query, used, available and
     * its basis, pages, pending, the failed page, reason, remedy) go through
     * pw_notice_emit(), the one builder; `p` carries only what is this
     * engine's own — skipped slots, the row's declared cap, the window or the
     * cycle. */
    cJSON *p = cJSON_CreateObject();
    const char *basis_v =
      /* On a WINDOW row the upstream's count answers the windowed query, so it
       * is the size of this slice and NOT of the collection. Reporting it as
       * "this total" invited reading Toyama's 1,458 as its 30,512 — a number
       * off by a factor of twenty, in the one field a reader trusts. */
      st.declared_total > (long)real_available && window_on
        ? "upstream's count for THIS WINDOW — the collection outside it is "
          "not counted"
      : st.declared_total > (long)real_available
        ? "upstream declared this total"
      : win_behind
        ? "records in THIS WINDOW — the collection outside it is not counted"
        : "records counted so far — pages not read are not included";
    if (st.empty > 0)
      cJSON_AddNumberToObject(p, "empty_slots_skipped", st.empty);
    if (st.malformed > 0)
      cJSON_AddNumberToObject(p, "unreadable_lines_skipped", st.malformed);
    /* Pages that DELIVERED records: the failing request is not one of them. */
    const int pages_read_v = failed_midwalk && failed_page > 0 ? failed_page - 1 : st.page;
    const int more_v = failed_midwalk || pw_stuck || avail <= (long)out;
    cJSON_AddNumberToObject(p, "declared_max_items", s->max_items);
    /* A cycling row's notice says WHICH SLICE this run read, so "used 2,000 of
     * 5,597,082" is not read as a permanent ceiling. Without this the
     * disclosure is true and still misleading: the records not used this run
     * are not records nobody will ever fetch. */
    if (window_on) {
      cJSON_AddBoolToObject(p, "reads_over_a_cycle", 1);
      cJSON_AddStringToObject(p, "cycle_axis", "date window");
      cJSON_AddStringToObject(p, "window_start", win_lo);
      cJSON_AddStringToObject(p, "window_end", win_hi);
      cJSON_AddNumberToObject(p, "window_days", s->window_days);
      cJSON_AddBoolToObject(p, "window_caught_up", !win_behind);
      /* The next window, which is the only number that says whether the cycle
       * is MOVING. Equal to window_start means it is not — either the row is
       * caught up and re-reading the live tail (correct, and
       * window_caught_up says so) or the fetch failed and the window was
       * deliberately not advanced (the fetch-failure notice names the status). */
      cJSON_AddStringToObject(p, "next_run_window_start", win_next_iso);
    } else if (resume_on) {
      cJSON_AddBoolToObject(p, "reads_over_a_cycle", 1);
      cJSON_AddStringToObject(p, "cycle_axis", "pages");
      cJSON_AddBoolToObject(p, "resumed_this_run", resumed_from_token);
      /* Three outcomes, not two. Clearing the position because a page FAILED is
       * not the same as clearing it because the collection ended, and saying
       * "this run completed the cycle" for the first one is a false claim in a
       * disclosure — the thing this notice exists to prevent.
       * ENA_PATHOGEN_SARSCOV2_RUNS found it: ebi.ac.uk answers HTTP 400 to
       * `offset=1000`, so the row reads 1,000 of millions, page 2 is refused,
       * and the cycle can never advance. That is a row to re-point, and the
       * notice has to say so rather than report a tidy completion. */
      if (resume_next)
        cJSON_AddStringToObject(p, "next_run_resumes_at", resume_next);
      else if (failed_midwalk)
        cJSON_AddStringToObject(p, "next_run_resumes_at",
                                "the start — the position was NOT advanced "
                                "because a page failed, so this row re-reads "
                                "the same slice until its paging is re-pointed");
      else
        cJSON_AddStringToObject(p, "next_run_resumes_at",
                                "the start — this run completed the cycle");
    }
    char cutwhy[400] = "", cutfix[600] = "";
    if (failed_midwalk) {
      /* The shared describer's remedy for the generic case: hpengine said "a
       * rate-limited host needs a per-host gap" for a 403, a 5xx and a
       * transport failure alike, which names the wrong knob for all three.
       * Its status vocabulary is feedlib's: -1 here is FEED_ST_TRANSPORT. */
      long fs = failed_unreadable ? FEED_ST_UNPARSED
              : failed_status < 0 ? FEED_ST_TRANSPORT : failed_status;
      pw_cut_describe(failed_page, fs, NULL, 0, cutfix, sizeof cutfix);
    }
    if (failed_midwalk) {
      pw_cut_reason(failed_status, failed_unreadable, cutwhy, sizeof cutwhy);
    }
    const char *reason_v =
      /* A WINDOW THAT WAS ITSELF TOO WIDE. The branch below says the window was
       * read IN FULL, and it must not say that when the upstream's count for
       * this very window exceeds what it handed over — the window is then
       * under-sized and its overflow is lost, not merely deferred. A deferred
       * record comes back on a later run; an overflowed one never does, and a
       * reason that conflates them is the tidy falsehood these notices exist
       * to prevent. This is also what makes a window size shippable without
       * measuring every window of every row: a window set too wide SAYS so. */
      window_on && pw_more && !st.truncated && !failed_midwalk && !st.malformed
        ? "this row reads its collection one date window at a time, and the "
          "upstream says this window alone holds more than one request "
          "returned — the window is too wide, so part of it was dropped "
          "rather than deferred"
      : win_behind && !st.truncated && !failed_midwalk && !st.malformed
        ? "this row reads its collection one date window at a time; this run "
          "read its window in full and the rest of the collection lies "
          "outside it"
      : st.malformed && !st.truncated && !failed_midwalk
        ? "some lines of this NDJSON feed were not valid JSON; the records "
          "around them were used and these were not"
      : failed_midwalk
        ? cutwhy
      : st.xml_unclosed
        ? "an XML record element opened and never closed: the body was cut, "
          "and that record and everything after it were not read"
      : (s->max_items > 0 && out >= s->max_items)
        ? "the row declares max_items and the upstream offered more"
      : st.truncated
        ? "the page ceiling or a cancel stopped the walk"
      : pw_repeat
        ? PW_REASON_NEXT_LINK_SELF
      : pw_stuck
        ? "the last page came back full and the upstream offered no next "
          "link, nor does this row's URL carry a parameter that could be "
          "advanced"
      : page_full && !pw_more
        ? "this row makes ONE request and the answer holds exactly as many "
          "records as its URL's size parameter asks for (or the server's "
          "documented cap on it, where that is lower); the upstream states "
          "no total, so whether more exist is not known"
      : !can_page
        ? "this row makes ONE request and the upstream's own count says it "
          "holds more than that request returned"
        : "the upstream reports more records than it handed over";
    const char *remedy_v =
      st.malformed && !st.truncated && !failed_midwalk
        ? "re-run; if the same lines fail again the upstream feed itself is "
          "malformed and the row should be re-pointed or retired"
      : failed_midwalk
        ? (cutfix[0] ? cutfix
           : "re-run; a rate-limited host needs a per-host minimum gap "
             "(core/hostgate.c) — see docs/SOURCE_EXHAUSTIVENESS.md")
      : st.xml_unclosed
        ? "re-run; if the body is cut at the same place every time, the "
          "upstream serves a truncated document and the row should page in "
          "smaller requests"
      : window_on && pw_more
        ? "narrow window_days on this row: the upstream counted more inside "
          "this one window than a single read could take, and those records "
          "are dropped rather than deferred. records_available here is the "
          "count for the WINDOW, so window_days / (available / used) is the "
          "width that would fit IF the window's records were spread evenly "
          "across it — check that first, because a single day holding more "
          "than one read can take is the upstream's own cap and no width "
          "fixes it"
      : window_on
        ? "none needed: this row reads its collection one date window at a "
          "time, and next_run_window_start says which window comes next. "
          "Narrow window_days if a window is too wide to read in one walk"
      : resume_on
        ? "none needed: this row reads its collection over a cycle, and "
          "next_run_resumes_at says where the next run continues"
      : !can_page
        ? "this row declares no paging, so there is no ceiling to raise. Ask "
          "the endpoint what it honours before adding one — a page parameter "
          "it ignores walks pages that re-emit page 1. Where no offset works, "
          "slice the QUERY instead (window_days, or a filter the upstream "
          "does honour, one request per slice) — see "
          "docs/SOURCE_EXHAUSTIVENESS.md"
        /* "Raise the ceiling" is advice, not a fact, and it is wrong wherever
         * the UPSTREAM bounds its own window — which it can do while looking
         * perfectly healthy. Japan Search's item API refuses
         * `from + size > 2000` with HTTP 200, `hit: 0` and an empty list, so
         * 130 rows in this tree sit at a ceiling that is the API's and not
         * ours, and a reader told to raise page_max would walk pages that
         * answer empty. The engine cannot tell the two apart — it stops before
         * asking for the page that would have refused — so the remedy says how
         * to find out in one request instead of asserting the knob works. */
        /* $JO_PAGE_MAX is the operator's brake and OUTRANKS a row's own
         * page_max (jo_page_max_for). With it set, "raise page_max" named a
         * knob that would change nothing (audit 2026-11-07). */
        : jo_env_int("JO_PAGE_MAX", 0, 0, INT_MAX) > 0
        ? "the ceiling that stopped this walk is $JO_PAGE_MAX, the operator's "
          "brake, which outranks this row's own page_max: raise or unset it "
          "first. Only then is the row's page_max the binding ceiling"
        : "raise max_items/page_max on this row (lib/hpengine.h) — but ask the "
          "endpoint FIRST whether it serves past the current ceiling: request "
          "one record just beyond it, and an empty success (zero records, a "
          "zeroed total) means the bound is the upstream's own window and no "
          "ceiling reaches it. Where it is, slice the QUERY instead — see "
          "docs/SOURCE_EXHAUSTIVENESS.md";
    char title[256];
    if (failed_midwalk)
      snprintf(title, sizeof title, "%s used %d of %ld available records — "
               "page %d answered %ld", s->id, out, avail, failed_page, failed_status);
    else if (window_on)
      /* The window, in the title, because "used 5,910 of 5,910" on a row whose
       * collection holds 7.5 million is true of this request and misleading
       * about the row. */
      snprintf(title, sizeof title, "%s read %d records in the window %s..%s; "
               "the next run reads the window beginning %s",
               s->id, out, win_lo, win_hi, win_next_iso);
    else if (resume_on && resume_next)
      /* The title is what a human scans, so a cycling row says so here and not
       * only in the properties: "used 2,000 of 5,597,082" read alone is a
       * ceiling nobody will ever pass, which is the opposite of the truth. */
      snprintf(title, sizeof title, "%s read %d of %ld records this run; the "
               "next run continues the cycle", s->id, out, avail);
    else if (page_full && !pw_more)
      snprintf(title, sizeof title, "%s used %d records: exactly the %ld a full "
               "answer holds (its URL's size, or the server's documented cap), "
               "so more may exist", s->id, out, url_size);
    else
      snprintf(title, sizeof title, "%s used %d of %ld available records",
               s->id, out, avail);
    /* A date slice of an entity run (hp_run_sliced) files ITS OWN notice: the
     * slice is part of the query, so two single days over the cap are two
     * notices under two keys, not one overwriting the other. */
    char slice_q[300], slice_r[40];
    const char *nq = vars.raw ? vars.raw : "";
    if (g_slice_on) {
      hp_slice_label(slice_r, sizeof slice_r);
      snprintf(slice_q, sizeof slice_q, "%.250s [%s]", nq, slice_r);
      nq = slice_q;
      if (cJSON_IsObject(p)) cJSON_AddStringToObject(p, "date_slice", slice_r);
    }
    pw_notice pn = PW_NOTICE_INIT;
    pn.source_id = s->id;
    pn.query = nq;
    pn.used = out;
    pn.available = avail;
    pn.basis = basis_v;
    pn.pages_read = pages_read_v;
    pn.more_pages_pending = more_v;
    pn.failed_page = failed_midwalk ? failed_page : 0;
    pn.failed_status = failed_status;
    pn.failed_url = failed_url;
    pn.failed_unreadable = failed_unreadable;
    pn.extra = p;                       /* consumed */
    pn.reason = reason_v;
    pn.remedy = remedy_v;
    pn.title = title;
    pn.key_style = PW_KEY_SCOPED;
    pn.secret = vars.key;               /* failed_page_url / next_run_resumes_at */
    pn.tags_json = "[\"osint-search\",\"truncation-notice\"]";
    pw_notice_emit(sink, &pn);
  }
  free(resume_next);

  /* RULE 1's SECOND HALF. "Real fetch or honest empty" has always held here —
   * the engine cannot invent a record — but the rule also says a failure
   * "degrades to an explicit error / not_found / needs-credential NOTE, never
   * to invented content", and that note did not exist. Eight shape notices
   * covered a body whose SHAPE surprised us; a body we were REFUSED stored
   * nothing at all. So a row whose upstream 429s, or 303s to a maintenance
   * page, was indistinguishable in the database from a row that ran perfectly
   * and found nothing — `records=0 stored=0 rc=0`, which is exactly the
   * invisible nothing rule 1 names.
   *
   * Measured 2026-10-06 on the 45 rows of docs/detail-hops-need-emit-check.tsv:
   * eight il-knesset-* rows whose OData service now 303s to
   * /maintenance-page-geo and parses as HTML, and us-courtlistener-* answering
   * 429. Nine registered sources, all storing zero and all saying nothing.
   *
   * Keyed on (source, entity) so a permanently refused source carries ONE row
   * that updates, not a new row per run. Only when the walk kept nothing: a
   * run that got records and then hit a bad page is already the truncation
   * notice's business, and saying it twice would make both easier to ignore.
   *
   * And NOT when the upstream declared the result empty in its own words
   * (`first_nodata`, hp_status_is_declared_empty): this record's whole purpose
   * is to separate a refusal from a source that ran and found nothing, so
   * filing an upstream's own "nothing matched" as a fetch FAILURE is this
   * notice making exactly the confusion it exists to prevent. Such a run is
   * the honest empty rule 1 asks for — rc=0, no records, and the bytes and
   * request count on the run line showing it went and looked. */
  if (out == 0 && http_credential_refusal()) {
    /* The HTTP client refused the request because a host-level credential
     * (SEC_CONTACT: SEC 403s a User-Agent with no contact address) is not
     * configured. That is GATED, exactly as a key_env row is, not a fetch
     * failure: one status notice naming the credential, no request spent. */
    jo_needs_credential(sink, s->id, s->name ? s->name : s->id,
                        (const char *[]){ http_credential_refusal(), NULL },
                        s->url,
                        "an e-mail address SEC can reach, set from the Keys "
                        "screen or the environment — SEC answers 403 to a "
                        "User-Agent without one");
    hard_error = 0;       /* gated is a state, not a failure — rc 0 like key_env */
  } else if (out == 0 && (first_status != 200 || st.unreadable || st.upstream_error ||
                             first_errdoc) &&
             !first_nodata &&
             /* An error document that says "nothing matched" in the upstream's
              * own words (the 404 rule above, read from the document's code and
              * message instead of the transport status) is the same honest empty. */
             !(st.upstream_error && hp_status_is_declared_empty(st.err_code, st.err_msg))) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "source_id", s->id);
    cJSON_AddStringToObject(p, "query", vars.raw ? vars.raw : "");
    { char *ru = hp_url_redact(url ? url : "", &vars);   /* no key in a stored URL */
      cJSON_AddStringToObject(p, "url", ru ? ru : "");
      free(ru); }
    cJSON_AddNumberToObject(p, "http_status", (double)first_status);
    /* OMITTED WHEN NO PARSE WAS ATTEMPTED, which `!st.unreadable` reported as
     * TRUE. A mode driver only ever sees a 2xx body, so on a 503 the parser
     * was never called — and the record said `body_parsed: true` about bytes
     * nobody had read. Found 2026-11-12 on the `*.repo.nii.ac.jp` maintenance
     * family: a disclosure stating a thing it did not measure is rule 1's own
     * subject. core/sourceapi.c models the third state (`-1 unknown`, JSON
     * null); audit_registry_emit.py keys on `is False`, so an absent field
     * cannot be read as a failed parse. `hptest` 62/62b. */
    if (first_status >= 200 && first_status < 300)
      cJSON_AddBoolToObject(p, "body_parsed", !st.unreadable);
    /* HTTP 200 whose body was an ERROR DOCUMENT ({"error":{"code":..,
     * "message":..}}): the upstream's own words, quoted, so the notice says
     * what was said rather than what we guess it meant. */
    char errline[400]; errline[0] = 0;
    const int err_doc = first_status == 200 && st.upstream_error;
    if (err_doc) {
      if (st.err_code >= 0) cJSON_AddNumberToObject(p, "upstream_error_code", (double)st.err_code);
      cJSON_AddStringToObject(p, "upstream_error_message", st.err_msg);
      snprintf(errline, sizeof errline,
        "the upstream answered 200 with an ERROR DOCUMENT instead of the data — "
        "a refusal wearing a success status (code %ld: %.200s)",
        st.err_code, st.err_msg);
    }
    /* D1-bis: "the request failed at the transport level" sent a reader to
     * guess, and of 30 hosts written off that way 24 were one fixable cause.
     * Named only when there IS a TLS verdict, so a connect refusal or a
     * timeout does not acquire a certificate finding it never had. */
    if (first_tls != HTTP_TLS_NONE) {
      cJSON_AddStringToObject(p, "tls_cause", http_tls_cause_name(first_tls));
      cJSON_AddStringToObject(p, "tls_detail", http_tls_cause_label(first_tls));
      /* the scheduler's record carried this and hp's did not */
      cJSON_AddStringToObject(p, "tls_remedy", http_tls_cause_remedy(first_tls));
    }
    cJSON_AddStringToObject(p, "outcome",
      first_status == 0
        ? "the request was never made — the row needed a token it could not build"
      : first_status == -1 && first_tls != HTTP_TLS_NONE
        ? http_tls_cause_label(first_tls)
      : first_status == -1
        ? "the request failed at the transport level"
      : err_doc ? errline
      : st.unreadable_ipblock
        ? "the body carries Cloudflare's `error code: 1005` — an ASN-level "
          "block, so the whole datacenter range is refused before any request "
          "detail is looked at. Not a challenge: there is nothing to pass"
      : st.unreadable_challenge
        ? "the upstream served a BOT-WALL interstitial that is a JavaScript "
          "CHALLENGE, not the data — which no User-Agent and no pacing "
          "reaches, whatever status it wears"
      : st.unreadable_ratelimit
        ? "the upstream served a RATE-LIMIT page instead of the data — a "
          "refusal that the status alone does not show (it is often a 200, and "
          "is read on a 4xx too since 2026-11-11)"
      : st.unreadable_botwall
        ? "the upstream served a BOT-WALL interstitial instead of the data — a "
          "refusal that pacing does not reach. Measured 2026-11-11: 22 of 27 "
          "hosts that refuse every agent answer 403 with a Cloudflare "
          "challenge, so this is NOT only a 200-with-a-wall shape"
      : st.unreadable_maintenance == 2
        ? "the body states that the SITE IS IN MAINTENANCE — in its text, not "
          "in a <title>, which is why this needed a second route into the same "
          "finding (measured 2026-11-12 on 164 `*.repo.nii.ac.jp` rows all "
          "answering 503 with one 690-byte notice whose whole <head> is a "
          "<meta>). A site in that state serves ONE page to every path, so "
          "neither the status nor the path says anything"
      : st.unreadable_maintenance
        ? "the body's own <title> says the SITE IS IN MAINTENANCE. A site in "
          "that state serves ONE page to every path, so neither the status nor "
          "the path says anything: measured on www.finmac.or.jp, two real "
          "paths answered 200 and an impossible one answered 404 with the same "
          "7,249 bytes, byte for byte"
      : first_errdoc
        ? "the upstream answered HTTP 200 and the body was an error document, "
          "not data — its own code and message are body_error_code and "
          "body_error_message"
      : first_zip_bad
        ? "the upstream answered 200 with a ZIP archive whose first file entry "
          "could not be read (unsupported compression, or malformed)"
      : first_status == 200
        ? "the upstream answered 200 and the body did not parse in this row's "
          "declared mode — a redirect to an HTML notice does this"
        : "the upstream refused the request");
    cJSON_AddStringToObject(p, "note",
      "NOTHING was stored for this run. This record exists so that a refused "
      "fetch cannot be mistaken for a source that ran and found nothing — the "
      "two are identical in the data without it.");
    cJSON_AddStringToObject(p, "remedy",
      first_tls != HTTP_TLS_NONE
        ? http_tls_cause_remedy(first_tls)
      /* 429 only: a 401/403 already gets "check the credential (key_env)". */
      : st.refusal_wants_key && first_status == 429
        ? "the refusal names a CREDENTIAL: a key lifts this limit and a "
          "hostgate gap cannot (a shared daily budget is not a per-second "
          "rate) — declare key_env on the row and set the variable"
      : first_status == 429
        ? "rate limited: give the host a per-host minimum gap in "
          "core/hostgate.c, as crates.io has"
      : st.unreadable_ipblock
        ? "NOTHING here reaches this: Cloudflare 1005 blocks the ASN, so no "
          "agent, no per-host gap and no browser profile changes the answer. "
          "Record the row as unmeasurable from this network and re-read it "
          "from another one before treating it as the publisher's state"
      : st.unreadable_challenge
        ? "a CHALLENGE wall, so do NOT bisect the User-Agent and do NOT add a "
          "hostgate gap: it wants JavaScript executed, and 2026-11-05's sweep "
          "of 555 such hosts recovered almost none by any agent, the browser "
          "profile included. Look for a route the publisher offers instead (a "
          "documented API, a bulk file, a mirror); if there is none, record "
          "the row as unmeasurable from here rather than guessing at an agent"
      /* A rate-limit body on a 401/403 was detected and then thrown away: the
       * only readers were gated on a 200, so "API rate limit exceeded" served
       * as 403 got the credential/agent advice (audit 2026-11-07). */
      : st.unreadable_ratelimit && first_status != 200
        ? "rate limited (the body says so, whatever the status): give the host "
          "a per-host minimum gap in core/hostgate.c. Measure the budget before "
          "choosing one — a gap set on one reading is a guess"
      : st.unreadable_botwall
        ? "a bot wall, so do NOT reach for a hostgate gap or a moved endpoint. "
          "Bisect the User-Agent as core/host_agents.def's ladder does — but "
          "read docs/refused-403-sample-2026-11-11.tsv first: over 40 hosts "
          "and all four rungs, NOT ONE was recovered by an agent change, so "
          "if the wall is Cloudflare's challenge expect to record the row as "
          "unmeasurable rather than to find an agent that passes"
      : first_status == 401 || first_status == 403
        ? "the upstream refused this client with no wall wording in the body, "
          "which is the minority case (4 of 27 sampled): check whether the row "
          "needs a credential (key_env) or a User-Agent it is not sending"
      : err_doc
        ? "the endpoint refused the request in its own body (quoted in "
          "upstream_error_message): act on what it says — a message that the "
          "item is gone or inaccessible means re-point or retire the row, one "
          "about quota is a pacing question, one about access is a credential "
          "question"
      : first_status == 200 && st.unreadable_ratelimit
        ? "rate limited behind a 200: give the host a per-host minimum gap in "
          "core/hostgate.c. Measure the budget before choosing one — a gap "
          "set on one reading is a guess"
      : st.unreadable_maintenance
        ? "WAIT AND RE-READ THE ROW. This is the one shape here whose remedy "
          "is no change at all: do not re-point the URL, do not add a gap, do "
          "not change the agent. A row re-pointed on this reading is a "
          "validated row made unvalidated. Read the notice: a publisher often "
          "prints the window, and it can be a START DATE WITH NO END — "
          "`*.repo.nii.ac.jp` has been down since 2026-10-28 and was still "
          "down fifteen days later, which is long enough to look like a "
          "retirement and is not one. Check the parent site before touching "
          "the row (www.nii.ac.jp answered 200 throughout)"
      : first_status == 200 && st.unreadable_botwall
        ? "a bot wall, so do NOT reach for a hostgate gap or a moved endpoint: "
          "the wall refuses an automated client at any rate. Bisect the "
          "User-Agent as core/host_agents.def's table does — a word in the "
          "agent was the measured cause on the Imperva family (the table's "
          "HA_COMPAT hosts) — but WHICH wall this is decides whether that can "
          "work at all: over 40 Cloudflare-challenge hosts and all four rungs "
          "of that ladder, not one was recovered by an agent change "
          "(docs/refused-403-sample-2026-11-11.tsv). Read the body's own "
          "wording first, and if no agent clears it, record the row as "
          "unmeasurable from here rather than guessing at a gap"
      : first_errdoc
        ? "read body_error_message: the upstream is saying what it refused "
          "(a query parameter, a quota, a stopped service). Send the row's URL "
          "by hand and correct what the message names"
      : first_zip_bad
        ? "list the archive by hand: the row reads its FIRST file entry, so an "
          "archive re-packed with another compression method or member order "
          "needs the row re-pointed"
      : first_status == 200
        ? "re-read the body by hand: the endpoint may have moved, started "
          "redirecting to an HTML page, or changed shape"
        : "re-run; if the status persists the endpoint has moved or retired");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char key[320], title[256];
    snprintf(key, sizeof key, "%.150s|fetch-failure:%.120s", s->id,
             vars.raw ? vars.raw : "");
    if (st.unreadable_challenge)
      snprintf(title, sizeof title,
               "%s stored nothing: a JavaScript challenge answered HTTP %ld — "
               "not a credential and not an agent", s->id, first_status);
    else if (st.unreadable_ratelimit && first_status != 200)
      snprintf(title, sizeof title,
               "%s stored nothing: rate limited (HTTP %ld)", s->id, first_status);
    else if (st.unreadable_maintenance)
      snprintf(title, sizeof title,
               "%s stored nothing: the site is in maintenance and served one "
               "page to every path", s->id);
    else if (st.unreadable_ipblock)
      snprintf(title, sizeof title,
               "%s stored nothing: Cloudflare 1005 blocks this network's ASN",
               s->id);
    else if (err_doc)
      snprintf(title, sizeof title,
               "%s stored nothing: the upstream answered 200 with an error "
               "document (code %ld)", s->id, st.err_code);
    else if (st.unreadable_botwall)
      snprintf(title, sizeof title,
               "%s stored nothing: a bot wall answered HTTP %ld instead of the "
               "data", s->id, first_status);
    else if (first_errdoc)
      snprintf(title, sizeof title,
               "%s stored nothing: HTTP 200 carried an error document (code %ld)",
               s->id, st.err_code);
    else if (first_status == 200)
      snprintf(title, sizeof title,
               "%s stored nothing: the body did not parse in its declared mode",
               s->id);
    else if (first_status == -1 && first_tls == HTTP_TLS_NO_LOCAL_ISSUER)
      snprintf(title, sizeof title,
               "%s stored nothing: the TLS chain is incomplete — the server did "
               "not send its intermediate", s->id);
    else if (first_status == -1 && first_tls == HTTP_TLS_HOSTNAME_MISMATCH)
      snprintf(title, sizeof title,
               "%s stored nothing: the certificate is for a different hostname",
               s->id);
    else if (first_status == -1 && first_tls == HTTP_TLS_EXPIRED)
      snprintf(title, sizeof title,
               "%s stored nothing: the server's certificate has expired", s->id);
    else if (first_status == -1 && first_tls == HTTP_TLS_SELF_SIGNED)
      snprintf(title, sizeof title,
               "%s stored nothing: the server's certificate is self-signed",
               s->id);
    else if (first_status == -1 && first_tls != HTTP_TLS_NONE)
      snprintf(title, sizeof title,
               "%s stored nothing: the TLS handshake was refused", s->id);
    else if (first_status == -1)
      snprintf(title, sizeof title,
               "%s stored nothing: the request failed at the transport level",
               s->id);
    else
      snprintf(title, sizeof title, "%s stored nothing: upstream answered %ld",
               s->id, first_status);
    intel_item note = {0};
    note.remote_key      = key;
    note.title           = title;
    note.lang            = "en";
    note.record_type     = "collector-fetch-failure";
    note.properties_json = pj ? pj : "{}";
    note.tags_json       = "[\"osint-search\",\"fetch-failure\"]";
    sink->emit(sink, &note);
    free(pj);
  }

  /* The detail budget's shortfall, as data. `_detail_pending` on each record
   * says THAT record was not deepened; nothing said how many were not, so a
   * run that deepened 25 of 1,000 reported itself complete everywhere a human
   * looks. Its own remote_key beside the page-walk notice: a run can be short
   * on pages and on hops at once, and one must not overwrite the other. */
  if (st.deep_pending > 0) {
    int dsecs = hp_detail_secs();
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "source_id", s->id);
    char dslice[40] = "";
    if (g_slice_on) hp_slice_label(dslice, sizeof dslice);
    cJSON_AddStringToObject(p, "query", vars.raw ? vars.raw : "");
    if (*dslice) cJSON_AddStringToObject(p, "date_slice", dslice);
    cJSON_AddNumberToObject(p, "records_used", out);
    cJSON_AddNumberToObject(p, "detail_fetched", st.deep_done);
    cJSON_AddNumberToObject(p, "detail_failed", st.deep_failed);
    cJSON_AddNumberToObject(p, "detail_pending", st.deep_pending);
    cJSON_AddNumberToObject(p, "detail_budget_records", hp_detail_budget(s));
    cJSON_AddNumberToObject(p, "detail_budget_seconds", dsecs);
    /* "none" when the budget did not run out at all: every pending record is
     * ahead of this run's rotation start (the run that wraps round). */
    cJSON_AddStringToObject(p, "detail_budget_hit",
                            st.deep_by_time ? "time" : st.deep_cut ? "count" : "none");
    /* WHICH WINDOW WAS READ (the rotation, hpengine.h). Record indexes are
     * 0-based positions in this run's walk; the hops ran from `window_start`
     * up to, not including, `window_end`; the records outside it were emitted
     * pending. A stored start past the end of a list that shrank is reported
     * as `stored_start` beside an empty window at the end. `next_run_starts_at`
     * is -1 on a row that does not rotate (an entity run, a page_resume or
     * window_days row) or when no record reached the hop. The title and
     * `reason` say the same window 1-based, as people count. */
    int win_start = deep_from < st.deep_seq ? deep_from : st.deep_seq;
    int win_end = st.deep_cut ? st.deep_cut - 1 : st.deep_seq;
    if (win_end < win_start) win_end = win_start;
    char wtxt[128];
    hp_deep_window_text(wtxt, sizeof wtxt, deep_from, win_end, st.deep_seq);
    cJSON *dw = cJSON_AddObjectToObject(p, "detail_window");
    if (dw) {
      cJSON_AddNumberToObject(dw, "window_start", win_start);
      cJSON_AddNumberToObject(dw, "window_end", win_end);
      if (deep_from != win_start)
        cJSON_AddNumberToObject(dw, "stored_start", deep_from);
      cJSON_AddNumberToObject(dw, "records_seen", st.deep_seq);
      cJSON_AddNumberToObject(dw, "pending_before_window", st.deep_before);
      cJSON_AddNumberToObject(dw, "pending_after_window", st.deep_pending - st.deep_before);
      cJSON_AddNumberToObject(dw, "next_run_starts_at", deep_next);
      cJSON_AddBoolToObject(dw, "rotates", deep_rotate);
    }
    char reason[640];
    snprintf(reason, sizeof reason,
             "this run's detail hops read %s%s; %s; the records outside that "
             "window were emitted from the list response with "
             "`_detail_pending: true`%s",
             wtxt,
             deep_from > 0 ? ", starting where the previous run's budget stopped" : "",
             st.deep_by_time ? "the per-run detail time budget ran out"
             : st.deep_cut ? "the per-run detail request budget ran out"
             : "the hops reached the end of the list",
             !deep_rotate ? ""
             : deep_next > 0 ? "; the next run's hops start where this one's stopped"
             : "; the next run's hops start again at the first record, so the "
               "rotation reaches every record over successive runs");
    cJSON_AddStringToObject(p, "reason", reason);
    cJSON_AddStringToObject(p, "remedy", st.deep_by_time
      ? "raise JO_HP_DETAIL_SEC (0 = no clock) or re-run; the host's own pace "
        "(core/hostgate.c) is what the clock measures"
      : st.deep_cut
      ? "raise this row's detail_max, or JO_HP_DETAIL_MAX for rows that "
        "declare none — see docs/SOURCE_EXHAUSTIVENESS.md"
      : "none needed: the records before this run's start were deepened by an "
        "earlier run of the rotation, and the stored record keeps that run's "
        "detail fields (core/intel.c)");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char key[320], title[384];
    snprintf(key, sizeof key, "%.150s|detail-truncation:%.120s%s%.25s", s->id,
             vars.raw ? vars.raw : "", *dslice ? " " : "", dslice);
    /* The original wording first (docs and audits quote it), then the window. */
    snprintf(title, sizeof title,
             "%.100s deepened %d of %d records (%d pending): hops read %s",
             s->id, st.deep_done, st.deep_done + st.deep_pending, st.deep_pending,
             wtxt);
    fprintf(stderr, "[hp:%s] detail hops: %d made, %d failed, %d pending (%s budget), "
                    "read %s\n",
            s->id, st.deep_done, st.deep_failed, st.deep_pending,
            st.deep_by_time ? "time" : st.deep_cut ? "count" : "no", wtxt);
    intel_item note = {0};
    note.remote_key      = key;
    note.title           = title;
    note.lang            = "en";
    note.record_type     = "collector-truncation-notice";
    note.properties_json = pj ? pj : "{}";
    note.tags_json       = "[\"osint-search\",\"truncation-notice\"]";
    sink->emit(sink, &note);
    free(pj);
  }

  /* Schema drift, if any was measured above — one record per condition, in
   * ADDITION to whatever the walk found, never instead of it. */
  hp_shape_notices(&st, sink, &vars, out, page_max);

  free(failed_url);
  for (int i = 0; i < nh; i++) free(hdr_store[i]);
  free(url);
  free(body);
  hp_vars_free(&vars);
  return hard_error ? -1 : 0;      /* honest empty is not an error */
}

/* "collectors/pivot/table/hp3b25_jpmedia.c" -> "hp3b25_jpmedia". One
 * string per table, written once from a constructor and never freed because
 * source_def keeps a pointer, not a copy. The strings are held in a static
 * pool so they stay reachable from a global: a table whose rows all declare
 * their own collector never references its default, and LeakSanitizer
 * reported each such string as a leak (125 objects in every unit binary). */
#define HP_TABLE_NAMES_MAX 4096
static char *g_table_names[HP_TABLE_NAMES_MAX];
static int   g_ntable_names = 0;

static const char *hp_table_collector(const char *file) {
  if (!file || !*file) return NULL;
  const char *b = strrchr(file, '/');
  b = b ? b + 1 : file;
  const char *bs = strrchr(b, '\\');
  if (bs) b = bs + 1;
  size_t n = strlen(b);
  if (n > 2 && !strcmp(b + n - 2, ".c")) n -= 2;
  if (n == 0 || n > 120) return NULL;
  for (int i = 0; i < g_ntable_names; i++)
    if (strlen(g_table_names[i]) == n && !memcmp(g_table_names[i], b, n))
      return g_table_names[i];
  if (g_ntable_names >= HP_TABLE_NAMES_MAX) return NULL;   /* falls back to "osint" */
  char *out = malloc(n + 1);
  if (!out) return NULL;
  memcpy(out, b, n); out[n] = 0;
  g_table_names[g_ntable_names++] = out;
  return out;
}

void hp_register(const hp_source *specs, int n, source_def *defs,
                 const char *table) {
  const char *dflt = hp_table_collector(table);
  if (!dflt) dflt = "osint";
  for (int i = 0; i < n; i++) {
    const hp_source *s = &specs[i];
    /* A row that cannot be registered SAYS SO. This used to be a bare
     * `continue`: a row with an id and no `.url` compiled, sat in its table,
     * registered nothing, and reported nothing — the invisible nothing house
     * rule 1 is about, in the registration path rather than the fetch path.
     * Found 2026-10-21 by two rows of this batch doing exactly that (an
     * `index_url` row still needs a `.url`; the engine REPLACES it per run),
     * and the only symptom was `make registry-floor` counting one fewer
     * source than the day before. An id-less row cannot name itself, so it is
     * reported by its position in the table. */
    if (!s->id || !s->url) {
      fprintf(stderr, "[hp] NOT REGISTERED %s/%d '%s': no %s\n",
              table ? table : "(table)", i, s->id ? s->id : "(no id)",
              !s->id ? "id" : "url");
      continue;
    }
    /* A key list of any length is split whole (hp_pick_s copies a long one
     * to the heap since 2026-12-12); it used to be cut at 511 bytes and only
     * said here. */
    if (g_nspecs >= g_cspecs) {
      int nc = g_cspecs ? g_cspecs * 2 : 2048;
      const hp_source **ns = realloc((void *)g_specs, (size_t)nc * sizeof *ns);
      if (!ns) {
        /* Out of memory is the only reason a row is dropped now, and it is a
         * real failure rather than a configured limit — say so once per row. */
        fprintf(stderr, "[hp] OUT OF MEMORY registering '%s' at %d rows\n",
                s->id, g_nspecs);
        continue;
      }
      g_specs = ns;
      g_cspecs = nc;
    }
    g_specs[g_nspecs++] = s;
    g_specs_sorted = 0;
    defs[i] = (source_def){
      .id                  = s->id,
      .collector           = s->collector ? s->collector : dflt,
      .name                = s->name,
      .name_ja             = s->name_ja,
      .update_interval_sec = s->interval,
      .run                 = hp_run,
      .category            = s->category ? s->category : "investigation",
      .type                = s->type ? s->type : (s->mode == HP_HTML ? "scraped" : "api"),
      .url                 = s->portal,
      .description         = s->description,
      .license             = NULL,
      /* NULL (the default) still means "not a map layer" — right for the
       * entity-pivot services that dominate this registry. A row may now
       * opt in by declaring hp_source.layer (see hpengine.h); the field is
       * passed through untouched, never invented. */
      .layer               = s->layer,
      .free_tier           = s->free_tier,
      .engine              = "hpengine",
      .adaptive_interval   = s->adaptive_interval,
      .accepts             = s->accepts,
    };
    registry_add(&defs[i]);
  }
}

/* ── describing a row as declared (source detail API) ───────────────────── */

static const char *hp_mode_name(hp_mode m) {
  switch (m) {
    case HP_JSON:   return "json";
    case HP_HTML:   return "html";
    case HP_CSV:    return "csv";
    case HP_XML:    return "xml";
    case HP_XLSX:   return "xlsx";
    case HP_RECJAR: return "recjar";
    case HP_NDJSON: return "ndjson";
  }
  return "unknown";
}
static const char *hp_want_name(hp_want w) {
  switch (w) {
    case HP_ANY:     return "any";
    case HP_DOMAIN:  return "domain";
    case HP_IP:      return "ip";
    case HP_EMAIL:   return "email";
    case HP_NUMERIC: return "numeric";
    case HP_HASH:    return "hash";
    case HP_ICAO24:  return "icao24";
    case HP_ETH:     return "eth";
    case HP_BTC:     return "btc";
    case HP_ASN:     return "asn";
  }
  return "unknown";
}
/* The entity shape gate, for a caller that wants to know BEFORE dispatch
 * whether a row would fire (core/route_types.c): the same hp_matches() hp_run
 * applies, so the answer cannot drift from what the engine then does. */
int hp_want_matches(hp_want w, const char *entity) { return hp_matches(w, entity); }

int hp_entity_has_suffix(const char *entity, const char *suffix) {
  if (!suffix || !*suffix) return 1;
  if (!entity) return 0;
  const char *p = strstr(entity, "://");
  p = p ? p + 3 : entity;
  const char *at = strchr(p, '@');            /* an e-mail: its domain */
  if (at) p = at + 1;
  char host[256];
  size_t n = 0;
  while (p[n] && p[n] != '/' && p[n] != ':' && p[n] != '?' && p[n] != '#' &&
         n < sizeof host - 1) {
    host[n] = (char)tolower((unsigned char)p[n]);
    n++;
  }
  host[n] = '\0';
  while (n && host[n - 1] == '.') host[--n] = '\0';
  const char *sfx = suffix[0] == '.' ? suffix + 1 : suffix;
  size_t m = strlen(sfx);
  if (!m || n < m) return 0;
  if (strcasecmp(host + n - m, sfx) != 0) return 0;
  return n == m || host[n - m - 1] == '.';
}
const char *hp_want_label(hp_want w) { return hp_want_name(w); }

static void hp_desc_str(cJSON *o, const char *k, const char *v) {
  if (v && *v) cJSON_AddStringToObject(o, k, v);
}
static void hp_desc_int(cJSON *o, const char *k, int v) {
  if (v) cJSON_AddNumberToObject(o, k, v);
}
/* Every entity token the engine expands, in one place. {Q} is the raw
 * POST-body form; the rest are the {q…} family hp_vars renders. */
static void hp_desc_tokens(cJSON *arr, const char *tmpl) {
  static const char *toks[] = { "{q}", "{qd}", "{qc}", "{qh}", "{qu}", "{ql}",
                                "{qU}", "{qn}", "{qsql}", "{qjson}", "{qlat}", "{qlon}", "{qa}", "{qb}",
                                "{Q}", NULL };
  if (!tmpl) return;
  for (int i = 0; toks[i]; i++) {
    if (!strstr(tmpl, toks[i])) continue;
    int dup = 0; cJSON *e;
    cJSON_ArrayForEach(e, arr)
      if (cJSON_IsString(e) && !strcmp(e->valuestring, toks[i])) { dup = 1; break; }
    if (!dup) cJSON_AddItemToArray(arr, cJSON_CreateString(toks[i]));
  }
}

/* A row takes an entity when its URL or body carries a token — or when it
 * declares filter_query: a bulk file (OFAC's sdn.csv, the IRS exempt-orgs
 * zip, OurAirports) fetched whole and filtered by the entity locally is an
 * entity pivot too, and 18 such rows read as rule-3 "never runs" until this
 * counted them (2026-10-18). */
int hp_source_uses_entity(const char *id) {
  const hp_source *s = hp_lookup(id);
  if (!s) return 0;
  return hp_uses_entity(s->url) || hp_uses_entity(s->post_body) || s->filter_query;
}

char *hp_describe_json(const char *id) {
  const hp_source *s = hp_lookup(id);
  if (!s) return NULL;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "engine", "hpengine");
  cJSON_AddStringToObject(o, "id", s->id);
  cJSON_AddStringToObject(o, "mode", hp_mode_name(s->mode));
  cJSON_AddStringToObject(o, "want", hp_want_name(s->want));

  int uses = hp_uses_entity(s->url) || hp_uses_entity(s->post_body) || s->filter_query;
  const char *kind = uses ? (s->interval > 0 ? "scheduled-pivot" : "pivot")
                          : (s->interval > 0 ? "scheduled" : "unreachable");
  cJSON_AddStringToObject(o, "kind", kind);
  cJSON_AddBoolToObject(o, "uses_entity", uses);
  cJSON *toks = cJSON_CreateArray();
  hp_desc_tokens(toks, s->url);
  hp_desc_tokens(toks, s->post_body);
  cJSON_AddItemToObject(o, "entity_tokens", toks);
  {
    int dt = (s->url && (strstr(s->url, "{date") || strstr(s->url, "{ago:") || strstr(s->url, "{epoch")))
          || (s->post_body && (strstr(s->post_body, "{date") || strstr(s->post_body, "{ago:") ||
                               strstr(s->post_body, "{epoch")));
    cJSON_AddBoolToObject(o, "uses_date_tokens", dt);
  }

  /* request */
  cJSON *req = cJSON_CreateObject();
  cJSON_AddStringToObject(req, "method", s->post_body ? "POST" : "GET");
  hp_desc_str(req, "url", s->url);
  hp_desc_str(req, "post_body", s->post_body);
  hp_desc_str(req, "content_type", s->content_type);
  {
    cJSON *h = cJSON_CreateArray();
    for (int i = 0; i < 5 && s->headers[i]; i++)
      cJSON_AddItemToArray(h, cJSON_CreateString(s->headers[i]));
    cJSON_AddItemToObject(req, "headers", h);
  }
  hp_desc_str(req, "key_env", s->key_env);
  hp_desc_str(req, "key_env2", s->key_env2);
  hp_desc_str(req, "token_url", s->token_url);
  hp_desc_str(req, "token_path", s->token_path);
  hp_desc_str(req, "index_url", s->index_url);
  hp_desc_str(req, "index_href_must", s->index_href_must);
  hp_desc_str(req, "index_capture", s->index_capture);
  hp_desc_int(req, "session", s->session);
  hp_desc_str(req, "form_url", s->form_url);
  hp_desc_str(req, "form_fields", s->form_fields);
  hp_desc_str(req, "charset", s->charset);
  hp_desc_int(req, "timeout_ms", s->timeout_ms);
  hp_desc_int(req, "tz_minutes", s->tz_minutes);
  hp_desc_int(req, "date_back", s->date_back);
  hp_desc_str(req, "date_step", s->date_step);
  hp_desc_str(req, "date_field", s->date_field);
  hp_desc_int(req, "page_delay_ms", s->page_delay_ms);
  hp_desc_int(req, "filter_query", s->filter_query);
  cJSON_AddItemToObject(o, "request", req);

  /* parsing */
  cJSON *pa = cJSON_CreateObject();
  hp_desc_str(pa, "array_path", s->array_path);
  hp_desc_str(pa, "title_keys", s->title_keys);
  hp_desc_str(pa, "id_keys", s->id_keys);
  hp_desc_str(pa, "require_keys", s->require_keys);
  hp_desc_str(pa, "outcome_when", s->outcome_when);
  hp_desc_str(pa, "empty_when", s->empty_when);
  hp_desc_str(pa, "link_keys", s->link_keys);
  hp_desc_str(pa, "link_tmpl", s->link_tmpl);
  hp_desc_str(pa, "link_prop", s->link_prop);
  hp_desc_str(pa, "date_keys", s->date_keys);
  hp_desc_str(pa, "body_keys", s->body_keys);
  hp_desc_str(pa, "lat_key", s->lat_key);
  hp_desc_str(pa, "lon_key", s->lon_key);
  hp_desc_str(pa, "latlon_key", s->latlon_key);
  hp_desc_str(pa, "lonlat_key", s->lonlat_key);
  hp_desc_int(pa, "csv_no_header", s->csv_no_header);
  hp_desc_str(pa, "csv_delim", s->csv_delim);
  hp_desc_str(pa, "csv_comment", s->csv_comment);
  hp_desc_int(pa, "csv_skip_lines", s->csv_skip_lines);
  hp_desc_int(pa, "json_lenient", s->json_lenient);
  hp_desc_str(pa, "img_must", s->img_must);
  hp_desc_int(pa, "img_id_basename", s->img_id_basename);
  hp_desc_int(pa, "object_map", s->object_map);
  hp_desc_int(pa, "link_digits", s->link_digits);
  hp_desc_int(pa, "table_follow", s->table_follow);
  hp_desc_str(pa, "table_header_must", s->table_header_must);
  hp_desc_int(pa, "table_span_left", s->table_span_left);
  hp_desc_str(pa, "table_fill_down", s->table_fill_down);
  hp_desc_str(pa, "json_attr", s->json_attr);
  hp_desc_str(pa, "string_path", s->string_path);
  hp_desc_str(pa, "xlsx_sheet", s->xlsx_sheet);
  hp_desc_int(pa, "xlsx_sheet_index", s->xlsx_sheet_index);
  hp_desc_int(pa, "xlsx_sheet_all", s->xlsx_sheet_all);
  hp_desc_int(pa, "zip_all_entries", s->zip_all_entries);
  hp_desc_str(pa, "href_must", s->href_must);
  hp_desc_str(pa, "base", s->base);
  hp_desc_str(pa, "table_must", s->table_must);
  hp_desc_int(pa, "table_index", s->table_index);
  hp_desc_int(pa, "table_skip_rows", s->table_skip_rows);
  hp_desc_int(pa, "max_items", s->max_items);
  hp_desc_str(pa, "record_type", s->record_type);
  hp_desc_str(pa, "lang", s->lang);
  hp_desc_str(pa, "tags", s->tags);
  cJSON_AddItemToObject(o, "parsing", pa);

  /* detail hop */
  cJSON *dh = cJSON_CreateObject();
  cJSON_AddBoolToObject(dh, "declared", s->detail_url != NULL);
  hp_desc_str(dh, "detail_url", s->detail_url);
  hp_desc_str(dh, "detail_key", s->detail_key);
  hp_desc_str(dh, "detail_path", s->detail_path);
  hp_desc_int(dh, "detail_max", s->detail_max);
  hp_desc_int(dh, "detail_html_kv", s->detail_html_kv);
  cJSON_AddItemToObject(o, "detail_hop", dh);

  /* paging */
  cJSON *pg = cJSON_CreateObject();
  const char *strategy =
      s->next_path ? "next_path"
    : s->page_param ? "page_param"
    : ((s->url && (strstr(s->url, "{page}") || strstr(s->url, "{offset}")))
       || (s->post_body && (strstr(s->post_body, "{page}") || strstr(s->post_body, "{offset}"))))
        ? "url_token"
    : s->page_walk ? "page_walk" : "single_request";
  cJSON_AddStringToObject(pg, "strategy", strategy);
  hp_desc_str(pg, "next_path", s->next_path);
  hp_desc_str(pg, "next_tmpl", s->next_tmpl);
  hp_desc_str(pg, "next_body", s->next_body);
  hp_desc_str(pg, "page_param", s->page_param);
  hp_desc_int(pg, "page_start", s->page_start);
  hp_desc_int(pg, "page_zero_based", s->page_zero_based);
  hp_desc_int(pg, "page_size", s->page_size);
  hp_desc_int(pg, "page_max", s->page_max);
  hp_desc_int(pg, "page_walk", s->page_walk);
  /* A cycling row's page_max is NOT the size of what it reads — it is the size
   * of one slice, and the collection arrives over however many runs the cycle
   * takes. A client shown `page_max: 20` and nothing else would describe the
   * row as reading 20 pages, full stop, which is the misreading the truncation
   * notice's own title had to be rewritten to avoid. */
  hp_desc_int(pg, "page_resume", s->page_resume);
  hp_desc_int(pg, "snapshot", s->snapshot);
  /* The engine refuses page_resume on four static shapes (hp_run's resume_on
   * block), and this description used to promise a cycle for every row that
   * merely DECLARED it — PNCP_BR_ARMY_CONTRACTS and BR_PNCP_CONTRATACOES carry
   * a {date…} token and JO39_CN_PALACE_MUSEUM_COLLECTION a {page} token, so
   * the source page said "reads the collection over a cycle" about rows that
   * re-read the same slice every run (audit 2026-11-07). Same tests, same
   * order, so the two cannot disagree again without one of them changing. */
  if (s->page_resume) {
    const char *why_not =
        s->window_days > 0
          ? "window_days owns this row's reading position"
      : (datetok_moving_present(s->url) || datetok_moving_present(s->post_body))
          ? "a {date…}/{ago…}/{epoch…} token: a stored URL would pin one day forever"
      : (hp_has_page_token(s->url) || hp_has_page_token(s->post_body))
          ? "a {page}/{offset} token: the position is not readable from the URL"
      : (!s->page_param && !s->next_path && !s->page_walk)
          ? "the row declares no paging"
          : NULL;
    cJSON_AddBoolToObject(pg, "page_resume_effective", why_not == NULL);
    if (why_not) {
      char note[256];
      snprintf(note, sizeof note, "declares page_resume but does NOT cycle: %s, "
               "so each run re-reads the same slice", why_not);
      cJSON_AddStringToObject(pg, "page_resume_note", note);
    } else {
      cJSON_AddStringToObject(pg, "page_resume_note",
        "reads the collection over a cycle: one ceiling's worth per run, "
        "resuming where the previous run stopped");
    }
  }
  /* The OTHER cycle axis. A source page that showed only page_resume would
   * describe a window row as having no cycle at all, which is the opposite of
   * the truth, and the two are mutually exclusive on one row by design. */
  hp_desc_int(pg, "window_days", s->window_days);
  hp_desc_str(pg, "window_from", s->window_from);
  hp_desc_str(pg, "slice_from", s->slice_from);
  if (s->window_days > 0)
    cJSON_AddStringToObject(pg, "window_resume_note",
      "reads the collection one date window at a time, walking forward from "
      "window_from and then staying on the trailing window as a live tail");
  cJSON_AddItemToObject(o, "paging", pg);

  /* registration-level facts the def also carries, repeated so the engine
   * object is self-contained */
  hp_desc_str(o, "collector", s->collector);
  hp_desc_str(o, "category", s->category);
  hp_desc_str(o, "type", s->type);
  hp_desc_str(o, "portal", s->portal);
  hp_desc_str(o, "layer", s->layer);
  cJSON_AddNumberToObject(o, "interval", s->interval);
  /* The declared interval is the cadence only when this is 0; with it set,
   * the scheduler's measured freshness interval (source_sched_state) is. */
  cJSON_AddBoolToObject(o, "adaptive_interval", s->adaptive_interval != 0);
  cJSON_AddBoolToObject(o, "free_tier", s->free_tier != 0);

  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js;
}
