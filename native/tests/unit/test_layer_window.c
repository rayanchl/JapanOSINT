/* tests/unit/test_layer_window.c — a layer's DECLARED default time window
 * (core/layers.def LAYER_WINDOW, 2026-12-11).
 *
 * WHAT IS BEING PROTECTED.
 *   GDELT has been worldwide since 2026-12-09: ~1-2k events per 15-minute
 *   slice, so the layer gains ~100-200k rows a day, and the client pages
 *   through all of them (5,000 a page, up to 400 pages). The gdelt layer
 *   declares a 24-hour default window. This pins:
 *   1. the declaration is read (layertab_window_sec("gdelt") == 86400, and 0
 *      for a layer that declares none);
 *   2. the default view serves only records published within the window,
 *      and _meta.window states the window, its basis and how many stored
 *      records it leaves out (rule 2: in-band, never silent);
 *   3. records_available / truncated describe the windowed set;
 *   4. ?window=0 (window_sec 0) serves every stored record, with no window
 *      object. */
#include "core/dataapi.h"
#include "core/layertab.h"
#include "core/intel.h"
#include "core/db.h"
#include "lib/jocore.h"
#include "third_party/cJSON.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void put(intel_sink *k, const char *key, const char *pub) {
  intel_item it; memset(&it, 0, sizeof it);
  it.remote_key = key; it.title = key; it.record_type = "geopolitical-event";
  it.published_at = pub; it.has_geo = 1; it.lat = 35.0; it.lon = 139.0;
  k->emit(k, &it);
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  assert(dbp && "run.sh sets JO_DB to a scratch database");
  db_handle db;
  if (db_open(&db, dbp, NULL) != 0) return 2;
  int fails = 0;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)

  CHECK(layertab_window_sec("gdelt") == 86400, "1: gdelt declares a 24-hour window");
  CHECK(layertab_window_sec("country-risk") == 0, "1: a layer that declares none has none");

  char recent[40], old[40];
  time_t now = time(NULL);
  jo_iso_epoch_s(now - 3600, recent, sizeof recent);          /* an hour ago */
  jo_iso_epoch_s(now - 3 * 86400, old, sizeof old);           /* three days ago */
  intel_sink k = intel_sink_make(&db, "gdelt-events", NULL);
  put(&k, "w-new1", recent);
  put(&k, "w-new2", recent);
  put(&k, "w-old1", old);
  put(&k, "w-old2", old);
  put(&k, "w-old3", old);
  intel_sink_flush(&k);
  intel_sink_free(&k);

  char *body = dataapi_layer_fc(&db, "gdelt", NULL, 0, 0);
  cJSON *fc = body ? cJSON_Parse(body) : NULL;
  cJSON *m = fc ? cJSON_GetObjectItem(fc, "_meta") : NULL;
  cJSON *w = m ? cJSON_GetObjectItem(m, "window") : NULL;
  int nf = fc ? cJSON_GetArraySize(cJSON_GetObjectItem(fc, "features")) : -1;
  printf("  measured: default view %d feature(s), _meta.window %s\n", nf,
         w ? "present" : "absent");
  CHECK(nf == 2, "2: the default view serves the 2 records inside the window");
  CHECK(w && cJSON_GetObjectItem(w, "seconds")->valuedouble == 86400 &&
        cJSON_IsTrue(cJSON_GetObjectItem(w, "declared")),
        "2: _meta.window states the declared 24-hour window");
  CHECK(w && cJSON_GetObjectItem(w, "records_outside")->valuedouble == 3 &&
        cJSON_GetObjectItem(w, "records_total")->valuedouble == 5,
        "2: and that 3 of the 5 stored records lie outside it");
  CHECK(w && strstr(cJSON_GetObjectItem(w, "basis")->valuestring, "published_at"),
        "2: the basis is named");
  CHECK(m && cJSON_GetObjectItem(m, "records_available")->valuedouble == 2 &&
        cJSON_IsFalse(cJSON_GetObjectItem(m, "truncated")),
        "3: records_available / truncated describe the windowed set");
  cJSON_Delete(fc); free(body);

  body = dataapi_layer_fc_win(&db, "gdelt", NULL, 0, 0, 1, 0);
  fc = body ? cJSON_Parse(body) : NULL;
  m = fc ? cJSON_GetObjectItem(fc, "_meta") : NULL;
  nf = fc ? cJSON_GetArraySize(cJSON_GetObjectItem(fc, "features")) : -1;
  CHECK(nf == 5 && m && !cJSON_GetObjectItem(m, "window"),
        "4: window=0 serves every stored record, with no window object");
  cJSON_Delete(fc); free(body);

  db_close(&db);
  printf("%s\n", fails ? "FAILED" : "all passed");
  return fails ? 1 : 0;
}
