import { useState, useEffect, useCallback, useRef, useLayoutEffect } from 'react';
import { subscribe, startSearch, fetchSuggestions, fetchSuggestionSet, attachRun, getRun } from '../store/searchStore.js';
import { useQuery } from '@tanstack/react-query';
import { api, errorMessage } from '../api/client.js';
import { useAppQueryClient, useQueryScope } from '../api/queryClient.js';

/** Subscribe to the live search store (active + completed runs). */
export function useSearchStore() {
  const [s, setS] = useState({ active: [], completed: [], lastError: null });
  useEffect(() => subscribe(setS), []);
  return { ...s, startSearch, fetchSuggestions, attachRun };
}

/** Settled typing before the ordinary (non-expanded) suggest request. The
 *  iOS tab waits 3s before asking the LLM; the web used 350ms, which spammed
 *  the suggest model on every keystroke. */
export const SUGGEST_DEBOUNCE_MS = 1500;
/** A typing pause this long, on a query of SUGGEST_MIN_CHARS or more, asks
 *  once with `expand=1` (the LLM's extra ideas). Well above the debounce, so
 *  the ordinary answer has landed and been read before the model is asked. */
export const SUGGEST_EXPAND_PAUSE_MS = 4000;
export const SUGGEST_MIN_CHARS = 3;

/**
 * Search-box suggestions: the debounced fast path, plus `expand=1` (the LLM's
 * ideas, core/suggest.h) on an explicit action — `expand()` — or once after a
 * SUGGEST_EXPAND_PAUSE_MS pause.
 *
 * At most ONE expand request per distinct query, ever (`asked`); a query
 * change aborts the one in flight, and a late answer for an older query is
 * dropped. Expansion is offered only when the server answered by retrieval
 * (`meta.retrieval`): without it the ordinary answer already IS the LLM's and
 * the server ignores `expand`, so asking again would only repeat it.
 *
 * Nothing here records search history — these are not committed searches.
 */
export function useSearchSuggestions(query) {
  const q = (query || '').trim();
  // { q, suggestions, items, meta, expanded, failed } — the answer on show.
  const [set, setSet] = useState(null);
  const [expanding, setExpanding] = useState(null);
  const [pausedOn, setPausedOn] = useState(null);
  const asked = useRef(new Set());
  const inflight = useRef(null);
  const current = useRef(q);
  useLayoutEffect(() => { current.current = q; });
  // Render-visible copy of `asked` (the ref stays the synchronous once-only guard).
  const [askedSnap, setAskedSnap] = useState(() => new Set());

  // A query too short to suggest on drops the answer on show (derived while
  // rendering, not by an effect).
  if (q.length < SUGGEST_MIN_CHARS && set !== null) setSet(null);

  // The fast path: one non-expanded request per settled query.
  useEffect(() => {
    if (q.length < SUGGEST_MIN_CHARS) return undefined;
    let alive = true;
    const t = setTimeout(async () => {
      const s = await fetchSuggestionSet(q);
      // null = the request failed (fetchSuggestionSet): that is not "no
      // suggestions", and `failed` says so.
      if (alive) setSet({ q, suggestions: [], items: [], meta: null, ...s, expanded: false, failed: !s });
    }, SUGGEST_DEBOUNCE_MS);
    return () => { alive = false; clearTimeout(t); };
  }, [q]);

  // A changed query abandons the expand in flight for the old one.
  useEffect(() => () => { inflight.current?.abort(); inflight.current = null; }, [q]);

  const expand = useCallback(async (raw) => {
    const eq = (raw ?? current.current).trim();
    if (!eq || asked.current.has(eq)) return;
    asked.current.add(eq);
    setAskedSnap(new Set(asked.current));
    inflight.current?.abort();
    const ctl = new AbortController();
    inflight.current = ctl;
    setExpanding(eq);
    try {
      const s = await fetchSuggestionSet(eq, { expand: true, signal: ctl.signal });
      if (ctl.signal.aborted || current.current !== eq) return;   // stale: dropped
      // A failed expand keeps the ordinary answer on show and says so.
      setSet((prev) => (s
        ? { q: eq, ...s, expanded: true, failed: false }
        : { ...(prev && prev.q === eq ? prev : { q: eq, suggestions: [], items: [], meta: null }), expanded: true, failed: true }));
    } finally {
      if (inflight.current === ctl) { inflight.current = null; setExpanding(null); }
    }
  }, []);

  // The long pause, noted per query and reset by every change.
  const [pauseQ, setPauseQ] = useState(q);
  if (pauseQ !== q) { setPauseQ(q); setPausedOn(null); }
  useEffect(() => {
    if (q.length < SUGGEST_MIN_CHARS) return undefined;
    const t = setTimeout(() => setPausedOn(q), SUGGEST_EXPAND_PAUSE_MS);
    return () => clearTimeout(t);
  }, [q]);

  const canExpand = !!set && set.q === q && !!set.meta?.retrieval && !set.expanded
    && expanding !== q && !askedSnap.has(q);

  // Paused on this query and its ordinary answer is in (either order): ask once.
  useEffect(() => {
    if (pausedOn && pausedOn === q && canExpand) expand(q);
  }, [pausedOn, q, canExpand, expand]);

  const clear = useCallback(() => setSet(null), []);
  return { set, expanding: expanding === q, canExpand, expand, clear };
}

/** One run by request id, live-updated; re-attaches through the results
 *  endpoint when the tab does not already hold it. */
export function useRun(requestId) {
  const [run, setRun] = useState(() => getRun(requestId));
  const [error, setError] = useState(null);
  const [errorFor, setErrorFor] = useState(requestId);
  if (errorFor !== requestId) { setErrorFor(requestId); setError(null); }
  useEffect(() => {
    if (!requestId) return undefined;
    if (!getRun(requestId)) attachRun(requestId).catch((e) => setError(e));
    return subscribe(() => setRun(getRun(requestId)));
  }, [requestId]);
  return { run, error };
}

/** Entity FTS autocomplete / search.
 *
 * A failed request is NOT an empty result. Both used to collapse onto
 * `setResults([])`, and the screen reading this hook then printed
 * "No matching entities." — an assertion about the corpus made out of a 500.
 * `error` keeps the two apart all the way to the render. */
/**
 * `mode` 'hybrid' asks GET /api/entities/search?mode=hybrid — the FTS arm
 * plus the entity_vec arm fused by RRF (entityapi.c), with the arms reported
 * in meta.arms; without an embedding index the server answers the plain FTS
 * result and says why. The route had no UI until 2026-11-07.
 */
export function useEntitySearch(q, type, mode) {
  const [results, setResults] = useState([]);
  const [loading, setLoading] = useState(() => (q || '').trim() !== '');
  const [error, setError] = useState(null);
  // The query the current `results` answer. `loading` is false on the render
  // before the debounce starts, so "not loading" alone does not mean the
  // results belong to the box's text — a caller recording a search needs this.
  const [resolved, setResolved] = useState(null);
  const query = (q || '').trim();
  const [meta, setMeta] = useState(null);
  // A new query (or type, or mode) resets the answer on show: derived while rendering.
  const reqKey = `${query}\u0000${type || ''}\u0000${mode || ''}`;
  const [prevReqKey, setPrevReqKey] = useState(reqKey);
  if (prevReqKey !== reqKey) {
    setPrevReqKey(reqKey);
    if (!query) { setResults([]); setError(null); setResolved(null); setMeta(null); setLoading(false); }
    else setLoading(true);
  }
  useEffect(() => {
    if (!query) return undefined;
    let alive = true;
    const t = setTimeout(async () => {
      try {
        // Shared client (2026-11-07): the raw fetch reduced a refusal to
        // "HTTP 500" and dropped the server's error body.
        const j = await api.get('/api/entities/search', { query: { q: query, type: type || undefined, mode: mode || undefined } });
        if (alive) { setResults(Array.isArray(j?.results) ? j.results : []); setMeta(j?.meta || null); setError(null); setResolved(query); }
      } catch (e) {
        if (alive) { setResults([]); setMeta(null); setError(errorMessage(e)); setResolved(null); }
      }
      finally { if (alive) setLoading(false); }
    }, 250);
    return () => { alive = false; clearTimeout(t); };
  }, [query, type, mode]);
  return { results, loading, error, resolved, meta };
}

/** How many mentions the timeline asks for. EntityProfile prints this bound
 *  against profile.mention_count, so the two must not drift apart. */
export const MENTION_LIMIT = 50;

/** Entity profile + graph + mentions for /entities/:type/:id. */
const NO_ERRORS = { profile: null, graph: null, mentions: null };
const NO_GRAPH = { nodes: [], edges: [] };
const NO_MENTIONS = [];

export function useEntity(type, id) {
  const [depth, setDepth] = useState(1);
  // One slot per request (`errors`). A 500 on the graph must not reach the
  // screen as "No relationships yet.", nor a 500 on mentions as "No
  // mentions." — those are statements about the entity, and a failed request
  // stated nothing.

  // One read of profile + graph + mentions; pure (no state), so the effect and
  // the imperative reload share it. A failed part falls back to its empty value
  // and records its message in `errors`.
  const fetchAll = useCallback(async () => {
    const out = { profile: null, graph: { nodes: [], edges: [] }, mentions: [] };
    const next = { profile: null, graph: null, mentions: null };
    const take = async (settled, key, onOk) => {
      if (settled.status === 'rejected') { next[key] = errorMessage(settled.reason); return; }
      try { onOk(settled.value); }
      catch (e) { next[key] = e.message || 'unreadable response'; }
    };
    // Through the shared client so a refusal carries the server's own
    // error body (ApiError.detail), not a bare "HTTP 404" (2026-11-07).
    // Ids may hold '/', '?' or '#' (URLs, file paths): encode each segment
    // or the request goes to another route.
    const base = `/api/entities/${encodeURIComponent(type)}/${encodeURIComponent(id)}`;
    const [p, g, m] = await Promise.allSettled([
      api.get(base),
      api.get(`${base}/graph?depth=${encodeURIComponent(depth)}`),
      api.get(`${base}/mentions?limit=${MENTION_LIMIT}`),
    ]);
    await take(p, 'profile', (j) => { out.profile = j; });
    await take(g, 'graph', (j) => { out.graph = j && typeof j === 'object' ? { nodes: j.nodes || [], edges: j.edges || [], ...j } : { nodes: [], edges: [] }; });
    await take(m, 'mentions', (j) => { out.mentions = Array.isArray(j?.mentions) ? j.mentions : []; });
    return { out, next };
  }, [type, id, depth]);

  // TanStack Query (2026-12-13): keyed by (scope, type, id, depth). Only the
  // SAME entity's answer (another depth) stays on show while the next one
  // loads; entity A is never shown under B's URL. `placeholder` says the
  // answer on show is that older one, so save/pin can wait for the real one.
  const client = useAppQueryClient();
  const scope = useQueryScope();
  const queryKey = [...scope, 'entity', type, id, depth];
  const q = useQuery({
    queryKey,
    queryFn: fetchAll,
    placeholderData: (prev, prevQuery) => {
      const k = prevQuery?.queryKey;
      if (!k || k[0] !== scope[0] || k[1] !== scope[1]) return undefined;
      return k[3] === type && k[4] === id ? prev : undefined;
    },
  }, client);
  const { refetch } = q;
  const load = useCallback(async () => { await refetch(); }, [refetch]);
  const r = q.data;
  const profile = r ? r.out.profile : null;
  const graph = r ? r.out.graph : NO_GRAPH;
  const mentions = r ? r.out.mentions : NO_MENTIONS;
  const errors = r ? r.next : NO_ERRORS;
  const loading = q.isPending || q.isFetching;
  return { profile, graph, mentions, depth, setDepth, loading, errors, reload: load, placeholder: Boolean(q.isPlaceholderData) };
}
