// "Also listed" (core/also_listed.def): a collector page shows the rows ALSO listed under it as a separate
// section with each row's basis (never inside its own totals), and a source page names the other
// collectors it is listed under with the publisher label that put it there.
import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { render, cleanup, screen, waitFor } from '@testing-library/react';
import { MemoryRouter, Routes, Route } from 'react-router-dom';
import CollectorDetailPage from '../../collectors/CollectorDetailPage.jsx';
import SourceDetailPage from '../SourceDetailPage.jsx';

vi.mock('../../panels/SourcesPanel.jsx', () => ({ default: () => null }));

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); });

function mockFetch(route) {
  const calls = [];
  globalThis.fetch = vi.fn(async (input) => {
    const url = typeof input === 'string' ? input : input.url;
    calls.push(url);
    const r = route(url);
    return new Response(JSON.stringify(r ?? {}), { status: 200, headers: { 'content-type': 'application/json' } });
  });
  return calls;
}
const path = (url) => new URL(url, 'http://x').pathname;
const qp = (url, k) => new URL(url, 'http://x').searchParams.get(k);

const HEAD = (alsoSources) => ({
  collector: { key: 'hp3b66_socrata_health', label: 'Socrata (b66): health', label_ja: null, description: null, parent: 'grp_health', is_group: false, group: 'grp_health', group_label: 'Health',
    sources: 2, scheduled: 2, pivots: 0, internal: 0, unreachable: 0, items: 5, notices: 0, last_fetched: null,
    also_listed: { sources: alsoSources, items: 0 },
    status: { online: 0, degraded: 0, offline: 0, pending: 2 }, categories: { values: [] }, engines: { values: [] } },
  children: [], member_keys: [], is_group: false, groups: { values: [], shown: 0, total: 0 },
  sources: { data: [{ id: 'OWN_1', name: 'Own row', collector: 'hp3b66_socrata_health', status: 'pending', engine: 'hpengine', kind: 'scheduled', interval: 3600, item_count: 5, trust: { rated: false } }],
    page: { limit: 50, offset: 0, count: 1, total: 1, has_more: false } },
});

describe('collector page: also listed here', () => {
  it('shows the also-listed rows apart from the own totals, each with its basis', async () => {
    const calls = mockFetch((url) => {
      if (path(url) === '/api/collectors/hp3b66_socrata_health') return HEAD(1);
      if (path(url) === '/api/sources/search') return { data: [{ id: 'ALSO_1', name: 'Covid dashboard', collector: 'hp3b66_socrata', collector_label: 'Socrata (b66)', also_listed: { collector: 'hp3b66_socrata_health', basis: 'publisher tag: covid19' } }],
        page: { limit: 500, offset: 0, count: 1, total: 1, has_more: false }, meta: {} };
      return {};
    });
    render(<MemoryRouter initialEntries={['/console/collectors/hp3b66_socrata_health']}><Routes><Route path="/console/collectors/:key" element={<CollectorDetailPage />} /></Routes></MemoryRouter>);
    await waitFor(() => expect(screen.getByText('Covid dashboard')).toBeTruthy());
    expect(screen.getByText('Also listed here (1)')).toBeTruthy();
    expect(screen.getByText('publisher tag: covid19')).toBeTruthy();
    const s = calls.find((u) => path(u) === '/api/sources/search');
    expect(qp(s, 'collector')).toBe('hp3b66_socrata_health');
    expect(qp(s, 'include_also')).toBe('only');
    // the own list is untouched: its row is there, the also row is not in it
    expect(screen.getByText('Own row')).toBeTruthy();
  });
  it('shows no section and asks for nothing when the collector has no also-listed rows', async () => {
    const calls = mockFetch((url) => path(url) === '/api/collectors/hp3b66_socrata_health' ? HEAD(0) : {});
    render(<MemoryRouter initialEntries={['/console/collectors/hp3b66_socrata_health']}><Routes><Route path="/console/collectors/:key" element={<CollectorDetailPage />} /></Routes></MemoryRouter>);
    await waitFor(() => expect(screen.getByText('Own row')).toBeTruthy());
    expect(screen.queryByText(/Also listed here/)).toBeNull();
    expect(calls.some((u) => path(u) === '/api/sources/search')).toBe(false);
  });
});

const DETAIL = (alsoUnder) => ({
  registry: { id: 'T_ALSO', name: 'Covid dashboard', name_ja: null, collector: 'hp3b66_socrata', collector_meta: { label: 'Socrata (b66)' }, category: 'open-data', type: 'api', engine: 'hpengine', kind: 'pivot', interval: 0, url: 'https://x.test', host: 'x.test', description: null, license: null, layer: null, free_tier: true, is_entity_pivot: false },
  also_listed_under: alsoUnder,
  engine: { engine: 'hpengine', mode: 'json', kind: 'pivot', entity_tokens: [], request: { method: 'GET', url: 'https://x.test', headers: [] }, parsing: {}, detail_hop: { declared: false }, paging: { strategy: 'single_request' } },
  schedule: { tracked: false, declaredInterval: 0, effectiveInterval: null, consecutiveFailures: 0, consecutiveEmpties: 0, backedOff: false, backoffUntil: null, quarantined: false, kind: 'pivot', stats_30d: {}, next_due: null, overdue: null },
  status: { status: null, trust: { rated: false } },
  data: { item_count: 0, geocoded: 0, notices: 0, record_types: { values: [], shown: 0, total: 0 }, languages: [], field_inventory: { sample_size: 0, fields: { values: [], shown: 0, total: 0 } } },
  notices: { counts: [], latest: [] }, runs: { recent: [], shown: 0, total: 0 },
  credentials: { requiresKey: false, configured: true, envVars: [], missingVars: [] },
  pacing: { host: 'x.test', min_gap_ms: 150 }, provenance: { files_scanned: 0, rows_indexed: 0, rows: [], shown: 0, total: 0 }, meta: { fetched_at: '2026-10-12T00:00:00Z' },
});

function renderDetail(body) {
  mockFetch((url) => {
    if (/\/detail$/.test(path(url))) return body;
    if (/\/summary$/.test(path(url))) return { error: 'llm_unreachable', facts: {} };
    return { data: [], meta: {} };
  });
  render(<MemoryRouter initialEntries={['/console/sources/T_ALSO']}><Routes><Route path="/console/sources/:id" element={<SourceDetailPage />} /></Routes></MemoryRouter>);
}

describe('source page: also listed under', () => {
  it('names each other collector with the publisher label behind it', async () => {
    renderDetail(DETAIL([{ collector: 'hp3b66_socrata_health', label: 'Socrata (b66): health', basis: 'publisher tag: covid19' }]));
    const el = await waitFor(() => screen.getByTestId('also-listed-under'));
    expect(el.textContent).toMatch(/Also listed under:\s*Socrata \(b66\): health \(publisher tag: covid19\)/);
  });
  it('shows nothing for a source with no listings', async () => {
    renderDetail(DETAIL([]));
    await waitFor(() => expect(screen.getAllByText('Covid dashboard').length).toBeGreaterThan(0));
    expect(screen.queryByTestId('also-listed-under')).toBeNull();
  });
});
