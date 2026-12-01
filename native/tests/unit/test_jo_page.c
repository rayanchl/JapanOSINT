/* tests/unit/test_jo_page.c — core/jo_page.c, the ONE list page-block builder.
 *
 * The block was hand-built in eight files and a failed COUNT was spelled two
 * ways (`total: null` and `total: 0`). The property worth pinning is rule 1's:
 * a count that could not be taken reads null, never a measured zero; and a
 * limit of "every row" reads null, never 0. Also pins the field set, the
 * caller-chosen count key, and that has_more is the caller's verdict. */
#include "../../core/jo_page.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

static double num(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return cJSON_IsNumber(v) ? v->valuedouble : -12345.0;
}

int main(void) {
  cJSON *p = jo_page_new(50, 100, 50, 1234, 1);
  ok(p && num(p, "limit") == 50 && num(p, "offset") == 100 && num(p, "count") == 50 &&
     num(p, "total") == 1234, "jo_page_new writes limit, offset, count and total");
  ok(cJSON_IsTrue(cJSON_GetObjectItem(p, "has_more")), "has_more is the caller's verdict (true)");
  ok(cJSON_GetArraySize(p) == 5, "exactly the five documented fields");
  cJSON_Delete(p);

  p = jo_page_new(50, 0, 3, 3, 0);
  ok(cJSON_IsFalse(cJSON_GetObjectItem(p, "has_more")),
     "has_more false is written as false, not omitted");
  cJSON_Delete(p);

  /* A count that could not be taken is null — never a measured "0 matched". */
  p = jo_page_new(50, 0, 7, -1, 1);
  ok(cJSON_IsNull(cJSON_GetObjectItem(p, "total")),
     "total < 0 (the count failed) reads null, not 0");
  ok(num(p, "count") == 7, "and the page's own count is still stated");
  cJSON_Delete(p);

  p = jo_page_new(0, 0, 0, 0, 0);
  const cJSON *t = cJSON_GetObjectItem(p, "total");
  ok(cJSON_IsNumber(t) && t->valuedouble == 0,
     "control: a MEASURED total of zero stays a number");
  ok(cJSON_IsNumber(cJSON_GetObjectItem(p, "limit")), "control: limit 0 is a number");
  cJSON_Delete(p);

  /* maintenanceapi.c lists every row: limit null. */
  p = jo_page_new(-1, 0, 12, 12, 0);
  ok(cJSON_IsNull(cJSON_GetObjectItem(p, "limit")), "limit < 0 (every row) reads null");
  cJSON_Delete(p);

  /* entityapi.c's merges calls its count "returned"; fields go into the
   * caller's own object, which is returned for chaining. */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "kind", "merges");
  cJSON *r = jo_page_fields(o, 20, 40, 5, 45, 0, "returned");
  ok(r == o, "jo_page_fields returns the object it filled");
  ok(num(o, "returned") == 5 && !cJSON_GetObjectItem(o, "count"),
     "count_key names the count field, and `count` is then absent");
  ok(cJSON_GetObjectItem(o, "kind") != NULL, "fields already in the object are kept");
  cJSON_Delete(o);

  ok(jo_page_fields(NULL, 1, 2, 3, 4, 1, NULL) == NULL, "a NULL object is refused, not crashed on");

  if (g_fail) { printf("%d FAILED\n", g_fail); return 1; }
  printf("all passed\n");
  return 0;
}
