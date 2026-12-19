/* od_shared.c — helpers shared by the od_* open-data collectors.
 *
 * Everything here is `static inline`, so this translation unit emits no
 * symbols: the Makefile wildcard compiles it standalone (cleanly, and with no
 * -Wunused-function noise) and every od_*.c #includes it to get its own
 * private copy. No source_def is registered here.
 *
 * The rules this file exists to enforce once instead of 54 times:
 *   R1 every emitted field came back from the network;
 *   R2 has_geo/lat/lon/geometry ONLY from upstream coordinates — no centroid,
 *      no fallback point, and (0,0) is rejected as a null-island artefact;
 *   R3 a fetch/parse failure returns -1, an empty upstream returns 0.
 */
#ifndef JO_OD_SHARED_C
#define JO_OD_SHARED_C

#include "source.h"
#include "lib/feedlib.h"
#include "lib/pagewalk.h"
#include "lib/jocore.h"   /* jo_trunc_notice: a bound disclosed as data */
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---------------------------------------------------------------- scalars */

/* obj[key] as a non-empty string, else NULL. */
static inline const char *od_s(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (!cJSON_IsString(v) || !v->valuestring || !v->valuestring[0]) return NULL;
  return v->valuestring;
}

/* Some portals ship translatable text as {"en":…,"fr":…} objects (Ontario's
 * title/notes do). cJSON_GetStringValue returns NULL on those, so descend. */
static inline const char *od_sml(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (!v) return NULL;
  if (cJSON_IsString(v))
    return (v->valuestring && v->valuestring[0]) ? v->valuestring : NULL;
  if (cJSON_IsObject(v)) {
    static const char *pref[] = { "en", "en-CA", "en_GB", "fr", "de", "es",
                                  "pt", "it", NULL };
    for (int i = 0; pref[i]; i++) {
      const char *s = od_s(v, pref[i]);
      if (s) return s;
    }
    for (const cJSON *c = v->child; c; c = c->next)
      if (cJSON_IsString(c) && c->valuestring && c->valuestring[0])
        return c->valuestring;
  }
  return NULL;
}

/* Numeric field that upstream may ship as a JSON number OR as a numeric
 * string (Socrata ships every number as a string; ODS mixes both).
 * Returns 0 for absent / null / non-numeric — the caller must then skip the
 * field rather than substitute a zero. */
static inline int od_numv(const cJSON *o, const char *k, double *out) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (cJSON_IsNumber(v)) { *out = v->valuedouble; return 1; }
  if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
    char *end = NULL;
    double d = strtod(v->valuestring, &end);
    if (end && end != v->valuestring) { *out = d; return 1; }
  }
  return 0;
}

/* Any scalar as text. Numbers/bools are rendered into `buf`. NULL if the
 * field is absent, null or a container. */
static inline const char *od_scalar(const cJSON *o, const char *k,
                                    char *buf, size_t n) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (!v || cJSON_IsNull(v)) return NULL;
  if (cJSON_IsString(v))
    return (v->valuestring && v->valuestring[0]) ? v->valuestring : NULL;
  if (cJSON_IsBool(v)) {
    snprintf(buf, n, "%s", cJSON_IsTrue(v) ? "true" : "false");
    return buf;
  }
  if (cJSON_IsNumber(v)) {
    double d = v->valuedouble;
    if (d == (double)(long long)d) snprintf(buf, n, "%lld", (long long)d);
    else                           snprintf(buf, n, "%g", d);
    return buf;
  }
  return NULL;
}

/* First key in `keys` (NULL-terminated) that yields a scalar. */
static inline const char *od_pick(const cJSON *o, const char *const *keys,
                                  char *buf, size_t n) {
  if (!keys) return NULL;
  for (int i = 0; keys[i]; i++) {
    const char *s = od_scalar(o, keys[i], buf, n);
    if (s) return s;
  }
  return NULL;
}

/* ------------------------------------------------------------- properties */

/* Copy o[k] into props verbatim (scalars and arrays alike) when present. */
static inline void od_copy(cJSON *props, const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (!v || cJSON_IsNull(v) || cJSON_IsInvalid(v)) return;
  if (cJSON_IsString(v) && (!v->valuestring || !v->valuestring[0])) return;
  cJSON *dup = cJSON_Duplicate(v, 1);
  if (dup) cJSON_AddItemToObject(props, k, dup);
}

static inline void od_copy_keys(cJSON *props, const cJSON *o,
                                const char *const *keys) {
  for (int i = 0; keys && keys[i]; i++) od_copy(props, o, keys[i]);
}

static inline void od_put_s(cJSON *props, const char *k, const char *v) {
  if (v && *v) cJSON_AddStringToObject(props, k, v);
}

/* Copy every scalar field of `o` into props. Skips nested containers, nulls,
 * empty strings and Socrata's ":@computed_region_*" internals. Everything it
 * copies is upstream data (R1). */
static inline int od_copy_scalars(cJSON *props, const cJSON *o) {
  int n = 0;
  for (const cJSON *c = o ? o->child : NULL; c; c = c->next) {
    if (!c->string || c->string[0] == ':') continue;
    if (cJSON_IsNull(c) || cJSON_IsObject(c) || cJSON_IsArray(c)) continue;
    if (cJSON_IsString(c) && (!c->valuestring || !c->valuestring[0])) continue;
    cJSON *dup = cJSON_Duplicate(c, 1);
    if (dup) { cJSON_AddItemToObject(props, c->string, dup); n++; }
  }
  return n;
}

/* --------------------------------------------------------------- geometry */

/* R2 sanity gate: in range, and not the (0,0) null-island artefact. */
static inline int od_ll_ok(double lat, double lon) {
  if (!(lat >= -90.0 && lat <= 90.0)) return 0;
  if (!(lon >= -180.0 && lon <= 180.0)) return 0;
  if (lat == 0.0 && lon == 0.0) return 0;
  return 1;
}

/* A coordinate container the ODS/Socrata families use: {lon,lat},
 * {latitude,longitude}, a GeoJSON Point, or a bare [lon,lat] pair. */
static inline int od_geo_item(const cJSON *v, double *lat, double *lon) {
  double la = 0, lo = 0;
  if (!v) return 0;
  if (cJSON_IsObject(v)) {
    const cJSON *t = cJSON_GetObjectItem(v, "type");
    const cJSON *c = cJSON_GetObjectItem(v, "coordinates");
    if (cJSON_IsString(t) && t->valuestring &&
        strcmp(t->valuestring, "Point") == 0 &&
        cJSON_IsArray(c) && cJSON_GetArraySize(c) >= 2) {
      const cJSON *x = cJSON_GetArrayItem(c, 0), *y = cJSON_GetArrayItem(c, 1);
      if (cJSON_IsNumber(x) && cJSON_IsNumber(y)) {
        lo = x->valuedouble; la = y->valuedouble;
        if (od_ll_ok(la, lo)) { *lat = la; *lon = lo; return 1; }
      }
      return 0;
    }
    if (od_numv(v, "lat", &la) && od_numv(v, "lon", &lo) && od_ll_ok(la, lo)) {
      *lat = la; *lon = lo; return 1;
    }
    if (od_numv(v, "latitude", &la) && od_numv(v, "longitude", &lo) &&
        od_ll_ok(la, lo)) { *lat = la; *lon = lo; return 1; }
    return 0;
  }
  if (cJSON_IsArray(v) && cJSON_GetArraySize(v) >= 2) {
    const cJSON *x = cJSON_GetArrayItem(v, 0), *y = cJSON_GetArrayItem(v, 1);  /* exhaustive-ok: fixed [lon,lat] coordinate pair, both components read */
    if (cJSON_IsNumber(x) && cJSON_IsNumber(y)) {
      lo = x->valuedouble; la = y->valuedouble;      /* GeoJSON order */
      if (od_ll_ok(la, lo)) { *lat = la; *lon = lo; return 1; }
    }
  }
  return 0;
}

/* Upstream point coordinates for a record, or 0. Never invents anything. */
static inline int od_geo(const cJSON *o, double *lat, double *lon) {
  static const char *CONT[] = { "coordinates", "coordonnees_geo",
    "position_geographique", "geo_point_2d", "geo_point", "point",
    "geolocation", "geocoded_column", "location", NULL };
  double la = 0, lo = 0;
  if (od_numv(o, "latitude", &la) && od_numv(o, "longitude", &lo) &&
      od_ll_ok(la, lo)) { *lat = la; *lon = lo; return 1; }
  if (od_numv(o, "lat", &la) && od_numv(o, "lon", &lo) && od_ll_ok(la, lo)) {
    *lat = la; *lon = lo; return 1;
  }
  for (int i = 0; CONT[i]; i++)
    if (od_geo_item(cJSON_GetObjectItem(o, CONT[i]), lat, lon)) return 1;
  return 0;
}

/* Full upstream GeoJSON geometry (polygon layers), emitted verbatim rather
 * than reduced to a derived point. malloc'd; caller frees. */
static inline char *od_geometry(const cJSON *o, const char *const *keys) {
  for (int i = 0; keys && keys[i]; i++) {
    const cJSON *v = cJSON_GetObjectItem(o, keys[i]);
    if (cJSON_IsObject(v) && cJSON_IsString(cJSON_GetObjectItem(v, "type")) &&
        cJSON_GetObjectItem(v, "coordinates"))
      return cJSON_PrintUnformatted(v);
  }
  return NULL;
}

/* ------------------------------------------------------------------- time */

/* epoch milliseconds → ISO-8601 UTC. Returns 0 if it cannot be represented. */
static inline int od_iso_from_ms(double ms, char *out, size_t n) {
  time_t t = (time_t)(ms / 1000.0);
  struct tm g;
  if (!gmtime_r(&t, &g)) return 0;
  return strftime(out, n, "%Y-%m-%dT%H:%M:%SZ", &g) > 0;
}

static inline void od_today_utc(char *out, size_t n) {
  time_t t = time(NULL);
  struct tm g;
  if (gmtime_r(&t, &g)) strftime(out, n, "%Y-%m-%d", &g);
  else snprintf(out, n, "1970-01-01");
}

/* ------------------------------------------------------------------- emit */

/* Serialise `props` (consumed) into properties_json (and body when the caller
 * has not set one), emit, free. Returns 1 when the sink accepted the row. */
static inline int od_emit(intel_sink *sink, intel_item *it, cJSON *props) {
  char *pj = props ? cJSON_PrintUnformatted(props) : NULL;
  if (props) cJSON_Delete(props);
  it->properties_json = pj;
  if (!it->body) it->body = pj;
  int rc = sink->emit(sink, it);
  free(pj);
  return rc >= 0 ? 1 : 0;
}

/* ------------------------------------------------------- generic row tier */

typedef struct {
  const char *record_type;
  const char *tags_json;
  const char *link;                 /* endpoint the rows came from */
  const char *lang;
  const char *const *title_keys;    /* preference list, NULL-terminated */
  const char *const *summary_keys;
  const char *id_key;               /* → remote_key */
  /* Optional EXTRA components of the identity, joined with '|'. All NULL (the
   * default) keeps the single-field behaviour every existing row relies on.
   *
   * Why this exists: `socrata-cdc-places` keyed on `locationid` and CDC PLACES
   * publishes one row per location × measure × year × value-type, so a 2,000
   * record walk held 32 distinct locationids and the sink collapsed 1,968 of
   * them (measured 2026-09-20). That is rule 4b's "id_keys is a DECLARATION,
   * not the upstream's identity" in the od_* family, where — unlike hpengine's
   * `a+b` — there was no way to spell a tuple at all. A missing component joins
   * as empty rather than failing the whole key, exactly as hp_pick_s does. */
  const char *id_key2;
  const char *id_key3;
  const char *id_key4;
  const char *date_key;             /* → published_at (string field) */
  const char *const *geom_keys;     /* full-geometry fields (the_geom, geom) */
  const char *title_prefix;         /* prepended to the chosen title */
} od_rowspec;

/* One intel row per object in `arr`, carrying every scalar field the upstream
 * returned. A record with nothing identifying is skipped, not invented. */
static inline int od_emit_rows(intel_sink *sink, const cJSON *arr,
                               const od_rowspec *sp) {
  int n = 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, arr) {
    if (!cJSON_IsObject(r)) continue;
    char tb[256], ib[160], sb[256], title[420];
    /* Sized so the join below cannot truncate and GCC can prove it:
     * ib(160) + 3 x ib2(96) + 3 separators + NUL = 452 <= 512. An unprovable
     * bound is a -Wformat-truncation warning in every TU that includes this
     * header, and this tree builds at zero warnings. */
    char ib2[96], ib3[96], ib4[96], idcomp[512];
    const char *t   = od_pick(r, sp->title_keys, tb, sizeof tb);
    const char *idv = sp->id_key ? od_scalar(r, sp->id_key, ib, sizeof ib)
                                 : NULL;
    /* The PRIMARY id, kept for the title fallback below. A composite key is
     * the record's identity, not its name: letting the joined tuple reach the
     * title made records read "5301255|Vision disability|2023|Crude", and it
     * also let a 512-byte key flow into title[420] — which GCC correctly
     * flagged as a possible truncation in every TU including this header. */
    const char *idbase = idv;
    /* Compose the tuple when the row declares one — see od_rowspec.id_key2. */
    if (idv && (sp->id_key2 || sp->id_key3 || sp->id_key4)) {
      const char *p2 = sp->id_key2 ? od_scalar(r, sp->id_key2, ib2, sizeof ib2) : NULL;
      const char *p3 = sp->id_key3 ? od_scalar(r, sp->id_key3, ib3, sizeof ib3) : NULL;
      const char *p4 = sp->id_key4 ? od_scalar(r, sp->id_key4, ib4, sizeof ib4) : NULL;
      if (p2 || p3 || p4) {
        snprintf(idcomp, sizeof idcomp, "%s|%s|%s|%s",
                 idv, p2 ? p2 : "", p3 ? p3 : "", p4 ? p4 : "");
        idv = idcomp;
      }
    }
    const char *sum = od_pick(r, sp->summary_keys, sb, sizeof sb);
    const char *date = sp->date_key ? od_s(r, sp->date_key) : NULL;
    if (!t) t = idbase;
    if (!t) t = date;
    if (!t) continue;                       /* nothing identifying → no row */
    if (sp->title_prefix) {
      snprintf(title, sizeof title, "%s %s", sp->title_prefix, t);
      t = title;
    }
    cJSON *props = cJSON_CreateObject();
    if (!props) continue;
    od_copy_scalars(props, r);

    intel_item it = {0};
    it.title = t;
    it.summary = (sum && sum != t) ? sum : NULL;
    it.remote_key = idv;
    it.published_at = date;
    it.link = sp->link;
    it.lang = sp->lang;
    it.record_type = sp->record_type;
    it.tags_json = sp->tags_json;
    double la = 0, lo = 0;
    if (od_geo(r, &la, &lo)) { it.has_geo = 1; it.lat = la; it.lon = lo; }
    char *geom = sp->geom_keys ? od_geometry(r, sp->geom_keys) : NULL;
    it.geometry_geojson = geom;
    n += od_emit(sink, &it, props);
    free(geom);
  }
  return n;
}

/* Fetch `url`, locate an array of row objects at `path` (NULL = the document
 * itself is the array) and emit it. Returns #emitted, or -1 if the fetch or
 * the parse failed (R3). */
static inline int od_fetch_rows(const source_ctx *ctx, intel_sink *sink,
                                const char *url, const char *path,
                                const od_rowspec *sp) {
  cJSON *doc = feed_get_json(ctx->http, url, 30000);
  if (!doc) return -1;
  const cJSON *arr = path ? cJSON_GetObjectItem(doc, path) : doc;
  if (!cJSON_IsArray(arr)) { cJSON_Delete(doc); return -1; }
  int n = od_emit_rows(sink, arr, sp);
  cJSON_Delete(doc);
  return n;
}

/* ------------------------------------------------- the paged twin of the above
 *
 * od_fetch_rows() above takes ONE page and stops, which is right only when the
 * upstream's whole table fits in the collector's `$limit`. Measured 2026-09-19
 * against the live Socrata endpoints this family points at, it almost never
 * does: data.calgary.ca holds 7,488,797 311 requests and the collector kept
 * 100 of them; data.brla.gov 490,578; chronicdata.cdc.gov 2,150,438. The
 * discard was invisible to `make audit-sources`, because its `single-page`
 * pattern looks for `[?&]offset=0` and SODA spells it `$offset=0` — the `$`
 * means the scanner never matched a single one of these URLs.
 *
 * This is the JSON-rows-shaped ENTRY POINT to lib/pagewalk.c, not a second walk
 * loop: continuation rules, the repeat-page guards, the seen-vs-emitted
 * accounting, the 20-page ceiling and the truncation disclosure all stay in
 * pw_walk(). The caller's URL must carry `$offset=0` — pw_walk only ever
 * advances a parameter the author already wrote, and never invents one. */
typedef struct { const char *path; const od_rowspec *sp; } od_walk_ctx;

/* pw_emit_fn: emit one already-fetched page and report what it CONTAINED.
 * `seen` is the array size, not the emitted count — od_emit_rows drops a record
 * with nothing identifying, and pw_walk drives "did this page come back full"
 * (and therefore both continuation and disclosure) off `seen`. Reporting the
 * emitted count here would make a full page holding two unlabelled rows look
 * short, stopping the walk AND suppressing its own truncation notice. */
static inline int od_walk_emit_page(const source_ctx *ctx, intel_sink *sink,
                                    const char *id, cJSON *doc, void *ud,
                                    int *seen) {
  (void)ctx; (void)id;
  const od_walk_ctx *w = (const od_walk_ctx *)ud;
  const cJSON *arr = w->path ? cJSON_GetObjectItem(doc, w->path) : doc;
  if (!cJSON_IsArray(arr)) { *seen = 0; return 0; }
  *seen = cJSON_GetArraySize(arr);
  return od_emit_rows(sink, arr, w->sp);
}

/* Walk `url` to exhaustion where the upstream permits and emit every row.
 * Returns total emitted, or -1 if the FIRST fetch failed (R3). */
static inline int od_walk_rows(const source_ctx *ctx, intel_sink *sink,
                               const char *source_id, const char *url,
                               const char *path, const od_rowspec *sp) {
  od_walk_ctx w = { path, sp };
  return pw_walk(ctx, sink, source_id, url, pw_fetch_json,
                 od_walk_emit_page, &w);
}

/* As od_walk_rows, with an explicit page ceiling for a table whose row count
 * has been MEASURED and needs more than the 20-page default — see pw_walk_max
 * in lib/pagewalk.h for why that is a per-source number and not a global one. */
static inline int od_walk_rows_max(const source_ctx *ctx, intel_sink *sink,
                                   const char *source_id, const char *url,
                                   const char *path, const od_rowspec *sp,
                                   int page_max) {
  od_walk_ctx w = { path, sp };
  return pw_walk_max(ctx, sink, source_id, url, pw_fetch_json,
                     od_walk_emit_page, &w, page_max);
}

/* ---------------------------------------------------------- CKAN / udata  */

/* CKAN package_search → one row per dataset. The array is result.results[]
 * everywhere except the London Datastore, whose envelope is result.result[].
 * `dataset_base` builds the public dataset link from the upstream slug (NULL
 * to omit the link). `extra` copies portal-specific fields verbatim.
 * Returns #emitted, or -1 on a fetch/parse failure.
 *
 * PAGED since 2026-10-12, through od_ckan_walk() below. This helper took ONE
 * page, and every caller asked for `rows=20&sort=id asc` — so eleven national
 * and municipal catalogues stored the first twenty datasets by id, forever,
 * while `result.count` sat in the same envelope saying how many there were.
 * Measured 2026-10-12: NSW 17,192, Queensland 188,879, South Australia 1,929,
 * Western Australia 2,916, Ontario 2,964, Zurich 942, Berlin 2,627,
 * energydata.info 1,191, the London Datastore 1,306. Twenty each.
 *
 * `count` is read and carried on every row as `catalogue_total`, which is what
 * made the shortfall measurable all along and is why the number above is a
 * measurement rather than an estimate. */
static inline int od_ckan_page(const source_ctx *ctx, intel_sink *sink,
                               const char *url, const char *dataset_base,
                               const char *const *extra, const char *tags,
                               cJSON *doc, int *seen);

static inline int od_ckan_collect(const source_ctx *ctx, intel_sink *sink,
                                  const char *url, const char *dataset_base,
                                  const char *const *extra,
                                  const char *tags) {
  cJSON *doc = feed_get_json(ctx->http, url, 30000);
  if (!doc) return -1;
  int seen = 0;
  int n = od_ckan_page(ctx, sink, url, dataset_base, extra, tags, doc, &seen);
  cJSON_Delete(doc);
  return n;
}

static inline int od_ckan_page(const source_ctx *ctx, intel_sink *sink,
                               const char *url, const char *dataset_base,
                               const char *const *extra, const char *tags,
                               cJSON *doc, int *seen) {
  (void)ctx; (void)url;
  *seen = 0;
  const cJSON *ok  = cJSON_GetObjectItem(doc, "success");
  const cJSON *res = cJSON_GetObjectItem(doc, "result");
  if ((ok && !cJSON_IsTrue(ok)) || !res) return -1;
  const cJSON *arr = cJSON_GetObjectItem(res, "results");
  if (!cJSON_IsArray(arr)) arr = cJSON_GetObjectItem(res, "result");
  if (!cJSON_IsArray(arr)) return -1;
  *seen = cJSON_GetArraySize(arr);

  double total = 0;
  int have_total = od_numv(res, "count", &total);

  int n = 0;
  const cJSON *pkg;
  cJSON_ArrayForEach(pkg, arr) {
    if (!cJSON_IsObject(pkg)) continue;
    const char *title = od_sml(pkg, "title");
    const char *slug  = od_s(pkg, "name");
    if (!title) title = slug;
    if (!title) continue;                   /* no upstream title → no row */

    const char *notes = od_sml(pkg, "notes");
    const char *mod   = od_s(pkg, "metadata_modified");
    if (!mod) mod = od_s(pkg, "metadata_created");
    const cJSON *org  = cJSON_GetObjectItem(pkg, "organization");
    const char *orgn  = cJSON_IsObject(org) ? od_sml(org, "title") : NULL;
    if (!orgn && cJSON_IsObject(org)) orgn = od_s(org, "name");
    if (!orgn) orgn = od_s(pkg, "owner_org");   /* London: a readable name */

    char link[900];
    link[0] = 0;
    if (dataset_base && slug) snprintf(link, sizeof link, "%s/dataset/%s",
                                       dataset_base, slug);

    cJSON *props = cJSON_CreateObject();
    if (!props) continue;
    od_put_s(props, "title", title);
    od_put_s(props, "name", slug);
    od_put_s(props, "organization", orgn);
    od_put_s(props, "notes", notes);
    static const char *STD[] = { "license_title", "license_id", "license_url",
      "author", "author_email", "maintainer", "maintainer_email",
      "metadata_created", "metadata_modified", "num_resources", "num_tags",
      "isopen", "state", "type", "url", "version", NULL };
    od_copy_keys(props, pkg, STD);
    od_copy_keys(props, pkg, extra);
    if (have_total) cJSON_AddNumberToObject(props, "catalogue_total", total);

    intel_item it = {0};
    it.title = title;
    it.summary = orgn;
    it.remote_key = slug;
    it.published_at = mod;
    it.link = link[0] ? link : NULL;
    it.record_type = "ckan-dataset";
    it.tags_json = tags;
    n += od_emit(sink, &it, props);
  }
  return n;
}

/* pw_emit_fn + pw_walk wiring for the above. CKAN pages with `start=` against
 * `rows=`, both of which lib/pagewalk.c advances once the caller's URL carries
 * them — it never invents a parameter, so a caller that forgets `start=0` gets
 * one page and a truncation notice rather than a silent single read. */
typedef struct {
  const char *dataset_base; const char *const *extra; const char *tags;
} od_ckan_ctx;

static inline int od_ckan_walk_page(const source_ctx *ctx, intel_sink *sink,
                                    const char *id, cJSON *doc, void *ud,
                                    int *seen) {
  (void)id;
  const od_ckan_ctx *c = (const od_ckan_ctx *)ud;
  int n = od_ckan_page(ctx, sink, NULL, c->dataset_base, c->extra, c->tags,
                       doc, seen);
  /* -1 is passed through: a CKAN page answering {"success":false} (or with
   * no result list) is a refusal, not an empty page. lib/pagewalk.c reads a
   * negative page-1 emit as a failed fetch and a later one as a walk that
   * failed midway; folding it to 0 here made every od_ckan_* row whose
   * portal refused page 1 an honest empty. */
  return n;
}

/* Walk a CKAN package_search to its end. `page_max` is 0 for the pagewalk
 * default, or a measured ceiling — see pw_walk_max in lib/pagewalk.h. */
static inline int od_ckan_walk(const source_ctx *ctx, intel_sink *sink,
                               const char *source_id, const char *url,
                               const char *dataset_base,
                               const char *const *extra, const char *tags,
                               int page_max) {
  od_ckan_ctx c = { dataset_base, extra, tags };
  return pw_walk_max(ctx, sink, source_id, url, pw_fetch_json,
                     od_ckan_walk_page, &c, page_max);
}

/* udata portal API (data.public.lu, dados.gov.pt, data.gov.rs). The envelope
 * is {"data":[…],"next_page":…} — there is NO CKAN result.results wrapper,
 * and organization/owner are objects. Returns #emitted or -1. */
/* Pages a udata catalogue to its end.
 *
 * It used to make ONE request. udata publishes both `next_page` and its own
 * `total`, so the shortfall was measurable the whole time and nobody measured
 * it: data.public.lu answered `page_size=20` with 20 datasets out of a
 * declared total of 3,193 (2026-10-11). The same helper serves Luxembourg,
 * Portugal and Serbia, so one request per run was the whole catalogue for
 * three countries — 20 of 3,193 is not a sample, it is the first page.
 *
 * The walk follows the server's own next_page, which is the only cursor worth
 * trusting, and stops at a ceiling. When the ceiling bites, or when the
 * upstream's own total exceeds what we took, it is DISCLOSED as a
 * collector-truncation-notice rather than left as a number nobody compares. */
#define OD_UDATA_MAX_PAGES 400

static inline int od_udata_collect(const source_ctx *ctx, intel_sink *sink,
                                   const char *url, const char *tags) {
  char *next = url ? strdup(url) : NULL;
  if (!next) return -1;
  int n = 0, pages = 0, first = 1;
  long total = -1;

  while (next && pages < OD_UDATA_MAX_PAGES) {
  cJSON *doc = feed_get_json(ctx->http, next, 30000);
  free(next); next = NULL;
  if (!doc) { if (first) return -1; break; }
  const cJSON *arr = cJSON_GetObjectItem(doc, "data");
  if (!cJSON_IsArray(arr)) { cJSON_Delete(doc); if (first) return -1; break; }
  first = 0;
  pages++;
  {
    const cJSON *t = cJSON_GetObjectItem(doc, "total");
    if (total < 0 && cJSON_IsNumber(t)) total = (long)t->valuedouble;
  }

  const cJSON *d;
  cJSON_ArrayForEach(d, arr) {
    if (!cJSON_IsObject(d)) continue;
    const char *title = od_sml(d, "title");
    if (!title) title = od_s(d, "acronym");
    if (!title) continue;
    const char *page = od_s(d, "page");            /* upstream public URL */
    if (!page) page = od_s(d, "uri");
    const char *mod = od_s(d, "last_modified");
    if (!mod) mod = od_s(d, "last_update");
    if (!mod) mod = od_s(d, "created_at");
    const cJSON *org = cJSON_GetObjectItem(d, "organization");
    const char *orgn = cJSON_IsObject(org) ? od_s(org, "name") : NULL;
    if (!orgn && cJSON_IsObject(org)) orgn = od_s(org, "slug");
    if (!orgn) {
      const cJSON *owner = cJSON_GetObjectItem(d, "owner");
      if (cJSON_IsObject(owner)) {
        const char *fn = od_s(owner, "first_name"), *ln = od_s(owner, "last_name");
        orgn = ln ? ln : fn;
      }
    }
    const cJSON *rsc = cJSON_GetObjectItem(d, "resources");

    cJSON *props = cJSON_CreateObject();
    if (!props) continue;
    od_put_s(props, "title", title);
    od_put_s(props, "organization", orgn);
    static const char *STD[] = { "acronym", "slug", "id", "description",
      "created_at", "last_modified", "last_update", "license", "frequency",
      "archived", "private", "page", NULL };
    od_copy_keys(props, d, STD);
    if (cJSON_IsArray(rsc))
      cJSON_AddNumberToObject(props, "resource_count",
                              cJSON_GetArraySize(rsc));

    intel_item it = {0};
    it.title = title;
    it.summary = orgn;
    it.remote_key = od_s(d, "id");
    it.published_at = mod;
    it.link = page;
    it.record_type = "udata-dataset";
    it.tags_json = tags;
    n += od_emit(sink, &it, props);
  }
  {
    const cJSON *np = cJSON_GetObjectItem(doc, "next_page");
    if (cJSON_IsString(np) && np->valuestring[0]) next = strdup(np->valuestring);
  }
  cJSON_Delete(doc);
  }

  if (next) {
    jo_trunc_notice(sink, ctx->source_id, url, n,
                    total > n ? total : (long)n,
                    "the page ceiling stopped the walk and the upstream still "
                    "published a next page",
                    "raise OD_UDATA_MAX_PAGES in collectors/sources/od_shared.inc");
    free(next);
  } else if (total > n) {
    jo_trunc_notice(sink, ctx->source_id, url, n, total,
                    "the upstream's own total is larger than the number of "
                    "datasets its pages handed over",
                    "re-run; if it persists the catalogue is filtering rows it "
                    "still counts in `total`");
  }
  return n;
}

/* --------------------------------------------------- OpenDataSoft catalog */

/* ODS Explore v2.1 catalogue: results[] with dataset_id + metas.default.*.
 * `explore_base` builds the public dataset page from the upstream id.
 * Returns #emitted or -1.
 *
 * PAGED since 2026-10-12, through od_ods_catalog_walk() below. This took ONE
 * page, and every caller asked for `limit=20&order_by=dataset_id` — so seven
 * municipal and cantonal catalogues stored the first twenty datasets by id,
 * forever, while `total_count` sat in the same envelope. Measured 2026-10-12:
 * Vancouver 200, Brussels 207, Namur 295, Basel-Stadt 364, Thurgau 458,
 * Rennes 672, Toulouse 845. Twenty each.
 *
 * ODS caps `limit` at 100, so the walk is `limit=100&offset=0` and the
 * pagewalk default ceiling (20 pages = 2,000) covers every one of the seven
 * with room. The upstream's `total_count` is a key lib/pagewalk.c already
 * reads, so a catalogue that outgrows the ceiling discloses the shortfall
 * against its own number. */
static inline int od_ods_catalog_page(const source_ctx *ctx, intel_sink *sink,
                                      cJSON *doc, const char *explore_base,
                                      const char *tags, int *seen);

static inline int od_ods_catalog_collect(const source_ctx *ctx,
                                         intel_sink *sink, const char *url,
                                         const char *explore_base,
                                         const char *tags) {
  cJSON *doc = feed_get_json(ctx->http, url, 30000);
  if (!doc) return -1;
  int seen = 0;
  int n = od_ods_catalog_page(ctx, sink, doc, explore_base, tags, &seen);
  cJSON_Delete(doc);
  return n;
}

static inline int od_ods_catalog_page(const source_ctx *ctx, intel_sink *sink,
                                      cJSON *doc, const char *explore_base,
                                      const char *tags, int *seen) {
  (void)ctx;
  *seen = 0;
  const cJSON *arr = cJSON_GetObjectItem(doc, "results");
  if (!cJSON_IsArray(arr)) return -1;
  *seen = cJSON_GetArraySize(arr);

  int n = 0;
  const cJSON *d;
  cJSON_ArrayForEach(d, arr) {
    if (!cJSON_IsObject(d)) continue;
    const char *dsid = od_s(d, "dataset_id");
    const cJSON *metas = cJSON_GetObjectItem(d, "metas");
    const cJSON *def = cJSON_IsObject(metas)
                         ? cJSON_GetObjectItem(metas, "default") : NULL;
    const char *title = cJSON_IsObject(def) ? od_sml(def, "title") : NULL;
    if (!title) title = dsid;
    if (!title) continue;

    const char *mod = cJSON_IsObject(def) ? od_s(def, "modified") : NULL;
    const char *pub = cJSON_IsObject(def) ? od_s(def, "publisher") : NULL;

    char link[700];
    link[0] = 0;
    if (explore_base && dsid)
      snprintf(link, sizeof link, "%s%s/", explore_base, dsid);

    cJSON *props = cJSON_CreateObject();
    if (!props) continue;
    od_put_s(props, "dataset_id", dsid);
    od_copy(props, d, "has_records");
    if (cJSON_IsObject(def)) {
      static const char *M[] = { "title", "description", "modified",
        "publisher", "license", "license_url", "records_count", "theme",
        "keyword", "language", "data_processed", "metadata_processed", NULL };
      od_copy_keys(props, def, M);
    }
    const cJSON *dcat = cJSON_IsObject(metas)
                          ? cJSON_GetObjectItem(metas, "dcat") : NULL;
    if (cJSON_IsObject(dcat)) {
      static const char *D[] = { "creator", "issued", "publisher", "contactpoint",
        "accrualperiodicity", NULL };
      od_copy_keys(props, dcat, D);
    }

    intel_item it = {0};
    it.title = title;
    it.summary = pub;
    it.remote_key = dsid;
    it.published_at = mod;
    it.link = link[0] ? link : NULL;
    it.record_type = "ods-dataset";
    it.tags_json = tags;
    n += od_emit(sink, &it, props);
  }
  return n;
}

typedef struct { const char *explore_base; const char *tags; } od_ods_ctx;

static inline int od_ods_walk_page(const source_ctx *ctx, intel_sink *sink,
                                   const char *id, cJSON *doc, void *ud,
                                   int *seen) {
  (void)id;
  const od_ods_ctx *c = (const od_ods_ctx *)ud;
  int n = od_ods_catalog_page(ctx, sink, doc, c->explore_base, c->tags, seen);
  return n;                       /* -1 passes through: see od_ckan_walk_page */
}

/* Walk an ODS Explore v2.1 catalogue to its end. The caller's URL must carry
 * `offset=0` — lib/pagewalk.c advances a parameter the author wrote and never
 * invents one, so a caller that omits it gets one page and a notice. */
static inline int od_ods_catalog_walk(const source_ctx *ctx, intel_sink *sink,
                                      const char *source_id, const char *url,
                                      const char *explore_base,
                                      const char *tags) {
  od_ods_ctx c = { explore_base, tags };
  return pw_walk(ctx, sink, source_id, url, pw_fetch_json, od_ods_walk_page,
                 &c);
}

/* -------------------------------------------------------------- JSON-stat */

/* Ordered category code at position `pos` of a JSON-stat dimension. */
static inline const char *od_js_code(const cJSON *dim, int pos) {
  const cJSON *cat = cJSON_GetObjectItem(dim, "category");
  if (!cJSON_IsObject(cat)) return NULL;
  const cJSON *idx = cJSON_GetObjectItem(cat, "index");
  if (cJSON_IsArray(idx)) {
    const cJSON *c = cJSON_GetArrayItem(idx, pos);
    return cJSON_IsString(c) ? c->valuestring : NULL;
  }
  if (cJSON_IsObject(idx)) {
    for (const cJSON *c = idx->child; c; c = c->next)
      if (cJSON_IsNumber(c) && (int)c->valuedouble == pos) return c->string;
    return NULL;
  }
  const cJSON *lab = cJSON_GetObjectItem(cat, "label");
  if (cJSON_IsObject(lab)) {
    int i = 0;
    for (const cJSON *c = lab->child; c; c = c->next, i++)
      if (i == pos) return c->string;
  }
  return NULL;
}

static inline const char *od_js_label(const cJSON *dim, const char *code) {
  if (!code) return NULL;
  const cJSON *cat = cJSON_GetObjectItem(dim, "category");
  if (!cJSON_IsObject(cat)) return NULL;
  const cJSON *lab = cJSON_GetObjectItem(cat, "label");
  if (!cJSON_IsObject(lab)) return NULL;
  return od_s(lab, code);
}

#define OD_JS_MAXDIM 12

typedef struct {
  const cJSON *dimension;
  const char *ids[OD_JS_MAXDIM];
  int sizes[OD_JS_MAXDIM];
  int ndim;
  const char *dslabel;
  const char *record_type;
  const char *tags_json;
  const char *link;
} od_jsctx;

/* One observation → one row, with every dimension decoded to its label.
 * `v` must be numeric: JSON-stat nulls are gaps and are skipped, never
 * emitted as 0. */
static inline int od_js_row(intel_sink *sink, const od_jsctx *jc, int flat,
                            const cJSON *v) {
  double val;
  if (cJSON_IsNumber(v)) val = v->valuedouble;
  else if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
    char *end = NULL;
    val = strtod(v->valuestring, &end);
    if (!end || end == v->valuestring) return 0;
  } else return 0;                        /* null / missing observation */

  char title[512];
  int off = 0;
  title[0] = 0;
  if (jc->dslabel) {
    off += snprintf(title + off, sizeof title - (size_t)off, "%s", jc->dslabel);
    if (off > (int)sizeof title - 1) off = (int)sizeof title - 1;
  }

  cJSON *props = cJSON_CreateObject();
  if (!props) return 0;
  od_put_s(props, "dataset", jc->dslabel);

  int rem = flat;
  int pos[OD_JS_MAXDIM];
  for (int d = jc->ndim - 1; d >= 0; d--) {
    int sz = jc->sizes[d] > 0 ? jc->sizes[d] : 1;
    pos[d] = rem % sz;
    rem /= sz;
  }
  /* Identity for the sink. Without uid OR remote_key core/intel.c refuses the
   * item (-1) and od_emit converts that to 0 — so every JSON-stat observation
   * in the fleet was parsed, titled and then dropped at the sink, silently
   * (measured: stats-se-scb-table stored 0 of 2 live observations). The key is
   * the dimension codes the observation is addressed by — the upstream's own
   * coordinates — so it is stable when the table's selection grows; the flat
   * index alone is NOT (it shifts with the selection and would re-insert the
   * whole table as new rows on every layout change), so it only backstops a
   * dimension whose code list is missing. */
  char rk[320];
  int rkoff = 0;
  for (int d = 0; d < jc->ndim; d++) {
    const cJSON *rdim = cJSON_GetObjectItem(jc->dimension, jc->ids[d]);
    const char *rcode = od_js_code(rdim, pos[d]);
    if (rkoff < (int)sizeof rk - 1) {
      if (rcode)
        rkoff += snprintf(rk + rkoff, sizeof rk - (size_t)rkoff, "%s%s=%s",
                          rkoff ? "|" : "", jc->ids[d], rcode);
      else
        rkoff += snprintf(rk + rkoff, sizeof rk - (size_t)rkoff, "%s%s=#%d",
                          rkoff ? "|" : "", jc->ids[d], pos[d]);
      if (rkoff > (int)sizeof rk - 1) rkoff = (int)sizeof rk - 1;
    }
  }
  if (rkoff == 0) snprintf(rk, sizeof rk, "obs-%d", flat);
  for (int d = 0; d < jc->ndim; d++) {
    const cJSON *dim = cJSON_GetObjectItem(jc->dimension, jc->ids[d]);
    const char *code = od_js_code(dim, pos[d]);
    const char *lab = od_js_label(dim, code);
    const char *shown = lab ? lab : code;
    if (!shown) continue;
    if (jc->sizes[d] > 1 && off < (int)sizeof title - 8) {
      off += snprintf(title + off, sizeof title - (size_t)off, " - %s", shown);
      if (off > (int)sizeof title - 1) off = (int)sizeof title - 1;
    }
    cJSON_AddStringToObject(props, jc->ids[d], shown);
    if (code && lab) {
      char k[96];
      snprintf(k, sizeof k, "%s_code", jc->ids[d]);
      cJSON_AddStringToObject(props, k, code);
    }
  }
  cJSON_AddNumberToObject(props, "value", val);
  if (off <= 0) snprintf(title, sizeof title, "observation %d", flat);

  intel_item it = {0};
  it.title = title;
  it.remote_key = rk;
  it.link = jc->link;
  it.record_type = jc->record_type;
  it.tags_json = jc->tags_json;
  return od_emit(sink, &it, props);
}

/* JSON-stat 1.x ({"dataset":{…}}) and 2.0 (class=dataset at the root) reader.
 * Emits one row per NON-NULL observation, capped at `max_rows`.
 * Returns #emitted, or -1 on a fetch/parse failure. */
static inline int od_jsonstat_collect(const source_ctx *ctx, intel_sink *sink,
                                      const char *url, const char *rt,
                                      const char *tags, const char *link,
                                      int max_rows) {
  cJSON *doc = feed_get_json(ctx->http, url, 40000);
  if (!doc) return -1;
  const cJSON *ds = cJSON_GetObjectItem(doc, "dataset");
  if (!cJSON_IsObject(ds)) ds = doc;                         /* JSON-stat 2.0 */

  const cJSON *dimension = cJSON_GetObjectItem(ds, "dimension");
  const cJSON *value = cJSON_GetObjectItem(ds, "value");
  const cJSON *ids = cJSON_GetObjectItem(ds, "id");
  const cJSON *sizes = cJSON_GetObjectItem(ds, "size");
  if (!cJSON_IsArray(ids) && cJSON_IsObject(dimension))      /* JSON-stat 1.x */
    ids = cJSON_GetObjectItem(dimension, "id");
  if (!cJSON_IsArray(sizes) && cJSON_IsObject(dimension)) {
    sizes = cJSON_GetObjectItem(dimension, "size");
    if (!cJSON_IsArray(sizes))
      sizes = cJSON_GetObjectItem(dimension, "Size");
  }
  if (!cJSON_IsObject(dimension) || !cJSON_IsArray(ids) ||
      (!cJSON_IsArray(value) && !cJSON_IsObject(value))) {
    cJSON_Delete(doc);
    return -1;
  }

  od_jsctx jc = {0};
  jc.dimension = dimension;
  jc.dslabel = od_s(ds, "label");
  jc.record_type = rt;
  jc.tags_json = tags;
  jc.link = link;
  int d = 0;
  const cJSON *e;
  cJSON_ArrayForEach(e, ids) {
    if (d >= OD_JS_MAXDIM) break;
    if (!cJSON_IsString(e)) continue;
    jc.ids[d] = e->valuestring;
    const cJSON *sz = cJSON_IsArray(sizes) ? cJSON_GetArrayItem(sizes, d) : NULL;
    jc.sizes[d] = cJSON_IsNumber(sz) ? (int)sz->valuedouble : 1;
    d++;
  }
  jc.ndim = d;
  if (jc.ndim == 0) { cJSON_Delete(doc); return -1; }

  int n = 0, i = 0;
  const cJSON *v;
  if (cJSON_IsArray(value)) {
    cJSON_ArrayForEach(v, value) {
      if (n >= max_rows) break;
      n += od_js_row(sink, &jc, i, v);
      i++;
    }
  } else {
    cJSON_ArrayForEach(v, value) {                 /* sparse object form */
      if (n >= max_rows) break;
      if (!v->string) continue;
      n += od_js_row(sink, &jc, atoi(v->string), v);
    }
  }
  cJSON_Delete(doc);
  return n;
}

/* ------------------------------------------------------------- SDMX-JSON  */

/* SDMX-JSON attaches attributes as POSITIONAL index arrays: entry i of `idx`
 * (counting from `from`) is an index into defs[i - from].values[], or null for
 * "this attribute is not set here". Resolve every one of them onto `dst`.
 *
 * This is where an SDMX series keeps its TITLE, TITLE_COMPL, UNIT, UNIT_MULT,
 * DECIMALS, COLLECTION and SOURCE_AGENCY, and where an observation keeps
 * OBS_STATUS — whether the figure is a normal value, provisional, or an
 * estimate. The reader used to take observation element 0 (the number) and
 * ignore the rest of the array, and never looked at series attributes at all,
 * so an ECB observation reached the store as a bare float: 20 series-level
 * fields and 4 observation-level fields per row, dropped at the collector. */
static inline void od_sdmx_attrs(cJSON *dst, const cJSON *defs,
                                 const cJSON *idx, int from) {
  if (!dst || !cJSON_IsArray(defs) || !cJSON_IsArray(idx)) return;
  int nd = cJSON_GetArraySize(defs), ni = cJSON_GetArraySize(idx);
  for (int i = from; i < ni && (i - from) < nd; i++) {
    const cJSON *def = cJSON_GetArrayItem(defs, i - from);
    const char *aid = def ? od_s(def, "id") : NULL;
    if (!aid) continue;
    const cJSON *at = cJSON_GetArrayItem(idx, i);
    if (!at || cJSON_IsNull(at)) continue;      /* not set — not the same as empty */
    const cJSON *vals = cJSON_GetObjectItem(def, "values");
    const cJSON *v = (cJSON_IsNumber(at) && cJSON_IsArray(vals))
                       ? cJSON_GetArrayItem(vals, (int) at->valuedouble) : NULL;
    const char *iv = v ? od_s(v, "id") : NULL;
    const char *nm = v ? od_s(v, "name") : NULL;
    if (iv || nm) {
      cJSON_AddStringToObject(dst, aid, iv ? iv : nm);
      if (iv && nm && strcmp(iv, nm) != 0) {    /* keep the label too */
        char k2[96];
        snprintf(k2, sizeof k2, "%s_name", aid);
        cJSON_AddStringToObject(dst, k2, nm);
      }
    } else if (cJSON_IsString(at) && at->valuestring[0]) {
      cJSON_AddStringToObject(dst, aid, at->valuestring);   /* inline value */
    } else if (cJSON_IsNumber(at)) {
      cJSON_AddNumberToObject(dst, aid, at->valuedouble);   /* index we cannot resolve */
    }
  }
}

/* SDMX-JSON (ECB Data Portal, Bundesbank). Observation keys are POSITIONAL
 * indices into structure.dimensions.observation[] — colon-joined, one
 * component per observation dimension — and must be joined against those lists
 * to recover the real period; the series key ("0:0:0:0:0") is likewise
 * positional into structure.dimensions.series[].
 * Values arrive as numbers (ECB) or strings (Bundesbank).
 * Returns #emitted, or -1 on a fetch/parse failure. */
static inline int od_sdmx_collect(const source_ctx *ctx, intel_sink *sink,
                                  const char *url, const char *rt,
                                  const char *tags, const char *link,
                                  int max_rows) {
  cJSON *doc = feed_get_json(ctx->http, url, 30000);
  if (!doc) return -1;
  const cJSON *root = doc;
  const cJSON *data = cJSON_GetObjectItem(doc, "data");
  if (cJSON_IsObject(data) && cJSON_GetObjectItem(data, "dataSets")) root = data;

  const cJSON *sets = cJSON_GetObjectItem(root, "dataSets");
  const cJSON *structure = cJSON_GetObjectItem(root, "structure");
  const cJSON *dims = cJSON_IsObject(structure)
                        ? cJSON_GetObjectItem(structure, "dimensions") : NULL;
  const cJSON *obsdims = cJSON_IsObject(dims)
                           ? cJSON_GetObjectItem(dims, "observation") : NULL;
  const cJSON *serdims = cJSON_IsObject(dims)
                           ? cJSON_GetObjectItem(dims, "series") : NULL;
  const cJSON *sattrs = cJSON_IsObject(structure)
                          ? cJSON_GetObjectItem(structure, "attributes") : NULL;
  const cJSON *serattrs = cJSON_IsObject(sattrs)
                            ? cJSON_GetObjectItem(sattrs, "series") : NULL;
  const cJSON *obsattrs = cJSON_IsObject(sattrs)
                            ? cJSON_GetObjectItem(sattrs, "observation") : NULL;
  /* observation[0] is only the SHAPE CHECK — that there is at least one
   * observation dimension with a value list to decode against. The decode
   * below walks every observation dimension, not just this one. */
  const cJSON *obsvals = cJSON_IsArray(obsdims) && cJSON_GetArraySize(obsdims) > 0
      ? cJSON_GetObjectItem(cJSON_GetArrayItem(obsdims, 0), "values") : NULL;  /* exhaustive-ok: shape check on the first observation dimension; the decode loop below walks all of them */
  if (!cJSON_IsArray(sets) || !cJSON_IsArray(obsvals)) {
    cJSON_Delete(doc);
    return -1;
  }

  int n = 0;
  const cJSON *set;
  cJSON_ArrayForEach(set, sets) {
    const cJSON *series = cJSON_GetObjectItem(set, "series");
    if (!cJSON_IsObject(series)) continue;
    const cJSON *s;
    cJSON_ArrayForEach(s, series) {
      if (n >= max_rows) break;
      const cJSON *obs = cJSON_GetObjectItem(s, "observations");
      if (!cJSON_IsObject(obs) || !s->string) continue;

      /* decode the positional series key against structure.dimensions.series */
      char slabel[320];
      int soff = 0;
      slabel[0] = 0;
      cJSON *skey = cJSON_CreateObject();
      if (skey) {
        const char *p = s->string;
        int di = 0;
        while (p && *p) {
          int pos = atoi(p);
          const cJSON *sd = cJSON_IsArray(serdims)
                              ? cJSON_GetArrayItem(serdims, di) : NULL;
          const cJSON *vals = sd ? cJSON_GetObjectItem(sd, "values") : NULL;
          const cJSON *vv = cJSON_IsArray(vals)
                              ? cJSON_GetArrayItem(vals, pos) : NULL;
          const char *nm = vv ? od_s(vv, "name") : NULL;
          const char *idv = vv ? od_s(vv, "id") : NULL;
          const char *dimid = sd ? od_s(sd, "id") : NULL;
          if (dimid && (nm || idv))
            cJSON_AddStringToObject(skey, dimid, nm ? nm : idv);
          if (idv && soff < (int)sizeof slabel - 2) {
            soff += snprintf(slabel + soff, sizeof slabel - (size_t)soff,
                             "%s%s", soff ? "." : "", idv);
            if (soff > (int)sizeof slabel - 1) soff = (int)sizeof slabel - 1;
          }
          const char *dot = strchr(p, ':');
          p = dot ? dot + 1 : NULL;
          di++;
        }
        /* …and the series' own attributes, which carry the human title, the
         * unit and the compiling agency. Positional against
         * structure.attributes.series[], from element 0. */
        od_sdmx_attrs(skey, serattrs, cJSON_GetObjectItem(s, "attributes"), 0);
      }

      const cJSON *o;
      cJSON_ArrayForEach(o, obs) {
        if (n >= max_rows) break;
        if (!o->string || !cJSON_IsArray(o)) continue;
        /* Element 0 is the number. Elements 1.. are attribute indices and are
         * decoded below — dropping them used to send a provisional or
         * estimated figure to the store indistinguishable from a final one. */
        const cJSON *first = cJSON_GetArrayItem(o, 0);  /* exhaustive-ok: SDMX puts the observation VALUE at index 0; elements 1.. are attributes and od_sdmx_attrs resolves every one */
        double val;
        if (cJSON_IsNumber(first)) val = first->valuedouble;
        else if (cJSON_IsString(first) && first->valuestring[0]) {
          char *end = NULL;
          val = strtod(first->valuestring, &end);
          if (!end || end == first->valuestring) continue;
        } else continue;               /* null observation → skip, not zero */

        cJSON *props = skey ? cJSON_Duplicate(skey, 1) : cJSON_CreateObject();
        if (!props) continue;

        /* The observation key is colon-joined positional indices, ONE PER
         * ENTRY of structure.dimensions.observation. Reading only the first
         * component was right for a flow whose sole observation dimension is
         * TIME_PERIOD and wrong for any other: "0:1" and "0:2" are distinct
         * observations that both decoded to the same period, so they collided
         * on one remote_key and the sink upserted the second over the first —
         * a silent record loss. Decode every component. */
        const char *period = NULL;
        char okey[192];
        int ooff = 0;
        okey[0] = 0;
        {
          const char *pk = o->string;
          int odi = 0;
          while (pk && *pk) {
            int pos = atoi(pk);
            const cJSON *odim = cJSON_IsArray(obsdims)
                                  ? cJSON_GetArrayItem(obsdims, odi) : NULL;
            const cJSON *ovals = odim ? cJSON_GetObjectItem(odim, "values") : NULL;
            const cJSON *ov = cJSON_IsArray(ovals)
                                ? cJSON_GetArrayItem(ovals, pos) : NULL;
            const char *oid = ov ? od_s(ov, "id") : NULL;
            if (!oid && ov) oid = od_s(ov, "name");
            const char *odid = odim ? od_s(odim, "id") : NULL;
            if (odi == 0) period = oid;
            else if (odid && oid) cJSON_AddStringToObject(props, odid, oid);
            if (oid && ooff < (int) sizeof okey - 2) {
              ooff += snprintf(okey + ooff, sizeof okey - (size_t) ooff,
                               "%s%s", ooff ? "." : "", oid);
              if (ooff > (int) sizeof okey - 1) ooff = (int) sizeof okey - 1;
            }
            const char *colon = strchr(pk, ':');
            pk = colon ? colon + 1 : NULL;
            odi++;
          }
        }
        if (!period) { cJSON_Delete(props); continue; }  /* cannot name it → no row */

        /* Observation-level attributes: OBS_STATUS, OBS_CONF, OBS_PRE_BREAK,
         * OBS_COM — indices from element 1 onward. */
        od_sdmx_attrs(props, obsattrs, o, 1);

        char title[420];
        snprintf(title, sizeof title, "%s %s = %g",
                 slabel[0] ? slabel : "series", period, val);

        cJSON_AddStringToObject(props, "period", period);
        cJSON_AddNumberToObject(props, "value", val);
        if (slabel[0]) cJSON_AddStringToObject(props, "series_key", slabel);
        if (okey[0] && strcmp(okey, period) != 0)
          cJSON_AddStringToObject(props, "observation_key", okey);

        /* Key on the FULL observation key, not just the period: with a second
         * observation dimension the period alone is not unique within a
         * series, and a colliding remote_key is a record lost to the upsert. */
        char rk[620];
        snprintf(rk, sizeof rk, "%s|%s", slabel[0] ? slabel : "series",
                 okey[0] ? okey : period);

        intel_item it = {0};
        it.title = title;
        it.remote_key = rk;
        it.published_at = strlen(period) == 10 ? period : NULL;
        it.link = link;
        it.record_type = rt;
        it.tags_json = tags;
        n += od_emit(sink, &it, props);
      }
      if (skey) cJSON_Delete(skey);
    }
  }
  cJSON_Delete(doc);
  return n;
}

/* Standard tail: turn a collector result into the contract's rc (R3). */
static inline int od_rc(const char *sid, int n) {
  if (n < 0) { fprintf(stderr, "[%s] fetch/parse failed\n", sid); return -1; }
  fprintf(stderr, "[%s] emitted %d\n", sid, n);
  return 0;
}

/* The same tail for a WALKED collector. pw_walk has already printed the
 * per-walk accounting ("emitted N across P page(s)") and emitted the
 * truncation disclosure, so this only maps its return onto the R3 rc rather
 * than printing a second, smaller-looking count beside it. */
static inline int od_wrc(const char *sid, int n) {
  if (n < 0) { fprintf(stderr, "[%s] fetch/parse failed\n", sid); return -1; }
  return 0;
}

#endif /* JO_OD_SHARED_C */
