// A body belongs to the path that answered it. Neither hook used to clear
// `data`/`rows` when `path` changed or when the new request failed, so a
// failed filter change showed the old filter's rows under an error and a
// detail page whose :id changed showed the previous source's body.
import { describe, it, expect, vi, afterEach } from 'vitest';
import { renderHook, cleanup, waitFor, act } from '@testing-library/react';
import { useApi } from '../useApi.js';
import { usePagedList } from '../usePagedList.js';

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); });

function mockFetch(route) {
  globalThis.fetch = vi.fn(async (input) => {
    const url = typeof input === 'string' ? input : input.url;
    const r = await route(new URL(url, 'http://x'));
    const status = r && r.__status ? r.__status : 200;
    return new Response(JSON.stringify(r ?? {}), { status, headers: { 'content-type': 'application/json' } });
  });
}

describe('useApi — data follows the path', () => {
  it('never shows the previous path\'s body, while loading or after a failure', async () => {
    mockFetch((u) => (u.pathname === '/api/sources/b/detail' ? { __status: 500, error: 'boom' } : { id: u.pathname }));
    const { result, rerender } = renderHook(({ p }) => useApi(p), { initialProps: { p: '/api/sources/a/detail' } });
    await waitFor(() => expect(result.current.data?.id).toBe('/api/sources/a/detail'));
    rerender({ p: '/api/sources/b/detail' });
    expect(result.current.data).toBeNull();          // the very next render, before the request answers
    await waitFor(() => expect(result.current.error).toBeTruthy());
    expect(result.current.data).toBeNull();
    rerender({ p: '/api/sources/c/detail' });
    expect(result.current.error).toBeNull();         // b's error is not c's
    await waitFor(() => expect(result.current.data?.id).toBe('/api/sources/c/detail'));
  });

  it('a reload of the SAME path keeps the data, also when it fails', async () => {
    let fail = false;
    mockFetch(() => (fail ? { __status: 500, error: 'boom' } : { v: 1 }));
    const { result } = renderHook(() => useApi('/api/x'));
    await waitFor(() => expect(result.current.data).toEqual({ v: 1 }));
    fail = true;
    await act(async () => { await result.current.reload({ silent: true }); });
    expect(result.current.error).toBeTruthy();
    expect(result.current.data).toEqual({ v: 1 });
    await act(async () => { await result.current.reload(); });
    expect(result.current.data).toEqual({ v: 1 });
  });

  it('setData lands on the current path', async () => {
    mockFetch(() => ({ v: 1 }));
    const { result } = renderHook(() => useApi('/api/x'));
    await waitFor(() => expect(result.current.data).toEqual({ v: 1 }));
    act(() => { result.current.setData({ v: 2 }); });
    expect(result.current.data).toEqual({ v: 2 });
  });
});

describe('usePagedList — rows follow the path', () => {
  it('a failed filter change does not leave the old filter\'s rows under the error', async () => {
    mockFetch((u) => (u.searchParams.get('status') === 'offline'
      ? { __status: 500, error: 'boom' }
      : { data: [{ id: 1 }, { id: 2 }], page: { total: 2, has_more: false }, meta: { m: 1 } }));
    const { result, rerender } = renderHook(({ p }) => usePagedList(p), { initialProps: { p: '/api/sources/search?status=online' } });
    await waitFor(() => expect(result.current.rows.length).toBe(2));
    expect(result.current.loaded).toBe(true);
    rerender({ p: '/api/sources/search?status=offline' });
    expect(result.current.rows).toEqual([]);         // before the request answers
    expect(result.current.total).toBeNull();
    await waitFor(() => expect(result.current.error).toBeTruthy());
    expect(result.current.rows).toEqual([]);
    expect(result.current.meta).toBeNull();
    expect(result.current.loaded).toBe(false);
  });

  it('a silent reload of the SAME path keeps the rows when it fails', async () => {
    let fail = false;
    mockFetch(() => (fail ? { __status: 500, error: 'boom' } : { data: [{ id: 1 }], page: { total: 1, has_more: false } }));
    const { result } = renderHook(() => usePagedList('/api/saved-searches'));
    await waitFor(() => expect(result.current.rows.length).toBe(1));
    fail = true;
    await act(async () => { await result.current.reload({ silent: true }); });
    expect(result.current.error).toBeTruthy();
    expect(result.current.rows).toEqual([{ id: 1 }]);
  });
});
