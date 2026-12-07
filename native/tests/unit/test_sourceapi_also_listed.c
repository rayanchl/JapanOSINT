/* tests/unit/test_sourceapi_also_listed.c -- the SECONDARY listings (core/also_listed.def) in the source pages API.
 *
 * A source has exactly one collector (its home); an open-data row whose publisher's labels name another subject is
 * ALSO listed under that subject's collector, with the label that says why. Pinned, each expected value computed
 * here from the registry and the def table, independently of core/sourceapi.c:
 *   - the home collector never appears in the def (no listing's key is its source's own collector), every listed id
 *     is a registered source;
 *   - /api/collectors and /api/collectors/:key: the OWN totals are the registry's own count (unchanged by listings),
 *     `also_listed.sources` is the DISTINCT listed sources, reported beside them; the sum of own sources over all
 *     collectors is still the registry size;
 *   - /api/sources/search?collector=K: without include_also the page is the own rows only; include_also=1 adds the
 *     also rows, each with also_listed:{collector,basis}, and meta.include_also says how many; include_also=2 is the
 *     also rows alone; an own row carries no also_listed; include_also without a collector filter is ignored;
 *   - /api/sources/:id/detail: also_listed_under names the collector, its label and the basis, never the home. */
#include "../../core/sourceapi.h"
#include "../../core/also_listed.h"
#include "../../core/db.h"
#include "../../source.h"
#include "../../third_party/cJSON.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const cJSON *get(const cJSON *o, const char *path) {
  char buf[256]; snprintf(buf, sizeof buf, "%s", path);
  const cJSON *cur = o;
  for (char *tok = strtok(buf, "."); tok && cur; tok = strtok(NULL, "."))
    cur = cJSON_GetObjectItem(cur, tok);
  return cur;
}
static double num(const cJSON *o, const char *path) {
  const cJSON *v = get(o, path);
  assert(v && cJSON_IsNumber(v));
  return v->valuedouble;
}
static const source_def *reg_of(const char *id) {
  const source_def **a = registry_all();
  for (int i = 0; i < registry_count(); i++) if (!strcmp(a[i]->id, id)) return a[i];
  return NULL;
}
static long own_count(const char *key) {
  const source_def **a = registry_all();
  long n = 0;
  for (int i = 0; i < registry_count(); i++) if (a[i]->collector && !strcmp(a[i]->collector, key)) n++;
  return n;
}
/* distinct source ids listed under `key` (the def is sorted by id, key) */
static long also_count(const char *key) {
  long n = 0;
  for (int i = 0; i < also_listed_count(); i++) {
    const also_listing *l = also_listed_at(i), *p = i ? also_listed_at(i - 1) : NULL;
    if (strcmp(l->key, key)) continue;
    if (p && !strcmp(p->id, l->id) && !strcmp(p->key, l->key)) continue;
    n++;
  }
  return n;
}
static cJSON *parse(char *j) { cJSON *o = cJSON_Parse(j); free(j); assert(o); return o; }
static cJSON *search(db_handle *db, const char *coll, int inc, const char *q) {
  sourceapi_query qq = { .collector = coll, .include_also = inc, .q = q, .limit = 500, .sort = "id" };
  return parse(sourceapi_search(db, &qq));
}
static const cJSON *row(const cJSON *o, const char *id) {
  const cJSON *r;
  cJSON_ArrayForEach(r, get(o, "data")) {
    const cJSON *i = cJSON_GetObjectItem(r, "id");
    if (i && !strcmp(i->valuestring, id)) return r;
  }
  return NULL;
}
static const cJSON *coll_row(const cJSON *o, const char *key) {
  const cJSON *r;
  cJSON_ArrayForEach(r, get(o, "data")) {
    const cJSON *k = cJSON_GetObjectItem(r, "key");
    if (k && !strcmp(k->valuestring, key)) return r;
  }
  return NULL;
}

int main(void) {
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  assert(also_listed_count() > 0);

  /* 1. the def against the registry: ids registered, the home never listed */
  const also_listing *pick = NULL;
  for (int i = 0; i < also_listed_count(); i++) {
    const also_listing *l = also_listed_at(i);
    const source_def *d = reg_of(l->id);
    assert(d && "every listed id is a registered source");
    assert(!(d->collector && !strcmp(d->collector, l->key)) && "the home collector is never an also-listing");
    assert(l->basis && strncmp(l->basis, "publisher ", 10) == 0 && "every listing says why");
    if (!pick && own_count(l->key) > 0) pick = l;
  }
  assert(pick);
  const char *K = pick->key;
  const char *id = pick->id;
  const source_def *home = reg_of(id);
  long own = own_count(K), also = also_count(K);
  /* the basis of `id` under K, as the API joins it */
  char expect[1024] = "";
  for (int i = 0; i < also_listed_count(); i++) {
    const also_listing *l = also_listed_at(i);
    if (strcmp(l->id, id) || strcmp(l->key, K)) continue;
    if (expect[0]) strcat(expect, "; ");
    strcat(expect, l->basis);
  }
  printf("collector %s: own %ld, also %ld; row %s (home %s): %s\n", K, own, also, id, home->collector, expect);

  /* 2. /api/collectors: own totals unchanged, also reported beside them */
  cJSON *cs = parse(sourceapi_collectors(&db));
  const cJSON *cr = coll_row(cs, K);
  assert(cr);
  assert((long)num(cr, "sources") == own && "own total is the registry's own count");
  assert((long)num(cr, "also_listed.sources") == also && "also-listed counted separately");
  assert((long)num(cs, "meta.sources") == registry_count() && "the listings add no source to the total");
  const cJSON *hr = coll_row(cs, home->collector);
  assert(hr && (long)num(hr, "sources") == own_count(home->collector));
  cJSON_Delete(cs);

  /* 3. /api/collectors/:key: the header says the same */
  {
    sourceapi_query q = { .limit = 5 };
    cJSON *c1 = parse(sourceapi_collector(&db, K, &q));
    assert((long)num(c1, "collector.sources") == own);
    assert((long)num(c1, "collector.also_listed.sources") == also);
    assert((long)num(c1, "sources.page.total") == own && "the collector's own list is unchanged by the listings");
    cJSON_Delete(c1);
  }

  /* 4. search: own only, own + also, also only */
  cJSON *s0 = search(&db, K, 0, NULL);
  assert((long)num(s0, "page.total") == own);
  assert(!get(s0, "meta.include_also") && !row(s0, id) && "an also row is not on the own page");
  cJSON_Delete(s0);

  cJSON *s1 = search(&db, K, 1, NULL);
  assert((long)num(s1, "page.total") == own + also);
  assert((long)num(s1, "meta.include_also.also_listed") == also && (long)num(s1, "meta.include_also.own") == own);
  const cJSON *r1 = row(s1, id);
  if (own + also <= 500) {
    assert(r1 && "the also row is on the page");
    assert(!strcmp(get(r1, "also_listed.collector")->valuestring, K));
    assert(!strcmp(get(r1, "also_listed.basis")->valuestring, expect) && "the row carries WHY it is here");
    assert(strcmp(get(r1, "collector")->valuestring, K) && "its home is still another collector");
  }
  const cJSON *rr;
  cJSON_ArrayForEach(rr, get(s1, "data")) {
    const cJSON *al = cJSON_GetObjectItem(rr, "also_listed");
    const char *hc = cJSON_GetObjectItem(rr, "collector")->valuestring;
    assert((al != NULL) == (strcmp(hc, K) != 0) && "exactly the rows homed elsewhere carry also_listed");
  }
  cJSON_Delete(s1);

  cJSON *s2 = search(&db, K, 2, id);              /* q narrows to the one row whatever the page size */
  assert((long)num(s2, "page.total") == 1 && row(s2, id));
  assert((long)num(s2, "meta.include_also.own") == 0);
  cJSON_Delete(s2);
  cJSON *s3 = search(&db, K, 2, NULL);
  assert((long)num(s3, "page.total") == also && "also-only is exactly the also set");
  cJSON_Delete(s3);

  /* include_also without a collector or group filter means nothing */
  {
    sourceapi_query a = { .include_also = 1, .limit = 1 }, b = { .limit = 1 };
    cJSON *x = parse(sourceapi_search(&db, &a)), *y = parse(sourceapi_search(&db, &b));
    assert((long)num(x, "page.total") == (long)num(y, "page.total"));
    assert(!get(x, "meta.include_also"));
    cJSON_Delete(x); cJSON_Delete(y);
  }
  /* the home collector's own page is not widened with its own rows twice */
  {
    cJSON *h1 = search(&db, home->collector, 1, id);
    assert((long)num(h1, "page.total") == 1 && !get(row(h1, id), "also_listed") && "the home never lists its own row as an also row");
    cJSON_Delete(h1);
  }

  /* 5. detail */
  {
    cJSON *d = parse(sourceapi_detail(&db, id));
    const cJSON *u = get(d, "also_listed_under"), *e, *found = NULL;
    assert(u && cJSON_IsArray(u));
    cJSON_ArrayForEach(e, u) {
      assert(strcmp(get(e, "collector")->valuestring, home->collector) && "the home is not an also-listing");
      if (!strcmp(get(e, "collector")->valuestring, K)) found = e;
    }
    assert(found && !strcmp(get(found, "basis")->valuestring, expect));
    assert(cJSON_GetObjectItem(found, "label"));
    cJSON_Delete(d);
  }
  /* a source with no listing: an empty list, not a missing field */
  {
    const source_def **a = registry_all();
    const char *plain = NULL;
    for (int i = 0; i < registry_count() && !plain; i++) { int n = 0; also_listed_for(a[i]->id, &n); if (!n) plain = a[i]->id; }
    assert(plain);
    cJSON *d = parse(sourceapi_detail(&db, plain));
    const cJSON *u = get(d, "also_listed_under");
    assert(u && cJSON_IsArray(u) && cJSON_GetArraySize(u) == 0);
    cJSON_Delete(d);
  }
  printf("test_sourceapi_also_listed: OK\n");
  return 0;
}
