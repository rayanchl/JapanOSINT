<!-- Current detailed rule set for: opening statement and registered source count. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

# JapanOSINT — house rules

Rules and pointers only. Dated measurement history lives in `docs/history/`
(moved verbatim on 2026-11-16; each section below names its file). Where history
contradicts this file, this file is current. Both core rules are one idea: what
we display is exactly what we actually obtained.

**Registered source count: 259,160** (measured 2026-12-09, `make source-count` on the merge of main at 8e141d86 with PR #112: main's 259,141 less 21 duplicate rows — 20 from the frozen-filter pass and `HEXDB_CALLSIGN_ROUTE` — plus batch 81's 40 reference-coverage rows). Batches 82-83 are the CKAN tables of the hosts the first probe skipped after six failures in a row; they were re-probed on 2026-12-09, and 19 + 27 duplicates were left out before registration (`docs/removed-sources-2026-12-09-duplicate.tsv`). data.gov.uk and admin.opendata.az refuse their whole CKAN API (403 for every agent, browser included) and are not registered. Batches 75-80 are the first CKAN datastore enumeration. In batch 80, 240 tables were left out as duplicates of another table on the same portal (same title, total, fields, first and last 100 records); with batches 78-79's 1,244 they are in `docs/removed-sources-2026-12-08-duplicate.tsv`. Batches 75-77 had 721 duplicates removed the same way, `docs/removed-sources-2026-12-07-duplicate.tsv`. `native/tools/ckan/` holds the tooling that built and checked batches 75-83.
That number is dated; `make source-count` and `native/tools/registry-floor.txt`
(plus `source-floor.txt`) are authoritative. A count is a reading of one tree:
measure after every merge and re-record both floors (`make source-floor-record
registry-floor-record`), never add arithmetic. Ledger: `docs/SOURCE_COUNT_LEDGER.md`,
history `docs/history/source-count-ledger-notes.md`.
