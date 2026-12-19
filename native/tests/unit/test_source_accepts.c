/* tests/unit/test_source_accepts.c — the evidence table of what hand-written
 * pivots accept (core/source_accepts.c).
 *
 *   1. Sorted strictly by strcmp — the lookup is a binary search, and an
 *      out-of-order row would be silently unfindable.
 *   2. Every id is a registered ENTITY PIVOT that is not an hpengine row: an
 *      hpengine row's label is derived from its declaration, and a retired id
 *      must not keep a label pointing at nothing.
 *   3. Every list parses (route_accepts_parse) to a non-empty label, and it
 *      is on the router label and, mapped, on the card — unless the hand
 *      table labels that pivot.
 *
 * Includes source_accepts.c directly, so run.sh links every object EXCEPT
 * obj/core/source_accepts.o and obj/main.o. */

#include "../../core/source_accepts.c"
#include "../../core/route_types.h"
#include "../../core/source_card.h"
#include "../../source.h"

#include <assert.h>
#include <stdio.h>

static int in_hand_table(const char *id) {
  const char *rid;
  for (int i = 0; (rid = route_table_row(i, NULL)) != NULL; i++)
    if (!strcmp(rid, id)) return 1;
  return 0;
}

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
    /* the router's vocabulary, the card's old words as aliases */
    unsigned rt = 0; int any = 0;
    if (route_accepts_parse(acc, &rt, &any) < 0 || (!rt && !any)) {
      fprintf(stderr, "%s: bad list '%s'\n", id, acc); assert(0);
    }
    assert(source_accepts_for(id) == acc);
    /* on the router's label and so on the card — unless the hand table
     * (core/route_types.c) labels the pivot, which then decides alone */
    const source_card *c = source_card_get(id);
    assert(c);
    /* Asked of the table itself, not read off the card's provenance: a
     * table type with no card bit (ADSBDB_AIRLINE is `identifier`) leaves
     * the card unlabelled and its provenance NULL. */
    if (in_hand_table(id)) continue;
    unsigned have = route_pivot_types(id, NULL, NULL);
    if ((have & rt) != rt) {
      fprintf(stderr, "%s: declared %#x not on the label %#x\n", id, rt, have); assert(0);
    }
    unsigned m = route_card_bits(rt, 0);
    assert((c->entity_types & m) == m);
  }
  assert(source_accepts_for("NO_SUCH_SOURCE") == NULL);
  printf("test_source_accepts: OK (%d rows)\n", n);
  return 0;
}
