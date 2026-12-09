<!-- Current detailed rule set for: embeddings, thresholds, tenancy, CORS. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

## Embeddings, thresholds, tenancy, CORS

- One vector library `lib/vecindex.{c,h}`; never `ALTER … RENAME` a vec0 table; never mix models in one index. `embedding-backfill` (`core/embed_pod.c`) embeds on a worker thread; queries never embed on the event loop.
- Every similarity threshold lives in `core/thresholds.{c,h}` and is read with `threshold_get("<key>")`: never a module `getenv()` or bare constant. Resolution: DB override > env var > compiled default; edit through `/api/admin/thresholds` (operator-gated, audited). A new cut-off gets a row there. Cut-offs on the production model must exceed about 0.85 to reject anything; do not change values without labelled positives (`tools/measure_thresholds.py`, `docs/measured-thresholds-2026-10-23.md`).
- Tenancy: OSINT records are one shared corpus (tenant `legacy`); what a workspace authors is readable by its members, edits stay with the author, nothing crosses workspaces; case VIEWERs read only. Search history records committed searches only, never per keystroke.
- Infra audit guarantees (SSRF/hostgate, `core/netjail.c`, bounded LLM lanes, hash-chained audit log): `docs/history/infra-audit.md`.
- CORS is an explicit allow-list: `JO_CORS_ORIGINS`; unset sends no CORS header.
- Collectors read credentials through `jo_getenv()`/`jo_env()` (`lib/joenv.c`: thread-local workspace resolver, then the environment); hpengine rows use `hp_run_key_for`, then `getenv`. A direct `getenv` of a credential is a workspace key that never arrives; the deliberate ones are process-level (Supabase/JWT/break-glass, `SEC_CONTACT`).
- Source pages: `/api/sources/:id/detail` carries `sched`; main's `fetch_log.bytes_fetched` and ` bytes=N requests=M` run line, `--list-sources`, `--collector-census` and `make collectors-def` stay.
- Search routing is type-first with deterministic checks between the model and dispatch (`core/pipeline.c`, `core/route_types.{c,h}`, `reconcile_entities`); every correction is a stage NOTICE, never silent. A change to routing is measured with `japanosint --route-eval docs/routing-eval.tsv` before and after. A new hand-written pivot that takes a shaped entity gets a row in `core/route_types.c`. `JO_ROUTE_TYPED=0` restores the old menu. Detail: `docs/history/embeddings-and-thresholds.md` (2026-12-04 section), `docs/routing-eval-2026-12-04.md`.

History: `docs/history/embeddings-and-thresholds.md`, `docs/history/infra-audit.md`.
