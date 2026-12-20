/* collectors/cyber/sources/abuseipdb_jp.c
 * Port of server/src/collectors/abuseipdbJp.js (createThreatIntelCollector).
 * env ABUSEIPDB_API_KEY → blacklist, JP-filter, slice 500, TOKYO points.
 * REFERENCE source.c for the THREATINTEL family. */
#include "source.h"
#include "lib/threatintel.h"
#include "lib/feedlib.h"
#include "_credential_notice.inc"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lib/joenv.h"
#include "lib/jocore.h"   /* jo_truncation_notice_ex */

/* What the fetch saw, for the disclosure in run(): the blacklist is GLOBAL
 * and cut at `limit` rows by the upstream before the JP filter here, so a
 * full list means JP rows beyond the cut were never seen (audit 2026-12-12:
 * a 10,000-row limit followed by a client-side filter, said nowhere). */
typedef struct { long fetched, limit; } abuse_seen;

/* _satelliteSeeds TOKYO (== feodo_tracker_jp.c). */

static cJSON *run_fetch(const char *key, const source_ctx *ctx, void *ud) {
  long limit = jo_env_long_strict("ABUSEIPDB_LIMIT", 10000, 1, LONG_MAX);
  abuse_seen *seen = ud;
  if (seen) { seen->limit = limit; seen->fetched = 0; }
  char url[256];
  snprintf(url, sizeof url,
    "https://api.abuseipdb.com/api/v2/blacklist?confidenceMinimum=90&limit=%ld",
    limit);
  char keyh[256];
  snprintf(keyh, sizeof keyh, "Key: %s", key);
  const char *hdrs[] = { keyh, "Accept: application/json", NULL };
  cJSON *json = feed_get_json_h(ctx->http, url, hdrs, 15000);
  if (!json) return NULL;

  cJSON *data = cJSON_GetObjectItem(json, "data");
  cJSON *features = cJSON_CreateArray();
  int i = 0;
  if (seen && cJSON_IsArray(data)) seen->fetched = cJSON_GetArraySize(data);
  if (cJSON_IsArray(data)) {
    cJSON *r;
    cJSON_ArrayForEach(r, data) {
      cJSON *ccv = cJSON_GetObjectItem(r, "countryCode");
      const char *cc = (ccv && cJSON_IsString(ccv)) ? ccv->valuestring : "";
      if (!((cc[0]=='J'||cc[0]=='j') && (cc[1]=='P'||cc[1]=='p') && !cc[2]))
        continue;
      /* (cap removed: every record of the fetched array is emitted —
       * docs/SOURCE_EXHAUSTIVENESS.md) */

      cJSON *f = cJSON_CreateObject();
      cJSON_AddStringToObject(f, "type", "Feature");
      /* NO GEOMETRY. Every row here used to be emitted at Tokyo Station
       * (35.6895, 139.6917). What this source reports has no location,
       * and stacking every row on one pin is the fabrication the
       * 2026-07-31 audit deleted from cisa-kev-jp, poc-in-github and
       * peeringdb-jp. Confirmed live by tests/contract/source_contract.py.
       * lib/geojson.c handles an absent geometry correctly — do NOT
       * reintroduce a fallback coordinate. */

      cJSON *p = cJSON_CreateObject();               /* EXACT JS key order */
      cJSON_AddNumberToObject(p, "idx", i);
      cJSON *ipv = cJSON_GetObjectItem(r, "ipAddress");
      cJSON_AddItemToObject(p, "ip",
        ipv ? cJSON_Duplicate(ipv, 1) : cJSON_CreateNull());
      cJSON_AddItemToObject(p, "country",
        ccv ? cJSON_Duplicate(ccv, 1) : cJSON_CreateNull());
      cJSON *sc = cJSON_GetObjectItem(r, "abuseConfidenceScore");
      cJSON_AddItemToObject(p, "abuse_score",
        sc ? cJSON_Duplicate(sc, 1) : cJSON_CreateNull());
      cJSON *lr = cJSON_GetObjectItem(r, "lastReportedAt");
      cJSON_AddItemToObject(p, "last_reported",
        lr ? cJSON_Duplicate(lr, 1) : cJSON_CreateNull());
      cJSON_AddStringToObject(p, "source", "abuseipdb");
      cJSON_AddItemToObject(f, "properties", p);
      cJSON_AddItemToArray(features, f);
      i++;
    }
  }
  cJSON_Delete(json);
  return features;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  /* threatintel_collect() resolves the key itself and, when it is absent,
   * returns 0 having emitted nothing — a clean-looking run that collected
   * zero rows forever. Gate here first so the state is reported as data.
   * NOTE: lib/threatintel.c is the ONE place this belongs, and it backs ~18
   * collectors, all of which degrade the same silent way. It is owned
   * elsewhere this session, so the check is duplicated here rather than
   * fixed once; see the unification report. The condition is identical to
   * the toolkit's (getenv on the env_key, no fallbacks passed). */
  if (!jo_getenv("ABUSEIPDB_API_KEY") || !*jo_getenv("ABUSEIPDB_API_KEY")) {
    static const char *const envs[] = { "ABUSEIPDB_API_KEY", NULL };
    return jo_needs_credential(sink, "abuseipdb-jp", "AbuseIPDB blacklist (JP)",
                               envs, "https://api.abuseipdb.com/api/v2/blacklist",
                               "free API key at abuseipdb.com/account/api");
  }
  abuse_seen seen = { 0, 0 };
  int n = threatintel_collect(ctx, sink, "ABUSEIPDB_API_KEY", NULL,
                              run_fetch, &seen);
  if (n >= 0 && seen.limit > 0 && seen.fetched >= seen.limit) {
    cJSON *x = cJSON_CreateObject();
    if (x) {
      cJSON_AddNumberToObject(x, "global_rows_fetched", (double)seen.fetched);
      cJSON_AddNumberToObject(x, "global_row_limit", (double)seen.limit);
    }
    jo_truncation_notice_ex(sink, "abuseipdb-jp", "blacklist?confidenceMinimum=90", n, -1,
      "the AbuseIPDB blacklist is global and came back exactly at the row limit "
      "asked for; JP addresses are filtered from it here, so JP rows past the "
      "global cut were never seen",
      "raise ABUSEIPDB_LIMIT (the plan's blacklist size bounds it), or ask the "
      "upstream for JP only if the account's plan honours onlyCountries", x);
  }
  return n >= 0 ? 0 : -1;
}

static const source_def abuseipdb_jp_def = {
  .id = "abuseipdb-jp", .collector = "cyber",
  .name = "AbuseIPDB blacklist (JP)", .name_ja = "AbuseIPDB ブラックリスト 日本",
   .update_interval_sec = 21600, .run = run };
REGISTER_SOURCE(abuseipdb_jp_def)
