/* core/localgeo_db.h — the local geocoder's index file: schema and builder.
 *
 * The index is a SQLite file of its own (localgeo_db_path()), written by
 * localgeo_build() into "<path>.tmp" and renamed over the old file only when
 * every input was read in full, so a reader never sees a half-built index and
 * a failed refresh leaves the previous one serving (rule 1: no partial data
 * presented as complete). Readers open it read-only and notice the rename. */
#ifndef JO_LOCALGEO_DB_H
#define JO_LOCALGEO_DB_H
#include <stddef.h>

#define LOCALGEO_SCHEMA_VERSION 1

/* What the pod fetched, recorded in the index's `dataset` table. */
typedef struct {
  const char *name, *url, *licence, *attribution, *last_modified;
  long long bytes;
} lg_dataset_meta;

/* Inputs: paths of the files the dataset pod downloaded. A NULL entry is an
 * input not fetched; the dataset table records what was. */
#define LG_MAX_FILES 64
typedef struct {
  const char *geonames_zip;      /* allCountries.zip                     */
  const char *country_info;      /* countryInfo.txt                      */
  const char *admin1;            /* admin1CodesASCII.txt                 */
  const char *admin2;            /* admin2Codes.txt                      */
  const char *postal_all;        /* zip/allCountries.zip                 */
  const char *postal_full[8];    /* GB_full.csv.zip, NL_full, CA_full     */
  int npostal_full;
  const char *isj_a[LG_MAX_FILES];   /* MLIT 位置参照情報 街区 (NN000-VV.0a.zip) */
  int nisj_a;
  const char *isj_b[LG_MAX_FILES];   /* MLIT 位置参照情報 町字 (NN000-VV.0b.zip) */
  int nisj_b;
  const lg_dataset_meta *datasets;
  int ndatasets;
} lg_build_in;

typedef struct {
  long places, names, countries, admin_names, postal, jp_cities, jp_towns,
       jp_blocks, bad_lines;
  /* the projection self-check: every 街区 row carries both its plane
   * rectangular X/Y and its latitude/longitude; crs.c's inverse is compared
   * against the published pair on every row */
  long crs_checked, crs_ok_1m;
  long crs_y_sign;       /* the published easting lacks its minus sign */
  long crs_other;        /* any other disagreement over 1 m             */
  double crs_max_err_m, crs_mean_err_m;   /* over the rows within 1 m */
  double seconds;
} lg_build_stats;

/* Build the index at `out_path` from `in`. 0 on success (file swapped in),
 * -1 on failure with `err` filled (the previous file, if any, is untouched). */
int localgeo_build(const char *out_path, const lg_build_in *in,
                   lg_build_stats *st, char *err, size_t errcap);

/* ── backfill (collectors/pod/localgeo_pod.c) ── */
#include "db.h"
/* what one backfill pass did: by_status[-status] for the refusals
 * (localgeo_status_name), by_prec[precision] for the geocoded rows */
typedef struct { long scanned, crs, geo, by_status[8], by_prec[8]; } lg_backfill_stat;

/* Place the pending rows of ONE source from rowid *cursor on, at most
 * `budget` rows; *cursor advances past every row read. Only rows with
 * lat IS NULL AND geom_source IS NULL are read or written. 0 on success. */
int localgeo_backfill_source(db_handle *db, const char *sid, long long *cursor,
                             long budget, lg_backfill_stat *bs, volatile int *cancel);

/* The per-source address check (localgeo.h, localgeo_check_pair) over the
 * source's first pending rows: {"pairs","over_50km","worst_km","verdict"},
 * verdict agree | disagree | unchecked (< 20 pairs). Sets the refused set.
 * Caller owns the returned object. */
#include "../third_party/cJSON.h"
cJSON *localgeo_address_check(db_handle *db, const char *sid);

#endif
