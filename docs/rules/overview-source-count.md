<!-- Current detailed rule set for: opening statement and registered source count. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

# JapanOSINT — house rules

Rules and pointers only. Dated measurement history lives in `docs/history/`
(moved verbatim on 2026-11-16; each section below names its file). Where history
contradicts this file, this file is current. Both core rules are one idea: what
we display is exactly what we actually obtained.

**Registered source count: 200,019** (measured 2026-12-08, `make source-count` on main at 77c7360e plus batch 78: 17,599 CKAN datastore tables of portals the registry already reads, `collectors/pivot/table/hp3b78_ckan_{1..6}.c`, `docs/verified-sources-batch78.tsv`. 401 tables were left out before registration as duplicates of another table on the same portal (same title, total, fields, first and last 100 records), `docs/removed-sources-2026-12-08-duplicate.tsv`; two tables that failed two engine readings are kept and listed in `docs/down-sources.tsv`. Batches 75-77 (182,420 at 77c7360e) had 721 duplicates removed the same way, `docs/removed-sources-2026-12-07-duplicate.tsv`).
That number is dated; `make source-count` and `native/tools/registry-floor.txt`
(plus `source-floor.txt`) are authoritative. A count is a reading of one tree:
measure after every merge and re-record both floors (`make source-floor-record
registry-floor-record`), never add arithmetic. Ledger: `docs/SOURCE_COUNT_LEDGER.md`,
history `docs/history/source-count-ledger-notes.md`.
