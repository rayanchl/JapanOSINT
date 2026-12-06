<!-- Moved verbatim from CLAUDE.md on 2026-12-06; CLAUDE.md keeps the rule's opening statement and links here. -->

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
failing every run"). The first rows kept under this rule are the 88 on
`dadosabertos.bndes.gov.br`, and on 2026-11-30 the 648 other batch-68 removals
that were unreachable rather than wrong came back the same way (forbidden
datastores, hosts without DNS, withdrawn resources, moved portals), each
restored from history exactly as it was validated. Left removed from that
file: 85 BigQuery-backed datastores that answer but cannot be paged stably,
and two duplicates. Older removal files have not been re-read under this rule.
