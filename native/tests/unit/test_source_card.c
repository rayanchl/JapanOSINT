/* tests/unit/test_source_card.c — the card text every source is found by
 * (core/source_card.c) and the curated alias table (core/service_aliases.c).
 *
 * WHAT IS BEING PROTECTED.
 *   1. Authoring-time noise ("33 datasets at authoring time", "At probe time
 *      (2026-09-14) …", "MEASURED 2026-10-05 …") is removed at CLAUSE level:
 *      the clause goes, the description it was attached to stays. A cleaner
 *      that ate the whole sentence would turn "Tochigi press releases" into
 *      an empty card; one that kept the clause leaves the date and the count
 *      as the strongest tokens on near-identical template rows.
 *   2. Nothing is invented: a card is the id, the name and the source's own
 *      sentences. Checked by requiring every card to START with its id.
 *   3. Every alias names a registered source (registry_get), so a retired
 *      source cannot keep phrases pointing at nothing — and its phrases are
 *      on that source's card.
 *   4. Kinds partition the registry exactly as the dispatcher's pivot rule
 *      does: collector "osint" + interval 0, and nothing else, is a pivot.
 *
 * Includes source_card.c directly, so run.sh links every object EXCEPT
 * obj/core/source_card.o and obj/main.o. */

#include "../../core/source_card.c"
#include "../../lib/hpengine.h"

#include <assert.h>

static void expect_clean(const char *in, const char *want) {
  char *got = source_card_clean(in);
  if (!got || strcmp(got, want) != 0) {
    fprintf(stderr, "clean(\"%s\")\n  got:  \"%s\"\n  want: \"%s\"\n", in,
            got ? got : "(null)", want);
    assert(0);
  }
  free(got);
}

static void test_noise(void) {
  expect_clean("Tochigi press releases, 50 items at probe time.",
               "Tochigi press releases.");
  expect_clean("Every dataset of Gifu (岐阜県オープンデータカタログ; 17 datasets "
               "at authoring time): title, licence.",
               "Every dataset of Gifu (岐阜県オープンデータカタログ): title, licence.");
  expect_clean("Sejm votes. At probe time (2026-09-14) returnCountOnly reported "
               "1,234 features. Keyed on vote id.",
               "Sejm votes. Keyed on vote id.");
  expect_clean("Transport note, MEASURED 2026-10-06: api answers 200.", "");
  expect_clean("The full list of main roll-call votes (2,421 at authoring time), "
               "with the result.",
               "The full list of main roll-call votes, with the result.");
  /* not noise: "measured" as a description of the data */
  expect_clean("Traffic volumes measured by image recognition on MLIT road CCTV.",
               "Traffic volumes measured by image recognition on MLIT road CCTV.");
  /* abbreviations are not sentence ends; a repeated sentence is said once */
  expect_clean("Filings e.g. 10-K and 8-K. Filings e.g. 10-K and 8-K.",
               "Filings e.g. 10-K and 8-K.");
  expect_clean("", "");
  printf("  noise removed at clause level, descriptions kept: ok\n");
}

static void test_cards(void) {
  const source_card *c = NULL;
  int n = source_cards_all(&c);
  assert(n == registry_count() && c);
  int kinds[SC_NKINDS] = {0}, noisy = 0;
  for (int i = 0; i < n; i++) {
    if (!c[i].text) continue;
    /* every card is the source's own id first: nothing generated in front */
    size_t il = strlen(c[i].def->id);
    assert(!strncmp(c[i].text, c[i].def->id, il));
    assert(c[i].hash == vecindex_hash(c[i].text));
    kinds[c[i].kind]++;
    const source_def *d = c[i].def;
    int pivot = registry_is_entity_pivot(d);   /* the ONE rule (source.h) */
    assert((c[i].kind == SC_KIND_PIVOT) == pivot);
    if (c[i].kind == SC_KIND_POD) assert(d->collector[0] == '_');
    if (noise_at(c[i].text, strlen(c[i].text)) >= 0) noisy++;
    assert(source_card_get(d->id) != NULL);
  }
  assert(noisy == 0);
  assert(kinds[SC_KIND_PIVOT] > 0 && kinds[SC_KIND_SCHEDULED] > 0);
  printf("  %d cards: %d pivot, %d scheduled, %d pod, %d manual; none carries "
         "an authoring-time clause: ok\n", n, kinds[0], kinds[1], kinds[2], kinds[3]);
}

static void test_aliases(void) {
  const service_alias *a = NULL;
  int n = service_aliases_all(&a);
  assert(n > 0 && a);
  for (int i = 0; i < n; i++) {
    if (!registry_get(a[i].id)) {
      fprintf(stderr, "alias for unregistered id %s\n", a[i].id);
      assert(0);
    }
    assert(a[i].phrases && *a[i].phrases);
    const source_card *c = source_card_get(a[i].id);
    assert(c && strstr(c->text, a[i].phrases));     /* it is on the card */
    for (int j = 0; j < i; j++) assert(strcmp(a[i].id, a[j].id));   /* once */
  }
  printf("  %d aliases, every id registered and on its card: ok\n", n);
}

/* A template's coarse types, read the one way there is since 2026-12-13:
 * the router's parameter table (core/route_types.c route_scan_template),
 * then the one mapping (route_card_bits). A free-text name makes the
 * template `*` only when nothing else types it, as for a whole row. */
static unsigned scan_template(const char *t, char *prov, size_t cap) {
  int text = 0;
  unsigned rt = route_scan_template(t, 0, &text, prov, cap);
  return route_card_bits(rt, text && !rt);
}

/* 5. Entity types: pivots only, every label backed by a recorded fact, and
 * the card mask is exactly route_card_bits() of the router's label — the two
 * vocabularies cannot disagree. Prints how many pivots stay unlabelled. */
static void test_entity_types(void) {
  char prov[256] = {0};
  assert(scan_template("https://x/api?imo={qd}&page={page}", prov, sizeof prov)
         == SC_ET_VESSEL && !strcmp(prov, "param:imo"));
  prov[0] = 0;
  assert(scan_template("https://x/v1/domain/{qh}/whois", prov, sizeof prov)
         == SC_ET_DOMAIN_IP && strstr(prov, "token:qh") && strstr(prov, "param:domain"));
  prov[0] = 0;
  assert(scan_template("{\"e-mail\": \"{Q}\"}", prov, sizeof prov) == SC_ET_EMAIL);
  prov[0] = 0;
  /* `q` and `name` name no TYPE, but they do say the row searches free text
   * (SC_ET_TEXT); a bare `id` looks a value up and stays unlabelled. */
  assert(scan_template("https://x/search?q={q}&name={q}", prov, sizeof prov)
         == SC_ET_TEXT && strstr(prov, "param:q"));
  prov[0] = 0;
  assert(scan_template("https://x/lookup?id={q}", prov, sizeof prov) == 0);
  prov[0] = 0;
  assert(scan_template("https://x/s?razonSocial={q}", prov, sizeof prov) == SC_ET_COMPANY);
  /* Names behind quotes, operators and functions (bound_name_wrapped). */
  static const struct { const char *t; unsigned want; const char *prov; } W[] = {
    { "https://api.fda.gov/x.json?search=recalling_firm:%22{q}%22&limit=1",
      SC_ET_COMPANY, "param:recallingfirm" },
    { "https://x/e.json?search=patient.drug.openfda.manufacturer_name:%22{q}%22",
      SC_ET_COMPANY, "param:manufacturername" },
    { "https://x/q?q=%7B%22_contains%22%3A%7B%22assignee_organization%22%3A%22{q}%22%7D%7D",
      SC_ET_COMPANY, "param:assigneeorganization" },
    { "https://x/siret?q=denominationUniteLegale:\"{q}\"", SC_ET_COMPANY, NULL },
    { "https://x/v2/citations/doi:{q}", SC_ET_DOCUMENT, "param:doi" },
    { "https://x/authors/orcid:{q}", SC_ET_PERSON, "param:orcid" },
    { "https://x/do?service=3&author=%22{q}%22", SC_ET_PERSON, "param:author" },
    { "https://x/FeatureServer/0/query?where=UPPER(portname)%20LIKE%20UPPER(%27%25{q}%25%27)",
      SC_ET_PLACE, "param:portname" },
    { "https://x/api?$filter=Company_Name%20like%20{q}%20and%20s%20eq%2001",
      SC_ET_COMPANY, "param:companyname" },
    { "https://x/Zaak?$filter=contains(Titel,'{q}')&$top=1", SC_ET_TEXT, "param:titel" },
    { "https://x/Officers?$filter=substringof('{q}',FullName)&$top=1",
      SC_ET_PERSON, "param:fullname" },
    { "https://x/records?where=suggest(nom%2C%22{q}%22)", SC_ET_TEXT, "param:nom" },
    { "https://x/records?where=search(%22{q}%22)&limit=1", SC_ET_TEXT, "param:search" },
    { "https://x/0?conditions%5B0%5D%5Bproperty%5D=physician_last_name"
      "&conditions%5B0%5D%5Bvalue%5D={q}", SC_ET_PERSON, "param:physicianlastname" },
    { "https://x/sru?query=anywhere%3D%22{q}%22", SC_ET_TEXT, "param:anywhere" },
    /* No operator, or a name that says nothing: unlabelled. */
    { "https://x/q?query=x%20AND%20%22{q}%22", 0, NULL },
    { "https://x/510k.json?search=k_number:%22{q}%22", 0, NULL },
    { "https://x/sparql?query=rdfs%3Alabel%20%22{q}%22%40en", 0, NULL },
    { "https://x/refsearch?query=anywhere%20any%20{q}", 0, NULL },
    { "https://x/query?where=portid%3D%27{q}%27", 0, NULL },
  };
  for (size_t w = 0; w < sizeof W / sizeof *W; w++) {
    prov[0] = 0;
    unsigned got = scan_template(W[w].t, prov, sizeof prov);
    if (got != W[w].want || (W[w].prov && strcmp(prov, W[w].prov))) {
      fprintf(stderr, "wrapped name %zu: got %#x prov '%s' for %s\n", w, got, prov, W[w].t);
      assert(0);
    }
  }
  assert(source_entity_types_parse("vessel,domain_ip") ==
         (long)(SC_ET_VESSEL | SC_ET_DOMAIN_IP));
  assert(source_entity_types_parse("ship") == -1);

  /* THE mapping, router → card */
  assert(route_card_bits(RT_IP | RT_ASN, 0) == SC_ET_DOMAIN_IP);
  assert(route_card_bits(RT_TAX_ID, 0) == SC_ET_COMPANY);
  assert(route_card_bits(RT_COORDINATES, 0) == SC_ET_PLACE);
  assert(route_card_bits(RT_FLIGHT, 0) == SC_ET_AIRCRAFT);
  assert(route_card_bits(0, 1) == SC_ET_TEXT);
  assert(route_card_bits(RT_CVE | RT_HASH | RT_USERNAME | RT_PACKAGE, 0) == 0);
  /* declared accepts: the router's words, the card's old ones as aliases */
  unsigned dt = 0; int da = 0;
  assert(route_accepts_parse("person,company,text", &dt, &da) == 0 &&
         dt == (RT_PERSON | RT_COMPANY) && da);
  assert(route_accepts_parse("domain_ip,place,aircraft", &dt, &da) == 0 &&
         dt == (RT_DOMAIN | RT_IP | RT_ADDRESS | RT_FLIGHT) && !da);
  assert(route_accepts_parse("tax_id,cve,*", &dt, &da) == 0 &&
         dt == (RT_TAX_ID | RT_CVE) && da);
  assert(route_accepts_parse("ship", &dt, &da) == -1);

  const source_card *c = NULL;
  int n = source_cards_all(&c), pivots = 0, labelled = 0, per[SC_ET_COUNT] = {0};
  for (int i = 0; i < n; i++) {
    if (!c[i].text) continue;
    if (c[i].kind != SC_KIND_PIVOT) { assert(c[i].entity_types == 0); continue; }
    pivots++;
    /* one source of truth: the card is the router's label, mapped */
    int rany = 0;
    unsigned rt = route_pivot_types(c[i].def->id, NULL, &rany);
    if (c[i].entity_types != route_card_bits(rt, rany)) {
      fprintf(stderr, "%s: card %#x is not route_card_bits(%#x, %d)\n",
              c[i].def->id, c[i].entity_types, rt, rany);
      assert(0);
    }
    if (!c[i].entity_types) { assert(!c[i].entity_provenance); continue; }
    labelled++;
    assert(c[i].entity_provenance && *c[i].entity_provenance);
    for (int b = 0; b < SC_ET_COUNT; b++) if (c[i].entity_types & (1u << b)) per[b]++;
    const hp_source *h = hp_spec_get(c[i].def->id);
    /* A hand-written pivot (or a platform family) has no row to read: its
     * label can only come from the hand table or be DECLARED —
     * source_def.accepts or the evidence table core/source_accepts.c — and
     * its provenance must say so. */
    if (!h) {
      assert(strstr(c[i].entity_provenance, "declared:") ||
             strstr(c[i].entity_provenance, "table:"));
      continue;
    }
    if (strstr(c[i].entity_provenance, "table:")) continue;   /* the table decides */
    if (h->want == HP_DOMAIN) assert(c[i].entity_types & SC_ET_DOMAIN_IP);
    if (h->want == HP_EMAIL) assert(c[i].entity_types & SC_ET_EMAIL);
    /* `address=` on a row gated to a wallet shape is the wallet, not a
     * street: seven blockchain rows were indexed as taking a place their
     * own gate refuses (pivot sweep 2026-12-04, finding B) */
    if (h->want == HP_ETH || h->want == HP_BTC) {
      if (c[i].entity_types & SC_ET_PLACE)
        printf("  FAIL %s: a %s-gated row is labelled place (%s)\n", c[i].def->id,
               h->want == HP_ETH ? "eth" : "btc", c[i].entity_provenance);
      assert(!(c[i].entity_types & SC_ET_PLACE));
    }
  }
  printf("  entity types: %d of %d pivots labelled, %d unlabelled (", labelled,
         pivots, pivots - labelled);
  for (int b = 0; b < SC_ET_COUNT; b++)
    printf("%s%s %d", b ? ", " : "", source_entity_type_name(b), per[b]);
  printf("): ok\n");
}

/* count_slot: a full table answers NULL instead of probing forever (it ran
 * inside pthread_once, so a spin there hung every caller), and hash 0 is
 * one key, found again on lookup. */
static void test_count_slot(void) {
  unsigned long long k[4] = {0};
  int c[4] = {0};
  sc_counts t = { k, c, 4 };
  for (unsigned long long h = 10; h < 14; h++) { int *s = count_slot(&t, h); assert(s); (*s)++; }
  assert(count_slot(&t, 99) == NULL);
  assert(*count_slot(&t, 12) == 1);
  unsigned long long k2[4] = {0};
  int c2[4] = {0};
  sc_counts t2 = { k2, c2, 4 };
  (*count_slot(&t2, 0))++;
  (*count_slot(&t2, 0))++;
  assert(*count_slot(&t2, 0) == 2);
  printf("  count_slot: bounded when full, hash 0 is one key: ok\n");
}

int main(void) {
  test_count_slot();
  test_noise();
  test_entity_types();
  test_cards();
  test_aliases();
  assert(source_kind_parse("pivot") == SC_KIND_PIVOT);
  assert(source_kind_parse("scheduled") == SC_KIND_SCHEDULED);
  assert(source_kind_parse("nope") == -1);
  printf("test_source_card: ok\n");
  return 0;
}
