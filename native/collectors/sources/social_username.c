/* collectors/osint/sources/social_username.c — SOCIAL_USERNAME.
 *
 * Single username-pivot service, fusing the former SHERLOCK_SEARCH,
 * SOCIAL_ANALYZER (Maigret), SOCIAL_INTEL and the per-platform deep lookups
 * (REDDIT/TWITTER/FACEBOOK/INSTAGRAM/LINKEDIN_LOOKUP), and (2026-12-23) the
 * Bluesky and Mastodon account searches, which stay registered rows of their
 * own (BLUESKY_ACTOR_SEARCH, MASTODON_ACCOUNT_SEARCH) hidden from the menu as
 * members of the hosted family of the same id. On-demand; ctx->entity =
 * a username/handle. Each constituent keeps its own probing/detection and is
 * invoked via social_fuse.h; each profile row's remote_key is its profile URL
 * ("profile:<profile_url>"), unique across the fused probes. Honest-empty
 * when nothing is confirmed. */
#include "source.h"
#include "social_fuse.h"
#include "core/source_family.h"
#include "lib/jocore.h"

static int run(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return 0;
  /* jo_acc: a leg's -1 is counted as a failure, never subtracted from the
   * others' rows; the run fails only when something failed and nothing was
   * stored (a refused leg is not "no profiles"). */
  int t = 0, failed = 0;
  jo_acc(jo_social_intel_run(ctx, sink), &t, &failed);      /* GitHub/Reddit/Keybase */
  jo_acc(jo_social_platforms_run(ctx, sink), &t, &failed);  /* Reddit/Twitter/FB/IG/LinkedIn deep */
  jo_acc(jo_sherlock_run(ctx, sink), &t, &failed);          /* 495-site presence (soft-404 aware) */
  jo_acc(jo_maigret_run(ctx, sink), &t, &failed);           /* Maigret site DB presence */
  /* Bluesky + Mastodon account search (owner, 2026-12-23): the two registered
   * rows BLUESKY_ACTOR_SEARCH and MASTODON_ACCOUNT_SEARCH, each through its
   * own run(), via the hosted family "SOCIAL_USERNAME" (core/source_family.c).
   * Their records keep sub_source_id = the member; the fan-out files one
   * notice with answered/failed member counts. Last, so the legs above file
   * their status notices first. */
  {
    int recs = 0;
    int rc = platform_family_fanout(ctx, sink, "SOCIAL_USERNAME", &recs);
    jo_acc(rc < 0 ? -1 : recs, &t, &failed);
  }
  if (failed && t == 0) return -1;
  /* run() must return 0 for success — core/scheduler.c does
   *   status = rc == 0 ? "ok" : "error"
   * and feeds that to anomaly_detect(). Returning the emitted count made every
   * successful run (91 real profile rows for `torvalds`) log as an error and
   * walk the source toward quarantine. Only a negative is a failure. */
  return t >= 0 ? 0 : -1;
}

static const source_def social_username_def = {
  .id = "SOCIAL_USERNAME", .collector = "osint_" "social",
  .name = "Username OSINT", .name_ja = "ユーザー名OSINT",
  .update_interval_sec = 0, .run = run,
  .category = "social", .type = "api",
  .url = "internal://osint/social-username",
  .description = "Username pivot: cross-platform profiles (GitHub/Reddit/Keybase/Twitter/…) + presence enumeration across the Sherlock (495) and Maigret site databases + Bluesky and Mastodon account search.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(social_username_def)
