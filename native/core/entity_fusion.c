/* core/entity_fusion.c — see entity_fusion.h and core/fusion_keys.def.
 *
 * Pure: no database, no I/O. core/dataapi.c feeds it rows and features. */
#include "entity_fusion.h"
#include "layertab.h"
#include "camera_feed.h"
#include "../lib/joclock.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* ── the rule table ─────────────────────────────────────────────────────── */

#define FUSE(DT, MOT, IDC, URLK, PROX, NAMEK, TIMEK) \
  { DT, MOT, IDC, URLK, PROX, NAMEK, TIMEK },
#define FUSE_HOST_ALIAS(ALIAS, CANON, WHY)
static const fusion_rule RULES[] = {
#include "fusion_keys.def"
};
#undef FUSE
#undef FUSE_HOST_ALIAS

/* Host aliases for `@host:` key parts (fusion_keys.def FUSE_HOST_ALIAS):
 * one deployment served under two names, measured, never guessed. */
typedef struct { const char *alias, *canon; } host_alias;
#define FUSE(DT, MOT, IDC, URLK, PROX, NAMEK, TIMEK)
#define FUSE_HOST_ALIAS(ALIAS, CANON, WHY) { ALIAS, CANON },
static const host_alias HOST_ALIASES[] = {
#include "fusion_keys.def"
  { NULL, NULL }
};
#undef FUSE
#undef FUSE_HOST_ALIAS
enum { NRULES = (int)(sizeof RULES / sizeof *RULES) };

int fusion_rule_count(void) { return NRULES; }
const fusion_rule *fusion_rule_at(int i) {
  return (i >= 0 && i < NRULES) ? &RULES[i] : NULL;
}
const fusion_rule *fusion_rule_for_data_type(const char *dt) {
  if (!dt) return NULL;
  for (int i = 0; i < NRULES; i++)
    if (!strcmp(RULES[i].data_type, dt)) return &RULES[i];
  return NULL;
}
const fusion_rule *fusion_rule_for_layer(const char *layer_id) {
  const layer_row *lr = layertab_get(layer_id);
  return lr ? fusion_rule_for_data_type(lr->data_type) : NULL;
}

static int is_moving(const fusion_rule *r) {
  return r && r->motion && !strcmp(r->motion, "moving");
}

/* ── small helpers ──────────────────────────────────────────────────────── */

/* Scalar → text: strings as-is, integral numbers without a fraction. NULL for
 * anything else (objects, arrays, booleans, null). */
static int scalar_text(const cJSON *v, char *out, size_t cap) {
  if (cJSON_IsString(v) && v->valuestring) {
    snprintf(out, cap, "%s", v->valuestring);
    return out[0] != 0;
  }
  if (cJSON_IsNumber(v) && isfinite(v->valuedouble)) {
    double d = v->valuedouble;
    if (d == floor(d) && fabs(d) < 1e15) snprintf(out, cap, "%.0f", d);
    else snprintf(out, cap, "%.10g", d);
    return 1;
  }
  return 0;
}

static void trim(char *s) {
  size_t n = strlen(s), a = 0;
  while (a < n && isspace((unsigned char)s[a])) a++;
  while (n > a && isspace((unsigned char)s[n - 1])) n--;
  memmove(s, s + a, n - a);
  s[n - a] = 0;
}
static void upcase(char *s) { for (; *s; s++) *s = (char)toupper((unsigned char)*s); }
static void lowcase(char *s) { for (; *s; s++) *s = (char)tolower((unsigned char)*s); }
static int all_char(const char *s, char c) { for (; *s; s++) if (*s != c) return 0; return 1; }
static int all_digits(const char *s) {
  if (!*s) return 0;
  for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
  return 1;
}

/* Normalise `v` (in place, `cap` bytes) under `pattern`; 1 = a valid key. */
static int pattern_norm(const char *pattern, char *v, size_t cap) {
  trim(v);
  if (!v[0]) return 0;
  size_t n = strlen(v);
  if (!strcmp(pattern, "hex6")) {
    /* A Mode-S address. adsb.fi marks non-ICAO (TIS-B/anonymous) addresses
     * with a leading '~': those are not an aircraft identity. */
    if (n != 6) return 0;
    for (size_t i = 0; i < n; i++) if (!isxdigit((unsigned char)v[i])) return 0;
    lowcase(v);
    return !all_char(v, '0');
  }
  if (!strcmp(pattern, "mmsi")) {
    if (n != 9 || !all_digits(v)) return 0;
    return strcmp(v, "000000000") && strcmp(v, "111111111") &&
           strcmp(v, "123456789") && strcmp(v, "999999999");
  }
  if (!strcmp(pattern, "imo")) {
    char t[32]; size_t k = 0;
    const char *p = v;
    if (!strncasecmp(p, "IMO", 3)) p += 3;
    for (; *p && k + 1 < sizeof t; p++) if (!isspace((unsigned char)*p)) t[k++] = *p;
    t[k] = 0;
    if (k != 7 || !all_digits(t)) return 0;
    int sum = 0;                                  /* IMO check digit */
    for (int i = 0; i < 6; i++) sum += (t[i] - '0') * (7 - i);
    if (sum % 10 != t[6] - '0') return 0;
    snprintf(v, cap, "%s", t);
    return 1;
  }
  if (!strcmp(pattern, "digits")) {
    if (n > 12 || !all_digits(v) || all_char(v, '0')) return 0;
    const char *p = v; while (*p == '0' && p[1]) p++;     /* 00123 == 123 */
    memmove(v, p, strlen(p) + 1);
    return 1;
  }
  if (!strcmp(pattern, "icao4")) {
    if (n != 4) return 0;
    upcase(v);
    if (!isupper((unsigned char)v[0])) return 0;
    for (size_t i = 1; i < 4; i++) if (!isalnum((unsigned char)v[i])) return 0;
    return 1;
  }
  if (!strcmp(pattern, "iata3")) {
    if (n != 3) return 0;
    upcase(v);
    for (size_t i = 0; i < 3; i++) if (!isupper((unsigned char)v[i])) return 0;
    return 1;
  }
  if (!strcmp(pattern, "locode")) {
    char t[16]; size_t k = 0;
    for (const char *p = v; *p && k + 1 < sizeof t; p++)
      if (!isspace((unsigned char)*p)) t[k++] = (char)toupper((unsigned char)*p);
    t[k] = 0;
    if (k != 5 || !isupper((unsigned char)t[0]) || !isupper((unsigned char)t[1]))
      return 0;
    for (int i = 2; i < 5; i++) if (!isalnum((unsigned char)t[i])) return 0;
    snprintf(v, cap, "%s", t);
    return 1;
  }
  if (!strcmp(pattern, "qid")) {
    const char *p = strrchr(v, '/');            /* …/entity/Q123 */
    p = p ? p + 1 : v;
    if ((p[0] != 'Q' && p[0] != 'q') || !all_digits(p + 1)) return 0;
    char t[32]; snprintf(t, sizeof t, "Q%s", p + 1);
    snprintf(v, cap, "%s", t);
    return 1;
  }
  if (!strcmp(pattern, "nsid")) {
    /* A namespaced id ("OSM_264462571", "KOBAN_292943639", "N02_003"): a
     * bare number is a source-local row number and never crosses sources. */
    if (n < 4 || n > 160 || !isalpha((unsigned char)v[0])) return 0;
    const char *sep = strpbrk(v, "_:/-");
    return sep && sep[1] != 0;
  }
  if (!strcmp(pattern, "reg")) {
    char t[24]; size_t k = 0; int letter = 0;
    for (const char *p = v; *p; p++) {
      if (*p == '-' || isspace((unsigned char)*p)) continue;
      if (!isalnum((unsigned char)*p) || k + 1 >= sizeof t) return 0;
      t[k] = (char)toupper((unsigned char)*p);
      if (isalpha((unsigned char)t[k])) letter = 1;
      k++;
    }
    t[k] = 0;
    if (k < 3 || k > 10 || !letter) return 0;
    snprintf(v, cap, "%s", t);
    return 1;
  }
  if (!strcmp(pattern, "ip")) {
    unsigned char buf[16];
    char t[64];
    if (inet_pton(AF_INET, v, buf) == 1)  { inet_ntop(AF_INET, buf, t, sizeof t); }
    else if (inet_pton(AF_INET6, v, buf) == 1) { inet_ntop(AF_INET6, buf, t, sizeof t); }
    else return 0;
    snprintf(v, cap, "%s", t);
    return 1;
  }
  if (!strcmp(pattern, "any")) return n <= 200;
  return 0;                                     /* unknown pattern: no key */
}

/* Iterate a '|'-separated class list: "class:pattern:scope=p1,p2". */
typedef struct { char cls[48]; char pat[16]; char scope; char props[512]; } idclass;

static int next_class(const char **pp, idclass *c) {
  const char *p = *pp;
  if (!p || !*p) return 0;
  const char *bar = strchr(p, '|');
  size_t len = bar ? (size_t)(bar - p) : strlen(p);
  *pp = bar ? bar + 1 : p + len;
  char tmp[640];
  if (len >= sizeof tmp) return next_class(pp, c);
  memcpy(tmp, p, len); tmp[len] = 0;
  char *a = strchr(tmp, ':');
  char *b = a ? strchr(a + 1, ':') : NULL;
  char *eq = b ? strchr(b + 1, '=') : NULL;
  if (!a || !b || !eq) return next_class(pp, c);
  *a = *b = *eq = 0;
  if (strlen(tmp) >= sizeof c->cls || strlen(a + 1) >= sizeof c->pat)
    return next_class(pp, c);                   /* over-long: not a class */
  memcpy(c->cls, tmp, strlen(tmp) + 1);
  memcpy(c->pat, a + 1, strlen(a + 1) + 1);
  c->scope = b[1] == 's' ? 's' : 'g';
  if (strlen(eq + 1) >= sizeof c->props) return next_class(pp, c);
  memcpy(c->props, eq + 1, strlen(eq + 1) + 1);
  return 1;
}

/* Call fn(prop, ctx) for each name of a ','-separated list. */
static void each_name(const char *list, void (*fn)(const char *, void *),
                      void *ctx) {
  if (!list) return;
  const char *p = list;
  while (*p) {
    const char *c = strchr(p, ',');
    size_t n = c ? (size_t)(c - p) : strlen(p);
    if (n && n < 128) {
      char k[128]; memcpy(k, p, n); k[n] = 0;
      fn(k, ctx);
    }
    if (!c) break;
    p = c + 1;
  }
}

/* ── time ───────────────────────────────────────────────────────────────── */

static double parse_iso(const char *s) {
  int Y, M, D, h = 0, m = 0; double sec = 0;
  if (!s || sscanf(s, "%d-%d-%d%*[T ]%d:%d:%lf", &Y, &M, &D, &h, &m, &sec) < 3)
    return -1;
  struct tm tm; memset(&tm, 0, sizeof tm);
  tm.tm_year = Y - 1900; tm.tm_mon = M - 1; tm.tm_mday = D;
  tm.tm_hour = h; tm.tm_min = m; tm.tm_sec = (int)sec;
  time_t t = timegm(&tm);
  if (t == (time_t)-1) return -1;
  double frac = sec - floor(sec);
  /* A numeric offset ("+09:00") moves the instant; "Z"/none is UTC. */
  const char *tz = strpbrk(s + 10, "+-Z");
  if (tz && *tz != 'Z' && tz > s + 12) {
    int oh = 0, om = 0;
    if (sscanf(tz + 1, "%d:%d", &oh, &om) >= 1) {
      double off = oh * 3600.0 + om * 60.0;
      return (double)t + frac + (*tz == '+' ? -off : off);
    }
  }
  return (double)t + frac;
}

/* Seconds since the epoch from a number (s or ms) or an ISO/epoch string. */
static double value_time(const cJSON *v) {
  if (cJSON_IsNumber(v)) {
    double d = v->valuedouble;
    if (!isfinite(d) || d <= 0) return -1;
    if (d > 1e12) d /= 1000.0;                  /* milliseconds */
    return d > 1e8 ? d : -1;                    /* a duration is not a time */
  }
  if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
    if (all_digits(v->valuestring)) {
      double d = atof(v->valuestring);
      if (d > 1e12) d /= 1000.0;
      return d > 1e8 ? d : -1;
    }
    return parse_iso(v->valuestring);
  }
  return -1;
}

typedef struct { const cJSON *props; double t; } tctx;
static void time_one(const char *k, void *vp) {
  tctx *c = vp;
  if (c->t >= 0) return;
  c->t = value_time(cJSON_GetObjectItemCaseSensitive(c->props, k));
}
static double fix_time(const fusion_rule *r, const cJSON *props,
                       const char *published_at, const char *fetched_at) {
  tctx c = { props, -1 };
  each_name(r->time_keys, time_one, &c);
  if (c.t < 0 && published_at) c.t = parse_iso(published_at);
  if (c.t < 0 && fetched_at)   c.t = parse_iso(fetched_at);
  return c.t;
}

/* ── normalisers ────────────────────────────────────────────────────────── */

char *fusion_norm_name(const char *s) {
  if (!s) return NULL;
  size_t n = strlen(s);
  char *o = malloc(n + 1);
  if (!o) return NULL;
  size_t k = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c >= 0x80) o[k++] = (char)c;
    else if (isalnum(c)) o[k++] = (char)tolower(c);
  }
  o[k] = 0;
  if (k < 3) { free(o); return NULL; }
  return o;
}

static int is_buster(const char *name, size_t nlen, const char *val, size_t vlen) {
  static const char *B[] = { "t", "ts", "_", "_t", "time", "timestamp", "rand",
                             "random", "r", "nocache", "cb", "cachebuster",
                             "cache", "dummy", "rnd", NULL };
  for (int i = 0; B[i]; i++)
    if (strlen(B[i]) == nlen && !strncasecmp(name, B[i], nlen)) return 1;
  if (nlen == 1 && (name[0] == 'v' || name[0] == 'V')) {   /* ?v=1765… only */
    if (!vlen) return 0;
    for (size_t i = 0; i < vlen; i++) if (!isdigit((unsigned char)val[i])) return 0;
    return 1;
  }
  return 0;
}

char *fusion_norm_url(const char *u) {
  if (!u) return NULL;
  while (isspace((unsigned char)*u)) u++;
  const char *p;
  if (!strncasecmp(u, "https://", 8)) p = u + 8;
  else if (!strncasecmp(u, "http://", 7)) p = u + 7;
  else return NULL;
  size_t n = strlen(p);
  if (!n) return NULL;
  char *o = malloc(n + 1);
  if (!o) return NULL;
  size_t k = 0, i = 0;
  for (; i < n && p[i] != '/' && p[i] != '?' && p[i] != '#'; i++)
    o[k++] = (char)tolower((unsigned char)p[i]);
  if (k == 0) { free(o); return NULL; }
  for (; i < n && p[i] != '?' && p[i] != '#'; i++) o[k++] = p[i];
  while (k > 0 && o[k - 1] == '/') k--;
  if (i < n && p[i] == '?') {
    i++;
    int first = 1;
    while (i < n && p[i] != '#') {
      size_t a = i;
      while (i < n && p[i] != '&' && p[i] != '#') i++;
      size_t len = i - a;
      const char *eq = memchr(p + a, '=', len);
      size_t nl = eq ? (size_t)(eq - (p + a)) : len;
      const char *val = eq ? eq + 1 : p + a + len;
      size_t vl = eq ? len - nl - 1 : 0;
      if (len && !is_buster(p + a, nl, val, vl)) {
        o[k++] = first ? '?' : '&';
        first = 0;
        memcpy(o + k, p + a, len); k += len;
      }
      if (i < n && p[i] == '&') i++;
    }
  }
  o[k] = 0;
  return o;
}

/* ── one row's keys ─────────────────────────────────────────────────────── */

static int push(char ***arr, int *n, char *s) {
  if (!s) return -1;
  for (int i = 0; i < *n; i++) if (!strcmp((*arr)[i], s)) { free(s); return 0; }
  char **na = realloc(*arr, (size_t)(*n + 1) * sizeof *na);
  if (!na) { free(s); return -1; }
  *arr = na; (*arr)[(*n)++] = s;
  return 1;
}

typedef struct {
  const cJSON *props; const idclass *c; int src;
  fusion_row *r;                    /* fill mode                             */
  cJSON *out;                       /* display mode: array of "class=value"  */
} idctx;

/* One part of a key spec: a property's scalar, or `@host:<prop>` — the
 * lower-cased host of the URL in <prop>. */
static int part_text(const cJSON *props, const char *part, char *out, size_t cap) {
  if (!strncmp(part, "@host:", 6)) {
    const cJSON *u = cJSON_GetObjectItemCaseSensitive(props, part + 6);
    if (!cJSON_IsString(u) || !u->valuestring) return 0;
    const char *p = strstr(u->valuestring, "://");
    if (!p) return 0;
    p += 3;
    size_t n = strcspn(p, "/?#:");
    if (!n || n >= cap) return 0;
    for (size_t i = 0; i < n; i++) out[i] = (char)tolower((unsigned char)p[i]);
    out[n] = 0;
    for (const host_alias *h = HOST_ALIASES; h->alias; h++)
      if (!strcmp(out, h->alias)) {
        if (strlen(h->canon) >= cap) return 0;
        snprintf(out, cap, "%s", h->canon);
        break;
      }
    return 1;
  }
  return scalar_text(cJSON_GetObjectItemCaseSensitive(props, part), out, cap);
}

/* A key spec: one part, or parts joined by '+' which COMPOSE (all must be
 * present; the same `+` composes / `,` chooses rule as id_keys, house rule
 * 4b). "platform_host+upstream_id" is a camera's id on ITS platform. */
static int spec_text(const cJSON *props, const char *spec, char *out, size_t cap) {
  if (!strchr(spec, '+')) return part_text(props, spec, out, cap);
  size_t w = 0;
  const char *p = spec;
  while (*p) {
    const char *e = strchr(p, '+');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    char part[128], val[256];
    if (!n || n >= sizeof part) return 0;
    memcpy(part, p, n); part[n] = 0;
    if (!part_text(props, part, val, sizeof val)) return 0;
    trim(val);
    size_t vl = strlen(val);
    if (!vl || w + vl + 2 >= cap) return 0;
    if (w) out[w++] = '|';
    memcpy(out + w, val, vl); w += vl;
    out[w] = 0;
    if (!e) break;
    p = e + 1;
  }
  return w > 0;
}

static void id_one(const char *k, void *vp) {
  idctx *x = vp;
  char v[256];
  if (!spec_text(x->props, k, v, sizeof v))
    return;
  if (!pattern_norm(x->c->pat, v, sizeof v)) return;
  if (x->r) {
    size_t L = strlen(x->c->cls) + strlen(v) + 24;
    char *key = malloc(L);
    if (!key) return;
    if (x->c->scope == 's')
      snprintf(key, L, "%s\x1f%d\x1f%s", x->c->cls, x->src, v);
    else
      snprintf(key, L, "%s\x1f%s", x->c->cls, v);
    push(&x->r->ids, &x->r->nids, key);
  }
  if (x->out) {
    char disp[320];
    snprintf(disp, sizeof disp, "%s=%s", x->c->cls, v);
    cJSON *e;
    cJSON_ArrayForEach(e, x->out) if (!strcmp(e->valuestring, disp)) return;
    cJSON_AddItemToArray(x->out, cJSON_CreateString(disp));
  }
}

typedef struct { const cJSON *props; fusion_row *r; cJSON *out;
                 const char *props_json; const char *source_id; } urlctx;

static void url_add(urlctx *x, const char *raw) {
  char *nu = fusion_norm_url(raw);
  if (!nu) return;
  if (x->r) push(&x->r->urls, &x->r->nurls, strdup(nu));
  if (x->out) {
    int dup = 0; cJSON *e;
    cJSON_ArrayForEach(e, x->out) if (!strcmp(e->valuestring, nu)) dup = 1;
    if (!dup) cJSON_AddItemToArray(x->out, cJSON_CreateString(nu));
  }
  free(nu);
}

static void url_one(const char *k, void *vp) {
  urlctx *x = vp;
  if (!strcmp(k, "@feed")) {
    /* The camera's own image as camera_feed.c resolves it from any key shape
     * (the hpengine camera tables keep the upstream's names). Record-level
     * targets only: a per-view image belongs to a view, not to the camera. */
    if (!x->props_json) return;
    camera_feed_target t[8];
    int got = camera_feed_resolve(x->props_json, x->source_id, t, 8);
    int have = got < 8 ? got : 8;
    for (int i = 0; i < have; i++)
      if (!t[i].suffix[0] && t[i].url) url_add(x, t[i].url);
    camera_feed_free(t, have);
    return;
  }
  cJSON *v = cJSON_GetObjectItemCaseSensitive(x->props, k);
  if (cJSON_IsString(v) && v->valuestring) url_add(x, v->valuestring);
}

typedef struct { const cJSON *props; char *name; } namectx;
static void name_one(const char *k, void *vp) {
  namectx *x = vp;
  if (x->name) return;
  cJSON *v = cJSON_GetObjectItemCaseSensitive(x->props, k);
  if (cJSON_IsString(v) && v->valuestring) x->name = fusion_norm_name(v->valuestring);
}

/* Proximity needs a point that IS the thing's position. A record that says
 * its point is approximate (geo_uncertain, or a geo_precision coarser than an
 * exact fix: a city or prefecture centroid) shares that point with every
 * other record placed at the same centroid, so "same name, same point" would
 * merge two different webcams both called "Tokyo". Measured on the cameras
 * layer 2026-12-09 (docs/entity-fusion-audit-2026-12-09.md). */
static int precise_position(const cJSON *props) {
  if (!props) return 1;
  const cJSON *u = cJSON_GetObjectItemCaseSensitive(props, "geo_uncertain");
  if (cJSON_IsTrue(u) || (cJSON_IsNumber(u) && u->valuedouble != 0) ||
      (cJSON_IsString(u) && u->valuestring && u->valuestring[0] &&
       strcmp(u->valuestring, "0") && strcasecmp(u->valuestring, "false")))
    return 0;
  /* A point GEOCODED from the record's own name or text is a function of
   * that name: two records called "Tokyo" geocode to the same point, so
   * proximity would only restate the name. Measured: tabi_cam and
   * webcamendirect both carry "Tokyo" at Nominatim's Tokyo point with
   * geo_precision "exact" and geo_provenance "geocoded:nominatim". */
  const cJSON *gv = cJSON_GetObjectItemCaseSensitive(props, "geo_provenance");
  if (cJSON_IsString(gv) && gv->valuestring &&
      (!strncasecmp(gv->valuestring, "geocoded", 8) ||
       !strncasecmp(gv->valuestring, "llm", 3) ||
       strstr(gv->valuestring, "centroid")))
    return 0;
  const cJSON *p = cJSON_GetObjectItemCaseSensitive(props, "geo_precision");
  if (cJSON_IsString(p) && p->valuestring && p->valuestring[0]) {
    static const char *OK[] = { "exact", "point", "address", "building",
                                "rooftop", "street", NULL };
    for (int i = 0; OK[i]; i++) if (!strcasecmp(p->valuestring, OK[i])) return 1;
    return 0;
  }
  return 1;
}

void fusion_row_fill(fusion_row *r, const fusion_rule *rule, int src,
                     const char *source_id, const cJSON *props,
                     const char *props_json, const char *title,
                     const char *published_at, const char *fetched_at,
                     double lat, double lon, int has_pos) {
  memset(r, 0, sizeof *r);
  r->src = src;
  r->lat = lat; r->lon = lon;
  r->has_pos = has_pos && isfinite(lat) && isfinite(lon) &&
               fabs(lat) <= 90 && fabs(lon) <= 180;
  r->t = -1;
  if (!rule) return;
  if (props) {
    const char *p = rule->id_classes;
    idclass c;
    while (next_class(&p, &c)) {
      idctx x = { props, &c, src, r, NULL };
      each_name(c.props, id_one, &x);
    }
    if (rule->url_keys && rule->url_keys[0]) {
      urlctx u = { props, r, NULL, props_json, source_id };
      each_name(rule->url_keys, url_one, &u);
    }
  }
  if (rule->prox_m > 0 && precise_position(props)) {
    namectx n = { props, NULL };
    if (props) each_name(rule->name_keys, name_one, &n);
    if (!n.name && title) n.name = fusion_norm_name(title);
    r->name = n.name;
  }
  if (is_moving(rule)) r->t = fix_time(rule, props, published_at, fetched_at);
}

void fusion_row_clear(fusion_row *r) {
  if (!r) return;
  for (int i = 0; i < r->nids; i++) free(r->ids[i]);
  for (int i = 0; i < r->nurls; i++) free(r->urls[i]);
  free(r->ids); free(r->urls); free(r->name);
  memset(r, 0, sizeof *r);
}

/* ── grouping ───────────────────────────────────────────────────────────── */

typedef struct {
  int *parent;
  int **srcs; int *nsrc;            /* distinct sources per root             */
  unsigned char *basis;
} uf;

static int uf_find(uf *u, int x) {
  while (u->parent[x] != x) { u->parent[x] = u->parent[u->parent[x]]; x = u->parent[x]; }
  return x;
}

static int src_overlap(uf *u, int a, int b) {
  for (int i = 0; i < u->nsrc[a]; i++)
    for (int j = 0; j < u->nsrc[b]; j++)
      if (u->srcs[a][i] == u->srcs[b][j]) return 1;
  return 0;
}

/* Union. `guarded`: refuse when the two groups already share a source — a URL
 * or a name can only say "these two SOURCES describe one thing", never that
 * two records of one source are one thing, and a chain must not smuggle that
 * in (src1:A ~ src2:B ~ src1:C would otherwise make A and C one camera). */
static int uf_union(uf *u, int a, int b, int guarded, unsigned char basis) {
  a = uf_find(u, a); b = uf_find(u, b);
  if (a == b) { u->basis[a] |= basis; return 1; }
  if (guarded && src_overlap(u, a, b)) return 0;
  if (u->nsrc[a] < u->nsrc[b]) { int t = a; a = b; b = t; }
  int *ns = realloc(u->srcs[a], (size_t)(u->nsrc[a] + u->nsrc[b]) * sizeof *ns);
  if (!ns) return 0;
  u->srcs[a] = ns;
  for (int j = 0; j < u->nsrc[b]; j++) {
    int dup = 0;
    for (int i = 0; i < u->nsrc[a]; i++) if (ns[i] == u->srcs[b][j]) { dup = 1; break; }
    if (!dup) ns[u->nsrc[a]++] = u->srcs[b][j];
  }
  free(u->srcs[b]); u->srcs[b] = NULL; u->nsrc[b] = 0;
  u->parent[b] = a;
  u->basis[a] |= u->basis[b] | basis;
  return 1;
}

typedef struct { const char *k; int row; int src; double lat; } kv;

static int kv_cmp(const void *x, const void *y) {
  const kv *a = x, *b = y;
  int c = strcmp(a->k, b->k);
  if (c) return c;
  if (a->src != b->src) return a->src < b->src ? -1 : 1;
  return a->row - b->row;
}
static int kv_cmp_lat(const void *x, const void *y) {
  const kv *a = x, *b = y;
  int c = strcmp(a->k, b->k);
  if (c) return c;
  if (a->lat != b->lat) return a->lat < b->lat ? -1 : 1;
  return a->row - b->row;
}

static double dist_m(double la1, double lo1, double la2, double lo2) {
  const double R = 6371008.8, d2r = M_PI / 180.0;
  double dla = (la2 - la1) * d2r, dlo = (lo2 - lo1) * d2r;
  double h = sin(dla / 2) * sin(dla / 2) +
             cos(la1 * d2r) * cos(la2 * d2r) * sin(dlo / 2) * sin(dlo / 2);
  return 2 * R * asin(sqrt(h < 1 ? h : 1));
}

int fusion_group(const fusion_rule *rule, const fusion_row *rows, int n,
                 int *group_of, unsigned char *basis_of) {
  if (n <= 0) return 0;
  uf u = {0};
  u.parent = malloc((size_t)n * sizeof *u.parent);
  u.srcs = calloc((size_t)n, sizeof *u.srcs);
  u.nsrc = calloc((size_t)n, sizeof *u.nsrc);
  u.basis = calloc((size_t)n, 1);
  int ret = -1;
  kv *a = NULL;
  int *first = NULL;
  if (!u.parent || !u.srcs || !u.nsrc || !u.basis) goto out;
  for (int i = 0; i < n; i++) {
    u.parent[i] = i;
    u.srcs[i] = malloc(sizeof(int));
    if (!u.srcs[i]) goto out;
    u.srcs[i][0] = rows[i].src; u.nsrc[i] = 1;
  }

  /* 1. ids: a shared declared id is one entity, unconditionally. */
  {
    size_t m = 0;
    for (int i = 0; i < n; i++) m += (size_t)rows[i].nids;
    if (m) {
      a = malloc(m * sizeof *a);
      if (!a) goto out;
      size_t k = 0;
      for (int i = 0; i < n; i++)
        for (int j = 0; j < rows[i].nids; j++)
          a[k++] = (kv){ rows[i].ids[j], i, rows[i].src, 0 };
      qsort(a, m, sizeof *a, kv_cmp);
      for (size_t s = 0; s < m; ) {
        size_t e = s + 1;
        while (e < m && !strcmp(a[e].k, a[s].k)) e++;
        for (size_t t = s + 1; t < e; t++)
          uf_union(&u, a[s].row, a[t].row, 0, FUSION_BASIS_ID);
        s = e;
      }
      free(a); a = NULL;
    }
  }

  /* 2. urls: across sources only, and never a URL one source uses twice. */
  {
    size_t m = 0;
    for (int i = 0; i < n; i++) m += (size_t)rows[i].nurls;
    if (m) {
      a = malloc(m * sizeof *a);
      if (!a) goto out;
      size_t k = 0;
      for (int i = 0; i < n; i++)
        for (int j = 0; j < rows[i].nurls; j++)
          a[k++] = (kv){ rows[i].urls[j], i, rows[i].src, 0 };
      qsort(a, m, sizeof *a, kv_cmp);
      for (size_t s = 0; s < m; ) {
        size_t e = s + 1;
        while (e < m && !strcmp(a[e].k, a[s].k)) e++;
        int ambiguous = 0, multi_src = 0;
        for (size_t t = s + 1; t < e; t++) {
          if (a[t].src == a[t - 1].src) ambiguous = 1;   /* sorted by src */
          if (a[t].src != a[s].src) multi_src = 1;
        }
        if (!ambiguous && multi_src)
          for (size_t t = s + 1; t < e; t++)
            uf_union(&u, a[s].row, a[t].row, 1, FUSION_BASIS_URL);
        s = e;
      }
      free(a); a = NULL;
    }
  }

  /* 3. proximity+name (static layers that declare a distance). */
  if (rule && rule->prox_m > 0) {
    size_t m = 0;
    for (int i = 0; i < n; i++) if (rows[i].name && rows[i].has_pos) m++;
    if (m > 1) {
      a = malloc(m * sizeof *a);
      if (!a) goto out;
      size_t k = 0;
      for (int i = 0; i < n; i++)
        if (rows[i].name && rows[i].has_pos)
          a[k++] = (kv){ rows[i].name, i, rows[i].src, rows[i].lat };
      qsort(a, m, sizeof *a, kv_cmp_lat);
      double dlat = rule->prox_m / 111000.0;   /* a degree of latitude ≥ 110.5 km */
      unsigned char *amb = calloc(m, 1);
      if (!amb) goto out;
      /* pass 1: a name one source uses twice within the distance is
       * ambiguous for both of those rows. */
      for (size_t s = 0; s < m; s++)
        for (size_t t = s + 1; t < m && !strcmp(a[t].k, a[s].k) &&
                               a[t].lat - a[s].lat <= dlat; t++)
          if (a[t].src == a[s].src &&
              dist_m(a[s].lat, rows[a[s].row].lon, a[t].lat, rows[a[t].row].lon)
                <= rule->prox_m)
            amb[s] = amb[t] = 1;
      /* pass 2: link different sources. */
      for (size_t s = 0; s < m; s++) {
        if (amb[s]) continue;
        for (size_t t = s + 1; t < m && !strcmp(a[t].k, a[s].k) &&
                               a[t].lat - a[s].lat <= dlat; t++) {
          if (amb[t] || a[t].src == a[s].src) continue;
          if (dist_m(a[s].lat, rows[a[s].row].lon, a[t].lat, rows[a[t].row].lon)
              <= rule->prox_m)
            uf_union(&u, a[s].row, a[t].row, 1, FUSION_BASIS_PROX);
        }
      }
      free(amb);
      free(a); a = NULL;
    }
  }

  /* Name each group by its first row (serving order). */
  first = malloc((size_t)n * sizeof *first);
  if (!first) goto out;
  for (int i = 0; i < n; i++) first[i] = -1;
  int groups = 0;
  for (int i = 0; i < n; i++) {
    int r = uf_find(&u, i);
    if (first[r] < 0) { first[r] = i; groups++; }
    group_of[i] = first[r];
    if (basis_of) basis_of[i] = 0;
  }
  if (basis_of)
    for (int i = 0; i < n; i++) {
      int r = uf_find(&u, i);
      if (first[r] == i) basis_of[i] = u.basis[r];
    }
  ret = groups;

out:
  free(a); free(first);
  if (u.srcs) for (int i = 0; i < n; i++) free(u.srcs[i]);
  free(u.srcs); free(u.nsrc); free(u.basis); free(u.parent);
  return ret;
}

/* ── merge ──────────────────────────────────────────────────────────────── */

static const char *pstr(const cJSON *props, const char *k) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(props, k);
  return cJSON_IsString(v) ? v->valuestring : NULL;
}

/* Properties whose differing values are bookkeeping, not disagreement. */
static int conflict_skip(const char *k) {
  static const char *S[] = { "uid", "source_id", "sub_source_id", "record_type",
    "fetched_at", "published_at", "tags", "language", "first_seen_at",
    "last_seen_at", "seen_count", "discovery_channels", "discovery_channel",
    "geo_geocode_attempted_at", "source", "sources", "_src", "id", "link",
    NULL };
  for (int i = 0; S[i]; i++) if (!strcmp(S[i], k)) return 1;
  return k[0] == '_';
}

cJSON *fusion_merge(const fusion_rule *rule, cJSON *const *members, int n,
                    unsigned basis) {
  if (n <= 0 || !members) return NULL;
  if (n == 1 || !rule) return cJSON_Duplicate(members[0], 1);

  double *t = malloc((size_t)n * sizeof *t);
  if (!t) return cJSON_Duplicate(members[0], 1);
  int moving = is_moving(rule);
  int primary = 0;
  for (int i = 0; i < n; i++) {
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(members[i], "properties");
    t[i] = fix_time(rule, p, pstr(p, "published_at"), pstr(p, "fetched_at"));
    if (moving && t[i] >= t[primary]) primary = i;   /* ties: the later row */
  }

  cJSON *out = cJSON_Duplicate(members[primary], 1);
  cJSON *op = cJSON_GetObjectItemCaseSensitive(out, "properties");
  if (!cJSON_IsObject(op)) {
    cJSON_DeleteItemFromObject(out, "properties");
    op = cJSON_AddObjectToObject(out, "properties");
  }
  static const char *ADDED[] = { "sources", "fused_count", "fusion_basis",
    "fusion_keys", "position_from", "conflicts", "members", NULL };
  for (int i = 0; ADDED[i]; i++) cJSON_DeleteItemFromObject(op, ADDED[i]);

  /* sources, in first-seen order */
  cJSON *srcs = cJSON_CreateArray();
  for (int i = 0; i < n; i++) {
    const char *s = pstr(cJSON_GetObjectItemCaseSensitive(members[i], "properties"),
                         "source_id");
    if (!s) continue;
    int dup = 0; cJSON *e;
    cJSON_ArrayForEach(e, srcs) if (!strcmp(e->valuestring, s)) { dup = 1; break; }
    if (!dup) cJSON_AddItemToArray(srcs, cJSON_CreateString(s));
  }
  cJSON_AddItemToObject(op, "sources", srcs);
  cJSON_AddNumberToObject(op, "fused_count", n);

  char b[64] = "";
  if (basis & FUSION_BASIS_ID)   strcat(b, "id");
  if (basis & FUSION_BASIS_URL)  strcat(b, b[0] ? ",url" : "url");
  if (basis & FUSION_BASIS_PROX) strcat(b, b[0] ? ",proximity+name" : "proximity+name");
  cJSON_AddStringToObject(op, "fusion_basis", b[0] ? b : "id");

  /* fusion_keys: the declared values at least two members share. */
  {
    cJSON *all = cJSON_CreateArray();            /* per member, then counted */
    cJSON **per = calloc((size_t)n, sizeof *per);
    for (int i = 0; per && i < n; i++) {
      const cJSON *p = cJSON_GetObjectItemCaseSensitive(members[i], "properties");
      per[i] = cJSON_CreateArray();
      const char *cl = rule->id_classes;
      idclass c;
      while (next_class(&cl, &c)) {
        idctx x = { p, &c, 0, NULL, per[i] };
        each_name(c.props, id_one, &x);
      }
      if (rule->url_keys && rule->url_keys[0] && (basis & FUSION_BASIS_URL)) {
        char *pj = cJSON_PrintUnformatted(p);
        cJSON *urls = cJSON_CreateArray();
        urlctx u = { p, NULL, urls, pj, pstr(p, "source_id") };
        each_name(rule->url_keys, url_one, &u);
        cJSON *e;
        cJSON_ArrayForEach(e, urls) {
          char d[600]; snprintf(d, sizeof d, "url=%s", e->valuestring);
          cJSON_AddItemToArray(per[i], cJSON_CreateString(d));
        }
        cJSON_Delete(urls);
        free(pj);
      }
      if (rule->prox_m > 0 && (basis & FUSION_BASIS_PROX)) {
        namectx nc = { p, NULL };
        each_name(rule->name_keys, name_one, &nc);
        if (!nc.name) nc.name = fusion_norm_name(pstr(p, "title"));
        if (nc.name) {
          char d[600]; snprintf(d, sizeof d, "name=%s", nc.name);
          cJSON_AddItemToArray(per[i], cJSON_CreateString(d));
          free(nc.name);
        }
      }
    }
    for (int i = 0; per && i < n; i++) {
      cJSON *e;
      cJSON_ArrayForEach(e, per[i]) {
        int seen_in = 0;
        for (int j = 0; j < n; j++) {
          cJSON *f;
          cJSON_ArrayForEach(f, per[j]) if (!strcmp(f->valuestring, e->valuestring)) { seen_in++; break; }
        }
        if (seen_in < 2) continue;
        int dup = 0; cJSON *g;
        cJSON_ArrayForEach(g, all) if (!strcmp(g->valuestring, e->valuestring)) { dup = 1; break; }
        if (!dup) cJSON_AddItemToArray(all, cJSON_CreateString(e->valuestring));
      }
    }
    if (per) for (int i = 0; i < n; i++) cJSON_Delete(per[i]);
    free(per);
    cJSON_AddItemToObject(op, "fusion_keys", all);
  }

  /* position_from */
  {
    const cJSON *pp = cJSON_GetObjectItemCaseSensitive(members[primary], "properties");
    cJSON *pf = cJSON_AddObjectToObject(op, "position_from");
    const char *uid = pstr(pp, "uid"), *sid = pstr(pp, "source_id");
    if (uid) cJSON_AddStringToObject(pf, "uid", uid); else cJSON_AddNullToObject(pf, "uid");
    if (sid) cJSON_AddStringToObject(pf, "source_id", sid); else cJSON_AddNullToObject(pf, "source_id");
    if (moving && t[primary] >= 0) {
      char iso[40];
      jo_iso_epoch_s((time_t)t[primary], iso, sizeof iso);
      cJSON_AddStringToObject(pf, "at", iso);
    } else {
      cJSON_AddNullToObject(pf, "at");
    }
    cJSON_AddStringToObject(pf, "rule", moving
      ? (t[primary] >= 0 ? "freshest-fix" : "freshest-fix (no member has a time; last stored)")
      : "first-stored");
  }

  /* conflicts: compare each SOURCE's latest record, key by key. A source's
   * own history is history, not a disagreement. */
  {
    int *latest = malloc((size_t)n * sizeof *latest);
    int nl = 0;
    for (int i = 0; latest && i < n; i++) {
      const char *si = pstr(cJSON_GetObjectItemCaseSensitive(members[i], "properties"), "source_id");
      int slot = -1;
      for (int k = 0; k < nl; k++) {
        const char *sk = pstr(cJSON_GetObjectItemCaseSensitive(members[latest[k]], "properties"), "source_id");
        if ((si && sk && !strcmp(si, sk)) || (!si && !sk)) { slot = k; break; }
      }
      if (slot < 0) latest[nl++] = i;
      else if (t[i] >= t[latest[slot]]) latest[slot] = i;
    }
    cJSON *conf = cJSON_CreateObject();
    for (int k = 0; latest && nl > 1 && k < nl; k++) {
      const cJSON *pk = cJSON_GetObjectItemCaseSensitive(members[latest[k]], "properties");
      const cJSON *e;
      cJSON_ArrayForEach(e, pk) {
        if (!e->string || conflict_skip(e->string) || cJSON_IsNull(e)) continue;
        if (cJSON_GetObjectItemCaseSensitive(conf, e->string)) continue;
        char *ve = cJSON_PrintUnformatted(e);
        int differ = 0, holders = 0;
        for (int j = 0; j < nl; j++) {
          const cJSON *pj = cJSON_GetObjectItemCaseSensitive(members[latest[j]], "properties");
          const cJSON *o = cJSON_GetObjectItemCaseSensitive(pj, e->string);
          if (!o || cJSON_IsNull(o)) continue;
          holders++;
          char *vo = cJSON_PrintUnformatted(o);
          if (ve && vo && strcmp(ve, vo)) differ = 1;
          free(vo);
        }
        free(ve);
        if (!differ || holders < 2) continue;
        cJSON *list = cJSON_AddArrayToObject(conf, e->string);
        for (int j = 0; j < nl; j++) {
          const cJSON *pj = cJSON_GetObjectItemCaseSensitive(members[latest[j]], "properties");
          const cJSON *o = cJSON_GetObjectItemCaseSensitive(pj, e->string);
          if (!o || cJSON_IsNull(o)) continue;
          cJSON *it = cJSON_CreateObject();
          const char *s = pstr(pj, "source_id"), *u = pstr(pj, "uid");
          cJSON_AddStringToObject(it, "source_id", s ? s : "");
          cJSON_AddStringToObject(it, "uid", u ? u : "");
          cJSON_AddItemToObject(it, "value", cJSON_Duplicate(o, 1));
          cJSON_AddItemToArray(list, it);
        }
      }
    }
    free(latest);
    cJSON_AddItemToObject(op, "conflicts", conf);
  }

  /* members — everything every source said (rule 2). */
  {
    cJSON *mem = cJSON_AddArrayToObject(op, "members");
    for (int i = 0; i < n; i++) {
      const cJSON *f = members[i];
      const cJSON *p = cJSON_GetObjectItemCaseSensitive(f, "properties");
      cJSON *m = cJSON_CreateObject();
      static const char *TOP[] = { "uid", "source_id", "record_type",
                                   "fetched_at", "published_at", NULL };
      for (int k = 0; TOP[k]; k++) {
        const char *v = pstr(p, TOP[k]);
        if (v) cJSON_AddStringToObject(m, TOP[k], v);
        else   cJSON_AddNullToObject(m, TOP[k]);
      }
      const cJSON *g = cJSON_GetObjectItemCaseSensitive(f, "geometry");
      cJSON_AddItemToObject(m, "geometry", g ? cJSON_Duplicate(g, 1) : cJSON_CreateNull());
      cJSON_AddItemToObject(m, "properties",
                            p ? cJSON_Duplicate(p, 1) : cJSON_CreateObject());
      cJSON_AddItemToArray(mem, m);
    }
  }
  free(t);
  return out;
}
