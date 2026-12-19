/* collectors/osint/sources/password_checker.c
 * OSINT service PASSWORD_CHECKER. On-demand (interval 0); the OSINT dispatcher
 * runs it with ctx->entity = a password.
 *
 * ONE upstream: HaveIBeenPwned's Pwned Passwords k-anonymity range API
 * (https://api.pwnedpasswords.com/range/<first 5 SHA-1 hex chars>, no key).
 * Only the prefix leaves this process.
 *
 * WHAT IS REPORTED (owner's decision 2026-12-12: no locally computed verdicts;
 * a collector reports what the upstream stated and does not judge itself):
 *   - the suffix IS in the range reply: ONE record keyed "pw:<sha1prefix>"
 *     carrying the count the upstream printed beside it;
 *   - the reply is a range listing and the suffix is NOT in it: no record,
 *     rc 0 (the upstream's own "nothing matched", the honest empty);
 *   - the request failed, or the body is not a range listing (an error page,
 *     a wall): no record, rc -1, so the dispatcher stores the fetch-failure
 *     disclosure. Never "not found".
 *
 * The port from OSINTsaas also computed a 0-100 strength score, a
 * STRONG/GOOD/WEAK rating, an "enterprise policy" verdict and a recommendation
 * ("GOOD: Password appears secure"). All of that was this file's own
 * arithmetic presented beside the upstream's answer; it is removed.
 *
 * PRIVACY (breach-check-pipeline.md §7): the submitted password's full digest
 * is plaintext-equivalent and is never emitted or stored. Only the 5-char
 * SHA-1 k-anonymity prefix is surfaced. */
#include "source.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <openssl/sha.h>

#define HIBP_PASSWORD_URL "https://api.pwnedpasswords.com/range/%s"

static char *sha1_hash(const char *password) {
  unsigned char hash[SHA_DIGEST_LENGTH];
  SHA1((const unsigned char *)password, strlen(password), hash);
  char *hex = calloc(SHA_DIGEST_LENGTH * 2 + 1, 1);
  if (!hex) return NULL;
  for (int i = 0; i < SHA_DIGEST_LENGTH; i++)
    sprintf(hex + (i * 2), "%02X", hash[i]);
  return hex;
}

/* Read one range reply. Every line of a real reply is
 * `<35 hex chars>:<decimal count>`; anything else (an HTML error page, a rate
 * limit message, an empty body) is not a range listing and nothing can be
 * concluded from the suffix being absent from it.
 *   returns  1  suffix found; *count is the upstream's printed count
 *            0  a range listing without the suffix
 *           -1  not a range listing
 * The count is read only from a line already verified to be hex:digits, never
 * from an error body. `body` is modified (tokenised). */
static int range_lookup(char *body, const char *suffix, long *count) {
  int lines = 0, found = 0;
  char *save = NULL;
  for (char *line = strtok_r(body, "\r\n", &save); line;
       line = strtok_r(NULL, "\r\n", &save)) {
    int i = 0;
    while (i < 35 && isxdigit((unsigned char)line[i])) i++;
    if (i != 35 || line[35] != ':' || !isdigit((unsigned char)line[36])) return -1;
    const char *d = line + 36;
    while (isdigit((unsigned char)*d)) d++;
    if (*d) return -1;
    lines++;
    if (!found && strncasecmp(line, suffix, 35) == 0) {
      *count = strtol(line + 36, NULL, 10);
      found = 1;
    }
  }
  if (!lines) return -1;
  return found;
}

static int emit_result(intel_sink *sink, const char *sha1prefix, long count) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "source", "HaveIBeenPwned Pwned Passwords");
  cJSON_AddStringToObject(root, "sha1_prefix", sha1prefix);
  cJSON_AddNumberToObject(root, "breach_count", (double)count);
  char *bj = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "PASSWORD_CHECKER");
  cJSON_AddNumberToObject(props, "breach_count", (double)count);
  char *pj = cJSON_PrintUnformatted(props);
  cJSON_Delete(props);

  char rk[32], title[96];
  /* key on the SHA-1 prefix only: never echo the password into a key */
  snprintf(rk, sizeof rk, "pw:%s", sha1prefix);
  snprintf(title, sizeof title, "Pwned Passwords: listed %ld time(s)", count);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body            = bj;
  it.summary         = "Pwned Passwords k-anonymity range lookup";
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"PASSWORD_CHECKER\"]";
  int rc = sink->emit(sink, &it);
  free(bj); free(pj);
  /* a sink/DB write failure is the one case where a real result was LOST */
  return rc >= 0 ? 0 : -1;
}

/* The reply for one password, split from the fetch so it is tested without a
 * network (tests/unit/test_password_checker.c). `body` NULL = request failed. */
static int password_answer(intel_sink *sink, const char *sha1hex, char *body) {
  if (!body) return -1;
  char prefix[6] = {0};
  memcpy(prefix, sha1hex, 5);
  long count = 0;
  int r = range_lookup(body, sha1hex + 5, &count);
  if (r < 0) return -1;
  if (r == 0) return 0;
  return emit_result(sink, prefix, count);
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *password = ctx->entity;
  if (!password || !*password) return 0;

  char *hash = sha1_hash(password);
  if (!hash) return -1;
  char prefix[6] = {0};
  memcpy(prefix, hash, 5);
  char url[256];
  snprintf(url, sizeof url, HIBP_PASSWORD_URL, prefix);

  char *body = feed_get_text(ctx->http, url, 30000);
  int rc = password_answer(sink, hash, body);
  free(body);
  free(hash);
  return rc;
}

static const source_def password_checker_def = {
  .id = "PASSWORD_CHECKER", .collector = "osint_" "cyber",
  .name = "Password Checker", .name_ja = "パスワードチェッカー",
  .update_interval_sec = 0, .run = run,
  .category = "cyber", .type = "api",
  .url = "internal://osint/password-checker",
  .description = "Check if a password appears in breaches (HIBP k-anon).",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(password_checker_def)
