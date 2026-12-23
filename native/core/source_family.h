/* core/source_family.h — PLATFORM FAMILIES: one service per platform.
 *
 * WHY THIS EXISTS. Batches author one row per HOST, so a platform that many
 * institutions run (WEKO3 on 158 JAIRO Cloud tenants, DSpace 7 on 23
 * university repositories, CKAN on 46 open-data portals, …) arrives in the
 * registry as that many independent entity pivots. The router could not tell
 * them apart from distinct services: a person search on 2026-12-06 put eight
 * WEKO tenants and a Kenyan DSpace repository on the LLM's menu, each was
 * dispatched on its own, each drew its own red row in the run view, and the
 * 60-slot menu had that much less room for services that answer a different
 * question.
 *
 * WHAT A FAMILY IS. A registered entity pivot (collector "osint_platform")
 * whose run() fans out to its MEMBERS — every hpengine pivot whose URL
 * template matches the family's pattern. Membership is DERIVED from each
 * row's own declaration, never listed by id, so a tenant added by a future
 * batch joins its family without anyone editing this file.
 *
 *   - Members stay registered, keep their ids and stay runnable by id
 *     (POST …/run, --dispatch, operator calls). Nothing stored under a member
 *     id is orphaned.
 *   - Members are NOT offered to the router: service_vec maps a member hit to
 *     its family and dedupes, and the registry-order catalogue skips them. So
 *     a query that matches "Konan University repository" well routes to the
 *     WEKO3 family instead of disappearing.
 *   - Records a family run stores are filed under the FAMILY id, with
 *     sub_source_id = the member id and the member id folded into the uid's
 *     key, so two tenants' record #123 never collide.
 *
 * INDEX FIRST. A family may name a national index to ask before fanning out
 * (SF_INDEX_CINII_IRDB for WEKO3: CiNii Research's OpenSearch restricted to
 * dataSourceType=IRDB, the harvest of every Japanese institutional
 * repository). A clean zero means no member is asked. Records that EVERY
 * map to a member repository (directly or through a resolved handle) mean
 * only those members are asked; anything else — a record naming no member,
 * an answer that could not be read, more records than one run reads — means
 * every member is asked. See platform_families.c's header for the
 * measurement behind it. The decision is stated in a status notice on every
 * run, and JO_FAMILY_INDEX_FIRST=0 turns the index off. */
#ifndef JO_SOURCE_FAMILY_H
#define JO_SOURCE_FAMILY_H

#include "../source.h"

typedef enum {
  SF_INDEX_NONE = 0,
  SF_INDEX_CINII_IRDB,          /* CiNii Research OpenSearch, dataSourceType=IRDB */
} sf_index;

/* Which members a run asks. ALL: every member (after the index gate).
 * SUFFIX: only the members whose hp_source.entity_suffix covers the entity
 * (hp_entity_has_suffix) — a TLD registry's RDAP server answers for its own
 * TLD and nothing else, so a domain goes to the one server that holds it, not
 * to every registry. A SUFFIX family's members must declare a suffix: a row
 * matching the pattern without one is not a member. */
typedef enum {
  SF_SELECT_ALL = 0,
  SF_SELECT_SUFFIX,
} sf_select;

typedef struct {
  const char *id;               /* the family's own registered source id      */
  const char *platform;         /* short platform word: "weko3", "ckan", …    */
  const char *name, *name_ja;
  const char *category;
  /* fnmatch(3) pattern (flags 0) over the member URL template with its scheme
   * removed: "host/path?query". `?` is written `[?]`. */
  const char *pattern;
  /* Optional fnmatch pattern over the same string: a URL it matches is NOT a
   * member even when `pattern` matches (a shape another platform shares). */
  const char *exclude;
  const char *description;
  const char *accepts;          /* entity types, as source_def.accepts        */
  sf_index index;
  sf_select select;
  int workers;                  /* fan-out concurrency; 0 → 6                 */
  /* FUSED TWINS: an explicit, NULL-terminated list of member ids, used
   * instead of `pattern`. For rows that call the SAME endpoint (same method,
   * URL and body) and differ only in what they read from the answer — the
   * owner's decision of 2026-12-07 was to fuse them into one service rather
   * than retire either. Listed by id because a twin is a fact measured about
   * two rows, not a platform shape a future row could share. An id that is
   * not a registered hpengine pivot is skipped and fails the unit test. */
  const char *const *member_ids;
  /* HOSTED: the family's id is NOT registered by platform_families.c but by a
   * hand-written collector that runs legs of its own and, as one of them,
   * fans out to the listed `member_ids` through platform_family_fanout()
   * (the same fan-out, labelling and member-count notice a family row gets).
   * Owner's request of 2026-12-23: Bluesky and Mastodon account search are
   * part of SOCIAL_USERNAME's run, not services of their own. A hosted
   * family's named members may be hand-written entity pivots (any engine),
   * since the fan-out runs each through its own registered run(). Members
   * are hidden from the menu exactly as every other family's are. */
  int hosted;
} source_family;

/* The members of `f` a run with `entity` asks, into out[0..cap): every
 * member for SF_SELECT_ALL, the members whose entity_suffix covers the entity
 * for SF_SELECT_SUFFIX. Returns the count (0: none serves the entity). */
int source_family_select(const source_family *f, const char *entity,
                         const char **out, int cap);

/* Every family, in declaration order. */
int                  source_family_count(void);
const source_family *source_family_at(int i);
/* The family registered under `id`, or NULL. */
const source_family *source_family_get(const char *id);
/* The family `source_id` is a MEMBER of, or NULL (not a member, unknown id,
 * or a family itself). O(1) after the first call, which scans the registry
 * once (the registry is frozen first). */
const source_family *source_family_of(const char *source_id);
/* The member ids of `f`, registry order, borrowed for the process lifetime. */
int source_family_members(const source_family *f, const char *const **ids);
/* 1 when `url` (a member URL template, scheme included) matches f's pattern.
 * Exposed for the test and for tools. */
int source_family_url_matches(const source_family *f, const char *url);

/* Run family `family_id`'s fan-out for ctx->entity into `sink` (defined in
 * collectors/sources/platform_families.c): every selected member through its
 * own run(), records labelled sub_source_id = member, one family notice with
 * the member counts. Returns what a family row's run() returns (0, or -1 when
 * nothing was stored and nothing answered); *records_out, when given, gets the
 * number of non-notice records the members stored. For a HOSTED family's host
 * collector; a registered family row runs the same code. */
int platform_family_fanout(const source_ctx *ctx, intel_sink *sink,
                           const char *family_id, int *records_out);

#endif
