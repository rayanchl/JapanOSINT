/* openSenseMap: every citizen-sensor box in the world, with its sensors.
 * Endpoint: https://api.opensensemap.org/boxes?bbox=…&limit=20&full=true (keyless)
 *
 * WHY A QUADTREE. /boxes answers at most 20 boxes (limit=21 -> HTTP 422), and
 * ignores offset, page, skip and cursor; every filter keeps the cap (measured
 * 2026-12-19). The only way to read the whole registry is by rectangle: a
 * rectangle that answers fewer than 20 boxes has been read in full, and one
 * that answers 20 is quartered and its quarters read instead. Measured the
 * same day over the whole world: 3,401 requests, 2,562 leaves (1,957 of them
 * non-empty), 14,624 distinct boxes, maximum depth 10.
 *
 * GEOMETRY (the same as the measurement, so the cost above holds):
 *   - a coarse grid of 9 x 5 cells, 40 deg x 36 deg, from (-180,-90);
 *   - a cell is quartered at PERT = 0.5000123 of its width and height, not at
 *     its middle: 20+ boxes sit exactly on (0,0) and other round coordinates,
 *     and an exact half would put such a stack on a line at every level;
 *   - bbox edges are EXCLUSIVE upstream (a box on an edge is in no answer), so
 *     every requested rectangle is widened by 1e-6 deg on each side and
 *     neighbours overlap: a box on a shared line is read by both, and the run
 *     emits it once (seen set by box id).
 *   - a cell narrower than 2 x 0.025 deg that still answers 20 cannot be
 *     split usefully (the boxes share a point). Its 20 are emitted and a
 *     collector-truncation-notice for that rectangle says the rest were not
 *     read (73 such rectangles on 2026-12-19). Rule 2: in-band, never a log.
 *
 * A CYCLE OVER SEVERAL RUNS. The scheduler cancels a run after at most
 * JO_SCHED_CANCEL_MAX_SEC (900 s), and a world pass is about 3,400 requests.
 * So each run walks for at most RUN_SEC and stores the walk's stack in the
 * resume token (source_ctx.resume_out); the next run continues it. Measured
 * 2026-12-22: with full=true the API answers one request in about 2 s, so a
 * run reads ~300 rectangles (the first: 308 requests, 818 boxes) and a pass
 * takes ~11 runs. The row declares an hourly interval; under the default
 * cadence policy's daily floor (core/cadence.c) it runs daily, and a pass
 * then takes ~11 days. When a pass ends the token records when it began, and
 * runs inside REST_SEC of that make no request at all, so however often the
 * row runs, the API is never read more than once a week.
 *
 * Token: "osm1 run <cycle-start epoch> <path> <path> …" (the stack, bottom
 * first) or "osm1 done <cycle-start epoch>". A path is the coarse cell
 * (0..44) then one quarter digit per level: "12" is cell 12, "12.302" is cell
 * 12, quarter 3, then 0, then 2. A token this file does not recognise starts
 * a new pass (source.h: treat an unknown token as absent).
 *
 * Records: one per box, `remote_key` its id, the coordinate its
 * currentLocation, the whole box as fetched (with every sensor and its last
 * measurement) under `box`. Licence: openSenseMap data is PDDL 1.0 / CC-BY
 * per box, as each box declares; keyless. */
#include "lib/jocore.h"
#include "source.h"
#include "lib/feedlib.h"
#include "lib/seenset.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SRC "opensensemap-boxes-world"
#define OSM_BASE "https://api.opensensemap.org/boxes"
#define OSM_CAP 20                  /* the upstream's ceiling per answer */
#define OSM_EPS 1e-6
#define OSM_PERT 0.5000123
#define OSM_MIN_W 0.025
#define OSM_NX 9
#define OSM_NY 5
#define OSM_PACE_MS 1200            /* one request per 1.2 s */
#define OSM_RUN_SEC 600             /* under the 900 s cancel window */
#define OSM_REST_SEC (7L * 86400L)  /* one world pass a week */
#define OSM_PATH_MAX 24             /* "44." + 10 levels, with room */

typedef struct { double x0, y0, x1, y1; } osm_tile;

/* The rectangle a path names; 0 when the path is not one of ours. */
static int osm_tile_of(const char *path, osm_tile *t) {
  char *end;
  long k = strtol(path, &end, 10);
  if (end == path || k < 0 || k >= OSM_NX * OSM_NY) return 0;
  double x0 = -180.0 + 40.0 * (double)(k % OSM_NX);
  double y0 = -90.0 + 36.0 * (double)(k / OSM_NX);
  double x1 = x0 + 40.0, y1 = y0 + 36.0;
  if (*end == '.') end++;
  else if (*end) return 0;
  for (const char *q = end; *q; q++) {
    double mx = x0 + (x1 - x0) * OSM_PERT, my = y0 + (y1 - y0) * OSM_PERT;
    switch (*q) {
      case '0': x0 = mx; y0 = my; break;            /* north-east */
      case '1': x1 = mx; y0 = my; break;            /* north-west */
      case '2': x0 = mx; y1 = my; break;            /* south-east */
      case '3': x1 = mx; y1 = my; break;            /* south-west */
      default: return 0;
    }
  }
  t->x0 = x0; t->y0 = y0; t->x1 = x1; t->y1 = y1;
  return 1;
}

static void osm_bbox(const osm_tile *t, char *out, size_t cap) {
  snprintf(out, cap, "%.7f,%.7f,%.7f,%.7f", t->x0 - OSM_EPS, t->y0 - OSM_EPS,
           t->x1 + OSM_EPS, t->y1 + OSM_EPS);
}

/* The walk's stack of paths still to read. */
typedef struct { char (*p)[OSM_PATH_MAX]; int n, cap; } osm_stack;

static int osm_push(osm_stack *s, const char *path) {
  if (strlen(path) >= OSM_PATH_MAX) return -1;
  if (s->n == s->cap) {
    int nc = s->cap ? s->cap * 2 : 64;
    void *np = realloc(s->p, (size_t)nc * sizeof *s->p);
    if (!np) return -1;
    s->p = np; s->cap = nc;
  }
  snprintf(s->p[s->n++], OSM_PATH_MAX, "%s", path);
  return 0;
}

/* A new pass: the 45 coarse cells, pushed so the first popped is cell 0. */
static int osm_seed(osm_stack *s) {
  for (int k = OSM_NX * OSM_NY - 1; k >= 0; k--) {
    char p[8];
    snprintf(p, sizeof p, "%d", k);
    if (osm_push(s, p) < 0) return -1;
  }
  return 0;
}

/* Parse "osm1 run <t> paths…" / "osm1 done <t>". Returns 1 run, 2 done, 0 not
 * ours (the stack is then left empty). */
static int osm_parse_token(const char *tok, osm_stack *s, long long *cycle) {
  if (!tok || strncmp(tok, "osm1 ", 5)) return 0;
  const char *p = tok + 5;
  int done = !strncmp(p, "done ", 5);
  if (!done && strncmp(p, "run ", 4)) return 0;
  p += done ? 5 : 4;
  char *end;
  long long t = strtoll(p, &end, 10);
  if (end == p || t <= 0) return 0;
  *cycle = t;
  if (done) return 2;
  p = end;
  while (*p) {
    while (*p == ' ') p++;
    if (!*p) break;
    char path[OSM_PATH_MAX];
    size_t l = strcspn(p, " ");
    if (l == 0 || l >= sizeof path) { s->n = 0; return 0; }
    memcpy(path, p, l); path[l] = 0;
    osm_tile t;
    if (!osm_tile_of(path, &t) || osm_push(s, path) < 0) { s->n = 0; return 0; }
    p += l;
  }
  return 1;
}

static void osm_save(const source_ctx *ctx, const osm_stack *s, long long cycle) {
  if (!ctx->resume_out) return;
  size_t cap = 32 + (size_t)s->n * OSM_PATH_MAX, o = 0;
  char *buf = malloc(cap);
  if (!buf) return;
  if (s->n == 0) {
    snprintf(buf, cap, "osm1 done %lld", cycle);
  } else {
    o = (size_t)snprintf(buf, cap, "osm1 run %lld", cycle);
    for (int i = 0; i < s->n && o < cap; i++)
      o += (size_t)snprintf(buf + o, cap - o, " %s", s->p[i]);
  }
  ctx->resume_out(ctx, buf);
  free(buf);
}

static int osm_cancelled(const source_ctx *ctx) {
  return ctx->cancel && __atomic_load_n(ctx->cancel, __ATOMIC_ACQUIRE);
}

/* Sleep `ms`, waking early when the run is cancelled. */
static void osm_pause(const source_ctx *ctx, long ms) {
  while (ms > 0 && !osm_cancelled(ctx)) {
    long step = ms > 200 ? 200 : ms;
    struct timespec ts = { 0, step * 1000000L };
    nanosleep(&ts, NULL);
    ms -= step;
  }
}

static void osm_notice(intel_sink *sink, const char *key, const char *title,
                       cJSON *props) {
  char *pj = cJSON_PrintUnformatted(props);
  intel_item it = {0};
  it.remote_key      = key;
  it.title           = title;
  it.lang            = "en";
  it.link            = "https://opensensemap.org/";
  it.record_type     = "collector-truncation-notice";
  it.properties_json = pj ? pj : "{}";
  it.tags_json       = "[\"opensensemap\",\"truncation-notice\"]";
  sink->emit(sink, &it);
  free(pj);
}

/* Emit the boxes of one answer not yet emitted this run. Returns how many. */
static int osm_emit_boxes(cJSON *arr, const char *bbox, seen_set *seen,
                          intel_sink *sink) {
  int n = 0;
  cJSON *b;
  cJSON_ArrayForEach(b, arr) {
    const char *id = jo_sv(b, "_id");
    if (!id) id = jo_sv(b, "id");
    if (!id || !seen_add(seen, id)) continue;   /* overlap of neighbour tiles */
    const char *name = jo_sv(b, "name");
    cJSON *loc = cJSON_GetObjectItem(b, "currentLocation");
    cJSON *co = loc ? cJSON_GetObjectItem(loc, "coordinates") : NULL;
    cJSON *lo = cJSON_GetArrayItem(co, 0), *la = cJSON_GetArrayItem(co, 1);
    int geo = cJSON_IsNumber(lo) && cJSON_IsNumber(la) &&
              la->valuedouble >= -90 && la->valuedouble <= 90 &&
              lo->valuedouble >= -180 && lo->valuedouble <= 180;
    cJSON *sens = cJSON_GetObjectItem(b, "sensors");

    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "box_id", id);
    if (name) cJSON_AddStringToObject(p, "name", name);
    const char *v;
    if ((v = jo_sv(b, "exposure"))) cJSON_AddStringToObject(p, "exposure", v);
    if ((v = jo_sv(b, "model"))) cJSON_AddStringToObject(p, "model", v);
    cJSON_AddNumberToObject(p, "sensor_count", cJSON_GetArraySize(sens));
    cJSON_AddStringToObject(p, "tile_bbox", bbox);
    cJSON_AddItemToObject(p, "box", cJSON_Duplicate(b, 1));
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);

    char title[256], link[160];
    snprintf(title, sizeof title, "openSenseMap box %.200s", name ? name : id);
    snprintf(link, sizeof link, "https://opensensemap.org/explore/%.100s", id);
    intel_item it = {0};
    it.remote_key      = id;
    it.title           = title;
    it.summary         = title;
    it.published_at    = jo_sv(b, "updatedAt");
    it.lang            = "en";
    it.link            = link;
    it.record_type     = "environment-record";
    it.has_geo         = geo;
    if (geo) { it.lat = la->valuedouble; it.lon = lo->valuedouble; }
    it.properties_json = pj ? pj : "{}";
    it.tags_json       = "[\"environment\",\"opensensemap\",\"citizen-science\",\"sensors\"]";
    if (sink->emit(sink, &it) >= 0) n++;
    free(pj);
  }
  return n;
}

/* One rectangle: GET with one retry. Returns the array or NULL; *st the
 * status the last attempt met. */
static cJSON *osm_fetch(const source_ctx *ctx, const char *bbox, long *st) {
  char url[256];
  snprintf(url, sizeof url, OSM_BASE "?bbox=%s&limit=%d&full=true", bbox, OSM_CAP);
  for (int attempt = 0; attempt < 2; attempt++) {
    if (attempt) osm_pause(ctx, 5000);
    if (osm_cancelled(ctx)) break;
    feed_last_json_status_reset();
    cJSON *d = feed_get_json(ctx->http, url, 60000);
    *st = feed_last_json_status();
    if (d && cJSON_IsArray(d)) return d;
    if (d) { cJSON_Delete(d); *st = FEED_ST_UNPARSED; }
    if (*st >= 400 && *st < 500 && *st != 429) break;   /* not worth a retry */
  }
  return NULL;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  osm_stack s = {0};
  long long cycle = 0;
  time_t now = time(NULL);
  int kind = osm_parse_token(ctx->resume_in, &s, &cycle);
  if (kind == 2 && (long long)now - cycle < OSM_REST_SEC) {
    fprintf(stderr, "[" SRC "] the world pass that began at %lld is complete; "
            "the next begins %lld s from now (no request made)\n",
            cycle, cycle + OSM_REST_SEC - (long long)now);
    free(s.p);
    return 0;
  }
  if (kind != 1) {
    s.n = 0;
    cycle = (long long)now;
    if (osm_seed(&s) < 0) { free(s.p); return -1; }
  }

  seen_set seen = {0};
  int boxes = 0, reqs = 0, leaves = 0, truncated = 0, failed = 0;
  long fail_st = 0;
  char fail_bbox[96] = "";
  time_t t0 = time(NULL);
  while (s.n > 0) {
    if (osm_cancelled(ctx) || time(NULL) - t0 >= OSM_RUN_SEC) break;
    char path[OSM_PATH_MAX];
    snprintf(path, sizeof path, "%s", s.p[s.n - 1]);
    osm_tile t;
    if (!osm_tile_of(path, &t)) { s.n--; continue; }   /* cannot happen: parsed */
    char bbox[96];
    osm_bbox(&t, bbox, sizeof bbox);
    if (reqs) osm_pause(ctx, OSM_PACE_MS);
    long st = 0;
    cJSON *d = osm_fetch(ctx, bbox, &st);
    reqs++;
    if (!d) {
      /* The rectangle stays on the stack: the next run asks it again. */
      failed = 1; fail_st = st;
      snprintf(fail_bbox, sizeof fail_bbox, "%s", bbox);
      break;
    }
    s.n--;
    int n = cJSON_GetArraySize(d);
    if (n < OSM_CAP) {
      boxes += osm_emit_boxes(d, bbox, &seen, sink);
      leaves++;
    } else if ((t.x1 - t.x0) < OSM_MIN_W * 2) {
      boxes += osm_emit_boxes(d, bbox, &seen, sink);
      leaves++; truncated++;
      cJSON *p = cJSON_CreateObject();
      cJSON_AddStringToObject(p, "bbox", bbox);
      cJSON_AddNumberToObject(p, "boxes_read", n);
      cJSON_AddStringToObject(p, "reason",
        "openSenseMap answers at most 20 boxes per request and has no paging; "
        "this rectangle still answered 20 at the smallest size the walk splits "
        "to (0.025 deg), because its boxes share one coordinate. Those 20 were "
        "emitted; any further boxes at that point were not read.");
      cJSON_AddStringToObject(p, "remedy",
        "none upstream: the API offers no offset, page or cursor (measured "
        "2026-12-19). A box at that point can still be found by its id.");
      char key[160], title[200];
      snprintf(key, sizeof key, SRC "|stack:%s", bbox);
      snprintf(title, sizeof title,
               "openSenseMap: 20 of an unknown number of boxes read at %s", bbox);
      osm_notice(sink, key, title, p);
      cJSON_Delete(p);
    } else {
      /* Quartered: pushed so the south-west quarter is read first. */
      for (int q = 0; q < 4; q++) {
        char cp[OSM_PATH_MAX];
        snprintf(cp, sizeof cp, "%.20s%s%d", path, strchr(path, '.') ? "" : ".", q);
        if (osm_push(&s, cp) < 0) { failed = 1; break; }
      }
    }
    cJSON_Delete(d);
    if (failed) break;
  }
  seen_free(&seen);

  int pending = s.n;
  osm_save(ctx, &s, cycle);

  /* Where the pass stands, in-band (rule 2): one record, replaced each run. */
  {
    char tm[32] = "";
    struct tm g;
    time_t ct = (time_t)cycle;
    if (gmtime_r(&ct, &g)) strftime(tm, sizeof tm, "%Y-%m-%dT%H:%M:%SZ", &g);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "pass_started", tm);
    cJSON_AddNumberToObject(p, "requests_this_run", reqs);
    cJSON_AddNumberToObject(p, "boxes_this_run", boxes);
    cJSON_AddNumberToObject(p, "leaves_this_run", leaves);
    cJSON_AddNumberToObject(p, "rectangles_pending", pending);
    if (failed && *fail_bbox) {
      char why[96];
      feed_status_describe(fail_st, why, sizeof why);
      cJSON_AddStringToObject(p, "failed_bbox", fail_bbox);
      cJSON_AddStringToObject(p, "failed_with", why);
    }
    cJSON_AddStringToObject(p, "reason", pending
      ? "this run read part of the world pass; the rectangles still pending are "
        "read by the next runs, which continue where this one stopped"
      : "this run completed the world pass; the next pass begins a week after "
        "this one began");
    char title[200];
    snprintf(title, sizeof title,
             "openSenseMap world pass: %d boxes this run, %d rectangles pending",
             boxes, pending);
    osm_notice(sink, SRC "|pass", title, p);
    cJSON_Delete(p);
  }
  free(s.p);
  fprintf(stderr, "[" SRC "] requests=%d boxes=%d leaves=%d truncated=%d "
          "pending=%d%s\n", reqs, boxes, leaves, truncated, pending,
          failed ? " (stopped on a failed request; it is retried next run)" : "");
  /* A failure before anything was read is a failed fetch, never an empty
   * source (rule 1). */
  return (failed && boxes == 0 && leaves == 0) ? -1 : 0;
}

static const source_def eni_opensensemap_world_def = {
  .id = SRC, .collector = "environment",
  .name = "openSenseMap citizen-sensor boxes, whole world, with their sensors",
  .update_interval_sec = 3600, .run = run,
  .category = "environment", .type = "api",
  .url = OSM_BASE "?bbox=-180,-90,180,90&limit=20&full=true",
  .description = "Every openSenseMap box in the world (about 14,600, measured "
    "2026-12-19), read by a quadtree of rectangles because the API answers at "
    "most 20 boxes and has no paging; each box with its coordinates and every "
    "sensor's last measurement. A world pass is ~3,400 requests spread over "
    "~11 runs that each continue where the last stopped; a new pass begins "
    "no sooner than a week after the previous one began.",
  .license = "openSenseMap data: PDDL 1.0 or CC-BY 4.0 per box. Keyless.",
  .free_tier = 1,
};
REGISTER_SOURCE(eni_opensensemap_world_def)
