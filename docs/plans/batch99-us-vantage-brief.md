# Batch 99 brief: the US-vantage sweep (2026-12-23)

**Run this from a machine whose traffic leaves from the US**, for example a Claude Code cloud session at claude.ai/code, or a US VPS or VPN. Check that first with `curl -s ipinfo.io/json`: if `country` is not `US`, stop.

## Why this batch exists

The owner's own PC is outside the US. On 2026-12-23 these US state government hosts gave **no connection** from it, and batches 95 and 98 rejected or skipped them for that reason:

- the sex-offender registries of Florida, Idaho, Kentucky, Missouri, Nebraska, Nevada, North Carolina, Oregon, Puerto Rico, Tennessee, Wisconsin, New Jersey, the Minnesota BCA and Maryland;
- the Missouri and Tennessee registry map services;
- about 30 Zuercher jail portals;
- Oklahoma OSCN, the Ohio and Pennsylvania attorney searches, and the Utah, Alaska, Indiana, Nevada and Pennsylvania (UJS) courts;
- CBCA and the Court of Federal Claims;
- the Hillsborough County (FL) animal-abuser API;
- Alabama ALEA's registry search, which still has to be found (the landing page answers from outside the US).

This is the mirror image of the `.gov.cn` sources, which only the owner's PC reaches: probe from the vantage that can reach the publisher.

## Candidates

- Every line in `docs/rejected-sources-batch95.*.tsv` (mainly ussexoff, uscourts, usrecords, usjail and uswanted) whose reason is a transport failure on a US host: NET_ERR, TRANSPORT_FAIL, no connection, timeout, DNS or TLS.
- The `docs/rejected-sources-batch98.*.tsv` lines with the same kind of reason (on main once batch 98 merges).
- Each listed state's official sex-offender registry and court public search, found directly.

## Steps (house rules in CLAUDE.md apply)

1. Measure reachability on 20 candidates with curl. If fewer than half connect, stop and report.
2. Check that batch 99 is free (no `batch99` file on origin/main or on any open branch). If it is taken, use the next free number. Work on the branch `batch99-usvantage`.
3. **Manifests.** Write `docs/candidate-sources-batch99.<beat>.txt`.
   - The format is in `native/tools/gen_hp_batch.py`, lines 1-125.
   - Use main's fields where needed: `session`, `form_url`/`form_fields`, `empty_when`, `entity_suffix`.
   - Ids are `JO99_<BEAT>_<NAME>`. A row restored from batch 95 keeps its old `JO95_` id in its description.
4. **Probe gate.** Run `python3 native/tools/probe_hp_batch.py <manifest> --check-filter --report-only --jobs 4 --out docs/probe-sources-batch99.<beat>.tsv`. Only PASS rows stay; rejections go to `docs/rejected-sources-batch99.<beat>.tsv` with the verdict.
5. **Generate and build.**
   - Install the build dependencies listed in `.github/workflows/ci.yml`.
   - Generate with `gen_hp_batch.py --prefix hp3b99 --batch 99`.
   - Add groups and labels in `native/tools/gen_collectors_def.py`.
   - Regenerate `collectors.def`, the static cadence and the census.
   - Run `make` and fix every warning.
6. **Engine emit audit, from this same vantage.** Run `python3 native/tools/audit_batch_emit.py <manifest> --bin ./bin/japanosint --jobs 3`, then write `docs/verified-sources-batch99.tsv`. A US-only row cannot be audited from outside the US.
7. **Families.** Rows on existing platform families (Zuercher, DSpace, ArcGIS, …) join by URL pattern. Check that they do, run `diff_pivot_labels` against main, and make sure route-eval does not drop.
8. **All gates.**
   - make, hptest, unit, selftest;
   - lint-sources (dup-endpoint at or under its baseline), audit-sources (0 findings);
   - collectors-def-check, static-cadence-check, source-count-line-check, tools-selftest;
   - the floor records, then source-floor and registry-floor, then source-count;
   - `audit_batch_pagination`.
   Then regenerate the CLAUDE.md count line.
9. **Batch note and PR.**
   - Write `native/collectors/OSINT_SOURCES_BATCH_99_US_VANTAGE.md`.
   - Push, then open a PR. Do not merge it.
   - If main moved, merge it in, regenerate the generated files (never hand-merge numbers) and run the gates again on the merged tree.

## Hard limits (owner's decisions)

- Public data only. Nothing leaked.
- No bypassing a CAPTCHA, a login, an anti-bot challenge or a paywall. No posing as Googlebot.
- Skip sites whose terms forbid automated use. Record them, along with any bulk-download or records-request alternative.
- Already measured and skipped:
  - CAPTCHA: NY, HI, AR, DE, SD, VA, MI and the tribal TTSORS;
  - terms-gated: GA, MS, KS, ME, WV, PA, CA, CO and NSOPW;
  - OffenderWatch (behind an anti-bot challenge).
- Pace requests per host. `www.courtlistener.com` is limited to 1 at a time (`native/core/host_limits.def`).
