# Batch 119 — Middle East and Turkey: Israeli public-record pivots, Open Knesset, Gulf OpenDataSoft, Turkish municipal CKAN

1,404 rows in nine beats, every one probed and run through the engine on 2026-12-31
(`docs/verified-sources-batch119.tsv`: probe verdict, emitted, stored; `docs/rejected-sources-batch119.tsv`:
what was tried and not shipped, with stage and reason). First numbered 91, then 99, renumbered when main
claimed those numbers. Not registered by this note: the coordinator generates the tables.

| beat | rows | what |
|---|---|---|
| budgetkey | 30 | entity pivots over the Budget Key (next.obudget.org, The Public Knowledge Workshop) public SQL query API: companies, associations, partnerships, cooperatives, endowments, government companies, GuideStar profiles, government contracts, tenders and exemptions, state supports, listed-company officers and MAYA nominations, political donations, safety orders, State Comptroller audits/findings/responses, government decisions, budget change requests, licensed facilities |
| budgetkeyfeed | 25 | the same API's registers and audit tables read whole, each under an ORDER BY key measured unique over the table |
| oknesset | 27 | Open Knesset (backend.oknesset.org) tables: bill initiators/unions/splits/documents, law bindings and classifications, vote headers with voter ids, person-to-position, lobbyist register, committee documents, meetings and attendees |
| oknessetpivot | 4 | exact-filter pivots: lobbyist by name, lobbyists by corporation, lobbyist clients by client name, members by faction with the profile hop |
| odsqatar | 331 | Qatar Open Data Portal (www.data.gov.qa) datasets |
| odsbahrain | 218 | Bahrain Open Data Portal (www.data.gov.bh) datasets |
| odskapsarc | 182 | KAPSARC Data Portal (datasource.kapsarc.org) datasets of Saudi, UAE and Oman publishers only (GASTAT, SAMA, MEWA, ECRA, TGA, FCSA, NCSI) |
| ckankonya | 409 | Konya metropolitan municipality CKAN datastore tables |
| ckangaziantep | 178 | Gaziantep metropolitan municipality CKAN datastore tables |

## Method

- **Budget Key.** The site's fuzzy `/search/<type>` endpoint answers ten unrelated hits for any impossible
  string (a vector fallback), so it was NOT used: an answer given for any entity is not a finding. The public
  `/api/query` endpoint takes SQL, so each pivot is an exact match on the identifier column OR a
  case-insensitive match inside the name columns (`{qsql}`), `SELECT *` (the whole record, not a hit list),
  under a stated ORDER BY, 1000 rows a page by the API's own page counter. `--check-filter`: 31 of 31 PASS.
  Identity is the table's key where count = count distinct was measured on the whole table; `$record` where
  the table has none. `UNITED_SPENDING` was dropped: byte-identical rows collapse (130 emitted, 129 stored).
  The tables `users` and `permissions` the API also exposes were not touched.
- **Open Knesset.** knesset.gov.il's OData answers HTTP 474 to this container (21 of 21 engine runs), so the
  21 entity sets first written against it were not shipped. The civic mirror serves the same sets plus
  derived tables with limit/offset; each list was measured to be ordered by its key descending over 200
  records. Tables the tree already reads from the Knesset itself were left out. `CMTSITECODE` dropped on a
  uid collision (720 emitted, 718 stored). Five pivots whose impossible-entity request answers HTTP 422
  were FILTER_UNCHECKED and are not shipped.
- **OpenDataSoft.** The catalogue of each portal was read whole; a dataset the tree already reads was
  skipped; each candidate (10 to 9,000 records, inside the records API's 10,000 offset window) was exported
  whole and the smallest combination of sortable, non-null fields distinct over every record was measured.
  That key is both `order_by` (a total order for the offset walk) and `id_keys`. No key, no row.
  Keys were re-measured on 2026-12-31 (twelve datasets had renamed a field since the first sweep).
- **CKAN datastore.** `datastore_search` under `sort=_id asc`, keyed on `_id`; a CSV and an XLSX resource
  of one package with the same row count and columns are one table, one row.

## Not obtained

- knesset.gov.il OData (HTTP 474 WAF), admin.opendata.az datastore (HTTP 403 on every resource),
  data.ibb.gov.tr, open.data.gov.sa, data.egov.uz, kap.org.tr, ocds.zakupki.gov.kg, etender.gov.az (no
  connection from this container), register.minjust.gov.kg (HTTP 451, region block),
  cbd.minjust.gov.kg (403). None of these is counted.

## Families (2027-01-01, owner's decision)

The 34 pivots are two menu entries, `IL_BUDGETKEY_RECORDS` (30 members, pattern
`next.obudget.org/api/query?query=*{qsql}*`) and `IL_OPEN_KNESSET_PEOPLE` (4 members,
`backend.oknesset.org/*{q}*`), in `core/source_family.c`; members keep their ids and run by id.
Measured with `--dispatch` on the shipped binary: `IL_BUDGETKEY_RECORDS` on "Teva" asked 30
members, 30 answered, 0 failed, status `ok`. `IL_OPEN_KNESSET_PEOPLE` asked its 4 members and
all 4 failed: backend.oknesset.org answered nginx's HTTP 503 "Service Temporarily Unavailable"
to every request that hour, lobbyist list included, so the family filed `fetch_failed` and no
data. Dispatched again once the host answered 200, on a lobbyist's name taken from the
register: 4 asked, 4 answered, 0 failed, status `ok`.
