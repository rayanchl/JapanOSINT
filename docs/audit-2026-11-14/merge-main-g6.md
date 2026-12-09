# g6 merge report (running log)
- auth/session.js, AuthContext.jsx: union (ours cookie exchange + main's onTenantRejected/noteTenantRejection 403 not_a_member recovery; 401 path uses hasSessionHint)
- AOIPage/BreachMonitorsPage/WatchlistsPage: took main's usePaged (drops hand loader; useLoadOnChange import to prune if unused)
- AdminPage: union imports (RunControl + CollectorTtlsTab + StationMergesTab); ThresholdsTab: main's measured-threshold text
- ApiKeysPage: ours (key= search "Used by" + gated "waiting") + main's canReveal/auth; removed duplicate gatedAsStatusRow/LazyProbeActions
- EntitiesPage: ours reset-during-render + main's hybrid mode, export CSV
- IntelSourceItemsPage: ours RunControl + main's export buttons
- MapPopup: main (DamLive panel removed, route doesn't exist); BusStopDetail dropped (unused in both)
- DatabaseExplorerTab/SchedulerTab: main's api.get + rejectBodyError, ours no setState-in-effect
- CadenceCard: ours 5-col realtime form + main's `writable` gate
- SourceDetailPage: ours imports (no EmptyState), main's describeEffective/describePaging + cycle/window rows, keys on Templates
- SourcesListPage: union (our PivotFinder/key chip + main's 'by meaning' SemanticSourceResults toggle)
- TimelinePage: main's semantic scope UI; Typeahead: ours (useLayoutEffect pickRef, lint clean)
- layerDefinitionsAllowList.test: ours (kept 5 names pending vitest); useDataSources: union (our timer first-read + main's visibility pause); useLayerCatalog: ours useSyncExternalStore + main's api client/tenant-keyed cache
- useSearch: ours derived-reset + main's mode/meta (hybrid) and api.get in useEntity (pure fetchAll)
- lint cleanup in my files: unused imports (AOI/Breach/Watchlists/MapPopup), SourceDetailPage canRun dropped (RunControl gates itself), AdminPage key, ApiKeys apos
- allow-list test: main's list (5 names removed; vitest measured the clientOnly set)
- iOS API+Sources: ours (key= filter); API.swift: main's probe/consent re-read statusRow + layerGeoJSONPage (MapTab pageLayerRemainder already uses it); IntelTab: ours arg order (matches IntelSourceRow memberwise order); JapanOsintApp: ours (ShareQueue lives in ios/Unbuilt, no drainShareQueue); MapTab: main's (stats on `full` paged result); OnboardingFlow: ours (no hardcoded counts; showcase filtered by server layers, used at ForEach)
- ApiKeyDetailView: ours (server key= search, 'Used by N')
- iOS SourceModels / SourceDetailView: ours (credential meta, sourceKind, realtime fields, policy label); braces balanced; no duplicate types; symbols checked

## Checks (client, final)
- vitest: Test Files 37 passed (37); Tests 265 passed (265)
- eslint: 14 errors + 1 warning, ALL in files NOT in g6 (see needs elsewhere); 0 in g6 files
- vite build: fails: MapPage.jsx:202:8 ERROR: The symbol "layerParamApplied" has already been declared (not my file)
- markers: all 31 g6 files at 0 (grep -c '^<<<<<<<\|^>>>>>>>\|^=======$')

## Needs elsewhere (non-g6 files, main-only or auto-merged)
- client/src/components/map/MapPage.jsx: `const layerParamApplied = useRef(false)` + its effect declared twice (auto-merge duplicate, line ~202) -> build fails; delete one copy
- client/src/components/alerts/AlertInboxPage.jsx:39 `useEffect` not imported; :41 setState in effect
- client/src/components/console/CollectorTtlsTab.jsx:39,89 setState-in-effect (use hooks/useLoadOnChange.js), :108 unescaped `'`
- client/src/components/console/ReportTemplateTab.jsx:51 setState-in-effect, :79 unescaped `'`
- client/src/components/console/StationMergesTab.jsx:75 setState-in-effect, :101 three unescaped `'`
- client/src/components/sources/SourcePicker.jsx:22,26 setState-in-effect (reset-during-render / derived)
- client/src/components/ui/ErrorBoundary.jsx:34 unused eslint-disable no-console (warning)
- server fields client uses: GET /api/sources/search?key= and meta.credential{name,sources,shown,basis}; sched.realtime_max_sec in /api/sources/cadence policy + estimate.realtime_exempt_rows; registry.sourceKind; /api/layers/:id/geojson?limit&offset (main's, MapTab); /api/entities/search?mode=hybrid, /api/sources/semantic, /api/intel/items?total=1, timeline ?q semantic meta

## Unsure
- allow-list test: used main's list (vitest confirmed 5 names no longer clientOnly)
- MapPopup: dropped BusStopDetail/DamLiveLevel (neither rendered on either side; dam route absent on server)
- iOS cannot be compiled here; probeSource/setProbeConsent take main's re-read of statusRow (probe route does not return a row)
