import React from 'react';
import { describe, it, expect, afterEach, beforeEach, vi } from 'vitest';
import { render, screen, cleanup, waitFor } from '@testing-library/react';
import { MemoryRouter } from 'react-router-dom';

const calls = [];
vi.mock('../../../api/client.js', () => ({
  api: {
    get: (url) => {
      calls.push(url);
      if (url === '/api/countries') return Promise.resolve([{ cc: 'JP', name: 'Japan', has_polygon: true }]);
      if (url.startsWith('/api/world/digest')) return Promise.resolve(globalThis.__digest);
      return Promise.reject(new Error('unexpected ' + url));
    },
  },
  errorMessage: (e) => String(e?.message || e),
}));

import AlertDigestPage, { digestUrl } from '../AlertDigestPage.jsx';
import { inferAlertsSegment } from '../AlertsHubPage.jsx';
import { ConflictZoneDetail, CountryRiskDetail, nested } from '../../map/popups/WorldRiskPopups.jsx';

afterEach(cleanup);
beforeEach(() => { calls.length = 0; localStorage.clear(); });

const DIGEST = {
  country: 'JP', country_name: 'Japan', scope: ['JP'], scope_mode: 'country',
  window: { from: '2026-12-08T00:00:00Z', to: '2026-12-09T00:00:00Z', hours: 24, bucket: 'hour' },
  derived_from: 3, basis: 'derived from 3 stored records', method: 'counts of stored rows',
  sections: [
    { id: 'news', label: 'News', count: 3,
      layers: [{ layer: 'news-geotagged', name: 'World News', count: 3, newest_at: '2026-12-08T20:00:00Z', uids: ['u1'] }],
      buckets: [{ start: '2026-12-08T00:00:00Z', count: 1 }, { start: '2026-12-08T01:00:00Z', count: 2 }],
      items: [{ uid: 'bbc-world|x', source_id: 'bbc-world', layer: 'news-geotagged', title: 'Story', link: 'https://example.org/a', published_at: '2026-12-08T20:00:00Z' }] },
  ],
  scanned: 3, scan_truncated: false,
};

const renderAt = (path) => render(<MemoryRouter initialEntries={[path]}><AlertDigestPage /></MemoryRouter>);

describe('AlertDigestPage', () => {
  it('builds the digest URL from country, scope and window', () => {
    expect(digestUrl('JP', 'neighbours', '7d')).toBe('/api/world/digest?country=JP&scope=neighbours&window=7d&per_section=8');
  });

  it('a ?country= link opens the Digest segment', () => {
    expect(inferAlertsSegment(new URLSearchParams('country=JP'))).toBe('digest');
  });

  it('asks for a country instead of picking one', async () => {
    renderAt('/console/alerts?tab=digest');
    expect(screen.getByText('No country chosen')).toBeTruthy();
    await waitFor(() => expect(calls).toContain('/api/countries'));
    expect(calls.some((u) => u.startsWith('/api/world/digest'))).toBe(false);
  });

  it('defaults to the active country the map remembered and states its basis', async () => {
    globalThis.__digest = DIGEST;
    localStorage.setItem('jo.activeCountry', JSON.stringify({ country: 'JP', name: 'Japan', scope: ['JP'] }));
    renderAt('/console/alerts?tab=digest');
    await waitFor(() => expect(screen.getByTestId('digest-basis').textContent).toContain('derived from 3 stored records'));
    expect(calls).toContain('/api/world/digest?country=JP&scope=country&window=24h&per_section=8');
    expect(screen.getByText('Story')).toBeTruthy();
    expect(screen.getByText('bbc-world|x')).toBeTruthy();
  });

  it('an empty window is a count, not a claim that nothing happened', async () => {
    globalThis.__digest = { ...DIGEST, derived_from: 0, basis: 'derived from 0 stored records',
      sections: [{ ...DIGEST.sections[0], count: 0, items: [], layers: [] }] };
    renderAt('/console/alerts?tab=digest&country=JP');
    await waitFor(() => expect(screen.getByText('Nothing stored in this window')).toBeTruthy());
  });
});

describe('world risk popups', () => {
  it('reads nested properties MapLibre serialised to strings', () => {
    expect(nested('{"a":1}')).toEqual({ a: 1 });
    expect(nested({ a: 1 })).toEqual({ a: 1 });
    expect(nested('not json')).toBeNull();
  });

  it('a conflict zone shows its count, sources and stored headlines', () => {
    render(<ConflictZoneDetail properties={{
      event_count: 11, cell_count: 2, first_event_at: '2026-12-08T10:00:00Z', last_event_at: '2026-12-08T11:00:00Z',
      events_by_source: JSON.stringify({ 'gdelt-events': 11, 'ucdp-ged-candidate': 0 }),
      window: { days: 7, to: '2026-12-09T00:00:00Z' },
      headlines: [{ uid: 'n1', title: 'Headline', source_id: 'bbc-world', link: 'https://example.org/n' }],
      headline_count: 1, method: 'grid method',
    }} />);
    expect(screen.getByText('11')).toBeTruthy();
    expect(screen.getByText('gdelt-events 11')).toBeTruthy();
    expect(screen.getByText('Headline')).toBeTruthy();
  });

  it('country risk lists each indicator as published, with no composite', () => {
    render(<CountryRiskDetail properties={{
      country_name: 'Japan', composite_note: 'no composite score',
      indicators: { inform_risk: { label: 'INFORM Risk', value: 2, as_of: 'INFORM Risk Mid 2026', source_id: 'inform-risk-latest', record_uid: 'r1' } },
    }} />);
    expect(screen.getByText('INFORM Risk')).toBeTruthy();
    expect(screen.getByText('INFORM Risk Mid 2026')).toBeTruthy();
    expect(screen.getByText('no composite score')).toBeTruthy();
  });
});
