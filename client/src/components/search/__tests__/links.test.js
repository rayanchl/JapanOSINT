import { describe, it, expect } from 'vitest';
import {
  parseServiceEntities, buildLinkIndex, linkState, servicesForEntity,
  entitiesForService, entityFacts, parseCoordinates, runEntities,
} from '../links.js';

const snap = {
  entities: [{ type: 'person', value: 'Rayan Chouial' }, { type: 'domain', value: 'example.com' }],
  discovered_entities: [{ type: 'email', value: 'r@example.com', discovered_by: 'DOMAIN_WHOIS' }],
  services: [
    { name: 'PERSON_SEARCH', status: 'running', entities: 'Rayan Chouial' },
    { name: 'DOMAIN_WHOIS', status: 'completed', entities: 'example.com' },
    { name: 'JP_CORPUS_LOOKUP', status: 'empty', entities: 'Rayan Chouial' },
    { name: 'SHORT', status: 'completed', entities: 'a' },
  ],
  results: {
    services: [
      { name: 'DOMAIN_WHOIS', entity: 'example.com', success: true, data: { registrar: 'IANA', contact: 'r@example.com', records: [] } },
      // the same service, a second call for another entity: services[] keeps
      // only the last, results.services keeps both
      { name: 'DOMAIN_WHOIS', entity: 'other.org', success: false, error: 'no_data', data: null },
    ],
  },
};

describe('parseServiceEntities', () => {
  it('splits lists, reads TYPE: prefixes and leaves URLs and IPv6 whole', () => {
    expect(parseServiceEntities('EMAIL:a@b.co, example.com')).toEqual([
      { type: 'email', value: 'a@b.co' }, { type: null, value: 'example.com' },
    ]);
    expect(parseServiceEntities('https://x.jp/a')).toEqual([{ type: null, value: 'https://x.jp/a' }]);
    expect(parseServiceEntities('2001:db8::1')).toEqual([{ type: null, value: '2001:db8::1' }]);
    expect(parseServiceEntities('')).toEqual([]);
  });
});

describe('buildLinkIndex', () => {
  const idx = buildLinkIndex(snap);
  it('links an entity to every service called for it, by display name', () => {
    const svc = servicesForEntity(idx, 'rayan chouial').map((l) => l.service).sort();
    expect(svc).toEqual(['DB SEARCH', 'PERSON_SEARCH']);
  });
  it('keeps every call of a service, not only the last services[] row', () => {
    const keys = entitiesForService(idx, 'DOMAIN_WHOIS').map((l) => l.key).sort();
    expect(keys).toContain('example.com');
    expect(keys).toContain('other.org');
  });
  it('records discovered_by and payload mentions as their own relations', () => {
    const rels = servicesForEntity(idx, 'r@example.com').find((l) => l.service === 'DOMAIN_WHOIS').rels.sort();
    expect(rels).toEqual(['discovered', 'mentioned']);
  });
  it('never links by substring (the entity "a" is not called for by every service)', () => {
    const svc = servicesForEntity(idx, 'example').map((l) => l.service);
    expect(svc).toEqual([]);
  });
});

describe('linkState (hover highlighting)', () => {
  const idx = buildLinkIndex(snap);
  const ent = (v) => ({ kind: 'entity', key: v });
  const svc = (n) => ({ kind: 'service', name: n });
  it('is inert with nothing hovered', () => {
    expect(linkState(null, svc('DOMAIN_WHOIS'), idx)).toBeNull();
  });
  it('hovering an entity lights that entity\'s tags only, never its services', () => {
    expect(idx.byEntity.get('example.com').has('DOMAIN_WHOIS')).toBe(true);
    const h = ent('example.com');
    expect(linkState(h, svc('DOMAIN_WHOIS'))).toBeNull();
    expect(linkState(h, svc('PERSON_SEARCH'))).toBeNull();
    expect(linkState(h, ent('example.com'))).toBe('self');
    expect(linkState(h, ent('rayan chouial'))).toBeNull();
  });
  it('hovering a service lights that one tag only, never the entities it was called for', () => {
    const h = { ...svc('DOMAIN_WHOIS'), id: 'a' };
    expect(linkState(h, ent('example.com'))).toBeNull();
    expect(linkState(h, ent('r@example.com'))).toBeNull();
    expect(linkState(h, { ...svc('DOMAIN_WHOIS'), id: 'a' })).toBe('self');
    expect(linkState(h, { ...svc('DOMAIN_WHOIS'), id: 'b' })).toBeNull();
    expect(linkState(h, { ...svc('PERSON_SEARCH'), id: 'a' })).toBeNull();
  });
});

describe('entity facts and helpers', () => {
  it('reads scalar facts only from successful calls made for that entity', () => {
    const f = entityFacts(snap, 'example.com');
    expect(f).toEqual([
      { service: 'DOMAIN_WHOIS', key: 'registrar', value: 'IANA' },
      { service: 'DOMAIN_WHOIS', key: 'contact', value: 'r@example.com' },
    ]);
    expect(entityFacts(snap, 'other.org')).toEqual([]);
  });
  it('falls back to the first record of a records envelope', () => {
    const s = { results: { services: [{ name: 'X', entity: 'v', success: true, data: { record_count: 1, records: [{ city: 'Osaka', nested: { a: 1 } }] } }] } };
    expect(entityFacts(s, 'v')).toEqual([{ service: 'X', key: 'city', value: 'Osaka' }]);
  });
  it('parses coordinates and rejects out-of-range ones', () => {
    expect(parseCoordinates('35.68, 139.76')).toEqual({ lat: 35.68, lon: 139.76 });
    expect(parseCoordinates('135.68 139.76')).toBeNull();
    expect(parseCoordinates('Tokyo')).toBeNull();
  });
  it('dedupes run entities, query entities first', () => {
    const e = runEntities({ entities: [{ type: 'ip', value: '1.2.3.4' }], discovered_entities: [{ type: 'IP', value: '1.2.3.4' }, { type: 'asn', value: 'AS1' }] });
    expect(e.map((x) => [x.value, x._disc])).toEqual([['1.2.3.4', false], ['AS1', true]]);
  });
});
