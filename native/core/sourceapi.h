/* core/sourceapi.h — the source pages' API: one source in full, the
 * registry searched and paged on the server, and the registry grouped by
 * collector.
 *
 * Why this exists beside statusapi.c and intelapi.c. Both of those serve the
 * WHOLE registry in one body (20 MB / 8 s for /api/status) and neither says
 * which engine runs a source, how it fetches and parses, what shape of record
 * it stores, or which collector it belongs to — the facts the source pages
 * are for. Every builder here is a DB read plus the in-memory registry; the
 * HTTP layer runs them on a worker thread and caches the body
 * (core/httpd.c), the same way the fleet routes are served.
 *
 * Every number is measured or null. A bounded list says how much of how many
 * it shows. Nothing here invents a value for a source that never ran. */
#ifndef JO_SOURCEAPI_H
#define JO_SOURCEAPI_H
#include "db.h"

/* GET /api/sources/:id/detail — malloc'd JSON, or NULL when no source has
 * that id (the caller answers 404). */
char *sourceapi_detail(db_handle *db, const char *id);

/* The same page for one reader. Its row-level reads (record types, languages,
 * field inventory, bbox, the verbatim notices) and its `health` see: every
 * row for a platform operator (`op`); for a workspace member, its own rows
 * plus the shared rows no other workspace's search produced
 * (INTEL_ATTR_VISIBLE, core/intel_attr.h); with no workspace (`tenant` NULL
 * or ""), the shared corpus only. data.rows_scope says which. A notice a
 * search stored can name what was searched. sourceapi_detail() is the
 * no-workspace view (what the shared summary cache is built from). */
char *sourceapi_detail_scoped(db_handle *db, const char *id, const char *tenant,
                              int op);

/* The search / list parameters, parsed by the HTTP layer. Strings may be NULL
 * or "" (= no filter); `limit <= 0` means the default page (50, max 500). */
typedef struct {
  const char *q;          /* substring over id, name, name_ja, description,
                           * collector, fetch host (case-insensitive)       */
  const char *collector;  /* exact collector key                            */
  const char *group;      /* exact group key (grp_*): every collector whose
                           * parent in collectors.def is this group          */
  const char *category;   /* exact category                                 */
  const char *engine;     /* hpengine | vjson | vrss | vgeo | vcsv | rss |
                           * socrata | native                                */
  const char *kind;       /* pivot | scheduled | scheduled-pivot |
                           * unreachable | internal                          */
  const char *status;     /* online | degraded | offline | pending           */
  const char *health;     /* the SOURCE'S OWN answer to "does it work", from
                           * the engine's disclosure records rather than from
                           * the run status alone: ok | failing | gated |
                           * degraded | pending, plus the synthetic value
                           * "broken", which matches every state that is not
                           * ok — the one filter a reader wants when the
                           * question is "what is not working".              */
  const char *grade;      /* A..F, or "unrated"                              */
  const char *credkey;    /* a credential NAME (/api/keys): only the sources
                           * that need it. Declared (hpengine key_env, the
                           * credtab req/any rows) or recorded (a gated
                           * notice naming it). meta.credential says how many. */
  int         has_items;  /* 1 = only sources with stored items; 0 = all     */
  int         include_also; /* with `collector` or `group`: 1 = also the rows
                           * ALSO LISTED under it (core/also_listed.def; each
                           * carries also_listed:{collector,basis}), 2 = ONLY
                           * those; 0 = the own rows alone (default)         */
  const char *sort;       /* name (default) | id | items | fetched | grade |
                           * collector | interval                            */
  int         desc;       /* 1 = descending                                  */
  int         limit, offset;
  int         op;         /* 1 = a platform operator: `health` is read from
                           * every disclosure row. 0 (default) = from the
                           * shared corpus only ('legacy' rows no workspace's
                           * search produced, core/intel_attr.h): a failure
                           * note a search stored can name what was searched. */
} sourceapi_query;

/* GET /api/sources/search — {data, page, facets, meta}. Never NULL. */
char *sourceapi_search(db_handle *db, const sourceapi_query *q);

/* GET /api/sources/category-values — every category with its source count,
 * `q` substring filter, offset-paged: {data:[{key,count}], page, meta}. */
char *sourceapi_category_values(db_handle *db, const char *q, int limit, int offset);

/* GET /api/collectors — every collector key with its tallies. Never NULL. */
char *sourceapi_collectors(db_handle *db);
/* Same, with an optional case-insensitive substring filter `q` on the
 * collector key / label / label_ja (NULL or "" = every collector). The
 * `groups` block stays the whole fold; meta.total counts the rows shown and
 * meta.collectors_total the unfiltered count. */
char *sourceapi_collectors_q(db_handle *db, const char *q);

/* GET /api/collectors/:key — the collector's header, its id-prefix groups and
 * its sources (a search page restricted to the key, honouring q/limit/offset).
 * NULL when no registered source has that collector. */
char *sourceapi_collector(db_handle *db, const char *key, const sourceapi_query *q);

/* GET /api/sources/:id/summary — the small-model summary of a source, built
 * ONLY from the measured facts sourceapi_detail() reports, cached in the
 * source_summary table by (id, data fingerprint, model). `refresh` ignores
 * the cache. Returns {summary, result_type, caveats[], model, facts_used,
 * generated_at, cached} or, when the model cannot be reached or answers
 * nothing usable, {error: <llm status code>, facts: {...}} — never a summary
 * that was not generated. NULL only when the id is unknown. */
char *sourceapi_summary(db_handle *db, const char *id, int refresh);

#endif
