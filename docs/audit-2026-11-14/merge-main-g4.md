# g4 merge report (in progress)
## sources/ (done)
- _ncbi_esummary.inc, cert_distro_json, cert_first_teams, cert_nvd_cpe, cyi_atlas_anchors, cyi_pdns_mnemonic, eni_*(4), finance_markets_crypto, geoeo_uk_flood_stations, procure_pivot, reg2_sk_rpvs, sanc_echr_hudoc, sanc_govinfo_uscourts, soc_package_search, tsp_ised_spectrum_sites, wayback_jp: page-max env reads replaced by main's jo_page_max_for (include lib/pagewalk.h); union (procure/nasa_firms keep both includes)
- abuseipdb, bluesky, crtsh, gdelt, gtfs_jp, netlas, threatfox, trickest, nasa_firms: ours (jo_env_*_strict)
- shadowserver_jp: main's ss_tally + our jo_env_long_strict
- certstream_jp: union (ours oversize check + main's msgs==0 silent-stream message)
- bird_flu_outbreaks: ours (exhaustive-ok marker)
## feed/generated (partial)
- hp17_*_aid_1 (11 conflicted): took main whole (main fixed the SAME d-portal ignored-filter via `from=act,trans,country&country_code=XX` join + orderby + page_resume, removed the merged-sibling detail hop; ours `trans_country=` url superseded). Files now byte-identical to origin/main.
- hp16_us_research_1: main (unpaywall-doi removed by main, stays removed; ours had only edited it)
- hp17_kr_courts_1, hp17_kr_legal_1, vsrc_legal_2: main's key name LAW_GO_KR_OC + main's VJSON_KEYQ for gov-kr-law-search (ours moved that row into the hp table; dropped it there to avoid a duplicate id). hp17_kr_legal_1 == main.
- vsrc16_jp_research_1, vsrc2_culture_1, vsrc_economy_1, vsrc_government_3 (page_max), vsrc_infrastructure_1: main's jo_page_max_for (lint-friendly, same variable honoured both ways)
- vsrc_government_1/2/3, vsrc2_government_2, vsrc2_government_4 rows: main's URL/macro (date tokens, order=createdAt, VCSV_IDKEYS) + OUR collector label (world_gov_*, jp_gov_tokyo)
- pivot/table hp3_research (JO_CONTACT_MAILTO), hp3b19_apac (5 law.go.kr rows: main's LAW_GO_KR_OC), hp3b22_deeparchive (OpenAlex key gate), hp3b63_euods (one row onto /exports/json): main
- hp3b53_arcgislayers: main's re-pointed name text + our .collector label
- pivot/table hp3b44_usgov (49 hunks), hp3b47_wdgov (52), hp3b48_igo (14, one hunk held two rows): every hunk was a whole row main REMOVED (twins/dead) that ours had only re-labelled; removed (115 rows). Verified by script each hunk was a complete row with empty theirs side.

## Counts
- rows removed by main that ours had edited: 115 (hp3b44 49, hp3b47 52, hp3b48 15 rows in 14 hunks) + unpaywall-doi + gov-kr-law-search hp copy dropped (main keeps VJSON_KEYQ)
- rows with both sides' edits combined: ~14 (vsrc_government_1 x3, _2 x1, _3 x3, vsrc2_government_2 x1, _4 x2, hp3b53 x1, plus the page-max helpers in ~20 hand-written collectors)

## Competing designs
- d-portal: ours (`trans_country=` + orderby=aid,trans_id) vs main (join `from=act,trans,country&country_code=XX`, orderby aid,trans_day,trans_value,trans_code, hop removed, page_resume). Same defect fixed by main -> main taken; files equal origin/main.
- law.go.kr: key name ours KR_LAW_GO_KR_OC vs main LAW_GO_KR_OC; main's taken everywhere in my files (all KR_ references gone). gov-kr-law-search: main's VJSON_KEYQ (gated) kept, our hp-table copy dropped (one id only).
- env/page-max: main's jo_page_max_for where main repaired it; our jo_env_*_strict kept for plain knobs.

## Needs elsewhere
- lib/joenv.c: jo_env_* readers should read through main's `jo_getenv()` (workspace-key resolver, source.h) rather than getenv, else main's "collector reads credential via jo_getenv" guarantee is lost for the knobs ours converted (abuseipdb_jp, bluesky_jetstream_jp, crtsh_historical, gdelt_events, gtfs_jp, nasa_firms_jp, netlas_jp, shadowserver_jp, threatfox_jp, trickest_cve, certstream_jp).
- Anything outside g4 mentioning KR_LAW_GO_KR_OC (docs, tests, keysapi credential list) must use LAW_GO_KR_OC.
- Helpers I depend on: jo_env_int/_strict, jo_env_long/_strict (lib/joenv.h), jo_page_max_for/jo_page_max (lib/pagewalk.h), jo_iso_now, ws_last_oversize_dropped, jo_ws_oversize_notice, jo_needs_credential.
- core/intel.h still had conflict markers when I compiled trickest_cve (not mine).

## Unsure
- certstream_jp: silent-stream test merged as `(got<0 || (got==0 && msgs==0)) && oversize_dropped==0`; depends on ws_collect's return semantics being merged consistently.
- jo_env_* keep ours' strictness (out-of-range -> default) vs main's atoi semantics for knobs like FIRMS_DAYS (ours clamps at 10, same as main).
- hp3b53/vsrc rows: collector labels reapplied only on conflicted rows; other rows merged cleanly.

## Marker check
All 63 files: 0 conflict markers (grep -c '^<<<<<<<\|^>>>>>>>\|^=======$' = 0 each).
