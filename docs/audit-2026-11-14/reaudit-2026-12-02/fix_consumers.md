# fix_consumers

Commits: 1332103d (server + web), 6ef9301c (iOS).

- F1 FIXED. Verified: httpd.c refuses an entity when !registry_is_entity_pivot. sourceapi.c now emits `is_entity_pivot` on search rows and detail `registry`. Web: new `isEntityPivot(source)` in RunControl.jsx (server flag, else kind==='pivot'); `isPivotKind` is now 'pivot' only. IntelPage, SourcesListPage, SourceDetailPage, AdminPage pass the flag. A scheduled-pivot row now runs with no entity. Tests added in pivotRun.test.jsx; unit test_sourceapi asserts the field on both shapes.
- F2 FIXED by the same server change (iOS already read registry.is_entity_pivot; no Swift edit needed).
- F3 FIXED. Web: RunControl no longer hides internal rows; offered to platform operators only (workspace admins get a read-only note, since the server 403s pods for them), wrong comment fixed, IntelPage row button no longer excludes internal. iOS: Run enabled for kind internal when `settings.can_write` (the server-reported operator signal this view already uses); text fixed. Tests added.
- F4 NOT DONE, finding is wrong: web SettingsSection and iOS settings rows already set the same override through `/api/sources/:id/settings` key `interval_sec` (delegated to source_interval, sourceapi/source_settings.c:178-210; source_interval.h says it is the same knob). A second control would duplicate it.
- F5 DONE. `MISSING:` and `needs a credential` link to /console/api-keys (App.jsx route; no preselect, the page has no query param support).
- F6 DONE. Typeahead gets optional `note(response)`; collector list says "showing 30 of N collectors" using meta.total.
- F7 DONE (iOS, unbuilt). CaseDetailView: findings whose note request returned 100 are counted and stated in the notice.
- F8 DONE (iOS, unbuilt). BreachCorpusView menu shows "Showing 25 of N" when sliced.
- Not done by instruction (no iOS screens): /api/admin/collector-ttls, /api/admin/station-merges, /api/reports/template.

Checks: client eslint 0 output, vite build OK, vitest 269 tests pass (one run had a 5 s timeout in pagedLists SavedSearches while make ran concurrently; passes alone and it is unrelated). `make` 0 warnings; JO_UNIT_MATCH=sourceapi passes (test_sourceapi, key_filter); make lint-sources exit 0. I did not rerun the full vitest after the final web edits except pivotRun/pagedLists (all passed in the second full run).
