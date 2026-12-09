# fix_stream_exports: hpengine reads large JSON arrays record by record (2026-12-06)

## Defect
A 15-minute scheduler boot from an empty DB at 40 workers was OOM-killed at 12.5 GB. In flight were OpenDataSoft
`exports/json` rows (bare root array, up to hundreds of thousands of records). hpengine buffered the body and built a
full cJSON tree, so the peak was the sum of every tree in flight.

## What streams now (`hp_run_json_stream`, lib/hpengine.c)
Body of at least `JO_HP_STREAM_MIN_BYTES` (default 1 MiB) and exactly one of:
- the document IS the array (`array_path=.`);
- the array is ONE top-level key (`array_path=results`, `features`, `records`; first case-insensitive match, as cJSON).

Mechanism (the buffered-body variant; NOT streamed from the socket):
1. A strict boundary scan finds the array and counts its elements (separators strict, as cJSON is).
2. The envelope (everything but the records, array emptied) is parsed as a small tree. Declared totals, next links and
   `next_path` are read from it, so a total AFTER the array still works.
3. Pass 1 parses each record alone (lib `jo_json_quote_bigints` + cJSON), flattens it and feeds `hp_cmap_add` (the uid
   collision map, now incremental and shared with the tree path), keeps the first 8 for the page fingerprint, drops it.
4. Pass 2 parses each record again and calls the unchanged `hp_emit_record` in the same order with the same `rec_idx` /
   `dup_map` / `dup_ord`. Tail decisions (declared total, pw_next_page, next_path, page_records) are one shared function,
   `hp_json_page_tail`.
Two passes because the collision guard must know every key before the first emit. Streaming from the socket would
change that guarantee, so it was not done. Memory is body + one record + 24 B per record.

## What still builds a tree (falls back byte-for-byte)
no declared `array_path` (densest-array mining); `a+b+c`; dotted or array-crossing paths; `row_header_path`; a
`next_path` that reaches into the array (`$last`, the array's key) or any `next_path` on a root array; `page_walk` rows
(page-1 probe compares identity sets); JSONP; bodies under 1 MiB; and ANY anomaly found before the first emit (HTML or
`{"error":..}` body, declared key absent, bad separator, an element cJSON refuses, truncated body). Those reach the old
code, which refuses/discloses exactly as before (`non-JSON body`, fetch-failure notice, array-path notice). Caveat: a
corrupt large body still builds a tree before failing.

## Tests (hptest section 65, tests/hpengine_test.c)
Each body runs through the tree (threshold above body) and the stream (threshold 0); all captured rows (key, title, type,
full properties) must be byte-identical and `hp_json_streamed_pages()` must show which path ran. Cases: root array with
nested/dotted/composed id keys and a >2^53 integer; keyed array with decoy keys and members before and after; total
AFTER the array (notice says 97); duplicate ids (guard); `$record`; `occurrence_rows`; HTML refusal; truncated mid-array;
`{"error"}` body; missing separator; refused record; key absent; empty and one-record arrays; `$last` next_path,
`row_header_path`, undeclared path (stay tree); paged walk of 3 pages; page-repeat guard on the stream path; default
threshold. Also clean under ASan+UBSan (`all passed`, no reports).

## Measurements (real runs, scratch DB, VmRSS sampled every 0.25 s; idle process is about 243 MB because of the registry)
| row | records (records= / stored=) | peak RSS before | peak RSS after |
|---|---|---|---|
| JO65_EUODS_772353EE41 (23.3 MB body) | 134,316 / 134,316 both | 471 MB | 351 MB |
| JO65_EUODS_9622A65FF7 (108 MB body) | 396,358 / 396,358 both | 1004 MB | 529 MB |
| JO65_EUODS_8BA5913FDF (187 MB body) | 293,385 / 293,385 both | 1430 MB | 642 MB |

Above the idle 243 MB the increment falls 228 to 108 MB, 761 to 286 MB, and 1187 to 399 MB (2.1x to 3x). It does NOT
fall by "a large factor" beyond that because what remains is (a) the raw body held by the HTTP layer (about 1.3x
the body while it downloads, realloc growth), and (b) about 250 B/record of growth in the intel sink during emission
(visible as the slow ramp after the fetch in both binaries). Removing (a) needs the HTTP layer to stream into the
parser and a one-pass collision guard; removing (b) is in core/intel.c. Neither was attempted.

## 40-row sweep (`tools/audit_registry_emit.py --jobs 3 --timeout 600`)
Selected: the 40 export rows with the most records per `docs/measured-ods-order-2026-11-16.tsv`, capped at 300,000
records. Deviation from the brief: rows of 500k to 1M records were excluded because the sweep's per-run DB ceiling is
1 GB (396k records already wrote 1.15 GB), the box has 15 GB RAM and 2.7 GB free disk. Result: 40/40 OK before and 40/40
OK after; 10,141,904 records stored after. Verdict, emitted, stored, db_rows and available identical for 39 rows. One
difference: JO65_EUODS_8BA5913FDF, 293,360 before vs 293,380 after, with `available` moving identically (the upstream
grew between runs). Re-run back to back on both binaries: 293,385 / 293,385 on each. Wall time sum 3274 s before, 3062 s after.

## Other large-body consumers (reported, not changed)
- VJSON (4,343 rows) via `feed_get_json` + `jsonlist`, VGEO / geojson: same buffer-plus-cJSON-tree pattern. The tree
  cost measured here is about 175 MB over idle for a 23 MB body (7.5x), the same on any cJSON consumer. They page
  through `jsonlist_next_page` with the tree in hand, so the core does not drop in cleanly. Not measured on live rows.
- NDJSON converts to a JSON array text then calls `hp_run_json`; it streams only when it declares `array_path=.`.

## Gates (native/)
`make -j6` 0 warnings; hptest, pagewalktest, htmlparsetest, rsstest, lint-sources, source-floor (111603),
registry-floor, audit-sources (0 findings), tools-selftest, test-coverage-list all pass; `JO_UNIT_MATCH=hpengine`,
`jsonstream`, `jsonlist` `make unit` pass (partial runs by design). Not run: TSan/ASan full builds, the full `make unit`.
