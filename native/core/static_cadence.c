/* core/static_cadence.c — the generated table of static rows; see the header. */
#include "static_cadence.h"
#include <stdlib.h>
#include <string.h>

typedef struct { const char *id; long interval; const char *cls; } sc_row;

static const sc_row SC_TABLE[] = {
#define SC(id, iv, cls) { id, iv, cls },
#include "static_cadence.def"
#undef SC
  { NULL, 0, NULL }
};
enum { SC_N = (int)(sizeof SC_TABLE / sizeof SC_TABLE[0]) - 1 };

static int sc_cmp(const void *k, const void *e) {
  return strcmp((const char *)k, ((const sc_row *)e)->id);
}

long static_cadence_for(const char *id, const char **cls) {
  if (cls) *cls = NULL;
  if (!id || SC_N <= 0) return 0;
  const sc_row *r = bsearch(id, SC_TABLE, (size_t)SC_N, sizeof *SC_TABLE, sc_cmp);
  if (!r) return 0;
  if (cls) *cls = r->cls;
  return r->interval;
}

int static_cadence_count(void) { return SC_N; }

const char *static_cadence_at(int i, long *interval, const char **cls) {
  if (i < 0 || i >= SC_N) return NULL;
  if (interval) *interval = SC_TABLE[i].interval;
  if (cls) *cls = SC_TABLE[i].cls;
  return SC_TABLE[i].id;
}
