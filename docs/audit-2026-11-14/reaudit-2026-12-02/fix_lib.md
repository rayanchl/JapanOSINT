# fix_lib: results for r2_lib L1..L11 (branch worktree, local commits, nothing pushed)

All 11 findings were verified at the cited lines and were real.

- L1 FIXED (cab861e7). abusech_auth_header() resolves via jo_getenv on every call into a __thread buffer; pthread_once and the globals are gone. Unit test (test_threatintel.c): resolver A and B each get their own key, no leak after the resolver is cleared, a key supplied late is seen, and a later env change is seen.
- L3 FIXED (4a-series commit "table and record-jar sub-modes"). hp_run_table calls hp_body_refusal and sets unreadable on a fired cause (rate limit / bot wall / maintenance / ip block). Recjar: HP_RECJAR joins the html_for_feed arm, which already calls hp_body_refusal and files the failure. hptest 63a-63e added after LIB-08 (last case); 63a, 63b, 63d FAIL on the old hpengine.c (verified by swapping it back), 63c and 63e are controls that pass on both.
- L2 PARTIAL BY DESIGN. key_env fallback is now jo_getenv (resolver, then env). hp_run_key_set is NOT retired: its only caller is core/osint_dispatch.c:1026/1053, outside the allowed files. Two override channels remain (hp_run_key_set thread-local, ahead of the jo_getenv resolver); only one reads the environment. hptest 63f proves a resolver-only key reaches an hp row. The other direct getenv credential reads listed in the finding are in core/ and collectors/ (not touched).
- L4 FIXED. pw_env_ceiling_set uses jo_env_int_strict, as pw_page_ceiling does. pagewalk_test L4 cases (garbage "5abc" not named; "5" named).
- L7 FIXED. Registration KEY LIST TOO LONG check now covers body_keys and detail_key (6 lists). require_keys is not an hp_source field in this tree's check list; not added. No new test (stderr-only registration line).
- L5 FIXED. hp_url_set_param/hp_url_num_param now delegate to pw_url_set/pw_url_int (fragment bug gone; page_param replace-not-append preserved, hptest unchanged and green). Small behaviour difference: a non-numeric first occurrence of the param no longer stops the numeric read (pw_url_find keeps scanning).
- L6 FIXED. PNUM list became bit PWC_URL_PAGE on the five PW_CURSORS rows. Order of trial when a URL binds several of those names now follows table order (page, pageNumber, p, pagina, pageNum) instead of (page, p, pageNumber, ...). Not a distinct job, so folded.
- L8 FIXED. long arithmetic in the offset value.
- L9 PARTIAL. rss_atom now uses feed_body_is_html (message-only use). feed_ci_contains kept as the deliberate second case-fold search (header-only in feedlib.h); not unified.
- L10 FIXED for all listed: vecindex wall_ms, hpengine hp_mono_sec, overpass (3 inline sites), probe_iso_now, core/embed_pod.c, loopdl.c, collector_ttl.c, llm_fault.h now use joclock.h.
- L11 FIXED. Removed jo_resolve_link, pw_failed_page_reason, pw_cut_remedy, jsonlist_page_max, jo_get_st (grep over native/ found only definitions/declarations plus one historical python comment). vecindex_item_state was already only a comment. No test covered them.

Checks: make -j6 0 warnings; hptest pagewalktest rsstest htmlparsetest lint-sources audit-sources tools-selftest test-coverage-list all exit 0 on the final tree. Note: `make audit-sources` prints 5 findings (record-cap x3, loop-break, single-page) in collectors files this work did not touch (vsrc16_us_environment_1, cyi_rpki_validity, geoeo_vaac_ash, jp_corpus_lookup, reg_za_cipc); the target exits 0, but CLAUDE.md says 0 expected: pre-existing on the merged tree.
Full make unit: see the final report / appended below.
