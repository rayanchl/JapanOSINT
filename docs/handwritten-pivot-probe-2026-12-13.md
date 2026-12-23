# Hand-written pivots without an entity-type label: measured, 2026-12-13

Evidence only; no code changes. The per-row data is in `handwritten-pivot-probe-2026-12-13.tsv`.

## What was measured

The set is every row of `japanosint --list-pivots` with `engine == native` and an empty `entity_types` column, on origin/main at `defc5052`: **102 rows**. The header of `core/source_accepts.c` (2026-12-06) gives 89; the 13 extra rows are pivots added since then. The pivots it leaves out on purpose are the ones "the code does not speak for": crypto addresses, hashes, usernames, package names, CVE ids, satellite and callsign codes, runs that ignore the entity, and fixed pages that only filter their own links by it. Each of these was measured here instead of read.

Each row was run with `JO_DB=<scratch> ./bin/japanosint --run <ID> "<value>"`, with a fresh database for every run. Each row got the impossible value `zqxjv8kw3plm` first, then one to three well-known public values of each type its description or URL suggests (router vocabulary). A row whose first run wrote a `needs_credential` notice is `gated`, and no real value was sent to it. The counts in the TSV are data items stored in the scratch `intel_items`, with `collector-*` notice rows not counted. The notes say whether the stored items match the value. They are based on the titles and `properties` that were read, not only on the counts. Timeouts and failures were retried once. Hosts were asked at most once every 3 to 5 seconds, with at most two rows running at once.

Values used: CVE-2021-44228; the BTC genesis address; vitalik.eth and its address; the OFAC-listed Lazarus Ronin address; the USDT-TRC20 contract; the SPL Token program; lodash and requests; torvalds, octocat and pg; jay.bsky.team; Apple OUIs; the NHTSA sample VIN 1HGCM82633A004352; NORAD 25544; RJTT and KJFK; G/LD-001; indicator and dataset codes; listed Japanese companies; and public politicians. No private individual was used, and no real licence plate was tried.

## Counts per verdict

| verdict | rows |
|---|---|
| FILTERS | 45 (43 with a router type, plus PASSWORD_CHECKER and EXPLOITDB, which filter on something outside the vocabulary) |
| gated | 25 |
| FAILED | 18 |
| IGNORES_ENTITY | 10 |
| EMPTY_ALL | 4 |

- **gated**: SHIKIHO, DEFI_TRACKER, EXCHANGE_FLOW, ETHERSCAN_BALANCE, BSCSCAN/POLYGONSCAN/ARBISCAN/OPTIMISM/BASE/GNOSIS_BALANCE, UN_COMTRADE, FRED_SERIES, REALPROPERTY_REGISTRY, ZENRIN_JUTAKU, HASH_LOOKUP, LICENSE_PLATE_LOOKUP, HYBRIDANALYSIS_HASH, AISSTREAM, EQUASIS, CANADA_CHARITIES, TDB_TSR, SPACETRACK, N2YO, APRS_FI_LOC, OPENCELLID_CELL. DEFI_TRACKER, EXCHANGE_FLOW, ETHERSCAN_BALANCE and HASH_LOOKUP refuse the impossible value *before* the gate, and an ETH address or a sha256/md5 reaches the gate. That says what shape they accept (crypto and hash), but not that they return data, so no entry is proposed for them.
- **FAILED** (not evidence for anything, rule 1b):
  - HTTP 403: FSA_FINBIZ_REGISTRY, EGOV_PUBLIC_COMMENT, WASTE_HAULERS, CAA_ENFORCEMENT, JFTC_ENFORCEMENT, RADIO_STATIONS, COURT_CANLII.
  - HTTP 404: STOOQ_QUOTES, CADASTRAL_PARCELS, ADVISORY_COUNCILS, HAZMAT_FACILITIES, ASSET_DISCLOSURE.
  - HTTP 430: BLOCKCHAIR.
  - No answer or timeout: mitre-cwe-weakness-api, CHIKAMAP, GSI_HISTORICAL, BUSINESS_LICENSES, CELESTRAK_TLE.
- **EMPTY_ALL**:
  - BREACH_INDEX_USERNAME and BREACH_INDEX_PASSWORD: no local index is loaded.
  - PSKREPORTER_CALLSIGN: 15-minute spot window, and W1AW was not on air.
  - WIFI_LOOKUP: the test BSSID had no location, and no public BSSID was tried.

## Proposed `core/source_accepts.c` entries (router vocabulary)

These are for the unify-entity-types branch to fold in. The evidence line is the measured run, in the style of the existing comments.

```c
  /* measured 2026-12-13 (--run): RJTT -> stored=1; KJFK -> stored=1; zqxjv8kw3plm -> 0 */
  { "AVIATION_METAR", "identifier" },
  /* measured 2026-12-13 (--run): 1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa -> stored=1; zqxjv8kw3plm -> 0 */
  { "BLOCKCHAIN_INFO", "crypto" },
  /* measured 2026-12-13 (--run): 1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa -> stored=1; zqxjv8kw3plm -> 0 */
  { "BLOCKCYPHER_ADDR", "crypto" },
  /* measured 2026-12-13 (--run): jay.bsky.team -> stored=4; zqxjv8kw3plm -> 0 */
  { "BLUESKY_ACTOR_SEARCH", "username" },
  /* measured 2026-12-13 (--run): jay.bsky.team -> stored=25; bsky.app -> stored=25; zqxjv8kw3plm -> 0 */
  { "BLUESKY_AUTHOR_FEED", "username" },
  /* measured 2026-12-13 (--run): 1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa -> stored=1; zqxjv8kw3plm -> 0 */
  { "BTC_MEMPOOL", "crypto" },
  /* measured 2026-12-13 (--run): CVE-2021-44228 -> stored=2; zqxjv8kw3plm -> 0 */
  { "CISA_KEV_GLOBAL", "cve" },
  /* measured 2026-12-13 (--run): 1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa -> stored=51; 0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045 -> stored=1; zqxjv8kw3plm -> 0 */
  { "CRYPTO_TRACKER", "crypto" },
  /* measured 2026-12-13 (--run): uniswap -> stored=8; Lido -> stored=5; zqxjv8kw3plm -> 0 */
  { "DEFILLAMA_TVL", "company,identifier" },
  /* measured 2026-12-13 (--run): lodash -> stored=25; zqxjv8kw3plm -> 0 */
  { "DEPSDEV_PACKAGE", "package" },
  /* measured 2026-12-13 (--run): lodash -> stored=3; zqxjv8kw3plm -> 0 */
  { "ECOSYSTEMS_PACKAGE", "package" },
  /* measured 2026-12-13 (--run): https://github.com/lodash/lodash -> stored=1; lodash/lodash -> stored=1; zqxjv8kw3plm -> 0 */
  { "ECOSYSTEMS_REPO", "url,identifier" },
  /* measured 2026-12-13 (--run): vitalik.eth -> stored=1; 0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045 -> stored=1; zqxjv8kw3plm -> 0 */
  { "ENS_RESOLVE", "crypto,domain" },
  /* measured 2026-12-13 (--run): CVE-2021-44228 -> stored=1; zqxjv8kw3plm -> 0 */
  { "EPSS_SCORES", "cve" },
  /* measured 2026-12-13 (--run): 0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045 -> stored=1; zqxjv8kw3plm -> 0 */
  { "ETHPLORER_ADDR", "crypto" },
  /* measured 2026-12-13 (--run): 0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045 -> stored=1; zqxjv8kw3plm -> 0 */
  { "ETH_BLOCKSCOUT", "crypto" },
  /* measured 2026-12-13 (--run): tps00001 -> stored=581; zqxjv8kw3plm -> 0 */
  { "EUROSTAT", "identifier" },
  /* measured 2026-12-13 (--run): USD -> stored=1; JPY -> stored=1; zqxjv8kw3plm -> 0 */
  { "FRANKFURTER_FX", "identifier" },
  /* measured 2026-12-13 (--run): octocat -> stored=8; zqxjv8kw3plm -> 0 */
  { "GITHUB_GISTS", "username" },
  /* measured 2026-12-13 (--run): sytses -> stored=1; gitlab -> stored=1; zqxjv8kw3plm -> 0 */
  { "GITLAB_USER", "username" },
  /* measured 2026-12-13 (--run): pg -> stored=1; zqxjv8kw3plm -> 0 */
  { "HN_USER", "username" },
  /* measured 2026-12-13 (--run): NGDP_RPCH -> stored=229; zqxjv8kw3plm -> 0 */
  { "IMF_DATA", "identifier" },
  /* measured 2026-12-13 (--run): chris -> stored=1; zqxjv8kw3plm -> 0 */
  { "KEYBASE", "username" },
  /* measured 2026-12-13 (--run): 00:03:93:00:00:01 -> stored=1; 3C:5A:B4:00:00:01 -> stored=1; zqxjv8kw3plm -> 0 */
  { "MAC_VENDOR_LOOKUP", "mac" },
  /* measured 2026-12-13 (--run): 1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa -> stored=1; zqxjv8kw3plm -> 0 */
  { "MEMPOOL_ADDR", "crypto" },
  /* measured 2026-12-13 (--run): toyota camry 2020 -> stored=281; 1HGCM82633A004352 -> stored=2013; zqxjv8kw3plm -> 0 */
  { "NHTSA_COMPLAINTS", "vehicle" },
  /* measured 2026-12-13 (--run): toyota camry 2020 -> stored=3; 1HGCM82633A004352 -> stored=24; zqxjv8kw3plm -> 0 */
  { "NHTSA_RECALLS_VEHICLE", "vehicle" },
  /* measured 2026-12-13 (--run): 1HGCM82633A004352 -> stored=1; zqxjv8kw3plm -> 0 */
  { "NHTSA_VIN", "vehicle" },
  /* measured 2026-12-13 (--run): lodash -> stored=1; zqxjv8kw3plm -> 0 */
  { "NPM_DOWNLOADS", "package" },
  /* measured 2026-12-13 (--run): Carcharodon carcharias -> stored=30; zqxjv8kw3plm -> 0 */
  { "OBIS_MARINE", "identifier" },
  /* measured 2026-12-13 (--run): 0x098B716B8Aaf21512996dC57EB0615e2383E2f96 -> stored=1; zqxjv8kw3plm -> 0 */
  { "OFAC_CRYPTO", "crypto" },
  /* measured 2026-12-13 (--run): requests -> stored=1; zqxjv8kw3plm -> 0 */
  { "PYPI_PROJECT", "package" },
  /* measured 2026-12-13 (--run): CVE-2021-44228 -> stored=1; zqxjv8kw3plm -> 0 */
  { "REDHAT_CVE", "cve" },
  /* measured 2026-12-13 (--run): 25544 -> stored=1; ISS -> stored=15; zqxjv8kw3plm -> 0 */
  { "SATNOGS", "identifier" },
  /* measured 2026-12-13 (--run): torvalds -> stored=75; zqxjv8kw3plm -> 2 */
  { "SOCIAL_USERNAME", "username" },
  /* measured 2026-12-13 (--run): TokenkegQfeZyiNwAJbNbGKPFXCWuBvf9Ss623VQ5DA -> stored=1; zqxjv8kw3plm -> 0 */
  { "SOLANA_RPC", "crypto" },
  /* measured 2026-12-13 (--run): G/LD-001 -> stored=1; zqxjv8kw3plm -> 0 */
  { "SOTA_SUMMIT", "identifier" },
  /* measured 2026-12-13 (--run): TR7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6t -> stored=1; zqxjv8kw3plm -> 0 */
  { "TRON_SCAN", "crypto" },
  /* measured 2026-12-13 (--run): 1HGCM82633A004352 -> stored=2038; zqxjv8kw3plm -> 0 */
  { "VEHICLE_LOOKUP", "vehicle" },
  /* measured 2026-12-13 (--run): 0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045 -> stored=1; zqxjv8kw3plm -> 0 */
  { "WHALE_ALERT", "crypto" },
  /* measured 2026-12-13 (--run): torvalds -> stored=111; zqxjv8kw3plm -> 0 */
  { "WHATSMYNAME", "username" },
  /* measured 2026-12-13 (--run): NY.GDP.MKTP.CD -> stored=262; zqxjv8kw3plm -> 0 */
  { "WORLDBANK_INDICATORS", "identifier" },
  /* measured 2026-12-13 (--run): CVE-2021-44228 -> stored=1; zqxjv8kw3plm -> 0 */
  { "cve-program-record-api", "cve" },
```

Notes on the proposals:
- `identifier` covers a code the vocabulary has no specific type for:
  - OBIS_MARINE: species scientific name.
  - WORLDBANK_INDICATORS and IMF_DATA: indicator code.
  - EUROSTAT: dataset code.
  - FRANKFURTER_FX: ISO-4217 currency code.
  - SATNOGS: NORAD id.
  - SOTA_SUMMIT: summit reference.
  - AVIATION_METAR: ICAO airport.
  - ECOSYSTEMS_REPO: owner/repo.
  - DEFILLAMA_TVL: protocol slug.

  A country (name or ISO code) gave 0 on all four statistics rows, so `country` is **not** proposed for them.
- Not proposed:
  - PASSWORD_CHECKER rates any input as a password. The result depends on the value, but no router type fits.
  - EXPLOITDB filters titles by keyword: `log4j` gives 2, but `CVE-2021-44228` gives 0 even though Log4Shell is in the file. It does not accept `cve` today. In the existing table's vocabulary it would be `text`.

## Proposed reclassifications (IGNORES_ENTITY, rule 3)

Three rows return byte-identical results whatever the value: impossible, code, country or coordinates. Each is a fixed feed posing as a pivot. Candidates for `SOURCE_KIND_FEED` with an interval:
- CUSTOMS_TRADE: the same 30 anchors (大阪, 報道発表資料, 統計表一覧 ...).
- EARTHQUAKE_MONITOR: the same 20 USGS events, mostly in Alaska, for a Tokyo coordinate.
- JPX_SHORT_SELLING: the same 25 anchors, which are site navigation (先物・オプション ...). Its truncation notice reads 25 of 45.

Seven rows are fixed pages whose entity only substring-filters the page's own link text (`jo_emit_anchors(..., q, 30, ...)`). Every company, person, address and drug value tried gave 0. An empty entity gives the page's anchors, and those anchors are categories, years, page ranges or site chrome, never the names a pivot would be asked about. As pivots they cannot answer a company or person, so they are candidates for feeds over their listing pages:
- ROSENKA
- PMDA_APPROVALS: fiscal-year links (2004年度 ...).
- MHLW_LABOR_VIOLATIONS: PDF page-range links (1～15ページ ...), 30 of 916.
- MLIT_NEGATIVE_INFO: licence categories (一級建築士 ...).
- FSA_ENFORCEMENT: report titles.
- POLITICAL_FUNDS: 30 of 117, starting with the language selector (English, 中文 ...).
- DRONE_REGISTRY: 30 of 35, all site chrome (English, ログイン, よくある質問 ...).

The anchors for POLITICAL_FUNDS and DRONE_REGISTRY are page chrome stored as records. That is the problem `gov_enforcement.c` fixed with `href_must` for its six rows, and these two need the same fix whatever their kind ends up being.

## Defects seen in passing (not fixed here)

- **ASSET_DISCLOSURE**: HTTP 404 for every value, including an empty entity. The run line reads `rc=0 records=0 stored=0` and no fetch-failure notice is written. That is a refused fetch that looks like an empty source (rule 1).
- **SOCIAL_USERNAME**: the impossible username gives 2 "found" results (keybase `found:true`, Facebook). Those are false positives (rule 1, "a bot wall is not a profile"). torvalds gives 75 stored out of 78 emitted (UID-COLLISION). *Fixed; see "Re-measured 2026-12-23" below.*
- **BLUESKY_ACTOR_SEARCH**: UID-COLLISION, 1 of 5 for a handle. A person's name with a space is refused with no request (`looks_like_handle`), so the row is username-only even though its upstream is a search.
- **COURT_CANLII**: the entity goes after `#` (`canlii.org/en/#search/text=...`). A fragment is never sent to the server, so even if the 403 lifted, the server would not see the entity.
- **HN_USER**: an unknown user gives HTTP 500 from hn.algolia.com and is reported as a fetch failure (rc -1) rather than an honest empty.
- **EXPLOITDB**: the CVE id is not matched (see above).
- **Gated legs with no notice:** WHALE_ALERT gates its Etherscan transaction leg with a notice. WIFI_LOOKUP's WiGLE leg is skipped silently when its key is missing (from code, `wifi_lookup.c:202`).

## Unresolved

- 18 FAILED and 4 EMPTY_ALL rows still need a reading while their publisher answers. The candidate types the code suggests are in the TSV values column.
- 25 gated rows need keys to measure.

## Re-measured 2026-12-21

- **CISA_KEV_GLOBAL**: the 2026-12-13 reading tried a CVE id only. `vuln_world.c:184-186` also matches `vendorProject`, `product`, `vulnerabilityName` and `shortDescription`, so the row was run again (fresh scratch DB each): `Microsoft` (a vendor) `records=459 stored=459`, `Exchange Server` (a product) `records=21 stored=21`, `zqxjv8kw3plm` `records=0 stored=0`, one request each to the full catalog (2,001,245 bytes). Its label is `cve,company,package` (`core/source_accepts.c`).

## Fixed 2026-12-23 (gov sources: chrome, 404, DIPS archive)

Re-measured on main faa6ddae first (fresh scratch DB per run, `--run`), then fixed (`gov_money.c`, `infra_sensing.c`):

- **POLITICAL_FUNDS**: already fixed on main by #145 (scheduled feed, `href_must=/senkyo/seiji_s/seijishikin/reports/`): `records=56 stored=56`, every title a 公表 report (令和8年11月27日公表（令和8年分　解散分） ...), no language selector or menu. Nothing left to fix; pinned offline by `test_gov_money_chrome`.
- **ASSET_DISCLOSURE**: the 404 was fixed on main (page moved to `/statics/tetuzuki/sisan.htm`; a refused page returns -1). Measured with the old URL swapped back in a scratch build: `[sched] ASSET_DISCLOSURE fetch-failure ... rc=-1 records=1 stored=1`, the collector-fetch-failure is filed. On the live page the only anchor admitted was the breadcrumb `各種手続` (`records=1 stored=1`, empty entity): chrome. The scan is now scoped to the content container (`div#MainContentsArea2` up to `FooterBlock`); a page without it returns -1. After: `rc=0 records=0 stored=0` for an empty entity and for 岸田文雄. The content holds no link: the reports are paper, viewable in person in the 衆議院第一議員会館 reading room, so this pivot can only answer an honest empty. Pinned by `test_gov_money_chrome` (scope, missing container, a local 404 stub).
- **DRONE_REGISTRY**: chrome already gone on main (#145 parses the front page's newsLists box): `records=10 stored=10`, all notices. But the box shows only the 10 newest titles; the archive `https://www.ossportal.dips.mlit.go.jp/portal/noticeList/` (the front page's お知らせ一覧・詳細へ; the dips-reg host answers it with a CloudFront 403) held 30 notices with their full text, a superset of the 10. The feed now reads the archive, `<main>` only: `records=30 stored=30`, summary = notice body. The archive has no pager (`?page=2`, `?pageNo=2`, `?p=2` serve the same 30) and declares no total, so nothing further is walked and no bound is known. The key `dips-notice:<date>:<title>` was cut at 140 bytes, mid-character: 7 of the 30 uids were invalid UTF-8; it now holds the whole title (keys of shorter titles unchanged), 0 invalid. Pinned by `test_dips_notice_archive` (a not-the-list page is -1).

Follow-up the same day (owner: "do what's best" for ASSET_DISCLOSURE; the coordinator asked for upper-case anchors):

- **ASSET_DISCLOSURE is now a weekly feed** (`SOURCE_KIND_FEED`, 604800 s), not an entity pivot. As a pivot, every member's name came back empty. That empty was false: the reports exist, but only on paper. The feed stores ONE record, `asset-disclosure-procedure`. Its title is the page's h1 (衆議院議員の資産等報告書等の閲覧(資産公開)案内), its summary is the page's content text (what can be viewed, where, when, seven years back, whom to ask), and its link is the page itself. Measured: `records=1 stored=1`. It leaves `--list-pivots` (11,643 -> 11,642 rows). `diff_pivot_labels`: 0 NEW, 0 CHANGED, 0 REMOVED, because the row was unlabelled. It is also out of the static analysis schema's service enums (`grammars/osint_analysis.schema.json`). It had no few-shot, route-label or routing-eval entry.
- **gov_money.c anchors come from `html_anchor_next()`**, the tree's one scanner. The file's own copy read only the literal `<a ` with `href="`, so it missed `<A HREF>`, quoted-with-`'` and unquoted hrefs, `<a\nhref`, and hrefs over 800 bytes. Relative hrefs now resolve against the page (`pw_resolve_url`). Live before -> after, record counts and stored titles/links identical (none of these pages has such anchors today): POLITICAL_FUNDS 56 -> 56, CUSTOMS_TRADE 30 -> 30, GEPS_PROCUREMENT 30 of 38 (+1 truncation notice) -> same, GEPS_PROCUREMENT `工事` 0 -> 0, LOCAL_TENDERS 1 -> 1, LOCAL_TENDERS `工事` 0 -> 0.
- Still open: GEPS_PROCUREMENT (ポータルトップへ, ログイン ...), CUSTOMS_TRADE (English, よくある質問 ...) and LOCAL_TENDERS (調達ポータル) still store site chrome as records.

Second follow-up the same day (coordinator: fix the chrome of the three remaining gov_money.c rows):

- **CUSTOMS_TRADE**: now reads only `div#contentsArea` up to `div#sideNavi`. `href_must=/toukei/` is now tested on the link after it is resolved against the page URL. Before, a page-relative `../latest/index.htm` (the newest release) never contained `/toukei/` and was dropped. Live: `records=30` -> `records=23`.
  - Dropped, 12, all menu links: the global navigation (English, よくある質問, 貿易統計検索ページ, 統計表一覧, 報道発表資料) and the side menu (概況品コード, 統計国名符号表, その他のコード, 検索機能の使い方, 利用上の注意, お問合せについて, 統計閲覧場所のご案内).
  - Newly read, 5: 令和8年11月分速報発表, the three 新着 notices (貿易統計ホームページにおける公表形式の変更について ...), 他の統計表で検索したい場合はこちら, 貿易取引通貨別比率.
  - Retitled, 1: `/toukei/latest/index.htm` was 詳細な資料はこちら and is now its first label, 令和8年11月分速報発表.
- **GEPS_PROCUREMENT**: the URL serves the empty 調達情報の検索 form, and `keyword` is ignored. Results only come back from a POSTed search. All 38 anchors were portal chrome (ポータルトップへ, 操作マニュアル, ログイン, 調達情報検索 ...), so the "30 of 38" bound hid only more chrome: there was no record to read. A run now reads the page and returns -1, so the scheduler files the fetch failure. Before: `records=30 stored=31` with a truncation notice. After: `rc=-1 records=1 stored=1` (the fetch failure), for an empty entity and for 工事.
- **LOCAL_TENDERS**: `geps.go.jp/bizportal/searchKoukoku` redirects to the notice that GEPS was merged into 調達ポータル. Its one record was that notice's header link. Now `rc=-1` with the fetch failure.
- Both stay registered (rule 1b) and are listed in `docs/down-sources.tsv` with what would bring them back: a POSTed search of the p-portal form. For LOCAL_TENDERS, the owner decides between re-pointing it and retiring it as a duplicate of GEPS_PROCUREMENT.
- POLITICAL_FUNDS unchanged: 56 records, stored rows byte-identical.
## Re-measured 2026-12-23

- **SOCIAL_USERNAME** (impossible username, 2 "found" on 2026-12-13). Run with `JO_DB=<scratch> ./bin/japanosint --run SOCIAL_USERNAME <value>`, fresh scratch DB each run. On origin/main faa6ddae, before this change: `zqxjv8kw3plm` and `xq7vbn2kfw9rtz` store **0** profiles each (`rc=-1 records=0 stored=1`, the one row being the Facebook needs-credential notice). `torvalds` stores 66 profiles with no UID-COLLISION. The two false finds were already gone. Keybase's `{"status":{"code":0},"them":[null]}` was read as a user until e588cbdc (2026-12-18) required an object. The Facebook one came from the Sherlock table: `www.facebook.com/<anything>` redirects to a 200 login page, which has no "not found" phrase in it. The login-wall markers (2026-12-09) and the control-handle check (2026-12-12) in `username_osint.c` fixed it. There was no test for Keybase. `tests/unit/test_social_intel.c` now pins it through `keybase_user_of()`, which also requires `basics.username`.
  - Two defects of the same kind were left in the per-platform leg (`social_platforms.c`). (1) `i.instagram.com/api/v1/users/web_profile_info/` answers 404 with its "Page Not Found • Instagram" HTML page for `nasa` and `instagram` exactly as it does for an impossible name. The leg read any 404 as "no such user", so every real account came back as an honest empty. A 404 now counts as "no such user" only when its body is the API's JSON answer (`sp_404_is_no_user`). Reddit, X and Graph answer that way; an HTML page counts as a refusal. (2) On an impossible name the run returned -1 because Reddit answers 403 (a block page) from this host for every name. The only row it stored was the Facebook credential notice, and that notice stops the scheduler's fetch-failure disclosure, so the refusal was not recorded anywhere. Every refused platform is now named in one `collector-fetch-failure` row (`jo_failset`, scope `platform-lookups`, endpoints without query strings), whether or not anything was stored. Pinned by `tests/unit/test_social_platforms.c`.
  - After: `zqxjv8kw3plm` and `xq7vbn2kfw9rtz` give `rc=-1 records=1 stored=2`, with **0** profiles plus the credential notice plus `SOCIAL_USERNAME: 2 of 2 fetches failed` (Reddit HTTP 403; Instagram 404 page that is not the API's no-such-user answer). `torvalds` gives `rc=0 records=68 stored=69`: 67 profiles (66 before; the Sherlock sites vary from run to run), plus the same failure row and the credential notice.
  - GitHub, the same kind of defect (owner's request, same day). `query_github()` read any JSON carrying `message` as "no such user". That included a 403 "API rate limit exceeded" or "secondary rate limit", a 429, and a 401 "Bad credentials". So a rate-limited run reported that the user did not exist. `github_verdict()` now counts only GitHub's own 404 `{"message":"Not Found"}` (recorded for `zqxjv8kw3plm`) as no such user. Every other answer is a failure, named in a `collector-fetch-failure` row (scope `user-apis`), and the leg returns -1 when it stored nothing. A 200 counts as a user only when its `login` is the handle asked. `GITHUB_TOKEN` (or `GITHUB_API_TOKEN`) is now sent when set. Pinned in `tests/unit/test_social_intel.c`.
  - Reddit and Keybase in the same function, the same rule (owner's request, same day). The three lookups now share one fetch, `api_lookup()`, each with its own verdict function. `reddit_verdict()` counts only Reddit's JSON 404 (`"error":404` / `"message":"Not Found"`) as no such user. That is Reddit's documented shape, not a reading taken here: this host gets Reddit's 403 "blocked by network security" HTML page for every name. `keybase_verdict()` was measured: every answer is HTTP 200, and the outcome is in `status.code`. No such user is code 0 with `them` `[null]` or `[]`, or code 100 `INPUT_ERROR`, which Keybase gives for a value it rejects as a username, such as `a--b__`. Anything else counts as a failure: 401, 403, 429, a challenge page, a non-JSON body, another status code such as 219 `MISSING_PARAMETER`, or a user object for another name or no name. Failures go in the same `collector-fetch-failure` row (scope `user-apis`). Before, all of these read as "no user". Pinned in `tests/unit/test_social_intel.c`.
