import { describe, it, expect } from 'vitest';
import {
  layerInScope, scopeSetFrom, partitionByScope, activeCountryLabel, hasCountryClaim,
} from '../layerCountryScope.js';
import { buildCatalog } from '../layerCatalog.js';

const JP_SCOPE = { status: 'ready', data: { country: 'JP', name: 'Japan', method: 'inside', neighbours: ['CN', 'KP', 'KR', 'MP', 'PH', 'RU', 'TW', 'US'], scope: ['JP', 'CN', 'KP', 'KR', 'MP', 'PH', 'RU', 'TW', 'US'] } };

const catalog = {
  jpcams: { id: 'jpcams', countries: ['JP'], global: false },
  krnews: { id: 'krnews', countries: ['KR'], global: false },
  frcrime: { id: 'frcrime', countries: ['FR'], global: false },
  quakes: { id: 'quakes', countries: ['JP', 'US', 'CL'], global: true },
  nodata: { id: 'nodata', countries: [], global: false, countries_basis: 'none' },
  clientonly: { id: 'clientonly' },
  hiddenfr: { id: 'hiddenfr', countries: ['FR'], global: false, hidden: true },
};

describe('layer country scope', () => {
  it('reads the scope set from /api/countries/at, null while unknown', () => {
    expect(scopeSetFrom(JP_SCOPE).has('KP')).toBe(true);
    expect(scopeSetFrom({ status: 'loading', data: null })).toBe(null);
    expect(scopeSetFrom({ status: 'ready', data: { country: null, scope: [] } }).size).toBe(0);
  });

  it('lists layers that meet the active country or a neighbour, and global ones', () => {
    const s = scopeSetFrom(JP_SCOPE);
    expect(layerInScope(catalog.jpcams, s)).toBe(true);
    expect(layerInScope(catalog.krnews, s)).toBe(true);
    expect(layerInScope(catalog.quakes, s)).toBe(true);
    expect(layerInScope(catalog.frcrime, s)).toBe(false);
    expect(layerInScope(catalog.nodata, s)).toBe(false);
  });

  it('never filters a layer the server made no country claim about', () => {
    expect(hasCountryClaim(catalog.clientonly)).toBe(false);
    expect(layerInScope(catalog.clientonly, scopeSetFrom(JP_SCOPE))).toBe(true);
  });

  it('hides nothing when the active country is unknown', () => {
    expect(layerInScope(catalog.frcrime, null)).toBe(true);
  });

  it('on the high seas only global (and unclaimed) layers remain', () => {
    const s = scopeSetFrom({ status: 'ready', data: { country: null, scope: [] } });
    expect(layerInScope(catalog.quakes, s)).toBe(true);
    expect(layerInScope(catalog.jpcams, s)).toBe(false);
  });

  it('keeps an ENABLED out-of-scope layer as "active elsewhere", never dropped', () => {
    const layers = { frcrime: { visible: true }, nodata: { visible: false } };
    const p = partitionByScope(catalog, layers, scopeSetFrom(JP_SCOPE));
    expect(p.inScope.has('jpcams')).toBe(true);
    expect(p.inScope.has('frcrime')).toBe(false);
    expect(p.elsewhere).toEqual(['frcrime']);
    expect(p.outOfScope).toBe(2);          // frcrime + nodata; hidden entries don't count
  });

  it('"show all countries" lists everything', () => {
    const p = partitionByScope(catalog, {}, scopeSetFrom(JP_SCOPE), { showAll: true });
    expect(p.inScope.has('frcrime')).toBe(true);
    expect(p.inScope.has('hiddenfr')).toBe(false);
    expect(p.elsewhere).toEqual([]);
  });

  it('labels the active country honestly', () => {
    expect(activeCountryLabel(JP_SCOPE)).toBe('Japan (JP) · 8 neighbours');
    expect(activeCountryLabel({ status: 'ready', data: { country: null } })).toMatch(/High seas/);
    expect(activeCountryLabel({ status: 'error', data: null })).toMatch(/not obtained/);
  });

  it('buildCatalog carries the server country keys and leaves them absent when unsent', () => {
    const cat = buildCatalog([
      { id: 'a', name: 'A', category: 'x', countries: ['JP'], global: false, countries_basis: 'records' },
      { id: 'b', name: 'B', category: 'x' },
    ], {});
    expect(cat.a.countries).toEqual(['JP']);
    expect(cat.a.global).toBe(false);
    expect(cat.a.countries_basis).toBe('records');
    expect('countries' in cat.b).toBe(false);
  });
});
