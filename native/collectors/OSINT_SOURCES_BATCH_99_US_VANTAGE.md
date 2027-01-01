# Batch 99: US-vantage sources (2027-01-01)

Batch 99 is the sweep specified by `docs/plans/batch99-us-vantage-brief.md`. It was run from a US egress: ipinfo reported Council Bluffs, Iowa. The brief's reachability bar was met first: 15 of 20 US hosts that had failed batch 95's probe on a transport error connected from here.

There are 834 rows in five beats, `collectors/pivot/table/hp3b99_*.c`. Each row passed `probe_hp_batch.py --check-filter` and was then run through the engine (`audit_batch_emit.py`, `JO_PAGE_MAX=3`).

| beat | what | shipped | engine OK | emitted (3 pages) | stored |
|---|---|---:|---:|---:|---:|
| usrestore | batch 95 US rejections that answer from the US: Texas DPS most-wanted lists, the Missouri NSOR layer, OSCN RSS, Indiana appellate decisions, the Idaho IDOC search with a detail hop, Galveston P2C, the Charlottesville arrests table and others; each description names the old JO95_ id | 25 | 25 | 19,181 | 19,184 |
| ussexoff | state registry searches: Idaho ISP, the Missouri MSHP search and its map service pivots, the Tennessee TBI registry map service, Nebraska State Patrol, and two county layers | 50 | 50 | 30,719 | 30,650 |
| uscourts | 10 PACER `rss_outside.pl` feeds not yet in the tree, the PA Disciplinary Board attorney search with a detail hop, CalBar licensees, Indiana decisions by party, PA UJS cases by organisation, Alaska appellate party searches, Kansas and Vermont decision searches, CBCA decisions, and PA/WA/WI/UT/LA opinion feeds | 49 | 46 | 13,802 | 13,804 |
| usjail | 23 Zuercher tenants (roster and name search; they join `ZUERCHER_JAIL_ROSTERS` by URL pattern), Tyler New World (Walton FL, Camden County GA), Nebraska DCS workbooks, and SC, NC, Idaho, Connecticut and Iowa DOC searches; TDCJ on data.texas.gov | 76 | 76 | 469,320 | 469,328 |
| usrecords | 516 county parcel-owner searches on public ArcGIS parcel layers (`UPPER(owner) LIKE`, ordered by ObjectID, paged by resultOffset); 115 Socrata `$q` searches (licences, contracts, vendors, lobbyists, charities, enforcement); Florida Division of Elections contributions and expenditures; NetFile campaign transactions | 634 | 634 | 523,758 | 523,783 |

Per-row readings are in `docs/verified-sources-batch99.tsv`, manifests in `docs/candidate-sources-batch99.<beat>.txt`, probe readings in `docs/probe-sources-batch99.<beat>.tsv` and every rejection, with its reason, in `docs/rejected-sources-batch99.<beat>.tsv`.

## What the integration changed

- **50 usrestore rows were dropped as duplicates of usjail rows.** Both beats restored the same 23 Zuercher tenants and the two New World portals. The usjail copy is kept because it carries the corrected Camden County, Georgia label. Each dropped row is listed in `docs/rejected-sources-batch99.usrestore.tsv`.
- **UID collisions were measured the batch 95 way.**
  - Each colliding row was re-read with `id_keys=$record`.
  - Where that stored the same share, the collapsed records are byte-identical upstream repeats and the declared key was kept. That covers five Missouri MSHP rows, two Zuercher rosters and the NM bankruptcy opinions.
  - Florida's contribution and expenditure files repeat whole lines that are separate filings (230,886 lines, 212,405 distinct). Those two rows now key on `$record` with `occurrence_rows=1`, and the engine stores every line (230,886 of 230,886).
- **Probe PASS rows not shipped:** FILTER_UNCHECKED (SC DOC by id, NC DAC by number, one usrecords row) and the uscourts rows that failed the probe. All are in the rejected TSVs.

## Kept, unmeasured at the audit (rule 1b)

Three rows passed the probe but did not answer the engine at the audit:
- the two Kansas appellate rows (`searchdro.kscourts.gov`) answered 403 to the engine's agent;
- the Southern District of Georgia bankruptcy PACER feed was empty.

They are kept. The 403 still needs the agent bisected in `core/host_agents.def` before any verdict.

## Open, for a later pass

- **Agent entries.** `www.supremecourt.ohio.gov` needs HA_COMPAT, `www.floridabar.org` HA_CONTACT, and Guam's registry HA_COMPAT. Each was bisected by the beat agents; `host_agents.def` was not changed here.
- **Engine gaps that left rows out:**
  - `detail_html_kv` cannot pair `<td>label</td><td>value</td>`. That blocks NC DAC, CT DOC, Missouri and Idaho registry detail pages.
  - There is no zip-of-xlsx read, needed for the Missouri `msor.zip` bulk file.
  - There is no post-then-page session mode, needed for OH ODRC and the Tennessee meth registry.
  - No token splits a name into first and last, needed for the PA UJS participant search and the Texas DPS name search.
- **TLS.** MN BCA, MD DPSCS, CDCR and Puerto Rico omit an intermediate. They would need it in `native/data/tls/`.
- **Walled (not bypassed):**
  - CAPTCHA: KY, FL FDLE, WI, the TN TBI search, PR, CO DOC and WV.
  - Terms click-through: NV, NC SBI, KS KASPER and Idaho's registry modal.
  - Cloudflare: OSCN's docket search, OK and SC registries, and the CA and MA appellate searches.
  - Indiana MyCase's terms forbid robots.
