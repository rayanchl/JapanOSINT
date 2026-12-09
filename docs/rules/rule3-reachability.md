<!-- Current detailed rule set for: rule 3, a registered source must be reachable. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

## 3. A registered source must actually be reachable

`hp_run` reaches a row two ways: an entity token (`{q}`, `{qd}`, `{qh}`, ...) in URL/body (entity pivot), or `interval > 0` (scheduled). A static URL with interval 0 never runs.

- Converting a scheduled row to a pivot needs `interval = 0` plus a `{q` token; no collector relabel. `registry_is_entity_pivot()` in `native/registry.c` is the one rule (dispatcher and `service_vec` share it).
- `make registry-floor` fails on `NEVER-RUNS` and `KIND-MISMATCH` rows. What a source IS is the explicit `.kind` (`SOURCE_KIND_FEED|PIVOT|POD|PROBE`, read only via `source_def_kind_of()`); never test the collector's `_` prefix for behaviour (pods and `PORT_SCANNER` declare POD/PROBE; a `_` collector must match).
- `.kind` (never the collector's `_` spelling) decides: `source_never_runs`, `registry_is_entity_pivot` and the cadence exemption read it; `_` is read only by the KIND-MISMATCH check (`native/registry.c`).
- `registry.c` prints `NEVER-RUNS` through `source_never_runs()`; it is not a collector-label test (the `osint` label is gone).
- Check: `python3 native/tools/audit_batch_reachable.py docs/candidate-sources-batch*.txt`.
- `osint_lookup()` resolves a unique case-fold match; an ambiguous fold is refused. Dispatch resolves a misspelling to the nearest entity pivot only.
- Every source self-registers (`REGISTER_SOURCE` or `HP_REGISTER_TABLE`); there is no separate "service" type. A row with no `.url` is rejected at registration (named on stderr); `index_url` rows still need one.

History: `docs/history/rule3-reachability.md`.
