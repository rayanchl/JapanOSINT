# CLAUDE.md merge report

Merged /home/user/JapanOSINT/CLAUDE.md: 36,244 bytes (under 40 KB), 0 conflict markers. Shape: ours plus main's new rules as terse bullets.

## History (verbatim)
main's diff vs fork: 23 hunks, 2,142 added lines (incl. the 15 changed lines' new text). All appended under "## Added on main, 2026-11-14 to 2026-11-29" in: rule1-fetch-failure-disclosure (6 hunks), source-count-ledger-notes, tls-and-agents, batches-and-tooling (3), rule2-exhaustiveness-and-paging, ci-and-tests, cadence-and-scheduling, rule3-reachability, rule4-emit-store-identity (2), manifest-parser-and-tls, embeddings-and-thresholds, infra-audit (3); new file rule1b-down-sources.md (section 1b verbatim).
Verification script: 1,975 non-blank added lines, 0 missing from docs/history/.

## Rules added from main (one line each)
- 1b (new section): down sources kept and marked down; docs/down-sources.tsv; quarantine knobs; what is still removed.
- R1: maintenance page = WAIT (title test; body route only on failed status); one refusal test for all drivers, cf_chl_opt marker; fusion collectors -1 on total failure; credential gates call jo_needs_credential (gated-without-notice lint); `n>=0?0:-1` tautology; honest-empty claims can be false; re-read before acting on a note; identical byte counts group candidates; 403 remedy order (engine agent first); text path records status; export over body ceiling; Overpass remark unmeasured; taken-over domains.
- R2: detail-self-hop query-filter shape; detail schema block can supply identity; one-response exports; page_param spelling; unknown PAGERS (perpage/RecordCount); 512-byte key list; detail clock budget.
- R3: NEVER-RUNS via source_never_runs().
- R4: SIZE_CAPPED verdict and ulimit blocks; collision lists are stale rankings; emit batch discriminator; no-key fallback is a dimension, audit_distinctness.py; Socrata :id churn; occurrence_rows scope; title-is-identity; scheduled-row filter audit; redirect dropping queries; Socrata catalogue scope.
- Engine/process: JO_UNIT_MATCH/JO_UNIT_SKIP; unit seed template; JO_CONTACT_MAILTO; private-address block by default (http_request_service/strict); JO_TRUSTED_PROXIES/req_client_ip; run every gate on merged tree; commit merges at once; batch 69 renumber, wp_title_scan, classify_staged_hosts; threshold_label.py; scheduler stride/clock-step/restart rules.

## CONFLICT(main vs branch) lines in CLAUDE.md
1. Real-time rows: main exempts transport and declared <3600 s from the cadence policy (cadence_exempt_reason) and reserves 64 queue slots for <300 s rows; ours says real-time feeds are held at the policy.
2. JO_SCHED_WORKERS: main 40 (ceiling 128; 24 before); ours 96 (clamp 1-256, measured 2026-11-29). Ours kept.
3. SEC contact: main keeps the owner's address in HA_SEC with $SEC_CONTACT_UA override; ours is the SEC_CONTACT credential. Ours kept.
4. `_` prefix: main documents it as the pod exemption convention; ours uses explicit `.kind`. Ours kept.
5. Env reader: main's jo_getenv/jo_env with thread-local workspace-key resolver (lib/joenv.c); ours one lib/joenv jo_env_* reader. Needs one API when the two joenv.c files merge.
Also: registered count left at ours (105,228) with a "re-measure after the merge" note; main's readings 110,168 to 110,255 are in history.

## Needs elsewhere
core/cadence.c, lib/joenv.c reconciliation (items 1 and 5); floors re-record after merge build.
