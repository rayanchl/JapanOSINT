# fix_discards (commit a5aeb9fa)

Gate: tests/audit_source_exhaustiveness.py now returns 1 on ANY finding in the scanned tree (strict-set summary line kept); ci.yml step/comment updated. Before fixes (old copies of the 4 collector files, --file): rc=1 "FAIL: 4 finding(s)". After: `make audit-sources` rc=0, 0 findings, "strict set ... 427 files, 0 finding(s)".

1. vsrc16_us_environment_1.c:112 [single-page] - FALSE POSITIVE of the scanner, not a discard. Row is VJSON (paged macro), URL carries resultRecordCount=1000&resultOffset=0&orderByFields=OBJECTID. The scanner's _paged_macro_at looked back only 25 lines and the row's own comment is 48 lines. Fixed the scanner (no distance limit; blank-line stop kept; selftest passes). Real run `--run us-ny-dec-remediation-spills`: 2155 records over 3 pages, stored=2155.
2. cyi_rpki_validity.c:155 [loop-break] - REAL (bare ASN validated only first 8 prefixes silently). Added a collector-truncation-notice (announced / validated / not_validated, entity-scoped key) and exhaustive-ok on the break (one validator request per prefix is our own probing budget, disclosed). Run `--run RPKI_VALIDITY AS13335`: records=8 stored=9 notices=1 ("validated 8 of 5958 announced prefixes").
3. geoeo_vaac_ash.c:33 [record-cap] - REAL (cap of 60 fetched files; the directory lists 64 fv bulletins, so fresh ones past 60 were dropped). Cap removed; stale (>4 d) filter remains. Run `--run vaac-ash-advisories`: 64 listed, 13 fetched, stored=13.
4. jp_corpus_lookup.c:253 [record-cap] - not an upstream discard: sqlite-vec k ceiling on our own index; reaching it with the farthest hit still passing the floor is disclosed via jo_trunc_notice_scoped (knn_full). exhaustive-ok marker added.
5. reg_za_cipc.c:62 [record-cap] - per-page cap on jo_emit_anchors, which emits a collector-truncation-notice (emitted of matched) when it trims (_jp_osint.inc ~line 197). exhaustive-ok marker added.

Checks: make -j6 no warnings on rebuilt files; with scratch JO_DB: audit-sources, lint-sources, hptest, registry-floor, source-floor all rc=0.
