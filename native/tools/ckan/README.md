# CKAN datastore tooling

How batches 75-83 (129,992 CKAN datastore tables, `collectors/pivot/table/hp3b7[5-9]_ckan_*.c`,
`hp3b8[0-3]_ckan_*.c`) were built and checked, so they can be re-run or extended the same way.

Every step reads and writes `$CKAN_WORKDIR` (default `./ckan-work`) and resumes where it stopped:
appended JSON-lines files are read last-line-wins, so a retry overrides an earlier failure.
Requests go through `tools/jo_http.py` (the engine's agent and `Accept` for the host, TLS from
`tools/jo_tls.py`, verification on), paced to one request per host per `CKAN_GAP_MS` (default 250)
across all threads, a 429 widening that host's gap. Run from `native/`.

| step | script | in | out |
| --- | --- | --- | --- |
| 1 enumerate | `ckan_enum.py PORTALS` | one portal base URL a line | `ckan_enum.jsonl`: every datastore-active resource not yet registered; `ckan_enum.log` per portal |
| 2 probe | `ckan_probe.py [--exclude BASE]` | `ckan_enum.jsonl` | `ckan_probe.jsonl`: `OK` (declared total, title column, `_id` present), `EMPTY`, `HTTP:<code>`, `ERR:<type>`, `SKIPHOST` (retried on the next run) |
| 3 generate | `ckan_gen.py BATCH OUTDIR [IDS]` | enum + probe | `hp3b<BATCH>_ckan_<k>.c`, 3,000 rows a file; `ckan_ids_<BATCH>.txt` |
| 4a same-title candidates | `ckan_dupcand.py BATCH TABLEDIR OUT` | the C files | groups with the same portal, title and declared rows |
| 4b duplicate check | `ckan_dupcheck.py CANDIDATES OUT` | candidates | `dup_of` where total, fields and first and last 100 records (without `_id`) equal an earlier member's |
| 4c evidence | `ckan_evidence.py DUP OUT --context TEXT` | 4b or 5b output | rows of `docs/removed-sources-<date>-duplicate.tsv` |
| — | `ckan_gen.py BATCH OUTDIR keep.txt` | | regenerate without the duplicates |
| 4d engine audit | `JO_PAGE_MAX=3 python3 tools/audit_registry_emit.py --bin ./bin/japanosint --ids-file ckan-work/ckan_ids_<B>.txt --jobs 24 --timeout 150 --out audit.tsv --resume`, then the failures again with `--jobs 2-4 --timeout 300-400` | the built binary | emitted and stored per row |
| 4e verified TSV | `ckan_verified_tsv.py BATCH audit.tsv [retry.tsv]` | audits + probe | `docs/verified-sources-batch<B>.tsv`; ids good in neither audit in `down<B>.txt` |
| 5a both ends of every table | `ckan_tables.py tables.tsv; ckan_fullscan.py tables.tsv scan.jsonl` (env `PER_HOST`, default 3) | the registered rows | per table: total, digest of the first and last 100 records, scanner-payload hits with samples |
| 5b same data, any title | `ckan_dupcontent.py scan.jsonl tables.tsv OUT [--middle]` | 5a | `dup_of` within a portal on equal total and head and tail digests (`--middle`: also the 100 records at the middle) |
| 6 paging | `ckan_paging_check.py BIN TEMPLATE_DB NMID NBIG CYCLES OUT` | `docs/verified-sources-batch*.tsv` | `FULL` / `RESUMES` per sampled row (`docs/ckan-paging-check-2026-12-09.tsv`) |

After step 3, a batch takes the usual path: `make collectors-def`, the gates in `CLAUDE.md`, the
floors recorded, `make source-count` measured. The generated C is then the maintained copy:
`ckan_gen.py` refuses to overwrite an existing file without `--force`.

`test_ckan_tools.py` (in `make tools-selftest`) checks offline the id formula against about 500 registered rows sampled across every batch, the title picker, the digest and the escaping.

Notes from the batches:

- A 404 on one resource is that resource's answer and does not count against its host; other
  failures pause the host's lane (`ckan_probe.py`). Batches 82-83 are the tables a first probe
  skipped because it counted 404s as host failures.
- `data.gov.uk` and `admin.opendata.az` refuse the whole CKAN API (403 for every agent) and are
  left out (`--exclude`). A resource the publisher made private (CKAN "Authorization Error") is
  not a published source; never seek a credential for it.
- Scanner payloads in the tail of a table (a scanner writing into the portal's datastore appends
  rows) are not the same thing as a published search log that records what people typed; read the
  hits before removing anything.
- The same resource can be reached under two hostnames; `ckan_common.CANON` keeps one.
- A resource can already be registered outside `hp3b*_ckan_*.c`: batches 64-67 (`hp3b6*_ckands.c`)
  and hand-picked tables in other files read the same `resource_id` with other limits, which the
  URL lint does not see as the same endpoint. `ckan_common.registered_rids_anywhere()` reads every
  collector source for `datastore_search...resource_id=`; `ckan_enum.py` leaves those out and
  `ckan_gen.py` refuses them (stderr names the file). Batch 92 first carried three such tables.
