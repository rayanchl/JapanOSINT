/* core/entity_fusion.h — one entity, one feature: the serve-time fusion of
 * records several sources report about the same aircraft, ship, port, camera…
 *
 * The rules are DATA, in core/fusion_keys.def (read its header): a layer is
 * fused only when its data_type has a row there, and two records fuse only on
 * a key that row declares — an id class, a URL, or (static layers only) an
 * equal name within a declared distance. Event layers have no row and are
 * served exactly as stored.
 *
 * Fusion is a VIEW. Nothing here writes: core/dataapi.c builds the grouping
 * over the rows a layer serves, caches it (it is the expensive part), and
 * serves each group as one Feature whose top level is one member's feature —
 * the freshest fix for moving things, the first-stored member otherwise — and
 * which carries, beside it:
 *
 *   sources        distinct source ids of the members
 *   fused_count    how many stored records the feature stands for
 *   fusion_basis   "id" | "url" | "proximity+name" (comma-joined when a group
 *                  was linked by more than one kind of key)
 *   fusion_keys    the declared key values the members share ("icao24=8744f6")
 *   position_from  {uid, source_id, at, rule}: which member's point is shown
 *   conflicts      {property: [{source_id, uid, value}, …]} for every property
 *                  on which the sources' latest records DISAGREE — kept side by
 *                  side, never resolved silently
 *   members        every member's uid, source_id, record_type, fetched_at,
 *                  published_at, geometry and full properties (rule 2)
 *
 * A record that matched nothing is served unchanged (no added keys). */
#ifndef JO_ENTITY_FUSION_H
#define JO_ENTITY_FUSION_H

#include "../third_party/cJSON.h"

typedef struct fusion_rule {
  const char *data_type;
  const char *motion;       /* "moving" | "static"                           */
  const char *id_classes;   /* see fusion_keys.def                           */
  const char *url_keys;
  double      prox_m;
  const char *name_keys;
  const char *time_keys;
} fusion_rule;

/* The rule for a data_type / a curated layer id, or NULL (= not an entity
 * layer: serve as stored). */
const fusion_rule *fusion_rule_for_data_type(const char *data_type);
const fusion_rule *fusion_rule_for_layer(const char *layer_id);
int                fusion_rule_count(void);
const fusion_rule *fusion_rule_at(int i);

/* Basis bits, per group. */
#define FUSION_BASIS_ID    1
#define FUSION_BASIS_URL   2
#define FUSION_BASIS_PROX  4

/* One stored record as the grouper sees it. Fill it with fusion_row_fill()
 * (which owns the strings it allocates; free with fusion_row_clear()). */
typedef struct fusion_row {
  long long rowid;
  int       src;            /* interned source index (caller's numbering)    */
  double    lat, lon;
  int       has_pos;
  double    t;              /* fix time, epoch seconds; < 0 = unknown        */
  char     *name;           /* normalised, or NULL                           */
  char    **ids;  int nids; /* "class\x1fvalue" (scope `s` values prefixed
                             * with the source index)                        */
  char    **urls; int nurls;
} fusion_row;

/* Extract the declared keys of one record. `props` is its parsed properties,
 * `props_json` the same text (for the camera feed resolver; may be NULL),
 * `title` the row's title column (name fallback), `published_at`/`fetched_at`
 * the time fallbacks. */
void fusion_row_fill(fusion_row *r, const fusion_rule *rule, int src,
                     const char *source_id, const cJSON *props,
                     const char *props_json, const char *title,
                     const char *published_at, const char *fetched_at,
                     double lat, double lon, int has_pos);
void fusion_row_clear(fusion_row *r);

/* Group n rows (in serving order). On return group_of[i] is the index of the
 * FIRST row of row i's group (so a group is named by its earliest row) and
 * basis_of[i] (on the group's first row) is the OR of the bases that linked
 * it. Returns the number of groups, or -1 on allocation failure. */
int fusion_group(const fusion_rule *rule, const fusion_row *rows, int n,
                 int *group_of, unsigned char *basis_of);

/* Merge `n` member Features (in serving order; each a full Feature, borrowed)
 * into one new Feature per the rule. n == 1 returns a plain duplicate.
 * `basis` is the group's basis bitmask. Caller owns the result. */
cJSON *fusion_merge(const fusion_rule *rule, cJSON *const *members, int n,
                    unsigned basis);

/* Name normalisation used for proximity matching (exposed for the tests):
 * ASCII lower-cased, ASCII punctuation/space dropped, other bytes kept.
 * Returns malloc'd text or NULL when nothing is left. */
char *fusion_norm_name(const char *s);

/* URL normalisation (exposed for the tests): scheme dropped, host
 * lower-cased, trailing '/' dropped, cache-buster query parameters
 * (t, ts, _, _t, time, timestamp, rand, random, r, nocache, cb, cachebuster,
 * v when numeric) removed. malloc'd, or NULL when not an http(s) URL. */
char *fusion_norm_url(const char *u);

#endif
