import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import {
  buildCatalog, groupByCategory, classifyLayerData, truncationNotice, windowNotice,
} from '../layerCatalog.js';
import { LAYER_DEFINITIONS } from '../layerDefinitions.js';

// Real capture of GET /api/layers (v2) from the running server.
const here = path.dirname(fileURLToPath(import.meta.url));
const FIXTURE = JSON.parse(readFileSync(
  path.resolve(here, '../../../../native/tests/contract/_api_layers_v2.json'), 'utf8',
));

describe('buildCatalog', () => {
  const catalog = buildCatalog(FIXTURE, LAYER_DEFINITIONS);

  it('carries every server layer, and every client-only layer, exactly once', () => {
    const serverIds = new Set(FIXTURE.map((l) => l.id));
    const seen = new Set();
    for (const e of Object.values(catalog)) {
      if (e.serverId) {
        expect(serverIds.has(e.serverId)).toBe(true);
        expect(seen.has(e.serverId)).toBe(false);
        seen.add(e.serverId);
      }
    }
    expect(seen.size).toBe(serverIds.size);
    const clientOnly = Object.values(catalog).filter((e) => e.clientOnly);
    expect(clientOnly.length).toBeGreaterThan(0);
    for (const e of clientOnly) expect(e.serverId).toBeNull();
  });

  it('keeps the server modality verbatim and NEVER guesses a null one', () => {
    for (const srv of FIXTURE) {
      const entry = Object.values(catalog).find((e) => e.serverId === srv.id);
      expect(entry).toBeTruthy();
      expect(entry.modality).toBe(srv.modality ?? null);
      expect(entry.data_type).toBe(srv.data_type ?? null);
      expect(entry.kind).toBe(srv.kind);
    }
    // The fixture has 89 undeclared layers; all must still be null here.
    const nulls = FIXTURE.filter((l) => l.modality == null).length;
    expect(Object.values(catalog).filter((e) => e.serverId && e.modality === null).length).toBe(nulls);
  });

  it('client-only layers have no modality/data_type (undeclared), and keep their /api/data endpoint', () => {
    const e = catalog.nuclearFacilities;
    expect(e.clientOnly).toBe(true);
    expect(e.modality).toBeNull();
    expect(e.data_type).toBeNull();
    expect(e.endpoint).toBe('/api/data/nuclear-facilities');
  });

  it('maps the formerly-404 client ids onto real server layers', () => {
    // earthquake -> earthquakes, weather, population, transport, river,
    // radiation, air-quality, gdelt exist server-side; landprice and crime do not.
    expect(catalog.earthquakes.serverId).toBe('earthquakes');
    expect(catalog.weather.serverId).toBe('weather');
    expect(catalog.population.serverId).toBe('population');
    expect(catalog.population.modality).toBe('polygon');
    expect(catalog.transport.serverId).toBe('transport');
    expect(catalog.river.serverId).toBe('river');
    expect(catalog.radiation.serverId).toBe('radiation');
    expect(catalog.airQuality.serverId).toBe('air-quality');
    expect(catalog.gdeltEvents.serverId).toBe('gdelt');
    expect(catalog.landPrice).toBeUndefined();
    expect(catalog.crime).toBeUndefined();
    expect(catalog['police-crime-points'].modality).toBe('point');
    expect(catalog['police-crime-heatmap'].modality).toBe('heatmap');
  });

  it('uses the server category, lowercased, for matched layers', () => {
    expect(catalog.cameras.category).toBe('cameras'); // client said Cyber
    expect(catalog['satellite-imagery'] || catalog.satelliteImagery).toBeTruthy();
    expect(catalog.satelliteImagery.modality).toBe('raster');
  });

  it('with no server list, everything is client-only and nothing is invented', () => {
    const c = buildCatalog(null, LAYER_DEFINITIONS);
    for (const e of Object.values(c)) {
      expect(e.clientOnly).toBe(true);
      expect(e.modality).toBeNull();
    }
  });
});

describe('groupByCategory', () => {
  it('never drops a category the client has not heard of', () => {
    const c = buildCatalog([
      { id: 'a', name: 'A', category: 'crime', modality: 'point' },
      { id: 'b', name: 'B', category: 'xenobiology', modality: null },
      { id: 'c', name: 'C', category: 'Xenobiology', modality: null },
      { id: 'd', name: 'D', category: null, modality: null },
    ], {});
    const groups = groupByCategory(c);
    const cats = groups.map(([cat]) => cat);
    expect(cats).toContain('xenobiology');
    expect(cats).toContain('uncategorised');
    expect(groups.find(([cat]) => cat === 'xenobiology')[1]).toEqual(['b', 'c']);
    expect(cats.indexOf('crime')).toBeLessThan(cats.indexOf('xenobiology'));
  });

  it('orders categories by first appearance in the server response, not by a client list', () => {
    // Deliberately not alphabetical and not the old hardcoded order
    // (crime, safety, seismic, …): the server's order is the only order.
    const server = [
      { id: 'z1', name: 'Z1', category: 'weather', modality: 'point' },
      { id: 'c1', name: 'C1', category: 'Crime', modality: 'point' },
      { id: 'z2', name: 'Z2', category: 'Weather', modality: 'point' },
      { id: 'n1', name: 'N1', category: 'never-heard-of', modality: null },
      { id: 's1', name: 'S1', category: 'seismic', modality: 'point' },
    ];
    const groups = groupByCategory(buildCatalog(server, {}));
    expect(groups.map(([cat]) => cat)).toEqual(['weather', 'crime', 'never-heard-of', 'seismic']);
    expect(groups[0][1]).toEqual(['z1', 'z2']);   // case-insensitive: one group
  });

  it('a client definition does not move its server category; client-only categories come last', () => {
    const server = [
      { id: 'b', name: 'B', category: 'beta', modality: 'point' },
      { id: 'a', name: 'A', category: 'alpha', modality: 'point' },
    ];
    // The client table lists `a` first and has a layer the server never sent.
    const defs = {
      localOnly: { name: 'Local', category: 'client-thing' },
      clientA: { name: 'A', endpoint: '/api/data/a', category: 'ignored' },
      hiddenB: { name: 'B', endpoint: '/api/data/b', hidden: true },
      other: { name: 'Other', category: 'alpha' },
    };
    const groups = groupByCategory(buildCatalog(server, defs));
    // beta has only a hidden entry, so it is not listed; alpha keeps the
    // server's position ahead of the client-only category.
    expect(groups.map(([cat]) => cat)).toEqual(['alpha', 'client-thing']);
    expect(groups[0][1]).toEqual(['clientA', 'other']);
  });

  it('with no server answer the order is the catalogue\'s own first-seen order', () => {
    const groups = groupByCategory(buildCatalog(null, { x: { category: 'zeta' }, y: { category: 'alpha' }, z: { category: 'Zeta' } }));
    expect(groups).toEqual([['zeta', ['x', 'z']], ['alpha', ['y']]]);
  });

  it('every server category in the real capture is grouped', () => {
    const c = buildCatalog(FIXTURE, LAYER_DEFINITIONS);
    const grouped = new Set(groupByCategory(c).flatMap(([, ids]) => ids));
    for (const [id, e] of Object.entries(c)) {
      if (!e.hidden) expect(grouped.has(id)).toBe(true);
    }
    const serverCats = new Set(FIXTURE.map((l) => String(l.category).toLowerCase()));
    const groupCats = new Set(groupByCategory(c).map(([cat]) => cat));
    for (const cat of serverCats) expect(groupCats.has(cat)).toBe(true);
  });

  it('hides fused upstream layers', () => {
    const c = buildCatalog(FIXTURE, LAYER_DEFINITIONS);
    const grouped = new Set(groupByCategory(c).flatMap(([, ids]) => ids));
    expect(grouped.has('unifiedSubways')).toBe(false);
  });
});

describe('classifyLayerData: 404 vs error vs empty', () => {
  it('distinguishes the three', () => {
    expect(classifyLayerData({ type: 'FeatureCollection', features: [], _error: 'HTTP 404', _status: 404, _notFound: true }).state).toBe('not_found');
    expect(classifyLayerData({ type: 'FeatureCollection', features: [], _error: 'HTTP 500', _status: 500 }).state).toBe('error');
    expect(classifyLayerData({ type: 'FeatureCollection', features: [], _error: 'network' }).state).toBe('error');
    expect(classifyLayerData({ type: 'FeatureCollection', features: [] }).state).toBe('empty');
    expect(classifyLayerData(undefined).state).toBe('unloaded');
  });

  it('the real empty capture classifies as empty, not error, not truncated', () => {
    const fc = JSON.parse(readFileSync(
      path.resolve(here, '../../../../native/tests/contract/_api_layers_v2_geojson.json'), 'utf8',
    ));
    const c = classifyLayerData(fc);
    expect(c.state).toBe('empty');
    expect(c.available).toBe(0);
    expect(truncationNotice(fc)).toBeNull();
  });
});

describe('truncationNotice', () => {
  it('states N of M when the server marked the collection truncated', () => {
    const fc = {
      type: 'FeatureCollection',
      features: [{ type: 'Feature', geometry: null, properties: {} }, { type: 'Feature', geometry: null, properties: {} }],
      _meta: { truncated: true, records_available: 1234, records_used: 2 },
    };
    expect(truncationNotice(fc)).toBe('Showing 2 of 1,234 records');
  });
  it('is silent when complete', () => {
    const fc = { type: 'FeatureCollection', features: [{}], _meta: { truncated: false, records_available: 1 } };
    expect(truncationNotice(fc)).toBeNull();
  });
});

describe('windowNotice', () => {
  it('states a declared time window and what it leaves out', () => {
    const fc = { type: 'FeatureCollection', features: [{}], _meta: { window: { seconds: 86400, from: '2026-12-10T00:00:00Z', records_outside: 640, declared: true } } };
    expect(windowNotice(fc)).toBe('Last 1 day only (by publication time, from 2026-12-10T00:00:00Z); 640 older stored records not loaded');
  });
  it('says when the count outside is unknown, never guesses', () => {
    const fc = { type: 'FeatureCollection', features: [], _meta: { window: { seconds: 7200, from: 'x', records_outside: null } } };
    expect(windowNotice(fc)).toBe('Last 2 h only (by publication time, from x); older stored records not counted');
  });
  it('is silent for a whole layer', () => {
    expect(windowNotice({ type: 'FeatureCollection', features: [{}], _meta: {} })).toBeNull();
  });
});
