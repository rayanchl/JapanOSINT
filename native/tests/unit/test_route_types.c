/* tests/unit/test_route_types.c — what the search decides without a model
 * (core/route_types.c): the shape of a value, the types a query shows, which
 * pivots are labelled for a type, and whether a value occurs in a text.
 *
 * WHAT IS BEING PROTECTED. These four facts now decide which pivots a bare
 * entity is offered, which model entities are dropped as invented and which
 * pivot calls are refused — so each of them being quietly wrong is a search
 * that looks fine and is not:
 *
 *   1. A shape must be what it says. An IP typed as a phone, a date typed as
 *      a phone, a 法人番号 typed as a phone: each sends an entity to pivots
 *      that cannot answer it. And a NAME must have no shape at all.
 *   2. "The query IS the entity" (bare) is what switches the typed part of
 *      the menu from similarity order to a fixed one, and a guess must be
 *      flagged as a guess.
 *   3. The hand table names pivots by id. A renamed or retired pivot must
 *      fail HERE, not turn into a label on nothing.
 *   4. The gate must never refuse what the prompt teaches: every (shaped
 *      type, service) pair in grammars/fewshot_analysis.jsonl is accepted.
 *   5. The grounding rule must never drop what the prompt teaches either:
 *      every entity in those examples occurs in its own query.
 *   6. docs/routing-eval.tsv is only a measurement while its ids exist.
 *
 * Includes route_types.c directly to reach its statics. */

#include "../../core/route_types.c"

#include "../../third_party/cJSON.h"
#include <assert.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void shape_is(const char *v, const char *want) {
  const char *got = route_shape_type(v);
  CHECK((!want && !got) || (want && got && !strcmp(want, got)),
        "shape of \"%s\": want %s, got %s", v ? v : "(null)",
        want ? want : "(none)", got ? got : "(none)");
}

static void test_shapes(void) {
  shape_is("8.8.8.8", "ip");
  shape_is("  8.8.8.8 ", "ip");
  shape_is("2001:4860:4860::8888", "ip");
  shape_is("192.0.2.0/24", "subnet");
  shape_is("2001:db8::/32", "subnet");
  shape_is("AS15169", "asn");
  shape_is("as2497", "asn");
  shape_is("CVE-2021-44228", "cve");
  shape_is("cve-2024-3094", "cve");
  shape_is("john.doe@example.com", "email");
  shape_is("example.org", "domain");
  shape_is("toyota.co.jp", "domain");
  shape_is("https://example.com/login", "url");
  shape_is("d41d8cd98f00b204e9800998ecf8427e", "hash");
  shape_is("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "hash");
  shape_is("00:1A:2B:3C:4D:5E", "mac");
  shape_is("00-1a-2b-3c-4d-5e", "mac");
  shape_is("35.6812, 139.7671", "coordinates");
  shape_is("48.8566,2.3522", "coordinates");
  shape_is("0x742d35Cc6634C0532925a3b844Bc454e4438f44e", "crypto");
  shape_is("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa", "crypto");
  shape_is("+81312345678", "phone");
  shape_is("+1 415 555 0132", "phone");
  shape_is("03-1234-5678", "phone");
  /* controls: things that are NOT the shape they resemble */
  shape_is("John Smith", NULL);
  shape_is("torvalds", NULL);
  shape_is("トヨタ自動車", NULL);
  shape_is("999.1.1.1", NULL);            /* not an address */
  shape_is("1.2.3", NULL);                /* a version, not a host */
  shape_is("1,2", NULL);                  /* two small integers */
  shape_is("91.5, 10.0", NULL);           /* latitude out of range */
  shape_is("2026-12-04", NULL);           /* a date is not a phone */
  shape_is("100-0001", NULL);             /* a postcode is not a phone */
  shape_is("1180301018771", NULL);        /* 法人番号: bare digits are not a phone */
  shape_is("9074729", NULL);              /* an IMO number has no shape here */
  shape_is("CVE-21-1", NULL);
  shape_is("AS", NULL);
  shape_is("deadbeef", NULL);             /* hex, but not a hash length */
  shape_is("", NULL);
  shape_is(NULL, NULL);

  /* authoritative: the list in the header, no more */
  static const char *const yes[] = { "email", "ip", "cve", "asn", "subnet",
                                     "mac", "coordinates", NULL };
  static const char *const no[] = { "domain", "url", "hash", "crypto", "phone",
                                    "person", NULL };
  for (int i = 0; yes[i]; i++) CHECK(route_shape_authoritative(yes[i]), "%s", yes[i]);
  for (int i = 0; no[i]; i++) CHECK(!route_shape_authoritative(no[i]), "%s", no[i]);
  CHECK(!route_shape_authoritative(NULL), "NULL");
  /* every shape is a schema type with a bit, so a label can speak for it */
  static const char *const shapes[] = { "email", "ip", "subnet", "asn", "cve",
    "hash", "crypto", "url", "mac", "coordinates", "domain", "phone", NULL };
  for (int i = 0; shapes[i]; i++)
    CHECK(route_type_bit(shapes[i]) != 0, "no bit for shape %s", shapes[i]);
  printf("  ok: shapes, their look-alikes, and which are authoritative\n");
}

static int has_type(const route_query *q, const char *t) {
  for (int i = 0; i < q->count; i++) if (!strcmp(q->types[i], t)) return 1;
  return 0;
}

static void test_query_types(void) {
  route_query q;
  route_query_types("8.8.8.8", &q);
  CHECK(q.count == 1 && has_type(&q, "ip") && q.bare && !q.guessed, "bare ip");
  route_query_types("+1 415 555 0132", &q);
  CHECK(q.count == 1 && has_type(&q, "phone") && q.bare, "a spaced phone is one entity");
  route_query_types("35.6812, 139.7671", &q);
  CHECK(q.count == 1 && has_type(&q, "coordinates") && q.bare, "a spaced pair is one entity");
  route_query_types("https://example.com/login", &q);
  CHECK(has_type(&q, "url") && has_type(&q, "domain") && q.bare,
        "a URL names a host");

  route_query_types("check 8.8.8.8 for abuse reports", &q);
  CHECK(q.count == 1 && has_type(&q, "ip") && !q.bare && !q.guessed, "ip in a sentence");
  route_query_types("who owns example.org?", &q);
  CHECK(has_type(&q, "domain") && !q.bare, "trailing punctuation is the sentence's");
  route_query_types("which carrier is +81 90 1234 5678 on", &q);
  CHECK(has_type(&q, "phone") && !q.bare, "a spaced phone inside a sentence");
  route_query_types("what is at 35.6812, 139.7671", &q);
  CHECK(has_type(&q, "coordinates") && !q.bare, "a spaced pair inside a sentence");
  route_query_types("does john.doe@example.com use 8.8.8.8", &q);
  CHECK(has_type(&q, "email") && has_type(&q, "ip") && q.count == 2, "two shapes");

  route_query_types("John Smith", &q);
  CHECK(q.guessed && q.bare && has_type(&q, "person") && has_type(&q, "company") &&
        !strcmp(q.types[0], "person"), "two plain words: a name, guessed");
  route_query_types("torvalds", &q);
  CHECK(q.guessed && !strcmp(q.types[0], "username") && has_type(&q, "person"),
        "one plain word: an account first");
  route_query_types("john_doe99", &q);
  CHECK(q.guessed && q.count == 1 && has_type(&q, "username"), "a handle");
  route_query_types("トヨタ自動車", &q);
  CHECK(q.guessed && has_type(&q, "company"), "a name in Japanese");

  /* controls: a sentence with no shape says nothing, and so does nothing */
  route_query_types("weather in Osaka", &q);
  CHECK(q.count == 0, "a function word makes it a sentence");
  route_query_types("company registration details for Rakuten", &q);
  CHECK(q.count == 0, "five words is a sentence");
  route_query_types("an event on 2026-12-04", &q);
  CHECK(q.count == 0, "a date in a sentence is not a phone");
  route_query_types("", &q);
  CHECK(q.count == 0, "empty");
  route_query_types(NULL, &q);
  CHECK(q.count == 0, "NULL");
  /* Japanese spellings of the same shapes: full-width digits and letters, the
   * long-vowel mark used as a hyphen, and an entity glued to Japanese words.
   * Measured 2026-12-23 on docs/routing-eval.tsv: these six were typed as a
   * guessed name (or nothing) and so never offered the IP / phone / email
   * pivots. */
  route_query_types("８．８．８．８", &q);
  CHECK(q.count == 1 && has_type(&q, "ip") && q.bare && !q.guessed, "full-width ip");
  route_query_types("０９０ー１２３４ー５６７８", &q);
  CHECK(has_type(&q, "phone") && q.bare && !q.guessed, "phone with ー for hyphens");
  route_query_types("０３－１２３４－５６７８", &q);
  CHECK(has_type(&q, "phone") && q.bare && !q.guessed, "full-width phone");
  route_query_types("ｊｏｈｎ．ｄｏｅ＠ｅｘａｍｐｌｅ．ｃｏｍ", &q);
  CHECK(has_type(&q, "email") && q.bare && !q.guessed, "full-width email");
  route_query_types("example.orgのドメインの所有者は？", &q);
  CHECK(has_type(&q, "domain") && !q.bare && !q.guessed, "a domain glued to Japanese words");
  route_query_types("０９０－１２３４－５６７８の持ち主は誰ですか", &q);
  CHECK(has_type(&q, "phone") && !q.bare, "a full-width phone inside a Japanese sentence");
  route_query_types("IMO 9074729", &q);
  CHECK(has_type(&q, "vessel") && q.bare && !q.guessed, "an IMO number");
  route_query_types("9074729", &q);
  CHECK(!has_type(&q, "vessel"), "seven bare digits are not an IMO number");
  /* the fold must not turn a Japanese name into something else */
  route_query_types("田中太郎", &q);
  CHECK(q.guessed && has_type(&q, "person"), "a Japanese person name stays a guessed name");
  printf("  ok: query types — bare vs in a sentence, shape vs guess\n");
}

static void test_grounding(void) {
  CHECK(route_value_in_text("8.8.8.8", "check 8.8.8.8 for abuse"), "verbatim");
  CHECK(route_value_in_text("EXAMPLE.org", "who owns example.ORG"), "case");
  CHECK(route_value_in_text("+14155550132", "call +1 (415) 555-0132 now"),
        "a model tidying a phone number is not inventing one");
  CHECK(route_value_in_text("John Smith", "find john   smith"), "whitespace");
  CHECK(route_value_in_text("example.com", "{\"url\":\"https://www.example.com/a\"}"),
        "the host out of a URL in the results");
  /* controls */
  CHECK(!route_value_in_text("1.1.1.1", "check 8.8.8.8 for abuse"), "another ip");
  CHECK(!route_value_in_text("user@domain.com", "find john smith"),
        "an address copied out of a prompt example");
  CHECK(!route_value_in_text("Akio Toyoda", "who runs Toyota"), "recalled, not read");
  CHECK(!route_value_in_text("", "anything"), "empty value");
  CHECK(!route_value_in_text("x", NULL) && !route_value_in_text(NULL, "x"), "NULL");
  printf("  ok: grounding — tidied formatting matches, an invented value does not\n");
}

/* 3. The hand table against the live registry. */
static void test_table_ids(void) {
  int bad = 0, rows = 0;
  const char *types;
  for (int i = 0; route_table_row(i, &types); i++) {
    const char *id = route_table_row(i, &types);
    rows++;
    for (int j = 0; j < i; j++)
      CHECK(strcmp(route_table_row(j, NULL), id), "%s is in the table twice", id);
    const source_def *d = registry_get(id);
    if (!d || !registry_is_entity_pivot(d)) {
      /* a sanitizer tree runs on a sampled registry; only a FULL one can say
       * an id is gone */
      if (getenv("JO_TEST_REGISTRY_STRIDE")) continue;
      printf("  MISSING %s is in core/route_types.c's table but is not a "
             "registered entity pivot\n", id);
      bad++;
      continue;
    }
    unsigned prim = 0; int any = 0;
    unsigned all = route_pivot_types(id, &prim, &any);
    CHECK(all || any, "%s: row \"%s\" parsed to no type", id, types);
    CHECK((prim & ~all) == 0, "%s: primary outside its types", id);
  }
  CHECK(bad == 0, "%d table ids not registered", bad);
  int ntab = 0, npiv = 0, nlab = route_labelled_count(&ntab, &npiv);
  printf("  table: %d rows, %d resolve; %d of %d entity pivots carry a label\n",
         rows, ntab, nlab, npiv);
  if (!getenv("JO_TEST_REGISTRY_STRIDE")) {
    CHECK(ntab == rows, "every row resolves");
    /* route_types.h says how thin the labels are (297 of 2,231 when
     * written). Pinned as a floor so that statement cannot silently become
     * an overstatement. */
    CHECK(nlab >= 280, "labelled pivots fell to %d", nlab);
  }
}

static void test_labels_and_gate(void) {
  if (getenv("JO_TEST_REGISTRY_STRIDE")) { printf("  (sampled registry: label cases skipped)\n"); return; }
  char why[200];
  /* the canonical service for a type comes first, whatever the query */
  const char **ids = NULL; int np = 0;
  int n = route_pivots_for("ip", &ids, &np);
  CHECK(n > 20 && np > 10 && np <= n, "ip pivots: %d (%d primary)", n, np);
  CHECK(n > 0 && !strcmp(ids[0], "IP_GEOLOCATION"), "ip: canonical first");
  for (int i = 0; i < n; i++)
    for (int j = i + 1; j < n; j++) CHECK(strcmp(ids[i], ids[j]), "ip: %s twice", ids[i]);
  int saw_corpus = 0;
  for (int i = 0; i < n; i++) saw_corpus |= !strcmp(ids[i], "JP_CORPUS_LOOKUP");
  CHECK(!saw_corpus, "a free-text pivot says nothing about a type and is not listed");
  free((void *)ids);
  n = route_pivots_for("domain", &ids, &np);
  CHECK(n > 0 && !strcmp(ids[0], "DOMAIN_WHOIS"), "domain: canonical first");
  free((void *)ids);
  CHECK(route_pivots_for("keyword", &ids, &np) == 0 && !ids, "a type with no bit");

  /* labelled and for the type */
  CHECK(route_pivot_accepts("IP_GEOLOCATION", "ip", "8.8.8.8", why, sizeof why) == 1, "ip->geo");
  CHECK(route_pivot_accepts("DOMAIN_WHOIS", "domain", "example.org", NULL, 0) == 1, "domain->whois");
  /* a URL names a host: never refused where a domain is taken, and back */
  CHECK(route_pivot_accepts("DOMAIN_WHOIS", "url", "https://example.org/a", NULL, 0) == 1, "url->whois");
  CHECK(route_pivot_accepts("WAYBACK_MACHINE", "domain", "example.org", NULL, 0) == 1, "domain->wayback");
  /* labelled and NOT for the type: refused, with a reason */
  CHECK(route_pivot_accepts("DOMAIN_WHOIS", "ip", "8.8.8.8", why, sizeof why) == 0 &&
        strstr(why, "takes domain") && strstr(why, "not ip"), "ip->whois: %s", why);
  CHECK(route_pivot_accepts("HASH_LOOKUP", "cve", "CVE-2021-44228", why, sizeof why) == 0, "cve->hash");
  CHECK(route_pivot_accepts("PERSON_SEARCH", "ip", "8.8.8.8", why, sizeof why) == 0, "ip->person");
  /* free text takes anything */
  CHECK(route_pivot_accepts("JP_CORPUS_LOOKUP", "ip", "8.8.8.8", NULL, 0) == 1, "corpus");
  CHECK(route_pivot_accepts("SANCTIONS_CHECK", "ip", "8.8.8.8", NULL, 0) == 1, "sanctions is a name search");
  /* an hpengine row is asked through the engine's own gate */
  CHECK(route_pivot_accepts("IPWHOIS_LOOKUP", "ip", "8.8.8.8", NULL, 0) == 1, "hp want:ip");
  CHECK(route_pivot_accepts("IPWHOIS_LOOKUP", "domain", "example.org", why, sizeof why) == 0 &&
        strstr(why, "ip-shaped"), "hp gate refuses: %s", why);
  CHECK(route_pivot_accepts("CRTSH_CERTIFICATES", "email", "a@example.org", NULL, 0) == 1,
        "the engine reduces an email to its host, so the gate must not refuse it");
  /* not judged: an unlabelled pivot, an unknown one, a type with no bit */
  const source_card *c = NULL;
  int nc = source_cards_all(&c), unl = 0;
  for (int i = 0; i < nc && !unl; i++) {
    if (c[i].kind != SC_KIND_PIVOT) continue;
    int any = 0;
    if (route_pivot_types(c[i].def->id, NULL, &any) || any) continue;
    unl = 1;
    CHECK(route_pivot_accepts(c[i].def->id, "ip", "8.8.8.8", NULL, 0) == -1,
          "%s is unlabelled and must not be judged", c[i].def->id);
  }
  CHECK(unl, "no unlabelled pivot found to test with");
  CHECK(route_pivot_accepts("NO_SUCH_PIVOT", "ip", "8.8.8.8", NULL, 0) == -1, "unknown id");
  CHECK(route_pivot_accepts("DOMAIN_WHOIS", "keyword", "x", NULL, 0) == -1, "no bit");
  printf("  ok: labels — canonical first, the gate refuses with a reason, "
         "an unlabelled pivot is never judged\n");
}

/* 2026-12-12: a bound name labels the pivot here, and a free-text parameter
 * makes a row with no type `*`, never a typed row. Since 2026-12-13 there is
 * one parameter table (RT_PARAMS), so the card cannot know a name this does
 * not. */
static void test_bound_params(void) {
  if (getenv("JO_TEST_REGISTRY_STRIDE")) return;
  static const struct { const char *id; unsigned bit; } C[] = {
    { "REDHAT_CVE_BY_PACKAGE", RT_PACKAGE },   /* ?package={q}: dead before */
    { "NVD_CVE_HISTORY", RT_CVE },             /* ?cveId={qU}               */
    { "HUDSON_ROCK_USERNAME", RT_USERNAME },   /* ?username={qn}            */
    { "IN_GST_TAXPAYER", RT_TAX_ID },          /* ?gstin={qn}               */
    { "US_SAM_EXCLUSIONS", RT_PERSON | RT_COMPANY },
  };
  for (size_t i = 0; i < sizeof C / sizeof *C; i++) {
    if (!registry_get(C[i].id)) continue;
    unsigned t = route_pivot_types(C[i].id, NULL, NULL);
    CHECK((t & C[i].bit) == C[i].bit, "%s: label 0x%x lacks 0x%x", C[i].id, t, C[i].bit);
  }
  /* an hpengine row bound only to search words (`?q=`…) is `*`, and its
   * card says text and nothing else */
  int any = 0, seen = 0;
  const source_card *c = NULL;
  int nc = source_cards_all(&c);
  for (int i = 0; i < nc; i++) {
    if (c[i].kind != SC_KIND_PIVOT || !hp_spec_get(c[i].def->id)) continue;
    const char *pv = c[i].entity_provenance;
    if (!pv || !strstr(pv, "param:") || strstr(pv, "table:")) continue;
    if (route_pivot_types(c[i].def->id, NULL, &any)) continue;
    CHECK(any, "%s: text-only row is not `*`", c[i].def->id);
    CHECK(c[i].entity_types == SC_ET_TEXT, "%s: `*` row's card is %#x",
          c[i].def->id, c[i].entity_types);
    seen++;
  }
  CHECK(seen > 100, "only %d text-only rows", seen);
  /* the one parameter table: every name normalised (lower-case [a-z0-9],
   * as bound names are compared), once, and each says a type or free text */
  const char *pn = NULL; unsigned pb = 0; int pt = 0;
  for (int i = 0; route_param_row(i, &pn, &pb, &pt); i++) {
    for (const char *p = pn; *p; p++)
      CHECK((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9'),
            "param '%s' can never match a normalised name", pn);
    CHECK((pb != 0) != (pt != 0), "param '%s': a type or free text, not both/neither", pn);
    const char *qn = NULL;
    for (int j = 0; j < i && route_param_row(j, &qn, NULL, NULL); j++)
      CHECK(strcmp(pn, qn), "param '%s' listed twice", pn);
  }
  /* a typed row that also binds a search word stays typed, not `*` */
  if (registry_get("CLOUDFLARE_DNS_QUERY")) {
    unsigned t = route_pivot_types("CLOUDFLARE_DNS_QUERY", NULL, &any);
    CHECK((t & RT_DOMAIN) && !any, "CLOUDFLARE_DNS_QUERY became free text");
  }
  printf("  ok: bound names reach the router; text-only rows are `*`, typed rows stay typed\n");
}

static char *slurp(const char *rel) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", JO_REPO_ROOT, rel);
  FILE *f = fopen(path, "r");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *b = malloc((size_t)n + 1);
  if (b) { n = (long)fread(b, 1, (size_t)n, f); b[n] = 0; }
  fclose(f);
  return b;
}

/* 4 and 5. The routing examples the model is taught from. */
static void test_fewshot_is_never_contradicted(void) {
  char *all = slurp("grammars/fewshot_analysis.jsonl");
  assert(all && "grammars/fewshot_analysis.jsonl is readable");
  int sampled = getenv("JO_TEST_REGISTRY_STRIDE") != NULL;
  int ex = 0, ents = 0, pairs = 0, judged = 0;
  char *save = NULL;
  for (char *line = strtok_r(all, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    cJSON *j = cJSON_Parse(line);
    if (!j) continue;
    const cJSON *q = cJSON_GetObjectItem(j, "query");
    const cJSON *r = cJSON_GetObjectItem(j, "response");
    cJSON *resp = cJSON_IsString(r) ? cJSON_Parse(r->valuestring) : NULL;
    const cJSON *e;
    /* Hoisted: cJSON_ArrayForEach expands its argument unparenthesised into
     * `(array != NULL) ? (array)->child : NULL`, so a conditional passed in
     * directly parses as something else. gcc's default build let that through
     * as a warning; the ASan build in CI fails on it (-Wint-conversion). */
    const cJSON *ents_arr = resp ? cJSON_GetObjectItem(resp, "entities") : NULL;
    ex++;
    cJSON_ArrayForEach(e, ents_arr) {
      const cJSON *v = cJSON_GetObjectItem(e, "value");
      const cJSON *t = cJSON_GetObjectItem(e, "type");
      if (!cJSON_IsString(v) || !cJSON_IsString(q)) continue;
      ents++;
      CHECK(route_value_in_text(v->valuestring, q->valuestring),
            "example \"%s\" teaches the entity \"%s\", which the grounding "
            "rule would drop", q->valuestring, v->valuestring);
      const char *shape = route_shape_type(v->valuestring);
      if (sampled || !shape || !cJSON_IsString(t) || strcmp(shape, t->valuestring)) continue;
      const cJSON *s;
      cJSON_ArrayForEach(s, cJSON_GetObjectItem(e, "services")) {
        if (!cJSON_IsString(s)) continue;
        pairs++;
        char why[200];
        int a = route_pivot_accepts(s->valuestring, shape, v->valuestring, why, sizeof why);
        if (a >= 0) judged++;
        CHECK(a != 0, "example \"%s\" routes %s \"%s\" to %s, which the gate "
              "would refuse (%s)", q->valuestring, shape, v->valuestring,
              s->valuestring, why);
      }
    }
    cJSON_Delete(resp);
    cJSON_Delete(j);
  }
  free(all);
  CHECK(ex >= 70 && ents >= 70, "only %d examples / %d entities read", ex, ents);
  printf("  ok: %d examples, %d entities all grounded in their query; %d "
         "(shaped entity, service) pairs, %d judged, none refused\n",
         ex, ents, pairs, judged);
}

/* 4b. Every service an example names FITS the entity it is named for
 * (2026-12-07). The check above only asks that the gate does not REFUSE a
 * shaped pair, which an unlabelled pivot passes by never being judged — and
 * the examples had drifted into exactly that: an IP routed to PORT_SCANNER
 * (a "_probe" collector, not an entity pivot), companies to PRTIMES (a feed)
 * and to ticker-only BUFFETT_CODE / JPX_SHORT_SELLING, every email to
 * PASSWORD_CHECKER, VAT numbers to name searches. Now, for a type with a bit,
 * the service must be a registered entity pivot LABELLED for it (1, not -1);
 * a type with no bit (satellite, keyword) cannot be judged by a label, so its
 * services need only be registered entity pivots that the gate does not
 * refuse. And the types the analysis model was not shown an example of when
 * the reference types were added must each have one. */
static void test_fewshot_routes_fit(void) {
  if (getenv("JO_TEST_REGISTRY_STRIDE")) { printf("  (sampled registry: fewshot fit skipped)\n"); return; }
  char *all = slurp("grammars/fewshot_analysis.jsonl");
  assert(all);
  static const char *const MUST[] = { "tax_id", "vehicle", "document", "package",
    "security", "date", "country", "identifier", NULL };
  int seen[8] = {0};
  int pairs = 0, labelled = 0;
  char *save = NULL;
  for (char *line = strtok_r(all, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    cJSON *j = cJSON_Parse(line);
    if (!j) { CHECK(0, "unparseable example line"); continue; }
    const cJSON *q = cJSON_GetObjectItem(j, "query");
    const cJSON *r = cJSON_GetObjectItem(j, "response");
    cJSON *resp = cJSON_IsString(r) ? cJSON_Parse(r->valuestring) : NULL;
    CHECK(resp != NULL, "example %s: response is not JSON", cJSON_IsString(q) ? q->valuestring : "?");
    const cJSON *ents_arr = resp ? cJSON_GetObjectItem(resp, "entities") : NULL;
    const cJSON *e;
    cJSON_ArrayForEach(e, ents_arr) {
      const cJSON *v = cJSON_GetObjectItem(e, "value");
      const cJSON *t = cJSON_GetObjectItem(e, "type");
      if (!cJSON_IsString(v) || !cJSON_IsString(t)) { CHECK(0, "entity without value/type"); continue; }
      for (int k = 0; MUST[k]; k++) if (!strcmp(MUST[k], t->valuestring)) seen[k] = 1;
      int has_bit = route_type_bit(t->valuestring) != 0;
      const cJSON *s;
      cJSON_ArrayForEach(s, cJSON_GetObjectItem(e, "services")) {
        if (!cJSON_IsString(s)) continue;
        pairs++;
        const source_def *d = registry_get(s->valuestring);
        CHECK(d && registry_is_entity_pivot(d), "example \"%s\" names %s, which is "
              "not a registered entity pivot", q->valuestring, s->valuestring);
        char why[200] = "";
        int a = route_pivot_accepts(s->valuestring, t->valuestring, v->valuestring, why, sizeof why);
        if (has_bit) {
          if (a == 1) labelled++;
          CHECK(a == 1, "example \"%s\" routes %s \"%s\" to %s, which is %s",
                q->valuestring, t->valuestring, v->valuestring, s->valuestring,
                a == 0 ? why : "not labelled for that type");
        } else {
          CHECK(a != 0, "example \"%s\" routes \"%s\" to %s, which the gate refuses (%s)",
                q->valuestring, v->valuestring, s->valuestring, why);
        }
      }
    }
    /* recommended_services is a subset of what the entities name */
    const cJSON *rec;
    /* Hoisted: cJSON_ArrayForEach does not parenthesise its argument, so a
     * conditional inside it is an int/pointer mismatch on CI's gcc. */
    const cJSON *rec_arr = resp ? cJSON_GetObjectItem(resp, "recommended_services") : NULL;
    cJSON_ArrayForEach(rec, rec_arr) {
      int found = 0;
      cJSON_ArrayForEach(e, ents_arr) {
        const cJSON *s;
        cJSON_ArrayForEach(s, cJSON_GetObjectItem(e, "services"))
          if (cJSON_IsString(s) && cJSON_IsString(rec) && !strcmp(s->valuestring, rec->valuestring)) found = 1;
      }
      CHECK(found, "example \"%s\" recommends %s, which no entity names", q->valuestring,
            cJSON_IsString(rec) ? rec->valuestring : "?");
    }
    cJSON_Delete(resp);
    cJSON_Delete(j);
  }
  free(all);
  for (int k = 0; MUST[k]; k++)
    CHECK(seen[k], "no routing example teaches the type %s", MUST[k]);
  /* the two labels this was found through */
  CHECK(route_pivot_accepts("PASSWORD_CHECKER", "email", "a@example.org", NULL, 0) == -1,
        "PASSWORD_CHECKER takes a password; an email is not offered to it by type");
  CHECK(route_pivot_accepts("VAT_VALIDATOR", "tax_id", "DE123456789", NULL, 0) == 1 &&
        route_pivot_accepts("VAT_VALIDATOR", "company", "Acme Corp", NULL, 0) == 0,
        "VAT_VALIDATOR takes a VAT number, not a company name");
  printf("  ok: %d (entity, service) pairs in the examples, %d labelled for their "
         "type, every reference type taught\n", pairs, labelled);
}

/* 6. The evaluation set's ids. */
static void test_eval_set_ids(void) {
  char *all = slurp("docs/routing-eval.tsv");
  assert(all && "docs/routing-eval.tsv is readable");
  int rows = 0, ids = 0, bare = 0, sent = 0;
  char *save = NULL;
  for (char *line = strtok_r(all, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    line[strcspn(line, "\r")] = 0;   /* a Windows checkout (autocrlf) */
    if (!line[0] || line[0] == '#') continue;
    char *q = strchr(line, '\t');
    char *e = q ? strchr(q + 1, '\t') : NULL;
    CHECK(q && e, "malformed row: %s", line);
    if (!q || !e) continue;
    *q = 0; *e++ = 0;
    rows++;
    if (!strcmp(line, "bare")) bare++; else if (!strcmp(line, "sentence")) sent++;
    else CHECK(0, "unknown population %s", line);
    char *s2 = NULL;
    for (char *id = strtok_r(e, "|", &s2); id; id = strtok_r(NULL, "|", &s2)) {
      ids++;
      if (getenv("JO_TEST_REGISTRY_STRIDE")) continue;
      const source_def *d = registry_get(id);
      CHECK(d && registry_is_entity_pivot(d),
            "%s (query \"%s\") is not a registered entity pivot", id, q + 1);
    }
  }
  free(all);
  CHECK(bare >= 30 && sent >= 20, "set shrank: %d bare, %d sentence", bare, sent);
  printf("  ok: routing-eval.tsv — %d rows (%d bare, %d sentence), %d ids all "
         "registered pivots\n", rows, bare, sent, ids);
}

/* 6. core/route_labels.def: each sample is a value of the row's own label
 * and passes the row's own hpengine gate — a sample the gate would skip
 * measures nothing, and one of the wrong shape measures the table. The new
 * vocabulary has names, and a type with a shape is checked against it. */
static void test_label_samples(void) {
  for (int b = 18; b < RT_COUNT; b++)
    CHECK(route_type_name(b) && route_type_bit(route_type_name(b)) == (1u << b),
          "type bit %d has a name", b);
  if (getenv("JO_TEST_REGISTRY_STRIDE")) { printf("  (sampled registry: samples skipped)\n"); return; }
  int n = 0;
  const char *types;
  for (int i = 0; route_table_row(i, &types); i++) {
    const char *id = route_table_row(i, NULL);
    const char *smp = route_pivot_sample(id);
    if (!smp) continue;
    n++;
    unsigned prim = 0; int any = 0;
    unsigned all = route_pivot_types(id, &prim, &any);
    if (!prim && any) continue;                      /* free text: any word */
    unsigned first = prim ? prim : all;
    int b = 0;
    while (b < RT_COUNT && !(first & (1u << b))) b++;
    if (b == RT_COUNT) continue;
    const char *t = route_type_name(b);
    char why[200] = "";
    CHECK(route_pivot_accepts(id, t, smp, why, sizeof why) != 0,
          "%s: its own sample \"%s\" is refused as %s: %s", id, smp, t, why);
    const char *sh = route_shape_type(smp);
    if (route_shape_authoritative(t))
      CHECK(sh && !strcmp(sh, t), "%s: sample \"%s\" is not %s-shaped", id, smp, t);
  }
  /* the table's notation round-trips through the label --list-pivots prints */
  char lab[128];
  CHECK(!strcmp(route_pivot_label("IP_GEOLOCATION", lab, sizeof lab), "ip|domain"),
        "label notation: %s", lab);
  CHECK(!strcmp(route_pivot_label("NEWS_ARCHIVE", lab, sizeof lab), "|*"),
        "free text notation: %s", lab);
  CHECK(!strcmp(route_pivot_label("NO_SUCH_PIVOT", lab, sizeof lab), ""), "unknown");
  printf("  ok: %d table samples fit their own label and gate\n", n);
}

/* 7. Every type a label can carry is one the analysis model can NAME: in
 * the schema's entity-type enum, in the extraction grammar's etype rule and
 * in the prompt's type list (core/prompts.c). Added 2026-12-06 with the
 * eight label types — six of them (document, package, security, date,
 * country, identifier) were in none of the three, so the model could never
 * emit them and the labels could only ever refuse. */
static void test_vocabulary_in_schema(void) {
  char *schema = slurp("grammars/osint_analysis.schema.json");
  char *gbnf = slurp("grammars/entity_extraction.gbnf");
  char *prompts = slurp("native/core/prompts.c");
  CHECK(schema && gbnf && prompts, "schema, grammar and prompts readable");
  if (!schema || !gbnf || !prompts) { free(schema); free(gbnf); free(prompts); return; }
  /* the prompt's list only: ENTITY_TYPES_PROMPT up to its closing ';' */
  char *plist = strstr(prompts, "ENTITY_TYPES_PROMPT =");
  char *pend = plist ? strchr(plist, ';') : NULL;
  CHECK(plist && pend, "ENTITY_TYPES_PROMPT found in core/prompts.c");
  if (!plist || !pend) { free(schema); free(gbnf); free(prompts); return; }
  *pend = 0;
  cJSON *j = cJSON_Parse(schema);
  const cJSON *en = NULL;
  const cJSON *props = j ? cJSON_GetObjectItem(j, "properties") : NULL;
  const cJSON *ents = props ? cJSON_GetObjectItem(props, "entities") : NULL;
  const cJSON *items = ents ? cJSON_GetObjectItem(ents, "items") : NULL;
  const cJSON *ip = items ? cJSON_GetObjectItem(items, "properties") : NULL;
  const cJSON *ty = ip ? cJSON_GetObjectItem(ip, "type") : NULL;
  en = ty ? cJSON_GetObjectItem(ty, "enum") : NULL;
  CHECK(cJSON_IsArray(en), "the schema's entity type enum was found");
  for (int b = 0; b < RT_COUNT; b++) {
    const char *t = route_type_name(b);
    int in_enum = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, en)
      if (cJSON_IsString(e) && !strcmp(e->valuestring, t)) in_enum = 1;
    char q[48];
    snprintf(q, sizeof q, "\"%s\"", t);                /* "tax_id" in the gbnf */
    char w1[48], w2[48];
    snprintf(w1, sizeof w1, " %s,", t);
    snprintf(w2, sizeof w2, " %s\\n", t);             /* " tax_id\n" in the C source */
    CHECK(in_enum, "type %s is not in the schema's entity enum", t);
    CHECK(strstr(gbnf, q) != NULL, "type %s is not in entity_extraction.gbnf", t);
    CHECK(strstr(plist, w1) != NULL || strstr(plist, w2) != NULL,
          "type %s is not in the prompt's type list", t);
  }
  cJSON_Delete(j);
  free(schema); free(gbnf); free(prompts);
  printf("  ok: all %d label types are nameable by the analysis model\n", RT_COUNT);
}

int main(void) {
  printf("test_route_types (registry: %d sources)\n", registry_count());
  test_shapes();
  test_query_types();
  test_grounding();
  test_table_ids();
  test_labels_and_gate();
  test_bound_params();
  test_fewshot_is_never_contradicted();
  test_fewshot_routes_fit();
  test_eval_set_ids();
  test_label_samples();
  test_vocabulary_in_schema();
  if (fails) { printf("test_route_types: %d FAILED\n", fails); return 1; }
  printf("test_route_types: ok\n");
  return 0;
}
