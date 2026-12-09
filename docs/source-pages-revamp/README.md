# docs/source-pages-revamp

- `collector-census-latest.tsv`: the per-collector census that `make collectors-def` last ran `tools/gen_collectors_def.py` from. It is overwritten in place.
- Until 2026-12-09, each run wrote a dated `collector-census-<date>.tsv` instead, and 29 of them built up (2026-10-11 to 2026-12-08). They were deleted that day, by the owner's decision, to keep the tree tidy. Older docs that name a dated file (`PLAN-2026-10-11.md`, `docs/audit-2026-11-14/...`) refer to a copy that now lives in git history:
  - `git log --oneline -- docs/source-pages-revamp/collector-census-2026-10-11.tsv` finds the commits that touched that file.
  - `git show <commit>:docs/source-pages-revamp/collector-census-2026-10-11.tsv` prints it.
  - `git log -p -- docs/source-pages-revamp/collector-census-latest.tsv` shows how the census changed from then on.
- `PLAN-2026-10-11.md` and `hp-table-census-2026-10-11.tsv` are the original revamp plan and its data, kept as written.
