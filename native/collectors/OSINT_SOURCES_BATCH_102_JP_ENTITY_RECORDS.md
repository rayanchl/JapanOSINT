# Batch 102: Japanese entity-level corporate, legal, property, license and procurement records (2026-12-23)

554 new hpengine rows across five generated tables, discovered/probed live and
audited through the engine. **492 distinct endpoint URLs**; 554 rows (some
official pages carry several independent tables/years as separate rows with
different `table_must`/filters). On the branch before merging main, registry
floor **258,427** / static **258,409**; merged tree **294,029** / **293,981**.

| Beat | Table | Rows | Unique URLs | Contents |
|---|---|---:|---:|---|
| Corporate & insolvency | `hp3b102_jpcorp.c` | 91 | 91 | FSA financial-institution licence registers (16 xlsx), Closebook court-level insolvency notices (54 courts), JSDA member registers (3 xlsx), CAA enforcement pages, prefectural construction/Johkasou/bidder/NPO registers (17 xlsx) |
| Courts, enforcement, sanctions & PEP | `hp3b102_jplegal2.c` | 277 | 221 | National Tax Tribunal decisions (20 vols), Japan Marine Accident Tribunal (17), FSA monetary penalties FY2019–2026, SESC yearly archives (54), CAA enforcement, MOF asset-freeze CSV (2,896 persons/entities) and sanctioned vessels (35), NPA terrorism designations (171), MIC telecom disputes/guidance, 23 prefectural election-commission political-funding pages + MIC funding/subsidy pages, procurement suspensions, professional/health-provider discipline, prefectural sanctions |
| Licenses & registers | `hp3b102_jplic.c` | 85 | 80 | Tokyo/Kochi/Nara construction registers, Osaka/Hokkaido/Chiba/Shiga/Aichi industrial-waste registers, JICPA/judicial-scrivener/patent-attorney entity pivots, 46 certified tax accountant branch rosters, Osaka land/house investigator pages, Ehime SME consultant rosters, Aichi real-estate appraiser lists |
| Property, land & public auctions | `hp3b102_jpprop.c` | 41 | 41 | Tokyo 23-ward fixed-asset route-price GeoJSON zips, Tokyo land-price/notice CSVs, Chofu/Mitaka fixed-asset ledgers, NTA public auction real-estate categories with detail hops, 9 municipal/prefectural vacant-house banks |
| Procurement awards | `hp3b102_jpproc.c` | 60 | 59 | Procurement Portal successful-bid open data, MOF/NEDO/AIST/Digital Agency/JOGMEC/MLIT regional bureaus, Hokkaido/Shikoku/Kyushu/Kanto bureaus, 16+ prefecture bid/contract result pages, Chiba/Niigata/Saitama/Kobe city results |

## Gates

- `probe_hp_batch.py`: **554/554 PASS** (earlier 556-row probe passed 556/556 with one transient NET_ERR on Nagasaki retried PASS; both removed duplicate rows were PASS).
- `audit_batch_emit.py --bin ./bin/japanosint --jobs 6`: **554 OK**, **618,895 records** emitted (556-row run emitted 619,208; the removed duplicate rows emitted 56 and 257).
- `make registry-floor`: 294,029 pass (0 duplicates/dropped/never-runs/kind-mismatches).
- `make source-floor`: 293,981 pass.
- `make collectors-def-check`: pass (1,110 collectors, 23 groups, 0 unassigned).
- `make audit-sources`: 0 findings across 2,069 files (strict set 0 in 603 files).
- `make lint-sources`: OK (293,981 registered defs; 0 findings in env/clock linters).
- Binary rebuilt warning-free.

## Scope & caveats

- Rows passed dedupe against local registry + origin/main batch95 candidate IDs/URLs; cross-manifest duplicate URLs were removed (CAA FY2021–2025 kept once in `jplegal2`).
- Dropped before shipping: TDB bankruptcy flash page (engine HTML anchor scanner emits 0 although probe sees 7 anchors), MLIT motor-transport operator punishment table (engine EUC-JP `table_must` mismatch), Niigata City goods contract search (174 pages exceeds audit timeout). These are real pages but need bespoke parsers/timeouts.
- Dropped at final lint: MIC political-funding/subsidy index row duplicated the endpoint already registered by batch 93 (`hp3b93_osintjp`) and `gov_money.c` (`www.soumu.go.jp/senkyo/seiji_s/seijishikin/`).
- Dropped at merge lint: judicial-scrivener search pivot `JO102_JPLIC_SHIHO_SHOSHI_SEARCH` duplicated the endpoint already registered by upstream batch 95 (`hp3b95_jplegal.c`).
- `jplegal2` has 56 extra rows sharing a page URL where one official page carries several independent tables/years; `jplic` 5, `jpproc` 1.
- Some registers are large snapshots (Tokyo construction 41,798 rows; Kanagawa 29,177; etc.); probe/emit audits ran through them.
- BODIK returned 403 mid-sweep; court auction BIT is JS/onclick-only and not expressible with current engine modes; some prefectural sites are TLS/PDF-only or JS shells. Rejected rows documented in `docs/rejected-sources-batch102.jplegal2.tsv`.
- Full per-row probe/emit data: `docs/verified-sources-batch102.tsv`; manifests: `docs/candidate-sources-batch102.{jpcorp,jplegal2,jpprop,jplic,jpproc}.txt`.
