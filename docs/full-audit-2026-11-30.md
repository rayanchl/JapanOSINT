# Full audit, 2026-11-30 to 2026-12-01

Five read-only review agents covered the code by area (storage and scheduler,
HTTP API and auth, the shared collector engines, the hand-written collectors,
the clients and gate tools). Every finding below was checked against the code
before anything was changed. The registry sweep is in its own section at the
end.

## Fixed

### Storage and scheduler

| Finding | Change |
| --- | --- |
| A batch that out-waited the 30 s busy timeout was dropped (11 batches in one 300 s boot at 24 workers) | Batched sinks queue on one mutex; a busy `BEGIN` is retried up to ten times |
| A transaction rolled back mid-batch (`SQLITE_FULL`, `IOERR`) left the rest written in autocommit and counted stored rows as failed | The batch stops at the rollback; every row of it is counted failed once |
| A `page_resume` / `window_days` position was stored before the run's last batch was written, so a failed flush skipped those records until the cycle came round | The position is stored only after the pending batch is written, and not at all when the run lost records |
| A camera seen twice in one run was merged against a row not yet written | The camera merge flushes the thread's pending batch first |
| A record lost by the final flush (the scheduler's own disclosure) was reported as a uid collision | The failed count is read again after that flush |
| A run that finished in a millisecond had its outcome overwritten by the dispatcher's provisional plan | The plan is written before the push |
| The source seed was stamped as done even when inserts failed | An incomplete seed is not stamped; a sampled test registry never prunes or stamps |
| `log_host` kept `user:pass@` and IPv6 brackets, so a URL token was stored as the host | It uses `hostgate_url_host` |
| `/api/sources/cadence` reported 300 s as the realtime boundary while applying 3,600 s | Reports the boundary it applies |

### Collectors

* `lib/threatintel.c` returned 0 when a fetcher answered NULL (a failed fetch),
  so 18 threat-intel sources read `rc=0 records=0`. It returns -1.
* Eleven collectors returned 0 on a refused fetch: `osm-changesets-jp`,
  `urlscan-jp`, `tor-exit-nodes`, `osv-dev`, `satellite-tracking`,
  `gdelt-events`, `estat-crime`, `wifi-hotspots-freespot`,
  `cam-youtube_live` (its details call), and `suumo-rental-density`, which
  also stored 47 placeholder rows when no page gave a count.
* Six credential gates returned 0 without the needs-credential notice:
  `cam-windy_api`, `cam-youtube_live`, `DEFI_TRACKER`, `EXCHANGE_FLOW`, and the
  X and Facebook pivots.
* `mlit-transaction` asked for Tokyo's 2023 Q4 on every run; the quarter is
  rendered each run.
* Four caps on records already fetched are removed (`osv-dev` 6 per package,
  `luup` 500, `note.com` 100, Finnish PRH 25).
* `social_intel.c` read a platform credential with `getenv`, so a workspace key
  never arrived.

### Engines (each with an hptest case shown to fail first, except where noted)

* An HTTP-200 JSON error document that left no records now files the
  fetch-failure record with the document's own code and message.
* A `window_days` row no longer advances past a window whose first page was
  unreadable or an error document.
* `zip_first_entry` skips a leading directory entry; a zip whose first entry
  cannot be read is an unreadable body, not text handed to the parser.
* `geojson_emit_paged`: a page-1 ArcGIS error object fails the run
  (compile-checked and covered by the unit suite's build only; no fixture).
* Overpass tiled reads say how many of 12 tiles were read and file a
  truncation notice when fewer (no offline harness; not executed against a
  failing mirror).

### API

* `GET /api/data/<id>`, `GET /api/layers/:id/geojson`, the source summary's
  sample titles and two source-detail reads carried no tenant filter, so a
  workspace's private pivot rows could be served to another workspace. They
  read the shared corpus only.
* `PUT /api/tenant-keys/:name` answered and audited a write it never checked;
  a failed write is a 503 and is not audited.

### Tools and clients

* `audit_registry_emit.py`: `records=` excludes notices, so the collision test
  forgave one collapsed record per notice. Fixed, with 13 fixtures (9 fail
  against the old logic). `collector-fetch-error` rows read `FETCH_FAILED`; a
  negative rc with records carries an `RC_NEGATIVE` note.
* `audit_batch_emit.py`: an entity token only in `post_body` is found; manifest
  fields are stripped; it has a self-test, wired into `make tools-selftest`.
* Web: `runInterval` is preferred over the stale `effectiveInterval`; "Run now"
  reloads fresh; data is cleared when the path changes. 242 tests pass.
* iOS: a `scheduled-pivot` row needs an entity (not compiled here).
* `launch.sh`: a missing suggest model skips that pod instead of aborting `up`.

## Found and not changed

These need a decision, a measurement that could not be taken here, or change
stored ids across many sources.

| Finding | Why it is open |
| --- | --- |
| `auth.c` accepts `user_metadata.email_verified`, which a Supabase user can set, as proof of a verified address for the operator list and invites | Dropping it may lock out operators listed by email if tokens carry no other claim |
| Break-glass TOTP is limited per client address only (about 2,560 attempts a minute across a full table) | Wants a global cap; a design choice |
| `PUT /api/keys/:name` writes the overlay file but the running process keeps the old key until restart | Applying it live changes the process environment under running workers |
| `opgate_check()` reads a thread-local flag set only on the event loop, so it fails closed on worker threads | Low; needs the flag carried in `auth_user` |
| Workspace-key resolver caches 8 names, hit or miss | Low; a ninth read falls back to the platform key |
| jsonlist's collision guard skips records that have an id (`code`, `key`, `identifier` are often dimensions); its uid is cut at 192 bytes | Changes stored uids on the VJSON fleet |
| hpengine's collision suffix hashes the record after the detail hop, so one record can get two uids across runs | Same |
| `zip_all_entries` / `xlsx_sheet_all` run the guard per member, not over the container; an unparseable member is not counted | Same, plus a notice to add |
| rss_atom decodes every non-UTF-8, non-.jp feed as Latin-1, ignoring the XML declaration | Needs a count of affected feeds first |
| A failed FIRST page on a resumed run clears the cycle position | A judgement call on the design |
| An over-ceiling body is downloaded again on every retry | Low |
| `soc_aggregators` (HN top 30), `soc_wikimedia` (30), `soc_supplychain` (120) cap lists already fetched | The limit may be the question; not measured |
| `fr-b50-saran-fr-calendrier-saranrss-2026-10` has October 2026 in its URL | Needs the feed's undated form probed |
| About 80 more files carry `return n >= 0 ? 0 : -1` with no `return -1`; about 30 key-reading files have no needs-credential call | Read by sampling only |
| In-memory batches are lost if shutdown's bounded wait expires mid-run | Design consequence of batching |

## Throughput

See `docs/source-scheduling-audit-2026-11-14.md`, "Throughput after the merge
with main". In short: no batch is lost any more, 24 to 96 workers is 1.77 to
2.57 runs/s, and what holds the write queue is the near-duplicate lookup.

## Verification

Build at 0 warnings. `hptest`, `pagewalktest`, `rsstest`, `lint-sources`,
`audit-sources`, `source-floor`, `registry-floor`, `tools-selftest` pass. The
full unit suite passes on the tree with every change above. `launch.sh up`
starts the server and scheduler (health 200, 370 runs in about 100 s at 40
workers, no refused write).
