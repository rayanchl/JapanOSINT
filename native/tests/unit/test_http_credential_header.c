/* test_http_credential_header.c — every header a collector sends a key in is
 * recognised as a credential, so it does not follow a redirect to another host.
 *
 * The list named x-api-key and matched "apikey"/"token"/"secret"/"auth"; names
 * that merely END in "-key" (RapidAPI, Azure, HIBP, OTX) were sent on. */
#include "../../core/httpclient.c"
#include <assert.h>

int main(void) {
  static const char *cred[] = {
    "Authorization: Bearer x", "X-API-Key: x", "Ocp-Apim-Subscription-Key: x",
    "Key: x", "X-OTX-API-KEY: x", "hibp-api-key: x", "X-RapidAPI-Key: x",
    "x-windy-api-key: x", "X-Key: x", "Argus-API-Key: x", "Cookie: a=b", NULL };
  static const char *plain[] = {
    "Accept: application/json", "User-Agent: key", "Content-Type: text/plain",
    "X-Keyword: x", "Referer: https://example.org/key", "Accept-Language: ja", NULL };
  for (int i = 0; cred[i]; i++) {
    if (!header_is_credential(cred[i])) { printf("missed: %s\n", cred[i]); return 1; }
  }
  for (int i = 0; plain[i]; i++) {
    if (header_is_credential(plain[i])) { printf("over-matched: %s\n", plain[i]); return 1; }
  }
  printf("test_http_credential_header: ok\n");
  return 0;
}
