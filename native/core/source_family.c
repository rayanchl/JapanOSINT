/* core/source_family.c — see source_family.h. The family TABLE lives here;
 * the fan-out run() and the registrations are in
 * collectors/sources/platform_families.c. */
#include "source_family.h"
#include "../lib/hpengine.h"

#include <fnmatch.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Patterns were measured against `japanosint --list-pivots` on 2026-12-06;
 * the member counts in the comments are that day's, for orientation only —
 * membership is recomputed from the registry on every start. A family's
 * description says what the PLATFORM answers, in the members' own terms
 * (their descriptions were read for it); it names no member it does not
 * fan out to. */

/* ── fused twins (2026-12-07) ─────────────────────────────────────────────
 * Measured with `--list-pivots`: hpengine rows with the same method and the
 * same URL template once the entity token and parameter order are
 * normalised. Each pair below was authored twice, in hp3_netintel.c and
 * hp_netintel_deep.c, reading different parts of one RIPEstat answer; the CVR
 * three read one cvrapi.dk answer three ways. A fused run runs its members
 * one after another through one per-run response memo (core/httpclient.h,
 * http_memo_new), so the endpoint is fetched ONCE and every twin reads that
 * answer — measured 2026-12-08 on 193.0.6.139: 2 members, 1 request, the same
 * 15 records as two separate fetches. Not fused: USASPENDING_AWARDS and
 * USASPENDING_SUBAWARDS share a URL but POST different queries. */
#define TWINS(...) ((const char *const[]){ __VA_ARGS__, NULL })
static const source_family FAMILIES[] = {
  { .id = "WEKO3_REPOSITORIES", .platform = "weko3",
    .name = "Japanese institutional repositories (WEKO3 / JAIRO Cloud)",
    .name_ja = "機関リポジトリ横断検索（WEKO3 / JAIRO Cloud）",
    .category = "culture",
    .pattern = "*/api/records/[?]q={q}*",                       /* 158 */
    .accepts = "person,company,text",
    .index = SF_INDEX_CINII_IRDB, .workers = 8,
    .description = "Searches the institutional repositories of Japanese "
      "universities and research institutes that run WEKO3 on NII's JAIRO "
      "Cloud, by a person's name or any term: theses, dissertations, "
      "bulletin articles, reports and datasets, each with title, every "
      "creator with affiliation, publisher, handle/DOI and file URL. Asks "
      "CiNii Research's IRDB index first: when it holds nothing for the name "
      "no repository is asked; when every record it holds is in a known "
      "repository only those are asked; otherwise every repository is." },

  { .id = "DSPACE_REPOSITORIES", .platform = "dspace7",
    .name = "University repositories on DSpace 7 (mostly African universities)",
    .category = "culture",
    .pattern = "*/api/discover/search/objects[?]query={q}*",    /* 23 */
    .accepts = "person,company,text",
    .description = "Searches university and research repositories that run "
      "DSpace 7 — most of them in Kenya, South Africa, Ghana and other "
      "African countries — by a person's name or any term: theses, articles "
      "and reports with title, authors, date and handle." },

  { .id = "CKAN_PORTALS", .platform = "ckan",
    .name = "Open-data portals on CKAN (dataset search)",
    .category = "government",
    .pattern = "*/api/3/action/package_search[?]q={q}*",       /* 46 */
    .accepts = "company,place,text",
    .description = "Searches the dataset catalogues of national, regional "
      "and city open-data portals that run CKAN (Japan's e-Gov and several "
      "prefectures and cities among them) by any term: each matching "
      "dataset with title, publishing organisation, licence, dates and "
      "resource URLs." },

  { .id = "FDSN_STATION_AVAILABILITY", .platform = "fdsnws",
    .name = "Seismic waveform availability by station (FDSN data centres)",
    .category = "seismic",
    .pattern = "*/fdsnws/availability/1/extent[?]sta={qU}*",   /* 12 */
    .accepts = "text",
    .description = "Asks the FDSN data centres for the waveform data they "
      "hold for a seismic station code: network, station, channel and the "
      "time span available at each centre." },

  { .id = "EIDA_WFCATALOG", .platform = "eidaws",
    .name = "EIDA waveform quality catalogue by station",
    .category = "seismic",
    .pattern = "*/eidaws/wfcatalog/1/query[?]station={qU}*",   /* 13 */
    .accepts = "text",
    .description = "Asks the EIDA nodes' WFCatalog for a seismic station "
      "code: daily waveform quality metrics (gaps, overlaps, availability) "
      "per channel for the last days." },

  { .id = "MASTODON_TAG_TIMELINES", .platform = "mastodon",
    .name = "Hashtag timelines on Japanese Mastodon instances",
    .category = "social",
    .pattern = "*/api/v1/timelines/tag/{q}*",                  /* 6 */
    .accepts = "text",
    .description = "Reads the public hashtag timeline for a tag on the "
      "Japanese Mastodon instances (mstdn.jp, pawoo.net, fedibird.com and "
      "others): each post with author, time, text and link." },

  { .id = "WIKIMEDIA_JA_SEARCH", .platform = "mediawiki",
    .name = "Full-text search across Japanese Wikimedia projects",
    .category = "culture",
    .pattern = "*/api.php[?]action=query&list=search&srsearch={q}*",  /* 6 */
    .accepts = "person,company,place,text",
    .description = "Full-text search of the Japanese Wikisource, Wikinews, "
      "Wiktionary, Wikivoyage and Wikiquote by any term: each matching page "
      "with title, snippet and timestamp." },

  { .id = "AT_RIS_SEARCH", .platform = "ris",
    .name = "Austrian legal information system (RIS) search",
    .category = "government",
    .pattern = "data.bka.gv.at/ris/api/v2.6/*[?]Applikation=*",  /* 18 */
    .accepts = "company,text",
    .description = "Searches Austria's Rechtsinformationssystem by any term "
      "across its applications — court decisions (constitutional, "
      "administrative, federal administrative, regional courts and others), "
      "federal and state gazettes and consolidated law." },

  { .id = "RIPEDB_ROUTES_BY_ORIGIN", .platform = "ripedb",
    .name = "Route objects by origin AS (RIPE DB and mirrored registries)",
    .category = "cyber",
    .pattern = "rest.db.ripe.net/search.json[?]query-string=AS{qd}&inverse-attribute=origin&*",
    .accepts = "domain_ip",
    .description = "Lists the route and route6 objects whose origin is an "
      "AS number, in the RIPE database and the registries it mirrors "
      "(APNIC, ARIN, RADB)." },

  { .id = "RIPEDB_AUTNUM_GRS", .platform = "ripedb",
    .name = "aut-num object by AS number (mirrored RIR databases)",
    .category = "cyber",
    .pattern = "rest.db.ripe.net/search.json[?]query-string=AS{qd}&source=*",
    .accepts = "domain_ip",
    .description = "Reads the aut-num object for an AS number from the RIR "
      "databases the RIPE database mirrors (APNIC, ARIN, LACNIC, AFRINIC): "
      "holder, contacts and routing policy." },

  { .id = "GBIZINFO_BY_NAME", .platform = "gbizinfo",
    .name = "gBizINFO corporate records by company name",
    .name_ja = "gBizINFO 法人情報（法人名検索）",
    .category = "government",
    .pattern = "info.gbiz.go.jp/hojin/v1/hojin[?]name={q}*",   /* 6 */
    .accepts = "company,text",
    .description = "Looks a company up by name in METI's gBizINFO and reads "
      "every facet the API publishes for each match: the corporate record, "
      "subsidies, procurement, certifications, patents and financials." },

  { .id = "KR_LAW_SEARCH", .platform = "lawgokr",
    .name = "Korean law information search (law.go.kr)",
    .category = "government",
    .pattern = "*law.go.kr/DRF/lawSearch.do[?]*query={q}*",    /* 5 */
    .accepts = "text",
    .description = "Searches the Korean Ministry of Government Legislation's "
      "open API by any term across administrative rules, their annexes, "
      "legal terms and old/new comparison tables. Needs the law.go.kr OC "
      "key the members declare." },

  { .id = "RIPESTAT_WHOIS_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat whois (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_WHOIS", "RIPE_WHOIS"),
    .description = "The raw registry objects RIPEstat gathers for an IP, "
      "prefix or AS number from the authoritative RIR: inetnum and "
      "organisation, admin/tech/abuse contacts and maintainers, and the IRR "
      "route objects." },

  { .id = "RIPESTAT_ABUSE_CONTACT_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat abuse contact (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_ABUSE_CONTACT", "RIPE_ABUSE_CONTACT"),
    .description = "The abuse-contact address RIPEstat finds for an IP, "
      "prefix or AS number, with the authoritative RIR." },

  { .id = "RIPESTAT_PREFIX_OVERVIEW_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat prefix overview (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_PREFIX_OVERVIEW", "RIPE_PREFIX_OVERVIEW"),
    .description = "RIPEstat's overview of a prefix or IP: the announcing "
      "AS numbers and holders, the covering block and routing visibility." },

  { .id = "RIPESTAT_ADDRESS_HIERARCHY_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat address-space hierarchy (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_ADDRESS_SPACE_HIERARCHY", "RIPE_ADDRESS_HIERARCHY"),
    .description = "The registry objects above, at and below an IP or "
      "prefix in RIPEstat's address-space hierarchy: allocations, "
      "assignments and their holders." },

  { .id = "RIPESTAT_REVERSE_DNS_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat reverse DNS (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_REVERSE_DNS", "RIPE_REVERSE_DNS"),
    .description = "The reverse-DNS delegations RIPEstat holds for an IP or "
      "prefix." },

  { .id = "DK_CVR_LOOKUP", .platform = "cvrapi",
    .name = "Danish company register via cvrapi.dk (fused)",
    .category = "commercial", .accepts = "company,text",
    .member_ids = TWINS("DK_CVRAPI_ENTITY", "DK_VIRK_PARTICIPANTS",
                        "DK_CVR_BRANCH_UNITS"),
    .description = "Looks a Danish company up by name or CVR number on "
      "cvrapi.dk and reads every part of the answer: the company record, "
      "its participants (owners and officers) and its production units. "
      "Needs the cvrapi.dk token the members declare." },
};
#define NFAM ((int)(sizeof FAMILIES / sizeof FAMILIES[0]))

int source_family_count(void) { return NFAM; }
const source_family *source_family_at(int i) {
  return (i >= 0 && i < NFAM) ? &FAMILIES[i] : NULL;
}
const source_family *source_family_get(const char *id) {
  if (!id) return NULL;
  for (int i = 0; i < NFAM; i++)
    if (!strcmp(FAMILIES[i].id, id)) return &FAMILIES[i];
  return NULL;
}

int source_family_url_matches(const source_family *f, const char *url) {
  if (!f || !f->pattern || !url) return 0;
  const char *p = strstr(url, "://");
  const char *rest = p ? p + 3 : url;
  return fnmatch(f->pattern, rest, 0) == 0;
}

/* ── membership, computed once ─────────────────────────────────────────── */
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static signed char *g_of;            /* registry index → family index, -1 */
static int g_nreg;
static const char **g_ids[NFAM ? NFAM : 1];
static int g_nids[NFAM ? NFAM : 1];

static void build_once(void) {
  registry_freeze();
  const source_def **all = registry_all();
  g_nreg = registry_count();
  g_of = malloc((size_t)(g_nreg > 0 ? g_nreg : 1));
  if (!g_of) { g_nreg = 0; return; }
  memset(g_of, -1, (size_t)(g_nreg > 0 ? g_nreg : 1));
  int cap[NFAM ? NFAM : 1] = {0};
  /* Explicit member lists first: a fused twin is named, not matched. */
  for (int f = 0; f < NFAM; f++) {
    for (const char *const *m = FAMILIES[f].member_ids; m && *m; m++) {
      int i = registry_index(*m);
      if (i < 0 || i >= g_nreg || g_of[i] >= 0) continue;
      const source_def *d = all[i];
      if (!d || !d->engine || strcmp(d->engine, "hpengine") != 0 ||
          !registry_is_entity_pivot(d)) continue;
      if (g_nids[f] >= cap[f]) {
        int nc = cap[f] ? cap[f] * 2 : 8;
        const char **ni = realloc(g_ids[f], (size_t)nc * sizeof *ni);
        if (!ni) break;
        g_ids[f] = ni; cap[f] = nc;
      }
      g_of[i] = (signed char)f;
      g_ids[f][g_nids[f]++] = d->id;
    }
  }
  for (int i = 0; i < g_nreg; i++) {
    if (g_of[i] >= 0) continue;                 /* already a named member */
    const source_def *d = all[i];
    if (!d || !d->engine || strcmp(d->engine, "hpengine") != 0) continue;
    if (d->update_interval_sec != 0) continue;            /* pivots only */
    if (!registry_is_entity_pivot(d)) continue;
    const hp_source *h = hp_spec_get(d->id);
    if (!h || !h->url) continue;
    for (int f = 0; f < NFAM; f++) {
      if (FAMILIES[f].member_ids) continue;     /* named members only */
      if (!source_family_url_matches(&FAMILIES[f], h->url)) continue;
      g_of[i] = (signed char)f;
      if (g_nids[f] >= cap[f]) {
        int nc = cap[f] ? cap[f] * 2 : 32;
        const char **ni = realloc(g_ids[f], (size_t)nc * sizeof *ni);
        if (!ni) break;
        g_ids[f] = ni; cap[f] = nc;
      }
      g_ids[f][g_nids[f]++] = d->id;
      break;                                    /* first family wins */
    }
  }
}

const source_family *source_family_of(const char *source_id) {
  if (!source_id) return NULL;
  pthread_once(&g_once, build_once);
  int i = registry_index(source_id);
  if (i < 0 || i >= g_nreg || !g_of || g_of[i] < 0) return NULL;
  return &FAMILIES[(int)g_of[i]];
}

int source_family_members(const source_family *f, const char *const **ids) {
  if (ids) *ids = NULL;
  if (!f) return 0;
  pthread_once(&g_once, build_once);
  int k = (int)(f - FAMILIES);
  if (k < 0 || k >= NFAM) return 0;
  if (ids) *ids = (const char *const *)g_ids[k];
  return g_nids[k];
}
