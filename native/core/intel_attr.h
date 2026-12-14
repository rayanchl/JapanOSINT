/* core/intel_attr.{c,h} — which workspace's search produced a SHARED row.
 *
 * WHY (audit 2026-12-12, "search-derived records leak across workspaces").
 * A pivot record a workspace's search stores goes into the shared corpus
 * (tenant_id 'legacy': its uid is source|key and is shared between tenants by
 * construction, core/pipeline.c). Every intel read admits 'legacy' rows to
 * every workspace, so user B in another workspace got user A's pivot records
 * from /api/intel/search, and A's extracted entity from /api/entities/search,
 * although the run itself was hidden from B: the subject of an investigation
 * leaked through the shared store.
 *
 * THE DESIGN. A row stays stored once (no per-tenant copies, no uid change),
 * and `intel_item_tenant(uid, tenant_id)` records every workspace whose search
 * stored or re-stored it. The read rule becomes:
 *
 *   a workspace sees its own rows, plus every 'legacy' row that NO search
 *   produced (the scheduled, shared corpus), plus every 'legacy' row a search
 *   of ITS OWN produced.
 *
 * That is INTEL_ATTR_VISIBLE() below, a drop-in for `tenant_id IN (?,'legacy')`
 * in the search routes. A platform operator keeps the unfiltered view.
 *
 * THE WRITER. intel_attr_bind() installs a TEMP trigger on ONE connection: the
 * search run's own (db_worker_open / db_attach), never the shared handle. Every
 * 'legacy' row that connection INSERTS, and every row it updates that a search
 * already produced (some attribution exists), is attributed to the run's
 * workspace in the same transaction as the row itself. A row the scheduler
 * stored carries no attribution and keeps none when a search's derived pivot
 * (same source, same uid) rewrites it: it stays in the shared corpus, visible
 * to every workspace. So there is no window
 * in which a search-derived row is visible as unattributed. Rows written with
 * a workspace's own key are already that workspace's (tenant_id = it) and are
 * not touched. The trigger reads the tenant from a TEMP table, so nothing is
 * spliced into SQL. intel_attr_unbind() removes both.
 *
 * WHAT IT DOES NOT DO. A row an unchanged re-fetch does not rewrite (core/
 * intel.c writes nothing for an unchanged row inside JO_LAST_SEEN_STEP_SEC)
 * fires no trigger, so a second workspace repeating the same search inside that
 * step is not attributed and does not see the row in the search routes: that
 * fails CLOSED (it still has the run's own result view). Rows stored before
 * this existed carry no attribution and stay shared. */
#ifndef JO_INTEL_ATTR_H
#define JO_INTEL_ATTR_H
#include "db.h"
#include <stddef.h>

/* CREATE TABLE IF NOT EXISTS intel_item_tenant. Idempotent. 0 / -1. */
int intel_attr_ensure(db_handle *db);

/* Record that `tenant`'s search produced `uid`. Idempotent. 0 / -1. A NULL,
 * empty, 'legacy' or 'platform' tenant is not a workspace: nothing is written,
 * 0 is returned. */
int intel_attr_add(db_handle *db, const char *uid, const char *tenant);

/* Attribute every 'legacy' row this CONNECTION writes from now on to
 * `tenant` (see above). Returns 1 bound, 0 nothing to bind (no workspace),
 * -1 failed (logged). Never call it on a handle another thread writes
 * through. A caller FAILS CLOSED on -1 for a workspace: it must not store
 * through that connection (an unattributed search row would be shown to
 * every workspace), core/pipeline.c. */
int intel_attr_bind(db_handle *db, const char *tenant);

/* 1 when `tenant` is a workspace whose search rows must be attributed (not
 * NULL, empty, 'legacy' or 'platform'). */
int intel_attr_is_workspace(const char *tenant);
void intel_attr_unbind(db_handle *db);

/* The read predicate. `col_tenant` and `col_uid` are the intel_items columns
 * as the query names them (e.g. "intel_items.tenant_id", "intel_items.uid"),
 * `param` the caller's tenant parameter (e.g. "?2"). Use in place of
 * `<col_tenant> IN (<param>,'legacy')`. String literals only: no caller value
 * is ever spliced. */
#define INTEL_ATTR_VISIBLE(col_tenant, col_uid, param)                        \
  "(" col_tenant " = " param " OR (" col_tenant " = 'legacy' AND ("          \
  "NOT EXISTS (SELECT 1 FROM intel_item_tenant iat WHERE iat.uid = " col_uid  \
  ") OR EXISTS (SELECT 1 FROM intel_item_tenant iat WHERE iat.uid = "         \
  col_uid " AND iat.tenant_id = " param "))))"

/* INTEL_ATTR_VISIBLE written at run time, for a query whose parameter is
 * numbered at run time (`?%d`) or is an %Q-quoted literal. `param` must be a
 * parameter marker or an already-quoted SQL literal, never raw caller text.
 * The same text as the macro, byte for byte (test_intel_attr_read pins it).
 * Returns the length written, or -1 when it does not fit. */
int intel_attr_visible_sql(char *buf, size_t cap, const char *col_tenant,
                           const char *col_uid, const char *param);

/* The entity side of the same rule. A SHARED entity (entities.tenant_id NULL)
 * is the extraction of the items that mention it, so it is as visible as they
 * are: shown when at least one mention's item is visible to `param` under
 * INTEL_ATTR_VISIBLE (or names no intel_items row at all: breach mentions and
 * pruned items carry no tenant-owned content), or when it has no mention.
 * Hidden when EVERY mention is in an item the caller cannot read: that entity
 * exists only because another workspace's search put it there. `col_eid` is
 * the entity id column as the query names it ("entities.entity_id"). Use it
 * beside, not instead of, the caller's `entities.tenant_id` predicate; it
 * concerns only rows whose tenant_id is NULL. `param` appears twice inside
 * INTEL_ATTR_VISIBLE: a numbered parameter (?N) binds once, an anonymous `?`
 * needs the value bound twice. */
#define INTEL_ATTR_ENTITY_MENTIONED(col_eid, param)                           \
  "(EXISTS (SELECT 1 FROM entity_mentions iam LEFT JOIN intel_items iai"      \
  " ON iai.uid = iam.item_uid WHERE iam.entity_id = " col_eid                 \
  " AND (iai.uid IS NULL OR "                                                 \
  INTEL_ATTR_VISIBLE("iai.tenant_id", "iai.uid", param) "))"                  \
  " OR NOT EXISTS (SELECT 1 FROM entity_mentions iam0 WHERE iam0.entity_id = " \
  col_eid "))"

#endif
