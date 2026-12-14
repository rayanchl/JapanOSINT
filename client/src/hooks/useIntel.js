import { useCallback, useMemo } from 'react';
import { useInfiniteQuery } from '@tanstack/react-query';
import { api } from '../api/client.js';
import { useAppQueryClient, useQueryScope } from '../api/queryClient.js';

/**
 * Cursor-paged reader for the intel feed envelope
 *   { data: [...], page: { next_cursor, limit, total | total_gte }, meta }
 * served by /api/intel/items and /api/intel/search (core/intelapi.c).
 *
 * Every accepted filter is a query key: source, q, qAlt, lang, since, until,
 * record_type, sub_source_id, has_geom, tag, limit, sort, total, collapse,
 * lang_view. A failed request lands in `error` and is never an empty page.
 */
export function useIntelItems(path, params, { enabled = true } = {}) {
  // TanStack Query (2026-12-13): one infinite query per (path, params). The
  // contract is unchanged: `reload` starts again from the first page,
  // `loadMore` appends the next cursor page, and a failure is `error`.
  const client = useAppQueryClient();
  const key = JSON.stringify(params || {});
  // Workspace and account lead the key: one tenant's feed is never another's.
  const scope = useQueryScope();
  const queryKey = useMemo(() => [...scope, 'intel-items', path, key], [scope, path, key]);
  const q = useInfiniteQuery({
    queryKey,
    queryFn: ({ pageParam, signal }) => {
      const query = { ...JSON.parse(key) };
      if (pageParam) query.cursor = pageParam;
      return api.get(path, { query, signal });
    },
    initialPageParam: null,
    getNextPageParam: (last) => last?.page?.next_cursor || undefined,
    enabled: Boolean(enabled),
  }, client);

  const pages = q.data?.pages;
  const items = useMemo(
    () => (pages || []).flatMap((pg) => (Array.isArray(pg?.data) ? pg.data : [])),
    [pages],
  );
  const last = pages && pages.length ? pages[pages.length - 1] : null;
  const page = last?.page || null;
  const meta = last?.meta || null;

  const reload = useCallback(
    () => client.resetQueries({ queryKey, exact: true }),
    [client, queryKey],
  );
  const { hasNextPage, isFetchingNextPage, fetchNextPage } = q;
  const loadMore = useCallback(async () => {
    if (!hasNextPage || isFetchingNextPage) return;
    await fetchNextPage();
  }, [hasNextPage, isFetchingNextPage, fetchNextPage]);

  const loading = Boolean(enabled) && q.isPending;
  const total = page?.total ?? null;
  const totalGte = page?.total_gte ?? null;
  return { items, page, meta, error: q.error || null, loading, loadingMore: isFetchingNextPage, reload, loadMore,
    hasMore: Boolean(page?.next_cursor), total, totalGte };
}

/** Human "since" presets → ISO timestamps. */
export const SINCE_PRESETS = [
  { value: '', label: 'Any time' },
  { value: '1h', label: '1 h' },
  { value: '24h', label: '24 h' },
  { value: '7d', label: '7 d' },
  { value: '30d', label: '30 d' },
];
export function sinceIso(preset, now = Date.now()) {
  const m = /^(\d+)([hd])$/.exec(preset || '');
  if (!m) return undefined;
  const ms = Number(m[1]) * (m[2] === 'h' ? 3600e3 : 86400e3);
  // Floored to the whole minute, so two calls a few ms apart agree. This is a
  // second line of defence for a caller that computes it during render (see
  // useSinceIso, the first): a per-millisecond value in a request key re-keys
  // the request on every render.
  return new Date(Math.floor((now - ms) / 60000) * 60000).toISOString();
}

/**
 * `sinceIso(preset)` pinned for as long as the preset is unchanged. Calling
 * sinceIso() during render gave a new millisecond timestamp every render; it
 * is part of useIntelItems' params key, so every render refetched and every
 * response re-rendered — an unbounded request loop (84 COUNT queries per
 * 500 ms against the server). The window is anchored when the user picks it.
 */
export function useSinceIso(preset) {
  return useMemo(() => sinceIso(preset), [preset]);
}
