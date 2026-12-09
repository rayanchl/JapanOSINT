/* collectors/osint/sources/legal_records.c — legal/court-record OSINT, ported
 * from OSINTsaas court_records.c onto the JapanOSINT source ABI.
 *
 *   LEGAL_SEARCH      — general case-law / court opinions mentioning the entity
 *   BANKRUPTCY_SEARCH — court records narrowed with a bankruptcy term
 *   CRIMINAL_RECORDS  — court records / opinions mentioning the name
 *
 * Backed by CourtListener (free; optional COURTLISTENER_API_KEY raises limits).
 * The OSINTsaas tool also lists many anti-bot government portals + paid
 * UniCourt — not ported (would be bare links / paywalled). Honest-empty on no
 * match. CourtListener is US case law; results are court cases referencing the
 * query, surfaced verbatim — never fabricated. */
#include "lib/jocore.h"
#include "source.h"
#include "core/httpclient.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* FOLDED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). This file's
 * courtlistener() was a third copy of the opinion search
 * COURTLISTENER_OPINIONS (sanc_courtlistener_opinions.c) and COURTLISTENER
 * (us_world.c) send. It returned 0 on any failure — CourtListener now answers
 * this container's anonymous requests with a 405 "Human Verification" page,
 * so all three rows here reported "no court records" for every name (measured
 * that day: hosts_ok=0, error=no_data) — and LEGAL_SEARCH and CRIMINAL_RECORDS
 * sent byte-identical requests. All three rows stay registered (rule 1b) and
 * run COURTLISTENER_OPINIONS' implementation, which returns -1 on a refusal
 * and stores the docket number, citations and precedential status this copy
 * dropped. CRIMINAL_RECORDS is what its description says: opinions that name
 * the person, not a criminal-records register. */
int jo_courtlistener_opinions(const source_ctx *ctx, intel_sink *sink,
                              const char *svc, const char *query);  /* sanc_courtlistener_opinions.c */

/* run() is a STATUS code, not a row count: core/scheduler.c does
 * `status = rc == 0 ? "ok" : "error"`, so returning the emitted count marked
 * every successful search as an errored run and fed the anomaly detector. */
static int run_legal(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return 0;
  return jo_courtlistener_opinions(ctx, sink, "LEGAL_SEARCH", ctx->entity);
}
static int run_bankruptcy(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return 0;
  char q[300]; snprintf(q, sizeof q, "%s bankruptcy", ctx->entity);
  return jo_courtlistener_opinions(ctx, sink, "BANKRUPTCY_SEARCH", q);
}
static int run_criminal(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return 0;
  return jo_courtlistener_opinions(ctx, sink, "CRIMINAL_RECORDS", ctx->entity);
}

static const source_def legal_def = {
  .id = "LEGAL_SEARCH", .collector = "osint_" "investigation", .name = "Legal Search", .run = run_legal,
  .category = "investigation", .type = "api", .url = "https://www.courtlistener.com/",
  .description = "Court opinions / case law mentioning the entity (CourtListener, free).",
  .free_tier = 1,
};
REGISTER_SOURCE(legal_def)

static const source_def bankruptcy_def = {
  .id = "BANKRUPTCY_SEARCH", .collector = "osint_" "investigation", .name = "Bankruptcy Search", .run = run_bankruptcy,
  .category = "investigation", .type = "api", .url = "https://www.courtlistener.com/",
  .description = "Court records narrowed to bankruptcy proceedings (CourtListener, free).",
  .free_tier = 1,
};
REGISTER_SOURCE(bankruptcy_def)

static const source_def criminal_def = {
  .id = "CRIMINAL_RECORDS", .collector = "osint_" "investigation", .name = "Criminal/Court Records", .run = run_criminal,
  .category = "investigation", .type = "api", .url = "https://www.courtlistener.com/",
  .description = "US court cases / opinions referencing a name (CourtListener, free).",
  .free_tier = 1,
};
REGISTER_SOURCE(criminal_def)
