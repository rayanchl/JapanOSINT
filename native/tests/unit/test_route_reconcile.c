/* tests/unit/test_route_reconcile.c — the deterministic checks between the
 * analysis model and dispatch (core/pipeline.c: reconcile_entities,
 * chain_entity_grounded, menu_typed_candidates).
 *
 * WHAT IS BEING PROTECTED. The model's JSON used to go straight to add_task:
 * whatever it called an entity was dispatched, on whatever pivot it named.
 * Each case below is a real shape of that failure, fed as the model's own
 * output, and each asserts two things — what is dispatched afterwards, and
 * that the run RECORD says what was changed (a silent correction is a second
 * defect: the user would see pivots the model never chose, or miss ones it
 * did, with nothing to explain it).
 *
 *   1. an entity that is not in the query is dropped, and said
 *   2. the same value twice is one entity with both sets of pivots
 *   3. a query that is one shaped entity is that entity
 *   4. an authoritative shape sets the type; domain/url only swap
 *   5. a labelled pivot is refused for a shaped type it does not take, an
 *      entity left with nothing gets its type's primary pivots
 *   6. names and free words are left entirely to the model
 *   7. a follow-up round's entity must come from what the round was shown
 *
 * No LLM and no embedding server: every function under test is pure given
 * the registry. Includes pipeline.c to reach its statics. */

#include "../../core/pipeline.c"

#include "../../core/source_card.h"
#include <assert.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char g_notes[8192];
static int g_nnotes;
static void note_cb(const char *code, const char *detail, void *user) {
  (void)user;
  size_t l = strlen(g_notes);
  snprintf(g_notes + l, sizeof g_notes - l, "[%s] %s\n", code, detail);
  g_nnotes++;
}
static int noted(const char *code) {
  char k[96];
  snprintf(k, sizeof k, "[%s]", code);
  return strstr(g_notes, k) != NULL;
}

/* Run the model's `analysis` JSON through reconcile; returns the entities. */
static cJSON *g_analysis;
static cJSON *recon(const char *query, const char *analysis_json) {
  if (g_analysis) cJSON_Delete(g_analysis);
  g_analysis = cJSON_Parse(analysis_json);
  assert(g_analysis && "test JSON parses");
  g_notes[0] = 0; g_nnotes = 0;
  cJSON *ents = cJSON_GetObjectItem(g_analysis, "entities");
  reconcile_entities(query, ents, cJSON_GetObjectItem(g_analysis, "recommended_services"),
                     note_cb, NULL);
  return ents;
}
static const char *ev(cJSON *ents, int i, const char *k) {
  return ent_str(cJSON_GetArrayItem(ents, i), k);
}
static int has_svc(cJSON *ents, int i, const char *svc) {
  cJSON *s;
  cJSON_ArrayForEach(s, cJSON_GetObjectItem(cJSON_GetArrayItem(ents, i), "services"))
    if (cJSON_IsString(s) && !strcmp(s->valuestring, svc)) return 1;
  return 0;
}
static int nsvc(cJSON *ents, int i) {
  return cJSON_GetArraySize(cJSON_GetObjectItem(cJSON_GetArrayItem(ents, i), "services"));
}

static void test_invented_entity_is_dropped(void) {
  /* measured in the sibling project on a 1.5B model: an address copied out
   * of a prompt example, returned as though the user had typed it */
  cJSON *e = recon("find John Smith",
    "{\"entities\":[{\"value\":\"John Smith\",\"type\":\"person\",\"services\":[\"PERSON_SEARCH\"]},"
    "{\"value\":\"user@domain.com\",\"type\":\"email\",\"services\":[\"SOCIAL_EMAIL\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 1 && !strcmp(ev(e, 0, "value"), "John Smith"),
        "the invented entity is gone, the real one stays");
  CHECK(noted("entity_not_in_query") && strstr(g_notes, "user@domain.com") &&
        strstr(g_notes, "dropped as invented"), "and the record names it: %s", g_notes);

  /* controls: tidied formatting and case are the same value */
  e = recon("who called from +1 (415) 555-0132",
    "{\"entities\":[{\"value\":\"+14155550132\",\"type\":\"phone\",\"services\":[\"PHONE_LOOKUP\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 1 && !noted("entity_not_in_query"),
        "a tidied phone number is not invented");
  e = recon("Who owns EXAMPLE.org",
    "{\"entities\":[{\"value\":\"example.org\",\"type\":\"domain\",\"services\":[\"DOMAIN_WHOIS\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 1 && g_nnotes == 0, "case differs, nothing to say");

  /* everything invented: nothing is left, and the pipeline's own
   * no_entities_extracted fallback takes over from an empty list */
  e = recon("who runs Toyota",
    "{\"entities\":[{\"value\":\"Akio Toyoda\",\"type\":\"person\",\"services\":[\"PERSON_SEARCH\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 0 && noted("entity_not_in_query"), "recalled, not read");
  printf("  ok: an entity that is not in the query is dropped and named; "
         "tidied formatting is not\n");
}

static void test_duplicates_fold(void) {
  cJSON *e = recon("check github.com and GitHub.com",
    "{\"entities\":[{\"value\":\"github.com\",\"type\":\"domain\",\"services\":[\"DOMAIN_WHOIS\"]},"
    "{\"value\":\"GitHub.com\",\"type\":\"url\",\"services\":[\"DNS_RECORDS\",\"DOMAIN_WHOIS\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 1, "one entity");
  CHECK(nsvc(e, 0) == 2 && has_svc(e, 0, "DOMAIN_WHOIS") && has_svc(e, 0, "DNS_RECORDS"),
        "with the pivots of both, each once");
  CHECK(noted("entity_duplicate_folded"), "said");
  /* control: two different values stay two */
  e = recon("compare github.com and gitlab.com",
    "{\"entities\":[{\"value\":\"github.com\",\"type\":\"domain\",\"services\":[\"DOMAIN_WHOIS\"]},"
    "{\"value\":\"gitlab.com\",\"type\":\"domain\",\"services\":[\"DOMAIN_WHOIS\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 2 && g_nnotes == 0, "two values, two entities");
  printf("  ok: the same value twice is folded, services unioned\n");
}

static void test_bare_shaped_query_is_one_entity(void) {
  /* the sibling project's measured case: a coordinate pair split in two */
  cJSON *e = recon("48.8566, 2.3522",
    "{\"entities\":[{\"value\":\"48.8566\",\"type\":\"coordinates\",\"services\":[\"REVERSE_GEOCODING\"]},"
    "{\"value\":\"2.3522\",\"type\":\"coordinates\",\"services\":[\"WEATHER_SERVICE\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 1 && !strcmp(ev(e, 0, "value"), "48.8566, 2.3522") &&
        !strcmp(ev(e, 0, "type"), "coordinates"), "folded back to the pair");
  CHECK(has_svc(e, 0, "REVERSE_GEOCODING") && has_svc(e, 0, "WEATHER_SERVICE"),
        "keeping the pivots chosen for the halves");
  CHECK(noted("entities_folded_to_query"), "said");
  /* control: already that entity — untouched, nothing said */
  e = recon(" 8.8.8.8 ",
    "{\"entities\":[{\"value\":\"8.8.8.8\",\"type\":\"ip\",\"services\":[\"IP_GEOLOCATION\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 1 && g_nnotes == 0 && nsvc(e, 0) == 1, "already one");
  /* no entity at all (the model was down, or said nothing): the query is
   * still an ip, and gets the ip pivots by rule instead of one keyword lookup */
  e = recon("8.8.8.8", "{\"entities\":[]}");
  CHECK(cJSON_GetArraySize(e) == 1 && !strcmp(ev(e, 0, "value"), "8.8.8.8") &&
        !strcmp(ev(e, 0, "type"), "ip") && nsvc(e, 0) == RECON_ASSIGN_MAX &&
        has_svc(e, 0, "IP_GEOLOCATION"), "taken from the query's shape");
  CHECK(noted("entity_taken_from_query_shape") && noted("pivots_assigned_by_entity_type"),
        "both said: %s", g_notes);
  e = recon("who is behind this", "{\"entities\":[]}");
  CHECK(cJSON_GetArraySize(e) == 0 && g_nnotes == 0, "no shape, no entity invented");
  /* control: an unshaped query is never folded */
  e = recon("John Smith TechCorp",
    "{\"entities\":[{\"value\":\"John Smith\",\"type\":\"person\",\"services\":[\"PERSON_SEARCH\"]},"
    "{\"value\":\"TechCorp\",\"type\":\"company\",\"services\":[\"COMPANY_SEARCH\"]}]}");
  CHECK(cJSON_GetArraySize(e) == 2 && g_nnotes == 0, "names are the model's to split");
  printf("  ok: a query that is one shaped entity is that entity\n");
}

static void test_shape_sets_type(void) {
  cJSON *e = recon("CVE-2021-44228",
    "{\"entities\":[{\"value\":\"CVE-2021-44228\",\"type\":\"hash\",\"services\":[\"HASH_LOOKUP\"]}]}");
  CHECK(!strcmp(ev(e, 0, "type"), "cve") && noted("entity_type_set_by_shape") &&
        strstr(g_notes, "as hash"), "a CVE typed hash is a cve: %s", g_notes);
  e = recon("look at github.com",
    "{\"entities\":[{\"value\":\"github.com\",\"type\":\"url\",\"services\":[\"URL_ANALYZER\"]}]}");
  CHECK(!strcmp(ev(e, 0, "type"), "domain"), "url -> domain: they swap");
  /* control: a domain shape does NOT override anything else */
  e = recon("accounts of john.smith",
    "{\"entities\":[{\"value\":\"john.smith\",\"type\":\"username\",\"services\":[\"SOCIAL_USERNAME\"]}]}");
  CHECK(!strcmp(ev(e, 0, "type"), "username") && g_nnotes == 0 && nsvc(e, 0) == 1,
        "john.smith is a valid hostname and a perfectly good username");
  /* 4a (2026-12-07, measured with a 1.5B model): a VIN typed ip. The value
   * has no shape, and ip is decided by shape, so it is not an ip: unknown,
   * and the ip-labelled pivots are not called; a free-text one stays. */
  e = recon("1HGCM82633A004352",
    "{\"entities\":[{\"value\":\"1HGCM82633A004352\",\"type\":\"ip\",\"services\":"
    "[\"IP_GEOLOCATION\",\"REVERSE_DNS\",\"ASN_LOOKUP\",\"NEWS_ARCHIVE\"]}]}");
  CHECK(!strcmp(ev(e, 0, "type"), "unknown") && noted("entity_type_contradicted_by_shape") &&
        nsvc(e, 0) == 1 && strstr(g_notes, "IP_GEOLOCATION"),
        "a VIN typed ip is not an ip: %s", g_notes);
  /* control: a shapeless type the model may judge is left alone */
  e = recon("Toyota Motor",
    "{\"entities\":[{\"value\":\"Toyota Motor\",\"type\":\"company\",\"services\":[\"GBIZINFO\"]}]}");
  CHECK(!strcmp(ev(e, 0, "type"), "company") && g_nnotes == 0 && nsvc(e, 0) == 1,
        "company has no shape to contradict it");
  /* control: a hash shape is not authoritative either */
  e = recon("user d41d8cd98f00b204e9800998ecf8427e",
    "{\"entities\":[{\"value\":\"d41d8cd98f00b204e9800998ecf8427e\",\"type\":\"api_key\",\"services\":[\"PASTE_SITE_SEARCH\"]}]}");
  CHECK(!strcmp(ev(e, 0, "type"), "api_key") && g_nnotes == 0, "32 hex is not only a hash");
  printf("  ok: an authoritative shape sets the type; domain/url only swap\n");
}

static void test_pivot_gate(void) {
  /* an IP sent to a WHOIS and a people search, beside one right pivot */
  cJSON *e = recon("check 8.8.8.8",
    "{\"entities\":[{\"value\":\"8.8.8.8\",\"type\":\"ip\",\"services\":"
    "[\"DOMAIN_WHOIS\",\"IP_GEOLOCATION\",\"PERSON_SEARCH\",\"JP_CORPUS_LOOKUP\"]}]}");
  CHECK(nsvc(e, 0) == 2 && has_svc(e, 0, "IP_GEOLOCATION") && has_svc(e, 0, "JP_CORPUS_LOOKUP"),
        "the two that take an ip stay");
  CHECK(noted("pivot_refused_for_entity_type") && strstr(g_notes, "DOMAIN_WHOIS") &&
        strstr(g_notes, "PERSON_SEARCH") && strstr(g_notes, "NOT sent to 2 pivots") &&
        strstr(g_notes, "it takes domain"), "each refusal named with its reason: %s", g_notes);
  CHECK(!noted("pivots_assigned_by_entity_type"), "something was left, nothing is added");

  /* every pivot refused: the entity gets its type's primary pivots */
  e = recon("CVE-2021-44228",
    "{\"entities\":[{\"value\":\"CVE-2021-44228\",\"type\":\"hash\",\"services\":[\"HASH_LOOKUP\"]}]}");
  CHECK(!has_svc(e, 0, "HASH_LOOKUP") && nsvc(e, 0) >= 1 && nsvc(e, 0) <= RECON_ASSIGN_MAX &&
        has_svc(e, 0, "cve-program-record-api"), "given the cve pivots");
  CHECK(noted("pivots_assigned_by_entity_type") && strstr(g_notes, "chosen by rule"),
        "and the record says a rule chose them, not the model");

  /* an entity with no services of its own uses recommended_services, and the
   * same gate covers that copy */
  e = recon("8.8.8.8",
    "{\"entities\":[{\"value\":\"8.8.8.8\",\"type\":\"ip\"}],"
    "\"recommended_services\":[\"IP_REPUTATION\",\"DOMAIN_WHOIS\"]}");
  CHECK(nsvc(e, 0) == 1 && has_svc(e, 0, "IP_REPUTATION"), "recommended, gated");

  /* controls */
  const source_card *c = NULL;
  int nc = source_cards_all(&c);
  const char *unl = NULL;
  for (int i = 0; i < nc && !unl; i++) {
    int any = 0;
    if (c[i].kind == SC_KIND_PIVOT && !route_pivot_types(c[i].def->id, NULL, &any) && !any)
      unl = c[i].def->id;
  }
  assert(unl);
  char js[512];
  snprintf(js, sizeof js, "{\"entities\":[{\"value\":\"8.8.8.8\",\"type\":\"ip\","
           "\"services\":[\"%s\",\"NOT_A_REGISTERED_PIVOT\"]}]}", unl);
  e = recon("8.8.8.8", js);
  CHECK(nsvc(e, 0) == 2 && g_nnotes == 0,
        "an unlabelled pivot (%s) and an unknown name are not this gate's to judge", unl);
  e = recon("is 8.8.8.8 sanctioned",
    "{\"entities\":[{\"value\":\"8.8.8.8\",\"type\":\"ip\",\"services\":[\"SANCTIONS_CHECK\"]}]}");
  CHECK(nsvc(e, 0) == 1 && g_nnotes == 0, "a free-text pivot takes anything");
  printf("  ok: a labelled pivot is refused for a type it does not take, with "
         "the reason; an emptied entity gets its type's pivots\n");
}

static void test_names_are_left_alone(void) {
  const char *js =
    "{\"entities\":[{\"value\":\"John Smith\",\"type\":\"company\",\"services\":"
    "[\"IP_GEOLOCATION\",\"DOMAIN_WHOIS\",\"PERSON_SEARCH\"]},"
    "{\"value\":\"TechCorp\",\"type\":\"person\",\"services\":[\"HASH_LOOKUP\"]}]}";
  cJSON *e = recon("John Smith at TechCorp", js);
  CHECK(cJSON_GetArraySize(e) == 2 && nsvc(e, 0) == 3 && nsvc(e, 1) == 1 &&
        !strcmp(ev(e, 0, "type"), "company") && !strcmp(ev(e, 1, "type"), "person") &&
        g_nnotes == 0,
        "no shape: type and pivots are the model's, however odd — there is no "
        "test for \"is this a person\"");
  printf("  ok: names and free words are left entirely to the model\n");
}

static void test_phase2_grounding(void) {
  const char *shown =
    "{\"services\":[{\"name\":\"DOMAIN_WHOIS\",\"entity\":\"example.org\",\"data\":"
    "{\"records\":[{\"registrant_email\":\"Admin@Example-Registrar.NET\","
    "\"nameserver\":\"NS1.EXAMPLE-DNS.COM.\",\"phone\":\"+1 (415) 555-0132\","
    "\"homepage\":\"https://www.example-registrar.net/about\"}]}}]}";
  const char *q = "who owns example.org";
  CHECK(chain_entity_grounded("admin@example-registrar.net", shown, q), "in the results (case)");
  CHECK(chain_entity_grounded("ns1.example-dns.com", shown, q), "a trailing dot dropped");
  CHECK(chain_entity_grounded("+14155550132", shown, q), "a phone tidied");
  CHECK(chain_entity_grounded("example-registrar.net", shown, q), "the host out of a URL");
  CHECK(chain_entity_grounded("example.org", shown, q), "the query's own entity, re-pivoted");
  CHECK(chain_entity_grounded("Example.ORG", "{}", q), "grounded by the query alone");
  /* the old behaviour dispatched all of these */
  CHECK(!chain_entity_grounded("john.doe@gmail.com", shown, q), "an invented address");
  CHECK(!chain_entity_grounded("93.184.216.34", shown, q), "an ip the results never gave");
  CHECK(!chain_entity_grounded("Example Registrar Inc", shown, q), "a composed name");
  CHECK(!chain_entity_grounded("", shown, q) && !chain_entity_grounded(NULL, shown, q), "empty");
  printf("  ok: a chained entity must occur in what the round was shown (or "
         "the query); tidied formatting still matches\n");
}

static void test_typed_candidates(void) {
  route_query rq;
  const char **ids = NULL; int np = 0;
  route_query_types("John Smith", &rq);
  int n = menu_typed_candidates(&rq, &ids, &np);
  CHECK(n > 10 && np >= 3, "name candidates: %d (%d primary)", n, np);
  /* one per type in turn: the first three are a person, a company and an
   * account pivot — not three people-search engines */
  CHECK(n >= 3 && !strcmp(ids[0], "PERSON_SEARCH") && !strcmp(ids[1], "COMPANY_SEARCH") &&
        !strcmp(ids[2], "SOCIAL_USERNAME"), "round-robin: %s %s %s",
        n > 0 ? ids[0] : "-", n > 1 ? ids[1] : "-", n > 2 ? ids[2] : "-");
  for (int i = 0; i < n; i++)
    for (int j = i + 1; j < n; j++) CHECK(strcmp(ids[i], ids[j]), "%s twice", ids[i]);
  free((void *)ids);
  route_query_types("weather in Osaka", &rq);
  CHECK(menu_typed_candidates(&rq, &ids, &np) == 0 && !ids, "no type, no candidates");

  /* the menu function with no embedding server: registry order, untyped,
   * ids == what was listed */
  unsetenv("JO_EMBED_URL");
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);
  osint_catalogue_note cat; osint_menu_info mi;
  char **mids = NULL; int mn = 0;
  char *menu = osint_phase1_menu(&db, "8.8.8.8", 4096, &cat, &mids, &mn, &mi);
  CHECK(menu && !mi.semantic && mi.typed == 0 && mn == cat.shown && mn > 0,
        "fallback menu: %d ids, %d shown", mn, cat.shown);
  CHECK(!strcmp(mi.types, "ip") && mi.bare && !mi.guessed,
        "what the query showed is still reported");
  for (int i = 0; i < mn; i++) CHECK(strstr(menu, mids[i]) != NULL, "%s listed", mids[i]);
  service_vec_free_ids(mids, mn);
  free(menu);
  db_close(&db);
  printf("  ok: typed candidates one per type in turn; the registry-order "
         "menu returns the ids it listed\n");
}

int main(void) {
  printf("test_route_reconcile\n");
  if (getenv("JO_TEST_REGISTRY_STRIDE")) {
    /* every case names pivots by id; a sampled registry does not have them */
    printf("test_route_reconcile: sampled registry, skipped\n");
    return 0;
  }
  test_invented_entity_is_dropped();
  test_duplicates_fold();
  test_bare_shaped_query_is_one_entity();
  test_shape_sets_type();
  test_pivot_gate();
  test_names_are_left_alone();
  test_phase2_grounding();
  test_typed_candidates();
  if (g_analysis) cJSON_Delete(g_analysis);
  if (fails) { printf("test_route_reconcile: %d FAILED\n", fails); return 1; }
  printf("test_route_reconcile: ok\n");
  return 0;
}
