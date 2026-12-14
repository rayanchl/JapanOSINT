/* tests/unit/test_localgeo.c — the local geocoder (core/localgeo.c), the
 * index builder (core/localgeo_build.c), declared-CRS record points
 * (core/recgeo.c, core/crs.c), the backfill pod and the ingest hook.
 *
 * Offline. The index is built from FIXTURE files written here in the real
 * formats (GeoNames TSV inside a ZIP, MLIT 位置参照情報 CSV in CP932 inside a
 * ZIP), so the parser, the builder and the lookups are exercised end to end
 * without a download. Fixture values: GeoNames rows copied from the real dump
 * (Portland OR / ME, Paris, Lyon, Chiyoda) and one 街区 row from MLIT 24.0a
 * (東京都千代田区永田町一丁目 6: X -36252.5 Y -7956.2 zone 9 = 35.673207,
 * 139.745444), which is also the projection check. */
#include "../../core/localgeo.c"
#include "../../core/localgeo_db.h"
#include "../../core/crs.h"
#include "../../core/recgeo.h"
#include "../../core/db.h"
#include "../../core/intel.h"
#include <assert.h>
#include <iconv.h>
#include <unistd.h>
#include <zlib.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

/* ── a STORED (uncompressed) zip with one member ───────────────────────── */
static void w16(FILE *f, unsigned v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); }
static void w32(FILE *f, unsigned long v) { w16(f, v & 0xFFFF); w16(f, (v >> 16) & 0xFFFF); }
static void write_zip(const char *path, const char *member, const char *data, size_t n) {
  FILE *f = fopen(path, "wb");
  assert(f);
  unsigned long crc = crc32(0L, (const Bytef *)data, (uInt)n);
  size_t ml = strlen(member);
  w32(f, 0x04034b50UL); w16(f, 10); w16(f, 0); w16(f, 0); w16(f, 0); w16(f, 0);
  w32(f, crc); w32(f, n); w32(f, n); w16(f, (unsigned)ml); w16(f, 0);
  fwrite(member, 1, ml, f);
  fwrite(data, 1, n, f);
  long cd = ftell(f);
  w32(f, 0x02014b50UL); w16(f, 20); w16(f, 10); w16(f, 0); w16(f, 0); w16(f, 0); w16(f, 0);
  w32(f, crc); w32(f, n); w32(f, n); w16(f, (unsigned)ml); w16(f, 0); w16(f, 0);
  w16(f, 0); w16(f, 0); w32(f, 0); w32(f, 0);
  fwrite(member, 1, ml, f);
  long end = ftell(f);
  w32(f, 0x06054b50UL); w16(f, 0); w16(f, 0); w16(f, 1); w16(f, 1);
  w32(f, (unsigned long)(end - cd)); w32(f, (unsigned long)cd); w16(f, 0);
  fclose(f);
}
static void write_file(const char *path, const char *data) {
  FILE *f = fopen(path, "wb");
  assert(f);
  fputs(data, f);
  fclose(f);
}
static char *to_cp932(const char *u) {
  iconv_t cv = iconv_open("CP932", "UTF-8");
  assert(cv != (iconv_t)-1);
  size_t il = strlen(u), ol = il * 2 + 16;
  char *out = calloc(1, ol), *op = out, *ip = (char *)u;
  iconv(cv, &ip, &il, &op, &ol);
  iconv_close(cv);
  return out;
}

static const char *GN =
  "5746545\tPortland\tPortland\tPortland,PDX\t45.52345\t-122.67621\tP\tPPLA2\tUS\t\tOR\t051\t\t\t652503\t15\t15\tAmerica/Los_Angeles\t2024-01-01\n"
  "4975802\tPortland\tPortland\t\t43.66147\t-70.25533\tP\tPPLA2\tUS\t\tME\t005\t\t\t66881\t9\t9\tAmerica/New_York\t2024-01-01\n"
  "4250542\tSpringfield\tSpringfield\t\t39.80172\t-89.64371\tP\tPPLA\tUS\t\tIL\t167\t\t\t114394\t0\t0\tAmerica/Chicago\t2024-01-01\n"
  "6252001\tUnited States\tUnited States\tUSA,United States of America,Etats-Unis\t39.76\t-98.5\tA\tPCLI\tUS\t\t00\t\t\t\t327167434\t\t\tAmerica/Chicago\t2024-01-01\n"
  "3017382\tRepublic of France\tRepublic of France\tFrance,Frankreich\t46\t2\tA\tPCLI\tFR\t\t00\t\t\t\t66987244\t\t\tEurope/Paris\t2024-01-01\n"
  "2988507\tParis\tParis\tParis,Lutece\t48.85341\t2.3488\tP\tPPLC\tFR\t\t11\t75\t751\t75056\t2138551\t\t42\tEurope/Paris\t2024-01-01\n"
  "6454573\tLyon\tLyon\t\t45.75781\t4.83201\tA\tADM4\tFR\t\t84\t69\t691\t69123\t522250\t\t170\tEurope/Paris\t2024-01-01\n"
  "1861060\tJapan\tJapan\t\xe6\x97\xa5\xe6\x9c\xac,Nippon\t35.68536\t139.75309\tA\tPCLI\tJP\t\t00\t\t\t\t126529100\t\t\tAsia/Tokyo\t2024-01-01\n"
  "1850144\tTokyo\tTokyo\t\xe6\x9d\xb1\xe4\xba\xac\xe9\x83\xbd,Tokyo-to\t35.68950\t139.69171\tA\tADM1\tJP\t\t40\t\t\t\t9733276\t\t44\tAsia/Tokyo\t2024-01-01\n"
  "1864131\tChiyoda\tChiyoda\t\xe5\x8d\x83\xe4\xbb\xa3\xe7\x94\xb0\xe5\x8c\xba\t35.69404\t139.75350\tA\tADM2\tJP\t\t40\t13101\t\t\t58406\t\t7\tAsia/Tokyo\t2024-01-01\n";

static const char *CINFO =
  "#ISO\tISO3\tISO-Numeric\tfips\tCountry\tCapital\tArea(in sq km)\tPopulation\tContinent\ttld\tCurrencyCode\tCurrencyName\tPhone\tPostal Code Format\tPostal Code Regex\tLanguages\tgeonameid\tneighbours\tEquivalentFipsCode\n"
  "US\tUSA\t840\tUS\tUnited States\tWashington\t9629091\t327167434\tNA\t.us\tUSD\tDollar\t1\t#####-####\t^\\d{5}(-\\d{4})?$\ten-US\t6252001\tCA,MX,CU\t\n"
  "FR\tFRA\t250\tFR\tFrance\tParis\t547030\t66987244\tEU\t.fr\tEUR\tEuro\t33\t#####\t^(\\d{5})$\tfr-FR\t3017382\tCH,DE\t\n"
  "JP\tJPN\t392\tJA\tJapan\tTokyo\t377835\t126529100\tAS\t.jp\tJPY\tYen\t81\t###-####\t^\\d{3}-\\d{4}$\tja\t1861060\t\t\n";
static const char *ADM1 =
  "US.OR\tOregon\tOregon\t5744337\nUS.ME\tMaine\tMaine\t4971068\nUS.IL\tIllinois\tIllinois\t4896861\n"
  "FR.11\t\xc3\x8e" "le-de-France\tIle-de-France\t3012874\nJP.40\tTokyo\tTokyo\t1850144\n";
static const char *ADM2 = "US.OR.051\tMultnomah County\tMultnomah County\t5742126\n";
static const char *POSTAL =
  "US\t97201\tPortland\tOregon\tOR\tMultnomah\t051\t\t\t45.5079\t-122.69\t4\n"
  "US\t04101\tPortland\tMaine\tME\tCumberland\t005\t\t\t43.6615\t-70.2553\t4\n"
  "FR\t75001\tParis 01\t\xc3\x8e" "le-de-France\t11\tParis\t75\tParis\t751\t48.8592\t2.3417\t5\n";
static const char *ISJ_B_UTF8 =
  "\"都道府県コード\",\"都道府県名\",\"市区町村コード\",\"市区町村名\",\"大字町丁目コード\",\"大字町丁目名\",\"緯度\",\"経度\",\"原典資料コード\",\"大字・字・丁目区分コード\"\r\n"
  "\"13\",\"東京都\",\"13101\",\"千代田区\",\"131010046001\",\"永田町一丁目\",\"35.676188\",\"139.745617\",\"0\",\"3\"\r\n"
  "\"13\",\"東京都\",\"13101\",\"千代田区\",\"131010046002\",\"永田町二丁目\",\"35.673813\",\"139.740622\",\"0\",\"3\"\r\n"
  "\"13\",\"東京都\",\"13303\",\"西多摩郡瑞穂町\",\"133030001000\",\"箱根ケ崎\",\"35.770950\",\"139.351750\",\"0\",\"1\"\r\n";
static const char *ISJ_A_UTF8 =
  "\"都道府県名\",\"市区町村名\",\"大字・丁目名\",\"小字・通称名\",\"街区符号・地番\",\"座標系番号\",\"Ｘ座標\",\"Ｙ座標\",\"緯度\",\"経度\",\"住居表示フラグ\",\"代表フラグ\",\"更新前履歴フラグ\",\"更新後履歴フラグ\"\r\n"
  "\"東京都\",\"千代田区\",\"永田町一丁目\",\"\",\"6\",\"9\",\"-36252.5\",\"-7956.2\",\"35.673207\",\"139.745444\",\"1\",\"1\",\"0\",\"0\"\r\n"
  "\"東京都\",\"千代田区\",\"永田町一丁目\",\"\",\"6\",\"9\",\"-36260.0\",\"-7950.0\",\"35.673140\",\"139.745513\",\"1\",\"0\",\"0\",\"0\"\r\n"
  /* the source-data quirk measured on 24.0a: the easting without its sign */
  "\"東京都\",\"千代田区\",\"永田町二丁目\",\"\",\"9\",\"9\",\"-36252.5\",\"7956.2\",\"35.673207\",\"139.745444\",\"1\",\"1\",\"0\",\"0\"\r\n";

static void build_fixture(const char *dir, char *dbpath, size_t cap) {
  char p[512];
  snprintf(p, sizeof p, "%s/allCountries.zip", dir); write_zip(p, "allCountries.txt", GN, strlen(GN));
  snprintf(p, sizeof p, "%s/postal.zip", dir); write_zip(p, "allCountries.txt", POSTAL, strlen(POSTAL));
  snprintf(p, sizeof p, "%s/countryInfo.txt", dir); write_file(p, CINFO);
  snprintf(p, sizeof p, "%s/admin1.txt", dir); write_file(p, ADM1);
  snprintf(p, sizeof p, "%s/admin2.txt", dir); write_file(p, ADM2);
  char *b = to_cp932(ISJ_B_UTF8), *a = to_cp932(ISJ_A_UTF8);
  snprintf(p, sizeof p, "%s/13000-19.0b.zip", dir); write_zip(p, "13000-19.0b/13_2025.csv", b, strlen(b));
  snprintf(p, sizeof p, "%s/13000-24.0a.zip", dir); write_zip(p, "13_2025.csv", a, strlen(a));
  free(a); free(b);
  static char s_gn[512], s_ci[512], s_a1[512], s_a2[512], s_po[512], s_ia[512], s_ib[512];
  snprintf(s_gn, sizeof s_gn, "%s/allCountries.zip", dir);
  snprintf(s_ci, sizeof s_ci, "%s/countryInfo.txt", dir);
  snprintf(s_a1, sizeof s_a1, "%s/admin1.txt", dir);
  snprintf(s_a2, sizeof s_a2, "%s/admin2.txt", dir);
  snprintf(s_po, sizeof s_po, "%s/postal.zip", dir);
  snprintf(s_ib, sizeof s_ib, "%s/13000-19.0b.zip", dir);
  snprintf(s_ia, sizeof s_ia, "%s/13000-24.0a.zip", dir);
  lg_build_in in;
  memset(&in, 0, sizeof in);
  in.geonames_zip = s_gn; in.country_info = s_ci; in.admin1 = s_a1; in.admin2 = s_a2;
  in.postal_all = s_po;
  in.isj_a[0] = s_ia; in.nisj_a = 1;
  in.isj_b[0] = s_ib; in.nisj_b = 1;
  lg_build_stats st;
  char err[256];
  snprintf(dbpath, cap, "%s/localgeo.db", dir);
  int rc = localgeo_build(dbpath, &in, &st, err, sizeof err);
  if (rc) printf("build error: %s\n", err);
  ok(rc == 0, "builder: fixture index built");
  ok(st.places == 10, "builder: 10 P/A places kept");
  ok(st.postal == 3, "builder: 3 postal rows");
  ok(st.jp_towns == 3 && st.jp_blocks == 2, "builder: 3 町字, 2 representative 街区 (代表フラグ=0 dropped)");
  ok(st.crs_checked == 2 && st.crs_ok_1m == 1 && st.crs_max_err_m < 0.2,
     "builder: projection self-check: the published X/Y inverts to the published lat/lon within 0.2 m");
  ok(st.crs_y_sign == 1, "builder: a row whose published easting lost its minus sign is counted, not used");
  printf("        crs self-check: %ld rows, max %.4f m\n", st.crs_checked, st.crs_max_err_m);
  localgeo_set_path(dbpath);
}

static int near(double a, double b, double tol) { return fabs(a - b) <= tol; }

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);

  printf("-- crs\n");
  {
    double la, lo;
    ok(crs_to_wgs84(6677, -7956.2, -36252.5, &la, &lo) &&
       near(la, 35.673207, 2e-6) && near(lo, 139.745444, 2e-6),
       "JGD2011 zone IX (EPSG:6677) easting/northing -> the published MLIT lat/lon");
    double x, y;
    ok(crs_from_wgs84(6677, 35.673207, 139.745444, &x, &y) && near(x, -7956.2, 0.2) &&
       near(y, -36252.5, 0.2), "JGD2011 zone IX forward matches the published X/Y");
    ok(crs_to_wgs84(2154, 700000, 6600000, &la, &lo) && near(la, 46.5, 1e-9) && near(lo, 3, 1e-9),
       "Lambert-93 false origin -> 46.5N 3E");
    ok(crs_to_wgs84(3857, 20037508.342789244, 0, &la, &lo) && near(lo, 180, 1e-9) && near(la, 0, 1e-9),
       "Web Mercator x = pi R -> 180E");
    ok(crs_to_wgs84(32654, 500000, 0, &la, &lo) && near(lo, 141, 1e-9) && near(la, 0, 1e-9),
       "UTM 54N central meridian on the equator -> 0N 141E");
    double ux, uy;
    ok(crs_from_wgs84(32654, 35.681236, 139.767125, &ux, &uy) &&
       crs_to_wgs84(32654, ux, uy, &la, &lo) && near(la, 35.681236, 1e-8) &&
       near(lo, 139.767125, 1e-8), "UTM 54N round trip");
    ok(!crs_to_wgs84(27700, 530000, 180000, &la, &lo), "OSGB36 (needs a datum shift) refused");
    ok(!crs_to_wgs84(2229, 6500000, 1800000, &la, &lo), "a US State Plane code refused");
    int ll = 0;
    ok(crs_parse("EPSG:4326", &ll) == 4326 && !ll, "crs_parse EPSG:4326");
    ok(crs_parse("urn:ogc:def:crs:EPSG::4326", &ll) == 4326 && ll, "crs_parse URN: latitude first");
    ok(crs_parse("%7B%22wkid%22%3A102100%2C%22latestWkid%22%3A3857%7D", NULL) == 102100,
       "crs_parse ArcGIS {wkid} (not latestWkid)");
    ok(crs_parse("http://www.opengis.net/def/crs/EPSG/0/2154", NULL) == 2154, "crs_parse OGC URI");
    ok(crs_parse("CRS:84", NULL) == 4326, "crs_parse CRS:84");
  }

  printf("-- recgeo: the point a record carries in a declared CRS\n");
  {
    const char *AG = "https://services2.arcgis.com/x/arcgis/rest/services/P/FeatureServer/4/query?where=1%3D1&outFields=*&returnGeometry=true&outSR=4326&f=json";
    cJSON *f = cJSON_Parse("{\"attributes.ADDRESS\":\"775 WENTWORTH AVE\",\"geometry.x\":-93.1247,\"geometry.y\":44.8983}");
    recgeo_hit h;
    ok(recgeo_point(f, AG, &h) && near(h.lat, 44.8983, 1e-9) && near(h.lon, -93.1247, 1e-9) &&
       h.epsg == 4326 && !strcmp(h.fields, "geometry.x,geometry.y"), "ArcGIS geometry.x/y with outSR=4326");
    ok(!recgeo_point(f, "https://services2.arcgis.com/x/arcgis/rest/services/P/FeatureServer/4/query?where=1%3D1&f=json", &h),
       "ArcGIS without outSR: the layer's native SR is unknown -> refused");
    cJSON_Delete(f);
    f = cJSON_Parse("{\"centroid.x\":-122.07598,\"centroid.y\":37.66345}");
    ok(recgeo_point(f, AG, &h) && !strcmp(h.fields, "centroid.x,centroid.y"), "ArcGIS server centroid");
    cJSON_Delete(f);
    f = cJSON_Parse("{\"geometry.x\":15558948.5,\"geometry.y\":4256216.9}");
    ok(recgeo_point(f, "https://h.example.org/arcgis/rest/services/a/MapServer/0/query?outSR=102100&f=json", &h) &&
       near(h.lon, 139.767, 0.01) && near(h.lat, 35.681, 0.01), "ArcGIS outSR=102100 (Web Mercator) converted");
    cJSON_Delete(f);
    f = cJSON_Parse("{\"geometry.type\":\"Point\",\"geometry.coordinates.0\":47.6392,\"geometry.coordinates.1\":6.0750}");
    ok(recgeo_point(f, "https://data.geopf.fr/wfs/ows?service=WFS&srsName=urn:ogc:def:crs:EPSG::4326", &h) &&
       near(h.lat, 47.6392, 1e-9) && near(h.lon, 6.0750, 1e-9), "WFS URN 4326: coordinates read latitude-first");
    ok(!recgeo_point(f, "https://data.geopf.fr/wfs/ows?service=WFS&request=GetFeature", &h),
       "GeoJSON point with no declared CRS: refused (a WFS serves its native CRS)");
    cJSON_Delete(f);
    f = cJSON_Parse("{\"geometry.x\":0,\"geometry.y\":0}");
    ok(!recgeo_point(f, AG, &h), "(0,0) refused");
    cJSON_Delete(f);
  }

  printf("-- recgeo: a line's or polygon's representative point (2026-12-11)\n");
  {
    const char *AG = "https://services2.arcgis.com/x/arcgis/rest/services/P/FeatureServer/4/query?where=1%3D1&outSR=4326&f=json";
    recgeo_hit h;
    /* a square 10..12 x 40..42: its centroid (11, 41) is inside */
    cJSON *f = cJSON_Parse("{\"geometry.rings.0.0.0\":10,\"geometry.rings.0.0.1\":40,"
      "\"geometry.rings.0.1.0\":10,\"geometry.rings.0.1.1\":42,\"geometry.rings.0.2.0\":12,"
      "\"geometry.rings.0.2.1\":42,\"geometry.rings.0.3.0\":12,\"geometry.rings.0.3.1\":40,"
      "\"geometry.rings.0.4.0\":10,\"geometry.rings.0.4.1\":40}");
    ok(!recgeo_point(f, AG, &h), "a polygon has no point of its own (recgeo_point refuses)");
    ok(recgeo_shape_point(f, AG, &h) && near(h.lon, 11, 1e-6) && near(h.lat, 41, 1e-6) &&
       !strcmp(h.precision, "polygon-centroid"), "ArcGIS ring: the centroid, precision polygon-centroid");
    ok(!recgeo_shape_point(f, "https://services2.arcgis.com/x/arcgis/rest/services/P/FeatureServer/4/query?f=json", &h),
       "no outSR: refused, as for a point");
    cJSON_AddNumberToObject(f, "_array_truncated", 1);
    ok(!recgeo_shape_point(f, AG, &h), "a ring hpengine cut while flattening: refused");
    cJSON_Delete(f);
    /* a U (concave): 0..3 x 0..3 minus the notch 1..2 x 1..3; the area
     * centroid (1.5, ~1.2) falls in the notch, so the label point is used */
    f = cJSON_Parse("{\"geometry.rings.0.0.0\":0,\"geometry.rings.0.0.1\":0,"
      "\"geometry.rings.0.1.0\":0,\"geometry.rings.0.1.1\":3,\"geometry.rings.0.2.0\":1,"
      "\"geometry.rings.0.2.1\":3,\"geometry.rings.0.3.0\":1,\"geometry.rings.0.3.1\":1,"
      "\"geometry.rings.0.4.0\":2,\"geometry.rings.0.4.1\":1,\"geometry.rings.0.5.0\":2,"
      "\"geometry.rings.0.5.1\":3,\"geometry.rings.0.6.0\":3,\"geometry.rings.0.6.1\":3,"
      "\"geometry.rings.0.7.0\":3,\"geometry.rings.0.7.1\":0,\"geometry.rings.0.8.0\":0,"
      "\"geometry.rings.0.8.1\":0}");
    int sp = recgeo_shape_point(f, AG, &h);
    printf("        U-shape -> %s (%.4f, %.4f)\n", sp ? h.precision : "refused", h.lon, h.lat);
    ok(sp && !strcmp(h.precision, "polygon-label-point") &&
       !(h.lon > 1 && h.lon < 2 && h.lat > 1), "concave: a label point inside the shape, not the centroid in the notch");
    cJSON_Delete(f);
    /* a line 0,0 -> 0,2 -> 2,2 (lat/lon degrees near the equator): half its
     * length is the corner (0, 2) */
    f = cJSON_Parse("{\"geometry.type\":\"LineString\",\"geometry.coordinates.0.0\":0,"
      "\"geometry.coordinates.0.1\":0.001,\"geometry.coordinates.1.0\":0,\"geometry.coordinates.1.1\":2,"
      "\"geometry.coordinates.2.0\":2,\"geometry.coordinates.2.1\":2}");
    sp = recgeo_shape_point(f, "https://x.example/wfs?service=WFS&srsName=EPSG:4326", &h);
    printf("        line -> %s (%.4f, %.4f)\n", sp ? h.precision : "refused", h.lon, h.lat);
    ok(sp && !strcmp(h.precision, "line-midpoint") && near(h.lon, 0, 0.05) && near(h.lat, 2, 0.05),
       "GeoJSON LineString with a declared CRS: the point half-way along it");
    ok(!recgeo_shape_point(f, "https://x.example/wfs?service=WFS", &h),
       "GeoJSON line with no declared CRS: refused");
    cJSON_Delete(f);
  }

  printf("-- normalisation\n");
  {
    char o[256];
    lg_norm_jp("東京都千代田区永田町一丁目７番１号", o, sizeof o);
    ok(!strcmp(o, "東京都千代田区永田町1丁目7-1"), "JP: kanji 丁目, 全角 digits, 番/号 -> 東京都千代田区永田町1丁目7-1");
    printf("        got %s\n", o);
    lg_norm_jp("霞ヶ関　三丁目２ー１", o, sizeof o);
    ok(!strcmp(o, "霞ケ関3丁目2-1"), "JP: ヶ -> ケ, 全角 space dropped, ー after a digit is a dash");
    lg_norm_jp("大字箱根ケ崎123番地", o, sizeof o);
    ok(!strcmp(o, "箱根ケ崎123"), "JP: 大字 dropped, 番地 at the end");
    size_t u;
    ok(lg_kanji_num("二十三丁目", &u) == 23 && u == 9, "kanji numeral 二十三 = 23");
    ok(lg_kanji_num("百五", NULL) == 105, "kanji numeral 百五 = 105");
    ok(lg_kanji_num("二〇", NULL) == 20, "kanji numeral 二〇 = 20 (positional)");
    ok(lg_kanji_num("永田", NULL) == -1, "not a numeral");
    char a[128], b[128];
    lg_norm_latin("Saint-Étienne", a, sizeof a);
    lg_norm_latin("ST ETIENNE", b, sizeof b);
    ok(!strcmp(a, b) && !strcmp(a, "saint etienne"), "Latin: diacritics, punctuation, St -> saint");
    lg_norm_latin("Ｐｏｒｔｌａｎｄ", a, sizeof a);
    ok(!strcmp(a, "portland"), "Latin: full-width ASCII folded");
    char pref[32], rest[256];
    ok(lg_jp_split_pref("〒100-0014 東京都千代田区永田町1-7-1", pref, sizeof pref, rest, sizeof rest) &&
       !strcmp(pref, "東京都") && !strcmp(rest, "千代田区永田町1-7-1"), "JP: 〒 and postcode skipped, 東京都 split");
  }

  char tmpl[] = "/tmp/jo-localgeo-XXXXXX";
  const char *td = getenv("TMPDIR");
  char dir[512];
  snprintf(dir, sizeof dir, "%s/jo-localgeo-XXXXXX", td && *td ? td : "/tmp");
  (void)tmpl;
  ok(mkdtemp(dir) != NULL, "scratch dir");
  char dbpath[600];
  printf("-- builder\n");
  build_fixture(dir, dbpath, sizeof dbpath);
  ok(localgeo_available(), "index opens read-only");

  printf("-- strict lookup (row placement)\n");
  {
    lg_query q; lg_hit h;
    memset(&q, 0, sizeof q); strcpy(q.cc, "US"); strcpy(q.locality, "PORTLAND"); strcpy(q.admin1, "OR");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_CITY && near(h.lat, 45.52345, 1e-6),
       "Portland + OR in US -> city (Portland, Oregon)");
    memset(&q, 0, sizeof q); strcpy(q.cc, "US"); strcpy(q.locality, "Portland");
    ok(localgeo_lookup(&q, &h) == LG_AMBIGUOUS, "Portland in US, no state: two places 4,000 km apart -> ambiguous");
    memset(&q, 0, sizeof q); strcpy(q.cc, "US"); strcpy(q.postcode, "97201");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_POSTCODE && !strcmp(h.dataset, "geonames-postal"),
       "ZIP 97201 -> postcode precision");
    memset(&q, 0, sizeof q); strcpy(q.cc, "US"); strcpy(q.postcode, "972");
    ok(localgeo_lookup(&q, &h) != LG_OK, "a 3-digit ZIP prefix fails the country's postcode pattern");
    memset(&q, 0, sizeof q); strcpy(q.cc, "US"); strcpy(q.postcode, "97201"); strcpy(q.locality, "Springfield");
    ok(localgeo_lookup(&q, &h) == LG_CONFLICT, "ZIP 97201 + Springfield (IL, 2,800 km away) -> conflict");
    memset(&q, 0, sizeof q); strcpy(q.postcode, "97201"); strcpy(q.locality, "Portland");
    ok(localgeo_lookup(&q, &h) == LG_OK && !strcmp(h.cc, "US"),
       "no country, but postcode + locality agree in exactly one country -> placed");
    memset(&q, 0, sizeof q); strcpy(q.locality, "Paris");
    ok(localgeo_lookup(&q, &h) == LG_NO_COUNTRY, "a bare locality with no country evidence -> no_country");
    memset(&q, 0, sizeof q); strcpy(q.insee, "69123");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_CITY && near(h.lat, 45.75781, 1e-6),
       "INSEE 69123 -> Lyon (a code lookup)");
    memset(&q, 0, sizeof q); strcpy(q.cc, "US"); strcpy(q.admin1, "Oregon"); strcpy(q.admin2, "MULTNOMAH");
    ok(localgeo_lookup(&q, &h) != LG_OK || h.precision == LG_P_ADMIN,
       "county + state only -> admin precision or not placed (never finer)");
    memset(&q, 0, sizeof q); strcpy(q.cc, "US"); strcpy(q.text, "1221 SW 4th Ave, Portland, OR 97201");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_POSTCODE,
       "a one-line US address -> its ZIP (never claimed as an address point)");
  }

  printf("-- Japan: 街区 / 町字 / 市区町村\n");
  {
    lg_query q; lg_hit h;
    memset(&q, 0, sizeof q); strcpy(q.text, "東京都千代田区永田町１丁目６番１号");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_BLOCK && near(h.lat, 35.673207, 1e-6),
       "東京都千代田区永田町１丁目６番１号 -> block (MLIT 街区)");
    memset(&q, 0, sizeof q); strcpy(q.text, "千代田区永田町1-6-1");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_BLOCK,
       "no prefecture, 1-6-1 form -> the city is unique nationally -> block");
    memset(&q, 0, sizeof q); strcpy(q.text, "東京都千代田区永田町二丁目");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_TOWN && !strcmp(h.dataset, "mlit-isj-b"),
       "東京都千代田区永田町二丁目 -> town (MLIT 町字)");
    memset(&q, 0, sizeof q); strcpy(q.text, "東京都瑞穂町大字箱根ケ崎123");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_TOWN,
       "郡 omitted, 大字 written: 東京都瑞穂町大字箱根ケ崎 -> town");
    memset(&q, 0, sizeof q); strcpy(q.text, "東京都千代田区丸の内9");
    ok(localgeo_lookup(&q, &h) == LG_OK && h.precision == LG_P_CITY && !strcmp(h.dataset, "geonames"),
       "an unknown 町字 -> the municipality (GeoNames 千代田区), city precision");
    memset(&q, 0, sizeof q); strcpy(q.text, "東京都");
    ok(localgeo_lookup(&q, &h) != LG_OK, "a prefecture alone does not place a row");
  }

  printf("-- record fields -> query\n");
  {
    lg_query q;
    cJSON *f = cJSON_Parse("{\"attributes.SITUSCITY\":\"PORTLAND\",\"attributes.SITUSZIP\":\"97201\","
                           "\"attributes.MAILCITY\":\"Portland\",\"attributes.MAILZIP\":\"04101\","
                           "\"attributes.VELOCITY\":\"VE\",\"attributes.capacity\":\"Twelve\"}");
    ok(localgeo_query_from_props(f, "[]", "gis-feature", "https://gis.example.gov/arcgis/rest/services/x/MapServer/0/query", &q) &&
       !strcmp(q.locality, "PORTLAND") && !strcmp(q.postcode, "97201") && !strcmp(q.group, "site") &&
       !strcmp(q.cc, "US") && !strstr(q.fields, "MAIL") && !strstr(q.fields, "VELOCITY"),
       "SITUS group chosen over MAIL; VELOCITY/capacity are not cities; .gov -> US");
    printf("        fields=%s cc=%s basis=%s\n", q.fields, q.cc, q.cc_basis);
    cJSON_Delete(f);
    f = cJSON_Parse("{\"OWNER_CITY\":\"Portland\",\"OWNER_ZIP\":\"97201\"}");
    ok(!localgeo_query_from_props(f, "[]", "land-parcel", NULL, &q), "an owner's address never stands for the record");
    cJSON_Delete(f);
    f = cJSON_Parse("{\"PostalAddressCity\":\"Portland\",\"PostalAddressPostcode\":\"97201\"}");
    ok(!localgeo_query_from_props(f, "[]", "gis-feature", NULL, &q),
       "a mailing address does not place a GIS feature");
    ok(localgeo_query_from_props(f, "[\"usa\"]", "nz-charity", NULL, &q) && !strcmp(q.cc, "US") &&
       !strcmp(q.cc_basis, "tag:usa"), "a mailing address may place an organisation record; tag usa -> US");
    cJSON_Delete(f);
    f = cJSON_Parse("{\"city\":\"Portland\",\"zip_code\":\"97201\",\"country\":\"France\"}");
    ok(localgeo_query_from_props(f, "[]", "x", "https://data.oregon.gov/resource/a.json", &q) &&
       !strcmp(q.cc, "FR") && !strncmp(q.cc_basis, "field:", 6), "a country field outranks the host TLD");
    cJSON_Delete(f);
    f = cJSON_Parse("{\"loc_city\":\"Portland\"}");
    ok(localgeo_query_from_props(f, "[\"us\",\"oregon\",\"liquor\"]", "liquor-licence", NULL, &q) &&
       !strcmp(q.admin1, "oregon"), "a region tag inside the established country fills admin1");
    lg_hit h;
    ok(localgeo_lookup(&q, &h) == LG_OK && near(h.lat, 45.52345, 1e-6), "... and disambiguates Portland");
    cJSON_Delete(f);
  }

  printf("-- placement step, search, never-overwrite\n");
  {
    lg_place pl;
    ok(localgeo_place_record("{\"geometry.x\":-93.12,\"geometry.y\":44.89,\"endpoint\":"
                             "\"https://s.arcgis.com/a/arcgis/rest/services/p/FeatureServer/4/query?outSR=4326\"}",
                             "[]", "gis-feature", NULL, NULL, &pl) &&
       !strcmp(pl.geom_source, "record-crs") && strstr(pl.props, "\"geo_crs\":\"EPSG:4326\""),
       "record-carried point -> geom_source record-crs, geo_crs stated");
    free(pl.props);
    ok(localgeo_place_record("{\"city\":\"Portland\",\"state\":\"OR\",\"endpoint\":\"https://data.oregon.gov/x.json\"}",
                             "[]", "licence", NULL, NULL, &pl) &&
       !strcmp(pl.geom_source, "localgeo") && strstr(pl.props, "\"geo_precision\":\"city\"") &&
       strstr(pl.props, "\"geo_from_fields\":\"city,state\"") && strstr(pl.props, "\"geo_dataset\":\"geonames\""),
       "geocoded -> geo_precision, geo_from_fields, geo_dataset recorded");
    free(pl.props);
    ok(!localgeo_place_record("{\"country\":\"France\"}", "[]", "x", NULL, NULL, &pl),
       "a country alone is never a point for a row");
    lg_hit hits[8];
    int n = localgeo_search("Paris, France", hits, 8);
    ok(n >= 1 && !strcmp(hits[0].cc, "FR") && hits[0].precision == LG_P_CITY, "search: Paris, France");
    n = localgeo_search("Portland", hits, 8);
    ok(n == 2 && hits[0].pop > hits[1].pop, "search: Portland -> both, most populous first");
    n = localgeo_search("France", hits, 8);
    ok(n >= 1 && hits[0].precision == LG_P_COUNTRY, "search: a country is a country-precision hit");
    char *j = localgeo_search_json("東京都千代田区永田町1-6");
    ok(j && strstr(j, "\"provider\":\"local:mlit-isj-a\"") && strstr(j, "\"precision\":\"block\""),
       "search JSON: provider and precision stated");
    free(j);

    db_handle db;
    assert(db_open(&db, NULL, NULL) == 0);
    sqlite3_exec(db.h, "DELETE FROM intel_items; DELETE FROM localgeo_backfill", NULL, NULL, NULL);
    /* ingest: a row with its own coordinate keeps it; an address-only row is placed */
    intel_sink k = intel_sink_make(&db, "lg-test", NULL);
    intel_sink_set_batch(&k, 1);
    intel_item a = {0};
    a.remote_key = "native"; a.title = "n"; a.has_geo = 1; a.lat = 10.5; a.lon = 20.5;
    a.properties_json = "{\"city\":\"Portland\",\"state\":\"OR\",\"country\":\"US\"}";
    k.emit(&k, &a);
    intel_item b = {0};
    b.remote_key = "addr"; b.title = "a";
    b.properties_json = "{\"city\":\"Portland\",\"state\":\"OR\",\"country\":\"US\"}";
    k.emit(&k, &b);
    intel_sink_free(&k);
    sqlite3_stmt *s = NULL;
    sqlite3_prepare_v2(db.h, "SELECT lat, geom_source, json_extract(properties,'$.geo_precision')"
                             " FROM intel_items WHERE uid=?1", -1, &s, NULL);
    sqlite3_bind_text(s, 1, "lg-test|native", -1, SQLITE_STATIC);
    ok(sqlite3_step(s) == SQLITE_ROW && sqlite3_column_double(s, 0) == 10.5 &&
       !strcmp((const char *)sqlite3_column_text(s, 1), "native"),
       "ingest: a source's own coordinate is never replaced");
    sqlite3_reset(s);
    sqlite3_bind_text(s, 1, "lg-test|addr", -1, SQLITE_STATIC);
    ok(sqlite3_step(s) == SQLITE_ROW && near(sqlite3_column_double(s, 0), 45.52345, 1e-6) &&
       !strcmp((const char *)sqlite3_column_text(s, 1), "localgeo") &&
       !strcmp((const char *)sqlite3_column_text(s, 2), "city"),
       "ingest: an address-only row is placed (geom_source localgeo, precision city)");
    sqlite3_finalize(s);

    /* EXIF wins over a re-emitted geocode */
    sqlite3_exec(db.h, "UPDATE intel_items SET lat=1.25, lon=2.5, geom_source='exif' WHERE uid='lg-test|addr'",
                 NULL, NULL, NULL);
    k = intel_sink_make(&db, "lg-test", NULL);
    intel_sink_set_batch(&k, 1);
    b.title = "a changed";
    k.emit(&k, &b);
    intel_sink_free(&k);
    sqlite3_prepare_v2(db.h, "SELECT lat, geom_source FROM intel_items WHERE uid='lg-test|addr'", -1, &s, NULL);
    ok(sqlite3_step(s) == SQLITE_ROW && sqlite3_column_double(s, 0) == 1.25 &&
       !strcmp((const char *)sqlite3_column_text(s, 1), "exif"),
       "a re-emitted geocode does not displace an EXIF position");
    sqlite3_finalize(s);

    /* backfill: rows stored before the index existed */
    sqlite3_exec(db.h,
      "INSERT INTO intel_items(uid,source_id,title,fetched_at,properties,tags,record_type) VALUES"
      "('bf|1','bf','x','2026-01-01','{\"city\":\"Portland\",\"zip\":\"97201\",\"endpoint\":\"https://data.oregon.gov/a.json\"}','[]','licence'),"
      "('bf|2','bf','x','2026-01-01','{\"city\":\"Portland\",\"endpoint\":\"https://data.example.org/a.json\"}','[]','licence'),"
      "('bf|3','bf','x','2026-01-01','{\"geometry.x\":-93.12,\"geometry.y\":44.89,\"endpoint\":\"https://s.arcgis.com/a/arcgis/rest/services/p/FeatureServer/4/query?outSR=4326\"}','[]','gis-feature');"
      "INSERT INTO intel_items(uid,source_id,title,fetched_at,properties,tags,lat,lon,geom_source) VALUES"
      "('bf|4','bf','x','2026-01-01','{\"city\":\"Portland\",\"zip\":\"97201\"}','[]',1.0,2.0,'native');",
      NULL, NULL, NULL);
    long long cur = 0;
    lg_backfill_stat bs;
    memset(&bs, 0, sizeof bs);
    ok(localgeo_backfill_source(&db, "bf", &cur, 1000, &bs, NULL) == 0, "backfill ran");
    ok(bs.scanned == 3 && bs.geo == 1 && bs.crs == 1 && bs.by_status[-LG_NO_COUNTRY] == 1,
       "backfill: 3 pending rows read, 1 geocoded, 1 record-crs, 1 refused (no_country)");
    printf("        scanned=%ld geo=%ld crs=%ld no_country=%ld\n", bs.scanned, bs.geo, bs.crs,
           bs.by_status[-LG_NO_COUNTRY]);
    sqlite3_prepare_v2(db.h, "SELECT lat, lon, geom_source FROM intel_items WHERE uid='bf|4'", -1, &s, NULL);
    ok(sqlite3_step(s) == SQLITE_ROW && sqlite3_column_double(s, 0) == 1.0 &&
       !strcmp((const char *)sqlite3_column_text(s, 2), "native"),
       "backfill: a row that has a coordinate is not touched");
    sqlite3_finalize(s);
    sqlite3_prepare_v2(db.h, "SELECT json_extract(properties,'$.geo_precision') FROM intel_items WHERE uid='bf|1'", -1, &s, NULL);
    ok(sqlite3_step(s) == SQLITE_ROW && !strcmp((const char *)sqlite3_column_text(s, 0), "postcode"),
       "backfill: city + ZIP -> the ZIP point, precision postcode");
    sqlite3_finalize(s);
    long long cur2 = cur;
    memset(&bs, 0, sizeof bs);
    localgeo_backfill_source(&db, "bf", &cur2, 1000, &bs, NULL);
    ok(bs.scanned == 0 && cur2 == cur, "backfill resumes after its cursor (nothing re-read)");

    /* the per-source address check: 25 rows whose own point is in Maine and
     * whose address says Portland, OREGON — the fields are not where the
     * records are, so the source is refused for geocoding */
    sqlite3_exec(db.h, "BEGIN", NULL, NULL, NULL);
    for (int i = 0; i < 25; i++) {
      char sql[600];
      snprintf(sql, sizeof sql,
        "INSERT INTO intel_items(uid,source_id,title,fetched_at,properties,tags,record_type) VALUES"
        "('ck|%d','ck','x','2026-01-01','{\"city\":\"Portland\",\"zip\":\"97201\",\"geometry.x\":-70.25,"
        "\"geometry.y\":43.66,\"endpoint\":\"https://s.arcgis.com/a/arcgis/rest/services/p/FeatureServer/0/query?outSR=4326\"}',"
        "'[\"usa\"]','licence')", i);
      sqlite3_exec(db.h, sql, NULL, NULL, NULL);
    }
    sqlite3_exec(db.h,
      "INSERT INTO intel_items(uid,source_id,title,fetched_at,properties,tags,record_type) VALUES"
      "('ck|addr-only','ck','x','2026-01-01','{\"city\":\"Portland\",\"zip\":\"97201\"}','[\"usa\"]','licence');"
      "COMMIT", NULL, NULL, NULL);
    cJSON *chk = localgeo_address_check(&db, "ck");
    cJSON *vd = cJSON_GetObjectItem(chk, "verdict"), *pr = cJSON_GetObjectItem(chk, "pairs");
    ok(vd && !strcmp(vd->valuestring, "disagree") && pr && pr->valueint == 25,
       "address check: 25 pairs, the address lands 4,000 km from the records -> disagree");
    cJSON_Delete(chk);
    ok(localgeo_source_refused("ck"), "... and the source is refused for geocoding");
    cur = 0;
    memset(&bs, 0, sizeof bs);
    localgeo_backfill_source(&db, "ck", &cur, 1000, &bs, NULL);
    ok(bs.crs == 25 && bs.geo == 0 && bs.by_status[-LG_SOURCE_REFUSED] == 1,
       "refused source: its own points are still placed, its address-only row is not geocoded");
    localgeo_set_source_refused("ck", 0);
    ok(!localgeo_source_refused("ck"), "refusal clears");
    db_close(&db);
  }

  char cmd[700];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
  if (system(cmd) != 0) printf("could not remove %s\n", dir);
  printf("%s\n", g_fail ? "SOME FAILED" : "all passed");
  return g_fail ? 1 : 0;
}
