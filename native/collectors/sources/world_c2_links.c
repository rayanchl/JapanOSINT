/* collectors/sources/world_c2_links.c — OBSERVED malware links: the host that
 * served a sample -> the C2 that sample reports to.
 *
 * WHY THIS EXISTS AND WHAT IT REPLACES. OSIRIS drew "malware arcs" as a
 * minimum spanning tree joining C2 servers of the same family by distance
 * (src/lib/net-intel-arcs.ts, ported in the stale Node clone as
 * server/src/world/cyber/arcs.js). Those lines were DERIVED — two servers
 * running the same family were never observed talking to each other — so they
 * were left out. This source draws a line only where two abuse.ch records,
 * each an observation, join two addresses through one sample:
 *
 *   ThreatFox IOC  (botnet_cc, ip:port)  --malware_samples-->  sha256
 *   URLhaus payload sha256               --urls----------->    URL that served it
 *
 * ThreatFox states the C2 belongs to that sample (its "malware_samples" list
 * on the IOC — https://threatfox.abuse.ch/api/ "Query an IOC by ID"); URLhaus
 * states the sample was downloaded from that URL (its "urls" list on the
 * payload — https://urlhaus-api.abuse.ch/ "Query payload information"). The
 * link is therefore "a payload served from host A is the sample whose C2 is
 * B": both halves observed by abuse.ch, nothing inferred by distance, family
 * or AS. Each row carries both evidence record ids (ThreatFox IOC id, URLhaus
 * url_id), the sample hash, first/last seen and the family.
 *
 * INPUT. The C2 IOCs are the ones THREATFOX_GLOBAL already stored
 * (threatfeeds_world.c: the keyed full export, an `ip` field on ip:port rows).
 * This source spends one ThreatFox "ioc" request per IOC and one URLhaus
 * "payload" request per distinct sample, so it walks the stored IOCs in id
 * order, JO_C2_LINKS_IOCS (default 100) a run, and resumes from the last id
 * the next run (ctx->resume_*). What a run did not reach is stated in-band
 * (collector-truncation-notice), never only in a log.
 *
 * GEOMETRY. Both ends are placed the way the malware-c2 points are: at
 * ip-api.com's estimate of where the ADDRESS is registered/hosted, read from
 * ipgeo_cache (collectors/pod/c2_ipgeo_pod.c, the one ip-api client, which also
 * locates the endpoints of these rows). A row gets a LineString [host, C2]
 * only when BOTH addresses are located; otherwise it is stored with no point
 * and properties.geo_status says which end is missing. A distribution URL
 * whose host is a domain name has no address stated by URLhaus, so that end
 * is never located (resolving the name today would not say where it was
 * served from then). lat/lon of a drawn row are the C2 end.
 *
 * CREDENTIAL. ThreatFox and URLhaus APIs need an abuse.ch Auth-Key since 2026
 * (ABUSECH_AUTH_KEY, the same key THREATFOX_GLOBAL uses). Without it the run
 * files a needs-credential notice and fetches nothing. */
#include "source.h"
#include "core/db.h"
#include "third_party/cJSON.h"
#include "lib/joenv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"
#include "_credential_notice.inc"

#define LNK_ID        "c2-observed-links"
#define TF_API        "https://threatfox-api.abuse.ch/api/v1/"
#define UH_PAYLOAD    "https://urlhaus-api.abuse.ch/v1/payload/"

/* ── pure helpers (tests/unit/test_c2_links.c) ─────────────────────────── */

static int lnk_is_ipv4(const char *s) {
  int parts = 0, v = -1;
  if (!s || !*s) return 0;
  for (const char *p = s; ; p++) {
    if (*p >= '0' && *p <= '9') {
      v = (v < 0 ? 0 : v) * 10 + (*p - '0');
      if (v > 255) return 0;
    } else if (*p == '.' || *p == 0) {
      if (v < 0) return 0;
      parts++; v = -1;
      if (!*p) break;
    } else return 0;
  }
  return parts == 4;
}

/* Host of an http(s) URL into `out` (lower-cased, no port, no userinfo).
 * Returns 1 when a host was found. */
static int lnk_url_host(const char *url, char *out, size_t cap) {
  if (!url || cap < 2) return 0;
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  const char *end = p + strcspn(p, "/?#");
  const char *at = NULL;
  for (const char *q = p; q < end; q++) if (*q == '@') at = q;
  if (at) p = at + 1;
  const char *colon = NULL;
  if (*p == '[') {                       /* IPv6 literal: kept as written */
    const char *rb = memchr(p, ']', (size_t)(end - p));
    if (!rb) return 0;
    end = rb + 1;
  } else {
    colon = memchr(p, ':', (size_t)(end - p));
    if (colon) end = colon;
  }
  size_t n = (size_t)(end - p);
  if (!n || n >= cap) return 0;
  for (size_t i = 0; i < n; i++) {
    char c = p[i];
    out[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
  }
  out[n] = 0;
  return 1;
}

/* "1.2.3.4:443" -> ip "1.2.3.4", port "443". Returns 1 on an IPv4 ip:port. */
static int lnk_split_ipport(const char *ioc, char *ip, size_t ipcap,
                            char *port, size_t portcap) {
  if (!ioc) return 0;
  const char *c = strrchr(ioc, ':');
  size_t n = c ? (size_t)(c - ioc) : strlen(ioc);
  if (!n || n >= ipcap) return 0;
  memcpy(ip, ioc, n); ip[n] = 0;
  snprintf(port, portcap, "%s", c ? c + 1 : "");
  return lnk_is_ipv4(ip);
}

/* The earlier / later of two "YYYY-MM-DD[ hh:mm:ss UTC]" stamps (string order
 * is time order for this shape). NULL/empty loses. */
static const char *lnk_min(const char *a, const char *b) {
  if (!a || !*a) return (b && *b) ? b : NULL;
  if (!b || !*b) return a;
  return strcmp(a, b) <= 0 ? a : b;
}
static const char *lnk_max(const char *a, const char *b) {
  if (!a || !*a) return (b && *b) ? b : NULL;
  if (!b || !*b) return a;
  return strcmp(a, b) >= 0 ? a : b;
}

/* ThreatFox wraps a result in {"query_status":"ok","data":…}; the documented
 * sample for "ioc" shows the object bare. Accept both; NULL when the answer
 * is not a usable IOC object. */
static const cJSON *lnk_tf_ioc_obj(const cJSON *root) {
  if (!cJSON_IsObject(root)) return NULL;
  const cJSON *d = cJSON_GetObjectItem(root, "data");
  if (cJSON_IsObject(d)) return d;
  if (cJSON_IsArray(d) && cJSON_GetArraySize(d) == 1) {
    const cJSON *e = cJSON_GetArrayItem(d, 0);  /* exhaustive-ok: taken only when the array holds exactly one IOC */
    return cJSON_IsObject(e) ? e : NULL;
  }
  if (cJSON_GetObjectItem(root, "malware_samples") || cJSON_GetObjectItem(root, "ioc"))
    return root;
  return NULL;
}

/* ipgeo_cache lookup: 1 and the point when ip-api placed this address. */
static int lnk_geo(db_handle *db, const char *ip, double *lat, double *lon,
                   cJSON **block) {
  if (!db || !db->h || !ip) return 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h,
        "SELECT lat,lon,country_code,country,region,city,isp,org,asn,fetched_at"
        " FROM ipgeo_cache WHERE ip=?1 AND status='success'"
        " AND lat IS NOT NULL AND lon IS NOT NULL", -1, &s, NULL) != SQLITE_OK)
    return 0;
  sqlite3_bind_text(s, 1, ip, -1, SQLITE_TRANSIENT);
  int ok = 0;
  if (sqlite3_step(s) == SQLITE_ROW) {
    *lat = sqlite3_column_double(s, 0);
    *lon = sqlite3_column_double(s, 1);
    if (block) {
      cJSON *g = cJSON_CreateObject();
      cJSON_AddStringToObject(g, "provider", "ip-api.com");
      cJSON_AddStringToObject(g, "basis",
        "ip-api.com geolocation of the IP address (where the address is "
        "registered/hosted, not where its operator is)");
      cJSON_AddStringToObject(g, "ip", ip);
      static const char *names[] = { "country_code", "country", "region", "city",
                                     "isp", "org", "as", "looked_up_at" };
      for (int i = 0; i < 8; i++) {
        const unsigned char *v = sqlite3_column_text(s, 2 + i);
        if (v && *v) cJSON_AddStringToObject(g, names[i], (const char *)v);
      }
      *block = g;
    }
    ok = 1;
  }
  sqlite3_finalize(s);
  return ok;
}

/* ── network ───────────────────────────────────────────────────────────── */

static cJSON *lnk_post(const source_ctx *ctx, const char *url, const char *ctype,
                       const char *body, const char *authhdr, long *status) {
  const char *hdrs[] = { ctype, authhdr, NULL };
  http_response hr = {0};
  int rc = http_request(ctx->http, "POST", url, hdrs, body, strlen(body),
                        30000, 1, &hr);
  *status = rc != 0 ? 0 : hr.status;
  if (rc != 0 || hr.status != 200 || !hr.body) {
    http_response_free(&hr);
    return NULL;
  }
  cJSON *j = cJSON_Parse(hr.body);
  http_response_free(&hr);
  if (!j) *status = -1;                   /* a 200 that is not JSON */
  return j;
}

/* ── one link row ──────────────────────────────────────────────────────── */

typedef struct {
  const char *ioc_id, *c2_ip, *c2_port, *ioc, *family, *malware;
  const char *tf_first, *tf_last, *tf_ref, *tf_reporter, *tf_conf;
  const char *sha256, *md5, *sample_ts;
  const cJSON *payload;                   /* the URLhaus payload object      */
  const cJSON *url;                       /* one element of payload.urls     */
} lnk_t;

static int lnk_emit(const source_ctx *ctx, intel_sink *sink, const lnk_t *L,
                    int *drawn) {
  const char *u      = jo_sv(L->url, "url");
  const char *url_id = jo_sv(L->url, "url_id");
  const char *u_first = jo_sv(L->url, "firstseen");
  const char *u_last  = jo_sv(L->url, "lastseen");
  char host[256] = "";
  if (!u || !lnk_url_host(u, host, sizeof host)) return 0;
  int host_is_ip = lnk_is_ipv4(host);

  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "relation", "payload-host-to-c2");
  cJSON_AddStringToObject(p, "basis",
    "Observed by abuse.ch, not inferred: URLhaus records the sample being "
    "served from the distribution URL, and ThreatFox lists the same sample "
    "on the C2 indicator.");
  cJSON_AddStringToObject(p, "family", L->family ? L->family : "unknown");
  if (L->malware) cJSON_AddStringToObject(p, "malware", L->malware);

  cJSON *from = cJSON_CreateObject();
  cJSON_AddStringToObject(from, "role", "payload distribution host");
  cJSON_AddStringToObject(from, "host", host);
  cJSON_AddItemToObject(from, "urlhaus_url", cJSON_Duplicate(L->url, 1));
  cJSON_AddItemToObject(p, "from", from);
  cJSON *to = cJSON_CreateObject();
  cJSON_AddStringToObject(to, "role", "command-and-control server");
  cJSON_AddStringToObject(to, "ip", L->c2_ip);
  if (L->c2_port && *L->c2_port) cJSON_AddStringToObject(to, "port", L->c2_port);
  if (L->ioc) cJSON_AddStringToObject(to, "ioc", L->ioc);
  cJSON_AddItemToObject(p, "to", to);
  /* flat copies the pod and the map read without walking objects */
  if (host_is_ip) cJSON_AddStringToObject(p, "from_ip", host);
  cJSON_AddStringToObject(p, "to_ip", L->c2_ip);

  cJSON *payload = cJSON_Duplicate(L->payload, 1);
  cJSON_DeleteItemFromObject(payload, "urls");   /* each URL is its own row */
  cJSON_AddItemToObject(p, "sample", payload);
  cJSON_AddStringToObject(p, "sha256", L->sha256);

  cJSON *ev = cJSON_CreateArray();
  cJSON *e1 = cJSON_CreateObject();
  cJSON_AddStringToObject(e1, "source", "ThreatFox");
  cJSON_AddStringToObject(e1, "record", L->ioc_id);
  char link1[160];
  snprintf(link1, sizeof link1, "https://threatfox.abuse.ch/ioc/%s/", L->ioc_id);
  cJSON_AddStringToObject(e1, "link", link1);
  cJSON_AddStringToObject(e1, "states", "IOC lists this sample in malware_samples");
  if (L->tf_first) cJSON_AddStringToObject(e1, "first_seen", L->tf_first);
  if (L->tf_last)  cJSON_AddStringToObject(e1, "last_seen", L->tf_last);
  if (L->sample_ts) cJSON_AddStringToObject(e1, "sample_time_stamp", L->sample_ts);
  if (L->tf_ref)   cJSON_AddStringToObject(e1, "reference", L->tf_ref);
  if (L->tf_reporter) cJSON_AddStringToObject(e1, "reporter", L->tf_reporter);
  if (L->tf_conf)  cJSON_AddStringToObject(e1, "confidence_level", L->tf_conf);
  cJSON_AddItemToArray(ev, e1);
  cJSON *e2 = cJSON_CreateObject();
  cJSON_AddStringToObject(e2, "source", "URLhaus");
  if (url_id) cJSON_AddStringToObject(e2, "record", url_id);
  const char *ref = jo_sv(L->url, "urlhaus_reference");
  if (ref) cJSON_AddStringToObject(e2, "link", ref);
  cJSON_AddStringToObject(e2, "states", "payload served from this URL");
  if (u_first) cJSON_AddStringToObject(e2, "first_seen", u_first);
  if (u_last)  cJSON_AddStringToObject(e2, "last_seen", u_last);
  cJSON_AddItemToArray(ev, e2);
  cJSON_AddItemToObject(p, "evidence", ev);

  const char *first = lnk_min(L->tf_first, u_first);
  const char *last  = lnk_max(lnk_max(L->tf_last, u_last), lnk_max(L->tf_first, u_first));
  if (first) cJSON_AddStringToObject(p, "first_seen", first);
  if (last)  cJSON_AddStringToObject(p, "last_seen", last);

  /* geometry: both ends located, or none */
  double la = 0, loa = 0, lb = 0, lob = 0;
  cJSON *ga = NULL, *gb = NULL;
  int have_a = host_is_ip && lnk_geo(ctx->db, host, &la, &loa, &ga);
  int have_b = lnk_geo(ctx->db, L->c2_ip, &lb, &lob, &gb);
  if (ga) cJSON_AddItemToObject(p, "ip_geo_from", ga);
  if (gb) cJSON_AddItemToObject(p, "ip_geo_to", gb);
  cJSON_AddStringToObject(p, "geo_precision",
    "ip-registration estimate (ip-api.com) at both ends");
  const char *gs = (have_a && have_b) ? "both ends located"
                 : !host_is_ip ? "not drawn: the distribution host is a domain name; URLhaus states no address for it"
                 : (!have_a && !have_b) ? "not drawn yet: neither address located (c2-ipgeo pod pending)"
                 : !have_a ? "not drawn yet: distribution host not located (c2-ipgeo pod pending or ip-api could not place it)"
                 : "not drawn yet: C2 address not located (c2-ipgeo pod pending or ip-api could not place it)";
  cJSON_AddStringToObject(p, "geo_status", gs);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);

  char key[256], title[400], geom[256];
  snprintf(key, sizeof key, "tf%s|%.64s|uh%s", L->ioc_id, L->sha256,
           url_id ? url_id : host);
  snprintf(title, sizeof title, "%s: %s -> %s%s%s", L->family ? L->family : "malware",
           host, L->c2_ip, (L->c2_port && *L->c2_port) ? ":" : "",
           (L->c2_port && *L->c2_port) ? L->c2_port : "");
  intel_item it = {0};
  it.remote_key      = key;
  it.title           = title;
  it.summary         = "Payload host -> C2, observed (URLhaus + ThreatFox)";
  it.lang            = "en";
  it.link            = link1;
  it.published_at    = first;
  it.record_type     = "malware-observed-link";
  it.properties_json = pj;
  it.tags_json       = "[\"threat-intel\",\"malware-link\",\"abuse.ch\"]";
  if (have_a && have_b) {
    snprintf(geom, sizeof geom,
             "{\"type\":\"LineString\",\"coordinates\":[[%.6f,%.6f],[%.6f,%.6f]]}",
             loa, la, lob, lb);
    it.has_geo = 1; it.lat = lb; it.lon = lob;
    it.geometry_geojson = geom;
    (*drawn)++;
  }
  int rc = sink->emit(sink, &it);
  free(pj);
  return rc >= 0 ? 1 : 0;
}

/* ── run ───────────────────────────────────────────────────────────────── */

typedef struct { char sha[72]; cJSON *payload; } lnk_seen;   /* per-run cache */

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *key = jo_getenv("ABUSECH_AUTH_KEY");
  if (!key || !*key) key = jo_getenv("ABUSE_CH_AUTH_KEY");
  if (!key || !*key)
    return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : LNK_ID,
      "abuse.ch ThreatFox + URLhaus API",
      (const char *const[]){"ABUSECH_AUTH_KEY", "ABUSE_CH_AUTH_KEY", NULL},
      TF_API, "free Auth-Key at https://auth.abuse.ch/");
  if (!ctx->db || !ctx->db->h) {
    fprintf(stderr, "[" LNK_ID "] no database handle: nothing to read the C2 IOCs from\n");
    return -1;
  }
  char authhdr[300];
  snprintf(authhdr, sizeof authhdr, "Auth-Key: %s", key);
  int budget = jo_env_int_strict("JO_C2_LINKS_IOCS", 100, 1, 5000);
  long long after = 0;
  if (!ctx->entity && ctx->resume_in) sscanf(ctx->resume_in, "id=%lld", &after);
  const char *q = (ctx->entity && *ctx->entity) ? ctx->entity : NULL;

  /* The stored botnet_cc ip:port IOCs, in ThreatFox id order. */
  const char *sql =
    "SELECT json_extract(properties,'$.ioc_id'), json_extract(properties,'$.ip'),"
    "       COALESCE(json_extract(properties,'$.ioc_value'), json_extract(properties,'$.ioc'))"
    "  FROM intel_items WHERE source_id='THREATFOX_GLOBAL'"
    "   AND json_extract(properties,'$.ip') IS NOT NULL"
    "   AND json_extract(properties,'$.ioc_id') IS NOT NULL"
    "   AND COALESCE(json_extract(properties,'$.threat_type'),'botnet_cc')='botnet_cc'"
    "   AND CAST(json_extract(properties,'$.ioc_id') AS INTEGER) > ?1"
    "   AND (?2 IS NULL OR json_extract(properties,'$.ip')=?2)"
    " ORDER BY CAST(json_extract(properties,'$.ioc_id') AS INTEGER)";
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(ctx->db->h, sql, -1, &s, NULL) != SQLITE_OK) {
    fprintf(stderr, "[" LNK_ID "] IOC query failed: %s\n", sqlite3_errmsg(ctx->db->h));
    return -1;
  }
  sqlite3_bind_int64(s, 1, after);
  if (q) sqlite3_bind_text(s, 2, q, -1, SQLITE_TRANSIENT);
  else   sqlite3_bind_null(s, 2);

  int cap = budget, n = 0;
  long long remaining = 0;
  char (*ids)[24] = calloc((size_t)cap, sizeof *ids);
  char (*iocs)[96] = calloc((size_t)cap, sizeof *iocs);
  while (ids && iocs && sqlite3_step(s) == SQLITE_ROW) {
    if (n >= cap) { remaining++; continue; }        /* counted, not read */
    const unsigned char *id = sqlite3_column_text(s, 0);
    const unsigned char *ioc = sqlite3_column_text(s, 2);
    if (!id || !ioc) continue;
    snprintf(ids[n], sizeof ids[0], "%s", (const char *)id);
    snprintf(iocs[n], sizeof iocs[0], "%s", (const char *)ioc);
    n++;
  }
  sqlite3_finalize(s);
  if (!ids || !iocs) { free(ids); free(iocs); return -1; }

  int ncache = 0, ccap = 64;
  lnk_seen *cache = calloc((size_t)ccap, sizeof *cache);
  int emitted = 0, drawn = 0, iocs_read = 0, samples = 0, no_samples = 0,
      uh_none = 0, failed = 0, url_capped = 0;
  long fail_status = 0;
  char last_id[24] = "";
  for (int i = 0; i < n && cache; i++) {
    if (ctx->cancel && *ctx->cancel) break;
    char body[96];
    snprintf(body, sizeof body, "{\"query\":\"ioc\",\"id\":%s}", ids[i]);
    long st = 0;
    cJSON *tf = lnk_post(ctx, TF_API, "Content-Type: application/json", body, authhdr, &st);
    if (!tf) { failed++; fail_status = st; break; }   /* refused: stop, resume here */
    snprintf(last_id, sizeof last_id, "%s", ids[i]);
    iocs_read++;
    const cJSON *io = lnk_tf_ioc_obj(tf);
    const char *qs = jo_sv(tf, "query_status");
    if (!io) {
      if (!qs || strcmp(qs, "ok")) no_samples++;      /* "no_result" etc. */
      cJSON_Delete(tf);
      continue;
    }
    lnk_t L = {0};
    char ip[64], port[16];
    if (!lnk_split_ipport(jo_sv(io, "ioc") ? jo_sv(io, "ioc") : iocs[i],
                          ip, sizeof ip, port, sizeof port)) {
      cJSON_Delete(tf);
      continue;
    }
    L.ioc_id = ids[i]; L.c2_ip = ip; L.c2_port = port;
    L.ioc = jo_sv(io, "ioc");
    L.family = jo_sv(io, "malware_printable");
    L.malware = jo_sv(io, "malware");
    L.tf_first = jo_sv(io, "first_seen");
    L.tf_last = jo_sv(io, "last_seen");
    L.tf_ref = jo_sv(io, "reference");
    L.tf_reporter = jo_sv(io, "reporter");
    char conf[16] = "";
    const cJSON *cl = cJSON_GetObjectItem(io, "confidence_level");
    if (cJSON_IsNumber(cl)) { snprintf(conf, sizeof conf, "%d", cl->valueint); L.tf_conf = conf; }
    const cJSON *ms = cJSON_GetObjectItem(io, "malware_samples");
    if (!cJSON_IsArray(ms) || !cJSON_GetArraySize(ms)) { no_samples++; cJSON_Delete(tf); continue; }
    const cJSON *smp;
    cJSON_ArrayForEach(smp, ms) {
      const char *sha = jo_sv(smp, "sha256_hash");
      if (!sha || strlen(sha) != 64) continue;
      samples++;
      cJSON *pl = NULL;
      for (int c = 0; c < ncache; c++) if (!strcmp(cache[c].sha, sha)) { pl = cache[c].payload; break; }
      if (!pl) {
        char pb[128];
        snprintf(pb, sizeof pb, "sha256_hash=%s", sha);
        long st2 = 0;
        pl = lnk_post(ctx, UH_PAYLOAD, "Content-Type: application/x-www-form-urlencoded",
                      pb, authhdr, &st2);
        if (!pl) { failed++; fail_status = st2; continue; }
        if (ncache == ccap) {
          lnk_seen *c2 = realloc(cache, sizeof *cache * (size_t)(ccap * 2));
          if (!c2) { cJSON_Delete(pl); break; }
          cache = c2; ccap *= 2;
        }
        snprintf(cache[ncache].sha, sizeof cache[0].sha, "%s", sha);
        cache[ncache].payload = pl;
        ncache++;
      }
      const char *pst = jo_sv(pl, "query_status");
      const cJSON *urls = cJSON_GetObjectItem(pl, "urls");
      if (!pst || strcmp(pst, "ok") || !cJSON_IsArray(urls)) { uh_none++; continue; }
      const char *ucount = jo_sv(pl, "url_count");
      if (ucount && atoi(ucount) > cJSON_GetArraySize(urls)) url_capped++;
      L.sha256 = sha;
      L.md5 = jo_sv(smp, "md5_hash");
      L.sample_ts = jo_sv(smp, "time_stamp");
      L.payload = pl;
      const cJSON *u;
      cJSON_ArrayForEach(u, urls) {
        L.url = u;
        emitted += lnk_emit(ctx, sink, &L, &drawn);
      }
    }
    cJSON_Delete(tf);
  }
  for (int c = 0; c < ncache; c++) cJSON_Delete(cache[c].payload);
  free(cache);

  /* Where the next run starts, and what this one did not reach. */
  long long not_reached = remaining + (n - iocs_read);
  if (!q && ctx->resume_out) {
    if (not_reached > 0 && *last_id) {
      char tok[40];
      snprintf(tok, sizeof tok, "id=%s", last_id);
      ctx->resume_out(ctx, tok);
    } else if (not_reached == 0) {
      ctx->resume_out(ctx, NULL);                   /* cycle complete */
    }
  }
  if (not_reached > 0) {
    char why[320];
    snprintf(why, sizeof why,
             "%lld stored ThreatFox C2 IOC(s) after id %s were not looked up this run "
             "(%d read; budget JO_C2_LINKS_IOCS=%d%s); the next run resumes there",
             not_reached, *last_id ? last_id : "0", iocs_read, budget,
             failed ? ", stopped on a refused request" : "");
    jo_trunc_notice(sink, LNK_ID, TF_API, iocs_read, iocs_read + not_reached, why,
                    "raise JO_C2_LINKS_IOCS or let later runs walk the rest");
  }
  if (url_capped > 0) {
    char why[240];
    snprintf(why, sizeof why,
             "%d sample(s) had more URLs on URLhaus (url_count) than the payload "
             "API lists (it returns at most 100 per sample)", url_capped);
    jo_trunc_notice_scoped(sink, LNK_ID, "urlhaus-url-cap", UH_PAYLOAD, url_capped, -1,
                           why, "query URLhaus per URL host for the remainder");
  }
  fprintf(stderr, "[" LNK_ID "] iocs=%d/%d samples=%d no_samples=%d urlhaus_none=%d "
                  "links=%d drawn=%d failed=%d (last status %ld) pending=%lld\n",
          iocs_read, n, samples, no_samples, uh_none, emitted, drawn, failed,
          fail_status, not_reached);
  free(ids); free(iocs);
  if (failed && emitted == 0 && iocs_read == 0) return jo_fail_rc(fail_status, 0);
  return 0;
}

static const source_def world_c2_links_def = {
  .id = LNK_ID, .collector = "cyber",
  .name = "Observed malware links: payload host -> C2 (abuse.ch)",
  .name_ja = "\xe3\x83\x9e\xe3\x83\xab\xe3\x82\xa6\xe3\x82\xa7\xe3\x82\xa2\xe9\x85\x8d\xe5\xb8\x83\xe5\x85\x83\xe2\x86\x92" "C2 (\xe8\xa6\xb3\xe6\xb8\xac)",
  .update_interval_sec = 3600, .run = run,
  .category = "cyber", .type = "api", .url = TF_API,
  .description = "One row per observed link between the URL that served a malware "
                 "sample (URLhaus payload record) and the C2 server that sample "
                 "reports to (ThreatFox IOC listing the sample), with both record ids, "
                 "the sample hash, family and first/last seen. Drawn as a line when "
                 "ip-api.com places both addresses. Needs ABUSECH_AUTH_KEY.",
  .license = "abuse.ch terms of use (CC0 for ThreatFox/URLhaus data); attribution carried on every row.",
  .free_tier = 1,
  .accepts = "domain_ip",
};
REGISTER_SOURCE(world_c2_links_def)
