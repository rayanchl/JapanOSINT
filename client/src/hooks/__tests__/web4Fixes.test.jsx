// Audit round 3 (R-WEB): state that crossed a workspace or misled after an error.
//  - TanStack keys carried no tenant and the cache survived a workspace switch;
//  - useEntity showed entity A under entity B's URL while B loaded;
//  - the map layer cache was not keyed by workspace nor cleared on sign-out;
//  - a missing provider status was shown as 'ok'; "/5" was invented;
//  - the time window used fetched_at as event time and read zone-less stamps
//    as local time; useApi kept another path's data after a failed load;
//  - the modal sheet had no focus trap.
import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { renderHook, render, waitFor, cleanup, act, screen } from '@testing-library/react';
import { QueryClientProvider } from '@tanstack/react-query';
import { queryClient, setQueryScope, getQueryScope } from '../../api/queryClient.js';
import { useEntity } from '../useSearch.js';
import { useIntelItems } from '../useIntel.js';
import { useApi } from '../useApi.js';
import { featureTime, applyTimeWindow } from '../useTimeWindow.js';
import { SearchLinks, roundSuffix } from '../../components/search/pipeline.js';
import { isMuted } from '../../components/alerts/alertShared.jsx';
import { Sheet } from '../../components/ui/kit.jsx';

const realFetch = globalThis.fetch;
afterEach(() => {
  cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks();
  setQueryScope(null, null); queryClient.clear();
});

const json = (status, body) => new Response(JSON.stringify(body), { status, headers: { 'content-type': 'application/json' } });
const urlOf = (input) => String(typeof input === 'string' ? input : input.url);
const wrapper = ({ children }) => <QueryClientProvider client={queryClient}>{children}</QueryClientProvider>;

describe('query scope', () => {
  it('a workspace change clears the cache and re-keys the feed', async () => {
    setQueryScope('t1', 'u1');
    let tenant = 't1';
    globalThis.fetch = vi.fn(async () => json(200, { data: [{ uid: `from-${tenant}` }], page: {} }));
    const { result } = renderHook(() => useIntelItems('/api/intel/items', { limit: 5 }), { wrapper });
    await waitFor(() => expect(result.current.items.map((x) => x.uid)).toEqual(['from-t1']));
    tenant = 't2';
    act(() => { setQueryScope('t2', 'u1'); });
    expect(getQueryScope()).toEqual(['t2', 'u1']);
    // Never t1's answer under t2.
    expect(result.current.items.map((x) => x.uid)).not.toContain('from-t1');
    await waitFor(() => expect(result.current.items.map((x) => x.uid)).toEqual(['from-t2']));
    const keys = queryClient.getQueryCache().getAll().map((q) => q.queryKey);
    expect(keys.every((k) => k[0] === 't2')).toBe(true);
  });
});

describe('useEntity placeholder', () => {
  it('never shows entity A under entity B, and marks a same-entity placeholder', async () => {
    const gates = {};
    globalThis.fetch = vi.fn((input) => {
      const url = urlOf(input);
      const id = url.includes('/b') ? 'b' : 'a';
      if (url.includes('/graph') || url.includes('/mentions')) return Promise.resolve(json(200, {}));
      if (id === 'b') return new Promise((res) => { gates.b = () => res(json(200, { value: 'B' })); });
      return Promise.resolve(json(200, { value: 'A' }));
    });
    const { result, rerender } = renderHook(({ id }) => useEntity('company', id), { wrapper, initialProps: { id: 'a' } });
    await waitFor(() => expect(result.current.profile).toEqual({ value: 'A' }));
    rerender({ id: 'b' });
    await waitFor(() => expect(result.current.loading).toBe(true));
    expect(result.current.profile).toBeNull();
    expect(result.current.placeholder).toBe(false);
    await act(async () => { gates.b?.(); });
    await waitFor(() => expect(result.current.profile).toEqual({ value: 'B' }));
  });
});

describe('local data on sign-out', () => {
  it('drops every map layer and catalogue key, in every workspace', async () => {
    sessionStorage.setItem('useMapLayers:cache:t1|u1:quakes', '{"type":"FeatureCollection","features":[]}');
    sessionStorage.setItem('useMapLayers:cache:legacy', '{}');
    sessionStorage.setItem('useLayerCatalog:v2:t1', '[]');
    sessionStorage.setItem('unrelated', 'keep');
    const { releaseLocalData } = await import('../../auth/localData.js');
    setQueryScope('t1', 'u1');
    releaseLocalData();
    expect(sessionStorage.getItem('useMapLayers:cache:t1|u1:quakes')).toBeNull();
    expect(sessionStorage.getItem('useMapLayers:cache:legacy')).toBeNull();
    expect(sessionStorage.getItem('useLayerCatalog:v2:t1')).toBeNull();
    expect(sessionStorage.getItem('unrelated')).toBe('keep');
    expect(getQueryScope()).toEqual([null, null]);
  });
});

describe('search pipeline wording', () => {
  it('a provider with no status is "not reported", never ok', () => {
    const snap = { results: { services: [{ name: 'X', sources: [{ name: 'h', records: 1 }] }] } };
    const [s] = SearchLinks.sourcesOf('X', snap);
    expect(s.status).toBeNull();
  });
  it('an ok then unreported provider is not ok; a failure still wins', () => {
    const snap = { results: { services: [
      { name: 'X', sources: [{ name: 'h', status: 'ok' }] },
      { name: 'X', sources: [{ name: 'h' }] },
      { name: 'X', sources: [{ name: 'g', status: 'ok' }] },
      { name: 'X', sources: [{ name: 'g', status: 'error' }] },
    ] } };
    const out = Object.fromEntries(SearchLinks.sourcesOf('X', snap).map((x) => [x.name, x.status]));
    expect(out).toEqual({ h: null, g: 'error' });
  });
  it('no invented round maximum', () => {
    expect(roundSuffix({ current_round: 2 })).toBe(' · round 2');
    expect(roundSuffix({ current_round: 2, max_rounds: 3 })).toBe(' · round 2/3');
  });
});

describe('time window', () => {
  it('fetched_at / updated_at are never event time', () => {
    expect(Number.isNaN(featureTime({ properties: { fetched_at: '2026-12-01T00:00:00Z' } }, null))).toBe(true);
    expect(Number.isNaN(featureTime({ properties: { updated_at: '2026-12-01T00:00:00Z' } }, null))).toBe(true);
    expect(featureTime({ properties: { published_at: '2026-12-01T00:00:00Z' } }, null)).toBe(Date.UTC(2026, 11, 1));
  });
  it('a declared field is the only source when declared', () => {
    const f = { properties: { published_at: '2026-12-01T00:00:00Z', obs: '2026-12-02T00:00:00Z' } };
    expect(featureTime(f, { field: 'obs' })).toBe(Date.UTC(2026, 11, 2));
    expect(Number.isNaN(featureTime(f, { field: 'missing' }))).toBe(true);
  });
  it('a zone-less SQLite stamp is UTC', () => {
    expect(featureTime({ properties: { time: '2026-12-01 09:00:00' } }, null)).toBe(Date.UTC(2026, 11, 1, 9));
  });
  it('counts records left out for want of a time', () => {
    const fc = { type: 'FeatureCollection', features: [
      { properties: { time: '2026-12-01T00:00:00Z' } }, { properties: {} },
    ] };
    const { view } = applyTimeWindow({ a: fc }, { a: { visible: true } }, {}, { at: Date.UTC(2026, 11, 1, 1), windowSec: 7200 });
    expect(view.a._timeWindow).toMatchObject({ shown: 1, of: 2, noTime: 1 });
  });
});

describe('useApi', () => {
  it('a failed load of a new path drops the previous path data', async () => {
    globalThis.fetch = vi.fn(async (input) => (urlOf(input).includes('/b') ? json(500, { error: 'boom' }) : json(200, { rows: [1] })));
    const { result, rerender } = renderHook(({ p }) => useApi(p), { initialProps: { p: '/api/a' } });
    await waitFor(() => expect(result.current.data).toEqual({ rows: [1] }));
    rerender({ p: '/api/b' });
    await waitFor(() => expect(result.current.error).toBeTruthy());
    expect(result.current.data).toBeNull();
  });
});

describe('alert mutes', () => {
  it('a zone-less T stamp is UTC, not local', () => {
    const future = new Date(Date.now() + 3600_000).toISOString().slice(0, 19);   // zone-less, UTC
    const past = new Date(Date.now() - 3600_000).toISOString().slice(0, 19);
    expect(isMuted(future)).toBe(true);
    expect(isMuted(past)).toBe(false);
  });
});

describe('Sheet focus trap', () => {
  it('moves focus in, cycles Tab inside, and restores focus on close', () => {
    const outside = document.createElement('button');
    document.body.appendChild(outside);
    outside.focus();
    const { rerender } = render(
      <Sheet open onClose={() => {}} title="T" footer={<button type="button">Last</button>}><button type="button">Mid</button></Sheet>,
    );
    const close = screen.getByLabelText('Close');
    const last = screen.getByText('Last');
    expect(document.activeElement).toBe(close);
    last.focus();
    act(() => { document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Tab', bubbles: true })); });
    expect(document.activeElement).toBe(close);
    act(() => { document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Tab', shiftKey: true, bubbles: true })); });
    expect(document.activeElement).toBe(last);
    rerender(<Sheet open={false} onClose={() => {}} title="T"><span /></Sheet>);
    expect(document.activeElement).toBe(outside);
    outside.remove();
  });
});
