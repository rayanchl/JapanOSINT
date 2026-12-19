// Server contract changes of 2026-12-13 (native/core): the pagination probe
// needs an explicit scope and can be cancelled; /api/follow/recent seeds the
// follow panel at run granularity; a gated source run is "needs credential",
// never "0 ingested"; /api/layers counts carry counts_as_of (shown in UTC).
import React from 'react';
import { describe, it, expect, vi, afterEach, beforeEach } from 'vitest';
import { render, cleanup, screen, waitFor, fireEvent, within } from '@testing-library/react';

vi.mock('../../auth/AuthContext.jsx', () => ({
  useAuth: () => globalThis.__testAuth ?? {},
  useAuthOptional: () => globalThis.__testAuth ?? null,
}));

import { PaginationTab, paginationProbeUrl } from '../console/AdminPage.jsx';
import RunControl, { runSource, gatedRunMessage } from '../sources/RunControl.jsx';
import FollowPanel from '../panels/FollowPanel.jsx';
import { historyRow } from '../../hooks/useCollectorFollowStream.js';
import { buildCatalog } from '../../hooks/layerCatalog.js';
import { countsAsOf } from '../map/LayerPanel.jsx';

const realFetch = globalThis.fetch;
beforeEach(() => { globalThis.__testAuth = { isPlatformAdmin: true, canManageWorkspace: true }; });
afterEach(() => { cleanup(); globalThis.fetch = realFetch; delete globalThis.__testAuth; vi.restoreAllMocks(); });

function mockFetch(route) {
  const calls = [];
  globalThis.fetch = vi.fn(async (input, init = {}) => {
    const url = String(typeof input === 'string' ? input : input.url);
    const method = init.method || 'GET';
    calls.push({ url, method });
    const r = route(url, method);
    const status = r && r.__status ? r.__status : 200;
    return new Response(JSON.stringify(r ?? {}), { status, headers: { 'content-type': 'application/json' } });
  });
  return calls;
}
const rel = (url) => { const u = new URL(url, 'http://x'); return u.pathname + u.search; };

describe('pagination probe scope and cancel', () => {
  it('a blank limit asks for the whole survey by name; a limit is sent as given', () => {
    expect(paginationProbeUrl('')).toBe('/api/admin/pagination/probe?all=1');
    expect(paginationProbeUrl('0')).toBe('/api/admin/pagination/probe?all=1');
    expect(paginationProbeUrl('200')).toBe('/api/admin/pagination/probe?limit=200');
  });

  it('starting with no limit confirms "every candidate" first, then posts ?all=1', async () => {
    const calls = mockFetch((url, method) => {
      if (method === 'POST') return { __status: 202, job_id: 'abcdef1234', candidates: 4000 };
      return { data: [], candidates_now: 4000 };
    });
    render(<PaginationTab />);
    fireEvent.click(await screen.findByText('Start probe'));
    expect(calls.some((c) => c.method === 'POST')).toBe(false);
    expect(await screen.findByText(/probes EVERY candidate \(4000 now\)/)).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Probe all' }));
    await waitFor(() => expect(calls.some((c) => c.method === 'POST')).toBe(true));
    expect(rel(calls.find((c) => c.method === 'POST').url)).toBe('/api/admin/pagination/probe?all=1');
  });

  it('a running job has Cancel, which DELETEs the job', async () => {
    const calls = mockFetch((url, method) => {
      if (method === 'DELETE') return { __status: 202, job_id: 'job1', state: 'cancelling' };
      return { data: [{ job_id: 'job1', state: 'running', candidates: 10, probed: 2 }] };
    });
    render(<PaginationTab />);
    fireEvent.click(await screen.findByRole('button', { name: 'Cancel' }));
    await waitFor(() => expect(calls.some((c) => c.method === 'DELETE')).toBe(true));
    expect(rel(calls.find((c) => c.method === 'DELETE').url)).toBe('/api/admin/pagination/jobs/job1');
  });

  it('a 409 on cancel says the job is no longer running', async () => {
    mockFetch((url, method) => {
      if (method === 'DELETE') return { __status: 409, job_id: 'job1', state: 'done', error: 'job_not_running' };
      return { data: [{ job_id: 'job1', state: 'running', candidates: 10, probed: 2 }] };
    });
    render(<PaginationTab />);
    fireEvent.click(await screen.findByRole('button', { name: 'Cancel' }));
    expect(await screen.findByText(/Not cancelled \(409\)/)).toBeTruthy();
  });

  it('a finished job offers no Cancel', async () => {
    mockFetch(() => ({ data: [{ job_id: 'job2', state: 'cancelled', candidates: 10, probed: 4 }] }));
    render(<PaginationTab />);
    expect(await screen.findByText('cancelled')).toBeTruthy();
    expect(screen.queryByRole('button', { name: 'Cancel' })).toBeNull();
  });
});

describe('gated source run', () => {
  const gated = { ran: false, source_id: 'f1', state: 'gated', outcome: 'not_obtained', needs_credential: ['FOO_API_KEY'], detail: 'a required credential is not configured' };

  it('names the credential', () => {
    expect(gatedRunMessage(gated)).toBe('needs credential: FOO_API_KEY');
    expect(gatedRunMessage({ ingested: 0 })).toBeNull();
  });

  it('runSource reports it as gated, not as rows', async () => {
    mockFetch(() => gated);
    const r = await runSource('f1', { kind: 'scheduled' });
    expect(r.gated).toBe(true);
    expect(r.ok).toBe(false);
    expect(r.message).toBe('needs credential: FOO_API_KEY');
    expect(r.message).not.toMatch(/new rows|ingested/);
  });

  it('RunControl shows the credential under the button', async () => {
    mockFetch(() => ({ ...gated, ran: true }));
    render(<RunControl source={{ id: 'f1', kind: 'scheduled' }} />);
    fireEvent.click(screen.getByRole('button', { name: 'Run f1 now' }));
    expect((await screen.findByTestId('run-note')).textContent).toBe('needs credential: FOO_API_KEY');
  });
});

describe('follow panel history seed', () => {
  const ev = (id, over = {}) => ({
    event_id: `fetch_log:${id}`, phase: 'response', run_status: 'ok', method: null, url: null, status: null,
    collector: `src-${id}`, record_count: 7, duration_ms: 1200, timestamp: '2026-12-13T01:02:03Z', ...over,
  });

  it('maps an event to a run row with only what the server sent', () => {
    const r = historyRow(ev(5));
    expect(r.key).toBe('history:fetch_log:5');
    expect(r.method).toBeNull();
    expect(r.url).toBeNull();
    expect(r.status).toBeNull();
    expect(r.collector_key).toBe('src-5');
    expect(r.record_count).toBe(7);
    expect(r.latency_ms).toBe(1200);
    expect(r.granularity).toBe('run');
  });

  it('seeds from /api/follow/recent and pages back with next_before', async () => {
    const calls = mockFetch((url) => {
      if (url.includes('before=')) return { count: 1, events: [ev(1)], granularity: 'run', has_more: false };
      return { count: 2, events: [ev(3), ev(2, { run_status: 'error', phase: 'error', error: 'HTTP 503' })], granularity: 'run', has_more: true, next_before: 'fetch_log:2' };
    });
    render(<FollowPanel embedded />);
    expect((await screen.findAllByTitle('src-3')).length).toBeGreaterThan(0);
    const strip = await screen.findByTestId('follow-history');
    expect(strip.textContent).toMatch(/2 runs from history \(run granularity/);
    // a finished run is not "in flight"
    expect(screen.queryByText('…')).toBeNull();
    fireEvent.click(within(strip).getByText('older runs'));
    expect((await screen.findAllByTitle('src-1')).length).toBeGreaterThan(0);
    expect(calls.map((c) => rel(c.url))).toContain('/api/follow/recent?before=fetch_log%3A2');
    await waitFor(() => expect(screen.getByTestId('follow-history').textContent).toMatch(/3 runs from history/));
    expect(within(screen.getByTestId('follow-history')).queryByText('older runs')).toBeNull();
  });

  it('a refused history read is said, not shown as no traffic', async () => {
    mockFetch(() => ({ __status: 403, error: 'forbidden' }));
    render(<FollowPanel embedded />);
    expect((await screen.findByTestId('follow-history-error')).textContent).toMatch(/HTTP 403: platform operators only/);
  });
});

describe('layer counts_as_of', () => {
  it('the catalog carries the server stamp', () => {
    const cat = buildCatalog([{ id: 'lx', name: 'X', records_geocoded: 5, counts_as_of: '2026-12-13T04:05:06Z' }], {});
    expect(cat.lx.counts_as_of).toBe('2026-12-13T04:05:06Z');
    expect(buildCatalog([{ id: 'ly', name: 'Y' }], {}).ly.counts_as_of).toBeNull();
  });

  it('is shown in UTC, labelled', () => {
    expect(countsAsOf('2026-12-13T04:05:06Z')).toBe('2026-12-13 04:05:06 UTC');
    expect(countsAsOf(null)).toBe('');
  });
});
