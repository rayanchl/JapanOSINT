<!-- Current detailed rule set for: source pages API and per-source settings. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

## Source pages API and per-source settings

- `core/sourceapi.c`: `GET /api/sources/search`, `/:id/detail`, `/:id/summary` (facts only; on LLM failure status plus facts, never prose), `/api/collectors[/:key]`. `sources.status` is written after every run. Every collector row has a key (hpengine default: table file basename); there is no `osint` collector; `core/collectors.def` is generated.
- `core/source_settings.c`: the key set is CLOSED (typed, bounded, bound re-checked on read); `enabled` is separate from the value; reads plain-auth, writes operator-gated and audited (`source.setting.put`). There is NO default response ceiling since 2026-11-30 (owner's decision): `http_body_ceiling_bytes` is a per-source LIMIT, off by default; `$JO_HTTP_MAX_BODY` bounds a deployment; a caller's `http_request_max()` still applies. A transfer a ceiling aborts sets `body_ceiling_hit` on the fetch-failure record.
- Plan and notes: `docs/source-pages-revamp/`. History: `docs/history/source-pages-api-and-settings.md`.
