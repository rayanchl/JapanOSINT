# Batch 103: global entity pivots (2027-01-01)

Batch 103 holds 1,276 rows in five regional beats, `collectors/pivot/table/hp3b103_*.c`. Most rows are entity pivots: `{q}` in the URL, probed with a real entity and with an impossible one (`probe_hp_batch.py --check-filter`; no row shipped FILTER_IGNORED). Every shipped row was then run through the engine (`audit_batch_emit.py`, `JO_PAGE_MAX=3`).

| beat | what | shipped | engine OK | emitted (3 pages) | stored |
|---|---|---:|---:|---:|---:|
| africa | PMG South African Parliament search by record type, with detail hops; National Treasury Municipal Money cubes by municipality; eTender Portal awards by company and supplier number; Uganda PPDA contracts, bidders and suspended providers; 11 NADA statistics catalogues; 206 WordPress REST searches of regulators, anti-corruption bodies, courts, county governments and investigative outlets (`accepts=text`; many are press, so the pivot is a mention, as each description says) | 262 | 249 | 217,420 | 217,556 |
| latam | 410 datos.gov.co Socrata `$q` pivots (SECOP contracts, processes, suppliers and fines, SIRI discipline, chamber-of-commerce registers, licences); CKAN datastore pivots on datos.gob.cl, dados.mg.gov.br and datos.gob.mx; Brazil TCU certificates, Câmara bills with a detail hop, Senado, PNCP, BCB registers and Transferegov; Argentina BCRA debt history; DGCP Dominican Republic; ChileCompra OCDS | 485 | 483 | 152,046 | 152,083 |
| measia | Knesset OData with `$expand` (bills, members, votes, questions, committees); Israel Open Budget with detail hops; data.gov.il; the Israel Land Authority tenders; Turkey's Yargıtay decision search with the full decision; India IBBI orders and sansad.in; Pakistan PPRA blacklist; Nepal Bolpatra; Colombo Stock Exchange; DFSA registers; Qatar and Bahrain Opendatasoft (`where=` filter, because `q=` is ignored there) | 63 | 63 | 7,671 | 7,699 |
| asiaoce | Taiwan GCIS company pivots with a detail hop; NZ Charities OData; 74 data.gov.sg datastore pivots (ACRA entity tables, GeBIZ awards, licence registers); Hong Kong money-lender, TCSP and LegCo OData pivots; Australian Federal Register of Legislation, AusTender OCDS and 13 data.sa.gov.au tables | 107 | 106 | 24,203 | 24,205 |
| eeurope | World Bank FinancesOne (contract awards by supplier, project and country; loan statements); World Bank projects and documents search; Prozorro tenders, contracts, awards and plans with detail hops; Global Fund grants; OCHA FTS flows and HPC plans; IATI datastore and d-portal; ICSID cases; Verkhovna Rada bills; 276 data.gov.ua and data.gov.mk datastore tables | 359 | 359 | 114,234 | 114,264 |

Per-row readings are in `docs/verified-sources-batch103.tsv`, manifests in `docs/candidate-sources-batch103.<beat>.txt`, probe readings in `docs/probe-sources-batch103.<beat>.tsv` and rejections in `docs/rejected-sources-batch103.<beat>.tsv`. Two beats were renamed so that their names make C identifiers: meast-sasia became measia, and asia-oceania became asiaoce. The ids are unchanged.

## What the integration changed

- **Sort order on CKAN pivots.** 212 CKAN `datastore_search` pivots walked offsets with no order. The audit saw `_id` repeats across pages on two of them (datos.gob.mx, data.gov.il). Each now carries `&sort=_id%20asc`, and the probe URL carries the same. Each host was checked by hand to honour `sort` together with `q`. On the re-audit, 215 of the 216 CKAN rows stored every record with no collision; one data.gov.sg row was throttled (429).
- **UID collisions, re-read with `id_keys=$record`:**
  - Six rows' declared key merged distinct records, so they now key on `$record`: two WordPress searches, Bahrain banks, IBBI NCLAT orders, FinancesOne DS00994 and Prozorro contracts by text.
  - The rest stored the same share under `$record`, meaning byte-identical upstream repeats, so their keys were kept.
- **Lint.** Two Hong Kong descriptions quoted the CSV URL behind the filter API with its scheme, which `lint-sources` dup-endpoint reads as a request. The scheme was dropped.
- **Dropped at the beat's own check:** `JO103_LATAM_BR_CNPJWS_COMPANY`, already in `reg2_br_cnpj.c`, and `SG_ACRA_ALL_ENTITIES`, already read by `reg_sg_data.c`.

## Kept, unmeasured at the audit (rule 1b)

- **10 African WordPress searches** answered 403 to the engine's agent, although they passed the probe. Their agent still needs bisecting in `core/host_agents.def`.
- **3 rows failed on transport:** Kenya CoB, The Independent Uganda and PPDA suspended providers.
- **1 data.gov.sg row** was throttled (429).
- **Two Dominican DGCP by-RPE rows:** the audit could not recover an entity of the declared shape from the probe URL.

## Open, for a later pass

- **AfricanLII (Peachjam) tenants.** The search API returns its hits as an HTML fragment inside JSON, and each hit carries two `/akn/` anchors. It needs a string-path read in the probe and an href-exclusion opt in hpengine.
- **Keyed upstreams** (not called): Portal da Transparência, DataJud, Mercado Público and BCN LeyChile.
- **Walled from this egress** (not bypassed): Etimad (F5), SEBI (WAF), MCA, SECP, KAP, CAC Nigeria, SAFLII and most Peachjam listings (Cloudflare), juricaf (proof-of-work), Mauritius CBRD (Turnstile), PacLII, NAZK (403) and goszakup (resets).
- **Peru, Ecuador, Honduras and Guatemala procurement** gave proxy 502s or resets from Iowa. They need a reading from another egress before any verdict.
- **Publisher down, rule 1: WAIT, not reject.** 62 datos.gov.co rows failed on the publisher's own HTTP 500s during the probe. They stay in the manifest and in the rejected TSV as "re-probe later". data.gov.au was in maintenance.
- **`q=` is ignored on Qatar and Bahrain Opendatasoft.** Any Opendatasoft pivot already in the tree that relies on `q=` may be ignoring its filter and is worth a `--check-filter` pass.
