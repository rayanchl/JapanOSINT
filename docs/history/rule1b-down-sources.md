<!-- Added on main (2026-11-29, verbatim): Rule 1b, a source that stops working is kept and marked down. -->
<!-- CLAUDE.md holds the current rule; where this text contradicts it, CLAUDE.md wins. -->

## Added on main, 2026-11-14 to 2026-11-29

## 1b. A source that stops working is kept and marked down

The repository owner's decision of 2026-11-29. A source we found by a real
probe, on a publisher's own endpoint, is NOT removed when it stops answering.
It stays registered and is marked down in two places:

* at run time by the machinery that already exists: the fetch-failure record
  names the cause (rule 1), `sources.status` reads offline, and after 12
  consecutive failures the scheduler quarantines the row and re-probes it once
  a week (`JO_SCHED_QUARANTINE_AFTER`, `JO_SCHED_QUARANTINE_PROBE_SEC`), so a
  source that comes back is picked up without anyone restoring it;
* in `docs/down-sources.tsv`, one line per row: the date, the last reading, the
  reason, and what would bring it back. Take the line out when the row stores
  records again.

Do not put "down" in a row's name, tags or description: those are shown to
users and go stale the day the source recovers.

Still removed, because keeping them would store wrong or duplicate data: a
second reading of something another row reads; a taken-over or injected
domain; a filter the upstream ignores (rule 4d); a row that only ever stored
navigation or placeholder content. Those go in a
`docs/removed-sources-<date>-<why>.tsv` as before.

This replaces the earlier practice ("removed rather than left registered and
failing every run"). Removals made before this date are not restored
wholesale; their evidence files say which were unreachable rather than wrong,
and those can be restored from history when someone asks. The first rows kept
under this rule are the 88 on `dadosabertos.bndes.gov.br`, removed on
2026-11-23 as unreadable from the measuring container and restored on
2026-11-29.



## Added on main 2026-11-30 to 2026-12-01 (merged 2026-12-02, verbatim added lines)

**The registered count is 111,256** (2026-12-01, `make source-count` on the
merge with main, the binary's registry agreeing, both floors re-recorded):
main's 110,611 plus the 648 batch-68 removals restored and marked down under
rule 1b, less three rows that duplicated an older row once they read the same
export (`docs/removed-sources-2026-11-29-duplicate.tsv`). The same pass removed
the default response ceiling (the per-source settings paragraph has the
detail) and moved 552 more OpenDataSoft rows of 10,000 to 1,000,000 records
onto `/exports/json`, each read whole through the engine; 51 that failed, ran
past ten minutes or died were put back on paging. **The records API caps
`offset + limit` at 10,000, so a paged row on a larger dataset never reads past
its first 10,000 whatever its order: the export is the complete read.** About
100 paged rows over a million records were not tried. The 154 restored Socrata
rows carry `page_param = "%24offset"`, the spelling their URLs use.

**The registered count was 110,611** (2026-11-30, `make source-count` on the
merge of main's 110,255 with this branch's 356 batch-69 rows, the binary's
registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both floors
re-recorded from that build).

**This branch's count was 110,524** (2026-11-29, `make source-count` on the
merge of main's 110,168 with this branch's 356 batch-69 rows, the binary's
registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both floors
re-recorded from that build). Main had moved twice while this branch waited on
CI (its audit rounds and a dead real-time source cleanup), so the count is
measured on the merged tree, not added.

**This branch's count was 110,551** (2026-11-29, `make source-count` on the merge
of main's 110,195 with this branch, both floors re-recorded): 356 more
batch-69 rows — 111 feeds and
WordPress collections of Japanese prefectures and designated cities, 187 feeds
declared on non-Japanese hosts the registry already read through an API or
HTML row, and 58 WordPress collections of 18 foreign government hosts. Batch
69 is 2,012 rows in all, every one engine-measured. One lesson: **a feed a
host declares can be a second reading of what its API row already stores** —
168 discovered feeds (Lemmy instances, status pages, `cve.circl.lu` beside
`vulnerability.circl.lu`) were dropped for that, and `--discover-feeds` cannot
see it, because it compares feed URLs and not collections. List what the
registry reads on the host first. Details in the batch note.

**Main's count was 110,255** (2026-11-29, `make source-count` on the
**The registered count was 110,378** (2026-11-29, `make source-count`, the
failing every run"). The first rows kept under this rule are the 88 on
`dadosabertos.bndes.gov.br`, and on 2026-11-30 the 648 other batch-68 removals
that were unreachable rather than wrong came back the same way (forbidden
datastores, hosts without DNS, withdrawn resources, moved portals), each
restored from history exactly as it was validated. Left removed from that
file: 85 BigQuery-backed datastores that answer but cannot be paged stably,
and two duplicates. Older removal files have not been re-read under this rule.
  **THERE IS NO DEFAULT RESPONSE CEILING since 2026-11-30** (the owner's
  decision). The 64 MB default described below refused every dataset whose
  complete answer is one large export. `core/httpclient.c` still counts the
  decompressed stream, so `$JO_HTTP_MAX_BODY` bounds a deployment, this
  per-source key bounds one source (it is a LIMIT now, off by default), and a
  caller's own `http_request_max()` value still applies. What is given up: with
  nothing set, one upstream can make one worker hold as much as it sends. A
  transfer a ceiling aborts sets `body_ceiling_hit` on the fetch-failure
  record, so the note no longer blames the network. The history below is the
  record of the old default.

