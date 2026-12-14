/* collectors/sources/_opensky_auth.inc — the ONE OpenSky OAuth2 token request.
 *
 * OpenSky withdrew anonymous REST access; a client-credentials token from its
 * Keycloak realm is what states/all now wants. flight-adsb (Japan bbox) and
 * world-aircraft (worldwide) both need it, so the request lives here once
 * rather than as two copies of the same endpoint (lint-sources dup-endpoint).
 * Credentials come from OPENSKY_CLIENT_ID / OPENSKY_CLIENT_SECRET via
 * jo_getenv and are form-encoded. NULL when either is unset or the token
 * request fails (feed_last_json_status() says why). Caller frees. */
#ifndef JO_OPENSKY_AUTH_INC
#define JO_OPENSKY_AUTH_INC
#include "lib/feedlib.h"
#include "lib/jocore.h"
#include <stdlib.h>
#include <string.h>

static char *opensky_oauth_token(const source_ctx *ctx) {
  const char *cid = jo_getenv("OPENSKY_CLIENT_ID");
  const char *csec = jo_getenv("OPENSKY_CLIENT_SECRET");
  if (!cid || !*cid || !csec || !*csec) return NULL;
  char *ecid = jo_urlencode(cid), *esec = jo_urlencode(csec);
  if (!ecid || !esec) { free(ecid); free(esec); return NULL; }
  size_t n = strlen(ecid) + strlen(esec) + 80;
  char *body = malloc(n);
  if (!body) { free(ecid); free(esec); return NULL; }
  snprintf(body, n, "grant_type=client_credentials&client_id=%s&client_secret=%s", ecid, esec);
  free(ecid); free(esec);
  const char *hdrs[] = { "Content-Type: application/x-www-form-urlencoded", NULL };
  cJSON *j = feed_post_json(ctx->http,
    "https://auth.opensky-network.org/auth/realms/opensky-network/protocol/openid-connect/token",
    body, hdrs, 15000);
  free(body);
  if (!j) return NULL;
  cJSON *at = cJSON_GetObjectItem(j, "access_token");
  char *tok = (at && cJSON_IsString(at) && at->valuestring[0]) ? strdup(at->valuestring) : NULL;
  cJSON_Delete(j);
  return tok;
}

#endif
