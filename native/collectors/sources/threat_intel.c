/* collectors/osint/sources/threat_intel.c
 * OSINT service — port of OSINTsaas osint_tools/threat_intel.c
 * (threat_intel_check → handle_threat_intel). Canonical SERVICE = THREAT_INTEL
 * (dispatcher row {SERVICE_THREAT_INTEL, handle_threat_intel, "THREAT_INTEL",
 * true}; THREAT_FEED_LOOKUP maps to a different handler/source). On-demand
 * (interval 0); ctx->entity = an IP or domain (handle_threat_intel: IP →
 * threat_intel_ip, domain → threat_intel_domain, else try IP then domain).
 * Upstream: AbuseIPDB (api.abuseipdb.com, requires ABUSEIPDB_API_KEY — a
 * needs-credential notice when absent; ABUSEIPDB_CHECK's implementation since
 * 2026-12-07) and AlienVault OTX (otx.alienvault.com, no key).
 *
 * PER-RECORD EMIT: emits ONE osint_service_result row per OTX pulse associated
 * with the indicator (remote_key "otx:<pulse_id>") and, if the AbuseIPDB key is
 * present, ONE row for the AbuseIPDB report (remote_key "abuseipdb:<ip>"). body
 * = that item's real fetched data. AbuseIPDB key absent → skip it. Nothing
 * found → emit nothing, return 0 (honest empty). */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "lib/jocore.h"

static int looks_ipv4(const char *s) {
  int parts = 0;
  while (*s) {
    if (!isdigit((unsigned char)*s)) return 0;
    int v = 0, d = 0;
    while (isdigit((unsigned char)*s)) { v = v * 10 + (*s - '0'); s++; d++; }
    if (d == 0 || d > 3 || v > 255) return 0;
    parts++;
    if (*s == '.') s++;
    else if (*s == 0) break;
    else return 0;
  }
  return parts == 4;
}

/* Emit one intel row. Returns 1 if emitted. */
static int emit_item(intel_sink *sink, const char *entity, const char *feed_source,
                     const char *remote_key, const char *title,
                     const char *summary, const char *published_at,
                     cJSON *data /*owned by caller*/) {
  char *bj = cJSON_PrintUnformatted(data);
  if (!bj) return 0;

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "THREAT_INTEL");
  cJSON_AddStringToObject(props, "entity", entity);
  cJSON_AddStringToObject(props, "feed_source", feed_source);
  char *pj = cJSON_PrintUnformatted(props);

  intel_item it = {0};
  it.remote_key      = remote_key;
  it.title           = title;
  it.body            = bj;
  it.summary         = summary;
  it.published_at    = published_at;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"THREAT_INTEL\"]";
  int rc = sink->emit(sink, &it);

  free(bj);
  free(pj);
  cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

/* OTX general indicator: one row per associated pulse. */
/* One record per pulse the indicator appears in — EVERY pulse returned (the
 * port kept the first 10, rule 2), and with no `is_malicious: true`: OTX lists
 * benign infrastructure in pulses too (8.8.8.8 appears as a resolver in
 * campaign write-ups), so membership of a pulse is not a verdict and the port
 * asserted one for every pulse. Returns the records emitted, or -1 when OTX
 * did not answer. A pulse count larger than the list is disclosed. */
static int otx_emit_pulses(intel_sink *sink, const char *target, const char *itype,
                           const cJSON *j) {
  int emitted = 0;
  const cJSON *pi = cJSON_GetObjectItem(j, "pulse_info");
  const cJSON *pulses = pi ? cJSON_GetObjectItem(pi, "pulses") : NULL;
  const cJSON *cnt = pi ? cJSON_GetObjectItem(pi, "count") : NULL;
  int pn = cJSON_IsArray(pulses) ? cJSON_GetArraySize(pulses) : 0;
  for (int i = 0; i < pn; i++) {
    const cJSON *p = cJSON_GetArrayItem(pulses, i);
    const cJSON *id = cJSON_GetObjectItem(p, "id");
    const cJSON *nm = cJSON_GetObjectItem(p, "name");
    const cJSON *cr = cJSON_GetObjectItem(p, "created");
    cJSON *d = cJSON_Duplicate(p, 1);                 /* the whole pulse */
    cJSON_AddStringToObject(d, "source", "AlienVault OTX");
    cJSON_AddStringToObject(d, "indicator", target);
    cJSON_AddStringToObject(d, "indicator_type", itype);
    char rk[300];
    if (id && cJSON_IsString(id)) snprintf(rk, sizeof rk, "otx:%s", id->valuestring);
    else snprintf(rk, sizeof rk, "otx:%s:%d", target, i);
    char title[320];
    snprintf(title, sizeof title, "OTX pulse — %s",
             (nm && cJSON_IsString(nm)) ? nm->valuestring : target);
    const char *pub = (cr && cJSON_IsString(cr)) ? cr->valuestring : NULL;
    emitted += emit_item(sink, target, "AlienVault OTX", rk, title,
                         "OTX pulse listing this indicator", pub, d);
    cJSON_Delete(d);
  }
  if (cJSON_IsNumber(cnt) && cnt->valuedouble > pn) {
    char scope[140]; snprintf(scope, sizeof scope, "otx-pulses:%.100s", target);
    jo_trunc_notice_scoped(sink, "THREAT_INTEL", scope,
                           "otx.alienvault.com/api/v1/indicators/<type>/<v>/general",
                           pn, (long)cnt->valuedouble,
                           "OTX's general section lists only part of the pulses it counts",
                           "OTX's /pulses endpoint pages the rest");
  }
  return emitted;
}

static int otx_query(http_client *http, const char *target, const char *itype,
                     intel_sink *sink) {
  /* The target is a PATH segment: percent-encode it so a '/', '?' or '#' in
   * an entity cannot move the request to another endpoint. */
  char enc[1024];
  jo_uri_encode_buf(target, enc, sizeof enc);
  char url[1280];
  snprintf(url, sizeof url,
    "https://otx.alienvault.com/api/v1/indicators/%s/%s/general", itype, enc);
  http_response hr = {0};
  int hc = http_request(http, "GET", url, NULL, NULL, 0, 15000, 1, &hr);
  cJSON *j = (hc == 0 && hr.status == 200 && hr.body) ? cJSON_Parse(hr.body) : NULL;
  http_response_free(&hr);
  if (!j) return -1;                         /* OTX did not answer */

  int emitted = otx_emit_pulses(sink, target, itype, j);
  cJSON_Delete(j);
  return emitted;
}

/* AbuseIPDB: ABUSEIPDB_CHECK's implementation (ipthreat_world2.c). This file
 * had its own copy, which sent the key as a bare header LINE — the header
 * array was {"Key", key, "Accept", "application/json"}, four lines with no
 * "Name: value" among them — so every keyed call went out without a usable
 * Key header and the refusal was returned as 0 (audit 2026-12-07,
 * docs/osintsaas-port-audit-2026-12-07.tsv). */
int jo_abuseipdb_check_run(const source_ctx *ctx, intel_sink *sink);

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *t = ctx->entity;
  if (!t || !*t) return 0;

  int n = 0, failed = 0;
  if (looks_ipv4(t)) {
    jo_acc(jo_abuseipdb_check_run(ctx, sink), &n, &failed);
    jo_acc(otx_query(ctx->http, t, "IPv4", sink), &n, &failed);
  } else {
    /* domain or fallback: handle_threat_intel lands on the domain analyzer for
     * a non-IP entity; only OTX is available there (AbuseIPDB is IP-only). */
    jo_acc(otx_query(ctx->http, t, "domain", sink), &n, &failed);
  }
  /* -1 only when something failed AND nothing was obtained: an OTX refusal
   * with no AbuseIPDB key used to read as "no threat intel". */
  return (failed && n == 0) ? -1 : 0;
}

static const source_def threat_intel_def = {
  .id = "THREAT_INTEL", .collector = "osint_" "cyber",
  .name = "Threat Intel", .name_ja = "脅威インテリジェンス",
  .update_interval_sec = 0, .run = run,
  .category = "cyber", .type = "api",
  .url = "internal://osint/threat-intel",
  .description = "Threat reputation for an IP or domain (AbuseIPDB).",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(threat_intel_def)
