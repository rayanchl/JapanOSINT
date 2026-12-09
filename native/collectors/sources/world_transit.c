/* collectors/sources/world_transit.c — worldwide live public-transport vehicles.
 *
 * Ported from OSIRIS src/lib/{gtfs-rt,transit,transit-live,transit-feeds*}.ts via
 * the stale Node port server/src/world/transit/ (MIT, docs/osiris/). Japan's
 * GTFS-RT (gtfs_rt_jp.c, ODPT) is separate and untouched.
 *
 * ONE service for the GTFS-Realtime platform (rule 5): the operators are its
 * tenants, listed in _world_transit_feeds.inc (the OSIRIS catalogue: 197
 * keyless VehiclePositions feeds from the Mobility Database + keyed ones). Each
 * run reads every feed — 8 at a time, each on its own http client absorbed into
 * the run's — decodes it with lib/gtfsrt.c (the GB Bus Open Data feed is a ZIP
 * holding one .pb) and emits one row per vehicle entity, keyed
 * "<feed id>:<vehicle id>" (entity id when the vehicle carries none).
 *
 * Rule 1/2: OSIRIS hid vehicles whose position was older than 15 minutes ("out
 * of service"); here every vehicle a feed published is emitted and the old ones
 * carry `stale: true` with their age. A feed that failed (HTTP status, not a
 * FeedMessage, ZIP unreadable) is named in ONE in-band notice; a keyed feed
 * whose variable is unset is named in ONE needs-credential notice and not
 * asked. The run fails (-1) only when every feed that was asked failed.
 *
 * Not ported: OSIRIS's per-route display names (transit-routes.generated, 1.1
 * MB of routes.txt extracts) — the vehicle row carries the feed's route_id and
 * the feed-level mode; the OSIRIS "systems" coverage layer (a derived count per
 * operator) — the per-feed counts are in this run's notice instead. */
#include "source.h"
#include "core/httpclient.h"
#include "lib/gtfsrt.h"
#include "lib/zipread.h"
#include "lib/jocore.h"
#include "third_party/cJSON.h"
#include "_credential_notice.inc"
#include "_timefmt.inc"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WT_ID "world-transit-vehicles"
#define WT_WORKERS 8
#define WT_STALE_S (15 * 60)

typedef struct {
  const char *id, *provider, *country, *region, *url;
  const char *headers;        /* "Name: value" lines, '\n'-separated, or NULL */
  int zip;
  const char *mode, *license, *mdb;
  const char *key_env, *key_header, *key_prefix, *key_query, *key_signup;
  double bbox[4];             /* w, s, e, n — the operator's service area */
} wt_feed;

#include "_world_transit_feeds.inc"

typedef struct {
  int asked, ok, skipped;     /* skipped = keyed feed without its variable */
  long status;
  char err[320];
  gtfsrt_feed f;
} wt_result;

typedef struct {
  const source_ctx *ctx;
  wt_result *res;
  int next;
  pthread_mutex_t mu;
} wt_work;

static void read_feed(const source_ctx *ctx, const wt_feed *fd, wt_result *r) {
  const char *key = fd->key_env ? jo_env(fd->key_env) : NULL;
  if (fd->key_env && !key) { r->skipped = 1; return; }
  r->asked = 1;

  char url[1024];
  if (key && fd->key_query) {
    char *ek = jo_urlencode(key);
    snprintf(url, sizeof url, "%s%c%s=%s", fd->url, strchr(fd->url, '?') ? '&' : '?',
             fd->key_query, ek ? ek : "");
    free(ek);
  } else snprintf(url, sizeof url, "%s", fd->url);

  const char *hdrs[8]; int nh = 0;
  char hbuf[512] = "", keyh[512] = "";
  if (fd->headers) {
    snprintf(hbuf, sizeof hbuf, "%s", fd->headers);
    for (char *save = NULL, *t = strtok_r(hbuf, "\n", &save); t && nh < 5; t = strtok_r(NULL, "\n", &save))
      hdrs[nh++] = t;
  }
  if (key && fd->key_header) {
    snprintf(keyh, sizeof keyh, "%s: %s%s", fd->key_header, fd->key_prefix ? fd->key_prefix : "", key);
    hdrs[nh++] = keyh;
  }
  hdrs[nh++] = "Accept: application/x-protobuf, application/octet-stream, */*";
  hdrs[nh] = NULL;

  http_client *h = http_client_new();
  if (!h) { snprintf(r->err, sizeof r->err, "no http client"); return; }
  http_response resp = {0};
  int rc = http_request(h, "GET", url, hdrs, NULL, 0, fd->zip ? 45000 : 20000, 1, &resp);
  r->status = resp.status;
  if (rc != 0) snprintf(r->err, sizeof r->err, "transport failure (no HTTP answer)");
  else if (resp.status < 200 || resp.status >= 300)
    snprintf(r->err, sizeof r->err, "HTTP %ld%s", resp.status,
             key && (resp.status == 401 || resp.status == 403) ? " (key refused)" : "");
  else {
    const unsigned char *buf = (const unsigned char *)resp.body;
    size_t len = resp.body_len;
    char *unz = NULL;
    if (fd->zip) {
      size_t ul = 0;
      unz = zip_first_entry(resp.body, resp.body_len, &ul);
      if (!unz) snprintf(r->err, sizeof r->err, "HTTP %ld, %zu bytes, ZIP unreadable",
                         resp.status, resp.body_len);
      buf = (const unsigned char *)unz; len = ul;
    }
    if (buf) {
      char derr[120];
      if (gtfsrt_decode(buf, len, &r->f, derr, sizeof derr) != 0)
        snprintf(r->err, sizeof r->err, "HTTP %ld, %zu bytes, not a GTFS-RT FeedMessage: %s",
                 resp.status, len, derr);
      else r->ok = 1;
    }
    free(unz);
  }
  http_response_free(&resp);
  http_client_absorb(ctx->http, h);
  http_client_free(h);
}

static void *worker(void *vp) {
  wt_work *w = vp;
  for (;;) {
    pthread_mutex_lock(&w->mu);
    int i = w->next < WT_NFEEDS ? w->next++ : -1;
    pthread_mutex_unlock(&w->mu);
    if (i < 0) break;
    read_feed(w->ctx, &WT_FEEDS[i], &w->res[i]);
  }
  return NULL;
}

static void add_s(cJSON *o, const char *k, const char *v) {
  if (v && *v) cJSON_AddStringToObject(o, k, v);
}

static const char *vehicle_id(const gtfsrt_entity *e) {
  const gtfsrt_vehicle *v = e->vp;
  return v->has_vehicle && v->vehicle.id && *v->vehicle.id ? v->vehicle.id : e->id;
}

static int cmp_str(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* 1 when `vid` occurs more than once in the sorted array. */
static int is_dup(const char **sorted, size_t n, const char *vid) {
  const char **hit = bsearch(&vid, sorted, n, sizeof *sorted, cmp_str);
  if (!hit) return 0;
  return (hit > sorted && !strcmp(hit[-1], vid)) || (hit + 1 < sorted + n && !strcmp(hit[1], vid));
}

/* Identity: "<feed>:<vehicle id>". Measured 2026-12-09: 10,842 of 69,368
 * vehicle entities across the catalogue shared a vehicle id with another
 * entity in the SAME message (operators that publish one entity per trip
 * block, or reuse a fleet number across agencies in one feed), and collapsed
 * onto one row. Where a vehicle id repeats within the message the entity id —
 * unique per FeedMessage by the spec — keys the row instead ("e:" prefix). */
static int emit_vehicle(intel_sink *sink, const wt_feed *fd, const gtfsrt_entity *e,
                        time_t now, int dup) {
  const gtfsrt_vehicle *v = e->vp;
  const char *vid = vehicle_id(e);
  if (!vid || !*vid) return 0;
  char key[256];
  if (dup && e->id && *e->id) snprintf(key, sizeof key, "%s:e:%s", fd->id, e->id);
  else snprintf(key, sizeof key, "%s:%s", fd->id, vid);
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "feed_id", fd->id);
  cJSON_AddStringToObject(p, "provider", fd->provider);
  add_s(p, "country", fd->country);
  add_s(p, "region", fd->region);
  if (fd->mode) cJSON_AddStringToObject(p, "mode", fd->mode); else cJSON_AddNullToObject(p, "mode");
  add_s(p, "entity_id", e->id);
  add_s(p, "vehicle_id", v->has_vehicle ? v->vehicle.id : NULL);
  add_s(p, "vehicle_label", v->has_vehicle ? v->vehicle.label : NULL);
  add_s(p, "license_plate", v->has_vehicle ? v->vehicle.license_plate : NULL);
  if (v->has_trip) {
    add_s(p, "route_id", v->trip.route_id);
    add_s(p, "trip_id", v->trip.trip_id);
    add_s(p, "start_date", v->trip.start_date);
    add_s(p, "start_time", v->trip.start_time);
    if (v->trip.has_direction_id) cJSON_AddNumberToObject(p, "direction_id", v->trip.direction_id);
  }
  if (v->has_bearing) cJSON_AddNumberToObject(p, "bearing", v->bearing);
  if (v->has_speed) cJSON_AddNumberToObject(p, "speed_mps", v->speed);
  if (v->has_odometer) cJSON_AddNumberToObject(p, "odometer_m", v->odometer);
  add_s(p, "stop_id", v->stop_id);
  if (v->has_current_stop_sequence) cJSON_AddNumberToObject(p, "current_stop_sequence", v->current_stop_sequence);
  if (v->has_current_status) add_s(p, "current_status", gtfsrt_vehicle_status_name(v->current_status));
  if (v->has_congestion_level) add_s(p, "congestion_level", gtfsrt_congestion_name(v->congestion_level));
  if (v->has_occupancy_status) add_s(p, "occupancy_status", gtfsrt_occupancy_name(v->occupancy_status));
  if (v->has_occupancy_percentage) cJSON_AddNumberToObject(p, "occupancy_percentage", v->occupancy_percentage);
  char ts[40] = "";
  if (v->has_timestamp) {
    jo_epoch_iso((double)v->timestamp, ts, sizeof ts);
    cJSON_AddStringToObject(p, "position_time", ts);
    long age = (long)now - (long)v->timestamp;
    cJSON_AddNumberToObject(p, "position_age_s", age);
    cJSON_AddBoolToObject(p, "stale", age > WT_STALE_S);
  }
  add_s(p, "license", fd->license);
  cJSON_AddStringToObject(p, "feed_url", fd->url);
  /* the vehicle's own reported position, as the operator published it */
  cJSON_AddStringToObject(p, "geo_precision", "exact");
  cJSON_AddStringToObject(p, "geo_provenance", "gtfs-rt-vehicle-position");
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);

  char title[256];
  const char *lab = v->has_vehicle && v->vehicle.label && *v->vehicle.label ? v->vehicle.label : vid;
  const char *route = v->has_trip && v->trip.route_id ? v->trip.route_id : NULL;
  if (route) snprintf(title, sizeof title, "%s %s %s (route %s)", fd->provider, fd->mode ? fd->mode : "vehicle", lab, route);
  else snprintf(title, sizeof title, "%s %s %s", fd->provider, fd->mode ? fd->mode : "vehicle", lab);

  intel_item it = {0};
  it.remote_key = key;
  it.title = title;
  it.lang = "en";
  it.published_at = ts[0] ? ts : NULL;
  it.record_type = "transit-vehicle";
  it.sub_source_id = fd->id;
  it.has_geo = 1; it.lat = v->lat; it.lon = v->lon;
  it.properties_json = pj;
  it.tags_json = "[\"transit\",\"gtfs-rt\",\"vehicle\",\"live\"]";
  int r = sink->emit(sink, &it);
  free(pj);
  return r >= 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  wt_result *res = calloc(WT_NFEEDS, sizeof *res);
  if (!res) return -1;
  wt_work w = { .ctx = ctx, .res = res, .next = 0 };
  pthread_mutex_init(&w.mu, NULL);
  pthread_t th[WT_WORKERS];
  int spawned = 0;
  for (int i = 0; i < WT_WORKERS; i++)
    if (pthread_create(&th[i], NULL, worker, &w) == 0) spawned++;
  if (spawned == 0) worker(&w);
  for (int i = 0; i < spawned; i++) pthread_join(th[i], NULL);
  pthread_mutex_destroy(&w.mu);

  time_t now = time(NULL);
  int asked = 0, ok = 0, emitted = 0, nopos = 0, deleted = 0;
  cJSON *failed = cJSON_CreateArray(), *counts = cJSON_CreateObject();
  const char *missing_env[32]; int nmiss = 0;
  for (int i = 0; i < WT_NFEEDS; i++) {
    const wt_feed *fd = &WT_FEEDS[i];
    wt_result *r = &res[i];
    if (r->skipped) {
      int seen = 0;
      for (int k = 0; k < nmiss; k++) if (!strcmp(missing_env[k], fd->key_env)) seen = 1;
      if (!seen && nmiss < 31) missing_env[nmiss++] = fd->key_env;
      continue;
    }
    asked++;
    if (!r->ok) {
      cJSON *f = cJSON_CreateObject();
      cJSON_AddStringToObject(f, "feed_id", fd->id);
      cJSON_AddStringToObject(f, "provider", fd->provider);
      cJSON_AddStringToObject(f, "error", r->err[0] ? r->err : "unknown");
      cJSON_AddItemToArray(failed, f);
      continue;
    }
    ok++;
    int n = 0;
    const char **ids = calloc(r->f.nent ? r->f.nent : 1, sizeof *ids);
    size_t nid = 0;
    for (size_t k = 0; ids && k < r->f.nent; k++) {
      const gtfsrt_entity *e = &r->f.ent[k];
      if (!e->is_deleted && e->vp && e->vp->has_position && vehicle_id(e)) ids[nid++] = vehicle_id(e);
    }
    if (ids) qsort(ids, nid, sizeof *ids, cmp_str);
    for (size_t k = 0; k < r->f.nent; k++) {
      const gtfsrt_entity *e = &r->f.ent[k];
      if (e->is_deleted) { deleted++; continue; }   /* the feed withdrew it */
      if (!e->vp) continue;                         /* trip updates/alerts: not this layer */
      if (!e->vp->has_position) { nopos++; continue; }
      const char *vid = vehicle_id(e);
      n += emit_vehicle(sink, fd, e, now, ids && vid ? is_dup(ids, nid, vid) : 0);
    }
    free(ids);
    cJSON_AddNumberToObject(counts, fd->id, n);
    emitted += n;
    gtfsrt_free(&r->f);
  }
  free(res);

  if (nmiss > 0) {
    missing_env[nmiss] = NULL;
    jo_needs_credential(sink, WT_ID, "keyed GTFS-Realtime operators (WMATA, 511 SF Bay, "
      "TriMet, STM, TfNSW, Trafiklab, AT, Metlink, NTA, TransLink)",
      missing_env, NULL, "each operator issues a free key at its developer portal; "
      "set the variable and that operator's feed is read on the next run");
  }
  int nfailed = cJSON_GetArraySize(failed);
  if (nfailed > 0 || nopos > 0) {
    char reason[256];
    snprintf(reason, sizeof reason,
      "%d of %d GTFS-Realtime feeds asked could not be read (named in failed_feeds), "
      "and %d vehicle entities carried no position", nfailed, asked, nopos);
    cJSON *extra = cJSON_CreateObject();
    cJSON_AddItemToObject(extra, "failed_feeds", failed);
    cJSON_AddItemToObject(extra, "vehicles_per_feed", counts);
    cJSON_AddNumberToObject(extra, "vehicles_without_position", nopos);
    cJSON_AddNumberToObject(extra, "entities_deleted_by_feed", deleted);
    jo_truncation_notice_ex(sink, WT_ID, "feeds", emitted, -1, reason,
      "re-read the failed feed; a moved URL is fixed in _world_transit_feeds.inc", extra);
  } else {
    cJSON_Delete(failed);
    cJSON_Delete(counts);
  }
  fprintf(stderr, "[" WT_ID "] feeds asked %d ok %d failed %d keyed-unset %d; vehicles %d "
          "(no position %d)\n", asked, ok, nfailed, nmiss, emitted, nopos);
  return (asked > 0 && ok == 0) ? -1 : 0;
}

static const source_def world_transit_def = {
  .id = WT_ID, .collector = "transport",
  .name = "World Live Transit Vehicles (GTFS-Realtime)",
  .name_ja = "世界の公共交通 走行位置（GTFS-RT）",
  .category = "transport", .type = "api",
  .url = "https://mobilitydatabase.org/feeds",  /* the catalogue the tenant table was built from */
  .description = "Live vehicle positions from every keyless GTFS-Realtime feed in the OSIRIS "
    "catalogue (197 operators in 20+ countries, Mobility Database) plus keyed operators "
    "whose TRANSIT_*_KEY is set; one row per vehicle, stale positions flagged not dropped.",
  .layer = "transit-vehicles", .free_tier = 1,
  .update_interval_sec = 900, .run = run,
};
REGISTER_SOURCE(world_transit_def)
