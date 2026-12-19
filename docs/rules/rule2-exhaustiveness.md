<!-- Current detailed rule set for: rule 2, never discard data. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

## 2. Never discard data — a source that is called must be used exhaustively

Use everything a call returns: every record, field, page, and the detail endpoint behind each hit. Nothing dropped at a seam between collector, sink, API and client. Detail: `docs/SOURCE_EXHAUSTIVENESS.md`.

- A consumer that cannot take everything may bound its own view but must state in-band how much it shows of how much exists. Silent slicing is the violation.
- Anything left unused is reported as data (`collector-truncation-notice`), not a log line.
- Page through `jsonlist_emit_paged()` (VJSON), `pw_walk`/`pw_walk_max` (`lib/pagewalk.c`) or hpengine paging. `jsonlist_next_page()` is the one per-page decision: server next link, else cursor + declared page size, else page number when the upstream's total says more.
- `make audit-sources` must stay at 0 findings (strict set `collectors/pivot/table/hp*_*.c` + `collectors/feed/generated/hp1[0-9]_*.c`, and the rest of the tree). A new finding is a regression. When you add a walker, add it to the scanner in the same change.
- Deliberate exceptions carry `/* exhaustive-ok: <reason> */` on the flagged line itself (a marker in the comment above is ignored).
- A limit spelled into a URL (`limit=200`, `$top=2`) with no paging is a discard the C scanner cannot see (`tools/audit_url_limits.py`, read not gated). A generated row inherits its probe's limit; set page size x `page_max` against the detail budget.
- Ask the upstream's default ORDER: an oldest-first slice under a limit is a lie about what the source holds (STAC `sortby=-datetime`). A keyset cursor beats a sort for drifting heads.
- `hp_detail_admit()` spends 1,000 hops or 120 s per run; unreached records carry `_detail_pending` and a `detail-truncation` notice. A detail_url equal to the row's own url is worthless (`detail-self-hop` lint, marker `detail-self-hop-ok`).
- A declared page size is not evidence the server honours it. Offset/page walks over live data need a stable sort on the row's own id and the offset bound in the first URL; a small collision there is a skip until measured otherwise.
- A ceiling can be the upstream's, served as an empty 200 (Japan Search `from+size<=2000`) or 408/400; probe one record past the ceiling before raising `page_max`.

- `detail-self-hop` also sees a hop that FILTERS its own collection by a query parameter (RPC-style `act=`/`mode=` excluded); a hop that adds nothing is removed, one that adds fields carries `detail-self-hop-ok:` with the measurement. A detail body is merged under `detail.*` and competes in the id fallback lists: declare `id_keys`/`title_keys` on every detail row.
- An export that fits one response (ODS `/exports/json`, ENA `limit=0`) beats paging: no seam, no key question. The ODS records API caps `offset + limit` at 10,000, so a paged row on a larger dataset never reads past its first 10,000: the export is the complete read (552 rows moved 2026-11-30; 51 that failed or ran past ten minutes stay on paging).
- `page_param` must be spelled exactly as the URL spells it (`%24offset` vs `$offset` appends a second offset); `make lint-sources` `page-param-spelling`. A sweep braked at `JO_PAGE_MAX=2` reads such a row OK; read the truncation notice or run `audit_cycle_advance.py`.
- A pager the walk does not know reads ONE page of a long collection (DHS `perpage`/`page`, declared total `RecordCount`); add to `PAGERS` and both declared-total lists together. A key list of any length is read whole (`hp_pick_s` copies a list over 512 bytes to the heap; until 2026-12-12 it was cut there). A path-valued detail key keeps its slashes.
- Detail budget is a count OR a clock (`JO_HP_DETAIL_SEC`); size `page_max` so the clock does not leave `_detail_pending` on a cycling row.

- Nothing a source answers is capped by size (owner, 2026-12-02 and "keep all data" 2026-12-06): the sanctions collectors read their files whole (`sanc_max_rows()`, `sanc_prefix_range()`; the `JO_SANC_*` variables still bound a deployment that sets them), and lifting a row bound can expose the key under it (the screening list's `id` is unique per LIST: `id+source`).
- The hpengine flatten drops nothing: no field count, no array length; a numeric array over 256 elements at a level (or 1,024 numbers) is stored whole as JSON text under its own key, a subtree past 32 levels as text (`<key>.#xml` for XML); `_fields_dropped` means only a failed allocation. A record's GeoJSON `geometry` goes whole to the item's geometry column and places it at its representative point (`hp_geom_capture`, `lib/geompoint.c`); the collision guard's content hash covers the geometry (`hp_content_hash`).
- A page is sized by what it costs to HOLD (a parsed tree is about thirteen times its text): a WFS page is the largest step whose measured response stays near 32 MB (`tools/wfs_sweep.py`), a DKAN page under 2.5 MB because wide pages are cut short under concurrency and the cut is cached (`tools/dkan_sweep.py`).

History: `docs/history/rule2-exhaustiveness-and-paging.md`, `docs/history/batches-84-86-caps-static-cadence.md`.
