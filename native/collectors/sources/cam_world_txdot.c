/* cam_world_txdot.c — TxDOT ITS district camera inventories (OSIRIS region
 * `texas`; stale clone server/src/world/cameras/regions/texas.js; OSIRIS is
 * MIT, see server/src/world/OSIRIS-LICENSE.txt).
 *
 *   https://its.txdot.gov/its/DistrictIts/GetCctvStatusListByDistrict?districtCode=<D>
 *
 * one keyless JSON per district (25), {roadwayCctvStatuses:{<roadway>:[{icd_Id,
 * name, latitude, longitude, hasSnapshot, statusDescription, equipLoc, ...}]}}.
 * TxDOT publishes no image URL: its page fetches each picture as base64 JSON
 * from GetCctvSnapshotByIcdId?districtCode=&icdId=. That API address is
 * recorded as `snapshot_api`; the camera's link is its district camera page.
 *
 * OSIRIS dropped cameras without a snapshot and those reporting Device
 * Error/Offline; here every camera with a position is emitted, hasSnapshot and
 * statusDescription carried as data. A district that fails is disclosed on
 * its own. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

static const char *const DISTRICTS[][2] = {
  {"ABL","Abilene"},{"AMA","Amarillo"},{"ATL","Atlanta"},{"AUS","Austin"},
  {"BMT","Beaumont"},{"BWD","Brownwood"},{"BRY","Bryan"},{"CHS","Childress"},
  {"CRP","Corpus Christi"},{"DAL","Dallas"},{"ELP","El Paso"},{"FTW","Fort Worth"},
  {"HOU","Houston"},{"LRD","Laredo"},{"LBB","Lubbock"},{"LFK","Lufkin"},
  {"ODA","Odessa"},{"PAR","Paris"},{"PHR","Pharr"},{"SJT","San Angelo"},
  {"SAT","San Antonio"},{"TYL","Tyler"},{"WAC","Waco"},{"WFS","Wichita Falls"},
  {"YKM","Yoakum"},
};
#define N_DIST ((int)(sizeof DISTRICTS / sizeof DISTRICTS[0]))

/* percent-encode for a query value */
static void qenc(const char *s, char *out, size_t n) {
  static const char *hex = "0123456789ABCDEF";
  size_t o = 0;
  for (; *s && o + 4 < n; s++) {
    unsigned char c = (unsigned char)*s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
      out[o++] = (char)c;
    else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
  }
  out[o] = 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int ok = 0, total = 0;
  for (int di = 0; di < N_DIST; di++) {
    if (ctx->cancel && *ctx->cancel) break;
    const char *code = DISTRICTS[di][0];
    char url[200];
    snprintf(url, sizeof url,
             "https://its.txdot.gov/its/DistrictIts/GetCctvStatusListByDistrict?districtCode=%s",
             code);
    feed_last_json_status_reset();
    cJSON *j = feed_get_json(ctx->http, url, 60000);
    const cJSON *groups = j ? cJSON_GetObjectItemCaseSensitive(j, "roadwayCctvStatuses") : NULL;
    if (!cJSON_IsObject(groups)) {
      long st = j ? 200 : feed_last_json_status();
      char why[96];
      if (j) snprintf(why, sizeof why, "JSON without roadwayCctvStatuses");
      else feed_status_describe(st, why, sizeof why);
      cw_tenant_failure(sink, ctx->source_id, "texas", code, url, st, why);
      cJSON_Delete(j);
      continue;
    }
    ok++;
    int returned = 0, stored = 0, unplaced = 0;
    const cJSON *rows;
    cJSON_ArrayForEach(rows, groups) {
      const cJSON *r;
      cJSON_ArrayForEach(r, rows) {
        returned++;
        const char *icd = cw_js(r, "icd_Id");
        double lat, lon;
        if (!icd || !*icd || !cw_jn(r, "latitude", &lat) ||
            !cw_jn(r, "longitude", &lon) || !cw_ll_ok(lat, lon)) {
          unplaced++; continue;
        }
        char eicd[600], snap[800], page[800];
        qenc(icd, eicd, sizeof eicd);
        snprintf(snap, sizeof snap,
                 "https://its.txdot.gov/its/DistrictIts/GetCctvSnapshotByIcdId?districtCode=%s&icdId=%s",
                 code, eicd);
        /* the district camera page; the id as a fragment keeps the uid unique */
        snprintf(page, sizeof page, "https://its.txdot.gov/its/District/%s/cameras#%s",
                 code, eicd);
        const cJSON *hs = cJSON_GetObjectItemCaseSensitive(r, "hasSnapshot");
        cam_kv ex[CW_MAX_EXTRA];
        int ne = 0;
        cw_str(ex, &ne, "url", page);           /* MUST be first */
        cw_str(ex, &ne, "snapshot_api", snap);
        cw_str(ex, &ne, "operator", "Texas DOT");
        cw_str(ex, &ne, "district", DISTRICTS[di][1]);
        cw_str(ex, &ne, "status", cw_js(r, "statusDescription"));
        if (hs) cw_bool(ex, &ne, "has_snapshot", cJSON_IsTrue(hs));
        cw_str(ex, &ne, "region", "texas");
        cw_str(ex, &ne, "upstream_id", icd);
        cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
        cw_str(ex, &ne, "geo_precision", "exact");
        const char *name = cw_js(r, "name");
        stored += cw_upsert(ctx, sink, lat, lon, (name && *name) ? name : icd,
                            "traffic", "world-txdot", "US", ex, ne, r, NULL);
      }
    }
    cJSON_Delete(j);
    cw_unplaced_notice(sink, ctx->source_id, code, returned, stored, unplaced,
                       "camera without icd_Id or a usable position");
    total += stored;
  }
  fprintf(stderr, "[%s] %d of %d districts read, %d cameras\n",
          ctx->source_id, ok, N_DIST, total);
  return ok ? 0 : -1;
}

static const source_def cam_world_txdot_def = {
  .id = "cam-world-txdot", .collector = "camera-discovery",
  .name = "TxDOT ITS traffic cameras (25 districts)",
  .update_interval_sec = 3600, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://its.txdot.gov/its/DistrictIts/GetCctvStatusListByDistrict",
  .description = "Every camera in the 25 TxDOT district ITS inventories: "
                 "name, roadway, direction, position, device status and "
                 "whether a snapshot is served, with the snapshot API "
                 "address for each.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_txdot_def)
