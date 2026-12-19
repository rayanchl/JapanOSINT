/* test_auth_sec.c — the pre-auth JWKS path cannot stall the loop, there is no
 * break-glass token, and operators are recognised by id only.
 *
 * H1. auth_check() runs on the event loop for every /api request,
 * unauthenticated. It used to fetch the JWKS inline (8 s timeout) on an
 * unknown kid, throttled PER KID — so a spray of random kids was a spray of
 * blocking fetches. Pinned here: 2,000 random-kid tokens, with a 2 s fetch in
 * flight, all answer 401 in well under a second, and cause exactly ONE fetch
 * beyond the boot fetch. And the limiter slot that budget lives in survives a
 * spray of other keys (ratelimit.c used to recycle it, failing open).
 *
 * M3 (rewritten 2026-12-12, owner's decision: the break-glass login is
 * REMOVED). Pinned: a token of exactly the shape the old issuer minted, signed
 * with the old BREAK_GLASS_JWT_SECRET and with every old variable still set,
 * is a 401; nothing but PLATFORM_OPERATOR_IDS makes an operator — not a
 * listed e-mail, verified or not; and `user_metadata.email_verified`, which
 * the signed-in user can write, does not make an address verified. */
#include "../../core/auth.c"
#include "core/operatorgate.h"

#include <assert.h>
#include <stdatomic.h>
#include <unistd.h>

/* ── fake JWKS upstream ──────────────────────────────────────────────────── */
static atomic_int g_fetch_calls;
static atomic_int g_fetch_slow_ms;
static char *fake_fetch(void) {
  atomic_fetch_add(&g_fetch_calls, 1);
  int ms = atomic_load(&g_fetch_slow_ms);
  if (ms > 0) usleep((useconds_t)ms * 1000);
  return strdup("{\"keys\":[{\"kty\":\"RSA\",\"kid\":\"k1\",\"n\":\"AQAB\",\"e\":\"AQAB\"}]}");
}

static long long now_ms(void) {
  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ── token helpers ───────────────────────────────────────────────────────── */
static char *b64u(const unsigned char *in, size_t n) {
  static const char A[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  char *o = malloc(4 * ((n + 2) / 3) + 1);
  size_t j = 0;
  for (size_t i = 0; i < n; i += 3) {
    unsigned v = (unsigned)in[i] << 16;
    if (i + 1 < n) v |= (unsigned)in[i + 1] << 8;
    if (i + 2 < n) v |= in[i + 2];
    o[j++] = A[(v >> 18) & 63];
    o[j++] = A[(v >> 12) & 63];
    if (i + 1 < n) o[j++] = A[(v >> 6) & 63];
    if (i + 2 < n) o[j++] = A[v & 63];
  }
  o[j] = 0;
  return o;
}
/* "Bearer h.p.s" — HS256 over `secret`, or a junk signature when NULL. */
static char *bearer(const char *hdr_json, const char *pl_json, const char *secret) {
  char *h = b64u((const unsigned char *)hdr_json, strlen(hdr_json));
  char *p = b64u((const unsigned char *)pl_json, strlen(pl_json));
  char si[4096]; snprintf(si, sizeof si, "%s.%s", h, p);
  char *sg;
  if (secret) {
    unsigned char mac[32]; unsigned int ml = 32;
    HMAC(EVP_sha256(), secret, (int)strlen(secret), (unsigned char *)si,
         strlen(si), mac, &ml);
    sg = b64u(mac, 32);
  } else sg = strdup("AAAA");
  char *out = malloc(strlen(si) + strlen(sg) + 16);
  sprintf(out, "Bearer %s.%s", si, sg);
  free(h); free(p); free(sg);
  return out;
}
static auth_result check(const char *b, auth_user *u) {
  memset(u, 0x5A, sizeof *u);          /* garbage in: every field is written */
  return auth_check(b, u);
}

int main(void) {
  setenv("SUPABASE_URL", "http://127.0.0.1:9", 1);          /* never dialled */
  setenv("SUPABASE_JWT_SECRET", "supabase-secret-for-test", 1);
  setenv("JO_JWT_ISS", "https://iss.test/auth/v1", 1);
  unsetenv("PLATFORM_OPERATOR_EMAILS");
  unsetenv("PLATFORM_OPERATOR_IDS");
  g_jwks_fetch = fake_fetch;
  auth_init();

  /* Boot fetch happens off-thread. */
  for (int i = 0; i < 200 && atomic_load(&g_fetch_calls) < 1; i++) usleep(10000);
  for (int i = 0; i < 200; i++) {
    pthread_mutex_lock(&g_jwks_lock); int have = g_jwks_doc != NULL;
    pthread_mutex_unlock(&g_jwks_lock);
    if (have) break;
    usleep(10000);
  }
  assert(atomic_load(&g_fetch_calls) == 1 && "auth_init fetched once, off the loop");

  /* ── H1: random kids, slow upstream ── */
  atomic_store(&g_fetch_slow_ms, 2000);
  long long t0 = now_ms();
  for (int i = 0; i < 2000; i++) {
    char hj[128]; snprintf(hj, sizeof hj, "{\"alg\":\"RS256\",\"kid\":\"rnd-%d-%d\"}",
                           i, rand());
    char *b = bearer(hj, "{\"sub\":\"x\",\"exp\":9999999999}", NULL);
    auth_user u;
    assert(check(b, &u) == AUTH_401_INVALID);
    free(b);
  }
  long long dt = now_ms() - t0;
  printf("  2000 random-kid tokens answered in %lld ms (a 2000 ms fetch in flight)\n", dt);
  assert(dt < 1000 && "no unauthenticated request waits on the network");
  /* Let the one scheduled refetch finish, then check nothing else ran. */
  for (int i = 0; i < 400 && atomic_load(&g_fetch_calls) < 2; i++) usleep(10000);
  usleep(2300 * 1000);
  printf("  fetches: %d (boot + forced refetches)\n", atomic_load(&g_fetch_calls));
  assert(atomic_load(&g_fetch_calls) == 2 && "one global refetch, not one per kid");
  assert(jwks_request_refresh() == 0 && "the global budget is spent");

  /* The known kid still verifies against the cache path (bad key material ⇒
   * 401, but no refresh): fetch count unchanged. */
  { auth_user u;
    char *b = bearer("{\"alg\":\"RS256\",\"kid\":\"k1\"}", "{\"sub\":\"x\"}", NULL);
    assert(check(b, &u) == AUTH_401_INVALID);
    free(b);
    usleep(50 * 1000);
    assert(atomic_load(&g_fetch_calls) == 2); }

  /* The budget's limiter slot is not evicted by a spray of other keys. */
  for (int i = 0; i < 2000; i++) {
    char k[32]; snprintf(k, sizeof k, "10.0.%d.%d", i / 256, i % 256);
    ratelimit_allow(RL_ISOCHRONE, k, 12, 60, NULL);
  }
  assert(jwks_request_refresh() == 0 && "RL_JWKS fails closed under table pressure");

  /* ── M3: no break-glass ── */
  setenv("BREAK_GLASS_ENABLED", "1", 1);            /* the old switches, all on */
  setenv("BREAK_GLASS_JWT_SECRET", "break-glass-secret-for-test", 1);
  setenv("ADMIN_TOTP_SECRET", "JBSWY3DPEHPK3PXP", 1);

  const char *HS = "{\"alg\":\"HS256\",\"typ\":\"JWT\"}";
  const char *BGS = "break-glass-secret-for-test";
  const char *SUP = "supabase-secret-for-test";
  long now = (long)time(NULL);
  char pl[640];
  char *b;
  auth_user u;

  /* HS256 beside a JWKS that holds keys: refused (the legacy secret is not a
   * second way in), unless the migration switch is on. */
  snprintf(pl, sizeof pl, "{\"sub\":\"u-hs\",\"aud\":\"authenticated\","
           "\"iss\":\"https://iss.test/auth/v1\",\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, SUP);
  unsetenv("JO_JWT_ALLOW_HS256");
  assert(check(b, &u) == AUTH_401_INVALID && "HS256 refused once the JWKS has keys");
  setenv("JO_JWT_ALLOW_HS256", "1", 1);
  assert(check(b, &u) == AUTH_ALLOW && "JO_JWT_ALLOW_HS256=1 keeps the shared secret");
  free(b);
  /* Clock-skew leeway (default 30 s) on exp and nbf; not beyond it. */
  snprintf(pl, sizeof pl, "{\"sub\":\"u-lw\",\"aud\":\"authenticated\","
           "\"iss\":\"https://iss.test/auth/v1\",\"nbf\":%ld,\"exp\":%ld}", now + 10, now - 10);
  b = bearer(HS, pl, SUP);
  assert(check(b, &u) == AUTH_ALLOW && "10 s of skew either way is tolerated");
  free(b);
  snprintf(pl, sizeof pl, "{\"sub\":\"u-lw\",\"aud\":\"authenticated\","
           "\"iss\":\"https://iss.test/auth/v1\",\"exp\":%ld}", now - 120);
  b = bearer(HS, pl, SUP);
  assert(check(b, &u) == AUTH_401_INVALID && "expired past the leeway");
  free(b);
  snprintf(pl, sizeof pl, "{\"sub\":\"u-lw\",\"aud\":\"authenticated\","
           "\"iss\":\"https://iss.test/auth/v1\",\"nbf\":%ld,\"exp\":%ld}", now + 120, now + 600);
  b = bearer(HS, pl, SUP);
  assert(check(b, &u) == AUTH_401_INVALID && "not yet valid past the leeway");
  free(b);

  /* Exactly what the removed issuer minted: refused. */
  snprintf(pl, sizeof pl, "{\"sub\":\"break-glass-admin\",\"email\":\"break-glass@local\","
           "\"role\":\"service_role\",\"tenant_id\":\"platform\",\"break_glass\":true,"
           "\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, BGS);
  assert(check(b, &u) == AUTH_401_INVALID && "the break-glass secret signs nothing");
  free(b);

  /* The same claims under the identity provider's key are an ordinary user:
   * the marker claim, the role and the reserved-looking sub grant nothing. */
  snprintf(pl, sizeof pl, "{\"sub\":\"break-glass-admin\",\"break_glass\":true,"
           "\"role\":\"service_role\",\"email\":\"ops@example.org\","
           "\"email_verified\":true,"
           "\"aud\":\"authenticated\",\"iss\":\"https://iss.test/auth/v1\","
           "\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, SUP);
  assert(check(b, &u) == AUTH_ALLOW && !strcmp(u.id, "break-glass-admin"));
  assert(auth_email_verified() == 1 && "a top-level claim is the provider's own");
  assert(opgate_check(&u) == -1403 && "no id allowlist: no operator at all");

  /* Operators by id only: a listed, VERIFIED e-mail is not an operator. */
  setenv("PLATFORM_OPERATOR_EMAILS", "ops@example.org", 1);
  assert(opgate_check(&u) == -1403 &&
         "PLATFORM_OPERATOR_EMAILS alone configures nothing");
  setenv("PLATFORM_OPERATOR_IDS", "someone-else", 1);
  assert(opgate_check(&u) == -403 && "the e-mail arm is gone");
  setenv("PLATFORM_OPERATOR_IDS", "someone-else, break-glass-admin", 1);
  assert(opgate_check(&u) == 0 && "the id arm is the only arm");
  setenv("PLATFORM_OPERATOR_IDS", "someone-else", 1);
  unsetenv("PLATFORM_OPERATOR_EMAILS");
  free(b);

  /* email_verified: `user_metadata` is writable by the user and is not read;
   * `app_metadata` is the service role's and is. */
  snprintf(pl, sizeof pl, "{\"sub\":\"u1\",\"email\":\"victim@corp.example\","
           "\"user_metadata\":{\"email_verified\":true},"
           "\"aud\":\"authenticated\",\"iss\":\"https://iss.test/auth/v1\","
           "\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, SUP);
  assert(check(b, &u) == AUTH_ALLOW);
  assert(auth_email_verified() == 0 &&
         "a flag the user can write does not verify an address");
  free(b);
  snprintf(pl, sizeof pl, "{\"sub\":\"u1\",\"email\":\"a@corp.example\","
           "\"user_metadata\":{\"email_verified\":true},\"email_verified\":false,"
           "\"aud\":\"authenticated\",\"iss\":\"https://iss.test/auth/v1\","
           "\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, SUP);
  assert(check(b, &u) == AUTH_ALLOW && auth_email_verified() == 0);
  free(b);
  snprintf(pl, sizeof pl, "{\"sub\":\"u1\",\"email\":\"a@corp.example\","
           "\"app_metadata\":{\"email_verified\":true},"
           "\"aud\":\"authenticated\",\"iss\":\"https://iss.test/auth/v1\","
           "\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, SUP);
  assert(check(b, &u) == AUTH_ALLOW && auth_email_verified() == 1);
  free(b);

  /* API-15: an audience is configured (default "authenticated"), so a
   * correctly signed token with NO `aud` is refused, not skipped. */
  snprintf(pl, sizeof pl, "{\"sub\":\"someone\",\"iss\":\"https://iss.test/auth/v1\","
           "\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, "supabase-secret-for-test");
  assert(check(b, &u) == AUTH_401_INVALID && "no aud is refused when one is configured");
  free(b);
  snprintf(pl, sizeof pl, "{\"sub\":\"someone\",\"aud\":\"authenticated\","
           "\"iss\":\"https://iss.test/auth/v1\",\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, "supabase-secret-for-test");
  assert(check(b, &u) == AUTH_ALLOW && "the same token WITH the audience verifies");
  free(b);

  /* With neither Supabase variable the gate is unconfigured, whatever the
   * removed break-glass variables say: they no longer configure anything. */
  g_secret = NULL; g_url = NULL;
  snprintf(pl, sizeof pl, "{\"sub\":\"break-glass-admin\",\"break_glass\":true,"
           "\"iat\":%ld,\"exp\":%ld}", now, now + 600);
  b = bearer(HS, pl, BGS);
  assert(check(b, &u) == AUTH_503_UNCONFIG);
  free(b);

  printf("test_auth_sec: ok\n");
  return 0;
}
