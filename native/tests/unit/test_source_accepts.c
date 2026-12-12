/* tests/unit/test_source_accepts.c — the evidence table of what hand-written
 * pivots accept (core/source_accepts.c).
 *
 *   1. Sorted strictly by strcmp — the lookup is a binary search, and an
 *      out-of-order row would be silently unfindable.
 *   2. Every id is a registered ENTITY PIVOT that is not an hpengine row: an
 *      hpengine row's label is derived from its declaration, and a retired id
 *      must not keep a label pointing at nothing.
 *   3. Every list parses to a non-empty mask, and that mask is on the card.
 *
 * Includes source_accepts.c directly, so run.sh links every object EXCEPT
 * obj/core/source_accepts.o and obj/main.o. */

#include "../../core/source_accepts.c"
#include "../../core/source_card.h"
#include "../../source.h"

#include <assert.h>
#include <stdio.h>

int main(void) {
  int n = source_accepts_count();
  assert(n > 0);
  const char *prev = NULL;
  for (int i = 0; i < n; i++) {
    const char *acc = NULL;
    const char *id = source_accepts_at(i, &acc);
    assert(id && acc);
    if (prev && strcmp(prev, id) >= 0) {
      fprintf(stderr, "rows out of order: %s then %s\n", prev, id); assert(0);
    }
    prev = id;
    const source_def *d = registry_get(id);
    if (!d) { fprintf(stderr, "%s is not registered\n", id); assert(0); }
    assert(registry_is_entity_pivot(d));
    assert(!(d->engine && !strcmp(d->engine, "hpengine")));
    long m = source_entity_types_parse(acc);
    if (m <= 0) { fprintf(stderr, "%s: bad list '%s'\n", id, acc); assert(0); }
    assert(source_accepts_for(id) == acc);
    const source_card *c = source_card_get(id);
    assert(c && (c->entity_types & (unsigned)m) == (unsigned)m);
  }
  assert(source_accepts_for("NO_SUCH_SOURCE") == NULL);
  printf("test_source_accepts: OK (%d rows)\n", n);
  return 0;
}
