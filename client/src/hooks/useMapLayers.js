import { useState, useCallback, useRef, useMemo, useEffect } from 'react';
import useLayerLoading from './useLayerLoading.js';
import apiUrl from '../utils/apiUrl.js';
import { LAYER_DEFINITIONS, LAYER_CATEGORIES } from './layerDefinitions.js';
import useLayerCatalog, { loadServerLayers } from './useLayerCatalog.js';
import { buildCatalog } from './layerCatalog.js';
import { getQueryScope, useQueryScope } from '../api/queryClient.js';

// sessionStorage survives page reloads within the same tab but clears on
// tab close, so we can cache FCs across F5 without bloating long-term
// storage. Keyed per-layer. Load lazily on mount; write through on every
// cacheRef update (via a useEffect that mirrors cacheRef into storage).
const SS_PREFIX = 'useMapLayers:cache:';
const SS_MAX_BYTES_PER_LAYER = 5 * 1024 * 1024; // 5 MB cap; bigger layers skip storage

// Page size for GET /api/layers/:id/geojson. Every page is fetched until the
// server says `truncated: false` (house rule 2: a source we spend a request
// on is used exhaustively); PAGE_CEILING only bounds a runaway loop, and a
// collection that hits it stays marked truncated so the panel says so.
export const LAYER_PAGE_LIMIT = 5000;
const PAGE_CEILING = 400;

// Cached collections are per (workspace, account): the prefix carries the
// query scope, so one workspace's layer data is never restored into another,
// and sign-out drops every entry (clearMapLayerCache, auth/localData.js).
function scopedPrefix(scope = getQueryScope()) {
  return `${SS_PREFIX}${encodeURIComponent(scope[0] || '-')}|${encodeURIComponent(scope[1] || '-')}:`;
}

/** Sign-out / account change: drop every cached layer collection in this tab. */
export function clearMapLayerCache() {
  if (typeof window === 'undefined' || !window.sessionStorage) return;
  try {
    const drop = [];
    for (let i = 0; i < sessionStorage.length; i += 1) {
      const k = sessionStorage.key(i);
      if (k && k.startsWith(SS_PREFIX)) drop.push(k);
    }
    drop.forEach((k) => sessionStorage.removeItem(k));
  } catch { /* storage unavailable */ }
}

function loadPersistedCache() {
  const out = {};
  if (typeof window === 'undefined' || !window.sessionStorage) return out;
  const prefix = scopedPrefix();
  try {
    for (let i = 0; i < sessionStorage.length; i += 1) {
      const key = sessionStorage.key(i);
      if (!key || !key.startsWith(prefix)) continue;
      const layerId = key.slice(prefix.length);
      const raw = sessionStorage.getItem(key);
      if (!raw) continue;
      try {
        const parsed = JSON.parse(raw);
        if (parsed && typeof parsed === 'object' && parsed.type === 'FeatureCollection') {
          out[layerId] = parsed;
        }
      } catch { /* skip corrupt entries */ }
    }
  } catch { /* quota/privacy-mode errors: ignore */ }
  return out;
}

function persistToSession(layerId, fc) {
  if (typeof window === 'undefined' || !window.sessionStorage) return;
  try {
    const json = JSON.stringify(fc);
    if (json.length > SS_MAX_BYTES_PER_LAYER) return;
    sessionStorage.setItem(scopedPrefix() + layerId, json);
  } catch { /* quota exceeded: silently drop this entry */ }
}

// LAYER_DEFINITIONS / LAYER_CATEGORIES live in layerDefinitions.js; re-exported
// here so existing imports keep resolving.
export { LAYER_DEFINITIONS, LAYER_CATEGORIES };

class HttpError extends Error {
  constructor(status) {
    super(`HTTP ${status}`);
    this.status = status;
  }
}

function abortError() {
  const e = new Error('aborted');
  e.name = 'AbortError';
  return e;
}

// At most this many layer fetches run at once ("show all" asks for every
// layer in the catalogue; each pages to exhaustion). The rest wait their turn.
export const LAYER_FETCH_CONCURRENCY = 4;

/** A FIFO limiter: `run(task)` starts `task()` when fewer than `max` run. */
export function makeLimiter(max) {
  let active = 0;
  const waiting = [];
  const next = () => {
    if (active >= max || waiting.length === 0) return;
    active += 1;
    const { task, resolve, reject } = waiting.shift();
    Promise.resolve().then(task).then(resolve, reject).finally(() => { active -= 1; next(); });
  };
  return {
    run(task) { return new Promise((resolve, reject) => { waiting.push({ task, resolve, reject }); next(); }); },
    get active() { return active; },
    get waiting() { return waiting.length; },
  };
}

// Progressive painting: repaint a partial collection only when it has
// doubled since the last paint, so the total re-parse work stays linear in
// the number of features however many pages arrive.
export function shouldPaintPartial(pages) {
  return pages > 0 && (pages & (pages - 1)) === 0;
}

function toFeatureCollection(data) {
  if (data && data.type === 'FeatureCollection') return data;
  return {
    type: 'FeatureCollection',
    features: Array.isArray(data) ? data : (data?.features || []),
    ...(data && data._meta ? { _meta: data._meta } : {}),
  };
}

/**
 * Fetch every page of GET /api/layers/:id/geojson and fold them into one
 * FeatureCollection. `onPage(fc)` is called after each page with the
 * collection so far (its `_meta.truncated` is true until the last page
 * lands) so the map can paint progressively and the panel can state
 * "showing N of M" while the rest is still arriving.
 *
 * The collection handed to `onPage` shares one growing feature array with
 * the pages still to come (appending is O(1) per feature; re-copying the
 * whole collection on each of up to 400 pages was quadratic). A caller that
 * keeps a partial collection must copy its `features`.
 *
 * `signal` (an AbortSignal) stops the walk between pages and aborts the
 * request in flight: a layer switched off stops fetching.
 */
export async function fetchLayerGeojsonPaged(serverId, { limit = LAYER_PAGE_LIMIT, onPage, fetchImpl, signal } = {}) {
  const doFetch = fetchImpl || fetch;
  let offset = 0;
  const features = [];
  let meta = null;
  let pages = 0;
  for (;;) {
    if (signal?.aborted) throw abortError();
    const url = apiUrl(`/api/layers/${encodeURIComponent(serverId)}/geojson?limit=${limit}&offset=${offset}`);
    const res = await doFetch(url, signal ? { signal } : undefined);
    if (!res.ok) throw new HttpError(res.status);
    const page = toFeatureCollection(await res.json());
    const pageMeta = page._meta || {};
    const got = Array.isArray(page.features) ? page.features : [];
    for (const f of got) features.push(f);
    pages += 1;
    const total = Number.isFinite(pageMeta.records_available) ? pageMeta.records_available : null;
    const truncated = !!pageMeta.truncated;
    const next = Number.isFinite(pageMeta.next_offset) ? pageMeta.next_offset : offset + got.length;
    const stalled = truncated && next <= offset;
    const ceiling = truncated && pages >= PAGE_CEILING;
    const done = !truncated || stalled || ceiling || got.length === 0;
    meta = {
      ...pageMeta,
      records_available: total,
      records_used: features.length,
      offset: 0,
      limit,
      pages,
      // Still truncated if the server said so and we could not go on.
      truncated: !done ? true : (truncated ? true : false),
      ...(done && truncated ? { truncation_reason: stalled ? 'next_offset did not advance' : (ceiling ? `page ceiling ${PAGE_CEILING}` : 'server returned an empty page while truncated') } : {}),
    };
    if (typeof onPage === 'function') onPage({ type: 'FeatureCollection', features, _meta: meta });
    if (done) break;
    offset = next;
  }
  return { type: 'FeatureCollection', features, _meta: meta };
}

export default function useMapLayers() {
  const { catalog, status: catalogStatus, error: catalogError } = useLayerCatalog();
  const catalogRef = useRef(catalog);
  useEffect(() => { catalogRef.current = catalog; }, [catalog]);

  const [layers, setLayers] = useState(() => {
    const initial = {};
    for (const key of Object.keys(LAYER_DEFINITIONS)) {
      const def = LAYER_DEFINITIONS[key];
      initial[key] = {
        visible: false,
        opacity: 1,
        loading: false,
        // Temporal layers carry a [start, end] year_month window; null = "all".
        // Defaults to the full range so toggling on doesn't filter anything
        // out until the user moves the slider.
        ...(def?.temporal ? { temporalWindow: null } : {}),
      };
    }
    return initial;
  });


  const [layerData, setLayerData] = useState({});
  // Latest-value mirror of `layers` so the toggle helpers can decide what to
  // fetch *before* calling setLayers — React state updaters must stay pure
  // (StrictMode double-invokes them, which would double every fetch).
  const layersRef = useRef(layers);
  useEffect(() => { layersRef.current = layers; }, [layers]);

  // Server-only layers arrive after /api/layers answers: give each a state
  // slot so it can be toggled like any other.
  useEffect(() => {
    const missing = Object.keys(catalog).filter((id) => !layersRef.current[id]);
    if (missing.length === 0) return;
    const add = {};
    for (const id of missing) add[id] = { visible: false, opacity: 1, loading: false };
    layersRef.current = { ...layersRef.current, ...add };
    setLayers((prev) => {
      const next = { ...prev };
      for (const id of missing) if (!next[id]) next[id] = add[id];
      return next;
    });
  }, [catalog]);
  // Seed cacheRef from sessionStorage so a hard reload restores cached
  // FCs without round-tripping to the server. See persistToSession() for
  // the write-through in doFetch().
  const cacheRef = useRef(loadPersistedCache());
  // Memo for the temporal-window view below, keyed per layer on (source FC,
  // window) so the filtered collection keeps a stable identity.
  const viewCacheRef = useRef({});

  // Server-driven loading flags keyed by endpoint-slug (e.g. 'fire-station-map')
  // — merged into per-layer `loading` via OR, so the spinner fires whenever
  // EITHER the client fetch is in flight OR the server is doing collector
  // work on our behalf. The server keys layer_work_* events on the kebab
  // layer id; map both the server id and the /api/data slug back to ours.
  const serverLoadingByEndpoint = useLayerLoading();
  const slugToLayerId = useMemo(() => {
    const map = {};
    for (const [id, entry] of Object.entries(catalog)) {
      if (entry.serverId && !map[entry.serverId]) map[entry.serverId] = id;
      const seg = entry.endpoint ? String(entry.endpoint).split('/').filter(Boolean).pop() : null;
      if (seg && !map[seg]) map[seg] = id;
    }
    return map;
  }, [catalog]);
  const serverLoadingByLayerId = useMemo(() => {
    const out = {};
    for (const [endpointSlug, busy] of Object.entries(serverLoadingByEndpoint)) {
      const layerId = slugToLayerId[endpointSlug];
      if (layerId) out[layerId] = busy;
    }
    return out;
  }, [serverLoadingByEndpoint, slugToLayerId]);

  // Is a cached FC still considered fresh? Use the server-supplied
  // _meta.age_ms + _meta.ttl_ms (Track 1) to decide. A cached copy is fresh
  // while its effective age is under half of TTL — past the halfway mark we
  // still render it instantly but kick a background refresh (SWR).
  //
  // `age_ms` is frozen at response time, and nothing used to record when the
  // client stored its copy — so a collection cached with age_ms: 0 stayed
  // "fresh" across F5 and across hours, and aircraft/AIS/river/dam positions
  // were restated as current observations. Age it from receipt time too.
  const isCachedFresh = (fc) => {
    const ttl = fc?._meta?.ttl_ms;
    const age = fc?._meta?.age_ms;
    if (!Number.isFinite(ttl) || ttl <= 0) return false;
    const storedAt = fc?._meta?.client_stored_at;
    const sinceStored = Number.isFinite(storedAt) ? Math.max(0, Date.now() - storedAt) : 0;
    const effectiveAge = (Number.isFinite(age) ? age : 0) + sinceStored;
    return effectiveAge < ttl / 2;
  };

  // Resolve the catalogue entry for a layer AFTER the server taxonomy has
  // been asked for, so a toggle that lands before /api/layers answers still
  // goes to /api/layers/:id/geojson rather than the legacy /api/data path.
  const resolveEntry = useCallback(async (layerId) => {
    const current = catalogRef.current[layerId];
    if (current && !current.clientOnly) return current;
    const serverLayers = await loadServerLayers();
    if (serverLayers) {
      const rebuilt = buildCatalog(serverLayers, LAYER_DEFINITIONS);
      if (rebuilt[layerId]) return rebuilt[layerId];
    }
    return current || null;
  }, []);

  // Internal: do the network fetch + cache update. `background: true` skips
  // the `loading: true` flag so the spinner doesn't flash while we're
  // silently refreshing behind an already-rendered cached copy.
  const limiterRef = useRef(null);
  if (!limiterRef.current) limiterRef.current = makeLimiter(LAYER_FETCH_CONCURRENCY);
  // One in-flight walk per layer; switching the layer off aborts it.
  const controllersRef = useRef(new Map());
  const abortLayerFetch = useCallback((layerId) => {
    const c = controllersRef.current.get(layerId);
    if (c) { c.abort(); controllersRef.current.delete(layerId); }
  }, []);
  useEffect(() => () => {
    for (const c of controllersRef.current.values()) c.abort();
    controllersRef.current.clear();
  }, []);

  const doFetch = useCallback(async (layerId, { background = false } = {}) => {
    const entry = await resolveEntry(layerId);
    if (!entry || (!entry.serverId && !entry.endpoint)) return;

    abortLayerFetch(layerId);
    const controller = new AbortController();
    controllersRef.current.set(layerId, controller);
    const { signal } = controller;
    const superseded = () => {
      const cur = controllersRef.current.get(layerId);
      return !!cur && cur !== controller;
    };

    if (!background) {
      setLayers((prev) => ({
        ...prev,
        [layerId]: { ...prev[layerId], loading: true },
      }));
    }

    let lastPartial = null;
    try {
      let geojson;
      await limiterRef.current.run(async () => {
        // Switched off (or superseded) while it waited its turn: never start.
        if (signal.aborted) throw abortError();
        if (entry.serverId) {
          geojson = await fetchLayerGeojsonPaged(entry.serverId, {
            signal,
            onPage: (partial) => {
              lastPartial = partial;
              // Paint what has arrived so far; the collection carries
              // _meta.truncated=true until the last page, so the panel states
              // the bound while the rest is in flight. A BACKGROUND refresh
              // paints nothing partial: the complete cached copy stays on
              // screen until the whole new collection has arrived, so a
              // refresh that fails half-way never leaves half a layer.
              if (background || !partial._meta?.truncated) return;
              if (!shouldPaintPartial(partial._meta.pages)) return;
              const snap = {
                type: 'FeatureCollection',
                features: partial.features.slice(),
                _meta: { ...partial._meta, client_stored_at: Date.now(), client_loading: true },
              };
              setLayerData((prev) => ({ ...prev, [layerId]: snap }));
            },
          });
        } else {
          // Client-only layer (no server layer with this id): legacy per-source path.
          const res = await fetch(apiUrl(entry.endpoint), { signal });
          if (!res.ok) throw new HttpError(res.status);
          geojson = toFeatureCollection(await res.json());
        }
      });

      // Stamp receipt time so the cache can age (isCachedFresh) and so the
      // map's "last update" can report the data's age instead of the clock.
      geojson._meta = { ...(geojson._meta || {}), client_stored_at: Date.now() };

      cacheRef.current[layerId] = geojson;
      persistToSession(layerId, geojson);
      setLayerData((prev) => ({ ...prev, [layerId]: geojson }));
    } catch (err) {
      if (err?.name === 'AbortError' || signal.aborted) {
        if (superseded()) return;   // a newer fetch of this layer owns its data
        // Switched off or superseded: not a failure. A half-painted partial
        // must not stay behind as if it were the layer; the last complete
        // copy (if any) is what the layer holds.
        setLayerData((prev) => {
          if (!prev[layerId]?._meta?.client_loading) return prev;
          const next = { ...prev };
          if (cacheRef.current[layerId]) next[layerId] = cacheRef.current[layerId];
          else delete next[layerId];
          return next;
        });
        return;
      }
      console.warn(`[useMapLayers] Failed to fetch ${layerId}:`, err.message);
      if (background) {
        // The cached copy stays on screen, but it is now known to be older
        // than the refresh that failed: say so with the layer (LayerPanel).
        const msg = err?.message || 'request failed';
        setLayerData((prev) => (prev[layerId]
          ? { ...prev, [layerId]: { ...prev[layerId], _stale: true, _refreshError: msg } }
          : prev));
      } else {
        // Only surface the failure placeholder on foreground failure; a
        // background-refresh error leaves the cached copy in place.
        // The failure travels WITH the collection: an empty FC on its own is
        // pixel-identical to a source that legitimately returned zero
        // records, so the panel could never tell them apart. A 404 is a
        // third, distinct fact ("no such layer") and is flagged as such.
        // Pages that did arrive before the failure are real records: they are
        // kept (rule 2) and marked truncated with the reason, beside the error.
        const status = Number.isFinite(err?.status) ? err.status : null;
        const got = lastPartial ? lastPartial.features.slice() : [];
        setLayerData((prev) => ({
          ...prev,
          [layerId]: {
            type: 'FeatureCollection',
            features: got,
            ...(got.length ? { _meta: { ...lastPartial._meta, truncated: true, truncation_reason: `fetch failed after ${lastPartial._meta.pages} page(s): ${err.message || 'request failed'}` } } : {}),
            _error: err.message || 'request failed',
            _status: status,
            _notFound: status === 404,
          },
        }));
      }
    } finally {
      const newer = superseded();
      if (controllersRef.current.get(layerId) === controller) controllersRef.current.delete(layerId);
      if (!background && !newer) {
        setLayers((prev) => ({
          ...prev,
          [layerId]: { ...prev[layerId], loading: false },
        }));
      }
    }
  }, [resolveEntry, abortLayerFetch]);

  const fetchLayerData = useCallback(async (layerId) => {
    const cached = cacheRef.current[layerId];
    if (cached) {
      // Render cached copy immediately so the layer appears with no spinner
      // flash. If stale (past half-TTL), kick a background refresh.
      setLayerData((prev) => ({ ...prev, [layerId]: cached }));
      if (!isCachedFresh(cached)) doFetch(layerId, { background: true });
      return;
    }

    // No cache yet — do a foreground fetch with spinner.
    await doFetch(layerId, { background: false });
  }, [doFetch]);

  // Workspace / account change: nothing fetched for the previous scope may
  // stay on the map. Abort in-flight walks, drop the in-memory copies, reload
  // this scope's cache, and fetch the visible layers again.
  const scope = useQueryScope();
  const scopeRef = useRef(scope);
  useEffect(() => {
    if (scopeRef.current === scope) return;
    scopeRef.current = scope;
    for (const c of controllersRef.current.values()) c.abort();
    controllersRef.current.clear();
    cacheRef.current = loadPersistedCache();
    viewCacheRef.current = {};
    setLayerData({});
    for (const [id, st] of Object.entries(layersRef.current)) {
      if (st?.visible) fetchLayerData(id);
    }
  }, [scope, fetchLayerData]);

  const toggleLayer = useCallback((layerId) => {
    const def = catalogRef.current[layerId] || LAYER_DEFINITIONS[layerId];
    // Sensitivity gate: layers carrying PII (wanted-person photos, suspect
    // details) require an explicit one-shot user opt-in. Acceptance is
    // persisted in localStorage so the prompt fires once per browser, not
    // on every toggle.
    if (def?.sensitive) {
      try {
        const ok = typeof window !== 'undefined'
          && (window.localStorage?.getItem('japanosint.sensitive_acknowledged') === '1'
              || window.confirm('This layer contains sensitive content (suspect photos / personal details). Show anyway?'));
        if (!ok) return;
        if (typeof window !== 'undefined') window.localStorage?.setItem('japanosint.sensitive_acknowledged', '1');
      } catch { /* fail open in non-browser envs */ }
    }
    const current = layersRef.current[layerId];
    if (!current) return;
    const newVisible = !current.visible;

    // Mirror into the ref immediately so two toggles in the same tick don't
    // both read the pre-toggle value.
    layersRef.current = {
      ...layersRef.current,
      [layerId]: { ...current, visible: newVisible },
    };
    setLayers((prev) => (prev[layerId]
      ? { ...prev, [layerId]: { ...prev[layerId], visible: newVisible } }
      : prev));

    if (newVisible) {
      // Always call fetchLayerData — it decides whether to render cached,
      // background-refresh, or foreground-fetch based on cache state.
      fetchLayerData(layerId);
    } else {
      abortLayerFetch(layerId);
    }
  }, [fetchLayerData, abortLayerFetch]);

  const setLayerOpacity = useCallback((layerId, opacity) => {
    setLayers((prev) => ({
      ...prev,
      [layerId]: { ...prev[layerId], opacity },
    }));
  }, []);

  /**
   * Set the time window for a temporal layer. Pass `null` to clear the filter
   * (show all features). `window` is a `[startYM, endYM]` pair where each is
   * a `'YYYY-MM'` string (or `'YYYY'` to mean the whole year).
   */
  const setLayerTemporalWindow = useCallback((layerId, window) => {
    setLayers((prev) => {
      const current = prev[layerId];
      if (!current) return prev;
      return {
        ...prev,
        [layerId]: { ...current, temporalWindow: window },
      };
    });
  }, []);

  const setAllLayers = useCallback((visible) => {
    const keys = Object.keys(layersRef.current);
    const mirrored = {};
    for (const key of keys) mirrored[key] = { ...layersRef.current[key], visible };
    layersRef.current = mirrored;

    setLayers((prev) => {
      const updated = {};
      for (const key of Object.keys(prev)) updated[key] = { ...prev[key], visible };
      return updated;
    });

    // fetchLayerData handles its own cache / staleness decision. Kept out of
    // the updater so StrictMode's double-invoke can't double every request.
    // At most LAYER_FETCH_CONCURRENCY run at once (the limiter in doFetch);
    // "hide all" aborts every walk still running or waiting.
    if (visible) for (const key of keys) fetchLayerData(key);
    else for (const key of keys) abortLayerFetch(key);
  }, [fetchLayerData, abortLayerFetch]);

  // Auto-follow: unifiedSubways visibility mirrors unifiedTrains (subways
  // are folded under the Trains toggle in the panel). unifiedStations +
  // unifiedStationFootprints mirror whether any transit mode is on. MapView
  // filters features by current mode_set, so a cross-mode station only
  // shows pins/footprint for the modes that are enabled.
  const trainsOn = !!layers.unifiedTrains?.visible;
  useEffect(() => {
    const subway = layers.unifiedSubways;
    if (!subway) return;
    if (subway.visible !== trainsOn) {
      if (trainsOn) fetchLayerData('unifiedSubways');
      setLayers((prev) => ({
        ...prev,
        unifiedSubways: { ...prev.unifiedSubways, visible: trainsOn },
      }));
    }
  }, [trainsOn, fetchLayerData, layers]);

  const transitModesOn = !!(
    layers.unifiedTrains?.visible
    || layers.unifiedSubways?.visible
    || layers.unifiedBuses?.visible
  );
  useEffect(() => {
    for (const followerId of ['unifiedStations', 'unifiedStationFootprints']) {
      const current = layers[followerId];
      if (!current) continue;
      if (current.visible !== transitModesOn) {
        if (transitModesOn) fetchLayerData(followerId);
        setLayers((prev) => ({
          ...prev,
          [followerId]: { ...prev[followerId], visible: transitModesOn },
        }));
      }
    }
  }, [transitModesOn, fetchLayerData, layers]);

  const activeCount = Object.values(layers).filter((l) => l.visible).length;

  // Merge server-driven loading into each layer's `loading` flag via OR so
  // the LayerPanel spinner fires on either client-fetch-in-flight or
  // server-collector-in-progress (the latter matters when the cache misses
  // and the server does real work on our behalf).
  const mergedLayers = useMemo(() => {
    const out = {};
    for (const [id, state] of Object.entries(layers)) {
      const serverBusy = !!serverLoadingByLayerId[id];
      out[id] = serverBusy && !state.loading
        ? { ...state, loading: true }
        : state;
    }
    return out;
  }, [layers, serverLoadingByLayerId]);

  // The Window selector had no consumer: `temporalWindow` was written into
  // layer state and read back only by the <select>, so a user who picked
  // 2024-03 saw the control confirm that month while the map kept plotting
  // every month it held. `layerData` stays whole — the panel needs the full
  // month list and the true total to state "showing N of M" — and the map
  // draws this filtered view.
  const layerDataView = useMemo(() => {
    const out = {};
    for (const [id, fc] of Object.entries(layerData)) {
      const entry = catalog[id];
      const win = layers[id]?.temporalWindow;
      const key = entry?.temporalKey || null;
      if (!key || !win || !Array.isArray(fc?.features)) {
        out[id] = fc;
        continue;
      }
      const start = String(win[0]);
      const end = String(win[1]);
      // Reuse the previous filtered collection when neither the source data
      // nor the window moved, so an unrelated layer toggle doesn't hand
      // MapView a brand-new object and force a needless repaint.
      const memo = viewCacheRef.current[id];
      if (memo && memo.fc === fc && memo.start === start && memo.end === end) {
        out[id] = memo.result;
        continue;
      }
      const result = {
        ...fc,
        features: fc.features.filter((f) => {
          const v = f?.properties?.[key];
          if (v == null) return false;
          const sv = String(v);
          return sv >= start && sv <= end;
        }),
      };
      viewCacheRef.current[id] = { fc, start, end, result };
      out[id] = result;
    }
    return out;
  }, [layerData, layers, catalog]);

  return {
    layers: mergedLayers,
    catalog,
    catalogStatus,
    catalogError,
    toggleLayer,
    setLayerOpacity,
    setLayerTemporalWindow,
    setAllLayers,
    layerData,
    layerDataView,
    activeCount,
  };
}
