# System audit, 2027-01-01

Scope: `native/core`, `native/lib`, the hand-written collectors and tools, `client/`,
`deploy/`, CI and the docs that describe them. Three parallel readers; each finding
was traced to a trigger. "Tested" means the defect was reproduced, "read" means the
code path was traced and not run. What was not read is listed at the end.

## Fixed on this branch

| severity | what was wrong | evidence |
| --- | --- | --- |
| critical | `CA_SANCTIONS` matched nobody: Canada's XML moved to bilingual tags and the row still asked for the old ones. Every screen answered "no match" | tested on the live list (5,830 records, 0 with an old tag) |
| high | `CH_SECO` ignored every spelling variant (the tag carries attributes) and cut name lists at 512 bytes | tested on the live list (14,178 targets, 8,713 with a variant not among the main names) |
| high | `UK_OFSI` could not read its list: OFSI closed the export (409). The row now screens the FCDO UK Sanctions List; `UK_OFSI_CONSOLIDATED_XML` is listed in `docs/down-sources.tsv` | tested: "Putin" 5 records, "Lukashenko" 27, an invented name 0 |
| high | Names in non-ASCII script or with accents were not matched against the sanctions lists | tested |
| high | A 200 that is not the sanctions list returned rc 0, "nothing found" (rule 1) | tested with a maintenance page |
| high | Every list in `sanctions_world.c` stopped at 50 matches without saying so (rule 2) | tested: 50 of 221 "Bank" on OFAC |
| high | Source ids cut at 63 characters in the dispatcher: 1,376 of 11,652 pivots could not be asked; at least 14 ran a sibling and filed its answer under the id asked for | tested with the binary |
| high | A manual run of an id of 80+ characters (163 of them) never released its slot; 16 such runs refused every later manual run | tested |
| high | `POST /api/alerts/:id/test`, and saving a rule, did network work on the event loop: one silent webhook held every client | read |
| high | False truncation notice on a table ending inside page `page_max`; a `page_resume` row then spent a run past the end | tested in the harness; explains batch 92's and 96's 2,880- and 2,832-row tables |
| high | CKAN's `result.total` was not among the declared totals, so about 132,000 rows never compared what they read with what the portal holds | tested in the harness |
| medium-high | After a loop-deadline 503 a worker's late reply could answer the next request on the connection | tested with a stub handler |
| medium | Key headers such as `X-RapidAPI-Key`, `Ocp-Apim-Subscription-Key`, `hibp-api-key` followed a redirect to another host | tested |
| medium | An upload whose evidence store failed was marked committed and its parts deleted | read |
| medium | An unreadable key file was treated as empty, so the next PUT erased every stored key | tested |
| medium | `.env.example` comments became API keys under Docker and systemd (62 variables), so gated sources read as configured | tested by emulation |
| medium | The Docker healthcheck could not pass (`/dev/tcp` under dash); the documented `docker run` bound loopback inside the container | tested under dash / read |
| medium | The documented nginx config dropped its security headers on the web app, and its CSP would have blocked the client | tested on nginx and Chrome |
| medium | A search whose stream was lost could not be reopened; switching workspace left the previous workspace's runs on screen | tested |
| medium | WiGLE's key was read and never sent; the World Bank key was glued to the URL path. Both corrected, neither verified: no key here | read |
| medium | `audit_batch_emit.py` passed on uid collisions; `audit_registry_emit.py` passed when nothing was measured | tested |
| low | Writes that failed answered 200 (capture toggles, key policy, alert edits); an invite was consumed without its membership | read |
| low | `javascript:` links from upstream camera data; camera filters that hid operators and cities; `launch.sh tags` silent without `.env`; stale README/BUILD claims | read / tested |

`tools/lint_sources.py` and `tools/static_cadence_sweep.py` ran one process over the
whole tree. Both now share the work over forked workers; lint's findings and the
generated `static_cadence.def` are identical to the serial run's.

## Found, not fixed

Each needs a decision, a wider change or a credential.

1. **`/api/db/scheduler` answers 75.8 MB and `/api/layers` 17.1 MB.** The admin
   scheduler tab renders one row per source (the browser tab grew to 2 GB). Page the
   grid from `/api/sources/search`; send `source_count` in the layer catalogue and the
   members on demand. iOS reads both routes, so the three change together.
2. **Silent caps the exhaustive-use gate does not see** (rule 2): OurAirports 40,
   CelesTrak and SatNOGS 60, GBIF / iNaturalist / OBIS one page of 30, the US
   consolidated screening list's aliases (10 names in 512 bytes), Kanpo 300 a day,
   and others. `tests/audit_source_exhaustiveness.py` misses lower-case bounds and
   `MAX_*` names at the start of a word. Widen the patterns and fix the caps together.
3. **`COURT_RECORDS` always fails**: CourtListener search now needs a key and this
   file never reads one, though its siblings do. Run their implementation.
4. **Positional record keys in `sanctions_world.c`**: an insertion in a list stores
   every later person again. Keying on the list's own id changes stored uids, so it
   needs a `cleanup_stale_uids.py` pass.
5. **Dehashed**: entries of one breach collapse onto one record, and the answer is not
   paged. Needs a key to measure.
6. **`CA_SEMA_SANCTIONS_CSV`** answered 404. One reading; rule 1b applies.
7. **Alert delivery**: a failed ledger write after a webhook was sent sends it again;
   SMTP accepts a stripped STARTTLS.
8. **Smaller engine and tool gaps**: a table whose last page is exactly full and is also
   the last page allowed still files a truncation notice when the upstream declares no
   total; `audit_registry_emit.py --ids-file` ignores ids the binary does not know.
9. **Supply chain**: CI actions are pinned to tags, not commits, and nothing runs
   `npm audit` (3 findings today, all in development packages).

## How to improve the codebase, in order of return

1. **A "shape canary" for hand-written readers.** The Canadian, Swiss and
   maintenance-page defects are one failure: bytes arrived, nothing was recognised, and
   the run read as clean. A helper that files "0 records recognised in N bytes" makes
   the next format change visible the day it happens.
2. **Stop a walk at a proven end.** About 200,000 offset-paged rows make one more
   request after a short last page. 894 of batch 92's and 96's 926 tables fit in one
   page, so this is close to half of the CKAN traffic, for us and for the portals.
3. **Size budgets per API route, checked at the real registry size**, and compression.
   Nothing in `httpd.c` compresses; the two responses above were invisible on a small
   test database.
4. **Make lanes and writes enforceable.** A thread-local "on the event loop" flag that
   fails `http_request()` in test builds, and a `db_step_done()` helper with a lint for
   the 105 bare `sqlite3_step(` lines in `core/`. These two classes produced six of the
   findings above.
5. **One sanctions screener.** `sanctions_world.c` holds three bespoke parsers with
   fixed buffers beside `sanc_common.inc`. This is the most consequential answer the
   product gives.
6. **Test what is deployed.** Build the image in CI, start it from a copied
   `.env.example`, wait for `healthy`, curl the published port. That alone would have
   caught three of the findings.
7. **A browser smoke test against the real binary**, at full registry size. `check:api`
   compares paths, not shapes.
8. **Cheaper rows.** The collector tree is 364 MB of C because each CKAN row spells its
   whole `hp_source`; the binary is 458 MB. Rows that differ only in portal,
   resource id, title and description could be a compact table expanded at load, as
   `platform_families.c` already does. Build, link, lint and test-link time all follow
   this number.
9. **Split the largest units**: `fn()` in `core/httpd.c` is about 3,540 lines and
   routes are matched twice; `lib/hpengine.c` is 10,472 lines; `MapView.jsx` is 3,712
   lines in a 2.2 MB chunk.
10. **Shared helpers.** `uuid4` exists in 15 files, `ctext` in 22, `cell` in 13,
    `trim` in 11, and there are four base64 encoders.
11. **Fuzz the JSON and XML drivers** (`jsonlist`, `pagewalk`, hpengine). `tests/fuzz`
    covers csv, htmlparse, httpsrv, rss_atom, xlsx and zipread; most of the fleet
    runs through the drivers it does not cover.
12. **Move the count history out of `CLAUDE.md`.** One line is over 7,000 characters,
    a third of the file, and is read at the start of every session.
    `docs/SOURCE_COUNT_LEDGER.md` exists for it.
13. **iOS tests.** CI compiles about 58,000 lines of Swift and runs none of them.

## Not read

`core/`: result_judge, hostgate, netjail, url_override, the prompt and few-shot code,
entityapi/entitystore, intelapi, exportapi, reportapi and the breach files. SSRF
address classification and tenant filtering in those files are therefore not cleared.
`lib/`: jsonlist, vecindex, xlsx, zipread, csv, rss_atom, gtfsrt line by line. Most of
the 1,106 hand-written collectors (about 40 read in part), the generated tables, most
Swift files, and the bodies of MapView, CaseDetailPage and the weather views. No image
was built and no keyed upstream was called.
