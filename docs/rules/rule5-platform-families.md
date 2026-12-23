<!-- Current detailed rule set for: house rule 5 (one service per platform; every pivot says what it accepts). CLAUDE.md at the repo root is the summary; the text below is the full current rule text. Dated history and measurements: docs/catalogue-audit-2026-12-06.md. -->

## 5. One service per platform; every pivot says what it accepts

### Platform families

- A platform that many institutions run (WEKO3, DSpace, CKAN, FDSN, MediaWiki, Mastodon, RIPE DB, …) is ONE routable service: a family row in the table in `native/core/source_family.c` (`FAMILIES[]`), registered and run by `native/collectors/sources/platform_families.c`.
- Membership is recomputed from the registry on every start: a member is any entity pivot whose URL matches the family's `.pattern` (fnmatch), or, for fused exact-duplicate endpoints, one of the ids the family lists (`TWINS(...)`). A new tenant row whose URL matches joins its family with no other change.
- Members keep their ids, stay registered and stay runnable by id (`--run <id>`, `/api/intel/sources/:id/run`). They are hidden from the LLM's phase-1 menu; the family row is shown instead, and its run fans out to the members.
- A new platform with several tenants gets a family row, not N menu entries. `native/tests/unit/test_source_family.c` holds a member floor per family, so a pattern that stops matching fails the build.
- A family's description says what the PLATFORM answers, in the members' own terms; it names no member it does not fan out to.
- Fused twins (the same endpoint authored twice) run one after another through one per-run response memo (`http_memo_new`, `core/httpclient.h`), so the endpoint is fetched once.
- Hosted families (`.hosted = 1`, owner's request of 2026-12-23): the family's id is a hand-written collector that registers itself and calls `platform_family_fanout()` as one of its legs; `platform_families.c` does not register it. Its `member_ids` may be hand-written entity pivots. Members are hidden from the menu like any family's, and the fan-out files the same member-count notice, but the dispatcher does not let that notice decide the host's status (it speaks for one leg). The one today: `SOCIAL_USERNAME`, whose members are `BLUESKY_ACTOR_SEARCH` and `MASTODON_ACCOUNT_SEARCH` (the latter claimed from `MASTODON_ACCOUNTS`, since a named member is claimed first).

### What a family run reports

- Any data means data: a run in which any member stored records is a data result, even when other members failed (owner's decision, 2026-12-12).
- The counts are stated in-band, never only in a log: every run files a family notice with `members`, `members_asked`, `members_answered`, `members_failed`, `members_quarantined`, `members_not_run` and `members_not_asked` (plus the ids of the failed, quarantined and not-run members), and a status: `ok` (records; the counts still say who failed), `no_data` (no records and every asked member answered: an honest empty), `members_failed` (no records, some member failed, was benched or never ran), `fetch_failed` (nothing answered).
- A gate (an index such as CiNii IRDB for WEKO3) may decide that the platform has nothing for the entity, but it does not narrow the fan-out to the tenants it names: the notice says on every run that an index zero can still miss a record.

### Every pivot says what it accepts

- Every entity pivot carries an entity-type label:
  - hpengine rows: derived from the parameter `{q}` is bound to;
  - hand-written `run()` collectors: declared with `source_def.accepts`, or recorded with the evidence for it (file:line of the request) in `native/core/source_accepts.c`;
  - families: `.accepts` in the family table.
- `text` means a free-text search. Never guess a label from a source's name.
- An empty answer is `empty`, not `failed`; a missing key is `gated` (`jo_needs_credential`).

### Deliberate limits (current)

- Phase 1 is not filtered by entity type (types are not known until the analysis that also picks phase-1 services); the type filter applies from round 2.
- Some hand-written pivots stay unlabelled: those whose 2026-12-13 reading was gated, refused, unanswered or empty, fixed pages that only filter their own links, PASSWORD_CHECKER (a password is not a vocabulary type) and CWE ids. The list and the reasons are in `docs/catalogue-audit-2026-12-06.md`.

Open items and measurements: `docs/catalogue-audit-2026-12-06.md` ("Open").
