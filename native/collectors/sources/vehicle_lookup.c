/* collectors/osint/sources/vehicle_lookup.c
 * OSINT service — VEHICLE_LOOKUP. Canonical SERVICE = VEHICLE_LOOKUP
 * (dispatcher row {SERVICE_VEHICLE_LOOKUP, handle_vehicle_lookup,
 * "VEHICLE_LOOKUP", true}; LICENSE_PLATE_LOOKUP is a separate handler/source).
 * On-demand (interval 0); ctx->entity = a 17-char VIN or a license plate. No
 * key (NHTSA vPIC/recalls public).
 *
 * PER-RECORD EMIT (VIN branch only): validates the VIN locally
 * (transliteration + position-9 check digit, WMI/VDS/VIS split, model-year
 * code), decodes via NHTSA vPIC (vpic.nhtsa.dot.gov decodevinvalues) and emits
 * ONE intel_item for the decoded VIN (body = real Make/Model/Year/etc). When
 * Make/Model/ModelYear decode, queries NHTSA recalls (api.nhtsa.gov
 * recallsByVehicle) and emits ONE intel_item per recall campaign. VIN decode
 * failure → emits nothing. License-plate branch: no real fetch is available →
 * emits nothing (honest empty — no static source-link descriptors).
 * Since 2026-12-07 also "<year> <make> <model>", and complaints beside
 * recalls — see the NHTSA block below. */
#include "lib/jocore.h"
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

static const int VINW[] = {8,7,6,5,4,3,2,10,0,9,8,7,6,5,4,3,2};

static int vin_val(char c) {
  c = (char)toupper((unsigned char)c);
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'H') return c - 'A' + 1;
  if (c == 'J') return 1;
  if (c == 'K') return 2;
  if (c >= 'L' && c <= 'N') return c - 'L' + 3;
  if (c == 'P') return 7;
  if (c == 'R') return 9;
  if (c >= 'S' && c <= 'Z') return c - 'S' + 2;
  return -1;
}

/* Local VIN validation → object added into the decoded-VIN body. NULL if the
 * VIN format is invalid (no character set check failures returned to caller via
 * *ok). */
static cJSON *validate_vin(const char *vin, int *ok) {
  *ok = 0;
  cJSON *r = cJSON_CreateObject();
  cJSON_AddStringToObject(r, "vin", vin);
  size_t len = strlen(vin);
  if (len != 17) { cJSON_Delete(r); return NULL; }
  for (int i = 0; i < 17; i++) {
    char c = (char)toupper((unsigned char)vin[i]);
    if (c == 'I' || c == 'O' || c == 'Q' || !isalnum((unsigned char)c)) {
      cJSON_Delete(r); return NULL;
    }
  }
  cJSON_AddBoolToObject(r, "valid_format", 1);
  int sum = 0;
  for (int i = 0; i < 17; i++) {
    int v = vin_val(vin[i]);
    if (v < 0) { cJSON_Delete(r); return NULL; }
    sum += v * VINW[i];
  }
  int chk = sum % 11;
  char exp = (chk == 10) ? 'X' : (char)('0' + chk);
  char act = (char)toupper((unsigned char)vin[8]);
  cJSON_AddBoolToObject(r, "check_digit_valid", act == exp);
  char wmi[4]; strncpy(wmi, vin, 3); wmi[3] = 0; cJSON_AddStringToObject(r, "wmi", wmi);
  char vds[7]; strncpy(vds, vin + 3, 6); vds[6] = 0; cJSON_AddStringToObject(r, "vds", vds);
  char vis[9]; strncpy(vis, vin + 9, 8); vis[8] = 0; cJSON_AddStringToObject(r, "vis", vis);
  /* Position 10: the model-year code, a 30-year cycle (1980 = A … 2009 = 9,
   * 2010 = A again; I, O, Q, U, Z and 0 are never used). The port mapped
   * S..Y as one run, so V (1997/2027) came out 1998. Both cycles are given:
   * the code alone cannot tell 1997 from 2027; vPIC's ModelYear decides. */
  static const char MYC[] = "ABCDEFGHJKLMNPRSTVWXY123456789";
  char yc = (char)toupper((unsigned char)vin[9]);
  const char *pos = strchr(MYC, yc);
  if (pos && yc) {
    cJSON *cand = cJSON_CreateArray();
    cJSON_AddItemToArray(cand, cJSON_CreateNumber(1980 + (int)(pos - MYC)));
    cJSON_AddItemToArray(cand, cJSON_CreateNumber(2010 + (int)(pos - MYC)));
    cJSON_AddItemToObject(r, "model_year_code_candidates", cand);
  }
  *ok = 1;
  return r;
}

/* ---- NHTSA (vPIC decode, model check, recalls, complaints) --------------
 *
 * AUDIT + NHTSA, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv).
 * The OSINTsaas port decoded a VIN and listed recalls, and it had four
 * defects: it kept 21 of vPIC's ~140 decode fields (rule 2); it read the
 * recall's "Conequence" — NHTSA spells it "Consequence" — so no recall ever
 * carried its consequence; every failure returned 0 ("no such vehicle, no
 * recalls"); and the model-year code table skipped V and mapped S..Y as one
 * run (V came out 1998, not 1997).
 *
 * MAKE + MODEL + YEAR. NHTSA's recall and complaint APIs take make, model and
 * model year as three parameters, and they do not validate them: a misspelt
 * model answers HTTP 200 {"Count":0,"results":[]} — "no recalls" for a car
 * that has eleven. So a free-text vehicle ("2020 Ford F-150") is CHAINED:
 *   1. split off the year (1949-2049) and try the make as the first one or two
 *      words (vPIC's make search is a substring match — "ford" also returns
 *      AFFORDABLE ALUMINUM — so the make must equal Make_Name);
 *   2. ask vPIC GetModelsForMakeYear for that make and year and accept the
 *      rest of the text only if it equals a Model_Name (case and punctuation
 *      folded: "f150" = "F-150");
 *   3. only then ask recalls and complaints with vPIC's own spellings.
 * A vehicle vPIC does not know is not asked about at all, and nothing is
 * stored for it: the answer would be an unverifiable zero. A VIN skips 1-2:
 * the decode supplies make, model and year. Each hop is a request a
 * hand-written collector makes in sequence, which is how this tree handles a
 * multi-step lookup (hpengine has detail hops, not chaining from parsed
 * parts). Pinned by tests/unit/test_vehicle_lookup.c. */

static int fold_eq(const char *a, const char *b) {
  /* case-insensitive, ignoring everything that is not a letter or digit */
  for (;;) {
    while (*a && !isalnum((unsigned char)*a)) a++;
    while (*b && !isalnum((unsigned char)*b)) b++;
    if (!*a || !*b) return !*a && !*b;
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    a++; b++;
  }
}

/* GET → parsed JSON; *st = HTTP status (0 = no answer). */
static cJSON *nhtsa_get(const source_ctx *ctx, const char *url, const char *tag, long *st) {
  const char *hdrs[] = { "Accept: application/json", NULL };
  char *body = jo_get_st(ctx, url, hdrs, tag, st);
  if (!body) return NULL;
  cJSON *j = cJSON_Parse(body);
  free(body);
  return j;
}

/* Decode a VIN via vPIC decodevinvalues: the whole decode object (every
 * non-empty field), or NULL. *failed = 1 when vPIC did not answer. */
static cJSON *decode_vin_nhtsa(const source_ctx *ctx, const char *vin, const char *tag,
                               int *failed) {
  char url[256];
  snprintf(url, sizeof url,
    "https://vpic.nhtsa.dot.gov/api/vehicles/decodevinvalues/%s?format=json", vin);
  long st = 0;
  cJSON *j = nhtsa_get(ctx, url, tag, &st);
  *failed = j == NULL;
  if (!j) return NULL;
  cJSON *vi = NULL;
  const cJSON *res = cJSON_GetObjectItem(j, "Results");
  const cJSON *v = cJSON_IsArray(res) ? cJSON_GetArrayItem(res, 0) : NULL;  /* exhaustive-ok: vPIC returns one decode per VIN */
  if (v) {
    vi = cJSON_CreateObject();
    const cJSON *f;
    cJSON_ArrayForEach(f, v)
      if (cJSON_IsString(f) && f->string && f->valuestring[0] &&
          strcmp(f->valuestring, "Not Applicable") != 0)
        cJSON_AddStringToObject(vi, f->string, f->valuestring);
    const char *mk = jo_sv(vi, "Make");
    if (cJSON_GetArraySize(vi) == 0 || !mk) { cJSON_Delete(vi); vi = NULL; }
  }
  cJSON_Delete(j);
  return vi;
}

/* One record per item of an NHTSA results list (recalls or complaints).
 * Returns records emitted, or -1 when the API did not answer. */
static int emit_nhtsa_list(const source_ctx *ctx, intel_sink *sink, const char *svc,
                           const char *kind, const char *mk, const char *md,
                           const char *yr) {
  char em[256], emd[256], url[700];
  jo_uri_encode_buf(mk, em, sizeof em);
  jo_uri_encode_buf(md, emd, sizeof emd);
  int recall = !strcmp(kind, "recall");
  snprintf(url, sizeof url, recall
    ? "https://api.nhtsa.gov/recalls/recallsByVehicle?make=%s&model=%s&modelYear=%s"
    : "https://api.nhtsa.gov/complaints/complaintsByVehicle?make=%s&model=%s&modelYear=%s",
    em, emd, yr);
  long st = 0;
  cJSON *j = nhtsa_get(ctx, url, svc, &st);
  if (!j) return -1;
  int emitted = 0;
  const cJSON *res = cJSON_GetObjectItem(j, "results"), *rec;
  cJSON_ArrayForEach(rec, res) {
    const char *id = recall ? jo_sv(rec, "NHTSACampaignNumber") : NULL;
    char idbuf[32] = "";
    const cJSON *odi = recall ? NULL : cJSON_GetObjectItem(rec, "odiNumber");
    if (cJSON_IsNumber(odi)) { snprintf(idbuf, sizeof idbuf, "%.0f", odi->valuedouble); id = idbuf; }
    if (!id) continue;
    const char *comp = recall ? jo_sv(rec, "Component") : jo_sv(rec, "components");
    cJSON *data = cJSON_Duplicate(rec, 1);              /* the whole item (rule 2) */
    cJSON_AddStringToObject(data, "source", recall ? "NHTSA Recalls" : "NHTSA Complaints");
    cJSON_AddStringToObject(data, "vehicle_make", mk);
    cJSON_AddStringToObject(data, "vehicle_model", md);
    cJSON_AddStringToObject(data, "vehicle_model_year", yr);
    char *bj = cJSON_PrintUnformatted(data);
    cJSON_Delete(data);
    cJSON *props = cJSON_CreateObject();
    cJSON_AddStringToObject(props, "service", svc);
    cJSON_AddStringToObject(props, "record", kind);
    cJSON_AddStringToObject(props, recall ? "campaign_number" : "odi_number", id);
    jo_props_absorb(props, bj);
    char *pj = cJSON_PrintUnformatted(props);
    cJSON_Delete(props);
    char rk[160], title[400], tags[96], link[200] = "";
    snprintf(rk, sizeof rk, "%s:%s", recall ? "recall" : "complaint", id);
    snprintf(title, sizeof title, "%s %s — %s %s %s — %.200s", recall ? "Recall" : "Complaint",
             id, yr, mk, md, comp ? comp : "vehicle");
    snprintf(tags, sizeof tags, "[\"osint-search\",\"%s\",\"%s\"]", svc, kind);
    if (recall) snprintf(link, sizeof link, "https://www.nhtsa.gov/recalls?nhtsaId=%s", id);
    intel_item it = {0};
    it.remote_key = rk; it.title = title; it.body = bj;
    it.summary = comp ? comp : kind;
    it.link = link[0] ? link : NULL;
    it.published_at = recall ? jo_sv(rec, "ReportReceivedDate") : jo_sv(rec, "dateComplaintFiled");
    it.record_type = "osint_service_result";
    it.properties_json = pj; it.tags_json = tags;
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(bj); free(pj);
  }
  cJSON_Delete(j);
  return emitted;
}

/* Parse "<year> <make…> <model…>" in any order of year: the year is the one
 * token of four digits in 1949..2049; the rest, in order, is make + model.
 * Returns 1 and fills year/words/nwords when there is a year and at least
 * two other words. */
#define VEH_MAX_WORDS 8
static int parse_ymm(const char *q, char *year, size_t ycap,
                     char words[][64], int *nwords) {
  char buf[256];
  *nwords = 0; year[0] = 0;
  /* A query or a word too long for its buffer is not cut to fit: a cut make or
   * model is a name nobody typed. Neither is a year/make/model shape. */
  if (strlen(q) >= sizeof buf) return 0;
  snprintf(buf, sizeof buf, "%s", q);
  char *save = NULL;
  for (char *t = strtok_r(buf, " \t,/", &save); t; t = strtok_r(NULL, " \t,/", &save)) {
    size_t n = strlen(t);
    if (n >= 64) return 0;
    if (n == 4 && isdigit((unsigned char)t[0]) && isdigit((unsigned char)t[1]) &&
        isdigit((unsigned char)t[2]) && isdigit((unsigned char)t[3]) && !year[0]) {
      int y = atoi(t);
      if (y >= 1949 && y <= 2049) { snprintf(year, ycap, "%s", t); continue; }
    }
    if (*nwords >= VEH_MAX_WORDS) return 0;
    snprintf(words[(*nwords)++], 64, "%s", t);
  }
  return year[0] && *nwords >= 2;
}

/* Join words[a..b) with single spaces. The words are strtok pieces of
 * parse_ymm's 256-byte copy of the query, each separated there by at least
 * one byte, so their join is at most 255 bytes: an `out` of VEH_JOIN_CAP holds
 * every join whole. (It used to be 200, and a long model was cut, so vPIC was
 * asked about a model nobody typed and answered "no such model".) The `%.63s`
 * is the 64-byte word slot itself and never cuts; it tells
 * -Wformat-truncation the bound the 2-D array hides. Returns -1 if a join
 * would not fit, so a cut name is never sent. */
#define VEH_JOIN_CAP 256
static int join_words(char words[][64], int a, int b, char *out, size_t cap) {
  out[0] = 0;
  size_t u = 0;
  for (int i = a; i < b; i++) {
    int w = snprintf(out + u, cap - u, "%s%.63s", i > a ? " " : "", words[i]);
    if (w < 0 || (size_t)w >= cap - u) return -1;
    u += (size_t)w;
  }
  return 0;
}

/* Step 1-2: ask vPIC which models `make` had in `year`, and find `model`
 * among them. On a match fills the vPIC spellings and returns 1; 0 when vPIC
 * answered and has no such make/model; -1 when vPIC did not answer. */
static int vpic_match_model(const source_ctx *ctx, const char *svc, const char *make,
                            const char *model, const char *year,
                            char *mk_out, size_t mkcap, char *md_out, size_t mdcap,
                            cJSON **match_out) {
  /* `make` is a VEH_JOIN_CAP join; each byte encodes to at most three, so the
   * encoded make and the URL around it fit whole (em[200] used to cut a long
   * make and ask vPIC about another one). */
  char em[3 * VEH_JOIN_CAP + 1], url[3 * VEH_JOIN_CAP + 160];
  jo_uri_encode_buf(make, em, sizeof em);
  snprintf(url, sizeof url,
    "https://vpic.nhtsa.dot.gov/api/vehicles/GetModelsForMakeYear/make/%s/modelyear/%s?format=json",
    em, year);
  long st = 0;
  cJSON *j = nhtsa_get(ctx, url, svc, &st);
  if (!j) return -1;
  int found = 0;
  const cJSON *res = cJSON_GetObjectItem(j, "Results"), *r;
  cJSON_ArrayForEach(r, res) {
    const char *mn = jo_sv(r, "Make_Name"), *md = jo_sv(r, "Model_Name");
    if (!mn || !md || !fold_eq(mn, make) || !fold_eq(md, model)) continue;
    snprintf(mk_out, mkcap, "%s", mn);
    snprintf(md_out, mdcap, "%s", md);
    if (match_out) *match_out = cJSON_Duplicate(r, 1);
    found = 1;
    break;
  }
  cJSON_Delete(j);
  return found;
}

static int emit_vehicle_record(intel_sink *sink, const char *svc, const char *rk,
                               const char *title, const char *summary, cJSON *data) {
  char *bj = cJSON_PrintUnformatted(data);
  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", svc);
  cJSON_AddStringToObject(props, "record", "vehicle");
  jo_props_absorb(props, bj);
  char *pj = cJSON_PrintUnformatted(props);
  cJSON_Delete(props);
  char tags[96]; snprintf(tags, sizeof tags, "[\"osint-search\",\"%s\"]", svc);
  intel_item it = {0};
  it.remote_key = rk; it.title = title; it.body = bj; it.summary = summary;
  it.record_type = "osint_service_result"; it.properties_json = pj; it.tags_json = tags;
  int rc = sink->emit(sink, &it);
  free(bj); free(pj);
  return rc >= 0 ? 1 : 0;
}

/* What a run stores: VEHICLE_LOOKUP all three; NHTSA_RECALLS_VEHICLE and
 * NHTSA_COMPLAINTS one list each (see their defs at the end). */
#define NH_VEHICLE   1
#define NH_RECALL    2
#define NH_COMPLAINT 4
#define NH_ALL       (NH_VEHICLE | NH_RECALL | NH_COMPLAINT)

/* Recalls and/or complaints for a verified make/model/year. Folds into n/failed. */
static void nhtsa_lists(const source_ctx *ctx, intel_sink *sink, const char *svc,
                        const char *mk, const char *md, const char *yr, int mask,
                        int *n, int *failed) {
  if (mask & NH_RECALL)
    jo_acc(emit_nhtsa_list(ctx, sink, svc, "recall", mk, md, yr), n, failed);
  if (mask & NH_COMPLAINT)
    jo_acc(emit_nhtsa_list(ctx, sink, svc, "complaint", mk, md, yr), n, failed);
}
static void recalls_and_complaints(const source_ctx *ctx, intel_sink *sink, const char *svc,
                                   const char *mk, const char *md, const char *yr,
                                   int *n, int *failed) {
  nhtsa_lists(ctx, sink, svc, mk, md, yr, NH_RECALL | NH_COMPLAINT, n, failed);
}

/* "2020 Ford F-150" → vPIC-verified make/model → recalls + complaints. */
static int run_ymm_mask(const source_ctx *ctx, intel_sink *sink, const char *svc,
                        const char *q, int mask);
static int run_ymm(const source_ctx *ctx, intel_sink *sink, const char *svc, const char *q) {
  return run_ymm_mask(ctx, sink, svc, q, NH_ALL);
}
static int run_ymm_mask(const source_ctx *ctx, intel_sink *sink, const char *svc,
                        const char *q, int mask) {
  char year[8], words[VEH_MAX_WORDS][64];
  int nw = 0;
  if (!parse_ymm(q, year, sizeof year, words, &nw)) return 0;   /* not this shape */
  char make[VEH_JOIN_CAP], model[VEH_JOIN_CAP], mk[128], md[128];
  int vpic_failed = 0;
  cJSON *match = NULL;
  int hit = 0;
  /* the make is the first one or two words ("Land Rover", "Alfa Romeo") */
  for (int k = 1; k <= 2 && k < nw && !hit; k++) {
    if (join_words(words, 0, k, make, sizeof make) < 0 ||
        join_words(words, k, nw, model, sizeof model) < 0) continue;
    int r = vpic_match_model(ctx, svc, make, model, year, mk, sizeof mk, md, sizeof md, &match);
    if (r < 0) vpic_failed = 1;
    else if (r > 0) hit = 1;
  }
  if (!hit) {
    fprintf(stderr, "[%s] vPIC lists no model '%s' for that make in %s — not asked\n",
            svc, q, year);
    return vpic_failed ? -1 : 0;
  }
  int n = 0, failed = 0;
  if (mask & NH_VEHICLE) {
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "source", "NHTSA vPIC");
    cJSON_AddStringToObject(data, "query", q);
    cJSON_AddStringToObject(data, "make", mk);
    cJSON_AddStringToObject(data, "model", md);
    cJSON_AddStringToObject(data, "model_year", year);
    cJSON_AddItemToObject(data, "vpic_model", match);
    char rk[300], title[320];
    snprintf(rk, sizeof rk, "ymm:%s:%s:%s", year, mk, md);
    snprintf(title, sizeof title, "%s %s %s", year, mk, md);
    n += emit_vehicle_record(sink, svc, rk, title, "vehicle model (NHTSA vPIC)", data);
    cJSON_Delete(data);
  } else cJSON_Delete(match);
  nhtsa_lists(ctx, sink, svc, mk, md, year, mask, &n, &failed);
  /* the one list this row is for did not answer: a refused fetch, not "none" */
  return (failed && n == 0) ? -1 : 0;
}

/* VIN → decode (→ recalls + complaints when `chain`). Exposed for NHTSA_VIN
 * (vehicles_world.c), which ran a second copy of the decode. */
int jo_vin_decode_run(const source_ctx *ctx, intel_sink *sink, const char *svc, int chain) {
  const char *q = ctx->entity;
  if (!q || !*q) return 0;
  size_t len = strlen(q);
  cJSON *validation = NULL;
  if (len == 17) {
    int ok = 0;
    validation = validate_vin(q, &ok);
    if (!ok) { if (validation) cJSON_Delete(validation); return 0; }
  } else {
    /* vPIC decodes a partial VIN (NHTSA_VIN accepted 5..16); VEHICLE_LOOKUP's
     * other shapes are handled by the caller */
    if (len < 5) return 0;
    for (const char *p = q; *p; p++) if (!isalnum((unsigned char)*p)) return 0;
  }
  int failed_decode = 0;
  cJSON *vi = decode_vin_nhtsa(ctx, q, svc, &failed_decode);
  if (!vi) { if (validation) cJSON_Delete(validation); return failed_decode ? -1 : 0; }

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "vin", q);
  cJSON_AddStringToObject(data, "source", "NHTSA vPIC");
  cJSON_AddItemToObject(data, "vehicle_info", cJSON_Duplicate(vi, 1));
  if (validation) cJSON_AddItemToObject(data, "vin_validation", validation); /* adopted */
  const char *mk = jo_sv(vi, "Make"), *md = jo_sv(vi, "Model"), *yr = jo_sv(vi, "ModelYear");
  char ttl[320];
  snprintf(ttl, sizeof ttl, "%s %s %s — %s", yr ? yr : "", mk ? mk : "", md ? md : "", q);
  /* NHTSA_VIN keyed its record on the bare VIN; keep that key under its id. */
  char rk[64]; snprintf(rk, sizeof rk, strcmp(svc, "NHTSA_VIN") ? "vin:%s" : "%s", q);
  int n = emit_vehicle_record(sink, svc, rk, ttl, "VIN decode", data);
  cJSON_Delete(data);
  int failed = 0;
  if (chain && mk && md && yr) recalls_and_complaints(ctx, sink, svc, mk, md, yr, &n, &failed);
  cJSON_Delete(vi);
  return 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *q = ctx->entity;
  if (!q || !*q) return 0;
  /* A 17-character VIN, else a "<year> <make> <model>" vehicle. License
   * plates have no public source here (LICENSE_PLATE_LOOKUP is keyed). */
  if (strlen(q) == 17 && !strchr(q, ' ')) return jo_vin_decode_run(ctx, sink, "VEHICLE_LOOKUP", 1);
  return run_ymm(ctx, sink, "VEHICLE_LOOKUP", q);
}

static const source_def vehicle_lookup_def = {
  .id = "VEHICLE_LOOKUP", .collector = "osint_" "transport",
  .name = "Vehicle Lookup", .name_ja = "車両照会",
  .update_interval_sec = 0, .run = run,
  .category = "transport", .type = "api",
  .url = "internal://osint/vehicle-lookup",
  .description = "Decode a VIN, or verify a year/make/model with NHTSA vPIC, then "
                 "list that vehicle's NHTSA safety recalls and consumer complaints.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(vehicle_lookup_def)

/* ---- NHTSA_RECALLS_VEHICLE and NHTSA_COMPLAINTS (2026-12-09) -------------
 * These were hpengine rows in hp3b19_northam.c whose URL froze
 * `model=f-150&modelYear=2020` and put only the make in a token, so any make
 * asked about came back as that make's 2020 F-150 (Ford's eleven recalls for
 * "ford"; an empty 200 for "toyota", read as "no recalls"). hpengine cannot
 * split "<year> <make> <model>" into three parameters, and a split would not
 * be enough anyway: NHTSA answers a misspelt model with an empty 200, so the
 * model has to be checked against vPIC first. They run VEHICLE_LOOKUP's chain
 * (year/make/model, vPIC model match, then the one list each row is for) and
 * keep their ids, so nothing registered was removed (rule 1b). A VIN is
 * decoded for its make/model/year and that one list is asked; a bare make,
 * which is all the old rows took, is not a vehicle and is not asked.
 * Pinned by tests/unit/test_vehicle_lookup.c. */
static int run_one_list(const source_ctx *ctx, intel_sink *sink, const char *svc, int mask) {
  const char *q = ctx->entity;
  if (!q || !*q) return 0;
  if (strlen(q) == 17 && !strchr(q, ' ')) {
    int ok = 0;
    cJSON *v = validate_vin(q, &ok);
    if (v) cJSON_Delete(v);
    if (!ok) return 0;
    int dfail = 0;
    cJSON *vi = decode_vin_nhtsa(ctx, q, svc, &dfail);
    if (!vi) return dfail ? -1 : 0;
    const char *mk = jo_sv(vi, "Make"), *md = jo_sv(vi, "Model"), *yr = jo_sv(vi, "ModelYear");
    int n = 0, failed = 0;
    if (mk && md && yr) nhtsa_lists(ctx, sink, svc, mk, md, yr, mask, &n, &failed);
    cJSON_Delete(vi);
    return (failed && n == 0) ? -1 : 0;
  }
  return run_ymm_mask(ctx, sink, svc, q, mask);
}
static int run_recalls(const source_ctx *ctx, intel_sink *sink) {
  return run_one_list(ctx, sink, "NHTSA_RECALLS_VEHICLE", NH_RECALL);
}
static int run_complaints(const source_ctx *ctx, intel_sink *sink) {
  return run_one_list(ctx, sink, "NHTSA_COMPLAINTS", NH_COMPLAINT);
}

static const source_def nhtsa_recalls_vehicle_def = {
  .id = "NHTSA_RECALLS_VEHICLE", .collector = "osint_" "transport",
  .name = "NHTSA — vehicle safety recalls", .name_ja = "NHTSA 車両リコール",
  .update_interval_sec = 0, .run = run_recalls,
  .category = "transport", .type = "api",
  .url = "https://api.nhtsa.gov/recalls/recallsByVehicle",
  .description = "Safety recalls for a vehicle (\"2020 Ford F-150\" or a VIN), with the "
    "NHTSA campaign number, the manufacturer's own campaign number, the component "
    "affected, the defect summary, the consequence and the remedy. The model is "
    "checked against NHTSA vPIC for that make and year before it is asked.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(nhtsa_recalls_vehicle_def)

static const source_def nhtsa_complaints_def = {
  .id = "NHTSA_COMPLAINTS", .collector = "osint_" "transport",
  .name = "NHTSA — consumer safety complaints", .name_ja = "NHTSA 消費者苦情",
  .update_interval_sec = 0, .run = run_complaints,
  .category = "transport", .type = "api",
  .url = "https://api.nhtsa.gov/complaints/complaintsByVehicle",
  .description = "Consumer-filed safety complaints for a vehicle (\"2020 Ford F-150\" or "
    "a VIN) with the incident date, the component, whether a crash, fire or injury "
    "occurred, and the narrative. The model is checked against NHTSA vPIC for that "
    "make and year before it is asked.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(nhtsa_complaints_def)
