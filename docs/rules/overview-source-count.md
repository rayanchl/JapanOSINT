<!-- Current detailed rule set for: opening statement and registered source count. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

# JapanOSINT — house rules

Rules and pointers only. Dated measurement history lives in `docs/history/`
(moved verbatim on 2026-11-16; each section below names its file). Where history
contradicts this file, this file is current. Both core rules are one idea: what
we display is exactly what we actually obtained.

**Registered source count: 147,141** (measured 2026-12-07, `make source-count` on main at ea2d5d1e plus batch 75: 17,992 CKAN datastore tables of portals the registry already reads, `collectors/pivot/table/hp3b75_ckan_{1..6}.c`, `docs/verified-sources-batch75.tsv`; eight Santa Monica tables whose datastore a vulnerability scanner had written into were left out, `docs/removed-sources-2026-12-07-injected.tsv`).
That number is dated; `make source-count` and `native/tools/registry-floor.txt`
(plus `source-floor.txt`) are authoritative. A count is a reading of one tree:
measure after every merge and re-record both floors (`make source-floor-record
registry-floor-record`), never add arithmetic. Ledger: `docs/SOURCE_COUNT_LEDGER.md`,
history `docs/history/source-count-ledger-notes.md`.
