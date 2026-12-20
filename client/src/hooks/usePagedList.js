import { useCallback, useEffect, useRef, useState, useLayoutEffect } from 'react';
import { api } from '../api/client.js';

/**
 * Offset-paged server lists: {data:[…], page:{limit, offset, count, total, has_more}}.
 *
 * The evidence, saved-search, search-history and maintenance routes all answer
 * in that shape now (native/core/{evidence,savedsearchapi,maintenanceapi}.c).
 * They used to return one fixed slice with only its own size, so these screens
 * could say no more than "N loaded · more on the server". With a measured
 * `total` and `has_more` they page through instead, and say "showing N of M".
 */

/** `path` plus limit/offset, keeping the query string `path` already carries. */
export function pageUrl(path, limit, offset) {
  const sep = path.includes('?') ? '&' : '?';
  return `${path}${sep}limit=${limit}&offset=${offset}`;
}

/**
 * Append a page to the rows already held, dropping any row already present.
 * Offset paging shifts by one when a row is inserted or deleted between two
 * requests; a duplicate key is that shift, not a second record.
 */
export function appendPage(rows, next, key = 'id') {
  const keyOf = typeof key === 'function' ? key : (r) => r?.[key];
  const seen = new Set(rows.map(keyOf));
  const out = rows.slice();
  for (const r of next || []) {
    const k = keyOf(r);
    if (k != null && seen.has(k)) continue;
    seen.add(k);
    out.push(r);
  }
  return out;
}

/** Where the next page starts: what the server says it served, not rows.length. */
export function nextOffset(page, fallback = 0) {
  if (page && Number.isFinite(page.offset) && Number.isFinite(page.count)) return page.offset + page.count;
  return fallback;
}

/**
 * {total, hasMore} out of a page block. total stays null when the server sent null.
 *
 * Some routes answer `page:{limit, offset, total}` with no `has_more` (GET
 * /api/sources/:id/logs, miscapi.c). There `shown` (the rows held) against the
 * measured `total` is the answer, so a list of 20 of 4,312 runs is not read as
 * complete just because one field was not sent. A missing total stays
 * "unknown", never "no more".
 */
export function pageBound(page, shown) {
  const total = page && Number.isFinite(page.total) ? page.total : null;
  let hasMore = Boolean(page?.has_more);
  if (page && page.has_more === undefined && total != null) {
    const held = Number.isFinite(shown) ? shown
      : (Number.isFinite(page.offset) && Number.isFinite(page.count) ? page.offset + page.count : null);
    if (held != null) hasMore = held < total;
  }
  return { total, hasMore };
}

/**
 * Load an offset-paged list and page through it.
 *
 *   const { rows, total, hasMore, loadMore, loadingMore, reload } = usePagedList('/api/saved-searches?kind=intel');
 *
 * `rows` is everything loaded so far. A silent `reload()` (after a mutation)
 * re-reads as many rows as are on screen, up to the server's 200 per request,
 * so pinning one entry does not collapse a list the user has paged through.
 */
const NO_ROWS = [];

export function usePagedList(path, { pageSize = 50, deps = [], key = 'id', enabled = true, maxPage = 200 } = {}) {
  const [rows, setRowsRaw] = useState(NO_ROWS);
  /* The path the rows (and page/meta) were loaded FROM, and the path the
   * error belongs to. On a path change (a new filter) the old list is masked
   * at render, from state, so it is not shown while the new one loads, nor
   * under the new one's error. */
  const [rowsPath, setRowsPath] = useState(null);
  const [errPath, setErrPath] = useState(null);
  const [page, setPage] = useState(null);
  const [meta, setMeta] = useState(null);
  const [error, setError] = useState(null);
  const [moreError, setMoreError] = useState(null);
  const [loading, setLoading] = useState(Boolean(path) && enabled);
  const [loadingMore, setLoadingMore] = useState(false);
  const [loaded, setLoaded] = useState(false);
  const seq = useRef(0);
  const shown = useRef(0);
  useLayoutEffect(() => { shown.current = rows.length; });
  // Requests in flight (a reload and/or a "load more"). Leaving the page or
  // replacing the list aborts them, so the server stops building pages nobody
  // will read (native/core/reqcancel.h).
  const inflight = useRef(new Set());
  const tracked = useCallback(() => {
    const ctl = new AbortController();
    inflight.current.add(ctl);
    return ctl;
  }, []);
  const abortAll = useCallback(() => {
    inflight.current.forEach((c) => c.abort());
    inflight.current.clear();
  }, []);

  const reload = useCallback(async ({ silent = false } = {}) => {
    if (!path || !enabled) { setLoading(false); return; }
    const my = ++seq.current;
    abortAll();
    const ctl = tracked();
    if (!silent) setLoading(true);
    const size = silent ? Math.min(maxPage, Math.max(pageSize, shown.current)) : pageSize;
    try {
      const j = await api.get(pageUrl(path, size, 0), { signal: ctl.signal });
      if (my !== seq.current) return;
      setRowsRaw(Array.isArray(j?.data) ? j.data : NO_ROWS);
      setRowsPath(path);
      setPage(j?.page ?? null);
      setMeta(j?.meta ?? null);
      setError(null);
      setMoreError(null);
      setLoaded(true);
    } catch (e) {
      if (my !== seq.current || e?.name === 'AbortError') return;
      setError(e);
      setErrPath(path);
      // A full (non-silent) load is a new list: a new path, filter or a
      // retry. Its failure must not leave the previous list's rows on screen
      // beside the error as if they answered this one. A silent refresh of
      // the same list keeps what is shown and states the error.
      if (!silent) {
        setRowsRaw(NO_ROWS);
        setPage(null);
        setMeta(null);
        setLoaded(false);
      }
    } finally {
      inflight.current.delete(ctl);
      if (my === seq.current) setLoading(false);
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps, react-hooks/use-memo -- caller-supplied `deps` are spread by design
  }, [path, enabled, pageSize, maxPage, ...deps]);

  useEffect(() => {
    reload();
    // Unmount, or a new path/deps: drop what is in flight. Bumping `seq`
    // keeps a late settle from touching state.
    return () => { seq.current += 1; abortAll(); };
  }, [reload, abortAll]);

  const loadMore = useCallback(async () => {
    if (!path || !pageBound(page, shown.current).hasMore) return;
    const my = seq.current;
    const ctl = tracked();
    setLoadingMore(true);
    try {
      const j = await api.get(pageUrl(path, pageSize, nextOffset(page, shown.current)), { signal: ctl.signal });
      if (my !== seq.current) return;              // a reload replaced the list
      setRowsRaw((prev) => appendPage(prev, Array.isArray(j?.data) ? j.data : [], key));
      setPage(j?.page ?? null);
      setMoreError(null);
    } catch (e) {
      if (my === seq.current && e?.name !== 'AbortError') setMoreError(e);
    } finally {
      inflight.current.delete(ctl);
      // An aborted "load more" belongs to a list that was replaced or left;
      // the spinner is cleared either way.
      setLoadingMore(false);
    }
  }, [path, page, pageSize, key, tracked]);

  const setRows = useCallback((v) => { setRowsRaw(v); setRowsPath(path); }, [path]);
  const current = rowsPath === path;
  const shownRows = current ? rows : NO_ROWS;
  const shownPage = current ? page : null;
  const { total, hasMore } = pageBound(shownPage, shownRows.length);
  return { rows: shownRows, page: shownPage, meta: current ? meta : null, total, hasMore,
           error: errPath === path ? error : null, moreError: current ? moreError : null,
           loading, loaded: current && loaded, loadingMore, loadMore, reload, setRows };
}

/**
 * Page through a list whose FIRST page arrived inside a bigger response (the
 * maintenance digest and the per-source pipeline view embed each list's first
 * page plus `pages.<name>`). `urlFor(offset)` builds the URL of a later page.
 * Resets whenever `initialRows` changes identity (the parent reloaded).
 */
export function useMoreRows(initialRows, initialPage, urlFor, { key = 'id' } = {}) {
  const [rows, setRows] = useState(initialRows || []);
  const [page, setPage] = useState(initialPage || null);
  const [loadingMore, setLoadingMore] = useState(false);
  const [moreError, setMoreError] = useState(null);
  const [gen, setGen] = useState(0);
  const genRef = useRef(0);
  useLayoutEffect(() => { genRef.current = gen; });

  // The parent reloaded (new first page): start over from it. Derived while
  // rendering — the React-documented reset-on-prop-change pattern.
  const [seen, setSeen] = useState({ initialRows, initialPage });
  if (seen.initialRows !== initialRows || seen.initialPage !== initialPage) {
    setSeen({ initialRows, initialPage });
    setGen(gen + 1);
    setRows(initialRows || []);
    setPage(initialPage || null);
    setMoreError(null);
    setLoadingMore(false);
  }

  const loadMore = useCallback(async () => {
    if (!page?.has_more || !urlFor) return;
    const my = genRef.current;
    setLoadingMore(true);
    try {
      const j = await api.get(urlFor(nextOffset(page, rows.length)));
      if (my !== genRef.current) return;
      setRows((prev) => appendPage(prev, Array.isArray(j?.data) ? j.data : [], key));
      setPage(j?.page ?? null);
      setMoreError(null);
    } catch (e) {
      if (my === genRef.current && e?.name !== 'AbortError') setMoreError(e);
    } finally {
      if (my === genRef.current) setLoadingMore(false);
    }
  }, [page, rows.length, urlFor, key]);

  const { total, hasMore } = pageBound(page);
  return { rows, page, total, hasMore, loadingMore, moreError, loadMore };
}

export default usePagedList;
