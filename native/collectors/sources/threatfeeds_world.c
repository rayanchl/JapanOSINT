/* collectors/sources/threatfeeds_world.c
 * OSINT services — global threat-intel feeds & blocklists. These are the real,
 * publicly downloadable abuse.ch / community feeds. Each source is either run
 * on a schedule (update_interval_sec ~1h → the newest slice is ingested as
 * intel_items) or pivoted on an entity (ctx->entity = an IP / domain / URL /
 * hash → we scan the freshly-fetched feed and emit only records that literally
 * contain the pivot value).
 *
 *   URLHAUS_GLOBAL        abuse.ch URLhaus — recent malicious URLs (JSON)
 *   THREATFOX_GLOBAL      abuse.ch ThreatFox — recent IOCs (JSON)
 *   MALWAREBAZAAR         abuse.ch MalwareBazaar — recent malware samples (POST JSON)
 *   FEODO_GLOBAL          abuse.ch Feodo Tracker — botnet C2 IP blocklist (JSON)
 *   SSLBL_GLOBAL          abuse.ch SSL Blacklist — malicious SSL certs (CSV)
 *   OPENPHISH             OpenPhish community phishing feed (text)
 *   SPAMHAUS_DROP_GLOBAL  Spamhaus DROP — hijacked/leased netblocks (text)
 *   TOR_EXITS_GLOBAL      Tor Project bulk exit-node IP list (text)
 *
 * HONESTY: every run() REAL-fetches the live feed and emits ONLY parsed real
 * records, or honest-empty (return 0) on fetch failure / no entity match.
 * Nothing is synthesized. One run() dispatches on ctx->source_id. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"
#include "_credential_notice.inc"
#include "lib/csv.h"
#include "lib/zipread.h"  /* key gates file a needs-credential notice */

/* trim CR/LF/space/quotes at both ends, in place. */
static void tf_trim(char *s) {
  if (!s) return;
  size_t n = strlen(s);
  while (n && (s[n-1]=='\r'||s[n-1]=='\n'||s[n-1]==' '||s[n-1]=='"'||s[n-1]=='\t')) s[--n]=0;
  char *p = s; while (*p==' '||*p=='"'||*p=='\t') p++;
  if (p != s) memmove(s, p, strlen(p)+1);
}

/* Emit one IOC/blocklist hit. All fields are real bytes from the live feed. */
static int tf_emit(intel_sink *sink, const char *service, const char *rectype,
                   const char *key, const char *title, const char *summary,
                   const char *body_json, const char *link, const char *published,
                   const char *tags) {
  if (!title || !*title) return 0;
  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", service);
  cJSON_AddStringToObject(props, "feed", service);
  cJSON_AddBoolToObject(props, "success", 1);
  /* every field of the record, not only the service name (rule 2; the C2
   * map pod reads $.ip from here: collectors/pod/c2_ipgeo_pod.c) */
  jo_props_absorb(props, body_json);
  char *pj = cJSON_PrintUnformatted(props);
  cJSON_Delete(props);

  intel_item it = {0};
  it.remote_key      = key ? key : title;
  it.title           = title;
  it.summary         = summary;
  it.body            = body_json;
  it.lang            = "en";
  it.published_at    = published;
  it.link            = link;
  it.record_type     = rectype;
  it.properties_json = pj;
  it.tags_json       = tags ? tags : "[\"threat-intel\"]";
  int rc = sink->emit(sink, &it);
  free(pj);
  return rc >= 0 ? 1 : 0;
}

/* ---- URLhaus recent (CSV, keyed) --------------------------------------- *
 * Since 2026-10-21 abuse.ch serves exports only with an Auth-Key:
 * https://urlhaus-api.abuse.ch/v2/files/exports/<key>/recent.csv (the old
 * keyless json_recent/ answers 410 Gone, measured 2026-12-09). Rows arrive as
 * objects named by the export's own "# id,dateadded,url,..." header
 * (tf_abusech_rows); the old JSON names are read as fallbacks. Every column
 * is kept in the record. When entity is set we filter on url/host. */
static int tf_urlhaus(const source_ctx *ctx, intel_sink *sink, cJSON *root,
                      const char *q, int max) {
  (void)ctx;
  int emitted = 0;
  cJSON *entry;
  cJSON_ArrayForEach(entry, root) {
    if (emitted >= max) break;
    cJSON *rec = cJSON_IsArray(entry) ? cJSON_GetArrayItem(entry, 0) : entry;  /* exhaustive-ok: abuse.ch wraps each record in a 1-element array */  /* exhaustive-ok: abuse.ch wraps each record in a 1-element array */  /* exhaustive-ok: abuse.ch wraps each record in a 1-element array */
    if (!cJSON_IsObject(rec)) continue;
    const char *url = jo_sv(rec, "url");
    const char *host = jo_sv(rec, "host");
    if (!url && !host) continue;
    if (q && !(url && jo_stristr(url, q)) && !(host && jo_stristr(host, q))) continue;
    const char *id   = jo_sv(rec, "id");
    const char *stat = jo_sv(rec, "url_status");
    const char *thr  = jo_sv(rec, "threat");
    const char *da   = jo_sv(rec, "date_added");
    if (!da) da = jo_sv(rec, "dateadded");
    const char *ref  = jo_sv(rec, "urlhaus_reference");
    if (!ref) ref = jo_sv(rec, "urlhaus_link");

    cJSON *data = cJSON_Duplicate(rec, 1);   /* every column of the row */
    cJSON_AddStringToObject(data, "feed", "URLhaus");
    char *bj = cJSON_PrintUnformatted(data);
    cJSON_Delete(data);

    char key[128];
    snprintf(key, sizeof key, "urlhaus|%s", id ? id : (url ? url : host));
    emitted += tf_emit(sink, "URLHAUS_GLOBAL", "malware-url", key,
                       url ? url : host, thr ? thr : stat, bj,
                       ref ? ref : url, da,
                       "[\"threat-intel\",\"malware-url\",\"urlhaus\"]");
    free(bj);
  }
  fprintf(stderr, "[URLHAUS_GLOBAL] emitted %d\n", emitted);
  return emitted;
}

/* ---- ThreatFox (CSV in a ZIP, keyed) ----------------------------------- *
 * Since 2026-10-21: https://threatfox-api.abuse.ch/v2/files/exports/<key>/full.csv.zip
 * (every IOC of the last 6 months; abuse.ch expires older ones upstream). The
 * keyless export/json/recent/ answers 410 Gone, measured 2026-12-09. Rows are
 * objects named by the export's "# first_seen_utc,ioc_id,ioc_value,..."
 * header; every column is kept. Filter on ioc_value. */
static int tf_threatfox(const source_ctx *ctx, intel_sink *sink, cJSON *root,
                        const char *q, int max) {
  (void)ctx;
  int emitted = 0;
  cJSON *entry;
  cJSON_ArrayForEach(entry, root) {
    if (emitted >= max) break;
    cJSON *rec = cJSON_IsArray(entry) ? cJSON_GetArrayItem(entry, 0) : entry;  /* exhaustive-ok: abuse.ch wraps each record in a 1-element array */
    if (!cJSON_IsObject(rec)) continue;
    const char *ioc = jo_sv(rec, "ioc_value");
    if (!ioc) ioc = jo_sv(rec, "ioc");
    if (!ioc) continue;
    if (q && !jo_stristr(ioc, q)) continue;
    const char *ioctype = jo_sv(rec, "ioc_type");
    const char *thr  = jo_sv(rec, "threat_type");
    const char *mal  = jo_sv(rec, "malware");
    const char *malp = jo_sv(rec, "malware_printable");
    const char *seen = jo_sv(rec, "first_seen_utc");
    if (!seen) seen = jo_sv(rec, "first_seen");
    const char *ref  = jo_sv(rec, "reference");

    cJSON *data = cJSON_Duplicate(rec, 1);   /* every column of the row */
    cJSON_AddStringToObject(data, "ioc", ioc);
    /* an ip:port IOC is a C2 address: name the IP so c2_ipgeo_pod can place it */
    if (ioctype && !strcmp(ioctype, "ip:port")) {
      char ipb[64];
      snprintf(ipb, sizeof ipb, "%s", ioc);
      char *colon = strrchr(ipb, ':');
      if (colon) *colon = 0;
      cJSON_AddStringToObject(data, "ip", ipb);
    }
    if (!cJSON_GetObjectItem(data, "malware") && (malp || mal))
      cJSON_AddStringToObject(data, "malware", malp ? malp : mal);
    cJSON_AddStringToObject(data, "feed", "ThreatFox");
    char *bj = cJSON_PrintUnformatted(data);
    cJSON_Delete(data);

    char key[256];
    snprintf(key, sizeof key, "threatfox|%.200s", ioc);
    emitted += tf_emit(sink, "THREATFOX_GLOBAL", "threat-ioc", key,
                       ioc, malp ? malp : (mal ? mal : thr), bj,
                       ref, seen,
                       "[\"threat-intel\",\"ioc\",\"threatfox\"]");
    free(bj);
  }
  fprintf(stderr, "[THREATFOX_GLOBAL] emitted %d\n", emitted);
  return emitted;
}

/* ---- MalwareBazaar recent (POST → JSON) -------------------------------- *
 * POST query=get_recent&selector=time to https://mb-api.abuse.ch/api/v1/
 * → { query_status:"ok", data:[ { sha256_hash, file_name, file_type,
 * signature, first_seen, tags[] } ] }. When entity is set, also try a hash/tag
 * lookup by filtering the recent list on the pivot value. */
static int tf_malwarebazaar(const source_ctx *ctx, intel_sink *sink,
                            const char *q, int max) {
  /* abuse.ch closed the anonymous MalwareBazaar API: an unauthenticated POST
   * now answers HTTP 401 {"error": "Unauthorized"} (verified by hand against
   * mb-api.abuse.ch). Every other abuse.ch feed used in this file (URLhaus,
   * ThreatFox, Feodo, SSLBL) is a static download and is still keyless — only
   * this one moved behind an Auth-Key you obtain from an abuse.ch account.
   * Declare the gate honestly instead of emitting nothing and logging an
   * opaque 401: no key → no fetch, no rows, clear log. */
  const char *authkey = jo_env("ABUSECH_AUTH_KEY");   /* legacy names: aliases (lib/joenv.c) */
  if (!authkey) {
    fprintf(stderr, "[MALWAREBAZAAR] gated (no ABUSECH_AUTH_KEY) — abuse.ch "
                    "retired anonymous API access, unauthenticated = HTTP 401\n");
    return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : "MALWAREBAZAAR", "MALWAREBAZAAR", (const char *const[]){"ABUSECH_AUTH_KEY", NULL}, NULL, NULL);
  }
  char authhdr[256];
  snprintf(authhdr, sizeof authhdr, "Auth-Key: %s", authkey);
  const char *body_post = "query=get_recent&selector=time";
  const char *hdrs[] = {
    "Content-Type: application/x-www-form-urlencoded",
    authhdr,
    NULL };
  http_response hr = {0};
  int rc = http_request(ctx->http, "POST", "https://mb-api.abuse.ch/api/v1/",
                        hdrs, body_post, strlen(body_post), 20000, 1, &hr);
  if (rc != 0 || hr.status != 200 || !hr.body) {
    fprintf(stderr, "[MALWAREBAZAAR] http status=%ld\n", hr.status);
    http_response_free(&hr);
    return -1;                       /* refused: not "no samples" */
  }
  cJSON *root = cJSON_Parse(hr.body);
  http_response_free(&hr);
  if (!root) { fprintf(stderr, "[MALWAREBAZAAR] parse fail\n"); return -1; }
  cJSON *arr = cJSON_GetObjectItem(root, "data");
  int emitted = 0;
  if (cJSON_IsArray(arr)) {
    cJSON *rec;
    cJSON_ArrayForEach(rec, arr) {
      if (emitted >= max) break;
      const char *sha = jo_sv(rec, "sha256_hash");
      const char *fn  = jo_sv(rec, "file_name");
      const char *sig = jo_sv(rec, "signature");
      if (!sha) continue;
      if (q) {
        const char *md5 = jo_sv(rec, "md5_hash");
        const char *sha1 = jo_sv(rec, "sha1_hash");
        if (!jo_stristr(sha, q) && !(fn && jo_stristr(fn, q)) &&
            !(sig && jo_stristr(sig, q)) && !(md5 && jo_stristr(md5, q)) &&
            !(sha1 && jo_stristr(sha1, q))) continue;
      }
      const char *ft  = jo_sv(rec, "file_type");
      const char *seen = jo_sv(rec, "first_seen");

      cJSON *data = cJSON_CreateObject();
      cJSON_AddStringToObject(data, "sha256_hash", sha);
      if (fn)  cJSON_AddStringToObject(data, "file_name", fn);
      if (ft)  cJSON_AddStringToObject(data, "file_type", ft);
      if (sig) cJSON_AddStringToObject(data, "signature", sig);
      if (seen) cJSON_AddStringToObject(data, "first_seen", seen);
      cJSON_AddStringToObject(data, "feed", "MalwareBazaar");
      char *bj = cJSON_PrintUnformatted(data);
      cJSON_Delete(data);

      char key[128], link[160];
      snprintf(key, sizeof key, "mb|%s", sha);
      snprintf(link, sizeof link, "https://bazaar.abuse.ch/sample/%s/", sha);
      emitted += tf_emit(sink, "MALWAREBAZAAR", "malware-sample", key,
                         fn ? fn : sha, sig ? sig : ft, bj, link, seen,
                         "[\"threat-intel\",\"malware-sample\",\"malwarebazaar\"]");
      free(bj);
    }
  }
  cJSON_Delete(root);
  fprintf(stderr, "[MALWAREBAZAAR] emitted %d\n", emitted);
  return emitted;
}

/* ---- Feodo Tracker (JSON array of C2 objects) -------------------------- *
 * https://feodotracker.abuse.ch/downloads/ipblocklist.json → array of
 * { ip_address, port, status, hostname, as_number, as_name, country, malware,
 * first_seen, last_online }. Filter on ip_address/hostname. */
static int tf_feodo(const source_ctx *ctx, intel_sink *sink, const char *body,
                    const char *q, int max) {
  (void)ctx;
  cJSON *root = cJSON_Parse(body);
  if (!cJSON_IsArray(root)) { fprintf(stderr, "[FEODO_GLOBAL] parse fail\n"); cJSON_Delete(root); return 0; }
  int emitted = 0;
  cJSON *rec;
  cJSON_ArrayForEach(rec, root) {
    if (emitted >= max) break;
    const char *ip = jo_sv(rec, "ip_address");
    const char *hn = jo_sv(rec, "hostname");
    if (!ip) continue;
    if (q && !jo_stristr(ip, q) && !(hn && jo_stristr(hn, q))) continue;
    const char *mal = jo_sv(rec, "malware");
    const char *stat = jo_sv(rec, "status");
    const char *ctry = jo_sv(rec, "country");
    const char *asn = jo_sv(rec, "as_name");
    const char *seen = jo_sv(rec, "first_seen");
    const cJSON *portj = cJSON_GetObjectItem(rec, "port");

    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "ip_address", ip);
    cJSON_AddStringToObject(data, "ip", ip);   /* c2_ipgeo_pod reads $.ip */
    if (portj && cJSON_IsNumber(portj)) cJSON_AddNumberToObject(data, "port", portj->valuedouble);
    if (hn)   cJSON_AddStringToObject(data, "hostname", hn);
    if (mal)  cJSON_AddStringToObject(data, "malware", mal);
    if (stat) cJSON_AddStringToObject(data, "status", stat);
    if (ctry) cJSON_AddStringToObject(data, "country", ctry);
    if (asn)  cJSON_AddStringToObject(data, "as_name", asn);
    if (seen) cJSON_AddStringToObject(data, "first_seen", seen);
    cJSON_AddStringToObject(data, "feed", "Feodo Tracker");
    char *bj = cJSON_PrintUnformatted(data);
    cJSON_Delete(data);

    char key[128];
    snprintf(key, sizeof key, "feodo|%s", ip);
    emitted += tf_emit(sink, "FEODO_GLOBAL", "botnet-c2", key,
                       ip, mal ? mal : "botnet C2", bj,
                       "https://feodotracker.abuse.ch/browse/", seen,
                       "[\"threat-intel\",\"botnet-c2\",\"feodo\"]");
    free(bj);
  }
  cJSON_Delete(root);
  fprintf(stderr, "[FEODO_GLOBAL] emitted %d\n", emitted);
  return emitted;
}

/* Copy comma-separated field `idx` (0-based) of `buf` into out. Returns 0 when
 * that field does not exist or is empty. */
static int tf_csv_field(const char *buf, int idx, char *out, size_t outsz) {
  const char *p = buf;
  for (int i = 0; i < idx; i++) {
    p = strchr(p, ',');
    if (!p) { out[0] = 0; return 0; }
    p++;
  }
  size_t k = 0;
  while (*p && *p != ',' && k + 1 < outsz) out[k++] = *p++;
  while (k && (out[k-1] == ' ' || out[k-1] == '\r' || out[k-1] == '\t')) k--;
  out[k] = 0;
  return out[0] ? 1 : 0;
}

/* ---- Plain-text / CSV line feeds --------------------------------------- *
 * Generic: iterate lines, skip comments (# or ;) and blanks. For each data line
 * take the indicator field, keep the remainder as detail. When entity is set,
 * only lines containing it are emitted. Every emitted indicator is a real line
 * from the live feed.
 *
 * `ind_field` < 0  → legacy behaviour: the first token up to a comma, space or
 *                    tab. Correct for one-indicator-per-line feeds (OpenPhish
 *                    URLs, Spamhaus netblocks, Tor exit IPs).
 * `ind_field` >= 0 → the Nth comma-separated column, for real CSV feeds where
 *                    column 0 is NOT the indicator. `date_field` (or -1) names
 *                    a column to carry as published_at.
 *
 * This distinction is a bug fix, not a refactor: SSLBL ships
 * "Listingdate,SHA1,Listingreason", e.g.
 *   2026-07-30 19:52:58,014d51d79c5a5c80042abedb35231581ff07c2e7,Vidar C&C
 * and the legacy rule stopped at the SPACE inside the timestamp, so every row's
 * indicator — and therefore its title AND its dedupe key — was the bare date
 * "2026-07-30". 200 certificates collapsed onto ~27 date rows and 173 were
 * silently overwritten (verified: recs=200 → 27 stored). */
static int tf_lines(intel_sink *sink, const char *body, const char *q,
                    const char *service, const char *rectype, const char *link,
                    const char *tags, int max, int ind_field, int date_field) {
  int emitted = 0;
  const char *line = body;
  while (line && *line && emitted < max) {
    const char *nl = strchr(line, '\n');
    size_t llen = nl ? (size_t)(nl - line) : strlen(line);
    if (llen && line[0] != '#' && line[0] != ';') {
      char buf[1024];
      size_t cp = llen < sizeof buf - 1 ? llen : sizeof buf - 1;
      memcpy(buf, line, cp); buf[cp] = 0;
      tf_trim(buf);
      if (buf[0] && (!q || jo_stristr(buf, q))) {
        char ind[512];
        char pub[128]; pub[0] = 0;
        int have = 0;
        if (ind_field >= 0) {
          have = tf_csv_field(buf, ind_field, ind, sizeof ind);
          if (date_field >= 0) tf_csv_field(buf, date_field, pub, sizeof pub);
        } else {
          size_t k = 0;
          for (const char *p = buf; *p && p[0] != ',' && p[0] != ' ' && p[0] != '\t'
                                      && k < sizeof ind - 1; p++)
            ind[k++] = *p;
          ind[k] = 0;
          have = ind[0] ? 1 : 0;
        }
        if (have) {
          const char *detail = (strlen(ind) < strlen(buf)) ? buf : NULL;
          char key[600];
          snprintf(key, sizeof key, "%s|%.512s", service, ind);
          emitted += tf_emit(sink, service, rectype, key, ind, detail,
                             NULL, link, pub[0] ? pub : NULL, tags);
        }
      }
    }
    if (!nl) break;
    line = nl + 1;
  }
  fprintf(stderr, "[%s] emitted %d\n", service, emitted);
  return emitted;
}

/* ---- abuse.ch keyed exports (URLhaus, ThreatFox) ------------------------ *
 * The export's header is a COMMENT line ("# id,dateadded,url,..." /
 * "# \"first_seen_utc\",\"ioc_id\",..."), so a plain CSV read with "#" comments
 * would name every column col0..colN. Take the last comment line that names
 * `must` as the header and parse header + data lines as one CSV. */
static cJSON *tf_abusech_rows(const char *text, const char *must) {
  const char *hdr = NULL; size_t hlen = 0;
  size_t cap = strlen(text) + 2, o = 0;
  char *buf = malloc(cap + 1024);
  if (!buf) return NULL;
  const char *line = text;
  /* pass 1: the header */
  while (line && *line) {
    const char *nl = strchr(line, '\n');
    size_t L = nl ? (size_t)(nl - line) : strlen(line);
    if (L && line[0] == '#') {
      const char *h = line + 1;
      while (h < line + L && (*h == ' ' || *h == '\t')) h++;
      size_t hl = (size_t)(line + L - h);
      while (hl && (h[hl - 1] == '\r' || h[hl - 1] == ' ')) hl--;
      if (hl < 1000 && jo_memmem(h, hl, must, strlen(must)) && memchr(h, ',', hl)) { hdr = h; hlen = hl; }
    }
    line = nl ? nl + 1 : NULL;
  }
  if (!hdr) { free(buf); return NULL; }
  memcpy(buf, hdr, hlen); o = hlen; buf[o++] = '\n';
  /* pass 2: every data line */
  for (line = text; line && *line; ) {
    const char *nl = strchr(line, '\n');
    size_t L = nl ? (size_t)(nl - line) + 1 : strlen(line);
    if (line[0] != '#' && o + L < cap + 1024) { memcpy(buf + o, line, L); o += L; }
    line = nl ? nl + 1 : NULL;
  }
  buf[o] = 0;
  cJSON *rows = csv_parse(buf, 1);
  free(buf);
  return rows;
}

static int tf_abusech_keyed(const source_ctx *ctx, intel_sink *sink,
                            const char *id, const char *url_fmt, int zipped,
                            const char *q, int max) {
  const char *key = jo_env("ABUSECH_AUTH_KEY");   /* legacy names: aliases (lib/joenv.c) */
  if (!key) {
    fprintf(stderr, "[%s] gated (no ABUSECH_AUTH_KEY): abuse.ch exports need an "
                    "Auth-Key since 2026-10-21; the keyless URL answers 410\n", id);
    return jo_needs_credential(sink, id, id,
        (const char *const[]){"ABUSECH_AUTH_KEY", NULL}, NULL, NULL);
  }
  char url[512];
  snprintf(url, sizeof url, url_fmt, key);
  http_response hr = {0};
  /* retries 0: a 429/4xx is not retried (a retried rate limit becomes a ban) */
  int rc = http_request(ctx->http, "GET", url, NULL, NULL, 0, 120000, 0, &hr);
  if (rc != 0 || hr.status != 200 || !hr.body) {
    /* the URL carries the key: log the status only */
    fprintf(stderr, "[%s] export fetch failed (status %ld)\n", id, hr.status);
    long st = hr.status;
    http_response_free(&hr);
    return jo_fail_rc(st, 0);
  }
  char *text = NULL;
  if (zipped) {
    size_t n = 0;
    text = zip_first_entry(hr.body, hr.body_len, &n);
    if (!text) fprintf(stderr, "[%s] 200 body is not the expected ZIP\n", id);
  } else {
    text = strdup(hr.body);
  }
  http_response_free(&hr);
  if (!text) return -1;
  cJSON *rows = tf_abusech_rows(text, zipped ? "ioc_value" : "dateadded");
  free(text);
  if (!rows) { fprintf(stderr, "[%s] export has no header line: not the feed\n", id); return -1; }
  if (zipped) tf_threatfox(ctx, sink, rows, q, max);
  else        tf_urlhaus(ctx, sink, rows, q, max);
  cJSON_Delete(rows);
  return 0;
}

/* ---- dispatch ----------------------------------------------------------- */
typedef enum { M_URLHAUS, M_THREATFOX, M_MALWAREBAZAAR, M_FEODO, M_TEXT } tf_mode;
typedef struct {
  const char *id, *url, *rectype, *tags;
  tf_mode mode;
  int ind_field;      /* M_TEXT: CSV column of the indicator, -1 = first token */
  int date_field;     /* M_TEXT: CSV column to carry as published_at, -1 = none */
} tf_row;

static const tf_row ROWS[] = {
  /* %s = the Auth-Key (ABUSECH_AUTH_KEY); never logged. */
  { "URLHAUS_GLOBAL",   "https://urlhaus-api.abuse.ch/v2/files/exports/%s/recent.csv",
    "malware-url", "[\"threat-intel\",\"malware-url\",\"urlhaus\"]", M_URLHAUS, -1, -1 },
  /* URLHAUS_RECENT read the keyless csv_recent (the same 30-day file) as an
   * hp row until abuse.ch answered it 410 (keyed since 2026-10-21, measured
   * 2026-12-11). A duplicate stays registered and runs the one better
   * implementation: this keyed reader. The keyed export carries the key in
   * its PATH, which an hp row would print and store in a fetch-failure
   * record; this reader logs the status only. (The keyed API alternative,
   * /v1/urls/recent/, is the endpoint urlhaus-jp already reads.) */
  { "URLHAUS_RECENT",   "https://urlhaus-api.abuse.ch/v2/files/exports/%s/recent.csv",
    "malware-url", "[\"threat\",\"malware\",\"url\",\"abuse\"]", M_URLHAUS, -1, -1 },
  { "THREATFOX_GLOBAL", "https://threatfox-api.abuse.ch/v2/files/exports/%s/full.csv.zip",
    "threat-ioc", "[\"threat-intel\",\"ioc\",\"threatfox\"]", M_THREATFOX, -1, -1 },
  { "MALWAREBAZAAR",    "https://mb-api.abuse.ch/api/v1/",
    "malware-sample", "[\"threat-intel\",\"malware-sample\"]", M_MALWAREBAZAAR, -1, -1 },
  { "FEODO_GLOBAL",     "https://feodotracker.abuse.ch/downloads/ipblocklist.json",
    "botnet-c2", "[\"threat-intel\",\"botnet-c2\",\"feodo\"]", M_FEODO, -1, -1 },
  /* CSV header: Listingdate,SHA1,Listingreason → indicator is column 1. */
  { "SSLBL_GLOBAL",     "https://sslbl.abuse.ch/blacklist/sslblacklist.csv",
    "malicious-ssl-cert", "[\"threat-intel\",\"ssl-blacklist\",\"sslbl\"]", M_TEXT, 1, 0 },
  { "OPENPHISH",        "https://openphish.com/feed.txt",
    "phishing-url", "[\"threat-intel\",\"phishing\",\"openphish\"]", M_TEXT, -1, -1 },
  { "SPAMHAUS_DROP_GLOBAL", "https://www.spamhaus.org/drop/drop.txt",
    "hijacked-netblock", "[\"threat-intel\",\"drop\",\"spamhaus\"]", M_TEXT, -1, -1 },
  { "TOR_EXITS_GLOBAL", "https://check.torproject.org/torbulkexitlist",
    "tor-exit-node", "[\"threat-intel\",\"tor-exit\"]", M_TEXT, -1, -1 },
};

static int run(const source_ctx *ctx, intel_sink *sink) {
  /* entity is optional: NULL on a scheduled feed run (ingest recent slice),
   * set on an OSINT pivot (filter feed to the pivot value). */
  const char *q = (ctx->entity && *ctx->entity) ? ctx->entity : NULL;

  for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
    if (strcmp(ctx->source_id, ROWS[i].id) != 0) continue;
    const tf_row *r = &ROWS[i];
    /* Every record the export holds (rule 2). These were capped at 200
     * (100 on a pivot) with no notice: Feodo's list and ThreatFox's recent
     * export both run past 200, so the rest was dropped at a seam. The
     * exports are already bounded upstream ("recent"). */
    int max = INT_MAX;

    if (r->mode == M_MALWAREBAZAAR) {
      /* its gate (jo_needs_credential) and its refusals reach the caller */
      return tf_malwarebazaar(ctx, sink, q, max) < 0 ? -1 : 0;
    }
    if (r->mode == M_URLHAUS || r->mode == M_THREATFOX)
      return tf_abusech_keyed(ctx, sink, r->id, r->url, r->mode == M_THREATFOX, q, max);

    const char *hdrs[] = {
      "Accept: application/json, text/csv, text/plain, */*",
      NULL };
    char *body = jo_get(ctx, r->url, hdrs, r->id);
    if (!body) return jo_fail_rc(jo_last_status(), 0);                     /* 2026-11-07: a failed fetch is -1, not an honest empty */

    switch (r->mode) {
      case M_FEODO:     tf_feodo(ctx, sink, body, q, max); break;
      case M_TEXT:
      default:          tf_lines(sink, body, q, r->id, r->rectype, r->url, r->tags, max,
                                 r->ind_field, r->date_field); break;
    }
    free(body);
    return 0;                                /* honest empty is not an error */
  }
  return -1;
}

#define TF_DEF(SYM, ID, NAME, NAMEJA, INTERVAL, URL, DESC) \
  static const source_def SYM = { .id = ID, .collector = "cyber", .name = NAME, \
    .name_ja = NAMEJA, .update_interval_sec = INTERVAL, .run = run, \
    .category = "cyber", .type = "dataset", .url = URL, .description = DESC, \
    .layer = NULL, .free_tier = 1 }; \
  REGISTER_SOURCE(SYM)

TF_DEF(tf_urlhaus_def, "URLHAUS_GLOBAL", "URLhaus Malicious URLs", "URLhaus 悪性URL",
  3600, "https://urlhaus.abuse.ch/",
  "abuse.ch URLhaus — 30-day malicious URL export (keyed CSV, ABUSECH_AUTH_KEY); pivot on URL/host");
/* Category "threat" as it had as an hp row, so it keeps its map layer. */
static const source_def tf_urlhaus_recent_def = { .id = "URLHAUS_RECENT", .collector = "cyber",
  .name = "URLhaus — malware distribution URLs", .name_ja = "URLhaus マルウェア配布URL",
  .update_interval_sec = 3600, .run = run, .category = "threat", .type = "dataset",
  .url = "https://urlhaus.abuse.ch",
  .description = "URLs actively serving malware, each with the submission date, threat "
    "type, the payload tags, the reporter and the hosting status (the 30-day URLhaus "
    "export; needs a free abuse.ch Auth-Key, ABUSECH_AUTH_KEY)",
  .layer = NULL, .free_tier = 1 };
REGISTER_SOURCE(tf_urlhaus_recent_def)
TF_DEF(tf_threatfox_def, "THREATFOX_GLOBAL", "ThreatFox IOCs", "ThreatFox 脅威指標",
  3600, "https://threatfox.abuse.ch/",
  "abuse.ch ThreatFox — full IOC export (keyed CSV zip, ABUSECH_AUTH_KEY); pivot on ioc value");
TF_DEF(tf_mb_def, "MALWAREBAZAAR", "MalwareBazaar Samples", "MalwareBazaar 検体",
  3600, "https://bazaar.abuse.ch/",
  "abuse.ch MalwareBazaar — recent malware samples (POST JSON); pivot on hash/name/signature");
TF_DEF(tf_feodo_def, "FEODO_GLOBAL", "Feodo Tracker C2 IPs", "Feodo Tracker C2 IP",
  3600, "https://feodotracker.abuse.ch/",
  "abuse.ch Feodo Tracker — botnet C2 IP blocklist (keyless JSON); pivot on IP/hostname");
TF_DEF(tf_sslbl_def, "SSLBL_GLOBAL", "SSL Blacklist", "SSL ブラックリスト",
  3600, "https://sslbl.abuse.ch/",
  "abuse.ch SSL Blacklist — malicious SSL certificate blacklist (keyless CSV); pivot on SHA1/IP");
TF_DEF(tf_openphish_def, "OPENPHISH", "OpenPhish Feed", "OpenPhish フィード",
  3600, "https://openphish.com/",
  "OpenPhish community phishing URL feed (keyless text); pivot on URL/host");
TF_DEF(tf_spamhaus_def, "SPAMHAUS_DROP_GLOBAL", "Spamhaus DROP", "Spamhaus DROP",
  3600, "https://www.spamhaus.org/drop/",
  "Spamhaus DROP — hijacked/leased netblocks (keyless text); pivot on CIDR");
TF_DEF(tf_tor_def, "TOR_EXITS_GLOBAL", "Tor Exit Nodes", "Tor 出口ノード",
  3600, "https://check.torproject.org/",
  "Tor Project bulk exit-node IP list (keyless text); pivot on IP");
