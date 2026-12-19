/* tests/unit/test_derive_pivot.c — lib/derive_pivot.c, the rule that turns a
 * scheduled row's URL into an entity search (a DERIVED PIVOT).
 *
 * WHAT IS BEING PROTECTED.
 *   1. Each enabled family writes its platform's search parameter and drops
 *      the paging cursor (a search starts at its first page), keeping every
 *      other parameter byte for byte — re-encoding them is how a validated
 *      URL becomes an unvalidated one.
 *   2. A key the URL spells percent-encoded (%24offset) is the same key.
 *   3. A family measured as NOT honouring its filter (blogger, frozen-query)
 *      still yields its template, so the audit can measure it, and is never
 *      `enabled`.
 *   4. A POST row is never derived; an ODS row that already filters with
 *      `where` is not overwritten.
 *   5. An envelope change carries its overrides (package_list → package_search,
 *      list=backlinks → list=search). */

#include "../../lib/derive_pivot.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static char out[4096];
static derive_info di;

static const char *D(const char *url, int post) {
  derive_pivot_url(url, post, out, sizeof out, &di);
  return out;
}

int main(void) {
  assert(!strcmp(D("https://d.example/resource/az4n-8mr2.json?$limit=100&$order=:id&$offset=200", 0),
                 "https://d.example/resource/az4n-8mr2.json?$limit=100&$order=:id&$q={q}"));
  assert(!strcmp(di.family, "socrata-resource") && di.enabled);
  assert(!strcmp(D("https://d.example/resource/abcd-1234.json?%24limit=100&%24offset=0", 0),
                 "https://d.example/resource/abcd-1234.json?%24limit=100&%24q={q}"));
  printf("  socrata: $q set, $offset dropped in either spelling: ok\n");

  assert(!strcmp(D("https://p.example/api/3/action/datastore_search?resource_id=R&limit=100&offset=300&sort=_id%20asc", 0),
                 "https://p.example/api/3/action/datastore_search?resource_id=R&limit=100&sort=_id%20asc&q={q}"));
  assert(di.enabled);
  D("https://p.example/api/3/action/datastore_search_sql?sql=x", 0);
  assert(!di.family || strcmp(di.family, "ckan-datastore"));
  printf("  ckan datastore: q set, sql endpoint excluded: ok\n");

  assert(!strcmp(D("https://p.example/api/3/action/current_package_list_with_resources?limit=100", 0),
                 "https://p.example/api/3/action/package_search?q={q}&rows=100"));
  assert(!strcmp(di.array_path, "result.results") && !strcmp(di.id_keys, "id"));
  /* its own paging: start advanced by the rows it asks for */
  assert(di.page_param && !strcmp(di.page_param, "start") && di.page_size == 100);
  printf("  ckan package list re-pointed with its envelope and paging: ok\n");

  assert(!strcmp(D("https://o.example/api/explore/v2.1/catalog/datasets/x/records?limit=100&offset=0", 0),
                 "https://o.example/api/explore/v2.1/catalog/datasets/x/records?limit=100&where=%22{q}%22"));
  assert(D("https://o.example/api/explore/v2.1/catalog/datasets/x/records?where=year%3D2024", 0)[0] == 0);
  printf("  ods: where set, an existing where kept: ok\n");

  assert(!strcmp(D("https://w.example/wp-json/wp/v2/posts?per_page=50&page=3", 0),
                 "https://w.example/wp-json/wp/v2/posts?per_page=50&search={q}"));
  assert(!strcmp(D("https://w.example/blog/feed/atom/", 0),
                 "https://w.example/blog/?s={q}&feed=rss2"));
  assert(!strcmp(di.family, "wp-feed") && di.enabled);
  assert(!strcmp(D("https://w.example/feed", 0), "https://w.example/?s={q}&feed=rss2"));
  printf("  wordpress REST and feed (subdirectory kept): ok\n");

  assert(!strcmp(D("https://www.wikidata.org/w/api.php?action=query&list=backlinks&bltitle=Q1&format=json", 0),
                 "https://www.wikidata.org/w/api.php?action=query&list=search&srsearch={q}&format=json&srlimit=500"));
  assert(!strcmp(di.array_path, "query.search"));
  assert(di.page_param && !strcmp(di.page_param, "sroffset") && di.page_size == 500);
  printf("  mediawiki re-pointed to list=search, sroffset paging: ok\n");
  D("https://w.example/wp-json/wp/v2/posts?per_page=50", 0);
  assert(!di.page_param && !di.page_size);   /* same endpoint: the row's paging */

  D("https://b.example/feeds/posts/default?alt=rss", 0);
  assert(!strcmp(di.family, "blogger") && !di.enabled && out[0]);
  D("https://s.example/api?search=tokyo&rows=10", 0);
  assert(!strcmp(di.family, "frozen-query") && !di.enabled &&
         !strcmp(out, "https://s.example/api?rows=10&search={q}"));
  printf("  unmeasured families: template, never enabled: ok\n");

  assert(D("https://w.example/wp-json/wp/v2/posts", 1)[0] == 0 && !di.enabled);
  assert(D("ftp://x", 0)[0] == 0 && !di.family);
  D("https://a.example/arcgis/rest/services/X/FeatureServer/0/query?where=1%3D1", 0);
  assert(!strcmp(di.family, "arcgis-query") && !out[0]);
  printf("  POST, non-http and field-less platforms refused: ok\n");

  printf("test_derive_pivot: all passed\n");
  return 0;
}
