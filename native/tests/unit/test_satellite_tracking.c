/* tests/unit/test_satellite_tracking.c — what satellite-tracking does with an
 * element set it reads.
 *
 * Until 2026-12-13 a deep-space element set (period >= 225 min: GEO, QZSS,
 * Himawari, GNSS) was skipped with `|| r.deep) continue;`, and so was every
 * propagator refusal and every group whose fetch failed: nothing in the data
 * said so, and four failed fetches looked like an empty sky (rc 0, 0 records).
 * lib/sgp4.c now runs SDP4 (tests/unit/test_sgp4.c holds its reference
 * vectors); this test pins the collector side:
 *   1. a deep-space set is positioned, not skipped;
 *   2. a damaged line (checksum) and a propagator refusal are counted, by
 *      reason, in ONE collector-truncation-notice, with the failed group named;
 *   3. read = positioned + not positioned (nothing vanishes uncounted);
 *   4. every group failing is a failed run (-1), not an honest empty.
 * The positions depend on the wall clock (the collector propagates to "now"),
 * so no coordinate is asserted here; the counts do not depend on it.
 *
 * Offline: feed_get_text is replaced before the collector is included. */
#define feed_get_text fake_feed_get_text
#include "../../collectors/sources/satellite_tracking.c"
#undef feed_get_text

#include <stdio.h>
#include <string.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

/* Element sets verbatim from Vallado's SGP4-VER.TLE (AIAA 2006-6753). 28626 is
 * a GEO (deep space, 24 h resonance). 33334 (mean motion 1e-5 rev/day) is
 * the reference's own error-3 case; its line 1 checksum digit in that file is
 * 9 where the modulo-10 sum of the line is 6 (it is a constructed test case),
 * so the 6 is put in here: otherwise it would be counted as a damaged line,
 * never reach the propagator, and this test could not see a refusal. The
 * third set is 28626 with one digit of line 2 changed, so its checksum fails. */
static const char *ACTIVE =
  "GEO 28626\n"
  "1 28626U 05008A   06176.46683397 -.00000205  00000-0  10000-3 0  2190\n"
  "2 28626   0.0019 286.9433 0000335  13.7918  55.6504  1.00270176  4891\n"
  "REFUSED 33334\n"
  "1 33334U 78066F   06174.85818871  .00000620  00000-0  10000-3 0  6806\n"
  "2 33334  68.4714 236.1303 5602877 123.7484 302.5767  0.00001000 67521\n"
  "DAMAGED\n"
  "1 28626U 05008A   06176.46683397 -.00000205  00000-0  10000-3 0  2190\n"
  "2 28626   0.0019 286.9433 0000335  13.7918  55.6504  1.00270177  4891\n";

static int g_all_fail = 0;
char *fake_feed_get_text(http_client *http, const char *url, int timeout_ms) {
  (void)http; (void)timeout_ms;
  if (g_all_fail) return NULL;
  if (strstr(url, "GROUP=active&")) return strdup(ACTIVE);
  if (strstr(url, "GROUP=debris&")) return NULL;            /* a failed fetch */
  /* A 200 that holds no element set is a failed group too (satellite_tracking.c
   * since 2026-12-13): CelesTrak's own refusal text, and an empty body. */
  if (strstr(url, "GROUP=cubesat&")) return strdup("No GP data found\n");
  return strdup("");                                        /* stations */
}

typedef struct { int n, notices; char notice[4096]; } cap;
static int cap_emit(intel_sink *s, const intel_item *it) {
  cap *c = s->ctx;
  c->n++;
  if (it->record_type && !strcmp(it->record_type, "collector-truncation-notice")) {
    c->notices++;
    snprintf(c->notice, sizeof c->notice, "%s", it->properties_json ? it->properties_json : "");
  }
  return 1;
}

static double num(cJSON *o, const char *k) {
  cJSON *v = cJSON_GetObjectItem(o, k);
  return cJSON_IsNumber(v) ? v->valuedouble : -1;
}

int main(void) {
  source_ctx ctx; memset(&ctx, 0, sizeof ctx);

  printf("-- one group with a deep-space set, a refusal and a damaged line; one failed group\n");
  {
    cap c; memset(&c, 0, sizeof c);
    intel_sink s = { .ctx = &c, .emit = cap_emit };
    int rc = run(&ctx, &s);
    ok(rc == 0, "a run with some groups fetched returns 0");
    ok(c.notices == 1, "exactly one collector-truncation-notice");
    cJSON *p = cJSON_Parse(c.notice);
    ok(p != NULL, "the notice's properties parse");
    double read = num(p, "objects_read"), pos = num(p, "objects_positioned");
    double notp = num(p, "objects_not_positioned");
    ok(read == 3, "three element sets read");
    ok(pos >= 1, "the deep-space (GEO) set is positioned, not skipped");
    ok(pos + notp == read, "read = positioned + not positioned: nothing vanishes uncounted");
    cJSON *why = cJSON_GetObjectItem(p, "not_positioned_by_reason");
    ok(num(why, "line checksum failed") == 1, "the damaged line is counted under its own reason");
    { /* Which refusal depends on how far "now" is from its 2006 epoch, so
       * any of the propagator's own reasons will do; a checksum or a
       * malformed count would not. */
      int refusals = 0;
      for (int k = 0; k < NREFUSALS; k++)
        if (num(why, sgp4_strerror(REFUSALS[k])) == 1) refusals++;
      ok(refusals == 1, "33334 is counted under one of the propagator's own reasons");
    }
    cJSON *gf = cJSON_GetObjectItem(p, "groups_failed");
    {
      int deb = 0, cub = 0, sta = 0, act = 0, n = cJSON_GetArraySize(gf);
      for (int i = 0; i < n; i++) {
        const char *g = cJSON_GetArrayItem(gf, i)->valuestring;
        if (!g) continue;
        deb += !strcmp(g, "debris"); cub += !strcmp(g, "cubesat");
        sta += !strcmp(g, "stations"); act += !strcmp(g, "active");
      }
      ok(n == 3 && deb == 1, "the group whose fetch failed is named in the data");
      ok(cub == 1 && sta == 1,
         "a 200 with no element set (refusal text, empty body) is a failed group, named");
      ok(act == 0, "the group that returned element sets is not named");
    }
    ok(num(p, "records_used") + num(p, "objects_positioned_outside_japan_bbox") == pos,
       "every positioned object is either emitted or counted outside the bbox");
    cJSON_Delete(p);
  }

  printf("-- every group fails\n");
  {
    cap c; memset(&c, 0, sizeof c);
    intel_sink s = { .ctx = &c, .emit = cap_emit };
    g_all_fail = 1;
    int rc = run(&ctx, &s);
    g_all_fail = 0;
    ok(rc == -1, "a run where nothing was fetched is a failure (-1), not an empty sky");
    ok(c.n == 0, "and it emits nothing");
  }

  if (g_fail) { printf("%d FAILED\n", g_fail); return 1; }
  printf("all passed\n");
  return 0;
}
