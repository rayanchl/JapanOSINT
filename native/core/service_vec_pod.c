/* core/service_vec_pod.c — builds the semantic service index off the request
 * path.
 *
 * WHY THIS EXISTS. service_vec_catalogue() used to build the index on demand,
 * inside the search request that first needed it. That is one embedding
 * request per 32 services, and it was measured on 2026-09-11 (twice, 273 s and
 * 280 s) for the 1,838 entity pivots against multilingual-e5-large on CPU.
 * A first search stalling for four and a half minutes is not a feature that
 * degrades gracefully — and a client that gives up mid-build leaves the work
 * for the next request to redo from the start.
 *
 * So the build moved here: a `_maint` pod like embed_pod.c, on the scheduler's
 * own threads, where taking minutes is normal and being cancelled is safe.
 * While it runs, routing falls back to registry order with the bound stated
 * in-band — the same documented fallback as an unconfigured server, not a
 * silent degradation.
 *
 * Inert unless JO_EMBED_URL is set, and cheap when there is nothing to do:
 * service_vec_build() returns immediately unless the registry signature, the
 * model or the embedding dimension changed, so a tick on a steady tree is one
 * meta read and one probe request.
 *
 * The interval is deliberately long. The only things that invalidate the index
 * are a registry change (which needs a rebuild of the binary, i.e. a restart)
 * and a model change under a running process; neither is a per-minute event,
 * and each tick that DOES rebuild costs several minutes of embedding server
 * time that the intel backfill pod also wants.
 */
#include "service_vec.h"
#include "source_category.h"
#include "embed_pod.h"
#include "db.h"
#include "../source.h"
#include "../lib/joenv.h"
#include "../lib/joclock.h"
#include <stdio.h>
#include <stdlib.h>

#define SVECPOD_SID "_svec_index"

static int run(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;                      /* the index is the output, not intel rows */
  if (!ctx || !ctx->db) return -1;
  /* Own connection, like every other pod that writes: a transaction belongs to
   * a connection, not a thread (core/db.h, "THE RULE"). */
  db_handle own;
  db_handle *db = db_worker_open(&own, ctx->db);
  /* Declared category labels need no embedding server: written every tick,
   * inert or not (core/source_category.h). Writes only what differs. */
  source_category_declare(db);
  source_entity_types_write(db);
  const char *sem = getenv("JO_ROUTE_SEMANTIC");
  if (!embed_base_url() || !*embed_base_url() ||          /* inert, announced */
      (sem && sem[0] == '0' && sem[1] == 0)) {            /* by service_vec */
    db_worker_close(&own);
    return 0;
  }
  /* A FRESH INDEX IS BUILT IN PASSES BACK TO BACK, not one pass per tick.
   *
   * One pass embeds at most JO_SVEC_MAX_PER_RUN cards, pivots first. At the
   * 9-15 s per 40 cards measured on 2026-12-12 a pass at the then default of
   * 4,096 was 15-25 minutes, after which the pod used to sleep out its 900 s
   * interval before the next pass. 259,121 cards needed 64 such passes, so
   * the idle gaps added most of a day on top of the embedding time (the
   * routing menu itself, the PIVOT kind, is ready once the pivots are, and
   * service_vec.c records each kind's readiness as it completes).
   *
   * Since 2026-12-22 the default is 12,288 (owner's decision), so the 11,561
   * pivots of batch 94 settle in ONE pass: about 45-75 minutes at the same
   * rate, ~3x the old pass, and uninterruptible, since the cancel check below
   * runs between passes. JO_SVEC_MAX_PER_RUN=4096 restores the old pass; see
   * service_vec.c. So while the index is incomplete the pod runs
   * the next pass at once, for up to $JO_SVEC_RUN_SEC (default 3600; 0 = one
   * pass per tick, the old behaviour), and stops early on cancel, on a failed
   * pass, or on a pass that indexed nothing new. Each pass is the same
   * resumable unit as before, so a stop loses nothing. */
  long run_sec = jo_env_long("JO_SVEC_RUN_SEC", 3600, 0, 86400);
  long long t0 = jo_mono_ms();
  int n = -1, prev = -1, passes = 0, ready = 0;
  for (;;) {
    n = service_vec_build(db);
    passes++;
    if (n < 0) break;
    if ((ready = service_vec_ready_all(db, NULL, 0)) != 0) break;
    if (n <= prev) break;                      /* no progress: the server or the budget */
    prev = n;
    if (ctx->cancel && *ctx->cancel) break;
    if (jo_mono_ms() - t0 >= run_sec * 1000LL) break;
  }
  if (n >= 0 && !ready)
    fprintf(stderr, "[svec] index incomplete after %d pass(es) in %lld s: %d card(s) "
                    "indexed so far; the build continues next tick\n",
            passes, (jo_mono_ms() - t0) / 1000, n);
  /* Derived labels read the finished index; a no-op unless it changed. */
  if (n >= 0) source_category_derive(db);
  db_worker_close(&own);
  if (n < 0) return -1;            /* reason already recorded in meta + stderr */
  return 0;
}

static const source_def svec_pod_def = {
  .id = SVECPOD_SID, .collector = "_maint", .kind = SOURCE_KIND_POD,
  .name = "Semantic Service Index",
  .name_ja = "サービス意味検索インデックス",
  .description = "Builds the sqlite-vec + fts5 index behind semantic service "
                 "routing, off the search request path, and the canonical "
                 "category labels derived from it. Inert unless JO_EMBED_URL "
                 "is set (declared category labels are written regardless).",
  .url = "internal://service-index",
  .update_interval_sec = 900, .run = run,
  .category = "maintenance" };
REGISTER_SOURCE(svec_pod_def)
