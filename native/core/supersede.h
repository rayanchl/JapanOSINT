#pragma once
/* Replace a snapshot source's previous edition (hpengine.h's `snapshot`).
 *
 * Deletes every record of `source_id` in the shared corpus whose last_seen_at
 * is older than `before_iso` (the instant the completed cycle began, in the
 * shape core/intel.c stores), together with its search-index, embedding and
 * entity rows. A record that anything REFERENCES — a case, an annotation, an
 * alert event, evidence, a media asset — is kept: those are an analyst's
 * decisions and outlive the edition they were made on. The source's rows are
 * scanned once in a read transaction; the deletes are batched, one short
 * write transaction per batch inside the writer gate (db_writer_enter), so a
 * 18-million-row edition does not hold the write lock and a source with
 * nothing stale takes no write lock at all. Returns the number of intel_items
 * rows deleted, or -1. */
#include "db.h"
long long intel_supersede(db_handle *db, const char *source_id, const char *before_iso);
