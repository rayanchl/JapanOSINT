// Audit 2026-12-12 (clients section): state that misled after an error.
//  - usePagedList kept the previous filter's rows beside a new filter's error;
//  - savedStore lost bookmarks made in a second tab;
//  - useEntity put ids with '/' or '?' into the path unencoded;
//  - camera discovery replaced a missing run start with "now", swallowed poll
//    errors and did not say when the post-run re-read came back full.
import { describe, it, expect, vi, afterEach } from 'vitest';
import { renderHook, waitFor, cleanup, act } from '@testing-library/react';
import { usePagedList } from '../usePagedList.js';
import { useEntity } from '../useSearch.js';
import useCameraDiscoveryStream, { SEED_LIMIT } from '../useCameraDiscoveryStream.js';

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); vi.useRealTimers(); });

const json = (status, body) => new Response(JSON.stringify(body), { status, headers: { 'content-type': 'application/json' } });

describe('usePagedList', () => {
  it('clears the previous list when the new one fails', async () => {
    globalThis.fetch = vi.fn(async (input) => {
      const url = String(typeof input === 'string' ? input : input.url);
      return url.includes('/b') ? json(500, { error: 'boom' }) : json(200, { data: [{ id: 1 }, { id: 2 }], page: { total: 2 } });
    });
    const { result, rerender } = renderHook(({ p }) => usePagedList(p), { initialProps: { p: '/api/a' } });
    await waitFor(() => expect(result.current.rows.length).toBe(2));
    rerender({ p: '/api/b' });
    await waitFor(() => expect(result.current.error).toBeTruthy());
    expect(result.current.rows).toEqual([]);
  });
});

describe('savedStore across tabs', () => {
  it('a mutation re-reads storage and a storage event refreshes subscribers', async () => {
    window.localStorage.clear();
    vi.resetModules();
    const { savedStore } = await import('../../store/savedStore.js');
    savedStore.save({ kind: 'entity', refId: 'a', displayName: 'A' });
    // The other tab writes B.
    const other = JSON.parse(window.localStorage.getItem('osint:saved:v1'));
    other.unshift({ id: 'entity:b', kind: 'entity', refId: 'b', displayName: 'B', properties: {} });
    window.localStorage.setItem('osint:saved:v1', JSON.stringify(other));
    const seen = [];
    savedStore.subscribe((xs) => seen.push(xs.length));
    window.dispatchEvent(new StorageEvent('storage', { key: 'osint:saved:v1' }));
    expect(seen[seen.length - 1]).toBe(2);
    // This tab now saves C: B must survive.
    savedStore.save({ kind: 'entity', refId: 'c', displayName: 'C' });
    const ids = JSON.parse(window.localStorage.getItem('osint:saved:v1')).map((x) => x.id).sort();
    expect(ids).toEqual(['entity:a', 'entity:b', 'entity:c']);
  });
});

describe('useEntity', () => {
  it('encodes type and id into the path', async () => {
    const calls = [];
    globalThis.fetch = vi.fn(async (input) => { calls.push(String(typeof input === 'string' ? input : input.url)); return json(200, {}); });
    renderHook(() => useEntity('url', 'https://x.jp/a?b=1'));
    await waitFor(() => expect(calls.length).toBe(3));
    for (const c of calls) expect(c).toContain('/api/entities/url/https%3A%2F%2Fx.jp%2Fa%3Fb%3D1');
  });
});

describe('useEntity on TanStack Query', () => {
  it('keeps one error slot per request and reloads on demand', async () => {
    let n = 0;
    globalThis.fetch = vi.fn(async (input) => {
      const url = String(typeof input === 'string' ? input : input.url);
      if (url.includes('/graph')) { n += 1; return n === 1 ? json(500, { error: 'graph down' }) : json(200, { nodes: [{ id: 1 }], edges: [] }); }
      if (url.includes('/mentions')) return json(200, { mentions: [{ id: 'm' }] });
      return json(200, { name: 'Acme' });
    });
    const { result } = renderHook(() => useEntity('company', 'acme'));
    await waitFor(() => expect(result.current.loading).toBe(false));
    expect(result.current.profile).toEqual({ name: 'Acme' });
    expect(result.current.errors.graph).toMatch(/graph down/);
    expect(result.current.graph.nodes).toEqual([]);
    expect(result.current.mentions.length).toBe(1);
    await act(async () => { await result.current.reload(); });
    await waitFor(() => expect(result.current.graph.nodes.length).toBe(1));
    expect(result.current.errors.graph).toBeNull();
  });
});

describe('useCameraDiscoveryStream (polling, no /ws)', () => {
  it('states poll errors and never invents a start time', async () => {
    let status = 500;
    globalThis.fetch = vi.fn(async (input) => {
      const url = String(typeof input === 'string' ? input : input.url);
      if (url.includes('run-status')) {
        return status === 500 ? json(500, { error: 'down' }) : json(200, { running: true, run_id: 'r1' });
      }
      return json(200, { events: [] });
    });
    const { result } = renderHook(() => useCameraDiscoveryStream());
    await waitFor(() => expect(result.current.pollError).toMatch(/run status: HTTP 500/));
    status = 200;
    // Visibility change triggers an immediate re-poll.
    await act(async () => { document.dispatchEvent(new Event('visibilitychange')); });
    await waitFor(() => expect(result.current.activeRun).toBeTruthy());
    expect(result.current.pollError).toBeNull();
    expect(result.current.activeRun.started_ms).toBeNull();
    expect(result.current.activeRun.elapsed_ms).toBeNull();
  });

  it('exposes its bounds', () => {
    globalThis.fetch = vi.fn(async () => json(200, { events: [] }));
    const { result } = renderHook(() => useCameraDiscoveryStream());
    expect(result.current.headLimit).toBe(SEED_LIMIT);
    expect(result.current.maxEvents).toBe(2000);
    expect(result.current.bufferTrimmed).toBe(false);
    expect(result.current.headTruncated).toBe(false);
  });
});
