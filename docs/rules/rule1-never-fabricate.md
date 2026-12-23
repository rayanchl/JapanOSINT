<!-- Current detailed rule set for: rule 1, never fabricate data. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

## 1. Never fabricate data

Real fetch or honest empty. No fixture rows, placeholders, hardcoded source names
emitted as findings, or seeded values standing in for a failed fetch.

- A failure degrades to an explicit `error` / `not_found` / "needs credential" note, never invented content.
- A refused fetch must not look like an empty source (`records=0 stored=0 rc=0`). `lib/hpengine.c` stores one upsert-keyed `collector-fetch-failure` per (source, entity); `core/scheduler.c` (`sched_disclose_fetch_failure`) does it for every other collector (VJSON/VGEO/bespoke).
- The scheduler's notice also fires on non-zero rc with no record even if every host answered; it states only what the run exposed and never invents an `http_status`.
- A refusal can wear a success status: rate-limit pages -> measure the budget, then a gap in `core/hostgate.c`; bot walls (Imperva) -> `core/host_agents.def`. Match the refusal's own words only. A gated/maintenance/window row is reported as such (`GATED`, `POD`, `WINDOW_EMPTY`), not as a defect. A 2xx body that is not a feed is a failed fetch; collectors must not return 0 for an upstream that always has data.
- An upstream's own "nothing matched" (204, or a 404 whose BODY says so, FDSN `nodata=404`) is an honest empty; discriminate on body words, never status.
- An hpengine row declares its upstream's no-results words with `empty_when=text[,text…]` (hptest 101): a page with no record whose body carries one is an honest empty, also on a page-1 404/410; never on another 4xx/5xx, and never over a refusal (a rate-limit, bot-wall/challenge, maintenance or ASN-block body files its fetch failure even when the template also prints the no-results line, hptest 101d). Each alternative is a specific phrase measured on the live no-results page (`lint-sources` `empty-when-shape`).
- An anchor calendar whose labels are all under 3 chars files `anchors-unlabelled`; never lower the label minimum.
- A nested record (every field an object) stores nothing in VJSON; use hpengine dotted `id_keys`/`title_keys` (`EGOV_LAW_LIST_ALL`). `,` chooses so one row can key on both wrapped and flat shapes.

- A site in MAINTENANCE serves one page to every path; its remedy is WAIT, not a gap, agent or re-point. Read the body's own `<title>` (`jo_title_says_maintenance`, `lib/jocore.h`), never the whole body; `jo_body_says_maintenance` (an HTML document, statement phrases) is read ONLY on a status that already failed (JAIRO 503 has no title). Never decide a row's fate on a reading taken while its publisher is down.
- One refusal test for all five mode drivers: `hp_body_refusal_at`. A phrase test needs to know the body's kind (`jo_body_is_html`, one function `feed_body_is_html`): a declared-empty reply is never an HTML document. Cloudflare challenge marker is `cf_chl_opt`, measured; `cdn-cgi/challenge-platform` is not (it sits in ordinary error pages). `body_parsed` is omitted when the status was not 2xx.
- A fusion collector (`lib/unified.c`) returns -1 only on TOTAL upstream failure; partial stays silent. A gated upstream counts as served.
- A credential gate must call `jo_needs_credential` (one `collector-needs-credential` row, rc 0); `make lint-sources` `gated-without-notice` is unbaselined. Name the env var from the gate's own condition, not a log line.
- `return n >= 0 ? 0 : -1` is a defect only where zero cannot be honest; "honest empty, never -1" is a claim about the upstream and can be false. A bespoke collector's reasoned empty goes stale once the disclosure machinery exists.
- Re-read a row before acting on a note about it (a third of every verdict column was transient). Identical byte counts across unrelated hosts group candidates; they do not make a family, and across rows meant to differ by a filter they mean the filter is ignored.
- A 403 remedy: ask the ENGINE agent again first (40.9% of one 403 column was transient), then bisect; measure a candidate through `--run` before writing an `HA_COMPAT` line. Most remaining 403s are Cloudflare challenges no agent reaches.
- The text fetch path records its status (`feed_last_json_status()`, `feed_last_failed_body()`) so a bespoke collector can tell a maintenance 503 from a moved endpoint. (No response-size ceiling exists since 2026-12-02; see `docs/rules/source-pages-api.md`.)
- Overpass reports a failed query in a 200's `remark` field; only a remark beginning `runtime error` is a failure (`overpass_doc_runtime_error`, `lib/overpass.c`); a syntax error is an HTTP 400 HTML page.
- A taken-over domain passes probe and emit; scan item titles, then read hits. Removals still go in `docs/removed-sources-<date>-<why>.tsv`.

History: `docs/history/rule1-fetch-failure-disclosure.md`, `docs/history/rule1b-down-sources.md`.
