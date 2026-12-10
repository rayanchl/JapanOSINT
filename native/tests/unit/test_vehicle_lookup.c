/* tests/unit/test_vehicle_lookup.c — NHTSA by VIN or by year/make/model.
 *
 * Audit + NHTSA, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv).
 * VEHICLE_LOOKUP now also takes "<year> <make> <model>" and CHAINS it: vPIC
 * must list the model for that make and year before recalls and complaints
 * are asked, because those APIs answer a misspelt model with an empty 200.
 * Pinned:
 *   1. the year is found anywhere; make/model are the other words;
 *   2. model matching folds case and punctuation ("F150" = "F-150");
 *   3. the model-year code: V is 1997/2027 (the port said 1998);
 *   4. vPIC unreachable: -1, never "no recalls";
 *   5. a word without a year is not looked up;
 *   6. (2026-12-09) NHTSA_RECALLS_VEHICLE and NHTSA_COMPLAINTS no longer
 *      freeze model=f-150&modelYear=2020: they run the same chain, so a bare
 *      make is not asked at all (the old rows fetched Ford's F-150 for any
 *      make) and an unreachable vPIC is -1. */
#include "../../collectors/sources/vehicle_lookup.c"
#include "_port_audit_helpers.h"

int main(void) {
  printf("test_vehicle_lookup\n");
  char year[8], w[VEH_MAX_WORDS][64]; int n = 0;
  pa_ok(parse_ymm("2020 Ford F-150", year, sizeof year, w, &n) && !strcmp(year, "2020") &&
        n == 2 && !strcmp(w[0], "Ford") && !strcmp(w[1], "F-150"), "2020 Ford F-150");
  pa_ok(parse_ymm("Land Rover Discovery Sport 2020", year, sizeof year, w, &n) &&
        !strcmp(year, "2020") && n == 4, "year last, four words");
  pa_ok(!parse_ymm("Toyota", year, sizeof year, w, &n), "a word alone is not a vehicle");
  pa_ok(!parse_ymm("2020 Toyota", year, sizeof year, w, &n), "a year and a make is not enough");
  pa_ok(fold_eq("F-150", "f150") && fold_eq("Discovery Sport", "discovery-sport") &&
        !fold_eq("F-150", "F-250"), "model names fold case and punctuation");

  int ok = 0;
  cJSON *v = validate_vin("1FTFW1E57VKA00001", &ok);   /* position 10 = V */
  const cJSON *c = cJSON_GetObjectItem(v, "model_year_code_candidates");
  pa_ok(ok && cJSON_GetArraySize(c) == 2 &&
        (int)cJSON_GetArrayItem(c, 0)->valuedouble == 1997 &&
        (int)cJSON_GetArrayItem(c, 1)->valuedouble == 2027, "model-year code V: 1997 or 2027");
  cJSON_Delete(v);

  pa_unreachable();
  http_client *h = http_client_new();
  pa_cap cap = {0};
  intel_sink sink = { &cap, pa_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "2020 Ford F-150"; ctx.source_id = "VEHICLE_LOOKUP";
  pa_ok(run(&ctx, &sink) == -1 && cap.records == 0, "vPIC unreachable: -1, no record");
  ctx.entity = "1HGCM82633A004352";
  memset(&cap, 0, sizeof cap);
  pa_ok(run(&ctx, &sink) == -1 && cap.records == 0, "VIN, vPIC unreachable: -1 (the port said 0)");
  ctx.entity = "Toyota";
  pa_ok(run(&ctx, &sink) == 0 && cap.records == 0, "not a vehicle: not looked up");

  /* 6. the two rows that froze the F-150 into their URL */
  static const char *const ROWS[] = { "NHTSA_RECALLS_VEHICLE", "NHTSA_COMPLAINTS", NULL };
  for (int i = 0; ROWS[i]; i++) {
    int ix = registry_index(ROWS[i]);
    const source_def *d = ix >= 0 ? registry_all()[ix] : NULL;
    char what[160];
    snprintf(what, sizeof what, "%s registered, URL names no fixed model/year", ROWS[i]);
    pa_ok(d && d->url && !strstr(d->url, "f-150") && !strstr(d->url, "modelYear=2020"), what);
    if (!d || !d->run) continue;
    source_ctx c2 = {0};
    c2.http = h; c2.source_id = ROWS[i];
    c2.entity = "ford";
    memset(&cap, 0, sizeof cap);
    snprintf(what, sizeof what, "%s: a bare make is not a vehicle, not asked (old row: fetched F-150)", ROWS[i]);
    pa_ok(d->run(&c2, &sink) == 0 && cap.records == 0, what);
    c2.entity = "2018 Toyota Camry";
    memset(&cap, 0, sizeof cap);
    snprintf(what, sizeof what, "%s: vPIC unreachable: -1, no record", ROWS[i]);
    pa_ok(d->run(&c2, &sink) == -1 && cap.records == 0, what);
  }
  http_client_free(h);
  printf("test_vehicle_lookup: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
