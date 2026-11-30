/* test_unified.c — lib/unified.c, the fusion of already-registered upstreams.
 *
 *   - unified_norm_name: lower-case, station words and separators stripped,
 *     NULL and bounded buffers safe;
 *   - a missing upstream and an upstream whose run() fails contribute nothing
 *     and do not stop the others (Promise.allSettled), a failing upstream's
 *     partial emissions are NOT merged;
 *   - `kind` is tagged only where the feature has none;
 *   - dedupe: the first key function that applies wins the slot, later
 *     duplicates fill only NULL/missing properties of the kept feature (never
 *     overwrite), `sources` lists each distinct source once, id-less features
 *     fall back to a rounded-coordinate + normalized-name key at the requested
 *     precision, and features with neither a key nor finite coordinates are
 *     dropped rather than merged into one another;
 *   - no key functions: a raw merge keeps every feature;
 *   - filter runs before dedupe and post after; features without geometry are
 *     never merged (the mergeFC guard);
 *   - unified_capture appends an upstream's features and returns the count; a
 *     missing source, a failed run and a non-array target append nothing. */
#include "../../lib/unified.c"

#include <assert.h>

/* ── fake upstreams ──────────────────────────────────────────────────────── */
static const char *g_json_a, *g_json_b, *g_json_c;
static int g_rc_c = 0;

static int emit_json(intel_sink *s, const char *id, const char *json) {
  cJSON *arr = cJSON_Parse(json);
  assert(arr);
  int n = geojson_emit_features(s, id, arr);
  cJSON_Delete(arr);
  return n;
}
static int run_a(const source_ctx *c, intel_sink *s) { (void)c; emit_json(s, "UNI_TEST_A", g_json_a); return 0; }
static int run_b(const source_ctx *c, intel_sink *s) { (void)c; emit_json(s, "UNI_TEST_B", g_json_b); return 0; }
static int run_c(const source_ctx *c, intel_sink *s) {          /* emits, then fails */
  (void)c; emit_json(s, "UNI_TEST_C", g_json_c); return g_rc_c; }
static const source_def d_a = { .id = "UNI_TEST_A", .collector = "osint", .name = "a",
  .run = run_a, .category = "test" };
static const source_def d_b = { .id = "UNI_TEST_B", .collector = "osint", .name = "b",
  .run = run_b, .category = "test" };
static const source_def d_c = { .id = "UNI_TEST_C", .collector = "osint", .name = "c",
  .run = run_c, .category = "test" };
REGISTER_SOURCE(d_a)
REGISTER_SOURCE(d_b)
REGISTER_SOURCE(d_c)

/* ── the sink that records what unified_collect emitted ─────────────────── */
typedef struct { cJSON *props[64]; char geom[64][200]; int n; } rec;
static int rec_emit(struct intel_sink *s, const intel_item *it) {
  rec *r = s->ctx;
  if (r->n < 64) {
    r->props[r->n] = cJSON_Parse(it->properties_json ? it->properties_json : "{}");
    snprintf(r->geom[r->n], sizeof r->geom[0], "%s", it->geometry_geojson ? it->geometry_geojson : "");
    r->n++;
  }
  return 1;
}
static void rec_free(rec *r) { for (int i = 0; i < r->n; i++) cJSON_Delete(r->props[i]); r->n = 0; }
static cJSON *by_name(rec *r, const char *name) {
  for (int i = 0; i < r->n; i++) {
    cJSON *nm = cJSON_GetObjectItem(r->props[i], "name");
    if (nm && cJSON_IsString(nm) && !strcmp(nm->valuestring, name)) return r->props[i];
  }
  return NULL;
}

/* ── key / filter / post functions ───────────────────────────────────────── */
static const char *key_station(cJSON *f, char *buf, size_t n) {
  cJSON *p = cJSON_GetObjectItem(f, "properties");
  cJSON *v = p ? cJSON_GetObjectItem(p, "station_id") : NULL;
  if (!v || !cJSON_IsString(v) || !v->valuestring[0]) return NULL;
  snprintf(buf, n, "sid:%s", v->valuestring);
  return buf;
}
static const char *key_code(cJSON *f, char *buf, size_t n) {
  cJSON *p = cJSON_GetObjectItem(f, "properties");
  cJSON *v = p ? cJSON_GetObjectItem(p, "code") : NULL;
  if (!v || !cJSON_IsString(v) || !v->valuestring[0]) return NULL;
  snprintf(buf, n, "code:%s", v->valuestring);
  return buf;
}
static int filt_no_closed(cJSON *f) {
  cJSON *p = cJSON_GetObjectItem(f, "properties");
  cJSON *c = p ? cJSON_GetObjectItem(p, "closed") : NULL;
  return !(c && cJSON_IsTrue(c));
}
static void post_mark(cJSON *f) {
  cJSON *p = cJSON_GetObjectItem(f, "properties");
  cJSON_AddBoolToObject(p, "post_ran", 1);
}

static char *F(const char *props, double lon, double lat) {
  static char buf[8][400]; static int k;
  char *b = buf[k++ & 7];
  snprintf(b, 400, "{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\",\"coordinates\":[%.6f,%.6f]},"
                   "\"properties\":%s}", lon, lat, props);
  return b;
}
static char *arr(const char *a, const char *b, const char *c) {
  static char out[4][1400]; static int k;
  char *o = out[k++ & 3];
  snprintf(o, 1400, "[%s%s%s%s%s]", a ? a : "", (a && b) ? "," : "", b ? b : "",
           ((a || b) && c) ? "," : "", c ? c : "");
  return o;
}

/* ---- the refusal half (from main's test_unified.c): ----
 tests/unit/test_unified.c — a fusion must not report a success nobody had.
 *
 * lib/unified.c fuses already-registered upstream sources, and its
 * Promise.allSettled parity skipped an upstream whose run() returned rc<0.
 * Swallowing ONE such refusal is the point of the design; swallowing ALL of
 * them made nine `unified-*` rows report `rc=0 records=0 stored=0` — rule 1's
 * invisible nothing — in the one place a fixed upstream cannot be heard.
 *
 * Measured 2026-11-12 on `unified-airports`, both upstreams refusing in as
 * many words (one of them in the sentence lib/mlit_ksj.h's 2026-11-05 repair
 * added), 134 s and 41,188 bytes spent, run line `rc=0 records=0 stored=0`.
 *
 * The CONTROLS are what make the change safe to ship, and they are the first
 * four assertions rather than an afterthought: a fusion one of whose upstreams
 * RAN stays silent even when the fusion is empty, because a quiet fusion is a
 * legitimate outcome and a failure notice on every quiet run is the noise
 * these disclosures cannot afford. Each assertion below was checked against
 * the pre-change lib/unified.c: 5, 6 and 8 fail there (they are the fix), and
 * 1-4 and 7 pass both ways (they are the controls).
 
*/
#include <stdio.h>
#include <string.h>

/* ── a counting sink ─────────────────────────────────────────────────── */
typedef struct { int n; } count_ctx;
static int count_emit(intel_sink *s, const intel_item *it) {
  (void)it; ((count_ctx *)s->ctx)->n++; return 1;
}

/* ── fake upstreams ──────────────────────────────────────────────────── */

/* One well-formed Feature. geojson_emit_features needs geometry AND
 * properties, and so does unified.c's own mergeFC guard. */
static int emit_one(intel_sink *sink, const char *id, double lon) {
  cJSON *arr = cJSON_CreateArray();
  cJSON *f = cJSON_CreateObject();
  cJSON_AddStringToObject(f, "type", "Feature");
  cJSON *g = cJSON_CreateObject();
  cJSON_AddStringToObject(g, "type", "Point");
  cJSON *c = cJSON_CreateArray();
  cJSON_AddItemToArray(c, cJSON_CreateNumber(lon));
  cJSON_AddItemToArray(c, cJSON_CreateNumber(35.0));
  cJSON_AddItemToObject(g, "coordinates", c);
  cJSON_AddItemToObject(f, "geometry", g);
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "title", id);
  cJSON_AddStringToObject(p, "port_id", id);
  cJSON_AddItemToObject(f, "properties", p);
  cJSON_AddItemToArray(arr, f);
  extern int geojson_emit_features(intel_sink *, const char *, cJSON *);
  int n = geojson_emit_features(sink, "unit-up", arr);
  cJSON_Delete(arr);
  return n;
}

static int up_serves(const source_ctx *ctx, intel_sink *sink) {
  (void)ctx; emit_one(sink, "PORT_UNIT_A", 139.0); return 1;
}
static int up_serves_b(const source_ctx *ctx, intel_sink *sink) {
  (void)ctx; emit_one(sink, "PORT_UNIT_B", 140.0); return 1;
}
/* RAN and found nothing — the honest empty. Must never be read as a refusal. */
static int up_empty(const source_ctx *ctx, intel_sink *sink) {
  (void)ctx; (void)sink; return 0;
}
/* REFUSED: the upstream itself says it could not fetch. */
static int up_refuses(const source_ctx *ctx, intel_sink *sink) {
  (void)ctx; (void)sink; return -1;
}

static const source_def U_SERVES = { .id = "UNIT_UNI_SERVES",
  .collector = "unit", .name = "unit", .run = up_serves, .category = "test" };
static const source_def U_SERVES_B = { .id = "UNIT_UNI_SERVES_B",
  .collector = "unit", .name = "unit", .run = up_serves_b, .category = "test" };
static const source_def U_EMPTY = { .id = "UNIT_UNI_EMPTY",
  .collector = "unit", .name = "unit", .run = up_empty, .category = "test" };
static const source_def U_REFUSES = { .id = "UNIT_UNI_REFUSES",
  .collector = "unit", .name = "unit", .run = up_refuses, .category = "test" };
REGISTER_SOURCE(U_SERVES)
REGISTER_SOURCE(U_SERVES_B)
REGISTER_SOURCE(U_EMPTY)
REGISTER_SOURCE(U_REFUSES)

static const char *k_port_id_name(cJSON *f, char *b, size_t n) {
  cJSON *p = cJSON_GetObjectItem(f, "properties");
  cJSON *v = p ? cJSON_GetObjectItem(p, "port_id") : NULL;
  if (!cJSON_IsString(v) || !v->valuestring[0]) return NULL;
  snprintf(b, n, "%s", v->valuestring);
  return b;
}

/* Fuse the named upstreams and return unified_collect's rc; *emitted gets the
 * number of rows that reached the sink. */
static int fuse(int *emitted, const char *const *names, int n_names) {
  unified_upstream ups[4];
  assert(n_names <= 4);
  for (int i = 0; i < n_names; i++) {
    ups[i].name = names[i];
    ups[i].kind = NULL;
  }
  static const unified_keyfn keys[] = { k_port_id_name };
  count_ctx cc = { 0 };
  intel_sink sink = { &cc, count_emit };
  source_ctx ctx;
  memset(&ctx, 0, sizeof ctx);
  ctx.source_id = "unit-fusion";
  int rc = unified_collect(&ctx, &sink, "unit-fusion", ups, n_names,
                           keys, 1, 4, NULL, NULL);
  if (emitted) *emitted = cc.n;
  return rc;
}

static int fails = 0;
static void ck(const char *what, int got, int want) {
  if (got == want) { printf("  ok   %s\n", what); return; }
  printf("  FAIL %s: got %d, want %d\n", what, got, want);
  fails++;
}

/* The refusal-disclosure half (main's test, 2026-11-12): a fusion must not
 * report a success nobody had. */
static void test_refusal_disclosed(void) {
  printf("--- unified: a fusion must not report a success nobody had ---\n");
  int n;

  /* ── CONTROLS: nothing below changes for a fusion that was served ──── */

  static const char *all_ok[] = { "UNIT_UNI_SERVES", "UNIT_UNI_SERVES_B" };
  ck("two upstreams serve -> rc is the record count", fuse(&n, all_ok, 2), 2);
  ck("  ...and both records reach the sink", n, 2);

  /* ONE refusal among several is the design: the fusion survives it. */
  static const char *partial[] = { "UNIT_UNI_SERVES", "UNIT_UNI_REFUSES" };
  ck("one refuses, one serves -> still a success", fuse(&n, partial, 2), 1);

  /* THE control that matters. Every upstream RAN; the fusion is empty anyway.
   * That is a quiet fusion, not a failed fetch, and it must stay silent — a
   * notice here would fire on every quiet run. */
  static const char *all_empty[] = { "UNIT_UNI_EMPTY", "UNIT_UNI_EMPTY" };
  ck("every upstream ran and gave nothing -> rc=0, SILENT",
     fuse(&n, all_empty, 2), 0);

  /* ── THE FIX: total refusal is a failed fetch ─────────────────────── */

  static const char *all_refused[] = { "UNIT_UNI_REFUSES", "UNIT_UNI_REFUSES" };
  ck("every upstream refused -> rc=-1 so the scheduler discloses",
     fuse(&n, all_refused, 2), -1);
  ck("  ...and nothing was stored under the fusion's own id", n, 0);

  /* An upstream id naming nothing registered is NOT a refusal by the
   * publisher — but it is not a served upstream either, so a fusion whose
   * every name is dangling must disclose rather than read as quiet. All 22
   * real upstream ids resolve today (checked against the binary's registry),
   * so this branch is a guard against a future retirement, not a live case. */
  static const char *dangling[] = { "UNIT_UNI_NO_SUCH_SOURCE_XYZ" };
  ck("an upstream id that resolves to nothing -> rc=-1",
     fuse(&n, dangling, 1), -1);

  /* A fusion declaring NO upstreams at all is a programming error, not a
   * fetch failure: n_ups == 0 must not be reported as a refused fetch. */
  ck("no upstreams declared -> not reported as a failed fetch",
     fuse(&n, all_ok, 0), 0);

  /* ── unified_capture's `served` out-param ─────────────────────────── */

  source_ctx ctx;
  memset(&ctx, 0, sizeof ctx);
  ctx.source_id = "unit-capture";
  {
    cJSON *raw = cJSON_CreateArray();
    int served = 0;
    int got = unified_capture(&ctx, "UNIT_UNI_SERVES", raw, &served);
    ck("capture: a serving upstream counts as served", served, 1);
    ck("  ...and its feature is captured", got, 1);
    cJSON_Delete(raw);
  }
  {
    cJSON *raw = cJSON_CreateArray();
    int served = 0;
    int got = unified_capture(&ctx, "UNIT_UNI_EMPTY", raw, &served);
    /* THE distinction the return value cannot make: an upstream that RAN and
     * gave nothing is served; one that refused is not. Both return 0. */
    ck("capture: an upstream that ran and gave nothing IS served", served, 1);
    ck("  ...and captured nothing", got, 0);
    cJSON_Delete(raw);
  }
  {
    cJSON *raw = cJSON_CreateArray();
    int served = 0;
    int got = unified_capture(&ctx, "UNIT_UNI_REFUSES", raw, &served);
    ck("capture: a refusing upstream is NOT served", served, 0);
    ck("  ...and captured nothing", got, 0);
    cJSON_Delete(raw);
  }
  {
    cJSON *raw = cJSON_CreateArray();
    int served = 7;                 /* it INCREMENTS; it must not assign */
    unified_capture(&ctx, "UNIT_UNI_SERVES", raw, &served);
    ck("capture: served is incremented, not overwritten", served, 8);
    cJSON_Delete(raw);
  }
  {   /* A NULL out-param must still work: the parameter is optional. */
    cJSON *raw = cJSON_CreateArray();
    ck("capture: a NULL served out-param is accepted",
       unified_capture(&ctx, "UNIT_UNI_SERVES", raw, NULL), 1);
    cJSON_Delete(raw);
  }

  assert(fails == 0 && "unified refusal disclosure");
  printf("  refusal disclosure: ok\n");
}

int main(void) {
  /* ── normName ────────────────────────────────────────────────────────── */
  char nm[64];
  unified_norm_name("Tokyo Station", nm, sizeof nm);        assert(!strcmp(nm, "tokyo"));
  unified_norm_name("東京駅", nm, sizeof nm);                assert(!strcmp(nm, "東京"));
  unified_norm_name("Shin-Osaka (Stop)", nm, sizeof nm);    assert(!strcmp(nm, "shinosaka"));
  unified_norm_name("  A . b,C  ", nm, sizeof nm);           assert(!strcmp(nm, "abc"));
  unified_norm_name("市役所前バス停", nm, sizeof nm);         assert(!strcmp(nm, "市役所前"));
  unified_norm_name(NULL, nm, sizeof nm);                   assert(nm[0] == 0);
  unified_norm_name("", nm, sizeof nm);                     assert(nm[0] == 0);
  { char tiny[8]; unified_norm_name("abcdefghijklmnop", tiny, sizeof tiny);
    assert(strlen(tiny) < sizeof tiny && "output is bounded"); }
  printf("  normName: case, station words, separators, NULL, bounds: ok\n");

  rec r = {0};
  intel_sink sink = { &r, rec_emit };
  source_ctx ctx = {0};
  unified_upstream ups[] = { {"UNI_TEST_A", "rail"}, {"UNI_TEST_B", "bus"},
                             {"UNI_TEST_C", NULL}, {"UNI_NO_SUCH", "x"} };
  unified_keyfn keys[] = { key_station, key_code };

  /* ── allSettled, kind tagging, dedupe merge ──────────────────────────── */
  g_json_a = arr(F("{\"name\":\"Alpha\",\"station_id\":\"S1\",\"source\":\"a\",\"line\":null}", 139.0, 35.0),
                 F("{\"name\":\"Beta\",\"station_id\":\"S2\",\"source\":\"a\",\"kind\":\"metro\"}", 139.5, 35.5), NULL);
  g_json_b = arr(F("{\"name\":\"Alpha B\",\"station_id\":\"S1\",\"source\":\"b\",\"line\":\"Yamanote\",\"extra\":7}", 139.0, 35.0),
                 F("{\"name\":\"Gamma\",\"code\":\"G\",\"source\":\"b\"}", 140.0, 36.0), NULL);
  g_json_c = arr(F("{\"name\":\"Failing\",\"station_id\":\"S9\",\"source\":\"c\"}", 141.0, 37.0), NULL, NULL);
  g_rc_c = -1;
  int n = unified_collect(&ctx, &sink, "unified-test", ups, 4, keys, 2, 4, NULL, NULL);
  assert(n == 3 && r.n == 3 && "S1 merged, S2, Gamma; failing + missing upstreams add nothing");
  assert(!by_name(&r, "Failing") && "a failed upstream's partial emissions are not merged");
  cJSON *s1 = by_name(&r, "Alpha");
  assert(s1 && "the first sighting is the one kept");
  assert(!strcmp(cJSON_GetObjectItem(s1, "line")->valuestring, "Yamanote") &&
         "a later duplicate fills a NULL property");
  assert(cJSON_GetObjectItem(s1, "extra")->valueint == 7 && "and adds a missing one");
  assert(!strcmp(cJSON_GetObjectItem(s1, "kind")->valuestring, "rail") && "kind tagged where unset");
  cJSON *srcs = cJSON_GetObjectItem(s1, "sources");
  assert(cJSON_GetArraySize(srcs) == 2 && !strcmp(cJSON_GetArrayItem(srcs, 0)->valuestring, "a") &&
         !strcmp(cJSON_GetArrayItem(srcs, 1)->valuestring, "b"));
  assert(!strcmp(cJSON_GetObjectItem(by_name(&r, "Beta"), "kind")->valuestring, "metro") &&
         "an existing kind is never overwritten");
  assert(!strcmp(cJSON_GetObjectItem(by_name(&r, "Gamma"), "kind")->valuestring, "bus"));
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(by_name(&r, "Gamma"), "sources")) == 1);
  rec_free(&r);
  printf("  allSettled, kind tagging, fill-only merge, sources list: ok\n");

  /* ── an upstream that succeeds with the same data as another ─────────── */
  g_rc_c = 0;
  g_json_c = arr(F("{\"name\":\"Alpha C\",\"station_id\":\"S1\",\"source\":\"b\",\"line\":\"Other\"}", 139.0, 35.0), NULL, NULL);
  n = unified_collect(&ctx, &sink, "unified-test", ups, 3, keys, 2, 4, NULL, NULL);
  s1 = by_name(&r, "Alpha");
  assert(s1 && !strcmp(cJSON_GetObjectItem(s1, "line")->valuestring, "Yamanote") &&
         "a filled value is never overwritten by a third source");
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(s1, "sources")) == 2 && "'b' twice is listed once");
  rec_free(&r);

  /* ── coordinate fallback key, precision, name normalization ──────────── */
  g_json_a = arr(F("{\"name\":\"Foo Station\",\"source\":\"a\"}", 139.70001, 35.69001), NULL, NULL);
  g_json_b = arr(F("{\"name\":\"foo\",\"source\":\"b\"}", 139.70004, 35.69004),            /* same at 4 dp */
                 F("{\"name\":\"foo\",\"source\":\"b\",\"far\":1}", 139.7100, 35.69001), NULL); /* 0.01 off */
  unified_upstream two[] = { {"UNI_TEST_A", NULL}, {"UNI_TEST_B", NULL} };
  n = unified_collect(&ctx, &sink, "unified-test", two, 2, keys, 2, 4, NULL, NULL);
  assert(n == 2 && "same rounded cell + same normalized name merge; a different cell does not");
  rec_free(&r);
  n = unified_collect(&ctx, &sink, "unified-test", two, 2, keys, 2, 1, NULL, NULL);
  assert(n == 1 && "at 1 dp all three share a cell");
  rec_free(&r);
  n = unified_collect(&ctx, &sink, "unified-test", two, 2, keys, 2, 0, NULL, NULL);
  assert(n == 2 && "precision 0 means the default 4");
  rec_free(&r);
  g_json_b = arr(F("{\"name\":\"Other\",\"source\":\"b\"}", 139.70001, 35.69001), NULL, NULL);
  n = unified_collect(&ctx, &sink, "unified-test", two, 2, keys, 2, 4, NULL, NULL);
  assert(n == 2 && "same place, different name: two features");
  rec_free(&r);
  printf("  coordinate fallback key: precision and name decide: ok\n");

  /* ── raw merge, filter, post, geometry guard ─────────────────────────── */
  g_json_a = arr(F("{\"name\":\"A1\",\"station_id\":\"S1\",\"closed\":false}", 139, 35),
                 F("{\"name\":\"A2\",\"station_id\":\"S1\",\"closed\":true}", 139, 35), NULL);
  g_json_b = arr("{\"type\":\"Feature\",\"geometry\":null,\"properties\":{\"name\":\"NoGeom\"}}",
                 "{\"type\":\"Feature\",\"properties\":{\"name\":\"NoGeom2\"}}",
                 F("{\"name\":\"B1\",\"station_id\":\"S3\"}", 138, 34));
  n = unified_collect(&ctx, &sink, "unified-test", two, 2, NULL, 0, 4, NULL, NULL);
  assert(n == 3 && "no key functions: a raw merge keeps both S1 rows; geometry-less features are dropped");
  assert(by_name(&r, "A1") && by_name(&r, "A2") && !by_name(&r, "NoGeom"));
  rec_free(&r);
  n = unified_collect(&ctx, &sink, "unified-test", two, 2, keys, 2, 4, filt_no_closed, post_mark);
  assert(n == 2 && !by_name(&r, "A2") && "the filter runs before the merge");
  assert(cJSON_IsTrue(cJSON_GetObjectItem(by_name(&r, "A1"), "post_ran")) &&
         cJSON_IsTrue(cJSON_GetObjectItem(by_name(&r, "B1"), "post_ran")) && "post runs on every kept feature");
  rec_free(&r);
  n = unified_collect(&ctx, &sink, "unified-test", NULL, 0, keys, 2, 4, NULL, NULL);
  assert(n == 0 && r.n == 0 && "no upstreams: an honest zero");
  printf("  raw merge, filter-before-dedupe, post, geometry guard: ok\n");

  /* ── unified_capture ─────────────────────────────────────────────────── */
  cJSON *out = cJSON_CreateArray();
  assert(unified_capture(&ctx, "UNI_TEST_A", out, NULL) == 2 && cJSON_GetArraySize(out) == 2);
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(out, 0), "type")->valuestring, "Feature"));
  assert(unified_capture(&ctx, "UNI_NO_SUCH", out, NULL) == 0 && cJSON_GetArraySize(out) == 2);
  g_rc_c = -1;
  assert(unified_capture(&ctx, "UNI_TEST_C", out, NULL) == 0 && cJSON_GetArraySize(out) == 2 &&
         "a failed run appends nothing");
  g_rc_c = 0;
  cJSON *notarr = cJSON_CreateObject();
  assert(unified_capture(&ctx, "UNI_TEST_A", notarr, NULL) == 0 && "a non-array target is refused");
  assert(unified_capture(&ctx, "UNI_TEST_A", NULL, NULL) == 0);
  cJSON_Delete(notarr); cJSON_Delete(out);
  printf("  unified_capture: append, missing, failed, bad target: ok\n");

  test_refusal_disclosed();

  printf("test_unified: all passed\n");
  return 0;
}
