/* tests/unit/test_world_live_tv.c — collectors/sources/world_live_tv.c, the
 * iptv-org live-TV channels placed at their broadcaster's HQ (Wikidata P159).
 *
 * The join and the placement rule, offline: the website key, the WKT point,
 * the three precision tiers in order, ambiguity (two HQ points for one
 * website => not placed), an item with no HQ, the stream type the camera
 * player reads, and a Wikidata answer reduced to the sorted table. No
 * network: the fixtures are shaped like the measured WDQS JSON answer. */
#include "../../collectors/sources/world_live_tv.c"
#include "core/layertab.h"
#include <assert.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

static const char *WD_FIXTURE =
  "{\"head\":{\"vars\":[\"item\",\"site\",\"hq\",\"hqc\",\"hqq\",\"ownhqc\"]},"
  "\"results\":{\"bindings\":["
  /* example.tv: an address-level qualifier beats the place's point */
  "{\"item\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q1\"},"
  " \"site\":{\"type\":\"uri\",\"value\":\"https://www.Example.TV/live\"},"
  " \"hq\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q90\"},"
  " \"hqc\":{\"type\":\"literal\",\"value\":\"Point(2.35 48.85)\"},"
  " \"hqq\":{\"type\":\"literal\",\"value\":\"Point(2.29 48.84)\"}},"
  /* place.tv: only the place P159 names */
  "{\"item\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q2\"},"
  " \"site\":{\"type\":\"uri\",\"value\":\"http://place.tv\"},"
  " \"hq\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q64\"},"
  " \"hqc\":{\"type\":\"literal\",\"value\":\"Point(13.38 52.52)\"}},"
  /* owner.tv: only the owner's HQ place */
  "{\"item\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q3\"},"
  " \"site\":{\"type\":\"uri\",\"value\":\"https://owner.tv/\"},"
  " \"ownhqc\":{\"type\":\"literal\",\"value\":\"Point(-0.12 51.5)\"}},"
  /* shared.tv: two items, two different HQs -> ambiguous */
  "{\"item\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q4\"},"
  " \"site\":{\"type\":\"uri\",\"value\":\"https://shared.tv/a\"},"
  " \"hqc\":{\"type\":\"literal\",\"value\":\"Point(10 10)\"}},"
  "{\"item\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q5\"},"
  " \"site\":{\"type\":\"uri\",\"value\":\"https://shared.tv/b\"},"
  " \"hqc\":{\"type\":\"literal\",\"value\":\"Point(20 20)\"}},"
  /* same.tv: two items, the SAME HQ point -> placeable */
  "{\"item\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q6\"},"
  " \"site\":{\"type\":\"uri\",\"value\":\"https://same.tv\"},"
  " \"hqc\":{\"type\":\"literal\",\"value\":\"Point(5 6)\"}},"
  "{\"item\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q7\"},"
  " \"site\":{\"type\":\"uri\",\"value\":\"https://same.tv/x\"},"
  " \"hqc\":{\"type\":\"literal\",\"value\":\"Point(5.00001 6.00001)\"}},"
  /* nohq.tv: an item with no headquarters at all */
  "{\"item\":{\"type\":\"uri\",\"value\":\"http://www.wikidata.org/entity/Q8\"},"
  " \"site\":{\"type\":\"uri\",\"value\":\"https://nohq.tv\"}}"
  "]}}";

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  char k[160];

  printf("-- website join key\n");
  ok(ltv_site_key("https://www.BBC.co.uk/iplayer/live", k, sizeof k) && !strcmp(k, "bbc.co.uk"),
     "scheme, www., case and path dropped");
  ok(ltv_site_key("http://user@news.example.com:8080/x?y", k, sizeof k) && !strcmp(k, "news.example.com"),
     "userinfo and port dropped, subdomain kept");
  ok(ltv_site_key("example.org", k, sizeof k) && !strcmp(k, "example.org"), "a bare host is a key");
  ok(!ltv_site_key("", k, sizeof k) && !ltv_site_key(NULL, k, sizeof k), "no website, no key");

  printf("-- WKT point\n");
  double lon = 0, lat = 0;
  ok(ltv_wkt_point("Point(-0.143833333 51.518555555)", &lon, &lat) &&
     fabs(lon + 0.143833333) < 1e-9 && fabs(lat - 51.518555555) < 1e-9, "lon first, then lat");
  ok(!ltv_wkt_point("Point(200 10)", &lon, &lat), "out-of-range longitude refused");
  ok(!ltv_wkt_point("<http://www.wikidata.org/entity/Q405> Point(1 2)", &lon, &lat),
     "a point on another globe (WDQS prefixes it, here the Moon) is not an Earth HQ");
  ok(!ltv_wkt_point(NULL, &lon, &lat) && !ltv_wkt_point("nonsense", &lon, &lat), "no point, no placement");

  printf("-- stream type\n");
  ok(ltv_stream_type("https://a/b/index.m3u8?token=1") && !strcmp(ltv_stream_type("https://a/b/index.m3u8?token=1"), "hls"), "m3u8 -> hls");
  ok(ltv_stream_type("https://a/b.MP4") && !strcmp(ltv_stream_type("https://a/b.MP4"), "mp4"), "mp4 -> mp4");
  ok(ltv_stream_type("https://a/b.mpd") == NULL, "DASH is not claimed as playable");

  printf("-- Wikidata table + placement\n");
  cJSON *wd = cJSON_Parse(WD_FIXTURE);
  ok(wd != NULL, "fixture parses");
  size_t n = 0;
  ltv_wd *tab = ltv_wd_table(wd, &n);
  ok(tab && n == 8, "eight bindings, eight rows");
  ltv_place p;
  ltv_resolve(tab, n, "example.tv", &p);
  ok(p.found && p.tier == T_ADDR && p.npoints == 1 && fabs(p.lon - 2.29) < 1e-9 &&
     !strcmp(p.hq, "Q90") && !strcmp(p.items, "Q1"), "P159 qualifier coordinate wins (hq-coordinates)");
  ltv_resolve(tab, n, "place.tv", &p);
  ok(p.tier == T_PLACE && fabs(p.lat - 52.52) < 1e-9 && !strcmp(p.hq, "Q64"), "else the P159 place's point (hq-place)");
  ltv_resolve(tab, n, "owner.tv", &p);
  ok(p.tier == T_OWNER && fabs(p.lat - 51.5) < 1e-9 && p.hq[0] == 0, "else the owner's HQ place (owner-hq-place)");
  ltv_resolve(tab, n, "shared.tv", &p);
  ok(p.found && p.tier == T_PLACE && p.npoints > 1 && !strcmp(p.items, "Q4,Q5"),
     "two HQs for one website: ambiguous, never a pick");
  ltv_resolve(tab, n, "same.tv", &p);
  ok(p.tier == T_PLACE && p.npoints == 1, "two items with one HQ point: placeable");
  ltv_resolve(tab, n, "nohq.tv", &p);
  ok(p.found && p.tier < 0, "an item with no HQ: matched, not placed");
  ltv_resolve(tab, n, "unknown.tv", &p);
  ok(!p.found && p.tier < 0, "no item: not found");
  free(tab);
  cJSON_Delete(wd);

  cJSON *bad = cJSON_Parse("{\"error\":\"timeout\"}");
  size_t nb = 7;
  ltv_wd *tb = ltv_wd_table(bad, &nb);
  ok(tb == NULL, "an answer with no bindings is a failed Wikidata read (nothing placed)");
  cJSON_Delete(bad);

  printf("-- the scm/links/live-tv layers.def block resolves its members\n");
  {
    db_handle db;
    assert(db_open(&db, NULL, NULL) == 0);
    static const char *M[][2] = {
      { "world-live-tv", "live-tv" }, { "c2-observed-links", "malware-links" },
      { "WD_FACTORIES", "supply-chain-facilities" }, { "WD_SEMICONDUCTOR_FABS", "supply-chain-facilities" },
      { "WD_OIL_REFINERIES", "supply-chain-facilities" }, { "WD_MINES", "supply-chain-facilities" },
      { "WD_SHIPYARDS", "supply-chain-facilities" },
      { "OPEN_SUPPLY_HUB_FACILITIES", "supply-chain-facilities" },
      /* generation stays where it was: not a production site */
      { "WD_NUCLEAR_PLANTS", "nuclear-facilities" } };
    for (size_t i = 0; i < sizeof M / sizeof *M; i++) {
      const char *l = layertab_layer_for_source(M[i][0]);
      char w[200];
      snprintf(w, sizeof w, "%s -> %s (got %s)", M[i][0], M[i][1], l ? l : "none");
      ok(l && !strcmp(l, M[i][1]), w);
    }
    db_close(&db);
  }

  printf("%s\n", g_fail ? "FAILED" : "all passed");
  return g_fail ? 1 : 0;
}
