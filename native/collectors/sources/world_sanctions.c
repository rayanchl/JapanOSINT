/* collectors/sources/world_sanctions.c — the OFAC SDN screen as sources
 * (OSIRIS "sanctions", ported; the matching lives in core/sanctions.c).
 *
 *   world-opensanctions-ofac-sdn   FEED, daily. The OpenSanctions us_ofac_sdn
 *       targets.simple.csv, every row and every column stored; the same
 *       download refreshes the in-memory screen (no second fetch).
 *       Distinct from gov-opensanctions-us-ofac, which reads only the
 *       dataset's index.json (metadata), and from OFAC_SDN_CSV, the raw
 *       Treasury file as a filtered pivot without IMO/MMSI split out.
 *   world-sanctions-screen         PIVOT. One name / IMO / MMSI screened;
 *       each hit is a LEAD with its confidence tier and review flag.
 *   world-sanctions-crosscheck     FEED, 6-hourly. The screen run over what
 *       the engine already stores: AIS vessels (the unified-ais-ships layer)
 *       and EDINET filers. Each match is stored as a lead.
 *
 * "Matches are leads for review, not findings": carried on every row. A list
 * that could not be fetched is a failed run (-1), never an empty screen. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/sanctions.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"

typedef struct { intel_sink *sink; char **hdr; int nh; int emitted; } sdn_emit;

static void sdn_row(char **f, int nf, void *ud) {
  sdn_emit *E = ud;
  if (!E->hdr) {
    E->hdr = calloc((size_t)nf, sizeof *E->hdr);
    for (int i = 0; E->hdr && i < nf; i++) E->hdr[i] = strdup(f[i]);
    E->nh = E->hdr ? nf : 0;
    return;
  }
  cJSON *p = cJSON_CreateObject();
  const char *id = NULL, *name = NULL, *schema = NULL, *last = NULL;
  for (int i = 0; i < nf && i < E->nh; i++) {
    cJSON_AddStringToObject(p, E->hdr[i], f[i]);
    if (!strcmp(E->hdr[i], "id")) id = f[i];
    else if (!strcmp(E->hdr[i], "name")) name = f[i];
    else if (!strcmp(E->hdr[i], "schema")) schema = f[i];
    else if (!strcmp(E->hdr[i], "last_change")) last = f[i];
  }
  if (!id || !*id || !name || !*name) { cJSON_Delete(p); return; }
  cJSON_AddStringToObject(p, "attribution", SANCTIONS_ATTRIBUTION);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char link[256];
  snprintf(link, sizeof link, "https://www.opensanctions.org/entities/%s/", id);
  intel_item it = {0};
  it.remote_key = id;
  it.title = name;
  it.summary = schema;
  it.link = link;
  it.lang = "en";
  it.published_at = (last && *last) ? last : NULL;
  it.record_type = "ofac-sdn-target";
  it.properties_json = pj;
  it.tags_json = "[\"sanctions\",\"ofac\",\"sdn\",\"opensanctions\"]";
  if (E->sink->emit(E->sink, &it) >= 0) E->emitted++;
  free(pj);
}

static int run_list(const source_ctx *ctx, intel_sink *sink) {
  const char *hdr[] = { "Accept: text/csv", NULL };
  /* ~8 MB: ask for the time a whole register needs (jo_get_t's note). */
  char *csv = jo_get_t(ctx, SANCTIONS_SDN_URL, hdr, "world-opensanctions-ofac-sdn", 180000);
  if (!csv) return jo_fail_rc(jo_last_status(), 0);
  int idx = sanctions_index_set_csv(csv);
  if (idx < 0) {
    fprintf(stderr, "[world-opensanctions-ofac-sdn] 200 but not the targets CSV\n");
    free(csv);
    return -1;
  }
  sdn_emit E = { .sink = sink };
  sanctions_csv_each(csv, sdn_row, &E);
  for (int i = 0; i < E.nh; i++) free(E.hdr[i]);
  free(E.hdr);
  free(csv);
  fprintf(stderr, "[world-opensanctions-ofac-sdn] indexed=%d emitted=%d\n", idx, E.emitted);
  return 0;
}

static int emit_lead(intel_sink *sink, const cJSON *m, const char *rtype,
                     const char *subject) {
  const cJSON *sdn = cJSON_GetObjectItem(m, "sdn");
  const char *sid = cJSON_GetStringValue(cJSON_GetObjectItem(sdn, "id"));
  const char *sname = cJSON_GetStringValue(cJSON_GetObjectItem(sdn, "name"));
  const char *conf = cJSON_GetStringValue(cJSON_GetObjectItem(m, "confidence"));
  const char *src = cJSON_GetStringValue(cJSON_GetObjectItem(m, "source"));
  const char *subj = subject ? subject : cJSON_GetStringValue(cJSON_GetObjectItem(m, "subject"));
  cJSON *p = cJSON_Duplicate(m, 1);
  cJSON_AddStringToObject(p, "note", "Matches are leads for review, not findings");
  cJSON_AddStringToObject(p, "attribution", SANCTIONS_ATTRIBUTION);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char key[768], title[640], summary[256];
  snprintf(key, sizeof key, "%s|%s|%s", src ? src : "q", subj ? subj : "", sid ? sid : "");
  snprintf(title, sizeof title, "%s ~ %s (%s lead)", subj ? subj : "?",
           sname ? sname : "?", conf ? conf : "?");
  snprintf(summary, sizeof summary, "OFAC SDN %s match, score %.3f, how=%s — review before acting",
           conf ? conf : "?", cJSON_GetNumberValue(cJSON_GetObjectItem(m, "score")),
           cJSON_GetStringValue(cJSON_GetObjectItem(m, "how")) ?
             cJSON_GetStringValue(cJSON_GetObjectItem(m, "how")) : "?");
  intel_item it = {0};
  it.remote_key = key;
  it.title = title;
  it.summary = summary;
  it.link = cJSON_GetStringValue(cJSON_GetObjectItem(sdn, "url"));
  it.lang = "en";
  it.record_type = rtype;
  it.properties_json = pj;
  it.tags_json = "[\"sanctions\",\"ofac\",\"lead\"]";
  int rc = sink->emit(sink, &it);
  free(pj);
  return rc >= 0;
}

static int run_screen(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return 0;
  int st = 0; const char *err = NULL;
  cJSON *r = sanctions_search(ctx->entity, NULL, 100, &st, &err);
  if (!r) {
    fprintf(stderr, "[world-sanctions-screen] %s\n", err ? err : "failed");
    return st == 400 ? 0 : -1;           /* bad input is no lookup; no list is a failure */
  }
  int n = 0;
  const cJSON *m;
  cJSON_ArrayForEach(m, cJSON_GetObjectItem(r, "matches"))
    n += emit_lead(sink, m, "sanctions-lead", ctx->entity);
  fprintf(stderr, "[world-sanctions-screen] total=%d emitted=%d\n",
          (int)cJSON_GetNumberValue(cJSON_GetObjectItem(r, "total")), n);
  cJSON_Delete(r);
  return 0;
}

static int run_crosscheck(const source_ctx *ctx, intel_sink *sink) {
  int st = 0; const char *err = NULL;
  cJSON *r = sanctions_crosscheck(ctx->db, NULL, 0.92, NULL, 7, &st, &err);
  if (!r) { fprintf(stderr, "[world-sanctions-crosscheck] %s\n", err ? err : "failed"); return -1; }
  int n = 0;
  const cJSON *m;
  cJSON_ArrayForEach(m, cJSON_GetObjectItem(r, "matches"))
    n += emit_lead(sink, m, "sanctions-crosscheck-lead", NULL);
  char *chk = cJSON_PrintUnformatted(cJSON_GetObjectItem(r, "checked"));
  fprintf(stderr, "[world-sanctions-crosscheck] checked=%s matches=%d\n", chk ? chk : "{}", n);
  free(chk);
  cJSON_Delete(r);
  return 0;
}

static const source_def world_sdn_list_def = {
  .id = "world-opensanctions-ofac-sdn", .collector = "sanctions",
  .name = "OpenSanctions — US OFAC SDN targets (full list)",
  .name_ja = "OpenSanctions 米OFAC SDN 制裁対象(全件)",
  .update_interval_sec = 86400, .run = run_list,
  .category = "government", .type = "dataset", .url = SANCTIONS_SDN_URL,
  .description = "Every OFAC SDN target (persons, organisations, vessels, aircraft) with "
    "aliases, identifiers (IMO/MMSI), countries and programmes, from OpenSanctions' "
    "targets.simple.csv. Also refreshes the engine's SDN screen.",
  .license = "CC BY-NC 4.0 (non-commercial; attribution required) — OpenSanctions; "
    "underlying data US Treasury OFAC (public domain)",
  .free_tier = 1,
};
REGISTER_SOURCE(world_sdn_list_def)

static const source_def world_sanctions_screen_def = {
  .id = "world-sanctions-screen", .collector = "sanctions",
  .name = "OFAC SDN screen (name / IMO / MMSI)",
  .name_ja = "OFAC SDN 照合(名前・IMO・MMSI)",
  .update_interval_sec = 0, .run = run_screen,
  .category = "investigation", .type = "api", .url = SANCTIONS_SDN_URL,
  .description = "Screens a person, company, vessel name, IMO or MMSI against the OFAC SDN "
    "list: exact, fuzzy (legal-form words aside) and substring matches, each with a "
    "confidence tier (identifier > exact > strong > possible). Leads for review, not findings.",
  .license = "CC BY-NC 4.0 — OpenSanctions",
  .free_tier = 1,
  .kind = SOURCE_KIND_PIVOT,
  .accepts = "person,company,vessel,aircraft",
};
REGISTER_SOURCE(world_sanctions_screen_def)

static const source_def world_sanctions_xc_def = {
  .id = "world-sanctions-crosscheck", .collector = "sanctions",
  .name = "OFAC SDN cross-check of stored vessels and EDINET filers",
  .name_ja = "保存済み船舶・EDINET提出者の OFAC SDN 照合",
  .update_interval_sec = 6 * 3600, .run = run_crosscheck,
  .category = "investigation", .type = "api", .url = "internal://sanctions/crosscheck",
  .description = "Screens the AIS vessels (unified-ais-ships layer: name, IMO, MMSI) and "
    "EDINET filer names stored in the last 7 days against the OFAC SDN list (score >= 0.92 "
    "or identifier). Vessels matched on name alone are always 'possible'.",
  .license = "CC BY-NC 4.0 — OpenSanctions",
  .free_tier = 1,
};
REGISTER_SOURCE(world_sanctions_xc_def)
