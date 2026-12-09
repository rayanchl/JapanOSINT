<!-- Current detailed rule set for: opening statement and registered source count. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

# JapanOSINT — house rules

Rules and pointers only. Dated measurement history lives in `docs/history/`
(moved verbatim on 2026-11-16; each section below names its file). Where history
contradicts this file, this file is current. Both core rules are one idea: what
we display is exactly what we actually obtained.

**Registered source count: 259,141** (measured 2026-12-09, `make source-count` on main at 70fa252e (250,152, batch 82 merged) plus batch 83: 8,989 CKAN datastore tables, `collectors/pivot/table/hp3b83_ckan_{1..3}.c`, `docs/verified-sources-batch83.tsv`. Batches 82-83 together cover the 27,016 tables from hosts the 2026-12-07 probe had skipped after six failures in a row (ckan.pbh.gov.br, data.gov.ie, dadesobertes.gva.es, data.gov.kg, data.bodik.jp and others). They were re-probed on 2026-12-09, and 19 + 27 duplicates were left out before registration (`docs/removed-sources-2026-12-09-duplicate.tsv`). data.gov.uk and admin.opendata.az refuse their whole CKAN API (403 for every agent, browser included) and are not registered. Batches 75-80 are the first CKAN datastore enumeration. In batch 80, 240 tables were left out as duplicates of another table on the same portal (same title, total, fields, first and last 100 records); with batches 78-79's 1,244 they are in `docs/removed-sources-2026-12-08-duplicate.tsv`. Batches 75-77 had 721 duplicates removed the same way, `docs/removed-sources-2026-12-07-duplicate.tsv`).
That number is dated; `make source-count` and `native/tools/registry-floor.txt`
(plus `source-floor.txt`) are authoritative. A count is a reading of one tree:
measure after every merge and re-record both floors (`make source-floor-record
registry-floor-record`), never add arithmetic. Ledger: `docs/SOURCE_COUNT_LEDGER.md`,
history `docs/history/source-count-ledger-notes.md`.
