/* core/country_risk.c — see country_risk.h. */
#include "country_risk.h"
#include "countrygeo.h"
#include "../third_party/sqlite3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *key, *label, *scale, *source_id, *match;
} cr_ind;

/* `match` is the publisher's own indicator id. */
static const cr_ind IND[] = {
  { "inform_risk",          "INFORM Risk",                         "0-10, higher = more risk",  "inform-risk-latest", "INFORM" },
  { "inform_hazard",        "INFORM Hazard & Exposure",            "0-10, higher = more risk",  "inform-risk-latest", "HA" },
  { "inform_vulnerability", "INFORM Vulnerability",                "0-10, higher = more risk",  "inform-risk-latest", "VU" },
  { "inform_coping",        "INFORM Lack of Coping Capacity",      "0-10, higher = more risk",  "inform-risk-latest", "CC" },
  { "wgi_voice",            "WGI Voice and Accountability",        "approx. -2.5..+2.5, higher = stronger governance", "wb-wgi-governance", "GOV_WGI_VA.EST" },
  { "wgi_stability",        "WGI Political Stability and Absence of Violence/Terrorism", "approx. -2.5..+2.5, higher = more stable", "wb-wgi-governance", "GOV_WGI_PV.EST" },
  { "wgi_effectiveness",    "WGI Government Effectiveness",        "approx. -2.5..+2.5, higher = stronger governance", "wb-wgi-governance", "GOV_WGI_GE.EST" },
  { "wgi_regulatory",       "WGI Regulatory Quality",              "approx. -2.5..+2.5, higher = stronger governance", "wb-wgi-governance", "GOV_WGI_RQ.EST" },
  { "wgi_rule_of_law",      "WGI Rule of Law",                     "approx. -2.5..+2.5, higher = stronger governance", "wb-wgi-governance", "GOV_WGI_RL.EST" },
  { "wgi_corruption",       "WGI Control of Corruption",           "approx. -2.5..+2.5, higher = stronger governance", "wb-wgi-governance", "GOV_WGI_CC.EST" },
  { "us_advisory_level",    "U.S. travel advisory level",          "1 normal precautions .. 4 do not travel", "us-state-travel-advisories", "level" },
  { "mofa_risk_level",      "Japan MOFA risk level (危険情報)",    "highest level the newest notice flags: 1 exercise caution .. 4 evacuate; 0 = flags none", "JO40_JPNAT_MOFA_OVERSEAS_SAFETY_ALL", "riskLevel" },
};
#define NIND ((int)(sizeof IND / sizeof IND[0]))

typedef struct { int have; double v; char asof[64], pub[40], uid[200], extra[300]; } cr_val;

static int ind_index(const char *source_id, const char *match) {
  for (int i = 0; i < NIND; i++)
    if (!strcmp(IND[i].source_id, source_id) && !strcmp(IND[i].match, match)) return i;
  return -1;
}

static int cc_index(const char *cc) {
  if (!cc || !cc[0]) return -1;
  int n = countrygeo_count();
  for (int i = 0; i < n; i++) if (!strcmp(countrygeo_cc_at(i), cc)) return i;
  return -1;
}

#define COL(i) ((const char *)sqlite3_column_text(s, i))

/* Keep the newer reading: `order` is the publisher's own ordering key
 * (INFORM edition publication date, WGI year, advisory update time). */
static void keep(cr_val *slot, double v, const char *order, const char *asof,
                 const char *pub, const char *uid, const char *extra) {
  if (slot->have && strcmp(order ? order : "", slot->pub) <= 0) return;
  slot->have = 1;
  slot->v = v;
  snprintf(slot->asof, sizeof slot->asof, "%s", asof ? asof : "");
  snprintf(slot->pub, sizeof slot->pub, "%s", order ? order : "");
  snprintf(slot->uid, sizeof slot->uid, "%s", uid ? uid : "");
  snprintf(slot->extra, sizeof slot->extra, "%s", extra ? extra : "");
  (void)pub;
}

/* ── calling code -> ISO 3166 alpha-2, from stored GeoNames countryInfo ── */
typedef struct { char digits[12]; char iso[3]; } cr_phone;

/* GeoNames `phone` spellings: "81", "1-684", "1-809 and 1-829", "+44". Every
 * code is reduced to its digits. */
static int cr_phone_load(db_handle *db, cr_phone **out) {
  *out = NULL;
  int n = 0, cap = 0;
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h,
      "SELECT json_extract(properties,'$.iso'), json_extract(properties,'$.phone')"
      " FROM intel_items WHERE source_id='world-geonames-places' AND record_type='geonames-country'",
      -1, &s, NULL) != SQLITE_OK) { sqlite3_finalize(s); return 0; }
  while (sqlite3_step(s) == SQLITE_ROW) {
    const char *iso = COL(0), *ph = COL(1);
    if (!iso || strlen(iso) != 2 || !ph) continue;
    const char *p = ph;
    while (*p) {
      char d[12]; int k = 0;
      while (*p && !(*p >= '0' && *p <= '9') && strncmp(p, " and ", 5) && *p != ',') p++;
      while (*p && ((*p >= '0' && *p <= '9') || *p == '-')) {
        if (*p != '-' && k < (int)sizeof d - 1) d[k++] = *p;
        p++;
      }
      d[k] = 0;
      if (k > 0) {
        if (n == cap) {
          cap = cap ? cap * 2 : 512;
          cr_phone *nv = realloc(*out, (size_t)cap * sizeof *nv);
          if (!nv) break;
          *out = nv;
        }
        snprintf((*out)[n].digits, sizeof (*out)[n].digits, "%s", d);
        snprintf((*out)[n].iso, sizeof (*out)[n].iso, "%s", iso);
        n++;
      }
      if (!strncmp(p, " and ", 5)) p += 5;
      else if (*p) p++;
    }
  }
  sqlite3_finalize(s);
  return n;
}

/* The ONE country whose code is exactly `code`'s digits (leading zeros
 * dropped: MOFA pads to four). 1 = mapped, 0 = no country, 2 = shared. */
static int cr_phone_lookup(const cr_phone *t, int n, const char *code, char iso[3]) {
  if (!code) return 0;
  while (*code == '0') code++;
  if (!*code) return 0;
  int hits = 0;
  for (int i = 0; i < n; i++)
    if (!strcmp(t[i].digits, code)) {
      if (hits && !strcmp(iso, t[i].iso)) continue;
      if (!hits) snprintf(iso, 3, "%s", t[i].iso);
      hits++;
    }
  return hits == 0 ? 0 : hits == 1 ? 1 : 2;
}

cJSON *cr_build(db_handle *db, cr_stats *st) {
  cr_stats S = {0};
  if (!db || !db->h) return NULL;
  int nc = countrygeo_count();
  cr_val *t = calloc((size_t)nc * NIND, sizeof *t);
  if (!t) return NULL;
  sqlite3_stmt *s = NULL;

  /* INFORM: the four headline indicators of the newest stored edition. */
  if (sqlite3_prepare_v2(db->h,
      "SELECT uid, json_extract(properties,'$.country_iso2'),"
      " json_extract(properties,'$.IndicatorId'), json_extract(properties,'$.IndicatorScore'),"
      " json_extract(properties,'$.workflow_published'), json_extract(properties,'$.workflow_name')"
      " FROM intel_items WHERE source_id='inform-risk-latest' AND record_type='inform-risk-score'"
      " AND json_extract(properties,'$.IndicatorId') IN ('INFORM','HA','VU','CC')"
      " AND json_type(properties,'$.IndicatorScore') IN ('integer','real')",
      -1, &s, NULL) == SQLITE_OK) {
    while (sqlite3_step(s) == SQLITE_ROW) {
      S.inform_rows++;
      int ci = cc_index(COL(1)), ii = ind_index("inform-risk-latest", COL(2) ? COL(2) : "");
      if (ci < 0) { S.unmatched++; continue; }
      if (ii < 0) continue;
      keep(&t[ci * NIND + ii], sqlite3_column_double(s, 3), COL(4), COL(5), COL(4), COL(0), NULL);
    }
  }
  sqlite3_finalize(s); s = NULL;

  /* WGI: per indicator, the latest year that has an estimate. */
  if (sqlite3_prepare_v2(db->h,
      "SELECT uid, json_extract(properties,'$.country_iso2'),"
      " json_extract(properties,'$.indicator.id'), json_extract(properties,'$.value'),"
      " json_extract(properties,'$.date'), json_extract(properties,'$.lastupdated')"
      " FROM intel_items WHERE source_id='wb-wgi-governance' AND record_type='wgi-estimate'"
      " AND json_type(properties,'$.value') IN ('integer','real')",
      -1, &s, NULL) == SQLITE_OK) {
    while (sqlite3_step(s) == SQLITE_ROW) {
      S.wgi_rows++;
      int ci = cc_index(COL(1)), ii = ind_index("wb-wgi-governance", COL(2) ? COL(2) : "");
      if (ci < 0) { S.unmatched++; continue; }
      if (ii < 0) continue;
      keep(&t[ci * NIND + ii], sqlite3_column_double(s, 3), COL(4), COL(4), COL(5), COL(0), COL(5));
    }
  }
  sqlite3_finalize(s); s = NULL;

  /* U.S. advisories: the level read from the published title. */
  if (sqlite3_prepare_v2(db->h,
      "SELECT uid, json_extract(properties,'$.country_iso2'), json_extract(properties,'$.level'),"
      " COALESCE(json_extract(properties,'$.Updated'), published_at), title"
      " FROM intel_items WHERE source_id='us-state-travel-advisories' AND record_type='travel-advisory'"
      " AND json_type(properties,'$.level')='integer'",
      -1, &s, NULL) == SQLITE_OK) {
    while (sqlite3_step(s) == SQLITE_ROW) {
      S.advisory_rows++;
      int ci = cc_index(COL(1));
      if (ci < 0) { S.unmatched++; continue; }
      int ii = ind_index("us-state-travel-advisories", "level");
      keep(&t[ci * NIND + ii], sqlite3_column_double(s, 2), COL(3), COL(3), COL(3), COL(0), COL(4));
    }
  }
  sqlite3_finalize(s); s = NULL;

  /* Japan MOFA 危険情報: per country the newest T40 notice (leaveDate is
   * "YYYY/MM/DD hh:mm:ss", so it orders as text). */
  cr_phone *ph = NULL;
  int nph = cr_phone_load(db, &ph);
  S.phone_codes = nph;
  if (nph > 0 && sqlite3_prepare_v2(db->h,
      "SELECT uid, json_extract(properties,'$.\"country.cd\"'),"
      " json_extract(properties,'$.\"country.cd.1\"'),"
      " json_extract(properties,'$.riskLevel1'), json_extract(properties,'$.riskLevel2'),"
      " json_extract(properties,'$.riskLevel3'), json_extract(properties,'$.riskLevel4'),"
      " json_extract(properties,'$.leaveDate'), title, json_extract(properties,'$.\"country.name\"')"
      " FROM intel_items WHERE source_id='JO40_JPNAT_MOFA_OVERSEAS_SAFETY_ALL'"
      " AND json_extract(properties,'$.infoType')='T40'",
      -1, &s, NULL) == SQLITE_OK) {
    int ii = ind_index("JO40_JPNAT_MOFA_OVERSEAS_SAFETY_ALL", "riskLevel");
    while (sqlite3_step(s) == SQLITE_ROW) {
      S.mofa_rows++;
      if (COL(2)) { S.mofa_multi_country++; continue; }
      char iso[3] = "";
      int m = cr_phone_lookup(ph, nph, COL(1), iso);
      if (m == 2) { S.mofa_shared_code++; continue; }
      if (m == 0) { S.mofa_no_code++; continue; }
      int ci = cc_index(iso);
      if (ci < 0) { S.unmatched++; continue; }
      int lvl = 0;
      char flags[16] = "";
      for (int k = 1; k <= 4; k++) {
        const char *v = COL(2 + k);
        if (v && !strcmp(v, "1")) {
          lvl = k;
          size_t fl = strlen(flags);
          snprintf(flags + fl, sizeof flags - fl, "%s%d", fl ? "," : "", k);
        }
      }
      char note[300];
      snprintf(note, sizeof note, "levels flagged: %s; MOFA country code %s (%s) -> %s via "
               "GeoNames countryInfo phone; %.120s", flags[0] ? flags : "none", COL(1),
               COL(9) ? COL(9) : "", iso, COL(8) ? COL(8) : "");
      keep(&t[ci * NIND + ii], (double)lvl, COL(7), COL(7), COL(7), COL(0), note);
      S.mofa_mapped++;
    }
  }
  sqlite3_finalize(s);
  free(ph);

  cJSON *feats = cJSON_CreateArray();
  for (int ci = 0; ci < nc; ci++) {
    cr_val *row = &t[ci * NIND];
    int any = 0;
    for (int i = 0; i < NIND; i++) any |= row[i].have;
    if (!any) continue;
    const char *cc = countrygeo_cc_at(ci);
    char *gj = countrygeo_geometry_json(cc);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "type", "Feature");
    cJSON *g = gj ? cJSON_Parse(gj) : NULL;
    free(gj);
    if (g) cJSON_AddItemToObject(f, "geometry", g);
    else cJSON_AddNullToObject(f, "geometry");   /* no outline in the table: stored, not drawn */
    cJSON *p = cJSON_CreateObject();
    char uid[64], title[200];
    snprintf(uid, sizeof uid, "country-risk|%s", cc);
    cJSON_AddStringToObject(p, "uid", uid);
    snprintf(title, sizeof title, "Country risk indicators: %s", countrygeo_name(cc));
    cJSON_AddStringToObject(p, "title", title);
    cJSON_AddStringToObject(p, "record_type", "country-risk");
    cJSON_AddStringToObject(p, "country_iso2", cc);
    cJSON_AddStringToObject(p, "country_name", countrygeo_name(cc));
    cJSON *inds = cJSON_AddObjectToObject(p, "indicators");
    cJSON *inputs = cJSON_CreateArray();
    char newest[40] = "";
    int count = 0;
    for (int i = 0; i < NIND; i++) {
      if (!row[i].have) { cJSON_AddNullToObject(p, IND[i].key); continue; }
      count++;
      cJSON_AddNumberToObject(p, IND[i].key, row[i].v);    /* flat, for map styling */
      cJSON *o = cJSON_AddObjectToObject(inds, IND[i].key);
      cJSON_AddNumberToObject(o, "value", row[i].v);
      cJSON_AddStringToObject(o, "label", IND[i].label);
      cJSON_AddStringToObject(o, "scale", IND[i].scale);
      cJSON_AddStringToObject(o, "publisher_indicator", IND[i].match);
      cJSON_AddStringToObject(o, "as_of", row[i].asof);
      cJSON_AddStringToObject(o, "source_id", IND[i].source_id);
      cJSON_AddStringToObject(o, "record_uid", row[i].uid);
      if (row[i].extra[0]) cJSON_AddStringToObject(o, "note", row[i].extra);
      cJSON_AddItemToArray(inputs, cJSON_CreateString(row[i].uid));
      if (strcmp(row[i].pub, newest) > 0) snprintf(newest, sizeof newest, "%s", row[i].pub);
    }
    cJSON_AddNumberToObject(p, "indicator_count", count);
    cJSON_AddItemToObject(p, "input_uids", inputs);
    cJSON_AddNullToObject(p, "composite");
    cJSON_AddStringToObject(p, "composite_note",
      "no composite score: each indicator is shown as its publisher published it "
      "(INFORM 0-10, WGI estimates, U.S. advisory level 1-4, MOFA risk level 0-4); "
      "no published formula combines them");
    cJSON_AddStringToObject(p, "method",
      "per country, the newest stored reading of each indicator: INFORM headline "
      "indicators of the newest stored edition, each WGI estimate's latest year "
      "with a value, the U.S. advisory level read from the advisory title, the "
      "highest level flagged by the newest MOFA risk notice");
    /* only a full ISO timestamp becomes the row's time; a bare WGI year does not */
    if (strlen(newest) >= 10 && newest[4] == '-') cJSON_AddStringToObject(p, "published_at", newest);
    cJSON_AddStringToObject(p, "geo_precision", "country-outline (Natural Earth 1:50m)");
    cJSON_AddItemToObject(f, "properties", p);
    cJSON_AddItemToArray(feats, f);
    S.countries++;
  }
  free(t);
  if (st) *st = S;
  return feats;
}
