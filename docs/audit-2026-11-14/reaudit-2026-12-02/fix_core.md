# fix_core: results for r1_core (written by the coordinating session from the agent's commits; the agent's container restarted before it wrote its own report)

- 425d5772 HIGH: the WAL checkpoint pod and the dispatch worker keep the gate-aware busy handler (`db_set_busy_ms`); lint `busy-timeout-outside-db`; test_wal_checkpoint extended.
- 2452908e MED: media, camera-still and webhook bodies are bounded now that there is no default ceiling; the per-source ceiling is bound on on-demand layer runs.
- 658dc80d MED: `http_body_ceiling_bytes` is a limit with a 1 MB minimum; comments and test updated.
- 0c9df5b6 LOW: `OPENALEX_API_KEY` through `jo_getenv`; scheduler uses `sched_body_ceiling_for`; stale comments fixed.
- 1dca07e3 CLAUDE.md: the five CONFLICT lines state what the merged code does; cadence exemption statements corrected.
Verified by the coordinating session on the merged tree: build 0 warnings, all 15 gates, full `make unit`.
