/* lib/mlit_ksj.c — see header. Faithful port of mlitNormalizer.js. */
#include "mlit_ksj.h"
#include "feedlib.h"
#include "geojson.h"
#include "../third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ── KSJ_CONFIG ─────────────────────────────────────────────────────────── */
typedef struct { const char *key; const char *aliases[6]; } ksj_field;
typedef enum { GEO_POINT, GEO_MIDPOINT, GEO_CENTROID, GEO_PRESERVE } ksj_geo;
typedef struct {
  const char *code, *id_prefix, *source_tag, *id_field;
  ksj_geo geometry;
  ksj_field fields[6];   /* key=NULL terminates */
  /* extras (post-norm computed keys), in JS Object.entries order, with the
   * *_field metadata key already stripped: */
  const char *extra_name_ja;   /* "name_ja" => value := norm.name, or NULL */
  const char *extra_status;    /* "status"  => closed_year?abolished:active */
  const char *extra_route_type;/* "route_type" => norm.route_type||"bus" */
} ksj_cfg;

static const ksj_cfg KSJ[] = {
  { "N02","MLIT_N02","mlit_n02","station_id", GEO_MIDPOINT, {
      { "name", {"stationName","station_name","name","N02_005",NULL} },
      { "line", {"railwayLineName","line_name","line","N02_003",NULL} },
      { "operator", {"operatorCompany","operator","company","N02_004",NULL} },
      { "classification", {"railwayType","N02_001",NULL} },
      { "institution_type", {"institutionType","N02_002",NULL} },
      { NULL,{NULL} } }, "name_ja", NULL, NULL },
  { "P02","MLIT_P02","mlit_p02","airport_id", GEO_CENTROID, {
      { "name", {"airportName","name","P02_004","P02_001",NULL} },
      { "icao", {"icao","P02_002",NULL} },
      { "iata", {"iata","P02_003",NULL} },
      { "classification", {"airportType","P02_005",NULL} },
      { NULL,{NULL} } }, NULL, NULL, NULL },
  { "N05","MLIT_N05","mlit_n05","segment_id", GEO_MIDPOINT, {
      { "line", {"lineName","N05_002",NULL} },
      { "operator", {"operatorCompany","operator","N05_003",NULL} },
      { "classification", {"railwayType","N05_001",NULL} },
      { "opened_year", {"openedYear","N05_004",NULL} },
      { "closed_year", {"closedYear","N05_005",NULL} },
      { NULL,{NULL} } }, NULL, "status", NULL },
  { "N07","MLIT_N07","mlit_n07","route_id", GEO_PRESERVE, {
      { "name", {"routeName","route_name","name","N07_002",NULL} },
      { "operator", {"operatorName","operator","company","N07_003",NULL} },
      { "route_type", {"routeType","N07_001",NULL} },
      { NULL,{NULL} } }, NULL, NULL, "route_type" },
  { "P11","MLIT_P11","mlit_p11","stop_id", GEO_PRESERVE, {
      { "name", {"busStopName","stop_name","name","P11_001",NULL} },
      { "operator", {"operator","company","busOperator","P11_002",NULL} },
      { "route", {"routeName","P11_003",NULL} },
      { NULL,{NULL} } }, "name_ja", NULL, NULL },
  { "C02","MLIT_C02","mlit_c02","port_id", GEO_CENTROID, {
      { "name", {"portName","name","C02_003","C02_001",NULL} },
      { "classification", {"portClass","classification","C02_002",NULL} },
      { "administrator", {"administrator","C02_004",NULL} },
      { NULL,{NULL} } }, "name_ja", NULL, NULL },
};

static const ksj_cfg *ksj_find(const char *code) {
  for (size_t i = 0; i < sizeof KSJ / sizeof KSJ[0]; i++)
    if (!strcmp(KSJ[i].code, code)) return &KSJ[i];
  return NULL;
}

/* JS pickField: first alias whose value is != null && !== '' */
static cJSON *pick_field(cJSON *props, const char *const *aliases) {
  for (int i = 0; aliases[i]; i++) {
    cJSON *v = cJSON_GetObjectItemCaseSensitive(props, aliases[i]);
    if (!v || cJSON_IsNull(v)) continue;
    if (cJSON_IsString(v) && (!v->valuestring || !v->valuestring[0])) continue;
    return v;
  }
  return NULL;
}

/* geometryToPoint(geom,mode) → writes lon,lat; returns 1 on success. */
static int geom_to_point(cJSON *geom, ksj_geo mode, double *lon, double *lat) {
  if (!geom) return 0;
  cJSON *t = cJSON_GetObjectItemCaseSensitive(geom, "type");
  cJSON *c = cJSON_GetObjectItemCaseSensitive(geom, "coordinates");
  if (!cJSON_IsString(t) || !cJSON_IsArray(c)) return 0;
  const char *ty = t->valuestring;

  if (!strcmp(ty, "Point")) {
    cJSON *x = cJSON_GetArrayItem(c, 0), *y = cJSON_GetArrayItem(c, 1);
    if (!cJSON_IsNumber(x) || !cJSON_IsNumber(y)) return 0;
    *lon = x->valuedouble; *lat = y->valuedouble; return 1;
  }
  if (mode == GEO_MIDPOINT) {
    cJSON *line = NULL;
    if (!strcmp(ty, "LineString")) line = c;
    else if (!strcmp(ty, "MultiLineString")) line = cJSON_GetArrayItem(c, 0);
    int n = line ? cJSON_GetArraySize(line) : 0;
    if (n <= 0) return 0;
    cJSON *pt = cJSON_GetArrayItem(line, n / 2);            /* floor(len/2) */
    cJSON *x = cJSON_GetArrayItem(pt, 0), *y = cJSON_GetArrayItem(pt, 1);
    if (!cJSON_IsNumber(x) || !cJSON_IsNumber(y)) return 0;
    *lon = x->valuedouble; *lat = y->valuedouble; return 1;
  }
  if (mode == GEO_CENTROID) {
    cJSON *ring = NULL;
    if (!strcmp(ty, "Polygon")) ring = cJSON_GetArrayItem(c, 0);
    else if (!strcmp(ty, "MultiPolygon"))
      ring = cJSON_GetArrayItem(cJSON_GetArrayItem(c, 0), 0);
    int n = ring ? cJSON_GetArraySize(ring) : 0;
    if (n <= 0) return 0;
    double sx = 0, sy = 0;
    int used = 0;
    for (int i = 0; i < n; i++) {
      cJSON *p = cJSON_GetArrayItem(ring, i);
      /* Guard like the Point and MIDPOINT branches above: a malformed vertex
       * (null, [], or a single scalar) makes cJSON_GetArrayItem return NULL,
       * and this used to dereference it straight away. */
      cJSON *px = cJSON_GetArrayItem(p, 0), *py = cJSON_GetArrayItem(p, 1);
      if (!cJSON_IsNumber(px) || !cJSON_IsNumber(py)) continue;
      sx += px->valuedouble; sy += py->valuedouble; used++;
    }
    if (!used) return 0;
    *lon = sx / used; *lat = sy / used; return 1;
  }
  return 0;
}

/* Set/overwrite a string-or-original-typed property, preserving JS spread
 * semantics: if key already present its value updates in place (position
 * stays); else it is appended. */
static void prop_set(cJSON *p, const char *k, cJSON *val /*takes ownership*/) {
  if (cJSON_GetObjectItemCaseSensitive(p, k))
    cJSON_ReplaceItemInObjectCaseSensitive(p, k, val);
  else
    cJSON_AddItemToObject(p, k, val);
}

/* normalizeKsjFeature(code,f,i) → Feature cJSON, or NULL to drop. */
static cJSON *normalize(const ksj_cfg *cfg, cJSON *f, int i) {
  if (!f) return NULL;
  cJSON *geom = cJSON_GetObjectItemCaseSensitive(f, "geometry");
  /* A feature with no geometry is still a record of the register: kept, with
   * the spec's `"geometry": null`, rather than dropped. */
  if (geom && cJSON_IsNull(geom)) geom = NULL;
  cJSON *props = cJSON_GetObjectItemCaseSensitive(f, "properties");

  /* resolve norm fields (alias chain) */
  cJSON *resolved[6] = {0};
  for (int k = 0; cfg->fields[k].key; k++)
    resolved[k] = pick_field(props, cfg->fields[k].aliases);

  /* THE UPSTREAM'S OWN FEATURE, kept whole (review 2026-12-13). This used to
   * build a new properties object holding only the alias fields — every other
   * KSJ attribute was discarded (rule 2) — replaced a line or polygon with a
   * single derived Point, keyed every feature on its ARRAY INDEX (so one
   * inserted feature re-keyed the rest), and wrote route_type "bus" where the
   * upstream said nothing. Now: the upstream geometry and every upstream
   * property are kept; the normalised names are ADDED beside them (never over
   * an upstream key of the same name); the representative point is stored as
   * labelled derived properties; the id is the upstream's, else a content
   * hash; and a value the upstream did not give is null. */
  cJSON *feat = cJSON_CreateObject();
  cJSON_AddStringToObject(feat, "type", "Feature");
  cJSON_AddItemToObject(feat, "geometry", geom ? cJSON_Duplicate(geom, 1) : cJSON_CreateNull());

  cJSON *p = cJSON_IsObject(props) ? cJSON_Duplicate(props, 1) : cJSON_CreateObject();
  if (!cJSON_GetObjectItemCaseSensitive(p, cfg->id_field)) {   /* [idField] */
    cJSON *fid = cJSON_GetObjectItemCaseSensitive(f, "id");
    char idv[96];
    if (cJSON_IsString(fid) && fid->valuestring && fid->valuestring[0])
      snprintf(idv, sizeof idv, "%.90s", fid->valuestring);
    else if (cJSON_IsNumber(fid))
      snprintf(idv, sizeof idv, "%.17g", fid->valuedouble);
    else {
      /* FNV-1a over the feature as served: stable across a re-ordered file. */
      char *txt = cJSON_PrintUnformatted(f);
      unsigned long long h = 1469598103934665603ULL;
      for (const unsigned char *q = (const unsigned char *)(txt ? txt : ""); *q; q++)
        h = (h ^ *q) * 1099511628211ULL;
      free(txt);
      snprintf(idv, sizeof idv, "%s_h%016llx", cfg->id_prefix, h);
    }
    cJSON_AddStringToObject(p, cfg->id_field, idv);
  }
  (void)i;
  if (geom && cfg->geometry != GEO_PRESERVE) {
    double lon, lat;
    if (geom_to_point(geom, cfg->geometry, &lon, &lat)) {
      cJSON_AddNumberToObject(p, "point_lon", lon);
      cJSON_AddNumberToObject(p, "point_lat", lat);
      cJSON_AddStringToObject(p, "point_basis",
        cfg->geometry == GEO_MIDPOINT ? "derived: midpoint of the upstream geometry"
        : cfg->geometry == GEO_CENTROID ? "derived: centroid of the upstream geometry"
        : "derived: the upstream point");
    }
  }

  const char *norm_name = NULL;                              /* ...norm */
  for (int k = 0; cfg->fields[k].key; k++) {
    const char *key = cfg->fields[k].key;
    cJSON *have = cJSON_GetObjectItemCaseSensitive(p, key);
    int blank = have && (cJSON_IsNull(have) ||
                         (cJSON_IsString(have) && (!have->valuestring || !have->valuestring[0])));
    if (have && !(blank && resolved[k])) {
      /* An upstream key of the same name with a value of its own is kept as
       * the upstream wrote it; a blank one yields to the alias that answered. */
      if (!strcmp(key, "name") && cJSON_IsString(have) && have->valuestring[0])
        norm_name = have->valuestring;
      continue;
    }
    if (have) cJSON_DeleteItemFromObjectCaseSensitive(p, key);
    cJSON *v = resolved[k] ? cJSON_Duplicate(resolved[k], 1)
                           : cJSON_CreateNull();
    cJSON_AddItemToObject(p, key, v);
    if (!strcmp(key, "name") && cJSON_IsString(v)) norm_name = v->valuestring;
  }

  /* ...extras (Object.entries order; *_field stripped already) */
  if (cfg->extra_name_ja && !cJSON_GetObjectItemCaseSensitive(props, "name_ja"))
    prop_set(p, "name_ja", norm_name ? cJSON_CreateString(norm_name)
                                     : cJSON_CreateNull());
  if (cfg->extra_status && !cJSON_GetObjectItemCaseSensitive(props, "status")) {
    /* Derived from the closing year the upstream gave; when it gave none the
     * status is not known, and "active" would be a claim nobody made. */
    cJSON *cy = cJSON_GetObjectItemCaseSensitive(p, "closed_year");
    if (!cy || cJSON_IsNull(cy))
      prop_set(p, "status", cJSON_CreateNull());
    else {
      int abolished = !(cJSON_IsString(cy) && !cy->valuestring[0]);
      prop_set(p, "status", cJSON_CreateString(abolished ? "abolished"
                                                         : "active"));
    }
  }
  if (cfg->extra_route_type) {
    cJSON *rt = cJSON_GetObjectItemCaseSensitive(p, "route_type");
    int has = rt && cJSON_IsString(rt) && rt->valuestring[0];
    if (!has && !(rt && cJSON_IsNumber(rt)))
      prop_set(p, "route_type", cJSON_CreateNull());   /* not given: unknown, never "bus" */
  }
  cJSON_AddStringToObject(p, "source", cfg->source_tag);
  cJSON_AddItemToObject(feat, "properties", p);
  return feat;
}

/* `*read_ok` is set when the URL answered with a feature array, even an empty
 * or fully-filtered one: that is an upstream's own "nothing", whereas a URL
 * that did not answer, or answered with something that is not a feature
 * collection, is a failed fetch (rule 1). */
static cJSON *try_url(http_client *http, const char *url, const ksj_cfg *cfg,
                      int abolished_only, int *read_ok) {
  cJSON *data = feed_get_json(http, url, 30000);
  if (!data) return NULL;
  cJSON *raw = cJSON_IsArray(data) ? data
             : cJSON_GetObjectItemCaseSensitive(data, "features");
  if (!cJSON_IsArray(raw)) { cJSON_Delete(data); return NULL; }
  *read_ok = 1;

  cJSON *out = cJSON_CreateArray();
  int i = 0;
  cJSON *f;
  cJSON_ArrayForEach(f, raw) {
    cJSON *nf = normalize(cfg, f, i++);
    if (!nf) continue;
    if (abolished_only) {
      cJSON *pp = cJSON_GetObjectItemCaseSensitive(nf, "properties");
      cJSON *st = cJSON_GetObjectItemCaseSensitive(pp, "status");
      if (!cJSON_IsString(st) || strcmp(st->valuestring, "abolished")) {
        cJSON_Delete(nf); continue;
      }
    }
    cJSON_AddItemToArray(out, nf);
  }
  cJSON_Delete(data);
  if (cJSON_GetArraySize(out) > 0) return out;
  cJSON_Delete(out);
  return NULL;                                  /* JS: length>0 ? : null */
}

int mlit_ksj_collect(const source_ctx *ctx, intel_sink *sink,
                      const char *code, const char *env_key,
                      const char *const *mirrors, int n_mirrors,
                      int abolished_only) {
  const ksj_cfg *cfg = ksj_find(code);
  if (!cfg) { fprintf(stderr, "[mlit] unknown code %s\n", code); return -1; }

  cJSON *features = NULL;
  int read_ok = 0;
  const char *env_url = env_key ? getenv(env_key) : NULL;
  if (env_url && *env_url)
    features = try_url(ctx->http, env_url, cfg, abolished_only, &read_ok);
  for (int m = 0; !features && m < n_mirrors; m++)
    features = try_url(ctx->http, mirrors[m], cfg, abolished_only, &read_ok);

  /* NO MIRROR ANSWERED is a FAILED FETCH, not an empty dataset — and this file
   * said the opposite in its own header ("0 rows when no mirror responds is
   * success (return 0)"). That is a claim about the UPSTREAM and it is false
   * here: C02 is Japan's port register, N02 its stations, N05 its rail
   * history, N07 its bus routes, P02 its airports, P11 its bus stops. None of
   * them has a quiet day, so zero features can only mean nobody served us the
   * file. The identical claim was in denki_yoho.h, under the identical
   * comment, and cost `kyushu-power` an HTML landing page every run for as
   * long as nobody looked (rule 1).
   *
   * Measured 2026-11-03: every one of the eleven GeoJSON URLs this tree holds
   * under `/ksj/gml/data/` answers HTTP 404 with the same 20,594-byte error
   * page, so each of these collectors transferred 41,188 bytes (its two
   * mirrors) and reported `rc=0 records=0 stored=0` — byte for byte what a
   * register that published nothing would look like. The directory above them
   * answers 403 rather than 404, so the paths are withdrawn rather than the
   * host being gone; where the files went is NOT discoverable from this
   * container, because the datalist page's download links are form-driven and
   * `/ksj/api/1.0b/...getKSJURL.php` is itself 404 now. So this returns -1 and
   * lets core/scheduler.c's sched_disclose_fetch_failure name the hosts, the
   * bytes and the remedy, which is what a reader needs in order to re-point
   * these rows from an environment that can see the new route.
   *
   * An EMPTY array that a mirror really served is a different thing and still
   * returns 0: `features` is non-NULL then (try_url returns NULL only when
   * nothing parsed), so the honest empty rule 1 asks for is preserved. */
  if (!features) {
    /* try_url() also returns NULL for a feature collection that answered but
     * was fully filtered (read_ok set): an upstream's own empty, kept as 0
     * rows. Only "nothing answered" is the failed fetch described above. */
    if (!read_ok) {
      fprintf(stderr, "[%s] no mirror served a parseable %s GeoJSON — reporting "
                      "a failed fetch, not an empty register (env %s%s, %d mirror(s))\n",
              ctx->source_id, code, env_key ? env_key : "-",
              (env_url && *env_url) ? " set" : " unset", n_mirrors);
      return -1;
    }
    features = cJSON_CreateArray();   /* answered, and held nothing to keep */
  }
  int n = geojson_emit_features(sink, ctx->source_id, features);
  cJSON_Delete(features);
  fprintf(stderr, "[%s] emitted %d\n", ctx->source_id, n);
  return n >= 0 ? n : -1;
}
