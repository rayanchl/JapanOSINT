<!-- Current detailed rule set for: opening statement and registered source count. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

# JapanOSINT — house rules

Rules and pointers only. Dated measurement history lives in `docs/history/`
(moved verbatim on 2026-11-16; each section below names its file). Where history
contradicts this file, this file is current. Both core rules are one idea: what
we display is exactly what we actually obtained.

**Registered source count: 182,420** (measured 2026-12-08, `make source-count` on main at eff3c096 plus batches 76 and 77: CKAN datastore tables of portals the registry already reads, `collectors/pivot/table/hp3b7{6,7}_ckan_{1..6}.c`, `docs/verified-sources-batch7{6,7}.tsv`; 17,772 and 17,712 tables after 721 tables across batches 75-77 were removed as duplicates of another table on the same portal (same title, total, fields, first and last 100 records), `docs/removed-sources-2026-12-07-duplicate.tsv`, which leaves batch 75 at 17,787. Batch 75's eight Santa Monica tables whose datastore a vulnerability scanner had written into were left out, `docs/removed-sources-2026-12-07-injected.tsv`. Nine tables that failed two engine readings are kept and listed in `docs/down-sources.tsv`).
That number is dated; `make source-count` and `native/tools/registry-floor.txt`
(plus `source-floor.txt`) are authoritative. A count is a reading of one tree:
measure after every merge and re-record both floors (`make source-floor-record
registry-floor-record`), never add arithmetic. Ledger: `docs/SOURCE_COUNT_LEDGER.md`,
history `docs/history/source-count-ledger-notes.md`.
