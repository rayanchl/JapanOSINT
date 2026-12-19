/* Verified-live infrastructure sources (60), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
#include "lib/pagewalk.h"   /* jo_page_max_for: the operator brake */

VJSON(cyb_apnic_aspop, "cyb-apnic-aspop", "APNIC AS Population Estimates", "APNIC AS 利用者人口推計",
  "infrastructure", "routing",
  "https://stats.labs.apnic.net/aspop/?c=JP&f=j",
  "data",
  "en", "[\"apnic\",\"asn\",\"population\",\"japan\"]", 86400,
  "APNIC Labs estimate of user population behind each AS in a country.");

VRSS(cyb_apnic_blog, "cyb-apnic-blog", "APNIC Blog", "APNIC ブログ",
  "infrastructure", "routing",
  "https://blog.apnic.net/feed/",
  "en", "[\"apnic\",\"bgp\",\"dns\",\"measurement\"]", 21600,
  "APNIC technical blog on routing, DNS and internet measurement.");

VJSON(cyb_bgpkit_broker, "cyb-bgpkit-broker", "BGPKIT Broker Latest MRT Files", "BGPKIT ブローカー 最新 MRT",
  "infrastructure", "routing",
  "https://api.broker.bgpkit.com/v3/latest",
  "data",
  "en", "[\"bgpkit\",\"mrt\",\"routeviews\",\"ris\"]", 3600,
  "Index of the newest MRT route collector dumps from RouteViews and RIS.");

/* AS Rank REST answers {data:{asns:{totalCount, pageInfo:{hasNextPage},
 * edges:[{node:{rank, asn, asnName, source, country, cone, …}}]}}} — the "."
 * path found no array and the records sit one wrapper deep, so 0 were emitted
 * (live 2026-09-15, totalCount 121,200). Each edge is unwrapped to its node.
 *
 * Walked here, not by pw_walk: the page size is `first`, which is not one of
 * the size parameters lib/pagewalk.c knows, so the generic walk read page 1
 * (1,000 of 121,200) and stopped with no disclosure. The API pages by `offset`
 * (offset=2&first=2 returned ranks 3,4) and honours first=1000. The walk stops
 * at the shared page ceiling and discloses the remainder. Keyed on asn. */
#include "_vjson_shapes.inc"
#include "lib/jocore.h"
#include "lib/joenv.h"
static int run_cyb_caida_asrank(const source_ctx *c, intel_sink *s) {
  static const char *const ID = "cyb-caida-asrank";
  const int first = 1000;
  /* The tree's one ceiling, through the operator's brake: this used to read
   * $JO_JSONLIST_PAGE_MAX only, so $JO_PAGE_MAX (which every engine obeys,
   * downwards too) did not reach this walker. jo_page_max() keeps the legacy
   * spelling as the fallback; jo_page_max_for() lets $JO_PAGE_MAX win. */
  int page_max = jo_page_max_for(jo_page_max("JO_JSONLIST_PAGE_MAX")); /* exhaustive-ok: page-walk ceiling shared with lib/jsonlist.c; a stop is disclosed below */
  vidk_ctx kc = { s, ID, "asn" };
  intel_sink ks = { &kc, vidk_emit };

  long total = 0, available = -1;
  int pages = 0, more = 0;
  for (long off = 0;; off += first) {
    if (pages >= page_max) { more = 1; break; }
    char url[160];
    snprintf(url, sizeof url,
             "https://api.asrank.caida.org/v2/restful/asns/?first=%d&offset=%ld",
             first, off);
    cJSON *doc = feed_get_json(c->http, url, 90000);
    if (!doc) {
      if (pages == 0) { fprintf(stderr, "[%s] fetch failed\n", ID); return -1; }
      more = 1;
      break;
    }
    pages++;
    cJSON *asns = vshape_at(doc, "data.asns");
    const cJSON *tc = cJSON_GetObjectItemCaseSensitive(asns, "totalCount");
    if (cJSON_IsNumber(tc)) available = (long)tc->valuedouble;
    const cJSON *pi = cJSON_GetObjectItemCaseSensitive(asns, "pageInfo");
    int has_next = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(pi, "hasNextPage"));
    vshape_unwrap(doc, "data.asns.edges");
    const cJSON *edges = cJSON_GetObjectItemCaseSensitive(asns, "edges");
    int got = cJSON_IsArray(edges) ? cJSON_GetArraySize(edges) : 0;
    total += jsonlist_emit(&ks, ID, doc, "data.asns.edges", "infrastructure", "en",
                           "[\"caida\",\"asrank\",\"transit\",\"topology\"]");
    cJSON_Delete(doc);
    if (got == 0 || !has_next) break;
  }
  if (more || (available >= 0 && available > total)) {
    cJSON *extra = cJSON_CreateObject();
    if (extra) {
      cJSON_AddNumberToObject(extra, "pages_read", pages);
      cJSON_AddNumberToObject(extra, "page_ceiling", page_max);
      cJSON_AddNumberToObject(extra, "page_size", first);
    }
    jo_truncation_notice_ex(s, ID, NULL, total, available,
      "the offset walk stopped at the page ceiling (or a later page failed) "
      "while AS Rank still declared more ASNs",
      "raise $JO_JSONLIST_PAGE_MAX — see docs/SOURCE_EXHAUSTIVENESS.md", extra);
  }
  fprintf(stderr, "[%s] emitted %ld across %d page(s) of %ld declared\n", ID,
          total, pages, available);
  return 0;
}
static const source_def cyb_caida_asrank = {
  .id = "cyb-caida-asrank", .collector = "infrastructure",
  .name = "CAIDA AS Rank", .name_ja = "CAIDA AS ランク",
  .update_interval_sec = 86400, .run = run_cyb_caida_asrank,
  .category = "routing", .type = "api",
  .url = "https://api.asrank.caida.org/v2/restful/asns/?first=1000&offset=0", /* exhaustive-ok: display URL; run_cyb_caida_asrank walks every offset page and discloses the ceiling */
  .description = "CAIDA ranking of autonomous systems by customer cone size and degree.",
  .layer = NULL, .free_tier = 1 };
REGISTER_SOURCE(cyb_caida_asrank)

VRSS(cyb_cloudflare_blog, "cyb-cloudflare-blog", "Cloudflare Blog", "Cloudflare ブログ",
  "infrastructure", "research",
  "https://blog.cloudflare.com/rss/",
  "en", "[\"cloudflare\",\"ddos\",\"radar\",\"internet\"]", 21600,
  "Cloudflare engineering and Radar posts including DDoS and outage postmortems.");

VJSON(cyb_cloudflare_radar_status, "cyb-cloudflare-radar-status", "Cloudflare Status Summary", "Cloudflare 稼働状況サマリ",
  "infrastructure", "outage",
  "https://www.cloudflarestatus.com/api/v2/summary.json",
  "components",
  "en", "[\"cloudflare\",\"cdn\",\"pop\",\"outage\"]", 900,
  "Per-datacentre Cloudflare health, a fine-grained global edge outage signal.");

VJSON(cyb_ct_alllogs, "cyb-ct-alllogs", "Google CT All Logs List", "Google CT 全ログ一覧",
  "infrastructure", "dns",
  "https://www.gstatic.com/ct/log_list/v3/all_logs_list.json",
  "operators",
  "en", "[\"certificate-transparency\",\"ct\",\"tls\"]", 86400,
  "Complete list of known Certificate Transparency logs and their operators.");

VJSON(cyb_ct_loglist_apple, "cyb-ct-loglist-apple", "Apple CT Log List", "Apple CT ログ一覧",
  "infrastructure", "dns",
  "https://valid.apple.com/ct/log_list/current_log_list.json",
  "operators",
  "en", "[\"certificate-transparency\",\"apple\",\"tls\"]", 86400,
  "Apple's trusted Certificate Transparency log list, differing from Google's.");

VJSON(cyb_dns_google_dnskey, "cyb-dns-google-dnskey", "Google DNS DNSKEY Lookup", "Google DNS DNSKEY 照会",
  "infrastructure", "dns",
  "https://dns.google/resolve?name=jp&type=DNSKEY",
  "answer",
  "en", "[\"dns\",\"dnssec\",\"dnskey\",\"japan\"]", 86400,
  "DNSSEC key material for a zone, used to detect key rollovers and failures.");

VJSON(cyb_dnsgoogle_resolve, "cyb-dnsgoogle-resolve", "Google Public DNS Resolve API", "Google Public DNS 解決 API",
  "infrastructure", "dns",
  "https://dns.google/resolve?name=root-servers.net&type=NS",
  "answer",
  "en", "[\"dns\",\"doh\",\"resolver\"]", 21600,
  "Keyless DNS-over-HTTPS JSON resolver for zone and DNSSEC health checks.");

VRSS(cyb_gcp_release_notes, "cyb-gcp-release-notes", "Google Cloud Release Notes", "Google Cloud リリースノート",
  "infrastructure", "advisory",
  "https://cloud.google.com/feeds/gcp-release-notes.xml",
  "en", "[\"gcp\",\"cloud\",\"release\"]", 21600,
  "Google Cloud platform-wide release notes including security changes.");

VJSON(cyb_grip_events, "cyb-grip-events", "GRIP BGP Hijack Events", "GRIP BGP ハイジャック事象",
  "infrastructure", "routing",
  "https://api.grip.inetintel.cc.gatech.edu/json/events?length=50",
  "data",
  "en", "[\"hijack\",\"bgp\",\"grip\",\"georgiatech\"]", 3600,
  "Georgia Tech GRIP detections of suspicious BGP origin and path events.");

/* IANA RDAP bootstrap files (RFC 9224) carry `services` as a list of TUPLES,
 * not objects: [[entries…],[server urls…]] for asn/ipv4/ipv6 and
 * [[contacts…],[tags…],[server urls…]] for object-tags (live 2026-09-15: 5, 5,
 * 5 and 8 services). The JSON emitter skips non-object elements, so all four
 * emitted 0. The hook names each tuple position per the RFC, adds `key` (that
 * service's entries — or tags — joined by spaces) to identify and label it, and
 * copies the file's own publication and version onto each record. */
#include "_vjson_shapes.inc"
static char *iana_join(const cJSON *arr) {
  size_t len = 1;
  const cJSON *v;
  cJSON_ArrayForEach(v, arr)
    if (cJSON_IsString(v) && v->valuestring) len += strlen(v->valuestring) + 1;
  char *s = malloc(len);
  if (!s) return NULL;
  size_t p = 0;
  s[0] = '\0';
  cJSON_ArrayForEach(v, arr) {
    if (!cJSON_IsString(v) || !v->valuestring) continue;
    size_t n = strlen(v->valuestring);
    if (p) s[p++] = ' ';
    memcpy(s + p, v->valuestring, n);
    p += n;
    s[p] = '\0';
  }
  return s;
}
static void iana_services_prep(cJSON *doc) {
  static const char *const N2[] = { "entries", "servers" };
  static const char *const N3[] = { "contacts", "tags", "servers" };
  cJSON *svc = cJSON_GetObjectItemCaseSensitive(doc, "services");
  if (!cJSON_IsArray(svc)) return;
  const char *pub = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(doc, "publication"));
  const char *ver = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(doc, "version"));
  int n = cJSON_GetArraySize(svc);
  for (int i = 0; i < n; i++) {
    cJSON *t = cJSON_GetArrayItem(svc, i);
    int k = cJSON_IsArray(t) ? cJSON_GetArraySize(t) : 0;
    if (k != 2 && k != 3) continue;
    cJSON *o = cJSON_CreateObject();
    if (!o) continue;
    const cJSON *keypart = cJSON_GetArrayItem(t, k == 2 ? 0 : 1);
    char *key = iana_join(keypart);
    if (key && *key) cJSON_AddStringToObject(o, "key", key);
    free(key);
    for (int j = 0; j < k; j++)
      cJSON_AddItemToObject(o, k == 2 ? N2[j] : N3[j],
                            cJSON_Duplicate(cJSON_GetArrayItem(t, j), 1));
    if (pub) cJSON_AddStringToObject(o, "publication", pub);
    if (ver) cJSON_AddStringToObject(o, "version", ver);
    cJSON_ReplaceItemInArray(svc, i, o);
  }
}

VJSON_PREP(cyb_iana_rdap_asn, "cyb-iana-rdap-asn", "IANA RDAP ASN Bootstrap", "IANA RDAP ASN ブートストラップ",
  "infrastructure", "routing",
  "https://data.iana.org/rdap/asn.json",
  "services",
  "en", "[\"iana\",\"rdap\",\"asn\",\"registry\"]", 86400,
  "Authoritative map of AS number ranges to RDAP servers.",
  "key", iana_services_prep);

VJSON_PREP(cyb_iana_rdap_ipv4, "cyb-iana-rdap-ipv4", "IANA RDAP IPv4 Bootstrap", "IANA RDAP IPv4 ブートストラップ",
  "infrastructure", "dns",
  "https://data.iana.org/rdap/ipv4.json",
  "services",
  "en", "[\"iana\",\"rdap\",\"ipv4\",\"registry\"]", 86400,
  "Authoritative map of IPv4 blocks to RDAP servers at each RIR.",
  "key", iana_services_prep);

VJSON_PREP(cyb_iana_rdap_ipv6, "cyb-iana-rdap-ipv6", "IANA RDAP IPv6 Bootstrap", "IANA RDAP IPv6 ブートストラップ",
  "infrastructure", "dns",
  "https://data.iana.org/rdap/ipv6.json",
  "services",
  "en", "[\"iana\",\"rdap\",\"ipv6\",\"registry\"]", 86400,
  "Authoritative map of IPv6 blocks to RDAP servers.",
  "key", iana_services_prep);

VJSON_PREP(cyb_iana_rdap_tags, "cyb-iana-rdap-tags", "IANA RDAP Object Tags", "IANA RDAP オブジェクトタグ",
  "infrastructure", "dns",
  "https://data.iana.org/rdap/object-tags.json",
  "services",
  "en", "[\"iana\",\"rdap\",\"tags\"]", 86400,
  "RDAP object tag registry identifying which registry issued an identifier.",
  "key", iana_services_prep);

VJSON(cyb_ietf_doc, "cyb-ietf-doc", "IETF Datatracker Documents", "IETF データトラッカー 文書",
  "infrastructure", "policy",
  "https://datatracker.ietf.org/api/v1/doc/document/?format=json&limit=50",
  "objects",
  "en", "[\"ietf\",\"draft\",\"standards\"]", 86400,
  "IETF draft and RFC document metadata from the Datatracker API.");

VJSON(cyb_ietf_group, "cyb-ietf-group", "IETF Working Groups", "IETF ワーキンググループ",
  "infrastructure", "policy",
  "https://datatracker.ietf.org/api/v1/group/group/?format=json&limit=50",
  "objects",
  "en", "[\"ietf\",\"workinggroup\",\"standards\"]", 86400,
  "IETF working group registry including security and operations areas.");

VJSON(cyb_ietf_ipr, "cyb-ietf-ipr", "IETF IPR Disclosures", "IETF 知的財産開示",
  "infrastructure", "policy",
  "https://datatracker.ietf.org/api/v1/ipr/iprdisclosurebase/?format=json&limit=50",
  "objects",
  "en", "[\"ietf\",\"ipr\",\"patent\"]", 86400,
  "Patent disclosures filed against IETF standards work.");

VRSS(cyb_ietf_rfc, "cyb-ietf-rfc", "RFC Editor New RFCs", "RFC エディタ 新規 RFC",
  "infrastructure", "policy",
  "https://www.rfc-editor.org/rfcrss.xml",
  "en", "[\"ietf\",\"rfc\",\"standards\",\"protocol\"]", 86400,
  "Newly published RFCs, including security and routing protocol standards.");

VRSS(cyb_internetsociety, "cyb-internetsociety", "Internet Society", "インターネット・ソサエティ",
  "infrastructure", "policy",
  "https://www.internetsociety.org/feed/",
  "en", "[\"isoc\",\"governance\",\"encryption\"]", 86400,
  "Internet Society positions on encryption, routing security and fragmentation.");

/* IODA windows were frozen at from=1754697600&until=1754784000 (2025-08-09)
 * until 2026-12-12; {epoch…} rolls them at run time (lib/datetok.c).
 * Alerts, measured 2026-12-12: the endpoint answers at most `limit` alerts
 * (default 500), OLDEST first -- one day held 1,694 alerts and the default 500
 * covered only its first 8 hours. An hourly run over the last 2 hours read 95.
 * `limit=5000` (honoured: limit=5000 over one day returned all 1,694) is ~50x
 * the 2-hour volume, so the window is read whole. Summary: last 24 hours,
 * 77 countries, under the default limit of 500. */
VJSON(cyb_ioda_alerts_epoch, "cyb-ioda-alerts-epoch", "IODA Internet Outage Alerts", "IODA インターネット停止アラート",
  "infrastructure", "outage",
  "https://api.ioda.inetintel.cc.gatech.edu/v2/outages/alerts?from={epoch-2h}&until={epoch}&limit=5000",
  "data",
  "en", "[\"ioda\",\"outage\",\"shutdown\",\"measurement\"]", 3600,
  "Georgia Tech IODA alerts on country and AS level internet outages.");

VJSON(cyb_ioda_summary, "cyb-ioda-summary", "IODA Country Outage Summary", "IODA 国別停止サマリ",
  "infrastructure", "outage",
  "https://api.ioda.inetintel.cc.gatech.edu/v2/outages/summary?from={epoch-1d}&until={epoch}&entityType=country",
  "data",
  "en", "[\"ioda\",\"outage\",\"country\"]", 3600,
  "Country-level rollup of internet connectivity loss scored by IODA.");

VRSS(cyb_isoc_pulse, "cyb-isoc-pulse", "Internet Society Pulse", "インターネット・ソサエティ Pulse",
  "infrastructure", "outage",
  "https://pulse.internetsociety.org/feed",
  "en", "[\"isoc\",\"pulse\",\"shutdown\",\"resilience\"]", 86400,
  "Internet Society Pulse analysis of shutdowns, resilience and market concentration.");

VRSS(cyb_letsencrypt_blog, "cyb-letsencrypt-blog", "Let's Encrypt News", "Let's Encrypt ニュース",
  "infrastructure", "dns",
  "https://letsencrypt.org/feed.xml",
  "en", "[\"letsencrypt\",\"ca\",\"tls\",\"pki\"]", 21600,
  "Let's Encrypt announcements including revocation events and chain changes.");

VJSON(cyb_letsencrypt_status, "cyb-letsencrypt-status", "Let's Encrypt Service Status", "Let's Encrypt サービス状態",
  "infrastructure", "outage",
  "https://letsencrypt.status.io/1.0/status/55957a99e800baa4470002da",
  "result.status",
  "en", "[\"letsencrypt\",\"acme\",\"status\"]", 1800,
  "Operational status of ACME issuance and OCSP for the largest public CA.");

VRSS(cyb_manrs_blog, "cyb-manrs-blog", "MANRS Routing Security", "MANRS ルーティングセキュリティ",
  "infrastructure", "routing",
  "https://www.manrs.org/feed/",
  "en", "[\"manrs\",\"rpki\",\"routing\",\"bcp\"]", 86400,
  "Mutually Agreed Norms for Routing Security incident and adoption reporting.");

VRSS(cyb_netblocks, "cyb-netblocks", "NetBlocks Internet Observatory", "NetBlocks インターネット観測",
  "infrastructure", "censorship",
  "https://netblocks.org/feed",
  "en", "[\"netblocks\",\"shutdown\",\"censorship\"]", 3600,
  "Real-time reporting of national internet disruptions and platform blocks.");

VJSON(cyb_onionoo_bandwidth, "cyb-onionoo-bandwidth", "Tor Onionoo Bandwidth History", "Tor Onionoo 帯域履歴",
  "infrastructure", "routing",
  "https://onionoo.torproject.org/bandwidth?limit=20",
  "relays",
  "en", "[\"tor\",\"bandwidth\",\"onionoo\"]", 86400,
  "Bandwidth history per Tor relay, showing capacity shifts and outages.");

/* Onionoo records carry no field jsonlist's id precedence knows, so relays keyed
 * on a hash of their nickname — and relay nicknames are not unique ("Unnamed",
 * "Quintex152" style names repeat freely). Live-verified 2026-09-07: 50 detail
 * records hold 50 distinct fingerprints but only 48 distinct nicknames; 200
 * summary records hold 200 distinct "f" and 187 distinct "n". The fingerprint is
 * the relay's identity. */
VJSON_KEYED(cyb_onionoo_details, "cyb-onionoo-details", "Tor Onionoo Relay Details", "Tor Onionoo リレー詳細",
  "infrastructure", "routing",
  "https://onionoo.torproject.org/details?limit=50",
  "relays",
  "en", "[\"tor\",\"relay\",\"onionoo\",\"exitnode\"]", 21600,
  "Detailed Tor relay records with contact, AS, country and exit policy.",
  "fingerprint");

/* Same defect, summary document: "f" is the fingerprint (200 of 200 distinct
 * live), "n" the non-unique nickname. */
VJSON_KEYED(cyb_onionoo_summary, "cyb-onionoo-summary", "Tor Onionoo Relay Summary", "Tor Onionoo リレー概要",
  "infrastructure", "routing",
  "https://onionoo.torproject.org/summary?limit=200",
  "relays",
  "en", "[\"tor\",\"relay\",\"onionoo\",\"anonymity\"]", 21600,
  "Summary of Tor relays and bridges, the canonical Tor exit-node data source.",
  "f");

VJSON(cyb_onionoo_uptime, "cyb-onionoo-uptime", "Tor Onionoo Uptime History", "Tor Onionoo 稼働履歴",
  "infrastructure", "outage",
  "https://onionoo.torproject.org/uptime?limit=20",
  "relays",
  "en", "[\"tor\",\"uptime\",\"onionoo\"]", 86400,
  "Uptime history per Tor relay, useful for detecting network-wide disruption.");

VRSS(cyb_ooni_blog, "cyb-ooni-blog", "OONI Reports and Posts", "OONI レポート・投稿",
  "infrastructure", "censorship",
  "https://ooni.org/post/index.xml",
  "en", "[\"ooni\",\"censorship\",\"shutdown\"]", 21600,
  "OONI research posts documenting censorship and shutdown events by country.");

VJSON(cyb_ooni_countries, "cyb-ooni-countries", "OONI Country Coverage", "OONI 国別カバレッジ",
  "infrastructure", "censorship",
  "https://api.ooni.io/api/_/countries",
  "countries",
  "en", "[\"ooni\",\"censorship\",\"coverage\"]", 86400,
  "Per-country measurement counts in the OONI censorship measurement corpus.");

VRSS(cyb_ooni_reports, "cyb-ooni-reports", "OONI Censorship Reports", "OONI 検閲レポート",
  "infrastructure", "censorship",
  "https://ooni.org/reports/index.xml",
  "en", "[\"ooni\",\"censorship\",\"report\"]", 21600,
  "Formal OONI country censorship findings reports.");

VJSON(cyb_peeringdb_net, "cyb-peeringdb-net", "PeeringDB Networks", "PeeringDB ネットワーク",
  "infrastructure", "routing",
  "https://www.peeringdb.com/api/net?limit=100",
  "data",
  "en", "[\"peeringdb\",\"asn\",\"peering\"]", 86400,
  "Registry of networks and their peering policies, ASNs and contacts.");

VJSON(cyb_rdap_afrinic, "cyb-rdap-afrinic", "AFRINIC RDAP Service", "AFRINIC RDAP サービス",
  "infrastructure", "routing",
  "https://rdap.afrinic.net/rdap/ip/196.216.2.0",
  "notices",
  "en", "[\"afrinic\",\"rdap\",\"whois\",\"africa\"]", 21600,
  "AFRINIC RDAP endpoint for African IP allocations.");

/* An RDAP ip answer is ONE network object (handle, name, country, status,
 * events, entities, notices, …). The rows pointed the emitter at
 * rdapConformance — a list of extension-name STRINGS — so 0 were emitted (live
 * 2026-09-15). The whole answer is the record, keyed on its handle. */
#include "_vjson_shapes.inc"
static void rdap_answer_prep(cJSON *doc) { vshape_wrap(doc, ""); }

VJSON_PREP(cyb_rdap_apnic, "cyb-rdap-apnic", "APNIC RDAP Service", "APNIC RDAP サービス",
  "infrastructure", "routing",
  "https://rdap.apnic.net/ip/210.130.0.0",
  "records",
  "en", "[\"apnic\",\"rdap\",\"whois\",\"asiapacific\"]", 21600,
  "APNIC RDAP endpoint covering Asia-Pacific IP allocations including Japan.",
  "handle", rdap_answer_prep);

VJSON_PREP(cyb_rdap_arin, "cyb-rdap-arin", "ARIN RDAP Service", "ARIN RDAP サービス",
  "infrastructure", "routing",
  "https://rdap.arin.net/registry/ip/8.8.8.8",
  "records",
  "en", "[\"arin\",\"rdap\",\"whois\",\"northamerica\"]", 21600,
  "ARIN RDAP endpoint for North American IP allocation and contact data.",
  "handle", rdap_answer_prep);

VJSON_PREP(cyb_rdap_lacnic, "cyb-rdap-lacnic", "LACNIC RDAP Service", "LACNIC RDAP サービス",
  "infrastructure", "routing",
  "https://rdap.lacnic.net/rdap/ip/200.3.13.0",
  "records",
  "en", "[\"lacnic\",\"rdap\",\"whois\",\"latam\"]", 21600,
  "LACNIC RDAP endpoint for Latin American and Caribbean allocations.",
  "handle", rdap_answer_prep);

VJSON(cyb_ripe_atlas_anchors, "cyb-ripe-atlas-anchors", "RIPE Atlas Anchors", "RIPE Atlas アンカー",
  "infrastructure", "outage",
  "https://atlas.ripe.net/api/v2/anchors/?format=json&page_size=100",
  "results",
  "en", "[\"ripe\",\"atlas\",\"anchors\",\"measurement\"]", 86400,
  "Registry of RIPE Atlas anchor servers used as measurement targets.");

VJSON(cyb_ripe_atlas_status, "cyb-ripe-atlas-status", "RIPE Atlas Ongoing Measurements", "RIPE Atlas 実行中計測",
  "infrastructure", "outage",
  "https://atlas.ripe.net/api/v2/measurements/?format=json&page_size=50&status=2",
  "results",
  "en", "[\"ripe\",\"atlas\",\"measurement\"]", 21600,
  "Currently running public RIPE Atlas measurements.");

VRSS(cyb_ripe_labs, "cyb-ripe-labs", "RIPE Labs", "RIPE Labs",
  "infrastructure", "routing",
  "https://labs.ripe.net/rss/",
  "en", "[\"ripe\",\"labs\",\"measurement\",\"bgp\"]", 21600,
  "RIPE NCC research articles on routing, RPKI and measurement.");

/* cyb-ripe-rpki-vrp: the Routinator /api/v1/status answer is ONE object
 * (version, serial, lastUpdateDone, payload, tals, repositories, rrdp, rsync,
 * pubPointIssues:{<publication point uri>:{…}} — 132 members live 2026-09-15).
 * The declared path was a single publication-point URI glued onto
 * "pubpointissues." and resolved to nothing: 0 emitted. The hook emits the
 * status object itself (keyed on its serial) plus one record per
 * pubPointIssues member (keyed on that publication point). `,` in the keys is
 * precedence: an issue record has pub_point, the status record only serial.
 *
 * cyb-ripestat-abuse-contact: data.abuse_contacts is a list of address
 * STRINGS; the data call's whole answer (contacts, authoritative_rir,
 * parameters.resource, times) is the record, keyed on the queried resource. */
#include "_vjson_shapes.inc"
static void rpki_status_prep(cJSON *doc) {
  if (!cJSON_IsObject(doc) || cJSON_GetObjectItemCaseSensitive(doc, "records")) return;
  cJSON *status = cJSON_Duplicate(doc, 1);
  vshape_map(doc, "pubPointIssues", "pub_point");
  cJSON *recs = cJSON_GetObjectItemCaseSensitive(doc, "records");
  if (!recs) recs = cJSON_AddArrayToObject(doc, "records");
  if (!recs || !status) { cJSON_Delete(status); return; }
  cJSON_AddItemToArray(recs, status);
}
static void ripestat_answer_prep(cJSON *doc) { vshape_wrap(doc, ""); }

VJSON_PREP(cyb_ripe_rpki_vrp, "cyb-ripe-rpki-vrp", "RIPE RPKI Validator Status", "RIPE RPKI バリデータ状態",
  "infrastructure", "routing",
  "https://rpki-validator.ripe.net/api/v1/status",
  "records",
  "en", "[\"rpki\",\"validator\",\"ripe\",\"repository\"]", 21600,
  "RPKI repository health including publication points failing validation.",
  "pub_point,serial", rpki_status_prep);

VJSON_PREP(cyb_ripestat_abuse_contact, "cyb-ripestat-abuse-contact", "RIPEstat Abuse Contact Finder", "RIPEstat 不正利用連絡先検索",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/abuse-contact-finder/data.json?resource=210.130.0.0/16",
  "records",
  "en", "[\"ripe\",\"abuse\",\"contact\"]", 86400,
  "Authoritative abuse contact for a network resource.",
  "data.parameters.resource", ripestat_answer_prep);

VJSON(cyb_ripestat_address_hier, "cyb-ripestat-address-hier", "RIPEstat Address Space Hierarchy", "RIPEstat アドレス空間階層",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/address-space-hierarchy/data.json?resource=210.130.0.0/16",
  "data.less_specific",
  "en", "[\"ripe\",\"allocation\",\"hierarchy\"]", 86400,
  "Less- and more-specific registry allocations surrounding a prefix.");

VJSON(cyb_ripestat_as_routing, "cyb-ripestat-as-routing", "RIPEstat AS Routing Consistency", "RIPEstat AS 経路整合性",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/as-routing-consistency/data.json?resource=AS2497",
  "data.imports",
  "en", "[\"ripe\",\"irr\",\"routing\",\"consistency\"]", 86400,
  "Mismatches between IRR-registered policy and observed BGP for an AS.");

VJSON(cyb_ripestat_asn_neighbours, "cyb-ripestat-asn-neighbours", "RIPEstat AS Neighbours", "RIPEstat AS 隣接関係",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/asn-neighbours/data.json?resource=AS2497",
  "data.neighbours",
  "en", "[\"ripe\",\"bgp\",\"asn\",\"topology\"]", 21600,
  "Observed BGP neighbours of an AS, showing transit and peering topology change.");

VJSON(cyb_ripestat_atlas_probes, "cyb-ripestat-atlas-probes", "RIPEstat Atlas Probes by AS", "RIPEstat Atlas プローブ（AS別）",
  "infrastructure", "outage",
  "https://stat.ripe.net/data/atlas-probes/data.json?resource=AS2497",
  "data.probes",
  "en", "[\"ripe\",\"atlas\",\"probes\",\"measurement\"]", 21600,
  "RIPE Atlas probes inside an AS and their connection status.");

VJSON(cyb_ripestat_bgp_state, "cyb-ripestat-bgp-state", "RIPEstat BGP State", "RIPEstat BGP 状態",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/bgp-state/data.json?resource=210.130.0.0/16",
  "data.bgp_state",
  "en", "[\"ripe\",\"bgp\",\"routing\",\"prefix\"]", 21600,
  "Current BGP routing table state for a prefix across RIS collectors.");

VJSON(cyb_ripestat_looking_glass, "cyb-ripestat-looking-glass", "RIPEstat Looking Glass", "RIPEstat ルッキンググラス",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/looking-glass/data.json?resource=210.130.0.0/16",
  "data.rrcs",
  "en", "[\"ripe\",\"lookingglass\",\"bgp\"]", 21600,
  "Per-collector AS paths for a prefix, the raw view behind hijack detection.");

VJSON(cyb_ripestat_prefix_overview, "cyb-ripestat-prefix-overview", "RIPEstat Prefix Overview", "RIPEstat プレフィックス概要",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/prefix-overview/data.json?resource=210.130.0.0/16",
  "see_also",
  "en", "[\"ripe\",\"prefix\",\"overview\"]", 21600,
  "Summary of a prefix: originating ASNs, holder and announcement status.");

VJSON(cyb_ripestat_related_prefix, "cyb-ripestat-related-prefix", "RIPEstat Related Prefixes", "RIPEstat 関連プレフィックス",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/related-prefixes/data.json?resource=210.130.0.0/16",
  "data.prefixes",
  "en", "[\"ripe\",\"prefix\",\"related\"]", 86400,
  "Prefixes announced by the same origin, useful for hijack scoping.");

VJSON(cyb_ripestat_rir, "cyb-ripestat-rir", "RIPEstat RIR Attribution", "RIPEstat RIR 帰属",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/rir/data.json?resource=210.130.0.0/16",
  "data.rirs",
  "en", "[\"ripe\",\"rir\",\"allocation\"]", 86400,
  "Which regional internet registry holds a given resource.");

/* Without list_prefixes the ris-prefixes data call answers ONE summary object
 * (data:{counts:{v4:{originating, transiting}, v6:{…}}, resource, query_time,
 * af, types, latest_time, earliest_time}); the row pointed the emitter at
 * data.af — ["v4","v6"] — so 0 were emitted (live 2026-09-15). The summary is
 * the record, keyed on resource + query_time so each snapshot accumulates. */
#include "_vjson_shapes.inc"
static void ris_prefixes_prep(cJSON *doc) { vshape_wrap(doc, "data"); }

VJSON_PREP(cyb_ripestat_ris_prefixes, "cyb-ripestat-ris-prefixes", "RIPEstat RIS Prefixes", "RIPEstat RIS プレフィックス",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/ris-prefixes/data.json?resource=AS2497",
  "records",
  "en", "[\"ripe\",\"ris\",\"prefix\",\"bgp\"]", 21600,
  "Prefixes originated and transited by an AS as seen in RIS.",
  "resource+query_time", ris_prefixes_prep);

VJSON(cyb_ripestat_rpki_history, "cyb-ripestat-rpki-history", "RIPEstat RPKI History", "RIPEstat RPKI 履歴",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/rpki-history/data.json?resource=AS2497",
  "data.timeseries",
  "en", "[\"ripe\",\"rpki\",\"history\"]", 86400,
  "Historical RPKI coverage of an AS's announcements.");

VJSON(cyb_ripestat_rpki_validation, "cyb-ripestat-rpki-validation", "RIPEstat RPKI Validation", "RIPEstat RPKI 検証",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/rpki-validation/data.json?resource=AS2497&prefix=210.130.0.0/16",
  "data.validating_roas",
  "en", "[\"ripe\",\"rpki\",\"roa\",\"hijack\"]", 21600,
  "RPKI origin validation state for an announcement, catching route hijacks.");

VJSON(cyb_ripestat_visibility, "cyb-ripestat-visibility", "RIPEstat Prefix Visibility", "RIPEstat プレフィックス可視性",
  "infrastructure", "routing",
  "https://stat.ripe.net/data/visibility/data.json?resource=210.130.0.0/16",
  "data.visibilities",
  "en", "[\"ripe\",\"bgp\",\"visibility\",\"outage\"]", 21600,
  "Per-collector visibility of a prefix, a direct signal of routing withdrawal.");

/* InternetDB answers ONE host object (ip, ports[], cpes[], hostnames[], tags[],
 * vulns[]); the row pointed the emitter at ports — a list of integers — so 0
 * were emitted (live 2026-09-15). The host is the record, keyed on its ip. */
#include "_vjson_shapes.inc"
static void shodan_internetdb_prep(cJSON *doc) { vshape_wrap(doc, ""); }

VJSON_PREP(cyb_shodan_internetdb, "cyb-shodan-internetdb", "Shodan InternetDB Lookup", "Shodan InternetDB 照会",
  "infrastructure", "dns",
  "https://internetdb.shodan.io/1.1.1.1",
  "records",
  "en", "[\"shodan\",\"ports\",\"exposure\",\"keyless\"]", 21600,
  "Keyless Shodan InternetDB host lookup returning open ports, CPEs and tags.",
  "ip", shodan_internetdb_prep);

VJSON(cyb_status_1password, "cyb-status-1password", "1Password Status", "1Password 稼働状況",
  "infrastructure", "outage",
  "https://status.1password.com/api/v2/summary.json",
  "components",
  "en", "[\"1password\",\"identity\",\"secrets\"]", 1800,
  "1Password service health, a credential-availability dependency.");
