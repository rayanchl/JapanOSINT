/* test_record_key.c — jo_record_key(), the one `$record` identity both
 * hpengine and the VJSON_IDKEYS shim read (lib/jocore.h).
 *
 * Holds:
 *   1. platform (':') and engine ('_') fields and `detail.` do not move it;
 *   2. column order does not move it;
 *   3. a changed value moves it, and offsetting changes do not cancel;
 *   4. a nested record and its flattened form give the SAME key, so the two
 *      engines agree on one record;
 *   5. a record with nothing to hash yields no key. */
#include "../../lib/jocore.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void key(const char *json, char *out) {
  cJSON *d = cJSON_Parse(json);
  assert(d);
  if (!jo_record_key(d, out, 24)) out[0] = '\0';
  cJSON_Delete(d);
}

int main(void) {
  char a[24], b[24];
  key("{\":id\":\"row-1\",\"name\":\"Acme\",\"amount\":\"10\"}", a);
  key("{\":id\":\"row-2\",\":created_at\":1,\"_page\":3,\"amount\":\"10\",\"name\":\"Acme\",\"detail\":{\"x\":1}}", b);
  assert(a[0] && !strcmp(a, b));
  printf("  platform and engine fields, detail and column order do not move the key: ok\n");

  key("{\"name\":\"Acme\",\"amount\":\"11\"}", b);
  assert(strcmp(a, b) != 0);
  key("{\"name\":\"Acme\",\"amount\":\"11\",\"total\":\"20\"}", a);
  key("{\"name\":\"Acme\",\"amount\":\"10\",\"total\":\"21\"}", b);
  assert(strcmp(a, b) != 0);
  printf("  a changed value moves it; offsetting changes do not cancel: ok\n");

  key("{\"site\":{\"url\":\"https://x.test\",\"tags\":[\"a\",\"b\"]},\"n\":5}", a);
  key("{\"site.url\":\"https://x.test\",\"site.tags.0\":\"a\",\"site.tags.1\":\"b\",\"n\":\"5\"}", b);
  assert(!strcmp(a, b));
  printf("  a nested record and its flattened form share one key: ok\n");

  key("{\":id\":\"row-1\",\"name\":\"\",\"x\":null}", a);
  assert(a[0] == '\0');
  printf("  a record with nothing to hash yields no key: ok\n");

  printf("\nall passed\n");
  return 0;
}
