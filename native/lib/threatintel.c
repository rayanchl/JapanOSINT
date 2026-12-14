/* lib/threatintel.c — port of threatIntelCollectorFactory.js. See header. */
#include "threatintel.h"
#include "geojson.h"
#include "jocore.h"                /* jo_env — the one credential reader */
#include "_credential_notice.inc"   /* jo_needs_credential — see the gate below */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* ── abuse.ch Auth-Key (see header for the measured 401/200 split) ──────── */
/* Resolved on EVERY call, into a thread-local buffer. Never cached: the key
 * comes through jo_getenv(), whose per-thread resolver may hand a workspace
 * its own saved key, and a process-wide copy would show one workspace's key
 * to every later run (and keep "no key" for the life of the process after a
 * key is saved). The returned pointer is valid until this thread's next call. */
static __thread char g_abusech_hdr[160];

const char *abusech_auth_header(void) {
  /* Same variable the existing key-gated abuse.ch collectors already use
   * (urlhaus-jp, threatfox-jp via threatintel_collect; threatfeeds-world and
   * HASH_LOOKUP inline). One credential, one spelling (plus the legacy alias). */
  /* The canonical name; jo_getenv() resolves the legacy spellings
   * (ABUSE_CH_AUTH_KEY, THREATFOX_AUTH_KEY, ...) as aliases (lib/joenv.c). */
  const char *k = jo_env("ABUSECH_AUTH_KEY");
  if (!k) return NULL;
  /* Truncation would send a corrupt key and get a confusing 401, so refuse
   * rather than half-send it. */
  int n = snprintf(g_abusech_hdr, sizeof g_abusech_hdr, "Auth-Key: %s", k);
  if (n <= 0 || (size_t)n >= sizeof g_abusech_hdr) {
    fprintf(stderr, "[abuse.ch] ABUSECH_AUTH_KEY too long (%d bytes); ignored\n", n);
    g_abusech_hdr[0] = 0;
    return NULL;
  }
  return g_abusech_hdr;
}

int threatintel_collect(const source_ctx *ctx, intel_sink *sink,
                         const char *env_key, const char *const *fallbacks,
                         ti_run run, void *ud) {
  if (!run) return -1;

  const char *key = NULL;
  if (env_key) {
    const char *v = jo_getenv(env_key);
    if (v && *v) key = v;
    for (int i = 0; !key && fallbacks && fallbacks[i]; i++) {
      v = jo_getenv(fallbacks[i]);
      if (v && *v) key = v;
    }
    if (!key) {
      /* NOT a bare `return 0`. This gate covers the whole abuse.ch / threat
       * feed family — roughly eighteen registered collectors — and each of
       * them used to degrade to a log line plus success, which reads
       * downstream as "ran, spent a request, found nothing": fetch_log
       * status='ok' records=0, /api/status green, nothing for anomaly triage
       * to catch. That is the invisible-nothing house rule 1 names, and at
       * this call site it was eighteen sources at once rather than one.
       *
       * jo_needs_credential() emits the tree's single status-notice shape
       * (record_type "collector-status-notice", constant remote_key so the
       * sink upserts one row however long the source stays unconfigured, no
       * observation of any kind in it) and still returns 0, because "gated"
       * is a state and not a run failure — returning -1 would open a
       * collector_anomaly on every tick and bury real breakages.
       *
       * The helper lives under collectors/sources/ because that is where its
       * twelve other callers are; `-iquote collectors/sources` is in CFLAGS so
       * it resolves from here. It is header-only and static inline, so there is
       * one definition of the shape and no link-order question. */
      return jo_needs_credential(sink, ctx->source_id, ctx->source_id,
                                 (const char *[]){ env_key, NULL }, NULL,
                                 "set the key in .env; see docs/ for the "
                                 "provider's free-tier signup");
    }
  }

  cJSON *features = run(key, ctx, ud);
  /* NULL (or not an array) is the fetcher's FAILURE: every one of the ~18
   * callers returns NULL on a refused/non-2xx/unparseable answer and an
   * array — empty when nothing matched — on success. This returned 0, so a
   * 401, a 5xx or an HTML wall read as "ran and found nothing" (rule 1). A
   * fetcher whose upstream states "no results" must hand back an empty
   * array, not NULL. */
  if (!features || !cJSON_IsArray(features)) {  /* JS "<id>_error" */
    if (features) cJSON_Delete(features);
    fprintf(stderr, "[threatintel] %s fetch failed: no features document\n",
            ctx->source_id);
    return -1;
  }
  int n = geojson_emit_features(sink, ctx->source_id, features);
  cJSON_Delete(features);
  fprintf(stderr, "[threatintel] %s emitted %d\n", ctx->source_id, n);
  return n;
}
