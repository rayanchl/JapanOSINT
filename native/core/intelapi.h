/* core/intelapi.h — port of intelStore.rowToItem + buildProvenance for the
 * /api/intel routes. JSON built with cJSON in the EXACT Node key order and
 * printed unformatted (== JSON.stringify; proven byte-equal in P5). */
#ifndef JO_INTELAPI_H
#define JO_INTELAPI_H
#include "db.h"
#include "../third_party/cJSON.h"

/* THE item row: the column list every item endpoint selects, and the one
 * builder that turns a stepped row into item JSON (rowToItem; list shape
 * when full == 0, detail shape when full == 1). Exported so a second surface
 * that ranks intel_items — /api/intel/semantic, sort=hybrid, /similar,
 * /related (semsearchapi.c) — renders the SAME object rather than a copy that
 * drifts (that copy existed and had already lost cluster_id). A caller may
 * append its own columns after these INTELAPI_ITEM_NCOLS; the builder reads
 * 0..INTELAPI_ITEM_NCOLS-1 only. */
#define INTELAPI_ITEM_COLS \
  "uid,source_id,title,body,summary,link,author,language," \
  "published_at,fetched_at,tags,properties,keywords,lat,lon,geom_source," \
  "geom_at,record_type,sub_source_id,cluster_id,story_id,novelty"
/* How many columns INTELAPI_ITEM_COLS selects: a caller appending its own
 * columns reads them from this index on, never from a literal — story_id and
 * novelty were added at the end (2026-11-07: the story hook assigned them and
 * no route returned them) and two callers read a hard-coded index 20. */
#define INTELAPI_ITEM_NCOLS 22
cJSON *intelapi_row_to_item(sqlite3_stmt *s, int full);

/* GET /api/intel/items/:uid body. Returns malloc'd `{"data":{...}}` (200) or
 * NULL if the uid doesn't exist (caller → 404 {"error":"not_found"}).
 *
 * TENANCY. `tenant` NULL or "" means UNSCOPED and is a deliberate contract, not
 * an oversight: three of the four callers hold a row they have already
 * authorised by other means — alert_deliver.c renders an item for the delivery
 * worker, which has no auth_user at all; nearapi.c already selected the uid
 * with this very predicate before rendering it; casesapi.c resolves a ref off a
 * case row it fetched tenant-scoped. Only a request that arrives with a caller
 * identity can pass a tenant, and for it `tenant` is matched as
 * `tenant_id IN (?,'legacy')` — see the note on intel_items_query::tenant. */
char *intelapi_item_by_uid_tenant(db_handle *db, const char *uid,
                                  const char *tenant);
char *intelapi_item_by_uid(db_handle *db, const char *uid);

/* GET /api/intel/items filter set — faithful port of intelStore.listItems({})
 * args. All optional (NULL = not applied); limit<=0 → 50 (clamped 1..200).
 * `cursor` = base64url JSON {"p":pub_or_fetched,"u":uid} keyset token. */
typedef struct {
  const char *source;          /* intel_items.source_id = ?               */
  const char *q;               /* FTS over intel_items_fts (fts_query_expr)*/
  const char *q_alt;           /* second query OR'd with q — the client's
                                * translated counterpart of `q` (?qAlt=).
                                * Ignored unless `q` is also set.          */
  const char *lang;            /* intel_items.language = ?                 */
  const char *since;           /* COALESCE(published_at,fetched_at) >= ?   */
  const char *until;           /* COALESCE(published_at,fetched_at) <= ?   */
  const char *tag;             /* json_each(tags).value = ?                */
  const char *record_type;     /* intel_items.record_type = ?             */
  const char *sub_source_id;   /* intel_items.sub_source_id = ?           */
  const char *has_geom;        /* "yes" → lat NOT NULL; "no" → lat NULL    */
  const char *cursor;          /* base64url {"p":..,"u":..} keyset page    */
  /* Active tenant_ctx.tenant_id, or NULL/"" for an unscoped read.
   *
   * Matched as `tenant_id IN (?,'legacy')`, NOT as `tenant_id IS NULL OR
   * tenant_id=?`: schema.sql declares intel_items.tenant_id NOT NULL DEFAULT
   * 'legacy', so the shared pre-tenancy corpus is the literal string 'legacy'
   * and the IS NULL form (correct for `entities`, whose column IS nullable)
   * would match no row on this table at all. exportapi.c:461 and nearapi.c:162
   * spell it the same way over the same table. The 'legacy' half is narrowed
   * by INTEL_ATTR_VISIBLE (core/intel_attr.h): a shared row another
   * workspace's search produced is not offered to this one. */
  const char *tenant;
  int         limit;
  /* ?sort= — NULL/"date" is the default and unchanged: newest first, keyset on
   * (published_at??fetched_at, uid). "relevance" orders by FTS5 bm25() with
   * title/summary/keywords/tags boosted and keys the cursor on (rank, uid);
   * "trust" takes the top JO_RERANK_WINDOW hits by bm25 and reranks them in C
   * by bm25 x f(source reliability) x recency decay, paging by offset over
   * that bounded window and stating the bound in meta.rerank. Both text sorts
   * REQUIRE q; without it the call answers a 400 envelope (status via
   * intelapi_list_items_st). Unknown values are a 400 too, never silently
   * "date" — a client that asked for ranking must not get a feed in reply. */
  const char *sort;
  /* ?total=1 — run the capped COUNT(*) and fill page.total (exact when below
   * JO_TOTAL_CAP, else page.total_gte). Off by default: the count is a second
   * full scan of the filter and the web feed does not render it. */
  int         want_total;
  /* ?collapse=1 — fold rows sharing a non-null cluster_id (simhash.c) onto the
   * best-ranked one within the page; meta.collapsed says how many were hidden.
   * The cursor still belongs to the underlying scan, so paging stays lossless. */
  int         collapse;
} intel_items_query;

/* GET /api/intel/items — malloc'd envelope {data,page,meta}. A query with
 * only limit set (all filters NULL) is byte-identical to the old behaviour.
 *
 * intelapi_list_items_st() also reports the HTTP status the body deserves:
 * 200, or 400 with an {"error":…,"detail":…} body for a request that cannot
 * be honoured as asked (sort=relevance without q, an unknown sort). The
 * status-less form returns the same body for the 400 case — the error is
 * in-band either way, only the status line is lost. NULL = server error. */
char *intelapi_list_items_st(db_handle *db, const intel_items_query *q,
                             int *status);
char *intelapi_list_items(db_handle *db, const intel_items_query *q);

/* The FTS5 MATCH expression for a typed `q` and its optional translated
 * counterpart `q_alt` (?qAlt=): each sanitised by fts_query_expr() and OR'd
 * when both survive and differ. malloc'd, or NULL when neither yields a
 * searchable token — NULL means "no text filter", which the caller must
 * DISCLOSE (meta.q_applied=false), never treat as "match nothing".
 *
 * One copy for every surface that filters intel_items by text: the feed above
 * and the ?near= proximity mode (nearapi.c) build the same expression, so the
 * same words find the same rows in both. */
char *intelapi_fts_match(const char *q, const char *q_alt);

/* The structured filters of `Q` (tenant, source, since, until, lang, tag,
 * record_type, sub_source_id, has_geom) as " AND …" fragments over
 * table-qualified intel_items columns, written into wbuf, with their text
 * binds in bnd[0..ret) in SQL order. q/q_alt/cursor/sort are not included. */
int intelapi_where(const intel_items_query *Q, char *wbuf, size_t cap,
                   const char **bnd, int maxb);

/* The first k uids sort=relevance would list for Q (bm25 order, all of Q's
 * filters). Returns the count (*out malloc'd, each uid malloc'd), or -1 when
 * q yields no searchable token or the query fails. */
int intelapi_relevance_uids(db_handle *db, const intel_items_query *Q, int k,
                            char ***out);

/* GET /api/sources — malloc'd JSON array of all `sources` rows. */
char *api_sources_list(db_handle *db);
/* Bounded: {data,page:{limit,offset,total,has_more}}; limit<=0 = the bare array. */
char *api_sources_list_page(db_handle *db, int limit, int offset);

/* GET /api/intel/sources — malloc'd envelope {data,meta}: registry joined
 * with per-source intel_items aggregates, ttl + is_intel, freshness-sorted.
 *
 * Each row also carries `parent_id`: non-null only on the camera discovery
 * channels (registry layer "cameras"), whose item counts are rolled up into
 * the `camera-discovery` row they belong to. See the rollup comment in
 * intelapi.c — without it the parent reports 0 items next to a dozen sibling
 * rows that are in fact its own channels. */
char *intelapi_intel_sources(db_handle *db);

/* The same payload, bounded. `limit <= 0` with `summary_only == 0` is exactly
 * intelapi_intel_sources() — the full list, which is still the default.
 *
 *   limit > 0        one page of data[], from `offset`, after the usual sort
 *   summary_only     `meta` only; data[] empty and meta.note says why
 *
 * `meta` always carries total / shown / offset / limit / truncated / note, so
 * a page can never be mistaken for the whole list. `total` counts every
 * source regardless of the window. */
char *intelapi_intel_sources_view(db_handle *db, int limit, int offset,
                                  int summary_only);

/* intelCatalog.js INTEL_SOURCE_SET membership — the source ids that emit
 * kind:'intel'. 0 for NULL.
 *
 * Defined ONCE, in intelapi.c. statusapi.c used to carry a byte-identical
 * 34-entry copy appended to its STRIP_LAYER_IDS array (Node imported the same
 * set into both modules, and the port copied it twice). Two copies meant two
 * places to update, and both had already drifted the same way: three of the
 * ids — boj-stats, jcg-navarea, nict-atlas — name collectors that were deleted
 * in the 66-source removal sweep and no longer exist in either registry. */
int intelapi_is_intel_id(const char *id);

#endif
