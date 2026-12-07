/* tests/unit/test_overpass_remark.c — a query Overpass killed is not an
 * honest empty.
 *
 * Overpass answers a timed-out or out-of-memory query with HTTP 200 and a
 * parseable document whose element list is empty and whose `remark` says what
 * happened. The two bodies below are the wording measured 2026-11-29 on
 * maps.mail.ru (Overpass API 0.7.62.4). Before overpass_doc_runtime_error()
 * nothing in the tree read `remark`, so such an answer counted as "a mirror
 * answered, zero elements" and the collector returned 0.
 *
 * Controls: a healthy document, an empty one with no remark, a remark that is
 * not a runtime error, and a non-string remark all stay fine.
 */
#include "lib/overpass.h"
#include "third_party/cJSON.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const char *err_of(const char *json) {
  static char buf[256];
  cJSON *d = cJSON_Parse(json);
  assert(d);
  const char *e = overpass_doc_runtime_error(d);
  if (e) { snprintf(buf, sizeof buf, "%s", e); e = buf; }
  cJSON_Delete(d);
  return e;
}

int main(void) {
  const char *t = err_of("{\"version\":0.6,\"elements\":[],\"remark\":"
    "\"runtime error: Query timed out in \\\"query\\\" at line 1 after 2 seconds.\"}");
  assert(t && strstr(t, "timed out"));
  printf("  timed-out query is a failure: ok\n");

  const char *m = err_of("{\"version\":0.6,\"elements\":[],\"remark\":"
    "\"runtime error: Query ran out of memory in \\\"query\\\" at line 1. "
    "It would need at least 32 MB of RAM to continue.\"}");
  assert(m && strstr(m, "out of memory"));
  printf("  out-of-memory query is a failure: ok\n");

  /* a partial element list beside the remark is still a failed query */
  assert(err_of("{\"elements\":[{\"type\":\"node\",\"id\":1,\"lat\":1,\"lon\":2}],"
                "\"remark\":\"runtime error: Query timed out\"}"));
  printf("  partial result with a remark is a failure: ok\n");

  assert(!err_of("{\"elements\":[{\"type\":\"node\",\"id\":1,\"lat\":1,\"lon\":2}]}"));
  assert(!err_of("{\"elements\":[]}"));
  printf("  control: no remark, with or without elements: ok\n");
  assert(!err_of("{\"elements\":[],\"remark\":\"served from a replica\"}"));
  assert(!err_of("{\"elements\":[],\"remark\":42}"));
  assert(!overpass_doc_runtime_error(NULL));
  printf("  control: other remark, non-string remark, NULL doc: ok\n");
  /* The budget split: a later mirror always keeps its share. */
  assert(overpass_attempt_budget(180000, 300000, 4) == 180000);  /* first mirror: its full attempt */
  assert(overpass_attempt_budget(180000, 120000, 3) == 30000);   /* 120 s left, three behind */
  assert(overpass_attempt_budget(180000, 225000, 3) == 135000);  /* a quick failure leaves more */
  assert(overpass_attempt_budget(180000, 30000, 0) == 30000);    /* the last one takes what is left */
  assert(overpass_attempt_budget(180000, 12000, 2) == 12000);    /* never more than is left */
  assert(overpass_attempt_budget(60000, 300000, 0) == 60000);    /* never more than the attempt cap */
  printf("  every later mirror keeps a share of the budget: ok\n");
  printf("test_overpass_remark: ok\n");
  return 0;
}
