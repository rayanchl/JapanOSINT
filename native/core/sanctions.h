/* core/sanctions.h — OFAC SDN screen over the OpenSanctions `us_ofac_sdn`
 * export, with the confidence design ported from OSIRIS src/lib/sanctions.ts
 * via the stale Node port (server/src/world/places/sanctions.js +
 * crosscheck.js, MIT).
 *
 * THE LIST. https://data.opensanctions.org/datasets/latest/us_ofac_sdn/
 * targets.simple.csv — persons, organisations, vessels and aircraft with
 * aliases, identifiers (IMO / MMSI), programmes. Loaded once into memory and
 * refreshed after 24 h; concurrent first callers wait on one download (the
 * mutex is the single flight). The `world-opensanctions-ofac-sdn` feed hands
 * its own download to sanctions_index_set_csv() so a scheduled run refreshes
 * the index without a second fetch. A failed refresh keeps serving the last
 * good list; a failed FIRST load is an error the caller reports, never an
 * empty list read as "no match" (a screen that reports CLEAR because the
 * download failed is worse than one that fails loudly).
 *
 * CONFIDENCE — a hit is a LEAD FOR REVIEW, NOT A FINDING:
 *   identifier  same IMO / MMSI — the same vessel; review=false
 *   exact       the same name once case, punctuation and LEGAL-FORM words
 *               (Co, Ltd, LLC, Kabushiki Kaisha, …) are aside
 *   strong      the same once DESCRIPTOR words (Holdings, Shipping, Group…)
 *               are dropped too — possibly another entity (score 0.93)
 *   possible    anything weaker — a lead only
 * A VESSEL matched on its name alone is always "possible": ship names repeat
 * and the IMO number is what identifies a ship. A match that rests on one
 * short word ("Sun", "Ace") is capped at 0.85. A substring hit keeps its REAL
 * score — it is never lifted to the threshold. review = (confidence !=
 * identifier). */
#ifndef JO_SANCTIONS_H
#define JO_SANCTIONS_H

#include "db.h"
#include "../third_party/cJSON.h"

#define SANCTIONS_SDN_URL \
  "https://data.opensanctions.org/datasets/latest/us_ofac_sdn/targets.simple.csv"
#define SANCTIONS_ATTRIBUTION \
  "OpenSanctions us_ofac_sdn (CC BY-NC 4.0, non-commercial; attribution required), " \
  "from US Treasury OFAC SDN"
#define SANCTIONS_NOTE \
  "Matches are leads for review, not findings. Only identifier matches (same " \
  "IMO/MMSI) identify the same vessel; name matches, even exact ones, must be " \
  "confirmed against the SDN entry (address, dates, identifiers) before acting " \
  "on them. Vessels matched on name alone are always \"possible\": ship names repeat."

/* Scoring, exposed for the unit test. */
double sanctions_name_score(const char *a, const char *b);
/* "identifier" | "exact" | "strong" | "possible" */
const char *sanctions_confidence(const char *how, double score, const char *schema);

/* Replace the in-memory list with this CSV (the feed's download, or a test
 * fixture). Returns the number of entries indexed, or -1 when the text is not
 * the expected CSV (the old list is then kept). */
int sanctions_index_set_csv(const char *csv);
/* The CSV reader the index uses (quoted fields, "" escapes, embedded
 * newlines): row(fields, n, ud) per record, header included. */
void sanctions_csv_each(const char *csv, void (*row)(char **, int, void *),
                        void *ud);
/* Entries indexed now (0 = not loaded). */
int sanctions_index_size(void);

/* Search one query (a name, "IMO 1234567" / 7 digits, or a 9-digit MMSI).
 * schema: NULL or one of Person, Organization, Company, Vessel, Airplane,
 * LegalEntity. Returns a cJSON object
 *   { query, schema, total, returned, matches:[hit…], note, source,
 *     list:{entries, loaded_at} }
 * or NULL with *status (400 bad input, 502 list unavailable) and *err set. */
cJSON *sanctions_search(const char *q, const char *schema, int limit,
                        int *status, const char **err);

/* Cross-check what the engine already stores: vessels (name / IMO / MMSI)
 * of every source on the `unified-ais-ships` map layer, screened against
 * Vessel entries; EDINET filer names (edinet-filings, the `author` column)
 * against Organization / Company / LegalEntity / Person; plus `names`
 * (comma-separated, optional). Only rows fetched within `days` (<=0 → 7) are
 * read, and that window is stated in the answer. `sources_csv` restricts
 * (vessels,edinet,names). Returns
 *   { checked:{…}, matches:[…], byConfidence:{…}, skipped:{…}, minScore,
 *     window_days, note, attribution, generated }
 * or NULL with *status and *err as above. */
cJSON *sanctions_crosscheck(db_handle *db, const char *names_csv,
                            double min_score, const char *sources_csv,
                            int days, int *status, const char **err);

#endif
