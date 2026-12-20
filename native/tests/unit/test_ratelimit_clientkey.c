/* test_ratelimit_clientkey.c — API-11: who a pre-auth attempt is charged to.
 * (Was test_ratelimit_breakglass.c; the break-glass login it exercised was
 * removed on 2026-12-12. The bucket-key rules it pinned are kept here, now
 * against the ONE reading of JO_TRUSTED_PROXIES, core/clientip.c.)
 *
 *  - X-Forwarded-For is ignored unless the peer is in $JO_TRUSTED_PROXIES, so a
 *    client cannot pick its own bucket (no bypass) ...
 *  - ... and honoured from a trusted proxy (right-most untrusted hop), so the
 *    users behind one proxy do not share a single bucket.
 *  - A proxy named by CIDR is a proxy: ratelimit.c used to parse the variable
 *    itself and understood single addresses only, so the documented
 *    "10.0.0.0/8" form made every user behind the proxy one login bucket and
 *    cost the refresh cookie its Secure flag (ac_secure asks the same question).
 *  - IPv6 collapses to its /64.
 *  - A refusal ends with its window: nothing outlives it.
 */
#include "../../core/ratelimit.c"

#include <assert.h>
#include <stdio.h>
#include <unistd.h>

static void key(const char *peer, const char *xff, char *out) {
  ratelimit_client_key(peer, xff, out, RL_KEYLEN);
}

int main(void) {
  char k[RL_KEYLEN], k2[RL_KEYLEN];
  unsetenv("JO_TRUSTED_PROXIES");

  /* No trusted proxy configured: the header is ignored whole. */
  key("192.0.2.9", "203.0.113.7", k);
  assert(!strcmp(k, "192.0.2.9"));
  key("192.0.2.9", "203.0.113.7, 198.51.100.1", k);
  assert(!strcmp(k, "192.0.2.9"));
  assert(!ratelimit_peer_trusted("192.0.2.9"));

  /* Trusted proxy: the right-most hop that is not a proxy is the client. The
   * variable changed between two calls with no reload call: it is re-read. */
  setenv("JO_TRUSTED_PROXIES", "10.0.0.1, 10.0.0.2", 1);
  assert(ratelimit_peer_trusted("10.0.0.1") && !ratelimit_peer_trusted("10.0.0.3"));
  key("10.0.0.1", "203.0.113.7", k);
  assert(!strcmp(k, "203.0.113.7"));
  /* A forged left-most entry does not win over what our proxy appended. */
  key("10.0.0.1", "1.1.1.1, 203.0.113.7", k);
  assert(!strcmp(k, "203.0.113.7"));
  /* Chained trusted proxies are skipped. */
  key("10.0.0.1", "203.0.113.7, 10.0.0.2", k);
  assert(!strcmp(k, "203.0.113.7"));
  /* A peer that is NOT trusted cannot use the header even if it names one. */
  key("192.0.2.9", "10.0.0.1", k);
  assert(!strcmp(k, "192.0.2.9"));
  /* Garbage from a trusted proxy falls back to the peer, never to the text. */
  key("10.0.0.1", "not-an-ip", k);
  assert(!strcmp(k, "10.0.0.1"));
  key("10.0.0.1", "", k);
  assert(!strcmp(k, "10.0.0.1"));

  /* CIDR: the form the documentation gives. Both questions agree. */
  setenv("JO_TRUSTED_PROXIES", "10.0.0.0/8, ::1", 1);
  assert(ratelimit_peer_trusted("10.9.8.7") && "a CIDR entry names a proxy");
  assert(ratelimit_peer_trusted("::1") && !ratelimit_peer_trusted("11.0.0.1"));
  key("10.9.8.7", "203.0.113.7", k);
  assert(!strcmp(k, "203.0.113.7") && "and its header is believed for the bucket");
  key("10.9.8.7", "198.51.100.20", k2);
  assert(strcmp(k, k2) != 0 && "two users behind the proxy are two buckets");

  /* IPv6: one /64 is one client; another /64 is another; v4-mapped is v4. */
  unsetenv("JO_TRUSTED_PROXIES");
  key("2001:db8:0:1:aaaa:bbbb:cccc:dddd", NULL, k);
  key("2001:db8:0:1::1", NULL, k2);
  assert(!strcmp(k, k2) && !strcmp(k, "2001:db8:0:1::/64"));
  key("2001:db8:0:2::1", NULL, k2);
  assert(strcmp(k, k2) != 0);
  key("::ffff:192.0.2.5", NULL, k);
  assert(!strcmp(k, "192.0.2.5"));
  key(NULL, NULL, k);
  assert(!strcmp(k, "-"));

  /* The login budget as httpd.c charges it (RL_AUTH_EXCHANGE, 20 a minute per
   * client): the 21st is refused with a retry hint, another client behind the
   * same proxy is untouched, and without the proxy the header is no escape. */
  setenv("JO_TRUSTED_PROXIES", "10.0.0.0/8", 1);
  int retry = 0;
  key("10.0.0.1", "198.51.100.1", k);
  for (int i = 0; i < 20; i++)
    assert(ratelimit_allow(RL_AUTH_EXCHANGE, k, 20, 60, &retry));
  assert(!ratelimit_allow(RL_AUTH_EXCHANGE, k, 20, 60, &retry));
  assert(retry >= 1 && retry <= 60);
  key("10.0.0.1", "198.51.100.2", k2);
  assert(ratelimit_allow(RL_AUTH_EXCHANGE, k2, 20, 60, &retry));
  unsetenv("JO_TRUSTED_PROXIES");
  key("192.0.2.50", "9.9.9.9", k);
  key("192.0.2.50", "8.8.8.8", k2);
  assert(!strcmp(k, k2) && !strcmp(k, "192.0.2.50"));

  /* Distinct hosts of one /64 are NOT distinct clients. */
  int allowed = 0;
  for (int i = 0; i < 40; i++) {
    char ip[64]; snprintf(ip, sizeof ip, "2001:db8:0:7:%x::1", i + 1);
    key(ip, NULL, k);
    if (ratelimit_allow(RL_AUTH_EXCHANGE, k, 5, 60, NULL)) allowed++;
  }
  assert(allowed == 5);

  printf("test_ratelimit_clientkey: all passed\n");
  return 0;
}
