/* tests/unit/test_breach_index_svc.c — what the four BREACH_INDEX_* pivots say.
 *
 * The first pivot sweep (2026-12-04) found all four answering a lookup that
 * found NOTHING with a record — {"found":false,"count":0,"breaches":[]} —
 * which the dispatcher counts as success at confidence 70, on a deployment
 * with no index ingested at all; and BREACH_INDEX_PHONE answering that for
 * 8.8.8.8, a CVE id, coordinates and an MD5. Pinned here:
 *
 *   1. a value that is not of the service's type is not looked up — nothing
 *      is emitted, record or notice;
 *   2. a miss is ONE collector-status-notice (status "no_data"), never a
 *      record, and says whether an index of that type exists at all;
 *   3. a hit is still a record, and never carries the plaintext. */
#include "../../collectors/sources/breach_index_svc.c"
#include "core/intel.h"   /* intel_item_is_notice: an implicit declaration is an error under CI's gcc */
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>

static int g_fail;
static void ok(int cond, const char *what) {
  printf("%s %s\n", cond ? "  ok   " : "FAIL   ", what);
  if (!cond) g_fail++;
}

typedef struct { int n, records, notices; char last_type[64], last_props[600], last_body[600]; } cap;
static int cap_emit(intel_sink *s, const intel_item *it) {
  cap *c = (cap *)s->ctx;
  c->n++;
  if (intel_item_is_notice(it)) c->notices++; else c->records++;
  snprintf(c->last_type, sizeof c->last_type, "%s", it->record_type ? it->record_type : "");
  snprintf(c->last_props, sizeof c->last_props, "%s", it->properties_json ? it->properties_json : "");
  snprintf(c->last_body, sizeof c->last_body, "%s", it->body ? it->body : "");
  return 1;
}
static cap run(int (*fn)(const source_ctx *, intel_sink *), const char *entity) {
  cap c = {0};
  intel_sink sink = { &c, cap_emit };
  source_ctx ctx = {0};
  ctx.entity = entity;
  ctx.source_id = "BREACH_INDEX_TEST";
  assert(fn(&ctx, &sink) == 0);
  return c;
}

int main(void) {
  printf("test_breach_index_svc\n");
  unsetenv("SECRETS_MASTER_KEY");
  char bdir[] = "/tmp/jo-breach-svc-XXXXXX";
  assert(mkdtemp(bdir));
  setenv("JO_BREACH_DIR", bdir, 1);

  /* 1. wrong type: not looked up, nothing said */
  static const char *const not_phone[] = { "8.8.8.8", "CVE-2021-44228",
    "35.6812,139.7671", "44d88612fea8a8f36de82e1278abb02f", "Toyota", NULL };
  for (int i = 0; not_phone[i]; i++) {
    cap c = run(run_phone, not_phone[i]);
    ok(c.n == 0, not_phone[i]);
  }
  cap c = run(run_email, "not-an-email");
  ok(c.n == 0, "an email service is not asked a word");
  c = run(run_username, "two words");
  ok(c.n == 0, "a username has no blank in it");

  /* 2. a miss with NO index: one notice, no record, says no index */
  c = run(run_phone, "+14155550132");
  ok(c.records == 0 && c.notices == 1, "no index: a phone miss is a notice, not a record");
  ok(strstr(c.last_props, "\"status\":\"no_data\"") &&
     strstr(c.last_props, "\"index_loaded\":false"), "…which says no index is loaded");
  c = run(run_email, "test@example.com");
  ok(c.records == 0 && c.notices == 1 && !strcmp(c.last_type, "collector-status-notice"),
     "no index: an email miss is a status notice");

  /* 3. with an index: a miss says so, a hit is a record without plaintext */
  char f[512];
  snprintf(f, sizeof f, "%s/dump.txt", bdir);
  FILE *fh = fopen(f, "w");
  fputs("alice@example.org:hunter2\n", fh);
  fclose(fh);
  unsigned long long ri = 0, rn = 0;
  assert(breach_index_ingest("test-breach", f, BT_EMAIL, &ri, &rn, NULL, 0, 0) == 0 && rn == 1);
  c = run(run_email, "test@example.com");
  ok(c.records == 0 && c.notices == 1 && strstr(c.last_props, "\"index_loaded\":true"),
     "with an index: a miss is a notice saying the index was read");
  c = run(run_email, "alice@example.org");
  ok(c.records == 1 && c.notices == 0 && !strcmp(c.last_type, "osint_service_result"),
     "a hit is a record");
  ok(!strstr(c.last_body, "hunter2") && !strstr(c.last_props, "hunter2"),
     "…and never carries the leaked plaintext");

  char cmd[600];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", bdir);
  if (system(cmd) != 0) { /* scratch cleanup only */ }
  if (g_fail) { printf("test_breach_index_svc: %d FAILED\n", g_fail); return 1; }
  printf("test_breach_index_svc: ok\n");
  return 0;
}
