// Entity fusion in the popup: a feature the server merged from several
// sources (native/core/entity_fusion.h) says "Reported by N sources", lists
// each source with its own values, shows disagreements side by side and where
// the point came from; an ordinary record shows none of it and keeps its own
// `sources` field in the property table.
import React from 'react';
import { describe, it, expect, afterEach, vi } from 'vitest';
import { render, screen, fireEvent, cleanup, within } from '@testing-library/react';
import FusedSources, { isFused, membersBySource } from '../popups/FusedSources.jsx';
import MapPopup from '../MapPopup.jsx';

afterEach(() => { cleanup(); vi.restoreAllMocks(); });

const member = (uid, source_id, fetched_at, props, lon = 141.69, lat = 42.7) => ({
  uid, source_id, record_type: 'flight-adsb', fetched_at, published_at: null,
  geometry: { type: 'Point', coordinates: [lon, lat] },
  properties: { uid, source_id, fetched_at, ...props },
});

const FUSED = {
  uid: 'unified-flights|ADSB_LIVE_8744f6',
  source_id: 'unified-flights',
  icao24: '8744f6', callsign: 'ANA65', altitude_ft: 300,
  sources: ['flight-adsb', 'unified-flights'],
  fused_count: 3,
  fusion_basis: 'id',
  fusion_keys: ['icao24=8744f6'],
  position_from: { uid: 'unified-flights|ADSB_LIVE_8744f6', source_id: 'unified-flights', at: '2026-12-08T06:26:02Z', rule: 'freshest-fix' },
  conflicts: {
    altitude_ft: [
      { source_id: 'flight-adsb', uid: 'flight-adsb|ADSB_LIVE_8744f6', value: 200 },
      { source_id: 'unified-flights', uid: 'unified-flights|ADSB_LIVE_8744f6', value: 300 },
    ],
  },
  members: [
    member('flight-adsb|ADSB_LIVE_8744f6', 'flight-adsb', '2026-12-08T06:25:23Z', { icao24: '8744f6', callsign: 'ANA65', altitude_ft: 200, squawk: '7255' }),
    member('flight-adsb|old', 'flight-adsb', '2026-12-08T06:20:00Z', { icao24: '8744f6', callsign: 'ANA65', altitude_ft: 100 }),
    member('unified-flights|ADSB_LIVE_8744f6', 'unified-flights', '2026-12-08T06:26:33Z', { icao24: '8744f6', callsign: 'ANA65', altitude_ft: 300, link: 'https://globe.adsbexchange.com/?icao=8744f6' }),
  ],
};

describe('FusedSources helpers', () => {
  it('detects a merged feature only when it carries members', () => {
    expect(isFused(FUSED)).toBe(true);
    expect(isFused({ fused_count: 2 })).toBe(false);
    expect(isFused({ sources: ['a', 'b'] })).toBe(false);
    expect(isFused(null)).toBe(false);
  });
  it('groups members by source, newest first', () => {
    const g = membersBySource(FUSED);
    expect([...g.keys()]).toEqual(['flight-adsb', 'unified-flights']);
    expect(g.get('flight-adsb').map((m) => m.uid)).toEqual(['flight-adsb|ADSB_LIVE_8744f6', 'flight-adsb|old']);
  });
});

describe('<FusedSources>', () => {
  it('renders nothing for an ordinary record', () => {
    const { container } = render(<FusedSources properties={{ icao24: 'x', sources: ['osm'] }} />);
    expect(container.innerHTML).toBe('');
  });

  it('says how many sources, how matched, where the point came from', () => {
    render(<FusedSources properties={FUSED} />);
    expect(screen.getByText('Reported by 2 sources')).toBeTruthy();
    expect(screen.getByText('shared identifier')).toBeTruthy();
    const sum = screen.getByTestId('fused-summary').textContent;
    expect(sum).toContain('3 stored records shown as one');
    expect(sum).toContain('Position from unified-flights (freshest-fix, 2026-12-08T06:26:02Z)');
    expect(screen.getByText('icao24=8744f6')).toBeTruthy();
  });

  it('lists each source with its own values', () => {
    render(<FusedSources properties={FUSED} />);
    const blocks = screen.getAllByTestId('fused-source');
    expect(blocks).toHaveLength(2);
    const adsb = within(blocks[0]);
    expect(adsb.getByText('flight-adsb')).toBeTruthy();
    expect(adsb.getByText('2 records', { exact: false })).toBeTruthy();
    expect(adsb.getByText('7255')).toBeTruthy();          // squawk: only this source said it
    expect(adsb.getByText('200')).toBeTruthy();           // its latest altitude
    const uni = within(blocks[1]);
    expect(uni.getByText('https://globe.adsbexchange.com/?icao=8744f6')).toBeTruthy();
  });

  it('shows disagreements side by side', () => {
    render(<FusedSources properties={FUSED} />);
    const c = within(screen.getByTestId('fused-conflicts'));
    expect(c.getByText('Sources disagree on 1 value')).toBeTruthy();
    expect(c.getByText('flight-adsb: 200')).toBeTruthy();
    expect(c.getByText('unified-flights: 300')).toBeTruthy();
  });

  it('reveals the earlier records of a source on demand', () => {
    render(<FusedSources properties={FUSED} />);
    expect(screen.queryByText(/flight-adsb\|old/)).toBeNull();
    fireEvent.click(screen.getAllByRole('button', { name: /earlier record/ })[0]);
    expect(screen.getByText(/flight-adsb\|old/)).toBeTruthy();
  });
});

describe('MapPopup with a fused feature', () => {
  it('adds the sources section and keeps fusion keys out of the property table', () => {
    render(
      <MapPopup
        feature={{ type: 'Feature', geometry: { type: 'Point', coordinates: [141.7, 42.75] }, properties: FUSED }}
        layerType="unified-flights"
        onClose={() => {}}
        position={{ x: 0, y: 0 }}
      />,
    );
    expect(screen.getByText('Reported by 2 sources')).toBeTruthy();
    expect(screen.queryByText('Fused Count')).toBeNull();
    expect(screen.queryByText('Members')).toBeNull();
  });

  it('leaves an ordinary record’s own `sources` field in the table', () => {
    render(
      <MapPopup
        feature={{ type: 'Feature', geometry: { type: 'Point', coordinates: [139.65, 35.44] }, properties: { name: 'Yamashita', sources: ['osm_overpass_port'] } }}
        layerType="unified-ais-ships"
        onClose={() => {}}
        position={{ x: 0, y: 0 }}
      />,
    );
    expect(screen.queryByText(/Reported by/)).toBeNull();
    expect(screen.getByText('Sources')).toBeTruthy();
  });
});
