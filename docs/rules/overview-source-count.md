<!-- Current detailed rule set for: opening statement and registered source count. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

# JapanOSINT — house rules

Rules and pointers only. Dated measurement history lives in `docs/history/`
(moved verbatim on 2026-11-16; each section below names its file). Where history
contradicts this file, this file is current. Both core rules are one idea: what
we display is exactly what we actually obtained.

**Registered source count: 217,176** (measured 2026-12-08, `make source-count` on main at f3fbdf87 (200,019, batch 78 merged) plus batch 79: 17,157 CKAN datastore tables of portals the registry already reads, `collectors/pivot/table/hp3b79_ckan_{1..6}.c`, `docs/verified-sources-batch79.tsv`. 843 tables were left out before registration as duplicates of another table on the same portal (same title, total, fields, first and last 100 records); with batch 78's 401 they are in `docs/removed-sources-2026-12-08-duplicate.tsv`. Two tables that failed two engine readings are kept and listed in `docs/down-sources.tsv`. Batches 75-77 had 721 duplicates removed the same way, `docs/removed-sources-2026-12-07-duplicate.tsv`).
That number is dated; `make source-count` and `native/tools/registry-floor.txt`
(plus `source-floor.txt`) are authoritative. A count is a reading of one tree:
measure after every merge and re-record both floors (`make source-floor-record
registry-floor-record`), never add arithmetic. Ledger: `docs/SOURCE_COUNT_LEDGER.md`,
history `docs/history/source-count-ledger-notes.md`.
