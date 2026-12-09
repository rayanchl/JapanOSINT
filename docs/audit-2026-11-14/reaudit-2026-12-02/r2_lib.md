# r2_lib: re-audit of native/lib (read-only, verified at cited lines)

## Findings

### L1 (high) abuse.ch Auth-Key is cached process-wide from a per-run resolver
native/lib/threatintel.c:16-39 (`abusech_init`, `abusech_auth_header`).
`abusech_init` reads the key with `jo_getenv("ABUSE_CH_AUTH_KEY")` and stores the header in the static `g_abusech_hdr`. It runs under `pthread_once`, so it runs once per process.
`jo_getenv` (lib/joenv.c:171) asks the thread-local workspace resolver first. core/osint_dispatch.c:1038 installs that resolver for a pivot dispatched for a workspace.
If the first caller is a workspace pivot, that workspace's saved key becomes the process-wide header. Every later run uses it: scheduled shared-corpus runs and other workspaces' pivots.
If the first caller has no key, `g_abusech_ok` stays 0 for the life of the process. A key saved afterwards never takes effect without a restart.
The code contradicts its own contract in source.h:278-286: "a workspace's key must never be visible to a run on another thread".
Fix: do not cache. Resolve and format the header per call into a caller or thread-local buffer, and drop the `pthread_once`.

### L2 (med) hp_run reads key_env with raw `getenv`, a second credential reader
native/lib/hpengine.c:4999-5000:
`key = hp_run_key_for(s->key_env); if (!key) key = getenv(s->key_env);`
CLAUDE.md says credentials go only through `jo_getenv`/`jo_env_*`, and "a direct getenv of a credential is a workspace key that never arrives". Two parallel mechanisms exist for the same job:
- `hp_run_key_set` (thread-local, hpengine.c:4943), set at osint_dispatch.c:1026 only when `tkey` is set.
- the `jo_env_resolver` (joenv.c:166), installed at osint_dispatch.c:1038 only when `lazy`.
An hp row reached on the `lazy` path would not get its workspace key, because the fallback bypasses the resolver.
Fix: fall back to `jo_getenv(s->key_env)` and retire `hp_run_key_set`, or at least make the fallback `jo_getenv`.

Other direct credential reads in my scope, same class, lower impact:
- native/lib/mlit_ksj.c:246: `getenv(env_key)` reads a mirror URL, not a secret. Low.
- core/httpclient.c:553 (`SEC_CONTACT`) and :952 (`OPENALEX_API_KEY`) are called below the collector. A workspace key for `OPENALEX_API_KEY` never reaches them.
- collectors/sources/social_intel.c:341 uses `getenv(PLATFORMS[i].env_key)` for a presence check only.
These are outside lib/, listed for the merge owner.

### L3 (med) HP_HTML table mode never runs the refusal word test
native/lib/hpengine.c:4390: `if (st->s->table_must && *st->s->table_must) return hp_run_table(st, html);`
`hp_run_table` (4329-4337) returns 0 on "no <table> containing ..." with a stderr line only. It sets no `unreadable*` flag and never calls `hp_body_refusal`. The only html-driver call, at 4519, sits after the early return.
A table row whose 200 body is a rate-limit page, a Cloudflare challenge or a title-says-maintenance page therefore ends as `records=0 rc=0`. The first_status==200 branch at ~6460 files no `collector-fetch-failure`.
That is the invisible nothing of rule 1. The comment at 5515 ("hp_body_refusal() reached all five mode drivers") is not true of the table sub-mode.
Fix: in the no-table branch call `hp_body_refusal(st, body)` and set `st->unreadable = 1` when a flag fires, as 4519-4526 does. Do the same for `hp_run_recjar`.
`hp_run_recjar` (3860-4328) has no refusal call. Its input is not HTML-sniffed, since line 5752 covers only XML/CSV/NDJSON. Same gap for a recjar row that gets a wall page. (Not verified that any registered row uses `HP_RECJAR`.)

### L4 (low) page-ceiling notice reads JO_PAGE_MAX with a different parser than the ceiling itself
native/lib/pagewalk.c:1377-1380 `pw_env_ceiling_set` uses `getenv` + `atoi(e) > 0`. `pw_page_ceiling` (pagewalk.c:84) uses `jo_env_int_strict("JO_PAGE_MAX", 0, 1, INT_MAX)`.
They disagree on "5abc" (atoi=5, strict rejects, so the ceiling is the default) and on overflow values (atoi UB/wrap, strict rejects).
`jo_page_ceiling_describe` (1383-1387) can then say "an operator set JO_PAGE_MAX" while the walk used the declared or default ceiling.
Fix: `return name && jo_env_int_strict(name, 0, 1, INT_MAX) > 0;`.
pagewalk.c:114 (`JO_PAGE_WALK`) also uses raw `getenv`. It is a presence flag (the joenv.h comment allows this), so it is fine.

### L5 (low) second URL-parameter setter and reader in hpengine, with a fragment bug
native/lib/hpengine.c:316 `hp_url_set_param` duplicates `pw_url_set` (pagewalk.c:293), and `hp_url_num_param` duplicates `pw_url_int`. They are the hp offset path (5959-5961). `jsonlist_next_page` does not move that path.
Divergence: `hp_url_set_param`, when the param is absent, does `snprintf("%s%c%s=%ld", url, ...)`, so it appends after a `#fragment`. `pw_url_set` splits the fragment off first (pagewalk.c:296).
A row URL with `#frag` and a page_param not yet in the URL gets a malformed continuation. Rare.
Also the "found" loop starts at `strchr(url,'?')` and walks `&` without stopping at `#`.
Fix: have hpengine call `pw_url_set` / `pw_url_int`.

### L6 (low) second hardcoded cursor-name list inside `pw_next_page`
native/lib/pagewalk.c:1090-1092: `static const char *const PNUM[] = {"page","p","pageNumber","pagina","pageNum"}` is separate from `PW_CURSORS` (declared-total page cursors, PWC_TOTAL_PAGE) and the `PW_PAGERS` cursor column. One more list of page-number spellings to keep in sync. It does not decide differently today, but a new spelling must be added in three places.

### L7 (low) key-list truncation check covers 4 of the 6 lists that go through a 512-byte buffer
hpengine.c:6816-6824 checks `id_keys`, `title_keys`, `date_keys`, `link_keys`. `body_keys` (hp_pick_s at 2105, `buf[512]` at 1032) and `detail_key` / `require_keys` (hp_seed_declared_keys, 1767-1772, `buf[512]`) are cut silently by the same `snprintf(buf, sizeof buf, "%s", ...)`.
Fix: add `body_keys` and `detail_key` to the registration check.

### L8 (low) int arithmetic in hp offset walk
hpengine.c:5959: `(long)(page_start + (page + 1) * step)`. The sum is computed in `int` and cast afterwards. `page_start` is bounded at <1e9 (5395), `step` is `page_size` or `page_records`, and `page` is below `page_max`.
Overflow needs `page_max * step` above about 1.1e9, which is not reachable today (`page_max` is typically below 1e3). Cast the operands to `long` first to remove the latent bug.

### L9 (low) second case-insensitive HTML test and second case-insensitive search
- native/lib/rss_atom.c:752-753 re-implements the HTML check with `jo_strcasestr(xml,"<!doctype html") || "<html"` instead of `jo_body_is_html` / `feed_body_is_html`. CLAUDE.md: "one function `feed_body_is_html`". Behavioural difference: the rss test scans the whole body, with no leading-'<' and 2 KB sniff limit. It is used only for the message text. Low.
- native/lib/feedlib.h:64 `feed_ci_contains` is a second case-fold substring search beside `jo_strcasestr` (jocore.h:234). The comment gives a link-dependency reason (hptest links hpengine without feedlib). It is deliberate, but it is a second implementation.

### L10 (low) second clock helpers still present
joclock.h says it replaced nine private copies. Remaining in scope and nearby:
- native/lib/vecindex.c:22 `wall_ms` (identical to `jo_wall_ms`).
- native/lib/hpengine.c:1358 `hp_mono_sec` (raw `clock_gettime`).
- native/lib/overpass.c:245-252, 333-355 inline `clock_gettime`.
- native/lib/probe.c:22 `gettimeofday`.
Outside lib: core/embed_pod.c:227 `wall_ms`, core/loopdl.c:12 `mono_ms`, core/collector_ttl.c:17 `now_ms`, core/llm_fault.h:26 `llm_fault_now_ms`.
None is wrong. They drift from the stated "one clock helper" rule.

### L11 (low) exported or inline functions with no caller anywhere in native/
Verified by grep over `*.c`, `*.h`, `*.inc`, and py/Makefile for the comments:
- pagewalk.h:128 `jo_resolve_link` (definition pagewalk.c:570 only).
- pagewalk.h:274 `pw_failed_page_reason` (pagewalk.c:1497).
- pagewalk.h:275 `pw_cut_remedy` (pagewalk.c:1506).
- jsonlist.h:117 `jsonlist_page_max` (jsonlist.c:1217, plus a comment in tools/gen_detail_hop_upgrade.py).
- jocore.h:787 `jo_get_st`.
- vecindex.h:249 `vecindex_item_state` is only a comment saying it was removed.
Not dead: `jo_page_ceiling_describe`, `pw_body_fp`, `pw_fnv_str`, `jsonlist_fps_has`, `vecindex_fire_hooks`, `vecindex_coverage_compact`, `vecindex_register` and `jo__last_status_slot` are called inside their own .c/.h.

## Checked and sound
- ONE paging path:
  - `jsonlist_next_page`, `jsonlist_declared_total` and the other `jsonlist_*` helpers are thin aliases for `pw_*`.
  - The declared-total list is the single `jo_declared_total`. The XML and HTML variants (`pw_declared_total_xml`, the HTML attribute list around pagewalk.c:600-650) are per-format readers, not duplicates of the JSON list.
  - `PW_PAGERS` is the one pager table, read by `pw_next_page`, `pw_seed_cursor` and `pw_declared_size`.
  - hpengine reaches the paired decision through `pw_next_page` (hpengine.c:2909). Its own `page_param` arithmetic and `{page}` template branch (5944-5961) are declared row opts, not a second pager list.
  - No stray `"totalResults"`, `"startIndex"` or `"nextPageToken"` literals remain outside pagewalk.c.
- Rule 1/2 functions exist and are called:
  - `hp_body_refusal_at`: the JSON, CSV, XML and NDJSON drivers call it via the `hp_body_refusal` macro. HTML calls it at 4519, and the pre-driver arm at 5752. The refusing-status arm (5539) passes the real status.
  - `jo_body_says_maintenance` is read only when `status >= 400` (hpengine.c:2536). `jo_title_says_maintenance` is called in one place only.
  - `hp_status_is_declared_empty` wraps the single `feed_status_body_is_declared_empty` and is used at 5510 and 6464.
  - `hp_detail_admit` is the single admit point (2068).
  - `jo_needs_credential` is called at hpengine.c:5010 and 6452 and in threatintel.c:74.
- `pw_url_set` and `pw_set_num` sizing is correct: cap includes name and 48 slack, and the replace branch bounds-checks. `pw_resolve_url` cap is strlen(base)+strlen(ref)+8 and every `snprintf` writes within it.
- `seen_set` / `seen_hset`: the index is rebuilt at 50% load and the hset reports `inexact` on failure.
- `unified_collect`: returns -1 only when `served==0 && n<=0`, and a gated (rc 0) upstream counts as served, per rule 1.
- `hp_source` fields vs `gen_hp_batch.py` STR_OPTS/INT_OPTS: no field is unread and no opt is missing. A comma-aware parse of the struct against both lists shows the only differences are core fields (id, name, url, headers, ...) that the generator takes as positional columns.
- Key-list overflow at registration is detected for 4 lists (see L7 for the gap).
- joenv.c: the resolver is thread-local, `jo_getenv` falls back to `getenv`, and the typed readers are consistent.
- No `_vgeo*.inc` exists; the `_vjson_*.inc` files are at native/collectors/sources/ and I did not review them.
