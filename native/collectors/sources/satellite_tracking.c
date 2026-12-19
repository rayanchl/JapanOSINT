/* collectors/satellite/sources/satellite_tracking.c
 * Port of server/src/collectors/satelliteTracking.js. CelesTrak TLE groups
 * → SGP4 propagation (lib/sgp4) at "now" → geodetic; keep objects inside
 * JAPAN_BBOX. The SEED_ISS fallback + _meta envelope are dropped per RULE 8
 * (0 rows when CelesTrak is unreachable / nothing over Japan, same contract
 * as every other live port). Both propagator branches run: near-Earth SGP4
 * and, since 2026-12-13, deep-space SDP4 (GEO, QZSS, Himawari, GNSS, Molniya),
 * which were skipped until then. An element set that is read but not
 * positioned (damaged line, propagator refusal) and a group whose fetch failed
 * are counted and stated in-band in one collector-truncation-notice (rule 2);
 * every group failing is a failed run (-1), not an empty one (rule 1). */
#include "source.h"
#include "lib/feedlib.h"
#include "lib/sgp4.h"
#include "lib/jocore.h"
#include "lib/geojson.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>

static const struct { const char *group, *category; } GROUPS[] = {
  { "active", "active" }, { "debris", "debris" },
  { "cubesat", "cubesat" }, { "stations", "station" },
};
#define NGROUPS ((int)(sizeof GROUPS / sizeof GROUPS[0]))
/* JAPAN_BBOX = [W,S,E,N] */
#define BW 122.0
#define BS 24.0
#define BE 154.0
#define BN 46.0

static double round_to(double v, double q) { return round(v * q) / q; }

/* An element set older than this is flagged `tle_stale` (its position error
 * grows by kilometres a day for a low orbit). A stated age, not a filter: the
 * object is still emitted, with tle_epoch and tle_age_days beside it. */
#define SAT_TLE_STALE_DAYS 14.0

/* The propagator's refusal codes (SGP4_ERR_*) as counter slots. */
static const int REFUSALS[] = {
  SGP4_ERR_RECORD, SGP4_ERR_NONFINITE, SGP4_ERR_MEAN_ELTS, SGP4_ERR_MEAN_MOTION,
  SGP4_ERR_PERT_ELTS, SGP4_ERR_SEMILATUS, SGP4_ERR_DECAYED,
};
#define NREFUSALS ((int)(sizeof REFUSALS / sizeof REFUSALS[0]))
static int refusal_slot(int code) {
  for (int k = 0; k < NREFUSALS; k++) if (REFUSALS[k] == code) return k;
  return NREFUSALS;              /* a code this table does not know: its own slot */
}

/* trim a line in place (JS .trim()) */
static char *trim(char *s) {
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
  size_t L = strlen(s);
  while (L && (s[L-1]==' '||s[L-1]=='\t'||s[L-1]=='\r'||s[L-1]=='\n')) s[--L]=0;
  return s;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  /* jd(now): Unix epoch = JD 2440587.5 (UT1≈UTC ok for gstime/tsince). */
  struct timeval tv; gettimeofday(&tv, NULL);
  double jd_now = 2440587.5 + (tv.tv_sec + tv.tv_usec / 1e6) / 86400.0;
  double gmst = sgp4_gstime(jd_now);

  cJSON *features = cJSON_CreateArray();
  /* What was read and not positioned, by reason, and which groups never came
   * back: rule 2 says that is data, not a log line. */
  long n_read = 0, n_positioned = 0, n_malformed = 0, n_checksum = 0;
  long n_refused[NREFUSALS + 1] = {0};
  int n_groups_ok = 0;
  cJSON *groups_failed = cJSON_CreateArray();

  for (int gi = 0; gi < NGROUPS; gi++) {
    char url[160];
    snprintf(url, sizeof url,
      "https://celestrak.org/NORAD/elements/gp.php?GROUP=%s&FORMAT=tle",
      GROUPS[gi].group);
    char *body = feed_get_text(ctx->http, url, 15000);
    if (!body) {
      cJSON_AddItemToArray(groups_failed, cJSON_CreateString(GROUPS[gi].group));
      continue;
    }
    long group_triples = 0;        /* well-formed "1 "/"2 " pairs in this body */

    /* parseTleBlock: trimmed non-empty lines, name/l1/l2 triples. */
    char **ln = NULL; int nl = 0, cap = 0;
    char *save = NULL;            /* strtok_r: concurrent workers, see jsonlist.c */
    for (char *p = strtok_r(body, "\n", &save); p;
         p = strtok_r(NULL, "\n", &save)) {
      char *t = trim(p);
      if (!*t) continue;
      if (nl == cap) {
        int nc = cap ? cap * 2 : 256;
        char **nln = realloc(ln, (size_t)nc * sizeof *nln);
        if (!nln) break;              /* out of memory: the lines read so far */
        ln = nln; cap = nc;
      }
      ln[nl++] = t;
    }
    for (int i = 0; i + 2 < nl; i += 3) {
      const char *name = ln[i], *l1 = ln[i+1], *l2 = ln[i+2];
      n_read++;
      if (strncmp(l1, "1 ", 2) || strncmp(l2, "2 ", 2)) { n_malformed++; continue; }
      group_triples++;
      /* The strncmp above proves only that l1 starts "1 " — two bytes. The
       * NORAD field is l1[2..6], so memcpy(nb, l1+2, 5) read up to five bytes
       * past the end of a truncated line and strtol'd whatever followed it in
       * the response buffer into a satellite id. A real TLE line 1 is 69
       * columns; require at least the NORAD field before reading it. */
      if (strlen(l1) < 7 || strlen(l2) < 7) { n_malformed++; continue; }
      char nb[8] = {0};
      memcpy(nb, l1 + 2, 5);
      long norad = strtol(nb, NULL, 10);
      if (norad <= 0) { n_malformed++; continue; }
      /* A line whose checksum fails was damaged in transit: its fields are not
       * the publisher's, so it is not propagated, and it is counted. */
      if (!sgp4_tle_checksum_ok(l1) || !sgp4_tle_checksum_ok(l2)) { n_checksum++; continue; }

      sgp4_rec r;
      if (sgp4_twoline(l1, l2, &r) != 0) { n_refused[refusal_slot(SGP4_ERR_RECORD)]++; continue; }
      double tsince = (jd_now - r.jdsatepoch) * 1440.0;
      double age_days = jd_now - r.jdsatepoch;
      double pos[3], vel[3];
      int prc = sgp4_propagate(&r, tsince, pos, vel);
      if (prc != SGP4_OK) { n_refused[refusal_slot(prc)]++; continue; }
      n_positioned++;
      double lon, lat, alt;
      sgp4_geodetic(pos, gmst, &lon, &lat, &alt);
      if (!(lon >= BW && lon <= BE && lat >= BS && lat <= BN)) continue;

      double vmag = sqrt(vel[0]*vel[0] + vel[1]*vel[1] + vel[2]*vel[2]);
      double inc_deg = r.inclo * 180.0 / 3.14159265358979323846;

      cJSON *f = gj_point_feature(lon, lat);

      cJSON *p = cJSON_CreateObject();              /* EXACT JS key order */
      char idb[24]; snprintf(idb, sizeof idb, "SAT_%ld", norad);
      cJSON_AddStringToObject(p, "id", idb);
      cJSON_AddNumberToObject(p, "norad_id", (double)norad);
      cJSON_AddStringToObject(p, "name", name);
      cJSON_AddItemToObject(p, "country", cJSON_CreateNull());
      cJSON_AddStringToObject(p, "category", GROUPS[gi].category);
      cJSON_AddNumberToObject(p, "altitude_km", round_to(alt, 10.0));
      cJSON_AddNumberToObject(p, "velocity_kms", round_to(vmag, 1000.0));
      cJSON_AddNumberToObject(p, "inclination_deg", round_to(inc_deg, 100.0));
      cJSON_AddItemToObject(p, "next_pass_utc", cJSON_CreateNull());
      {
        char ep[32] = "";
        time_t et = (time_t)llround((r.jdsatepoch - 2440587.5) * 86400.0);
        struct tm etm;
        if (gmtime_r(&et, &etm)) strftime(ep, sizeof ep, "%Y-%m-%dT%H:%M:%SZ", &etm);
        if (ep[0]) cJSON_AddStringToObject(p, "tle_epoch", ep);
        cJSON_AddNumberToObject(p, "tle_age_days", round_to(age_days, 100.0));
        cJSON_AddBoolToObject(p, "tle_stale", age_days > SAT_TLE_STALE_DAYS);
        cJSON_AddNumberToObject(p, "tle_stale_after_days", SAT_TLE_STALE_DAYS);
      }
      cJSON_AddStringToObject(p, "tle_line1", l1);
      cJSON_AddStringToObject(p, "tle_line2", l2);
      cJSON_AddStringToObject(p, "source", "celestrak");
      cJSON_AddItemToObject(f, "properties", p);
      cJSON_AddItemToArray(features, f);
    }
    free(ln);
    free(body);
    /* A 200 whose body holds no element set at all (an error page, a rate-
     * limit notice, CelesTrak's "No GP data found" text) is a failed group,
     * not an empty sky. */
    if (group_triples == 0)
      cJSON_AddItemToArray(groups_failed, cJSON_CreateString(GROUPS[gi].group));
    else
      n_groups_ok++;
  }

  if (n_groups_ok == 0) {        /* nothing came back: a failed fetch, not an empty sky */
    cJSON_Delete(features);
    cJSON_Delete(groups_failed);
    fprintf(stderr, "[satellite-tracking] every CelesTrak group fetch failed\n");
    return -1;
  }

  int n = geojson_emit_features(sink, "satellite-tracking", features);
  cJSON_Delete(features);

  long n_not_positioned = n_malformed + n_checksum;
  for (int k = 0; k <= NREFUSALS; k++) n_not_positioned += n_refused[k];
  int n_failed_groups = cJSON_GetArraySize(groups_failed);
  if (n_not_positioned > 0 || n_failed_groups > 0) {
    long used = n > 0 ? n : 0;
    cJSON *x = cJSON_CreateObject();
    cJSON_AddNumberToObject(x, "objects_read", (double)n_read);
    cJSON_AddNumberToObject(x, "objects_positioned", (double)n_positioned);
    cJSON_AddNumberToObject(x, "objects_positioned_outside_japan_bbox",
                            (double)(n_positioned - used));
    cJSON_AddNumberToObject(x, "objects_not_positioned", (double)n_not_positioned);
    cJSON *why = cJSON_CreateObject();
    if (n_malformed) cJSON_AddNumberToObject(why, "not a TLE triple", (double)n_malformed);
    if (n_checksum)  cJSON_AddNumberToObject(why, "line checksum failed", (double)n_checksum);
    for (int k = 0; k < NREFUSALS; k++)
      if (n_refused[k])
        cJSON_AddNumberToObject(why, sgp4_strerror(REFUSALS[k]), (double)n_refused[k]);
    if (n_refused[NREFUSALS])
      cJSON_AddNumberToObject(why, sgp4_strerror(99), (double)n_refused[NREFUSALS]);
    cJSON_AddItemToObject(x, "not_positioned_by_reason", why);
    cJSON_AddItemToObject(x, "groups_failed", groups_failed);
    groups_failed = NULL;        /* now owned by x */
    char reason[200];
    snprintf(reason, sizeof reason,
             "%ld of %ld element sets read were not positioned; "
             "%d of %d CelesTrak groups failed to fetch or held no element set",
             n_not_positioned, n_read, n_failed_groups, NGROUPS);
    jo_truncation_notice_ex(sink, "satellite-tracking", NULL, used, n_read, reason,
                            "a propagator refusal is the element set's own (decayed, "
                            "drag over a stale epoch); a failed group is fetched "
                            "again on the next run", x);
  }
  cJSON_Delete(groups_failed);
  fprintf(stderr, "[satellite-tracking] emitted %d (read %ld, positioned %ld, "
          "not positioned %ld, groups failed %d)\n",
          n, n_read, n_positioned, n_not_positioned, n_failed_groups);
  return n >= 0 ? 0 : -1;
}

static const source_def satellite_tracking_def = {
  .id = "satellite-tracking", .collector = "satellite",
  .name = "Live Satellite Positions", .name_ja = "人工衛星リアルタイム位置",
   .update_interval_sec = 60, .run = run };
REGISTER_SOURCE(satellite_tracking_def)
