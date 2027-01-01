/* tests/unit/test_sanctions_lists.c — the sanctions screens against the shapes
 * that made them report a listed name as CLEAR.
 *
 *   - Canada's XML tags became bilingual (<LastName-NomDeFamille>), so 5,830
 *     records were scanned with no name in any of them;
 *   - Switzerland's <spelling-variant> carries attributes, and only the bare
 *     tag was accepted;
 *   - names past a 512-byte buffer were dropped unscreened;
 *   - a 200 whose body is not the list read as a clean screen;
 *   - the 51st match was dropped in silence.
 *
 * The element names and attributes are the live files' (read 2027-01-01).
 * Every person, firm and ship here is invented.
 *
 * It includes sanctions_world.c directly; see tests/unit/run.sh. */

#include "../../collectors/sources/sanctions_world.c"

static int   g_n = 0;
static char *g_title = NULL, *g_props = NULL;        /* the last item emitted */

static int cap_emit(struct intel_sink *s, const intel_item *it) {
  (void)s;
  free(g_title); free(g_props);
  g_title = strdup(it->title ? it->title : "");
  g_props = strdup(it->properties_json ? it->properties_json : "");
  g_n++;
  return 1;
}
static intel_sink SINK = { .ctx = NULL, .emit = cap_emit };

static int g_fail = 0;
static void ok(int cond, const char *what) {
  printf("%s  %s\n", cond ? "  ok  " : "FAIL  ", what);
  if (!cond) g_fail++;
}

static const sw_row *row(const char *id) {
  for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++)
    if (!strcmp(ROWS[i].id, id)) return &ROWS[i];
  printf("FAIL  no row %s\n", id);
  exit(1);
}

/* Screen `body` the way run() does for that source: with ITS OWN declaration,
 * so a tag renamed in the row fails here. */
static int screen(const char *id, const char *body, const char *q) {
  const sw_row *r = row(id);
  source_ctx ctx = {0};
  g_n = 0;
  switch (r->mode) {
    case M_OFAC_CSV:
      return sw_ofac_csv(&ctx, &SINK, body, q, r->service, r->rectype, r->listing);
    case M_WB_JSON:
      return sw_worldbank(&ctx, &SINK, body, q, r->listing);
    case M_XML:
      return sw_scan_xml(&SINK, body, q, r->service, r->rectype, r->listing,
                         r->xml_rec, r->xml_name, r->xml_alias, r->xml_prog, r->xml_detail);
    default:
      return sw_scan_lines(&SINK, body, q, r->service, r->rectype, r->listing,
                           r->csv_delim, r->name_col_lo, r->name_col_hi);
  }
}

/* ── Canada ──────────────────────────────────────────────────────────────── */
static const char *CA =
  "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<data-set>\n"
  "<record>\n<Country-Pays>Ruritania / Ruritanie</Country-Pays>\n"
  "<LastName-NomDeFamille>Testovich</LastName-NomDeFamille>\n"
  "<GivenName-Prenom>Ilmar Fiktiv</GivenName-Prenom>\n"
  "<DateOfBirthOrShipBuildDate-DateDeNaissanceOuDateDeConstructionDuNavire>1961-02-03"
  "</DateOfBirthOrShipBuildDate-DateDeNaissanceOuDateDeConstructionDuNavire>\n"
  "<Schedule-Annexe>1, Part 2</Schedule-Annexe>\n"
  "<Item-NumeroDarticle>17</Item-NumeroDarticle>\n"
  "<DateOfListing-DateDinscription>2020-09-28</DateOfListing-DateDinscription>\n"
  "<Aliases-Alias>Ilmaras Testavichius</Aliases-Alias>\n</record>\n"
  "<record>\n<Country-Pays>Ruritania / Ruritanie</Country-Pays>\n"
  "<EntityOrShip-EntiteOuNavire>MV Imaginary Star</EntityOrShip-EntiteOuNavire>\n"
  "<TitleOrShipType-TitreOuTypeDeNavire>Tanker</TitleOrShipType-TitreOuTypeDeNavire>\n"
  "<ShipIMONumber-NumeroOMIDuNavire>0000000</ShipIMONumber-NumeroOMIDuNavire>\n"
  "<Schedule-Annexe>2</Schedule-Annexe>\n</record>\n</data-set>\n";

static void test_canada(void) {
  printf("Canada: bilingual tags\n");
  int n = screen("CA_SANCTIONS", CA, "Ilmar Testovich");
  ok(n == 1 && g_n == 1, "a person is found across the last and given name");
  ok(g_title && !strcmp(g_title, "Testovich Ilmar Fiktiv"), "the title is the real name");
  ok(g_props && strstr(g_props, "1961-02-03") && strstr(g_props, "1, Part 2") &&
     strstr(g_props, "Ruritania"),
     "country, schedule and the 70-byte date-of-birth tag are kept");
  ok(screen("CA_SANCTIONS", CA, "Testavichius") == 1, "an alias matches");
  ok(screen("CA_SANCTIONS", CA, "Imaginary Star") == 1 && g_props &&
     strstr(g_props, "0000000") && strstr(g_props, "Tanker"),
     "a ship matches, with its IMO number and type");
  ok(screen("CA_SANCTIONS", CA, "Nobody Listed") == 0, "no match in a read list is 0");
  /* what the live file was to the old declaration */
  ok(screen("CA_SANCTIONS",
            "<data-set><record><NomRenomme>Testovich</NomRenomme></record></data-set>",
            "Testovich") == -1,
     "records whose name fields were renamed are a failure, not a clean screen");
}

/* ── Switzerland ─────────────────────────────────────────────────────────── */
static const char *CH_HEAD =
  "<swiss-sanctions-list date=\"2027-01-01\">\n"
  "<target ssid=\"1\" sanctions-set-id=\"9\"><individual sex=\"male\"><identity main=\"true\">"
  "<name name-type=\"primary-name\"><name-part order=\"1\" name-part-type=\"family-name\">"
  "<value>Testavka</value>"
  "<spelling-variant lang=\"rus\" script=\"latn\">Testovka</spelling-variant>"
  "<spelling-variant\n lang=\"rus\"\tscript=\"cyrl\">Тестовка</spelling-variant>"
  "<spelling-variant lang=\"x\" script=\"y\"/>"
  "<spelling-variant-note>Decoyword</spelling-variant-note>"
  "</name-part></name></identity></individual></target>\n"
  "<targetGroup><value>Groupword</value></targetGroup>\n"
  "<target ssid=\"2\"/>\n";

static void test_switzerland(void) {
  printf("Switzerland: attributes and long names\n");
  ok(screen("CH_SECO", CH_HEAD, "Testavka") == 1, "the <value> matches");
  ok(screen("CH_SECO", CH_HEAD, "Testovka") == 1,
     "a <spelling-variant lang= script=> matches");
  ok(screen("CH_SECO", CH_HEAD, "Тестовка") == 1,
     "...also with a newline and a tab between the attributes");
  ok(screen("CH_SECO", CH_HEAD, "Другое") == 0,
     "a Cyrillic name that is not listed does not match");
  ok(screen("CH_SECO", CH_HEAD, "Testovka \xE2\x80\x93") == 1,
     "a dash standing alone in the query is not a name to find");
  ok(screen("CH_SECO", CH_HEAD, "Decoyword") == 0,
     "a longer element name sharing the prefix is not a variant");
  ok(screen("CH_SECO", CH_HEAD, "Groupword") == 0, "and <targetGroup> is not a target");

  /* One target whose names pass both old limits: 512 bytes for <value>s,
   * 4,096 for the text screened. The name asked for comes last. */
  sw_buf b = {0};
  const char *a = "<swiss-sanctions-list><target ssid=\"3\"><entity>";
  sw_buf_add(&b, a, strlen(a));
  char one[128];
  for (int i = 0; i < 200; i++) {
    int k = snprintf(one, sizeof one, "<value>Invented Holding Alias %03d</value>", i);
    sw_buf_add(&b, one, (size_t)k);
  }
  a = "<value>Zyxwell Lastvalue</value>"
      "<spelling-variant lang=\"en\" script=\"latn\">Qwertal Finalvariant</spelling-variant>"
      "</entity></target></swiss-sanctions-list>";
  sw_buf_add(&b, a, strlen(a));
  ok(screen("CH_SECO", b.s, "Zyxwell Lastvalue") == 1,
     "a name after 5 kB of other names is still screened");
  ok(g_title && strstr(g_title, "Alias 000") && strstr(g_title, "Zyxwell Lastvalue"),
     "and the title holds every name");
  ok(screen("CH_SECO", b.s, "Finalvariant") == 1, "so is a variant after them");
  free(b.s);
}

/* ── a 200 that is not the list ──────────────────────────────────────────── */
static void test_not_the_list(void) {
  printf("a 200 that is not the list is not a clean screen\n");
  static const char *const HTML =
    "<!DOCTYPE html>\n<html><head><title>Maintenance</title>\n"
    "<script>f(a,b,c,d,e,f,g,h);\nf(a,b,c,d,e,f,g,h);</script></head>\n"
    "<body>a;b;c;d;e;f;g;h;i;j;k;l;m;n;o;p;q;r;s;t;u;v\n"
    "We will be back soon, Testovich.</body></html>\n";
  static const char *const IDS[] = { "OFAC_SDN", "EU_SANCTIONS", "UN_SANCTIONS", "UK_OFSI",
    "WORLDBANK_DEBARRED", "CA_SANCTIONS", "AU_DFAT", "CH_SECO" };
  char what[128];
  for (size_t i = 0; i < sizeof IDS / sizeof IDS[0]; i++) {
    int n = screen(IDS[i], HTML, "Testovich");
    snprintf(what, sizeof what, "%s: a maintenance page is -1 and emits nothing", IDS[i]);
    ok(n == -1 && g_n == 0, what);
    snprintf(what, sizeof what, "%s: a JSON error object is -1", IDS[i]);
    ok(screen(IDS[i], "{\"statusCode\":503,\"message\":\"down, retry\"}", "Testovich") == -1, what);
    snprintf(what, sizeof what, "%s: an empty body is -1", IDS[i]);
    ok(screen(IDS[i], "", "Testovich") == -1, what);
  }
  ok(screen("WORLDBANK_DEBARRED", "{\"response\":{\"ZPROCSUPP\":[]}}", "Testovich") == -1,
     "World Bank: an empty firm array is not a list");

  /* THE CONTROLS: the same screens over a list that was read. */
  static const char *const OFAC =
    "1,\"TESTOVICH, Ilmar\",\"individual\",\"FICTION\",-0- ,-0- \n"
    "2,\"IMAGINARY TRADING CO.\",-0- ,\"FICTION\",-0- ,-0- \n\x1a";
  ok(screen("OFAC_SDN", OFAC, "Ilmar Testovich") == 1, "OFAC: a listed name is found");
  ok(screen("OFAC_SDN", OFAC, "Nobody Listed") == 0, "OFAC: no match is 0");
  static const char *const UK =
    "Report Date: 01-Jan-2027\n"
    "Last Updated,Unique ID,OFSI Group ID,UN Reference Number,Name 6,Name 1,Name 2,Name 3,Name 4,Name 5,Name type\n"
    "01/01/2027,TST0001,1,,TESTOVICH,Ilmar,,,,,Primary Name\n";
  ok(screen("UK_OFSI", UK, "Ilmar Testovich") == 1, "OFSI: a listed name is found");
  ok(screen("UK_OFSI", UK, "Nobody Listed") == 0, "OFSI: no match is 0");
  ok(screen("AU_DFAT", "Reference,Name\n1,Ilmar Testovich\n", "Nobody Listed") == 0,
     "DFAT (layout undeclared): no match in a CSV is 0");
  static const char *const WB =
    "{\"response\":{\"ZPROCSUPP\":[{\"SUPP_NAME\":\"Imaginary Works Ltd\",\"GRND\":\"x\"}]}}";
  ok(screen("WORLDBANK_DEBARRED", WB, "Imaginary Works") == 1, "World Bank: a firm is found");
  ok(screen("WORLDBANK_DEBARRED", WB, "Nobody Listed") == 0, "World Bank: no match is 0");
}

/* ── no cap ──────────────────────────────────────────────────────────────── */
static void test_no_cap(void) {
  printf("every match is emitted\n");
  sw_buf of = {0}, uk = {0}, un = {0}, wb = {0};
  char l[256];
  int k = snprintf(l, sizeof l, "Last Updated,Unique ID,OFSI Group ID,UN Reference Number,Name 6,Name 1,Name 2,Name 3,Name 4,Name 5,Name type\n");
  sw_buf_add(&uk, l, (size_t)k);
  sw_buf_add(&wb, "{\"response\":{\"ZPROCSUPP\":[", 26);
  for (int i = 0; i < 120; i++) {
    k = snprintf(l, sizeof l, "%d,\"IMAGINARY SHIPPING %d\",-0- ,\"FICTION\",-0- \n", i + 1, i);
    sw_buf_add(&of, l, (size_t)k);
    k = snprintf(l, sizeof l, "01/01/2027,TST%d,,,IMAGINARY,Shipping,,,,,Alias\n", i);
    sw_buf_add(&uk, l, (size_t)k);
    k = snprintf(l, sizeof l, "<%s><FIRST_NAME>IMAGINARY %d</FIRST_NAME></%s>",
                 i % 2 ? "ENTITY" : "INDIVIDUAL", i, i % 2 ? "ENTITY" : "INDIVIDUAL");
    sw_buf_add(&un, l, (size_t)k);
    k = snprintf(l, sizeof l, "%s{\"SUPP_NAME\":\"Imaginary %d\"}", i ? "," : "", i);
    sw_buf_add(&wb, l, (size_t)k);
  }
  sw_buf_add(&wb, "]}}", 3);
  ok(screen("OFAC_SDN", of.s, "imaginary") == 120, "OFAC: 120 of 120");
  ok(screen("UK_OFSI", uk.s, "imaginary") == 120, "OFSI: 120 of 120");
  ok(screen("UN_SANCTIONS", un.s, "imaginary") == 120, "UN: 120 of 120, over both record tags");
  ok(screen("WORLDBANK_DEBARRED", wb.s, "imaginary") == 120, "World Bank: 120 of 120");
  free(of.s); free(uk.s); free(un.s); free(wb.s);
}

int main(void) {
  printf("sanctions lists test\n");
  test_canada();
  test_switzerland();
  test_not_the_list();
  test_no_cap();

  /* the key is a query parameter, never a piece of the path */
  const char *u = row("WORLDBANK_DEBARRED")->url;
  ok(strlen(u) > 8 && !strcmp(u + strlen(u) - 8, "?apikey="),
     "World Bank: the key goes in ?apikey=");

  free(g_title); free(g_props);
  printf(g_fail ? "\n%d FAILURES\n" : "\nall passed\n", g_fail);
  return g_fail ? 1 : 0;
}
