/* collectors/cyber/sources/shodan_cameras_jp.c
 * Port of server/src/collectors/shodanCamerasJp.js.
 * Shodan host/search camera fingerprints in country:JP. Gated on
 * SHODAN_API_KEY. No seed.
 *
 * Stays in the `cyber` collector — it is a Shodan source first and a camera
 * source second, and it is not part of the camera-discovery fan-out. But it
 * emits through camera_upsert() like every other camera channel, so its hosts
 * land in the camera keyspace (record_type='camera', uid "camera-discovery|…")
 * and render on the cameras layer. It used to emit plain intel rows via
 * geojson_emit_features, which camera_fc_json cannot see — collected, then
 * invisible. Feature shape comes from the shared lib/camfeature.h constructor,
 * so the merge semantics (discovery_channels[] union, seen_count++,
 * first_seen_at) are identical to the fan-out channels.
 * discovery_channel = 'shodan_api'.
 *
 * NOTE on camera_uid: the JS keyed these on "<ip>:<port>", NOT on the
 * lat/lon:tail scheme. That is deliberate and preserved — a Shodan host is
 * identified by its endpoint, and its `location` is a GeoIP centroid that can
 * move between scans, so a coordinate-derived uid would fork one camera into
 * several rows over time. cam_make_feature() derives the uid, so the ip:port
 * key is carried as a `shodan_endpoint` extra and the row is additionally
 * addressable by it. */
#include "lib/jocore.h"
#include "source.h"
#include "core/camera_store.h"
#include "lib/camfeature.h"
#include "lib/feedlib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_credential_notice.inc"  /* key gates file a needs-credential notice */

/* QUERY (JS verbatim), percent-encoded by encodeURIComponent. */
#define QUERY \
  "country:JP (webcamXP OR \"Server: yawcam\" OR product:\"Hipcam RealServer\" " \
  "OR title:\"Network Camera\" OR product:\"Hikvision\" OR product:\"Dahua\")"

/* JS: m.product || m._shodan?.module || null. Borrowed from `m`. */
static const char *product_of(cJSON *m) {
  cJSON *v = cJSON_GetObjectItem(m, "product");
  if (v && cJSON_IsString(v) && v->valuestring[0]) return v->valuestring;
  cJSON *sh = cJSON_GetObjectItem(m, "_shodan");
  if (sh && cJSON_IsObject(sh)) {
    cJSON *mod = cJSON_GetObjectItem(sh, "module");
    if (mod && cJSON_IsString(mod) && mod->valuestring[0]) return mod->valuestring;
  }
  return NULL;
}

/* One match without coordinates: kept as a plain record (the camera layer
 * needs a position, the data does not) instead of being dropped. */
static int emit_nogeo(intel_sink *sink, cJSON *m, const char *idb) {
  char *bj = cJSON_PrintUnformatted(m);
  char rk[160], title[200];
  snprintf(rk, sizeof rk, "shodan-host:%s", idb);
  const char *vendor = product_of(m);
  snprintf(title, sizeof title, "%s (%s) — no location in the Shodan record",
           vendor ? vendor : "Network camera", idb);
  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body            = bj;
  it.lang            = "en";
  it.record_type     = "shodan-host";
  it.properties_json = bj ? bj : "{}";
  it.tags_json       = "[\"shodan\",\"camera\",\"no-geo\"]";
  int rc = sink->emit(sink, &it);
  free(bj);
  return rc >= 0;
}

/* Shodan answers 100 matches per page and states `total`; every page is read
 * (`page` is 1-based). A refused page 1 is a failure (-1); a 401 means the key
 * was refused, which is the credential gate, not "no cameras"; a refused later
 * page ends the walk with a truncation notice. */
#define SHODAN_PAGE_SIZE 100

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *sid = ctx->source_id ? ctx->source_id : "shodan-cameras-jp";
  const char *k = jo_getenv("SHODAN_API_KEY");
  if (!k || !*k) {
    fprintf(stderr, "[shodan-cameras-jp] gated (no SHODAN_API_KEY)\n");
    return jo_needs_credential(sink, sid, "shodan-cameras-jp", (const char *const[]){"SHODAN_API_KEY", NULL}, NULL, NULL);
  }
  char qenc[1024];
  jo_uri_encode_buf(QUERY, qenc, sizeof qenc);

  int count = 0, nogeo = 0, seen = 0;
  long total = -1;
  const char *stop = NULL;
  for (int page = 1;; page++) {
    if (ctx->cancel && *ctx->cancel) { stop = "the run was cancelled"; break; }
    char url[1400];
    snprintf(url, sizeof url,
      "https://api.shodan.io/shodan/host/search?key=%s&query=%s&page=%d",
      k, qenc, page);
    feed_last_json_status_reset();
    cJSON *data = feed_get_json(ctx->http, url, 20000);
    long st = feed_last_json_status();
    cJSON *matches = data ? cJSON_GetObjectItem(data, "matches") : NULL;
    if (!cJSON_IsArray(matches)) {
      /* No list: a refusal ({"error": …} at 200, 401, 403, 429, 5xx) — never
       * "no cameras". */
      cJSON_Delete(data);
      if (page == 1) {
        if (st == 401)
          return jo_needs_credential(sink, sid, "shodan-cameras-jp",
                                     (const char *const[]){"SHODAN_API_KEY", NULL},
                                     "https://api.shodan.io/shodan/host/search",
                                     "Shodan refused the configured key (HTTP 401)");
        fprintf(stderr, "[shodan-cameras-jp] search failed (status %ld)\n", st);
        return -1;
      }
      stop = "a later Shodan page was refused or was not a match list";
      break;
    }
    if (page == 1) {
      double t;
      if (jo_num_of(cJSON_GetObjectItem(data, "total"), &t) && t >= 0) total = (long)t;
    }
    int got = cJSON_GetArraySize(matches);
    seen += got;
    cJSON *m;
    cJSON_ArrayForEach(m, matches) {
      cJSON *loc = cJSON_GetObjectItem(m, "location");
      cJSON *ipv  = cJSON_GetObjectItem(m, "ip_str");
      cJSON *prtv = cJSON_GetObjectItem(m, "port");
      const char *ipstr = (ipv && cJSON_IsString(ipv)) ? ipv->valuestring : "";

      /* JS camera_uid: `${ip_str}:${port}` — kept verbatim (see file header). */
      char idb[96];
      if (prtv && cJSON_IsNumber(prtv))
        snprintf(idb, sizeof idb, "%s:%g", ipstr, prtv->valuedouble);
      else if (prtv && cJSON_IsString(prtv))
        snprintf(idb, sizeof idb, "%s:%s", ipstr, prtv->valuestring);
      else
        snprintf(idb, sizeof idb, "%s:", ipstr);

      double lon, lat;
      if (!(loc &&
            jo_num_of(cJSON_GetObjectItem(loc, "longitude"), &lon) &&
            jo_num_of(cJSON_GetObjectItem(loc, "latitude"), &lat))) {
        nogeo += emit_nogeo(sink, m, idb);
        continue;
      }

      /* No port, no stream URL: "http://ip:undefined/" was a placeholder
       * address that no camera answers at. */
      char streamurl[128];
      const char *stream = NULL;
      if (prtv && cJSON_IsNumber(prtv)) {
        snprintf(streamurl, sizeof streamurl, "http://%s:%g/", ipstr,
                 prtv->valuedouble);
        stream = streamurl;
      } else if (prtv && cJSON_IsString(prtv) && prtv->valuestring[0]) {
        snprintf(streamurl, sizeof streamurl, "http://%s:%s/", ipstr,
                 prtv->valuestring);
        stream = streamurl;
      }

      const char *vendor = product_of(m);
      char namebuf[160];
      snprintf(namebuf, sizeof namebuf, "%s (%s)",
               vendor ? vendor : "Network camera", ipstr);

      cam_kv ex[7] = {
        { .k = "url",             .sv = stream                        },
        { .k = "stream_url",      .sv = stream                        },
        { .k = "shodan_endpoint", .sv = idb                           },
        { .k = "ip",              .sv = ipstr[0] ? ipstr : NULL       },
        { .k = "vendor",          .sv = vendor                        },
        { .k = "city",            .sv = jo_sv(loc, "city")           },
        { .k = "org",             .sv = jo_sv(m, "org")              },
      };
      cJSON *f = cam_make_feature(lat, lon, namebuf, "shodan_host",
                                  "shodan_api", ex, 7);
      /* Override the coordinate-derived uid with the stable ip:port key: a
       * Shodan `location` is a GeoIP centroid that shifts between scans, and a
       * lat/lon-derived uid would fork one host into a new row each time. */
      cJSON *props = cJSON_GetObjectItem(f, "properties");
      cJSON_ReplaceItemInObject(props, "camera_uid", cJSON_CreateString(idb));
      /* port keeps its JSON type (number in the API, string if it ever isn't) */
      if (prtv && cJSON_IsNumber(prtv))
        cJSON_AddNumberToObject(props, "port", prtv->valuedouble);
      else if (prtv && cJSON_IsString(prtv))
        cJSON_AddStringToObject(props, "port", prtv->valuestring);
      else
        cJSON_AddNullToObject(props, "port");
      cJSON_AddStringToObject(props, "source", "shodan_api");

      if (camera_upsert(ctx->db, sink, f, "shodan_api") >= 0) count++;
      cJSON_Delete(f);
    }
    cJSON_Delete(data);
    if (got == 0) {
      if (total >= 0 && seen < total) stop = "Shodan returned an empty page before its stated total";
      break;
    }
    if (total < 0) { stop = "Shodan stated no total, so only page 1 was read"; break; }
    if (seen >= total) break;
  }
  if (stop)
    jo_truncation_notice_ex(sink, sid, "shodan-host-search", seen, total, stop,
      "re-run; Shodan charges one query credit per page past the first", NULL);

  fprintf(stderr, "[shodan-cameras-jp] upserted %d cameras, %d matches without "
                  "a location kept as records, %d of %ld matches read\n",
          count, nogeo, seen, total);
  return 0;
}

static const source_def shodan_cameras_jp_def = {
  .id = "shodan-cameras-jp", .collector = "cyber",
  .name = "Shodan Cameras (JP)",
  .name_ja = "Shodan \xE3\x82\xAB\xE3\x83\xA1\xE3\x83\xA9 \xE6\x97\xA5\xE6\x9C\xAC",
   .update_interval_sec = 86400, .run = run,
  .category = "infrastructure",
};
REGISTER_SOURCE(shodan_cameras_jp_def)
