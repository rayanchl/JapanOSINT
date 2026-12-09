/* collectors/pod/c2_ipgeo_pod.c — put malware C2 rows on the map.
 *
 * The C2 feeds (abuse.ch Feodo Tracker, ThreatFox ip:port IOCs, the ViriBack
 * C2 tracker, C2IntelFeeds) publish an IP address per command-and-control
 * server and no coordinate. OSIRIS (MIT; src/lib/c2-indicators.ts, ported in
 * the stale Node clone as server/src/world/cyber/ipgeo.js) placed each one at
 * ip-api.com's geolocation of that address. This pod does the same, after the
 * fact, over what the feeds already stored:
 *
 *   1. collect up to BATCH x JO_C2_IPGEO_BATCHES distinct C2 addresses whose
 *      rows have no point and that ipgeo_cache has never seen;
 *   2. POST them to http://ip-api.com/batch (<= 100 per request) — the free
 *      tier is HTTP-only (https answers 403) and allows 15 batch requests a
 *      minute, so requests are paced >= 4.1 s apart and a run makes at most
 *      JO_C2_IPGEO_BATCHES (default 12) of them;
 *   3. store every answer in ipgeo_cache, a failure ("private range",
 *      "reserved range", "invalid query") included with ip-api's message, so
 *      it is not asked again;
 *   4. write the point onto every stored row carrying that address:
 *      lat/lon/geometry with geom_source='ipgeo' (core/intel.c keeps an
 *      'ipgeo' point across the feed's next refresh, like 'llm'/'exif'), and
 *      properties.ip_geo = {provider, basis, country, city, isp, as, …}.
 *
 * The two addresses of an observed malware link (c2-observed-links,
 * collectors/sources/world_c2_links.c) are located the same way; such a row
 * gets a LineString only once BOTH ends are placed (step 4b), never a point.
 *
 * A feed refresh rewrites `properties`, so step 4 also runs for rows whose
 * point is kept but whose ip_geo block the refresh dropped (from the cache,
 * no request).
 *
 * WHAT THE POINT IS. ip-api.com's estimate of where the ADDRESS is hosted —
 * a datacentre or ISP location, often a city centre. It is not where the
 * operator is, and it is never a country centroid: an address ip-api could not
 * place stays off the map (rule 1).
 *
 * RATE LIMITS. A 429, or any non-200, ends the run at once with no retry
 * (http_request retries = 0): OSINTsaas turned ip-api rate limits into bans by
 * retrying them. The addresses not asked stay candidates for the next run. */
#include "source.h"
#include "core/db.h"
#include "core/intel.h"
#include "third_party/cJSON.h"
#include "lib/joenv.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "_timefmt.inc"

#define IPAPI_BATCH_URL \
  "http://ip-api.com/batch?fields=status,message,country,countryCode," \
  "regionName,city,lat,lon,isp,org,as,query"
#define BATCH 100
#define PACE_MS 4100            /* 15 requests/min = one per 4 s, plus slack */

/* The C2 sources and where each keeps the address in `properties`. */
typedef struct { const char *source_id, *ip_path; } c2_src;
static const c2_src C2[] = {
  { "FEODO_GLOBAL",         "$.ip" },
  { "THREATFOX_GLOBAL",     "$.ip" },   /* only ip:port IOCs carry $.ip */
  { "cyb-viriback-tracker", "$.IP" },   /* CSV header Family,URL,IP,FirstSeen */
  { "world-c2intel-feeds",  "$.ip" },
};
#define NC2 (sizeof C2 / sizeof C2[0])

/* Observed malware links (collectors/sources/world_c2_links.c): two addresses
 * per row. They are located like the C2 rows, but the row is a LINE: it gets
 * its geometry only when BOTH ends are placed (link_apply), never a point. */
#define LINK_SRC "c2-observed-links"
static const char *const LINK_ENDS[] = { "$.from_ip", "$.to_ip" };
#define NLINK_ENDS (sizeof LINK_ENDS / sizeof LINK_ENDS[0])

static int is_ipv4(const char *s) {
  int parts = 0, v = -1;
  for (const char *p = s; ; p++) {
    if (*p >= '0' && *p <= '9') {
      v = (v < 0 ? 0 : v) * 10 + (*p - '0');
      if (v > 255) return 0;
    } else if (*p == '.' || *p == 0) {
      if (v < 0) return 0;
      parts++; v = -1;
      if (!*p) break;
    } else return 0;
  }
  return parts == 4;
}

static void sleep_ms(int ms) {
  struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
  nanosleep(&ts, NULL);
}

static const char *col(sqlite3_stmt *s, int i) {
  const unsigned char *t = sqlite3_column_text(s, i);
  return t ? (const char *)t : NULL;
}

/* The properties.ip_geo block for one cached success. Caller frees. */
static cJSON *geo_block(sqlite3_stmt *c) {
  /* columns: ip,lat,lon,country_code,country,region,city,isp,org,asn,fetched_at */
  cJSON *g = cJSON_CreateObject();
  cJSON_AddStringToObject(g, "provider", "ip-api.com");
  cJSON_AddStringToObject(g, "basis",
    "ip-api.com geolocation of the C2 IP address (where the address is hosted, "
    "not where its operator is)");
  cJSON_AddStringToObject(g, "ip", col(c, 0));
  const char *names[] = { NULL, NULL, NULL, "country_code", "country", "region",
                          "city", "isp", "org", "as", "looked_up_at" };
  for (int i = 3; i <= 10; i++) {
    const char *v = col(c, i);
    if (v && *v) cJSON_AddStringToObject(g, names[i], v);
  }
  return g;
}

/* Write the cached point for `ip` onto every row of source `k` that carries
 * it and either has no point or lost its ip_geo block to a refresh. */
static int apply_ip(db_handle *db, size_t k, const char *ip) {
  sqlite3_stmt *c;
  if (sqlite3_prepare_v2(db->h,
        "SELECT ip,lat,lon,country_code,country,region,city,isp,org,asn,fetched_at"
        " FROM ipgeo_cache WHERE ip=?1 AND status='success'"
        " AND lat IS NOT NULL AND lon IS NOT NULL", -1, &c, NULL) != SQLITE_OK)
    return 0;
  sqlite3_bind_text(c, 1, ip, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(c) != SQLITE_ROW) { sqlite3_finalize(c); return 0; }
  double lat = sqlite3_column_double(c, 1), lon = sqlite3_column_double(c, 2);
  cJSON *g = geo_block(c);
  sqlite3_finalize(c);

  char sql[512];
  snprintf(sql, sizeof sql,
           "SELECT uid, properties FROM intel_items WHERE source_id=?1"
           " AND json_extract(properties,'%s')=?2"
           " AND (lat IS NULL OR (geom_source='ipgeo'"
           "      AND json_extract(properties,'$.ip_geo') IS NULL))",
           C2[k].ip_path);
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) != SQLITE_OK) { cJSON_Delete(g); return 0; }
  sqlite3_bind_text(s, 1, C2[k].source_id, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 2, ip, -1, SQLITE_TRANSIENT);
  /* collect first: updating rows under a live SELECT cursor on the same table
   * can revisit them */
  int cap = 64, n = 0;
  char **uids = malloc(sizeof *uids * (size_t)cap);
  char **props = malloc(sizeof *props * (size_t)cap);
  while (uids && props && sqlite3_step(s) == SQLITE_ROW) {
    if (n == cap) {
      cap *= 2;
      char **u2 = realloc(uids, sizeof *uids * (size_t)cap);
      if (!u2) break;
      uids = u2;
      char **p2 = realloc(props, sizeof *props * (size_t)cap);
      if (!p2) break;
      props = p2;
    }
    const char *u = col(s, 0), *p = col(s, 1);
    if (!u) continue;
    uids[n] = strdup(u);
    props[n] = strdup(p ? p : "{}");
    n++;
  }
  sqlite3_finalize(s);

  char geom[128];
  snprintf(geom, sizeof geom, "{\"type\":\"Point\",\"coordinates\":[%.6f,%.6f]}", lon, lat);
  char now[40];
  if (!jo_now_iso(now, sizeof now)) snprintf(now, sizeof now, "%s", "");
  int done = 0;
  for (int i = 0; i < n; i++) {
    cJSON *p = cJSON_Parse(props[i]);
    if (!cJSON_IsObject(p)) { cJSON_Delete(p); p = cJSON_CreateObject(); }
    cJSON_DeleteItemFromObject(p, "ip_geo");
    cJSON_AddItemToObject(p, "ip_geo", cJSON_Duplicate(g, 1));
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    sqlite3_stmt *u;
    if (pj && sqlite3_prepare_v2(db->h,
          "UPDATE intel_items SET lat=?1, lon=?2, geometry=?3, geom_source='ipgeo',"
          " geom_at=?4, properties=?5 WHERE uid=?6", -1, &u, NULL) == SQLITE_OK) {
      sqlite3_bind_double(u, 1, lat);
      sqlite3_bind_double(u, 2, lon);
      sqlite3_bind_text(u, 3, geom, -1, SQLITE_TRANSIENT);
      if (*now) sqlite3_bind_text(u, 4, now, -1, SQLITE_TRANSIENT);
      else sqlite3_bind_null(u, 4);
      sqlite3_bind_text(u, 5, pj, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(u, 6, uids[i], -1, SQLITE_TRANSIENT);
      if (sqlite3_step(u) == SQLITE_DONE) {
        done++;
        intel_fts_remirror(db, uids[i]);   /* properties is FTS-mirrored */
      }
      sqlite3_finalize(u);
    }
    free(pj);
    free(uids[i]); free(props[i]);
  }
  free(uids); free(props);
  cJSON_Delete(g);
  return done;
}

/* Draw every observed-link row that has no geometry yet and whose two
 * addresses ip-api has placed: LineString [from, to], lat/lon = the C2 end,
 * geom_source 'ipgeo' (kept across the source's next refresh by core/intel.c)
 * and properties.ip_geo_from / ip_geo_to. Returns rows drawn. */
static int link_apply(db_handle *db) {
  static const char *Q =
    "SELECT i.uid, i.properties, a.ip, a.lat, a.lon, b.ip, b.lat, b.lon"
    "  FROM intel_items i"
    "  JOIN ipgeo_cache a ON a.ip=json_extract(i.properties,'$.from_ip')"
    "   AND a.status='success' AND a.lat IS NOT NULL"
    "  JOIN ipgeo_cache b ON b.ip=json_extract(i.properties,'$.to_ip')"
    "   AND b.status='success' AND b.lat IS NOT NULL"
    " WHERE i.source_id='" LINK_SRC "' AND i.lat IS NULL";
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h, Q, -1, &s, NULL) != SQLITE_OK) return 0;
  typedef struct { char *uid, *props, *ipa, *ipb; double la, loa, lb, lob; } row;
  int cap = 64, n = 0;
  row *rows = malloc(sizeof *rows * (size_t)cap);
  while (rows && sqlite3_step(s) == SQLITE_ROW) {     /* collect, then update */
    if (n == cap) {
      row *r2 = realloc(rows, sizeof *rows * (size_t)(cap * 2));
      if (!r2) break;
      rows = r2; cap *= 2;
    }
    const char *u = col(s, 0), *p = col(s, 1), *a = col(s, 2), *b = col(s, 5);
    if (!u || !a || !b) continue;
    rows[n] = (row){ strdup(u), strdup(p ? p : "{}"), strdup(a), strdup(b),
                     sqlite3_column_double(s, 3), sqlite3_column_double(s, 4),
                     sqlite3_column_double(s, 6), sqlite3_column_double(s, 7) };
    n++;
  }
  sqlite3_finalize(s);
  char now[40];
  if (!jo_now_iso(now, sizeof now)) now[0] = 0;
  int done = 0;
  for (int i = 0; i < n; i++) {
    cJSON *p = cJSON_Parse(rows[i].props);
    if (!cJSON_IsObject(p)) { cJSON_Delete(p); p = cJSON_CreateObject(); }
    const char *ends[2] = { rows[i].ipa, rows[i].ipb };
    const char *keys[2] = { "ip_geo_from", "ip_geo_to" };
    for (int e = 0; e < 2; e++) {
      sqlite3_stmt *c;
      if (sqlite3_prepare_v2(db->h,
            "SELECT ip,lat,lon,country_code,country,region,city,isp,org,asn,fetched_at"
            " FROM ipgeo_cache WHERE ip=?1", -1, &c, NULL) != SQLITE_OK) continue;
      sqlite3_bind_text(c, 1, ends[e], -1, SQLITE_TRANSIENT);
      if (sqlite3_step(c) == SQLITE_ROW) {
        cJSON_DeleteItemFromObject(p, keys[e]);
        cJSON_AddItemToObject(p, keys[e], geo_block(c));
      }
      sqlite3_finalize(c);
    }
    cJSON_DeleteItemFromObject(p, "geo_status");
    cJSON_AddStringToObject(p, "geo_status", "both ends located");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char geom[256];
    snprintf(geom, sizeof geom,
             "{\"type\":\"LineString\",\"coordinates\":[[%.6f,%.6f],[%.6f,%.6f]]}",
             rows[i].loa, rows[i].la, rows[i].lob, rows[i].lb);
    sqlite3_stmt *u;
    if (pj && sqlite3_prepare_v2(db->h,
          "UPDATE intel_items SET lat=?1, lon=?2, geometry=?3, geom_source='ipgeo',"
          " geom_at=?4, properties=?5 WHERE uid=?6", -1, &u, NULL) == SQLITE_OK) {
      sqlite3_bind_double(u, 1, rows[i].lb);
      sqlite3_bind_double(u, 2, rows[i].lob);
      sqlite3_bind_text(u, 3, geom, -1, SQLITE_TRANSIENT);
      if (*now) sqlite3_bind_text(u, 4, now, -1, SQLITE_TRANSIENT);
      else sqlite3_bind_null(u, 4);
      sqlite3_bind_text(u, 5, pj, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(u, 6, rows[i].uid, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(u) == SQLITE_DONE) { done++; intel_fts_remirror(db, rows[i].uid); }
      sqlite3_finalize(u);
    }
    free(pj);
    free(rows[i].uid); free(rows[i].props); free(rows[i].ipa); free(rows[i].ipb);
  }
  free(rows);
  return done;
}

static void cache_put(db_handle *db, const cJSON *r, const char *now) {
  const char *ip = cJSON_GetStringValue(cJSON_GetObjectItem(r, "query"));
  const char *st = cJSON_GetStringValue(cJSON_GetObjectItem(r, "status"));
  if (!ip || !st) return;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h,
        "INSERT OR REPLACE INTO ipgeo_cache(ip,status,message,lat,lon,country_code,"
        "country,region,city,isp,org,asn,provider,fetched_at)"
        " VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,'ip-api.com',?13)",
        -1, &s, NULL) != SQLITE_OK) return;
  sqlite3_bind_text(s, 1, ip, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, st, -1, SQLITE_TRANSIENT);
  static const char *keys[] = { "message", NULL, NULL, "countryCode", "country",
                                "regionName", "city", "isp", "org", "as" };
  for (int i = 0; i < 10; i++) {
    int bi = 3 + i;
    if (i == 1 || i == 2) {
      const cJSON *v = cJSON_GetObjectItem(r, i == 1 ? "lat" : "lon");
      if (!strcmp(st, "success") && cJSON_IsNumber(v)) sqlite3_bind_double(s, bi, v->valuedouble);
      else sqlite3_bind_null(s, bi);
      continue;
    }
    const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(r, keys[i]));
    if (v && *v) sqlite3_bind_text(s, bi, v, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(s, bi);
  }
  sqlite3_bind_text(s, 13, now, -1, SQLITE_TRANSIENT);
  sqlite3_step(s);
  sqlite3_finalize(s);
}

static int pod_run(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;
  if (!ctx || !ctx->db || !ctx->db->h) return 0;
  db_handle *db = ctx->db;
  int batches = jo_env_int_strict("JO_C2_IPGEO_BATCHES", 12, 1, 15);
  int want = batches * BATCH;

  /* 1. candidates: addresses on a C2 row without a point, never asked. */
  char sql[4096];
  int o = 0;
  for (size_t k = 0; k < NC2 && o < (int)sizeof sql - 512; k++) {
    int n = snprintf(sql + o, sizeof sql - (size_t)o,
      "%sSELECT json_extract(properties,'%s') AS ip FROM intel_items"
      " WHERE source_id='%s' AND lat IS NULL"
      " AND json_extract(properties,'%s') IS NOT NULL",
      k ? " UNION " : "", C2[k].ip_path, C2[k].source_id, C2[k].ip_path);
    if (n < 0 || n >= (int)(sizeof sql - (size_t)o)) break;
    o += n;
  }
  /* The two ends of an observed link (collectors/sources/world_c2_links.c):
   * located here so ip-api has ONE client and one pace. */
  for (size_t k = 0; k < NLINK_ENDS && o < (int)sizeof sql - 512; k++) {
    int n = snprintf(sql + o, sizeof sql - (size_t)o,
      " UNION SELECT json_extract(properties,'%s') AS ip FROM intel_items"
      " WHERE source_id='%s' AND lat IS NULL"
      " AND json_extract(properties,'%s') IS NOT NULL",
      LINK_ENDS[k], LINK_SRC, LINK_ENDS[k]);
    if (n < 0 || n >= (int)(sizeof sql - (size_t)o)) break;
    o += n;
  }
  snprintf(sql + o, sizeof sql - (size_t)o,
           " EXCEPT SELECT ip FROM ipgeo_cache LIMIT %d", want * 4);
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) != SQLITE_OK) {
    fprintf(stderr, "[c2-ipgeo] candidate query failed: %s\n", sqlite3_errmsg(db->h));
    return 0;
  }
  char (*ips)[48] = calloc((size_t)want, sizeof *ips);
  int nip = 0, skipped_non_ipv4 = 0;
  while (ips && nip < want && sqlite3_step(s) == SQLITE_ROW) {
    const char *ip = col(s, 0);
    if (!ip) continue;
    if (!is_ipv4(ip)) { skipped_non_ipv4++; continue; }
    snprintf(ips[nip++], sizeof ips[0], "%s", ip);
  }
  sqlite3_finalize(s);

  char now[40];
  if (!jo_now_iso(now, sizeof now)) {
    fprintf(stderr, "[c2-ipgeo] cannot render the run timestamp — pass skipped\n");
    free(ips);
    return 0;
  }

  /* 2-3. ask ip-api, paced, stop on the first refusal. */
  int asked = 0, ok = 0, failed = 0, stop_status = 0;
  for (int b = 0; b * BATCH < nip; b++) {
    if (ctx->cancel && *ctx->cancel) break;
    if (b) sleep_ms(PACE_MS);
    cJSON *arr = cJSON_CreateArray();
    int end = (b + 1) * BATCH < nip ? (b + 1) * BATCH : nip;
    for (int i = b * BATCH; i < end; i++) cJSON_AddItemToArray(arr, cJSON_CreateString(ips[i]));
    char *body = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    if (!body) break;
    const char *hdrs[] = { "Content-Type: application/json", NULL };
    http_response hr = {0};
    int rc = http_request(ctx->http, "POST", IPAPI_BATCH_URL, hdrs, body,
                          strlen(body), 20000, 0 /* never retry: 429 = stop */, &hr);
    free(body);
    if (rc != 0 || hr.status != 200 || !hr.body) {
      stop_status = (int)hr.status;
      fprintf(stderr, "[c2-ipgeo] ip-api batch refused (status %ld) — run ends, "
                      "%d address(es) left for the next run\n",
              hr.status, nip - b * BATCH);
      http_response_free(&hr);
      break;
    }
    cJSON *res = cJSON_Parse(hr.body);
    http_response_free(&hr);
    if (!cJSON_IsArray(res)) {
      fprintf(stderr, "[c2-ipgeo] ip-api batch answered 200 with a non-array body — run ends\n");
      cJSON_Delete(res);
      stop_status = -1;
      break;
    }
    sqlite3_exec(db->h, "BEGIN", NULL, NULL, NULL);
    cJSON *r;
    cJSON_ArrayForEach(r, res) {
      const char *st = cJSON_GetStringValue(cJSON_GetObjectItem(r, "status"));
      if (st && !strcmp(st, "success")) ok++; else failed++;
      cache_put(db, r, now);
    }
    sqlite3_exec(db->h, "COMMIT", NULL, NULL, NULL);
    asked += end - b * BATCH;
    cJSON_Delete(res);
  }
  free(ips);

  /* 4. write points onto rows: newly cached addresses, and rows a refresh
   * stripped of their ip_geo block. */
  int placed = 0;
  for (size_t k = 0; k < NC2; k++) {
    char q[1024];
    snprintf(q, sizeof q,
      "SELECT DISTINCT json_extract(i.properties,'%s') FROM intel_items i"
      " JOIN ipgeo_cache c ON c.ip=json_extract(i.properties,'%s')"
      " WHERE i.source_id=?1 AND c.status='success' AND c.lat IS NOT NULL"
      " AND (i.lat IS NULL OR (i.geom_source='ipgeo'"
      "      AND json_extract(i.properties,'$.ip_geo') IS NULL))",
      C2[k].ip_path, C2[k].ip_path);
    if (sqlite3_prepare_v2(db->h, q, -1, &s, NULL) != SQLITE_OK) continue;
    sqlite3_bind_text(s, 1, C2[k].source_id, -1, SQLITE_STATIC);
    int cap = 256, n = 0;
    char **todo = malloc(sizeof *todo * (size_t)cap);
    while (todo && sqlite3_step(s) == SQLITE_ROW) {
      const char *ip = col(s, 0);
      if (!ip) continue;
      if (n == cap) {
        cap *= 2;
        char **t2 = realloc(todo, sizeof *todo * (size_t)cap);
        if (!t2) break;
        todo = t2;
      }
      todo[n++] = strdup(ip);
    }
    sqlite3_finalize(s);
    sqlite3_exec(db->h, "BEGIN", NULL, NULL, NULL);
    for (int i = 0; i < n; i++) { placed += apply_ip(db, k, todo[i]); free(todo[i]); }
    sqlite3_exec(db->h, "COMMIT", NULL, NULL, NULL);
    free(todo);
  }
  /* 4b. observed links whose two ends are now both placed. */
  sqlite3_exec(db->h, "BEGIN", NULL, NULL, NULL);
  int links_drawn = link_apply(db);
  sqlite3_exec(db->h, "COMMIT", NULL, NULL, NULL);

  fprintf(stderr, "[c2-ipgeo] candidates=%d asked=%d located=%d unlocatable=%d "
                  "non_ipv4_skipped=%d rows_placed=%d links_drawn=%d%s\n",
          nip, asked, ok, failed, skipped_non_ipv4, placed, links_drawn,
          stop_status ? " (stopped on a refusal; no retry)" : "");
  return 0;                     /* a pod with nothing to do is not an error */
}

static const source_def c2_ipgeo_def = {
  .id = "c2-ipgeo", .collector = "_enrich", .kind = SOURCE_KIND_POD,
  .name = "C2 address geolocation (ip-api.com)",
  .name_ja = "C2 IP \xe4\xbd\x8d\xe7\xbd\xae\xe6\x8e\xa8\xe5\xae\x9a",
  .update_interval_sec = 300, .run = pod_run,
  .category = "enrichment", .type = "api", .url = "http://ip-api.com/batch",
  .description = "Places stored malware C2 rows (Feodo, ThreatFox ip:port, ViriBack, "
                 "C2IntelFeeds) at ip-api.com's geolocation of their IP address, and "
                 "draws an observed malware link once both its ends are placed; "
                 "<=100 addresses per request, <=15 requests/min, no retry on 429.",
  .free_tier = 1 };
REGISTER_SOURCE(c2_ipgeo_def)
