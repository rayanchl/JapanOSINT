/* collectors/sources/world_c2intel.c — C2IntelFeeds (drb-ra), 30-day C2 list.
 *
 * Endpoint : https://raw.githubusercontent.com/drb-ra/C2IntelFeeds/master/feeds/IPPortC2s-30day.csv
 * Format   : CSV, header "#ip,port,ioc"; one row per C2 team server (Cobalt
 *            Strike and kin) seen by daily Censys scans in the last 30 days,
 *            e.g. `1.2.3.4,443,Possible Cobaltstrike C2 IP`. The window is
 *            the upstream's own; the file is read whole.
 * Keyless  : yes. Licence: the repository's (see its README); attribution to
 *            drb-ra/C2IntelFeeds is carried on every row.
 * Ported   : OSIRIS (MIT) src/lib/malware-intel.ts via the stale Node clone's
 *            server/src/world/cyber/c2.js parseC2IntelFeed.
 * Geometry : none from the file. collectors/pod/c2_ipgeo_pod.c later places a
 *            row at ip-api.com's geolocation of its IP (geom_source 'ipgeo'),
 *            never at a country centroid.
 * Entity   : on a pivot, only rows whose ip or ioc text contain the entity. */
#include "source.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "_jp_osint.inc"

#define C2I_URL "https://raw.githubusercontent.com/drb-ra/C2IntelFeeds/master/feeds/IPPortC2s-30day.csv"

/* "Possible Cobaltstrike C2 IP" -> "Cobaltstrike" (the family the row names). */
static void family_of(const char *ioc, char *out, size_t cap) {
  const char *p = ioc;
  if (!strncasecmp(p, "possible ", 9)) p += 9;
  snprintf(out, cap, "%s", p);
  size_t n = strlen(out);
  const char *suf = " C2 IP";
  size_t sl = strlen(suf);
  if (n > sl && !strcasecmp(out + n - sl, suf)) out[n - sl] = 0;
  if (!*out) snprintf(out, cap, "%s", "C2");
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *q = (ctx->entity && *ctx->entity) ? ctx->entity : NULL;
  char *body = jo_get(ctx, C2I_URL, NULL, "world-c2intel-feeds");
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  /* A 200 that is not this CSV (an HTML error page) is a failed fetch. */
  if (!strstr(body, "#ip,port")) {
    fprintf(stderr, "[world-c2intel-feeds] 200 body is not the C2 CSV\n");
    free(body);
    return -1;
  }
  int emitted = 0, lines = 0;
  char *save = NULL;
  for (char *line = strtok_r(body, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    size_t L = strlen(line);
    while (L && (line[L - 1] == '\r' || line[L - 1] == ' ')) line[--L] = 0;
    if (!L || line[0] == '#') continue;
    lines++;
    char *c1 = strchr(line, ',');
    if (!c1) continue;
    *c1 = 0;
    char *port = c1 + 1;
    char *c2 = strchr(port, ',');
    const char *ioc = "";
    if (c2) { *c2 = 0; ioc = c2 + 1; }
    const char *ip = line;
    if (!*ip) continue;
    if (q && !jo_stristr(ip, q) && !jo_stristr(ioc, q)) continue;
    char fam[128];
    family_of(ioc, fam, sizeof fam);

    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "ip", ip);
    cJSON_AddStringToObject(p, "port", port);
    cJSON_AddStringToObject(p, "ioc", ioc);
    cJSON_AddStringToObject(p, "family", fam);
    cJSON_AddStringToObject(p, "window", "last 30 days (upstream)");
    cJSON_AddStringToObject(p, "feed", "C2IntelFeeds (Censys scans)");
    cJSON_AddStringToObject(p, "attribution", "drb-ra/C2IntelFeeds");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);

    char key[320], title[160];
    snprintf(key, sizeof key, "%s:%s|%.200s", ip, port, ioc);  /* one row per (ip,port,ioc) */
    snprintf(title, sizeof title, "%s:%s", ip, port);
    intel_item it = {0};
    it.remote_key      = key;
    it.title           = title;
    it.summary         = *ioc ? ioc : "C2 team server";
    it.lang            = "en";
    it.link            = "https://github.com/drb-ra/C2IntelFeeds";
    it.record_type     = "malware-c2";
    it.properties_json = pj;
    it.tags_json       = "[\"threat-intel\",\"malware-c2\",\"c2intelfeeds\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }
  free(body);
  fprintf(stderr, "[world-c2intel-feeds] rows=%d emitted=%d\n", lines, emitted);
  return 0;
}

static const source_def world_c2intel_def = {
  .id = "world-c2intel-feeds", .collector = "cyber",
  .name = "C2IntelFeeds — C2 team servers (30 days)",
  .name_ja = "C2IntelFeeds C2 \xe3\x82\xb5\xe3\x83\xbc\xe3\x83\x90 (30\xe6\x97\xa5)",
  .update_interval_sec = 3600, .run = run,
  .category = "cyber", .type = "dataset", .url = C2I_URL,
  .description = "Cobalt Strike and similar C2 team servers (ip, port, family) seen by "
                 "daily Censys scans over the last 30 days, from drb-ra/C2IntelFeeds; "
                 "placed on the map at ip-api.com's geolocation of each IP.",
  .license = "Per drb-ra/C2IntelFeeds repository; attribution carried on every row.",
  .free_tier = 1,
  .accepts = "domain_ip",
};
REGISTER_SOURCE(world_c2intel_def)
