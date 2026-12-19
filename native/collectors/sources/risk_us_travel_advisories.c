/* collectors/sources/risk_us_travel_advisories.c
 * U.S. Department of State travel advisories — every destination's current
 * advisory with its published level (1 Exercise Normal Precautions …
 * 4 Do Not Travel), from the Department's own JSON API.
 *
 *   GET https://cadataapi.state.gov/api/TravelAdvisories
 *   → [ {Title:"Guatemala - Level 3: Reconsider Travel", Link, Category:["GT"],
 *        Summary (HTML), id, Published, Updated}, … ]
 *   Measured 2026-12-09: one array, ~214 destinations, no paging.
 *
 * What is read out of the published record, never inferred:
 *   - `level`: the integer after "Level " in the Title (null when the Title
 *     carries none);
 *   - `country_iso3` / `country_iso2`: the destination code in the Link
 *     ("…/destination.gtm.html" → GTM → GT via core/countrygeo). The State
 *     Department's own non-ISO codes (xgz Gaza, xwb West Bank, xks Kosovo,
 *     xqx …) are kept as `destination_code` with country_iso2 null.
 *   - `Category` is the Department's 2-letter code (FIPS-style: "AC" is
 *     Antigua and Barbuda), kept as published, not mapped.
 * Every field the API sends is stored.
 *
 * Licence: U.S. Government work, public domain. */
#include "lib/jocore.h"
#include "source.h"
#include "core/countrygeo.h"
#include "third_party/cJSON.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SD_ID  "us-state-travel-advisories"
#define SD_URL "https://cadataapi.state.gov/api/TravelAdvisories"

/* "…/destination.gtm.html" → "gtm" (lower-case as published). */
static int sd_dest_code(const char *link, char *out, size_t cap) {
  const char *d = link ? strstr(link, "/destination.") : NULL;
  if (!d) return 0;
  d += strlen("/destination.");
  const char *e = strstr(d, ".html");
  if (!e || e - d < 2 || (size_t)(e - d) >= cap) return 0;
  memcpy(out, d, (size_t)(e - d));
  out[e - d] = 0;
  return 1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *body = jo_get_t(ctx, SD_URL, NULL, SD_ID, 60000);
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  cJSON *arr = cJSON_Parse(body);
  free(body);
  if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) == 0) {
    cJSON_Delete(arr);
    fprintf(stderr, "[" SD_ID "] body is not a non-empty advisory array\n");
    return -1;
  }
  int emitted = 0;
  cJSON *a;
  cJSON_ArrayForEach(a, arr) {
    const char *title = jo_sv(a, "Title"), *link = jo_sv(a, "Link");
    const char *id = jo_sv(a, "id");
    cJSON *p = cJSON_Duplicate(a, 1);
    const char *lv = title ? strstr(title, "Level ") : NULL;
    if (lv && isdigit((unsigned char)lv[6])) cJSON_AddNumberToObject(p, "level", lv[6] - '0');
    else cJSON_AddNullToObject(p, "level");
    char dest[16];
    if (sd_dest_code(link, dest, sizeof dest)) {
      cJSON_AddStringToObject(p, "destination_code", dest);
      char up[16];
      size_t k = 0;
      for (; dest[k] && k + 1 < sizeof up; k++) up[k] = (char)toupper((unsigned char)dest[k]);
      up[k] = 0;
      const char *cc = countrygeo_from_a3(up);
      if (cc) {
        cJSON_AddStringToObject(p, "country_iso3", up);
        cJSON_AddStringToObject(p, "country_iso2", cc);
      } else cJSON_AddNullToObject(p, "country_iso2");
    } else cJSON_AddNullToObject(p, "country_iso2");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    const char *summ = jo_sv(a, "Summary");
    char key[400];
    snprintf(key, sizeof key, "us-advisory|%s", id ? id : (link ? link : (title ? title : "")));
    intel_item it = {0};
    it.remote_key = key;
    it.title = title;
    it.body = summ;
    it.link = link;
    it.lang = "en";
    it.published_at = jo_sv(a, "Updated") ? jo_sv(a, "Updated") : jo_sv(a, "Published");
    it.record_type = "travel-advisory";
    it.properties_json = pj;
    it.tags_json = "[\"travel-advisory\",\"us-state-department\",\"country-risk\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }
  int total = cJSON_GetArraySize(arr);
  cJSON_Delete(arr);
  fprintf(stderr, "[" SD_ID "] emitted %d of %d\n", emitted, total);
  return 0;
}

static const source_def risk_us_travel_advisories_def = {
  .id = SD_ID, .collector = "government",
  .name = "U.S. State Department travel advisories (levels 1-4)",
  .name_ja = "米国務省 渡航勧告",
  .update_interval_sec = 21600, .run = run,
  .category = "safety", .type = "api", .url = SD_URL,
  .description = "Every destination's current U.S. travel advisory from the State Department's "
                 "JSON API: the published level (1 Exercise Normal Precautions, 2 Increased "
                 "Caution, 3 Reconsider Travel, 4 Do Not Travel) read from the title, the full "
                 "advisory text and its publication and update times.",
  .license = "U.S. Government work, public domain.",
  .free_tier = 1,
};
REGISTER_SOURCE(risk_us_travel_advisories_def)
