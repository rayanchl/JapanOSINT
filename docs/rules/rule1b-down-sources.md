<!-- Current detailed rule set for: rule 1b, a source that stops working is kept and marked down. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

## 1b. A source that stops working is kept and marked down

Owner's decision 2026-11-29: a source found by a real probe on a publisher's own endpoint is NOT removed when it stops answering.

- It stays registered and is marked down at run time (fetch-failure record, `sources.status` offline, quarantine after 12 failures with a weekly re-probe: `JO_SCHED_QUARANTINE_AFTER`, `JO_SCHED_QUARANTINE_PROBE_SEC`) and in `docs/down-sources.tsv` (date, last reading, reason, what brings it back; delete the line when it stores again).
- Never put "down" in a row's name, tags or description.
- Still removed (wrong or duplicate data): a second reading of something another row reads, a taken-over domain, an ignored filter (rule 4d), a row that only stored navigation/placeholder content. Evidence in `docs/removed-sources-<date>-<why>.tsv`.
- This supersedes "removed rather than left registered and failing". Restored so far: 88 BNDES rows and the 648 batch-68 removals that were unreachable rather than wrong (2026-11-30); older removal files have not been re-read. Rows main retired as twins/self-hops stay retired.

History: `docs/history/rule1b-down-sources.md`.
