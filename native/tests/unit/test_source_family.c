/* tests/unit/test_source_family.c — platform families (core/source_family.c)
 * and the two vocabularies the catalogue clean-up added beside them.
 *
 * WHAT IS BEING PROTECTED.
 *   1. Every family is registered as an ENTITY PIVOT under its own id, with a
 *      canonical category and an `accepts` list the card parser understands —
 *      a family the dispatcher refuses, or one the router cannot label, is a
 *      platform that silently left the menu.
 *   2. Every family still HAS members. Membership is derived from URL
 *      templates, so a pattern that stops matching (a batch re-pointed its
 *      rows, a typo in the table) empties a family without any error; the
 *      floor below makes that a failing test instead.
 *   3. Membership is a partition: no source is a member of two families, no
 *      family is a member of anything, and every member is an hpengine pivot
 *      (only those can be fanned out to by id).
 *   4. The card carries what the family declares (`declared:` provenance).
 *   5. Category synonyms never shadow a canonical word and always resolve to
 *      one of the 31.
 *
 * Includes source_family.c directly, so run.sh links every object EXCEPT
 * obj/core/source_family.o and obj/main.o. */

#include "../../core/source_family.c"
#include "../../core/source_card.h"
#include "../../core/source_category.h"

#include "../../lib/hpengine.h"
#include <assert.h>
#include <stdlib.h>

/* Members each family had when written (2026-12-06, `--list-pivots`) — a
 * floor, not an equality: batches add tenants. Halving is the alarm. */
static const struct { const char *id; int floor; } FLOORS[] = {
  { "WEKO3_REPOSITORIES", 79 }, { "DSPACE_REPOSITORIES", 11 },
  { "CKAN_PORTALS", 23 }, { "FDSN_STATION_AVAILABILITY", 6 },
  { "EIDA_WFCATALOG", 6 }, { "MASTODON_TAG_TIMELINES", 3 },
  { "WIKIMEDIA_JA_SEARCH", 3 }, { "AT_RIS_SEARCH", 9 },
  { "RIPEDB_ROUTES_BY_ORIGIN", 2 }, { "RIPEDB_AUTNUM_GRS", 2 },
  { "GBIZINFO_BY_NAME", 3 }, { "KR_LAW_SEARCH", 2 },
  /* fused twins: every named member must still be registered */
  { "RIPESTAT_WHOIS_LOOKUP", 2 }, { "RIPESTAT_ABUSE_CONTACT_LOOKUP", 2 },
  { "RIPESTAT_PREFIX_OVERVIEW_LOOKUP", 2 },
  { "RIPESTAT_ADDRESS_HIERARCHY_LOOKUP", 2 },
  { "RIPESTAT_REVERSE_DNS_LOOKUP", 2 }, { "DK_CVR_LOOKUP", 3 },
  /* batch 95 (2026-12-22): about half of the members each had once the
   * batch's emit audit settled (see the family table's comments) */
  { "WORDPRESS_SITE_SEARCH", 120 }, { "MEDIAWIKI_USER_CONTRIBS", 100 },
  { "MASTODON_ACCOUNTS", 80 }, { "MASTODON_USER_FEEDS", 75 },
  { "PIXELFED_USER_FEEDS", 4 }, { "MISSKEY_USER_SEARCH", 60 },
  { "MISSKEY_NOTE_SEARCH", 20 }, { "DISCOURSE_FORUM_SEARCH", 35 },
  { "DISCOURSE_USER_PROFILES", 30 }, { "GITLAB_INSTANCE_USERS", 33 },
  { "GITEA_FORGE_USERS", 15 }, { "PEERTUBE_VIDEO_SEARCH", 25 },
  { "LEMMY_POST_SEARCH", 20 }, { "LEMMY_USERS", 20 },
  { "PIEFED_POST_SEARCH", 13 }, { "PIEFED_USERS", 14 },
  { "DATAVERSE_REPOSITORIES", 45 }, { "INDICO_EVENT_SEARCH", 23 },
  { "INVENIO_RDM_REPOSITORIES", 6 }, { "DATAONE_METACAT_SEARCH", 5 },
  { "BLACKLIGHT_CATALOGUES", 4 }, { "NODEBB_FORUM_SEARCH", 5 },
  { "BLOCKSCOUT_EXPLORERS", 74 }, { "ZUERCHER_JAIL_ROSTERS", 24 },
  { "VOICES_ASSEMBLY_MINUTES", 23 }, { "DISCUSSNET_ASSEMBLY_MINUTES", 270 },
  { "DISCUSSVISION_ASSEMBLY_VIDEO", 98 }, { "IBI511_CAMERA_SEARCH", 4 },
  { "GOVUK_SEARCH_BY_PUBLISHER", 290 }, { "RDAP_DOMAIN_BY_TLD", 160 },
  { "IL_BUDGETKEY_RECORDS", 15 }, { "IL_OPEN_KNESSET_PEOPLE", 2 },
  /* hosted (2026-12-23): both named members, Bluesky and Mastodon account
   * search, must still be registered entity pivots */
  { "SOCIAL_USERNAME", 2 },
};

/* The owner's fusion of 2026-12-23: the two account searches are hidden from
 * the menu as SOCIAL_USERNAME's members and still runnable by id. */
static void test_hosted_social(void) {
  const source_family *f = source_family_get("SOCIAL_USERNAME");
  assert(f && f->hosted);
  assert(source_family_of("BLUESKY_ACTOR_SEARCH") == f);
  assert(source_family_of("MASTODON_ACCOUNT_SEARCH") == f);
  assert(registry_get("BLUESKY_ACTOR_SEARCH")->run);
  assert(registry_get("MASTODON_ACCOUNT_SEARCH")->run);
  /* the host is the hand-written collector, not a family row */
  const source_def *d = registry_get("SOCIAL_USERNAME");
  assert(d && d->collector && !strcmp(d->collector, "osint_social"));
}

static void test_registered(void) {
  for (int i = 0; i < source_family_count(); i++) {
    const source_family *f = source_family_at(i);
    const source_def *d = registry_get(f->id);
    if (!d) { fprintf(stderr, "family %s is not registered\n", f->id); assert(0); }
    assert(registry_is_entity_pivot(d));
    assert(source_category_is_canonical(d->category));
    assert(f->accepts && source_entity_types_parse(f->accepts) > 0);
    assert(source_family_get(f->id) == f);
    assert(source_family_of(f->id) == NULL);          /* not its own member */
    const source_card *c = source_card_get(f->id);
    assert(c && c->entity_types);
    if (f->hosted) {
      /* registered by its own hand-written collector, which keeps its own
       * label; platform_families.c must not register a second row */
      assert(f->member_ids);
      assert(!d->engine || strcmp(d->engine, "family") != 0);
      continue;
    }
    assert(c->entity_provenance && strstr(c->entity_provenance, "declared:"));
  }
  assert((int)(sizeof FLOORS / sizeof *FLOORS) == source_family_count());
}

static void test_members(void) {
  for (size_t k = 0; k < sizeof FLOORS / sizeof *FLOORS; k++) {
    const source_family *f = source_family_get(FLOORS[k].id);
    assert(f);
    const char *const *ids = NULL;
    int n = source_family_members(f, &ids);
    if (n < FLOORS[k].floor) {
      fprintf(stderr, "family %s has %d members, floor %d — did its pattern "
                      "stop matching?\n", f->id, n, FLOORS[k].floor);
      assert(0);
    }
    for (int i = 0; i < n; i++) {
      const source_def *d = registry_get(ids[i]);
      assert(d && d->run);
      assert(registry_is_entity_pivot(d));
      assert(source_family_of(ids[i]) == f);           /* one family each */
      assert(!source_family_get(ids[i]));               /* not a family */
      if (f->hosted) continue;          /* named; may be hand-written */
      assert(d->engine && !strcmp(d->engine, "hpengine"));
      const hp_source *h = hp_spec_get(ids[i]);
      assert(h);
      if (!f->member_ids) assert(source_family_url_matches(f, h->url));
    }
  }
}

static void test_patterns(void) {
  const source_family *w = source_family_get("WEKO3_REPOSITORIES");
  assert(source_family_url_matches(w,
         "https://konan-u.repo.nii.ac.jp/api/records/?q={q}&size=100"));
  assert(!source_family_url_matches(w,
         "https://konan-u.repo.nii.ac.jp/oai?verb=ListRecords"));
  /* `?` is literal in the pattern, not "any character". */
  assert(!source_family_url_matches(w,
         "https://x.example/api/records/Xq={q}"));
  const source_family *c = source_family_get("CKAN_PORTALS");
  assert(source_family_url_matches(c,
         "https://www.data.gv.at/katalog/api/3/action/package_search?q={q}&rows=100"));
  assert(!source_family_url_matches(c,
         "https://data.gov.ua/api/3/action/package_show?id={q}"));
}

static void test_vocabularies(void) {
  assert(source_entity_types_parse("text") == SC_ET_TEXT);
  assert(source_entity_types_parse("person,text") == (SC_ET_PERSON | SC_ET_TEXT));
  assert(source_entity_types_parse("nonsense") < 0);
  assert(!strcmp(source_entity_type_name(9), "text"));
  for (int i = 0; i < source_category_synonym_count(); i++) {
    const char *canon = NULL;
    const char *w = source_category_synonym_at(i, &canon);
    assert(w && canon);
    if (source_category_is_canonical(w)) {
      fprintf(stderr, "synonym '%s' is itself canonical\n", w); assert(0);
    }
    if (!source_category_is_canonical(canon)) {
      fprintf(stderr, "synonym '%s' maps to non-canonical '%s'\n", w, canon);
      assert(0);
    }
    for (int j = 0; j < i; j++)
      assert(strcmp(source_category_synonym_at(j, NULL), w) != 0);
  }
  assert(!strcmp(source_category_synonym("open-data"), "government"));
  assert(source_category_synonym("government") == NULL);
  assert(source_category_synonym("research") == NULL);  /* deliberately absent */
}

/* SF_SELECT_SUFFIX (batch 95's RDAP servers): a domain reaches only the member
 * that serves its TLD, never all of them; a TLD no member serves reaches none;
 * and the suffix test itself reduces the entity to its host first. */
static void test_suffix_select(void) {
  assert(hp_entity_has_suffix("nic.kg", ".kg"));
  assert(hp_entity_has_suffix("https://Sub.Example.KG/path?x=1", ".kg"));
  assert(hp_entity_has_suffix("example.kg.", ".kg"));
  assert(hp_entity_has_suffix("kg", ".kg"));
  assert(hp_entity_has_suffix("admin@example.kg", ".kg"));
  assert(!hp_entity_has_suffix("examplekg", ".kg"));
  assert(!hp_entity_has_suffix("example.kg.com", ".kg"));
  assert(!hp_entity_has_suffix("example.com", ".kg"));
  assert(hp_entity_has_suffix("anything", NULL));

  const source_family *f = source_family_get("RDAP_DOMAIN_BY_TLD");
  assert(f && f->select == SF_SELECT_SUFFIX);
  const char *const *ids = NULL;
  int n = source_family_members(f, &ids);
  assert(n > 1);
  const char **out = malloc((size_t)n * sizeof *out);
  assert(out);
  /* every member declares a suffix, and the members' own suffix selects it
   * and it alone */
  int checked = 0;
  for (int i = 0; i < n; i++) {
    const hp_source *h = hp_spec_get(ids[i]);
    assert(h && h->entity_suffix && h->entity_suffix[0] == '.');
    char dom[160];
    snprintf(dom, sizeof dom, "nic%s", h->entity_suffix);
    int k = source_family_select(f, dom, out, n);
    if (k != 1 || strcmp(out[0], ids[i]) != 0) {
      fprintf(stderr, "%s: %d member(s) selected for %s\n", ids[i], k, dom);
      assert(0);
    }
    checked++;
  }
  assert(checked == n);
  assert(source_family_select(f, "example.no-such-tld-zz", out, n) == 0);
  /* an ALL family selects every member */
  const source_family *w = source_family_get("WORDPRESS_SITE_SEARCH");
  const char *const *wi = NULL;
  int wn = source_family_members(w, &wi);
  const char **wo = malloc((size_t)(wn ? wn : 1) * sizeof *wo);
  assert(wo && source_family_select(w, "anything", wo, wn) == wn);
  free(wo);
  free(out);
}

int main(void) {
  test_registered();
  test_members();
  test_patterns();
  test_vocabularies();
  test_suffix_select();
  test_hosted_social();
  printf("test_source_family: OK\n");
  return 0;
}
