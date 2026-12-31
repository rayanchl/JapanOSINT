# Batch 117 — North America: ArcGIS layers from 132 unread service roots, Canadian CKAN datastores, register search pivots

554 sources, every one stored by the engine on 2026-12-31 (third reading; the same rows
were read on 2026-12-11 and 2026-12-19 as batch 97). Manifests
`docs/candidate-sources-batch117.<beat>.txt`; readings `docs/verified-sources-batch117.tsv`;
what did not ship `docs/rejected-sources-batch117.tsv`; the roots asked
`docs/candidate-roots-batch117.{arcgis,ckan}.tsv`.

| beat | rows | what |
| --- | --- | --- |
| `arcgisusfed` | 42 | BLM, Forest Service, NPS, EPA, BTS, BOEM, BIA, Census, NETL, FEMA NFHL, USGS, USACE, NOAA servers |
| `arcgisusstate` | 154 | state DOT, DEQ/DEP, DNR, geological-survey and GIS-office servers |
| `arcgisuslocal` | 116 | county and city servers |
| `arcgisca` | 51 | federal, provincial, territorial and municipal Canadian servers |
| `ckanopencanada` | 61 | open.canada.ca datastore tables |
| `ckanquebec` | 67 | donneesquebec.ca datastore tables |
| `ckanbc` | 39 | catalogue.data.gov.bc.ca datastore tables |
| `ckansearchca` | 24 | entity pivots: a name or number searched in one Canadian register |

## Method

1. **Ask the server.** The tree read 94 self-hosted ArcGIS roots; 198 further roots of US
   federal, state, county and city agencies and Canadian governments were each sent
   `?f=json`. 139 answered and listed 18,349 services (59 did not: refused by this
   container's egress, 404, a login). For the 22 best-named services of each root the
   service document was read: 19,523 layers.
2. **Probe before writing a row.** Up to 16 layers a root: layer metadata (its own
   `objectIdField`, `maxRecordCount`), `returnCountOnly`, five features as
   `f=geojson` ordered by the object id, then features 4 and 5 again by `resultOffset`.
   1,039 layers probed, 773 usable.
3. **Write only what measured to work**, three layers a root: GeoJSON in EPSG:4326 (the
   geometry is stored whole), `orderByFields=<oid> ASC`, `resultOffset` bound in the first
   URL, a page sized so the response stays near 24 MB, `page_resume` only past 200 pages.
   377 further measured layers are `OVER_ROOT_CAP` in the rejected TSV: a pool, not failures.
4. **CKAN.** Three Canadian portals the registry searched but whose datastores it never read
   were enumerated to the end of `package_search` with `tools/ckan/ckan_enum.py`:
   open.canada.ca 4,062 datastore resources, donneesquebec.ca 4,047 unregistered,
   catalogue.data.gov.bc.ca 2,361. 225 were chosen by what the dataset's title names
   (contracts, payments, licences, inspections, registers; one resource a dataset, one
   edition of a yearly series, six a publisher) and probed with `ckan_probe.py`; 167 ship.
   **10,245 enumerated tables remain unread** (`scratchpad/b97/ckan/ckan_enum.jsonl`), ready
   for the batch 75–83 pipeline. `data.cnra.ca.gov` lists 4,240 tables in
   `_table_metadata` but answers 502 to `package_search`, so none could be named.
5. **Pivots.** `datastore_search?q={q}` over 21 registers of named parties (Quebec
   environmental penalties and food-safety convictions, alcohol, consumer-protection and
   immigration-consultant licences, Laval and Montréal contracts, federal hospitality,
   wrongdoing and audit-committee disclosures, BC contract awards and salaries). Each was
   asked a word from its own first rows and an impossible word (0 rows). open.canada.ca
   refuses full-text search past 100,000 rows (HTTP 409), so its three largest tables are
   exact-match pivots on one column (`filters={"vendor_name":"{q}"}`): contracts over
   $10,000 by vendor (1,336,166 rows; `DELOITTE INC.` 590), travel expenses by official,
   charity directors by business number. Those three declare `accepts`.

## Measured through the engine (private binary linked from `native/obj` plus these tables, `JO_PAGE_MAX=3`)

* Scheduled rows: 549 run; 530 OK on the first pass, 2 of the 18 FETCH_FAILED recovered on
  their one re-run (532 engine OK), 1 COLLISION (1 of 6,000, dropped). 2 engine-OK rows
  failed the probe twice (HTTP 500) and are out: **530 kept**, 1,090,375 records emitted,
  stored equal apart from each run's disclosure notice.
* Pivots: `audit_batch_emit.py` OK=24, 2,073 records, 0 uid collisions;
  `probe_hp_batch.py --check-filter` 24/24, no FILTER_IGNORED.
* `batch_exclusions.py --bin` against main's 293,994 ids: 0 collisions, 0 near-misses.
* Rows that failed on 2026-12-11 (11) and 2026-12-31 (19) are in the rejected TSV with
  their engine verdicts; several are servers that answered a week earlier (HTTP 500 now).

## Naming and category

The publisher is the label of the root in the roots file, never a shared host. A layer's
name is its own name plus its service path. The category is read off the words of the
layer and service names; a row whose names say none of them is `geospatial`. CKAN rows
are `open-data`, named portal - dataset - resource, with the publisher in the description.
