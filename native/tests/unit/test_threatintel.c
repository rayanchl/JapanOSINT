/* tests/unit/test_threatintel.c — lib/threatintel.c: the key gate, the
 * run-callback contract and the abuse.ch header builder.
 *
 * WHAT IS PROTECTED. A key-gated feed with no key must say so as DATA (a
 * credential notice, rc 0 — "gated is a state, not a failure") and must not
 * call the provider at all; with a key, the callback receives the key and its
 * features go to the sink; a callback that returns nothing / a non-array is a
 * failed fetch (rc -1, which the scheduler discloses), never a crash; and the abuse.ch `Auth-Key` header is built once,
 * refuses an over-long key rather than truncating it into a wrong credential,
 * and is absent (NULL) when no key is configured. */
#include "../../lib/threatintel.c"
#include <assert.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

typedef struct { int n; char type[8][64]; char key[8][96]; } cap_t;
static int cap_emit(intel_sink *s, const intel_item *it) {
  cap_t *c = s->ctx;
  if (c->n < 8) {
    snprintf(c->type[c->n], 64, "%s", it->record_type ? it->record_type : "");
    snprintf(c->key[c->n], 96, "%s", it->remote_key ? it->remote_key : "");
    c->n++;
  }
  return 1;
}

static int g_calls; static char g_seen_key[128]; static int g_mode;
static cJSON *runner(const char *key, const source_ctx *ctx, void *ud) {
  g_calls++;
  snprintf(g_seen_key, sizeof g_seen_key, "%s", key ? key : "(null)");
  (void)ctx; (void)ud;
  if (g_mode == 0) return NULL;                         /* provider failed */
  if (g_mode == 1) return cJSON_CreateObject();         /* not an array */
  if (g_mode == 3) return cJSON_CreateArray();          /* answered: nothing found */
  cJSON *a = cJSON_CreateArray();
  for (int i = 0; i < 3; i++) {
    cJSON *f = cJSON_Parse("{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\",\"coordinates\":[139.7,35.6]},"
                           "\"properties\":{\"name\":\"x\",\"id\":\"PLACEHOLDER\"}}");
    cJSON *p = cJSON_GetObjectItem(f, "properties");
    char idb[16]; snprintf(idb, sizeof idb, "id-%d", i);
    cJSON_ReplaceItemInObject(p, "id", cJSON_CreateString(idb));
    cJSON_AddItemToArray(a, f);
  }
  return a;
}

static const char *g_late_key;
static const char *ti_res_a(void *c, const char *n) { (void)c; return !strcmp(n, "ABUSE_CH_AUTH_KEY") ? "ws-A" : NULL; }
static const char *ti_res_b(void *c, const char *n) { (void)c; return !strcmp(n, "ABUSE_CH_AUTH_KEY") ? "ws-B" : NULL; }
static const char *ti_res_late(void *c, const char *n) { (void)c; return !strcmp(n, "ABUSE_CH_AUTH_KEY") ? g_late_key : NULL; }

int main(void) {
  cap_t cap; memset(&cap, 0, sizeof cap);
  intel_sink sink = { &cap, cap_emit };
  source_ctx ctx; memset(&ctx, 0, sizeof ctx); ctx.source_id = "ti-test";

  unsetenv("TI_TEST_KEY"); unsetenv("TI_TEST_ALT");
  printf("-- key gate\n");
  g_calls = 0; g_mode = 2;
  int rc = threatintel_collect(&ctx, &sink, "TI_TEST_KEY", NULL, runner, NULL);
  ok(rc == 0 && g_calls == 0, "no key: rc 0 and the provider is never called");
  ok(cap.n == 1 && strstr(cap.type[0], "notice") != NULL, "no key: one notice record is emitted (gated is data, not silence)");
  ok(threatintel_collect(&ctx, &sink, "TI_TEST_KEY", NULL, NULL, NULL) == -1, "NULL run callback -> -1");

  setenv("TI_TEST_KEY", "", 1);
  cap.n = 0;
  threatintel_collect(&ctx, &sink, "TI_TEST_KEY", NULL, runner, NULL);
  ok(g_calls == 0 && cap.n == 1, "empty-string key counts as no key");

  const char *fb[] = { "TI_TEST_ALT", NULL };
  setenv("TI_TEST_ALT", "alt-secret", 1);
  g_calls = 0; cap.n = 0;
  rc = threatintel_collect(&ctx, &sink, "TI_TEST_KEY", fb, runner, NULL);
  ok(g_calls == 1 && !strcmp(g_seen_key, "alt-secret") && rc == 3, "fallback env name supplies the key");
  ok(cap.n == 3, "three features reach the sink");

  setenv("TI_TEST_KEY", "primary", 1);
  g_calls = 0;
  threatintel_collect(&ctx, &sink, "TI_TEST_KEY", fb, runner, NULL);
  ok(!strcmp(g_seen_key, "primary"), "primary env name wins over the fallback");

  printf("-- run callback contract\n");
  g_mode = 0; g_calls = 0; cap.n = 0;
  /* NULL / a non-array is the fetcher's FAILURE (a refused, non-2xx or
   * unparseable answer): -1, never an honest empty (review 2026-12-13). An
   * upstream's own "nothing found" is an EMPTY ARRAY, which stays 0. */
  ok(threatintel_collect(&ctx, &sink, "TI_TEST_KEY", NULL, runner, NULL) == -1 && cap.n == 0, "callback returns NULL -> failed fetch (-1)");
  g_mode = 1;
  ok(threatintel_collect(&ctx, &sink, "TI_TEST_KEY", NULL, runner, NULL) == -1 && cap.n == 0, "callback returns a non-array -> failed fetch (-1), object freed");
  g_mode = 3; cap.n = 0;
  ok(threatintel_collect(&ctx, &sink, "TI_TEST_KEY", NULL, runner, NULL) == 0 && cap.n == 0, "callback returns an EMPTY array -> honest 0");
  g_mode = 2;
  g_calls = 0; g_seen_key[0] = 'Z';
  rc = threatintel_collect(&ctx, &sink, NULL, NULL, runner, NULL);
  ok(rc == 3 && g_calls == 1 && !strcmp(g_seen_key, "(null)"), "env_key NULL means an ungated feed: runner called with a NULL key");

  printf("-- abuse.ch header\n");
  unsetenv("ABUSE_CH_AUTH_KEY"); unsetenv("THREATFOX_AUTH_KEY");
  ok(abusech_auth_header() == NULL, "no key configured: no header");

  setenv("ABUSE_CH_AUTH_KEY", "k-123", 1);
  ok(abusech_auth_header() && !strcmp(abusech_auth_header(), "Auth-Key: k-123") && abusech_auth_header() != NULL, "header is 'Auth-Key: <key>'");
  setenv("ABUSE_CH_AUTH_KEY", "changed-later", 1);
  ok(!strcmp(abusech_auth_header(), "Auth-Key: changed-later"), "never cached: a later env change is seen");

  unsetenv("ABUSE_CH_AUTH_KEY"); setenv("THREATFOX_AUTH_KEY", "tf-1", 1);
  ok(abusech_auth_header() && !strcmp(abusech_auth_header(), "Auth-Key: tf-1"), "THREATFOX_AUTH_KEY accepted as the fallback name");

  { char longk[400]; memset(longk, 'k', sizeof longk - 1); longk[sizeof longk - 1] = 0;
    setenv("ABUSE_CH_AUTH_KEY", longk, 1);
    ok(abusech_auth_header() == NULL, "over-long key is IGNORED, not truncated into a wrong credential"); }
  { char fit[160]; memset(fit, 'k', 149); fit[149] = 0;       /* "Auth-Key: " is 10 chars: 159 total fits in 160 */
    setenv("ABUSE_CH_AUTH_KEY", fit, 1);
    ok(abusech_auth_header() != NULL && strlen(abusech_auth_header()) == 159, "longest key that fits (159-byte header) is kept whole");
    fit[150] = 0; memset(fit + 149, 'k', 1);
    setenv("ABUSE_CH_AUTH_KEY", fit, 1);
    ok(abusech_auth_header() == NULL, "one byte more (160-byte header, no room for NUL) is refused"); }

  printf("-- abuse.ch key is per resolver, never process-wide\n");
  unsetenv("ABUSE_CH_AUTH_KEY"); unsetenv("THREATFOX_AUTH_KEY");
  jo_env_resolver_set(ti_res_a, NULL);
  ok(abusech_auth_header() && !strcmp(abusech_auth_header(), "Auth-Key: ws-A"), "resolver A gets its own key");
  jo_env_resolver_set(ti_res_b, NULL);
  ok(abusech_auth_header() && !strcmp(abusech_auth_header(), "Auth-Key: ws-B"), "resolver B gets ITS key, not A's");
  jo_env_resolver_set(NULL, NULL);
  ok(abusech_auth_header() == NULL, "no resolver, no env: A's key did not leak");
  jo_env_resolver_set(ti_res_late, NULL);
  ok(abusech_auth_header() == NULL, "resolver with no key yet: no header");
  g_late_key = "late-1";
  ok(abusech_auth_header() && !strcmp(abusech_auth_header(), "Auth-Key: late-1"), "a key saved later is seen without a restart");
  jo_env_resolver_set(NULL, NULL);

  if (g_fail) { printf("%d FAILED\n", g_fail); return 1; }
  printf("all passed\n");
  return 0;
}
