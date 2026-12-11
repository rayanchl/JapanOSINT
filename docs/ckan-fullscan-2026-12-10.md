# Both ends of every CKAN table, 2026-12-10

All 129,992 registered CKAN datastore tables (batches 75-83) were read at both ends with
`native/tools/ckan/ckan_fullscan.py`: the first 100 records in `_id` order and, above 100 rows,
the last 100. The earlier payload check read only the first 100, and a scanner writing into a
portal's datastore appends rows at the end.

## Scanner payloads: none written into a datastore

51 tables have a string matching the payload pattern (`ckan_common.PAYLOAD`). None is a scanner
writing into a publisher's datastore, so none is removed for it (7 of the 51 are among the
duplicates removed below, as copies of another table that stays):

| tables | what the matching strings are |
| --- | --- |
| 24 | State Library of Queensland catalogue-search logs: what people typed, published as such (kept by the owner's decision, 2026-12-09) |
| 24 | an HTML web page loaded into the datastore as if it were a CSV, one line of markup a row (`<script src=…>`): ckan.opendata.swiss 10, data.qld.gov.au 7, data.gov.ie 3, energydata.info 3, data.ontario.ca 1 |
| (1) | of those 24: JO79_CKAN_0C213A75B7 (data.qld.gov.au, 6 rows) holds an Incapsula bot-wall page, captured by the publisher's own ingest |
| 1 | JO80_CKAN_7EE3050AC8, a Queensland eHealth contract disclosure: a contract for an "Acunetix 360" licence |
| 2 | JO79_CKAN_64D99457AE and JO79_CKAN_B8A5DAE0F6 (catalogodatos.gub.uy): a relative file path `../../../../Downloads/…docx` in a document list |

## Same data under a different title: 5,929 removed

`ckan_dupcontent.py --middle` grouped the tables of each portal by total, digest of the first
100 records and digest of the last 100 (field list and values, `_id` excluded); a group over 200
rows was also read at offset total/2 for every member. 2,960 groups; in each, the earliest
batch's row (then the lowest id) is kept. **5,929 rows were removed** (62 portals), each with
its evidence in `docs/removed-sources-2026-12-10-duplicate.tsv`: 4,567 compared on every
record, 263 on first and last 100 (which is every record up to 200), 1,099 on first, middle and
last 100. 85 group members whose middle reading differed or failed were kept.

Largest portals: ckan.pbh.gov.br 1,465 (the same geotechnical survey file under dated names),
data.gov.lv 668 (one 3-row table republished 294 times as dated "historical data"),
www.datosabiertos.gob.pa 633, data.qld.gov.au 510, gifu-opendata.pref.gifu.lg.jp 321.

Which member is kept (revised 2026-12-11). The first pass kept the earliest batch's row, which
could keep a frozen copy and drop the file its publisher keeps updating. So `resource_show` was
read for both members of every pair (8,856 resources; 8,812 answered) and each group's member
with the newest resource date (`last_modified`, else `created`) was compared with the kept row.
Where that member changed more than a day later than the kept row and within the 12 months
before 2026-12-11, it is now the kept row: **276 groups swapped**. The member that was kept is
removed in its place, and its evidence line records both dates. The 1,192 other members of
those groups point at the new keeper. 1,945 removed rows were newer than their kept row in all;
the rest changed more than 12 months ago, so both members are treated as frozen and the earlier
choice stands. The count is unchanged.

## Down: 523 marked in docs/down-sources.tsv (rule 1b)

| tables | reading, 2026-12-10 |
| --- | --- |
| 421 | www.opendata-hro.de (Rostock): `datastore_search` answers 400 with an HTML page while the catalogue answers 200; `status_show` lists no datastore extension and no resource is datastore-active. The portal removed its datastore |
| 56 | resource deleted: `datastore_search` and `resource_show` answer 404 |
| 32 | resource made private: 403 CKAN Authorization Error on both (not a published source; no credential is sought) |
| 14 | `resource_show` answers but `datastore_active` is false: the table was taken out of the datastore |

Not marked: transparenz.karlsruhe.de's 87 tables. The whole host refused connections on
2026-12-10, and a row's fate is not decided on a reading taken while its publisher is down.
Re-read on 2026-12-11 once the host answered again: the engine audit (`JO_PAGE_MAX=1`) gave
all 87 OK, 40,855 records emitted and 40,855 stored, none lost to a uid collision. Nothing to mark.
