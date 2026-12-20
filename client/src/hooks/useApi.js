import { useCallback, useEffect, useRef, useState, useLayoutEffect } from 'react';
import { api } from '../api/client.js';

/**
 * Load a JSON resource with the three states a page must keep apart:
 * `loading`, `error` (the request failed — NOT an empty result) and `data`.
 *
 *   const { data, error, loading, reload } = useApi('/api/alerts');
 *
 * `path` null/undefined skips the request. `deps` re-fetches when changed.
 * `transform` maps the raw body before it lands in `data`.
 */
export function useApi(path, { deps = [], transform, enabled = true, poll = 0 } = {}) {
  const [data, setDataRaw] = useState(null);
  /* The path `data` was loaded FROM, and the path `error` belongs to. A body
   * belongs to the path that answered it: when `path` changes (another :id,
   * another filter) the old body is not shown while the new one loads, nor
   * under the new path's error. A reload of the SAME path — silent or not —
   * keeps it beside any error, which says it is not current. Masked at render
   * from state (not a ref), so even the render between a path change and the
   * effect that starts the new request shows nothing stale. */
  const [dataPath, setDataPath] = useState(null);
  const [error, setErrorRaw] = useState(null);
  const [errPath, setErrPath] = useState(null);
  const [loading, setLoading] = useState(Boolean(path) && enabled);
  const [loadedAt, setLoadedAt] = useState(null);
  const seq = useRef(0);
  // The request in flight. A newer load, a changed path or leaving the page
  // aborts it: the browser closes the connection and the server stops working
  // on an answer nobody will read (native/core/reqcancel.h).
  const inflight = useRef(null);
  const transformRef = useRef(transform);
  useLayoutEffect(() => { transformRef.current = transform; });

  /* `query` adds parameters to THIS read only — e.g. `{ fresh: 1 }` after a
   * write, so a route that caches its answer (the source detail's 10 s
   * snapshot) can be asked to skip it. A server that does not know the
   * parameter ignores it. */
  const load = useCallback(async ({ silent = false, query } = {}) => {
    if (!path || !enabled) { setLoading(false); return; }
    const my = ++seq.current;
    inflight.current?.abort();
    const ctl = new AbortController();
    inflight.current = ctl;
    if (!silent) setLoading(true);
    try {
      const j = await api.get(path, query ? { query, signal: ctl.signal } : { signal: ctl.signal });
      if (my !== seq.current) return;
      setDataRaw(transformRef.current ? transformRef.current(j) : j);
      setDataPath(path);
      setErrorRaw(null);
      setLoadedAt(Date.now());
    } catch (e) {
      if (my !== seq.current || e?.name === 'AbortError') return;
      // Another path's answer is masked below; this path's earlier answer
      // stays beside the error, which says it is not current.
      setErrorRaw(e);
      setErrPath(path);
    } finally {
      if (my === seq.current) setLoading(false);
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps, react-hooks/use-memo -- caller-supplied `deps` are spread by design
  }, [path, enabled, ...deps]);

  useEffect(() => {
    load();
    // Unmount, or `load` replaced by a new path/deps: drop the old request.
    // Bumping `seq` keeps its late settle from touching state.
    return () => { seq.current += 1; inflight.current?.abort(); inflight.current = null; };
  }, [load]);

  useEffect(() => {
    if (!poll || !path || !enabled) return undefined;
    // A hidden tab does not poll (nobody can read the answer); coming back
    // to the tab refreshes once so the figure is not stale on return.
    const hidden = () => typeof document !== 'undefined' && document.hidden;
    const t = setInterval(() => { if (!hidden()) load({ silent: true }); }, poll);
    const onVis = () => { if (!hidden()) load({ silent: true }); };
    if (typeof document !== 'undefined') document.addEventListener('visibilitychange', onVis);
    return () => {
      clearInterval(t);
      if (typeof document !== 'undefined') document.removeEventListener('visibilitychange', onVis);
    };
  }, [poll, path, enabled, load]);

  const setData = useCallback((v) => { setDataRaw(v); setDataPath(path); }, [path]);
  const current = dataPath === path;
  return { data: current ? data : null, error: errPath === path ? error : null, loading,
           loadedAt: current ? loadedAt : null, reload: load, setData };
}

/** Imperative mutation wrapper: `const { run, busy, error } = useMutation(fn)`. */
export function useMutation(fn) {
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState(null);
  const run = useCallback(async (...args) => {
    setBusy(true); setError(null);
    try { return await fn(...args); }
    catch (e) { setError(e); throw e; }
    finally { setBusy(false); }
  }, [fn]);
  return { run, busy, error, clearError: () => setError(null) };
}

export default useApi;
