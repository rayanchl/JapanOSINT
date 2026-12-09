<!-- Current detailed rule set for: rule 4 (4, 4b, 4c, 4d), fetching is not emitting. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

## 4. Fetching is not emitting — prove the second one

Probe PASS says an endpoint answers; it does not say the engine turns records into `intel_items`.

- Run the batch gates, then `python3 native/tools/audit_batch_emit.py <manifest> --bin ./bin/japanosint --jobs 6` before believing a batch; `DROPS_EVERYTHING` is the verdict that matters. `make batch-gates MANIFEST='../docs/candidate-sources-batch<N>.*.txt'`.
- Pivot rows: manifest-driven `audit_batch_emit.py`, never the registry sweep (asks no entity).
- `audit_registry_emit.py --match` is a regex on SOURCE ID; zero rows selected reads as clean. `SLOW` is unmeasured; re-run each `FETCH_FAILED` once.
- Gate and engine disagree: reproduce the tool's exact invocation; check the build's exit before trusting a measurement.
- `audit_registry_emit.py` pins a copy of the binary at startup so a concurrent `make` cannot break it (`--no-pin` opts out).

- Verdicts: `SIZE_CAPPED` (hit `--file-limit`; raising `--timeout` cannot move it) is unmeasured like `SLOW`. `ulimit -f` counts blocks that differ by shell: `tools/jo_ulimit.py` measures it; `--workdir /dev/shm` costs `--jobs x --file-limit` of RAM.

### 4b. Emitting is not storing either

`records=N` counts `emit()` calls; the sink upserts on `remote_key`, so colliding keys report a healthy N and store one row.

- Read `stored=` on the run line next to `records=`; `stored` is DISTINCT-UID. `UID-COLLISION` means the row's identity is wrong or the walk drifts. `notices=N`, `failed=N` follow.
- `id_keys` is a manifest declaration, not the upstream's identity. A dimension (country on a weekly series) discards the series. Declare identity unique per record, not per group.
- In `id_keys`, `+` COMPOSES and `,` CHOOSES (`a+b,c` = a+b else c). Use `+` for tuples. A single `--run` cannot see a key unique in one page and repeating later; measure over many pages and the whole cycle.
- A name is not a measurement: ask the upstream for one value of the key (`uin` restarts each session; `noe_id` covers several investigations). Prefer the upstream's own row id (`:id` needs `$select=*,:id`; `_about`).
- The in-page content-hash guard keeps differing records and collapses byte-identical ones. Where the hash fallback beats a "real" id (CPD case numbers), keep the fallback; compare against the row's current loss.
- VJSON precedence list (`id`, `uid`, `guid`, ...) finding nothing keys on the first scalar; use `VJSON_KEYED` / `VJSON_IDKEYS` (`_vjson_idkeys.inc`, same `+` semantics). Delete the `VJSON(...)` block you replace.
- A collision that is really a skip is the worst shape: an unordered offset walk serves one record twice and skips another with no trace.
- UID-COLLISION of exactly one page size on a `page_walk` row is the walk's page-1 probe; bind `&page=1`, do not widen `id_keys`. An inclusive cursor repeats one record per boundary; same advice.
- A COLLISION verdict is a ranking, never a budget of loss, and most of a list is stale: the verdict counted a disclosure as a lost record (`emitted` includes notices), the sweep predates a fix, or the in-page guard already kept differing records. Re-measure first; check the tree before calling a row open; a re-read pair separates a key defect (same number twice) from drift (moves), over weeks only with care.
- The discriminator is the EMIT BATCH, not the request: a guard spans one array; a row's request count says nothing until you know how many times it emits.
- No-key fallback is a DIMENSION: VJSON keys `hash(title,link,date)`, hpengine the record's first scalar, only VGEO hashes the whole feature. `tools/audit_distinctness.py` (`--try-key`) compares a candidate with the ceiling AND the row's current loss; a key resolving on no record is `KEY_UNMATCHED`, never healthy. Apply a key only after the ENGINE has run the whole collection on it; two pages can be too few.
- `id_keys = "$record"` (hpengine) keys a record on a hash of its own fields, skipping `:`-prefixed platform names, `_` engine names and `detail.`: for a register with no identifier on a platform that re-mints row ids. Byte-identical rows store once and a revised row arrives as new. A new key is checked against the distinct count of the DATA, not its own fixtures.
- Socrata `:id` is minted when a row is created and churns on a wholesale replace (`tools/socrata_id_churn.py`); prefer a measured publisher key. `awc-obstacles`-style seam inflation is invisible to counts; the run line prints the guard's flagged count.
- `occurrence_rows=1` is declared on every register of events in a file (65 Tokyo crime/precursor rows) and NOT on count tables (`crime-statistics`). A hand-picked "do not probe" tiny-loss class hid 19 one-page rows: a one-page read is `ONE_PAGE_ONLY`, not a measurement.
- A name/title key change is an identity change when a row has no `id_keys` (title is the identity): re-run through the engine after a title pass.
- Parsing: check one record's `properties` the first time a non-comma CSV ships; the record count says nothing about fields.

### 4c. Two tools reading one manifest must read it the same way

- `native/tools/manifest.py` is THE manifest parser; it reports duplicate keys, never resolves them. Do not write another. A stray `\;` swallowing the next opt is rejected by name.
- `native/tools/jo_tls.py` is the one TLS context for tools (verification stays on; only the cipher level is lowered); a tool that cannot see what the engine handles reports live sources dead.
- Read the TLS error, not the word "TLS": `no_local_issuer`, `expired`, `hostname_mismatch`, `self_signed`, `unrecognized_name`, `handshake` have different remedies (`http_last_tls_cause()`). Missing intermediates go in `native/data/tls/extra-intermediates.pem` (never self-signed).
- In a proxied container TLS terminates at the egress gateway, so a `no_local_issuer` reading taken here is about the gateway. Control with a host known to work (and the publisher read directly with `openssl s_client`) before trusting a TLS cause. Peer resets can be OUR egress (`ws_closed_mid_exchange`, `/__agentproxy/status`).

### 4d. Answering is not answering THE QUESTION

- An entity pivot whose API ignores its filter returns an unrelated collection with HTTP 200. Run `python3 native/tools/probe_hp_batch.py docs/candidate-sources-batch<N>.*.txt --check-filter` once per batch; `FILTER_IGNORED` is fatal (drop or re-point).
- A Socrata `/api/catalog/v1` needs `domains=` and `search_context=`; an FDSN node runs only some services (ask `/fdsnws/<service>/1/version`).
- Send a control parameter (`frobnicate=7`, `sort=notacolumn`) before believing a sort or filter works. A 400 tells you a shape was rejected, only an unknown field inside a well-typed value tells you the order is honoured. An unrecognised parameter can FILTER (Gazette `sort-by`); compare the upstream total before and after.
- Scheduled rows are pivots frozen at authoring time: `tools/audit_scheduled_filter.py` asks one member of a URL family for a value that cannot exist. A redirect that drops the query string (data.go.jp to data.e-gov.go.jp) ignores every filter: read the redirect chain before blaming the API. A Socrata domain catalogue is not scoped to its domain (`domains=`, `search_context=`).
- Read the body on a 200: error pages, PHP warnings, `code=500` envelopes and maintenance pages arrive as successes.
- A pivot's accepted entity types and its sample live in `core/route_labels.def` (`RL("ID", "primary|accepted", "sample")`); a sample is kept only when a live call with it answered DATA, never a private individual. `pivot_sweep.py` asks a row's own sample first; judge a pivot by its own sample, not a generic word. `--list-pivots` prints `route_types` and `route_sample`. Detail: `docs/history/batches-and-tooling.md` (pivot repair 2026-12-06), `docs/pivot-repair-2026-12-06.md`.

History: `docs/history/rule4-emit-store-identity.md`, `docs/history/manifest-parser-and-tls.md`.
