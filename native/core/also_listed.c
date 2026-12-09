#include "also_listed.h"
#include <string.h>

static const also_listing TAB[] = {
#define ALSO_LISTED(i, k, b) { i, k, b },
#include "also_listed.def"
#undef ALSO_LISTED
};
#define NTAB ((int)(sizeof TAB / sizeof TAB[0]))

int also_listed_count(void) { return NTAB; }
const also_listing *also_listed_at(int i) { return (i >= 0 && i < NTAB) ? &TAB[i] : NULL; }

const also_listing *also_listed_for(const char *id, int *n) {
  if (n) *n = 0;
  if (!id) return NULL;
  int lo = 0, hi = NTAB;                       /* first entry with id >= wanted */
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if (strcmp(TAB[mid].id, id) < 0) lo = mid + 1; else hi = mid;
  }
  int e = lo;
  while (e < NTAB && !strcmp(TAB[e].id, id)) e++;
  if (e == lo) return NULL;
  if (n) *n = e - lo;
  return &TAB[lo];
}
