/* collectors/osint/sources/sec_edgar.c
 * OSINT service — faithful port of OSINTsaas osint_tools/sec_edgar.c
 * (handle_sec_edgar_search → sec_edgar_search). Canonical SERVICE name in
 * osint_dispatcher.c service_registry[] bound to handle_sec_edgar_search is
 * "SEC_EDGAR_SEARCH" (line 265). On-demand (interval 0); dispatcher runs it
 * with ctx->entity = a company name or numeric CIK.
 *
 * Reproduces sec_edgar_search() faithfully: a numeric query is treated as a
 * CIK (→ data.sec.gov/submissions/CIK<padded>.json company info + Form-4
 * insider trades via efts.sec.gov); otherwise a company-name full-text search
 * (efts.sec.gov/LATEST/search-index) plus per-CIK company_details and 10-K /
 * 10-Q filing searches. Builds the identical root: { query, source:"SEC
 * EDGAR", company|search_results, company_details?, insider_trades?,
 * annual_reports_10K?, quarterly_reports_10Q? }. SEC requires a descriptive
 * User-Agent, sent on every request. No API key. success=true, confidence 90.
 *
 * PER-RECORD EMIT: emits ONE osint_service_result row per genuine fetched
 * record — one per company filing (remote_key "filing:<accession>"), one per
 * insider Form-4 trade (remote_key "form4:<...>"), and optionally one
 * company-profile row (remote_key "company:<CIK>") carrying the real fetched
 * company info. Each row has a distinct stable remote_key, title, per-record
 * body, summary, published_at (filingDate), and link (EDGAR doc URL). If
 * nothing is found, emits nothing and returns 0 (honest empty — no summary
 * blob, no seeded rows). */
#include "lib/jocore.h"
#include "source.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include "_credential_notice.inc"
#include "_partial_failure.inc"
#include "_sec_efts.inc"
#include "_sec_submissions.inc"
#include <ctype.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* No User-Agent here. SEC refuses a client that declares no contact mailbox
 * (measured 2026-10-24: the engine agent is 403 on www.sec.gov and
 * data.sec.gov), and the agent for those hosts is one line in
 * core/host_agents.def — HA_SEC, replaceable per deployment through
 * $SEC_CONTACT_UA. This file used to carry "OSINTsaas/1.0
 * (contact@example.com)", which passes the filter and is not a contact route:
 * SEC's automated-access policy asks for an address someone answers. */
static const char *const SEC_HEADERS[] = {
  "Accept: application/json",
  NULL
};

/* pad CIK to 10 digits, stripping leading zeros / non-digits (upstream pad_cik) */
static char *pad_cik(const char *cik) {
  char *padded = malloc(11);
  if (!padded) return NULL;
  const char *clean = cik;
  while (*clean && (*clean == '0' || !isdigit((unsigned char)*clean))) clean++;
  int len = (int)strlen(clean);
  if (len > 10) len = 10;
  int padding = 10 - len;
  memset(padded, '0', padding);
  memcpy(padded + padding, clean, (size_t)len);  /* exact copy; padded[10] terminates */
  padded[10] = '\0';
  return padded;
}

/* Resolve a company name to its EFTS hits (page 1 only: this is the
 * name -> CIK resolution step, and only the best hit is used). NULL when the
 * search was refused or did not answer with a hit list — a failure, never
 * "no such company". */
static cJSON *search_company(http_client *http, const char *company_name,
                             jo_failset *fs) {
  char *enc = jo_urlencode(company_name);
  if (!enc) return NULL;
  char url[1024];
  snprintf(url, sizeof url,
    "https://efts.sec.gov/LATEST/search-index?q=%s&dateRange=custom&category=form-cat1",
    enc);
  free(enc);

  feed_last_json_status_reset();
  cJSON *json = feed_get_json_h(http, url, SEC_HEADERS, 30000);
  long st = feed_last_json_status();
  cJSON *hits = json ? cJSON_GetObjectItem(json, "hits") : NULL;
  cJSON *hits_arr = hits ? cJSON_GetObjectItem(hits, "hits") : NULL;
  if (!cJSON_IsArray(hits_arr)) {
    jo_failset_note(fs, url, 0, json ? 200 : st,
                    json ? "HTTP 200 whose body is not an EFTS hit list" : NULL);
    cJSON_Delete(json);
    return NULL;
  }
  jo_failset_note(fs, url, 1, 200, NULL);

  cJSON *result = cJSON_CreateObject();
  cJSON_AddStringToObject(result, "query", company_name);
  cJSON *companies = cJSON_CreateArray();
  int count = cJSON_GetArraySize(hits_arr);
  for (int i = 0; i < count; i++) {
    cJSON *hit = cJSON_GetArrayItem(hits_arr, i);
    cJSON *source = cJSON_GetObjectItem(hit, "_source");
    if (source) {
      cJSON *company = cJSON_CreateObject();
      cJSON *dn = cJSON_GetObjectItem(source, "display_names");
      cJSON *ciks = cJSON_GetObjectItem(source, "ciks");
      if (dn && cJSON_IsArray(dn) && cJSON_GetArraySize(dn) > 0) {
        cJSON *first = cJSON_GetArrayItem(dn, 0);  /* exhaustive-ok: display pick; names_all carries every filer */
        if (cJSON_GetArraySize(dn) > 1)
          cJSON_AddItemToObject(company, "names_all", cJSON_Duplicate(dn, 1));
        if (first && first->valuestring)
          cJSON_AddStringToObject(company, "name", first->valuestring);
      }
      if (ciks && cJSON_IsArray(ciks) && cJSON_GetArraySize(ciks) > 0) {
        cJSON *first = cJSON_GetArrayItem(ciks, 0);  /* exhaustive-ok: display pick; ciks_all carries every CIK */
        if (first && first->valuestring)
          cJSON_AddStringToObject(company, "cik", first->valuestring);
        if (cJSON_GetArraySize(ciks) > 1)
          cJSON_AddItemToObject(company, "ciks_all", cJSON_Duplicate(ciks, 1));
      }
      cJSON_AddItemToArray(companies, company);
    }
  }
  cJSON_AddItemToObject(result, "companies", companies);
  cJSON_AddNumberToObject(result, "count", count);
  cJSON_Delete(json);
  return result;
}

/* One filing per row of a columnar EDGAR submissions block (`filings.recent`,
 * or the top level of an older-filings file under `filings.files[]`): every
 * column's i-th value is kept under its own name (rule 2), with the three the
 * emitters read mapped to their usual names. */
static void append_filing_columns(cJSON *cols, const char *cik, cJSON *farr) {
  if (!cJSON_IsObject(cols) || !farr) return;
  cJSON *forms = cJSON_GetObjectItem(cols, "form");
  if (!cJSON_IsArray(forms)) return;
  int count = cJSON_GetArraySize(forms);
  for (int i = 0; i < count; i++) {
    cJSON *filing = cJSON_CreateObject();
    for (cJSON *c = cols->child; c; c = c->next) {
      if (!c->string || !cJSON_IsArray(c)) continue;
      cJSON *v = cJSON_GetArrayItem(c, i);
      if (!v) continue;
      const char *k = c->string;
      if (strcmp(k, "form") == 0)                 k = "form_type";
      else if (strcmp(k, "filingDate") == 0)      k = "filing_date";
      else if (strcmp(k, "accessionNumber") == 0) k = "accession_number";
      cJSON_AddItemToObject(filing, k, cJSON_Duplicate(v, 1));
    }
    cJSON *acc = cJSON_GetObjectItem(filing, "accession_number");
    if (cJSON_IsString(acc)) {
      char acc_no_dash[32] = {0};
      int j = 0;
      for (int k = 0; acc->valuestring[k] && j < 31; k++)
        if (acc->valuestring[k] != '-') acc_no_dash[j++] = acc->valuestring[k];
      char doc_url[512];
      snprintf(doc_url, sizeof doc_url,
        "https://www.sec.gov/Archives/edgar/data/%s/%s", cik, acc_no_dash);
      cJSON_AddStringToObject(filing, "url", doc_url);
    }
    cJSON_AddItemToArray(farr, filing);
  }
}

/* Company profile plus EVERY filing: `filings.recent` holds the latest ~1,000
 * and `filings.files[]` names the files with the older ones, which are fetched
 * too (each counted in `fs`; a refused file is named in the run's
 * fetch-failure notice). NULL when the submissions document itself was not
 * obtained; `*not_found` is set when data.sec.gov answered 404 for the CIK
 * (an entity in the PATH: an honest "no such CIK"). */
static cJSON *get_company_info(http_client *http, const char *cik,
                               jo_failset *fs, int *not_found) {
  if (not_found) *not_found = 0;
  char *padded = pad_cik(cik);
  if (!padded) return NULL;
  char url[256];
  snprintf(url, sizeof url, "https://data.sec.gov/submissions/CIK%s.json", padded);
  free(padded);

  feed_last_json_status_reset();
  cJSON *json = feed_get_json_h(http, url, SEC_HEADERS, 30000);
  long st = feed_last_json_status();
  if (!cJSON_IsObject(json)) {
    if (!json && st == 404) {
      if (not_found) *not_found = 1;
      jo_failset_note(fs, url, 1, 404, NULL);
    } else {
      jo_failset_note(fs, url, 0, json ? 200 : st,
                      json ? "HTTP 200 whose body is not a submissions object" : NULL);
    }
    cJSON_Delete(json);
    return NULL;
  }
  jo_failset_note(fs, url, 1, 200, NULL);

  cJSON *result = cJSON_CreateObject();
  struct { const char *src, *dst; } fields[] = {
    {"name","name"}, {"cik","cik"}, {"sic","sic_code"},
    {"sicDescription","industry"}, {"ein","ein"},
    {"stateOfIncorporation","state_of_incorporation"},
    {"fiscalYearEnd","fiscal_year_end"}, {"phone","phone"}, {NULL,NULL}
  };
  for (int i = 0; fields[i].src; i++) {
    cJSON *v = cJSON_GetObjectItem(json, fields[i].src);
    if (v && cJSON_IsString(v)) cJSON_AddStringToObject(result, fields[i].dst, v->valuestring);
  }

  cJSON *addresses = cJSON_GetObjectItem(json, "addresses");
  if (addresses) {
    cJSON *mailing = cJSON_GetObjectItem(addresses, "mailing");
    if (mailing) {
      cJSON *addr = cJSON_CreateObject();
      cJSON *s1 = cJSON_GetObjectItem(mailing, "street1");
      cJSON *ci = cJSON_GetObjectItem(mailing, "city");
      cJSON *st2 = cJSON_GetObjectItem(mailing, "stateOrCountry");
      cJSON *zp = cJSON_GetObjectItem(mailing, "zipCode");
      if (s1 && cJSON_IsString(s1)) cJSON_AddStringToObject(addr, "street", s1->valuestring);
      if (ci && cJSON_IsString(ci)) cJSON_AddStringToObject(addr, "city", ci->valuestring);
      if (st2 && cJSON_IsString(st2)) cJSON_AddStringToObject(addr, "state", st2->valuestring);
      if (zp && cJSON_IsString(zp)) cJSON_AddStringToObject(addr, "zip", zp->valuestring);
      cJSON_AddItemToObject(result, "mailing_address", addr);
    }
  }

  cJSON *filings = cJSON_GetObjectItem(json, "filings");
  if (filings) {
    cJSON *farr = cJSON_CreateArray();
    append_filing_columns(cJSON_GetObjectItem(filings, "recent"), cik, farr);
    cJSON *files = cJSON_GetObjectItem(filings, "files");
    if (cJSON_IsArray(files)) {
      cJSON *f;
      cJSON_ArrayForEach(f, files) {
        cJSON *nm = cJSON_GetObjectItem(f, "name");
        if (!cJSON_IsString(nm) || !nm->valuestring[0]) continue;
        char furl[512];
        if (!sec_submissions_file_url(furl, sizeof furl, nm->valuestring)) {
          jo_failset_note(fs, "https://data.sec.gov/submissions/", 0, 0,
                          "an older filings file name too long to request");
          continue;
        }
        feed_last_json_status_reset();
        cJSON *older = feed_get_json_h(http, furl, SEC_HEADERS, 30000);
        long fst = feed_last_json_status();
        if (!cJSON_IsObject(older)) {
          jo_failset_note(fs, furl, 0, older ? 200 : fst,
                          older ? "HTTP 200 whose body is not a filings file" : NULL);
          cJSON_Delete(older);
          continue;
        }
        jo_failset_note(fs, furl, 1, 200, NULL);
        append_filing_columns(older, cik, farr);
        cJSON_Delete(older);
      }
    }
    cJSON_AddItemToObject(result, "recent_filings", farr);
  }
  cJSON_Delete(json);
  return result;
}

static cJSON *get_insider_trades(http_client *http, const char *cik,
                                 jo_failset *fs, sec_efts_info *info) {
  char *padded = pad_cik(cik);
  if (!padded) return NULL;
  char url[512];
  snprintf(url, sizeof url,
    "https://efts.sec.gov/LATEST/search-index?q=*&dateRange=custom&forms=4&ciks=%s",
    padded);
  free(padded);

  cJSON *hits_arr = sec_efts_walk(http, url, SEC_HEADERS, fs, info);
  if (!hits_arr) return NULL;

  cJSON *result = cJSON_CreateArray();
  int count = cJSON_GetArraySize(hits_arr);
  for (int i = 0; i < count; i++) {
    cJSON *hit = cJSON_GetArrayItem(hits_arr, i);
    cJSON *source = cJSON_GetObjectItem(hit, "_source");
    if (source) {
      cJSON *trade = cJSON_CreateObject();
      cJSON *fd = cJSON_GetObjectItem(source, "file_date");
      cJSON *dn = cJSON_GetObjectItem(source, "display_names");
      if (fd && cJSON_IsString(fd)) cJSON_AddStringToObject(trade, "filing_date", fd->valuestring);
      if (dn && cJSON_IsArray(dn)) {
        cJSON_AddItemToObject(trade, "display_names", cJSON_Duplicate(dn, 1));
        for (int j = 0; j < cJSON_GetArraySize(dn); j++) {
          cJSON *name = cJSON_GetArrayItem(dn, j);
          if (name && cJSON_IsString(name) && strchr(name->valuestring, ',')) {
            cJSON_AddStringToObject(trade, "insider_name", name->valuestring);
            break;
          }
        }
      }
      /* Identity: the hit's own `_id` ("<accession>:<file>") and accession
       * (`adsh`), not its position in the answer — an index moved whenever
       * EFTS returned the hits in another order. */
      cJSON *adsh = cJSON_GetObjectItem(source, "adsh");
      if (cJSON_IsString(adsh))
        cJSON_AddStringToObject(trade, "accession_number", adsh->valuestring);
      cJSON *hid = cJSON_GetObjectItem(hit, "_id");
      if (cJSON_IsString(hid))
        cJSON_AddStringToObject(trade, "doc_id", hid->valuestring);
      cJSON_AddItemToArray(result, trade);
    }
  }
  cJSON_Delete(hits_arr);
  return result;
}

static cJSON *search_filings(http_client *http, const char *company_name,
                             const char *form_type, jo_failset *fs,
                             sec_efts_info *info) {
  char *enc = jo_urlencode(company_name);
  if (!enc) return NULL;
  char url[1024];
  snprintf(url, sizeof url,
    "https://efts.sec.gov/LATEST/search-index?q=%s&forms=%s&dateRange=custom",
    enc, form_type);
  free(enc);

  cJSON *hits_arr = sec_efts_walk(http, url, SEC_HEADERS, fs, info);
  if (!hits_arr) return NULL;

  cJSON *result = cJSON_CreateArray();
  int count = cJSON_GetArraySize(hits_arr);
  for (int i = 0; i < count; i++) {
    cJSON *hit = cJSON_GetArrayItem(hits_arr, i);
    cJSON *source = cJSON_GetObjectItem(hit, "_source");
    if (source) {
      cJSON *filing = cJSON_CreateObject();
      cJSON *form = cJSON_GetObjectItem(source, "form");
      cJSON *fd = cJSON_GetObjectItem(source, "file_date");
      cJSON *dn = cJSON_GetObjectItem(source, "display_names");
      cJSON *fn = cJSON_GetObjectItem(source, "file_num");
      if (form && cJSON_IsString(form)) cJSON_AddStringToObject(filing, "form_type", form->valuestring);
      if (fd && cJSON_IsString(fd)) cJSON_AddStringToObject(filing, "filing_date", fd->valuestring);
      if (dn && cJSON_IsArray(dn) && cJSON_GetArraySize(dn) > 0) {
        cJSON *first = cJSON_GetArrayItem(dn, 0);  /* exhaustive-ok: display pick; companies_all carries every filer */
        if (cJSON_GetArraySize(dn) > 1)
          cJSON_AddItemToObject(filing, "companies_all", cJSON_Duplicate(dn, 1));
        if (first && first->valuestring) cJSON_AddStringToObject(filing, "company", first->valuestring);
      }
      if (fn && cJSON_IsString(fn)) cJSON_AddStringToObject(filing, "file_number", fn->valuestring);
      /* A full-text hit is one DOCUMENT of a filing: `_id` is
       * "<accession>:<file name>" and `adsh` the accession. Without them
       * every hit fell back to the key cik:form:date, so two 10-Qs filed
       * the same day — or two documents of one filing — collapsed onto one
       * row (110 of 1,202 records for Tesla, 2026-10-02). */
      cJSON *adsh = cJSON_GetObjectItem(source, "adsh");
      if (adsh && cJSON_IsString(adsh))
        cJSON_AddStringToObject(filing, "accession_number", adsh->valuestring);
      cJSON *hid = cJSON_GetObjectItem(hit, "_id");
      const char *colon = (hid && cJSON_IsString(hid)) ? strchr(hid->valuestring, ':') : NULL;
      if (colon && colon[1]) cJSON_AddStringToObject(filing, "document", colon + 1);
      cJSON_AddItemToArray(result, filing);
    }
  }
  cJSON_Delete(hits_arr);
  return result;
}

/* ISO date helper: SEC dates are already "YYYY-MM-DD"; pass through if present. */
static const char *cjson_str(cJSON *o, const char *k) {
  cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsString(v) && v->valuestring) ? v->valuestring : NULL;
}

/* Build the standard properties_json for one record (real fetched fields). */
static char *make_props(const char *entity, const char *cik, const char *form_type) {
  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "SEC_EDGAR_SEARCH");
  if (entity)    cJSON_AddStringToObject(props, "entity", entity);
  if (cik)       cJSON_AddStringToObject(props, "cik", cik);
  if (form_type) cJSON_AddStringToObject(props, "form_type", form_type);
  char *pj = cJSON_PrintUnformatted(props);
  cJSON_Delete(props);
  return pj;
}

/* Emit one company-profile row from the real fetched company info. The
 * `recent_filings` array is stripped into the body's own copy so the profile
 * body is self-contained but distinct from the per-filing rows. Returns 1 if
 * emitted. `company` is owned by the caller. */
static int emit_company(intel_sink *sink, const char *entity,
                        const char *cik, cJSON *company) {
  if (!company) return 0;
  const char *name = cjson_str(company, "name");

  char *bj = cJSON_PrintUnformatted(company);
  char *pj = make_props(entity, cik, NULL);

  char rk[128];
  snprintf(rk, sizeof rk, "company:%s", cik ? cik : (entity ? entity : "?"));
  char title[320];
  snprintf(title, sizeof title, "SEC EDGAR company — %s (CIK %s)",
           name ? name : (entity ? entity : "unknown"), cik ? cik : "?");

  char link[256] = {0};
  if (cik) snprintf(link, sizeof link,
    "https://www.sec.gov/cgi-bin/browse-edgar?action=getcompany&CIK=%s", cik);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body            = bj;
  it.summary         = name ? name : "SEC EDGAR company profile";
  it.link            = link[0] ? link : NULL;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"SEC_EDGAR_SEARCH\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  return rc >= 0 ? 1 : 0;
}

/* Emit one row per filing object (from a recent_filings / search_filings array).
 * `filing` carries form_type, filing_date, accession_number, url, company, etc.
 * Returns 1 if emitted. */
static int emit_filing(intel_sink *sink, const char *entity, const char *cik,
                       cJSON *filing) {
  if (!filing) return 0;
  const char *form   = cjson_str(filing, "form_type");
  const char *date   = cjson_str(filing, "filing_date");
  const char *acc    = cjson_str(filing, "accession_number");
  const char *url    = cjson_str(filing, "url");
  const char *comp   = cjson_str(filing, "company");

  char *bj = cJSON_PrintUnformatted(filing);
  char *pj = make_props(entity, cik, form);

  const char *doc    = cjson_str(filing, "document");
  char rk[320];
  if (acc && doc) snprintf(rk, sizeof rk, "filing:%s:%s", acc, doc);
  else if (acc) snprintf(rk, sizeof rk, "filing:%s", acc);
  else     snprintf(rk, sizeof rk, "filing:%s:%s:%s",
                    cik ? cik : (entity ? entity : "?"),
                    form ? form : "?", date ? date : "?");

  char title[384];
  snprintf(title, sizeof title, "%s — %s%s%s",
           form ? form : "filing",
           comp ? comp : (entity ? entity : "SEC filing"),
           date ? " (" : "", date ? "" : "");
  if (date) {
    size_t l = strlen(title);
    snprintf(title + l, sizeof title - l, "%s)", date);
  }

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body            = bj;
  it.summary         = form ? form : "SEC filing";
  it.link            = url;
  it.published_at    = date;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"SEC_EDGAR_SEARCH\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  return rc >= 0 ? 1 : 0;
}

/* Emit one row per insider Form-4 trade. `trade` carries filing_date and
 * insider_name. Returns 1 if emitted. */
static int emit_form4(intel_sink *sink, const char *entity, const char *cik,
                      cJSON *trade) {
  if (!trade) return 0;
  const char *date   = cjson_str(trade, "filing_date");
  const char *person = cjson_str(trade, "insider_name");
  const char *docid  = cjson_str(trade, "doc_id");
  const char *acc    = cjson_str(trade, "accession_number");

  char *bj = cJSON_PrintUnformatted(trade);
  char *pj = make_props(entity, cik, "4");

  /* Keyed on the hit's own identity: `_id` ("<accession>:<file>"), else the
   * accession. The hit's position in the answer is not an identity. */
  char rk[320];
  if (docid)    snprintf(rk, sizeof rk, "form4:%s", docid);
  else if (acc) snprintf(rk, sizeof rk, "form4:%s", acc);
  else          snprintf(rk, sizeof rk, "form4:%s:%s:%s",
                         cik ? cik : (entity ? entity : "?"),
                         date ? date : "?", person ? person : "?");

  char title[384];
  snprintf(title, sizeof title, "Form 4 insider trade — %s%s%s",
           person ? person : (entity ? entity : "insider"),
           date ? " (" : "", date ? date : "");
  if (date) {
    size_t l = strlen(title);
    snprintf(title + l, sizeof title - l, ")");
  }

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body            = bj;
  it.summary         = person ? person : "Form 4 insider trade";
  it.published_at    = date;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"SEC_EDGAR_SEARCH\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  return rc >= 0 ? 1 : 0;
}

static int emit_array(intel_sink *sink, const char *entity, const char *cik,
                      cJSON *arr, int form4) {
  int n = 0;
  if (cJSON_IsArray(arr)) {
    int c = cJSON_GetArraySize(arr);
    for (int i = 0; i < c; i++)
      n += form4 ? emit_form4(sink, entity, cik, cJSON_GetArrayItem(arr, i))
                 : emit_filing(sink, entity, cik, cJSON_GetArrayItem(arr, i));
  }
  return n;
}

/* Every fetch is recorded in a jo_failset: when something failed and nothing
 * was stored the run returns -1 (the dispatcher files the fetch-failure
 * disclosure); when some legs answered, the run stores what it got and one
 * `collector-fetch-failure` row names the endpoints that did not. A refused,
 * 5xx or non-JSON answer used to read as "no filings" (rc 0, no rows). */
static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *query = ctx->entity;
  if (!query || !*query) return -1;
  /* SEC refuses a User-Agent with no contact address, so with SEC_CONTACT
   * unset every request is a certain 403: say so as data (rule 1's gated
   * note), spend no request, and return 0 like every key-gated sibling. */
  if (http_host_needs_credential("https://data.sec.gov/submissions/"))
    return jo_needs_credential(sink, "SEC_EDGAR_SEARCH", "SEC EDGAR",
                               (const char *[]){ "SEC_CONTACT", NULL },
                               "https://data.sec.gov/submissions/",
                               "an e-mail address SEC can reach, set from the "
                               "Keys screen or the environment");

  const char *sid = ctx->source_id ? ctx->source_id : "SEC_EDGAR_SEARCH";
  int is_cik = 1;
  for (int i = 0; query[i]; i++)
    if (!isdigit((unsigned char)query[i])) { is_cik = 0; break; }

  jo_failset fs;
  jo_failset_init(&fs);
  int emitted = 0;

  if (is_cik) {
    int nf = 0;
    cJSON *company_info = get_company_info(ctx->http, query, &fs, &nf);
    if (company_info) {
      const char *cik = cjson_str(company_info, "cik");
      if (!cik) cik = query;
      /* Per-filing rows from every filing (recent + older files). */
      emitted += emit_array(sink, query, cik,
                            cJSON_GetObjectItem(company_info, "recent_filings"), 0);
      /* Company-profile row (genuine fetched data). */
      emitted += emit_company(sink, query, cik, company_info);
      cJSON_Delete(company_info);

      /* Per-trade Form-4 rows, every EFTS page. */
      sec_efts_info inf;
      cJSON *insider = get_insider_trades(ctx->http, query, &fs, &inf);
      if (insider) {
        int n4 = emit_array(sink, query, query, insider, 1);
        emitted += n4;
        sec_efts_disclose(sink, sid, "form4", n4, &inf);
        cJSON_Delete(insider);
      }
    }
  } else {
    /* Name search: resolve to a CIK, then emit that company's filings/profile. */
    const char *resolved_cik = NULL;
    char cik_buf[32] = {0};
    cJSON *sr = search_company(ctx->http, query, &fs);
    if (sr) {
      cJSON *companies = cJSON_GetObjectItem(sr, "companies");
      if (companies && cJSON_IsArray(companies) && cJSON_GetArraySize(companies) > 0) {
        cJSON *first = cJSON_GetArrayItem(companies, 0);  /* exhaustive-ok: ticker->CIK resolution step */
        const char *cik = cjson_str(first, "cik");
        if (cik) {
          snprintf(cik_buf, sizeof cik_buf, "%s", cik);
          resolved_cik = cik_buf;
          int nf = 0;
          cJSON *ci = get_company_info(ctx->http, cik, &fs, &nf);
          if (ci) {
            const char *ccik = cjson_str(ci, "cik");
            if (!ccik) ccik = cik;
            emitted += emit_array(sink, query, ccik,
                                  cJSON_GetObjectItem(ci, "recent_filings"), 0);
            emitted += emit_company(sink, query, ccik, ci);
            cJSON_Delete(ci);
          }
        }
      }
      cJSON_Delete(sr);
    }

    /* 10-K / 10-Q full-text filing hits keyed by company name, every page. */
    static const char *const forms[] = { "10-K", "10-Q" };
    for (int f = 0; f < 2; f++) {
      sec_efts_info inf;
      cJSON *arr = search_filings(ctx->http, query, forms[f], &fs, &inf);
      if (!arr) continue;
      int nf = emit_array(sink, query, resolved_cik, arr, 0);
      emitted += nf;
      sec_efts_disclose(sink, sid, forms[f], nf, &inf);
      cJSON_Delete(arr);
    }
  }

  int rc = jo_failset_rc(&fs, emitted);
  jo_failset_flush(&fs, sink, sid, query, emitted);
  return rc;            /* honest empty (nothing failed, nothing found) is 0 */
}

static const source_def sec_edgar_def = {
  .id = "SEC_EDGAR_SEARCH", .collector = "osint_" "government",
  .name = "SEC EDGAR Search", .name_ja = "SEC EDGAR検索",
  .update_interval_sec = 0, .run = run,
  .category = "government", .type = "api",
  .url = "internal://osint/sec-edgar-search",
  .description = "Search SEC EDGAR filings for a company or person.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(sec_edgar_def)
