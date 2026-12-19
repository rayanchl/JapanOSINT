# Plan: split `hp_run` and `MapView.jsx` (2026-12-13)

Audit item U9 (2026-12-12): the two largest single units in the tree are hard to
review and to test in parts. This is a plan only; no code has moved.

## Current state (measured 2026-12-13 on the working tree)

| Unit | Where | Size |
|---|---|---|
| `hp_run()` | `native/lib/hpengine.c:6210-8181` | 1,971 lines in one function (the file is 8,522) |
| `MapView` component + module helpers | `client/src/components/map/MapView.jsx` | 4,993 lines; the component starts at line 4,142; `addLayerToMapInner()` alone runs from 845 to ~4,098 |

`hp_run` already delegates body parsing to per-mode readers (`hp_run_json`
:3731, `hp_run_csv` :4068, `hp_run_xml` :4710, `hp_run_ndjson` :4953,
`hp_run_recjar` :5038, `hp_run_table` :5517, `hp_run_html` :5588). What stays
inline is the orchestration, in this order:

1. row resolution: derived-pivot copy (`g_drv_*`), scheduled vs entity run;
2. credential: `hp_run_key_for` / `jo_getenv`, the missing-key disclosure;
3. token expansion and refusals (`hp_needs_missing`, `hp_q_path_refused`);
4. the date window (`window_days`, cycle position);
5. headers;
6. a published data URL (`index_url` + `index_href_must`);
7. the page walk: start, resume (`page_resume`, snapshot), the page loop,
   `page_full` / declared-total decisions;
8. where the window cycle goes next; resume output;
9. the verdict: truncation notices, credential refusal, deep-hop pending,
   snapshot supersede (`snap_unsure`).

`MapView.jsx` holds module-level helpers (icon/label/dropline/basemap
utilities, satellite bake ids, PLATEAU tiles), `addLayerToMap` /
`addLayerToMapInner` (one branch per layer type, ~3,250 lines), layer removal,
and the component (12 `useEffect`s: map init, layer sync, live vehicles,
overlays, 3D, hover/click, station boundaries).

## Design

### hp_run

Split along the existing phases into static functions in `lib/hpengine.c`
first (no new files, no ABI change), each taking `hp_run_state *` plus a small
`hp_run_plan` struct that phases 1-6 fill and phase 7 reads:

| New function | Phases | Returns |
|---|---|---|
| `hp_plan_row()` | 1-3 | 0 ready / 1 honest refusal already disclosed / -1 |
| `hp_plan_window()` | 4 | window bounds into the plan |
| `hp_plan_request()` | 5-6 | headers, resolved first URL |
| `hp_walk_pages()` | 7 | records out, `pw_full`, declared total |
| `hp_run_verdict()` | 8-9 | the run's rc and its notices |

Then move the walk (`hp_walk_pages` and its helpers) to `lib/hpwalk.c` with an
internal header, only once the static split has shipped and `make hptest` +
`make pagewalktest` are unchanged. Rules: no behaviour change in the split
commit; every notice keeps its text and trigger (hptest asserts them); the
derived-pivot copy stays a value copy.

Gate: `make hptest`, `make pagewalktest`, `make unit`, and a before/after
`--run` of a sample of rows per mode (json/csv/xml/ndjson/html/paged/windowed/
snapshot) compared record-for-record (`records=`, `stored=`, notices).

### MapView.jsx

1. Move module helpers into `map/mapHelpers.js` (pure functions; most are
   already exported or trivially exportable) with tests for the pure ones
   (`layerShapeKey`, `clickStack`, `convertCircleConfigToSymbol`,
   `pitchFade`).
2. Split `addLayerToMapInner` by layer type into `map/layers/<type>.js`
   (circle/symbol, line, fill, raster, heatmap, 3D/PLATEAU, satellite bake),
   behind one `addLayerToMap` dispatcher that keeps the current signature.
   This is also where audit #114 (setData/setPaintProperty instead of
   remove-and-re-add) should land, one type at a time.
3. Turn the component's effects into hooks (`useMapInit`, `useLayerSync`,
   `useVehicleLayer`, `useOverlayLayers`, `useStationBoundaries`) colocated in
   `map/hooks/`.

Gate per step: `npm run lint`, `npx vitest run`, `npm run build`, and a manual
pass over the layer panel (every layer type toggled on/off, opacity change,
3D on/off) before and after. A MapView layer add/update test (audit #122)
should exist before step 2.

## Order and cost

MapView step 1 (hours) → hp_run static split (a day, mostly verification) →
MapView step 2 (days, one layer type per change) → hp_run file move → MapView
step 3. Nothing here is needed for correctness; it is review and test
surface. Do not combine with behaviour fixes in the same commit.
