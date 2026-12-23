// Admin panel landing: no category open, all fourteen category cards, live
// system numbers, scheduler + follow log digests, floating panels reusing
// the real page components, and formatted server capabilities.
import React from 'react';
import { describe, it, expect, vi, afterEach, beforeEach } from 'vitest';
import { render, cleanup, screen, fireEvent, waitFor, within } from '@testing-library/react';
import { MemoryRouter, Routes, Route } from 'react-router';

vi.mock('../../auth/AuthContext.jsx', () => ({
  useAuth: () => globalThis.__testAuth ?? { isPlatformAdmin: true },
  useAuthOptional: () => globalThis.__testAuth ?? { isPlatformAdmin: true },
}));

import AdminPage, {
  ADMIN_SECTIONS, parsePrometheusMetrics, maintenanceAwaiting, humanField, StructuredValue,
} from '../console/AdminPage.jsx';

const realFetch = globalThis.fetch;
beforeEach(() => { globalThis.__testAuth = { isPlatformAdmin: true, canManageWorkspace: true, role: 'owner' }; });
afterEach(() => { cleanup(); globalThis.fetch = realFetch; delete globalThis.__testAuth; vi.restoreAllMocks(); });

const METRICS = [
  '# HELP japanosint_sources_registered Sources registered.',
  'japanosint_sources_registered 257706',
  'japanosint_sources_scheduled 180000',
  'japanosint_sources_pivots 70000',
  'japanosint_sources_pods 7706',
  'japanosint_collector_runs_1h 1234',
  'japanosint_collector_failures_1h 3',
].join('\n');

function mockServer(extra = () => null) {
  globalThis.fetch = vi.fn(async (input) => {
    const url = String(typeof input === 'string' ? input : input.url);
    const path = new URL(url, 'http://x').pathname + new URL(url, 'http://x').search;
    const extraBody = extra(path);
    if (extraBody) return extraBody;
    const json = (body) => new Response(JSON.stringify(body), { status: 200, headers: { 'content-type': 'application/json' } });
    if (url.endsWith('/api/metrics')) return new Response(METRICS, { status: 200, headers: { 'content-type': 'text/plain' } });
    if (path === '/api/status?summary=1') return json({ summary: { total: 10, online: 7, degraded: 1, offline: 1, pending: 1, schedBackedOff: 2, schedQuarantined: 1 } });
    if (path.startsWith('/api/admin/maintenance?')) return json({ totals: { merged: 5, needs_human: 2, verified: 1, rejected: 0, error: 1 }, pages: { awaiting_apply: { total: 3 }, awaiting_pr: { total: 1 } } });
    if (path === '/api/admin/models') return json({ roles: [{ role: 'main', label: 'Main', active: 'bge.gguf', purpose: 'Analysis', switchable: true }, { role: 'suggest', label: 'Suggest', active: null, purpose: 'Suggestions' }], models: [], switch: null });
    if (path === '/api/admin/thresholds') return json({ data: [{ key: 'story_tau', calibration: 'uncalibrated-for-bge-m3' }], meta: { calibration: 'note' } });
    if (path === '/api/health') return json({ status: 'ok', timestamp: '2026-12-23 12:00:00' });
    if (path.startsWith('/api/follow/recent')) return json({ count: 2, has_more: false, events: [
      { event_id: 'fetch_log:2', run_status: 'ok', collector: 'src-a', record_count: 4, duration_ms: 100, timestamp: '2026-12-23T12:00:00Z' },
      { event_id: 'fetch_log:1', run_status: 'error', collector: 'src-b', record_count: 0, error: 'boom', timestamp: '2026-12-23T11:59:00Z' },
    ] });
    if (path === '/api/admin/ffmpeg/capabilities') return json({ available: true, binary: '/usr/bin/ffmpeg', version: '7.0', protocols: ['rtsp', 'hls'], limits: { max_seconds: 60, gpu: false } });
    if (path === '/api/media/capabilities') return json({ available: true, exif: { enabled: true, tools: ['exiftool'] } });
    if (path === '/api/camera-stills/capabilities') return json({ enabled: true, decoders: ['jpeg', 'png'] });
    if (path === '/api/db/tables') return json({ tables: [] });
    if (path === '/api/db/scheduler') return json({ jobs: [], sources: [] });
    return json({});
  });
}

function mount() {
  return render(
    <MemoryRouter initialEntries={['/console/admin']}>
      <Routes><Route path="/console/admin" element={<AdminPage />} /></Routes>
    </MemoryRouter>,
  );
}

describe('admin dashboard helpers', () => {
  it('parses Prometheus metrics text into numbers', () => {
    expect(parsePrometheusMetrics(METRICS)).toMatchObject({
      japanosint_sources_registered: 257706,
      japanosint_collector_runs_1h: 1234,
      japanosint_collector_failures_1h: 3,
    });
    expect(parsePrometheusMetrics(null)).toEqual({});
  });
  it('sums both awaiting maintenance buckets', () => {
    expect(maintenanceAwaiting({ pages: { awaiting_apply: { total: 3 }, awaiting_pr: { total: 1 } } })).toBe(4);
    expect(maintenanceAwaiting({})).toBeNull();
  });
  it('turns field keys into readable labels and renders structured values', () => {
    expect(humanField('max_seconds')).toBe('Max Seconds');
    expect(humanField('ffmpeg_path')).toBe('FFmpeg Path');
    render(<StructuredValue value={{ available: true, protocols: ['rtsp'], limits: { max_seconds: 60 } }} />);
    expect(screen.getByText('Available')).toBeTruthy();
    expect(screen.getByText('yes')).toBeTruthy();
    expect(screen.getByText('Limits')).toBeTruthy();
    expect(screen.getByText('Max Seconds')).toBeTruthy();
    expect(screen.queryByText(/\{"available"/)).toBeNull();
  });
});

describe('AdminPage landing and floating panels', () => {
  it('opens on the dashboard with all 14 category cards and no category dialog', async () => {
    mockServer();
    mount();
    expect(screen.queryByRole('dialog')).toBeNull();
    for (const s of ADMIN_SECTIONS) {
      expect(screen.getByRole('button', { name: new RegExp(`^${s.label}`) })).toBeTruthy();
    }
    expect(ADMIN_SECTIONS).toHaveLength(14);
    // system overview + scheduler/follow digests
    expect(await screen.findByText('Fleet online')).toBeTruthy();
    expect((await screen.findAllByText('180,000')).length).toBeGreaterThan(0);
    expect(await screen.findByText('1,234')).toBeTruthy();
    expect(await screen.findByText(/3 failed/)).toBeTruthy();
    expect(await screen.findByText(/src-a/)).toBeTruthy();
    expect(await screen.findByText(/boom/)).toBeTruthy();
  });

  it('clicking a category opens its real component in a floating dialog and Escape closes it', async () => {
    mockServer();
    mount();
    fireEvent.click(screen.getByRole('button', { name: /^Server/ }));
    const dialog = await screen.findByRole('dialog', { name: 'Server' });
    expect(within(dialog).getByText('Server status')).toBeTruthy();
    await waitFor(() => expect(within(dialog).getByText(/Server answered ok/)).toBeTruthy());
    // technical capabilities are formatted, not raw JSON
    expect(await within(dialog).findByText('/usr/bin/ffmpeg')).toBeTruthy();
    expect(within(dialog).getByText('Max Seconds')).toBeTruthy();
    expect(within(dialog).queryByText(/\{"available"/)).toBeNull();
    fireEvent.keyDown(window, { key: 'Escape' });
    await waitFor(() => expect(screen.queryByRole('dialog')).toBeNull());
  });

  it('the Scheduler digest opens the existing scheduler tab in the floating panel', async () => {
    mockServer();
    mount();
    fireEvent.click(await screen.findByRole('button', { name: /^Scheduler/ }));
    const dialog = await screen.findByRole('dialog', { name: 'Scheduler' });
    expect(within(dialog).getByText('Scheduled jobs')).toBeTruthy();
  });

  it('the Platform API keys card reuses the keys page in platform scope inside the panel', async () => {
    mockServer((path) => {
      const json = (body) => new Response(JSON.stringify(body), { status: 200, headers: { 'content-type': 'application/json' } });
      if (path === '/api/keys') return json([{ name: 'SHODAN_API_KEY', role: 'required', set: true, hasOverlay: false }]);
      if (path.startsWith('/api/sources/search')) return json({ data: [], page: { limit: 200, offset: 0, count: 0, total: 0, has_more: false } });
      return null;
    });
    mount();
    fireEvent.click(await screen.findByRole('button', { name: /^Platform API keys/ }));
    const dialog = await screen.findByRole('dialog', { name: 'Platform API keys' });
    expect(await within(dialog).findByText('SHODAN_API_KEY')).toBeTruthy();
  });
});
