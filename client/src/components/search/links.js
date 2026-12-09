/**
 * Entity <-> service links for one run snapshot (OSINTsaas EntityTag /
 * service-card hover: "Services called for", "Service called for",
 * "Entity discovered", "Encountered again by").
 *
 * Every link is read off fields the engine actually sends:
 *   - `called`:     progress.c services[].entities (the entity a service was
 *                   dispatched on) and results.services[].entity (one row
 *                   per call, so a service run for several entities keeps
 *                   them all, where services[] keeps only the last);
 *   - `discovered`: discovered_entities[].discovered_by;
 *   - `mentioned`:  the entity's value appears in that call's payload.
 * Nothing is inferred beyond that. Matching is case-insensitive and exact on
 * the value (the old `includes()` test made the entity "a" a link of every
 * service).
 */
import { serviceDisplayName } from './pipeline.js';

export function entityKey(value) {
  return String(value ?? '').trim().toLowerCase();
}

// "TYPE:value" prefix — only a short word, so URLs ("https://…"), IPv6
// ("2001:db8::1") and times ("10:30") are left whole.
const TYPE_PREFIX = /^([A-Za-z][A-Za-z_]{1,24}):(?!\/\/)(.+)$/;

/** services[].entities -> [{ type|null, value }]. */
export function parseServiceEntities(raw) {
  const s = String(raw ?? '').trim();
  if (!s) return [];
  return s.split(/,\s+/).map((part) => {
    const p = part.trim();
    const m = TYPE_PREFIX.exec(p);
    return m ? { type: m[1].toLowerCase(), value: m[2].trim() } : { type: null, value: p };
  }).filter((e) => e.value);
}

function payloadText(data) {
  if (data == null) return '';
  if (typeof data === 'string') return data;
  try { return JSON.stringify(data); } catch { return String(data); }
}

function add(map, a, b, rel) {
  let inner = map.get(a);
  if (!inner) { inner = new Map(); map.set(a, inner); }
  let rels = inner.get(b);
  if (!rels) { rels = new Set(); inner.set(b, rels); }
  rels.add(rel);
}

/** Every entity the run knows, deduped by type+value, query entities first. */
export function runEntities(snap) {
  const out = [];
  const seen = new Set();
  const push = (e, disc) => {
    if (!e || e.value == null || e.value === '') return;
    const k = `${String(e.type || '').toLowerCase()}|${entityKey(e.value)}`;
    if (seen.has(k)) return;
    seen.add(k);
    out.push({ ...e, _disc: disc });
  };
  for (const e of snap?.entities || []) push(e, false);
  for (const e of snap?.discovered_entities || []) push(e, true);
  for (const e of snap?.all_entities || []) push(e, false);
  return out;
}

/**
 * { byEntity: Map<entityKey, Map<service, Set<rel>>>,
 *   byService: Map<service, Map<entityKey, Set<rel>>> }
 * with rel in called | discovered | mentioned. Service names are display
 * names (JP_CORPUS_LOOKUP -> DB SEARCH), as everywhere on screen.
 */
export function buildLinkIndex(snap) {
  const byEntity = new Map();
  const byService = new Map();
  const link = (svc, value, rel) => {
    const k = entityKey(value);
    if (!k || !svc) return;
    add(byEntity, k, svc, rel);
    add(byService, svc, k, rel);
  };
  for (const s of snap?.services || []) {
    const name = serviceDisplayName(s.name);
    if (!byService.has(name)) byService.set(name, new Map());
    for (const e of parseServiceEntities(s.entities)) link(name, e.value, 'called');
  }
  const calls = snap?.results?.services || [];
  for (const r of calls) {
    const name = serviceDisplayName(r.name);
    if (!byService.has(name)) byService.set(name, new Map());
    if (r.entity) link(name, r.entity, 'called');
  }
  for (const d of snap?.discovered_entities || []) {
    if (d.discovered_by) link(serviceDisplayName(d.discovered_by), d.value, 'discovered');
  }
  // "Encountered again": the value shows up in another call's payload.
  // Values under 3 characters would match almost any payload, so they are
  // never claimed as a mention.
  const ents = runEntities(snap).map((e) => entityKey(e.value)).filter((k) => k.length >= 3);
  if (ents.length) {
    for (const r of calls) {
      const text = payloadText(r.data).toLowerCase();
      if (!text) continue;
      const name = serviceDisplayName(r.name);
      for (const k of ents) if (text.includes(k)) link(name, k, 'mentioned');
    }
  }
  return { byEntity, byService };
}

/** Services linked to an entity value, with how. [{ service, rels:[...] }] */
export function servicesForEntity(index, value) {
  const m = index?.byEntity.get(entityKey(value));
  if (!m) return [];
  return [...m.entries()].map(([service, rels]) => ({ service, rels: [...rels] }));
}

/** Entity keys linked to a service, with how. [{ key, rels:[...] }] */
export function entitiesForService(index, service) {
  const m = index?.byService.get(service);
  if (!m) return [];
  return [...m.entries()].map(([key, rels]) => ({ key, rels: [...rels] }));
}

/**
 * How `item` should render while `hover` is active.
 *   hover/item: { kind: 'entity', key } | { kind: 'service', name }
 * -> null (nothing hovered) | 'self' | 'linked' | 'dim'
 * Entities never light up other entities and services never light up other
 * services: the link shown is the entity <-> service one.
 */
export function linkState(hover, item, index) {
  if (!hover || !item) return null;
  if (hover.kind === item.kind) {
    const same = hover.kind === 'entity' ? hover.key === item.key : hover.name === item.name;
    return same ? 'self' : 'dim';
  }
  if (hover.kind === 'entity') return index?.byEntity.get(hover.key)?.has(item.name) ? 'linked' : 'dim';
  return index?.byService.get(hover.name)?.has(item.key) ? 'linked' : 'dim';
}

/** The relations behind a 'linked' state, for the tooltip/label. */
export function linkRelations(hover, item, index) {
  if (!hover || !item || hover.kind === item.kind) return [];
  const [svc, key] = hover.kind === 'entity' ? [item.name, hover.key] : [hover.name, item.key];
  return [...(index?.byService.get(svc)?.get(key) || [])];
}

export const REL_LABEL = { called: 'called for', discovered: 'discovered', mentioned: 'seen in payload' };

const isScalar = (v) => v !== null && v !== undefined && v !== '' && (typeof v === 'string' || typeof v === 'number' || typeof v === 'boolean');

/**
 * A few facts about an entity, read verbatim off the successful calls made
 * FOR it (OSINTsaas EntityTag "entityInfo", without its per-service field
 * guessing): top-level scalar fields of the payload, or of its first record
 * when the payload is the usual { records: [...] } envelope. Each fact names
 * the service it came from. [{ service, key, value }]
 */
export function entityFacts(snap, value, limit = 6) {
  const k = entityKey(value);
  const out = [];
  if (!k) return out;
  for (const r of snap?.results?.services || []) {
    if (out.length >= limit) break;
    if (!r?.success || entityKey(r.entity) !== k) continue;
    let d = r.data;
    if (typeof d === 'string') { try { d = JSON.parse(d); } catch { continue; } }
    if (!d || typeof d !== 'object' || Array.isArray(d)) continue;
    let src = Object.entries(d).filter(([key, v]) => key !== 'record_count' && isScalar(v));
    if (!src.length && Array.isArray(d.records) && d.records[0] && typeof d.records[0] === 'object') {
      src = Object.entries(d.records[0]).filter(([, v]) => isScalar(v));
    }
    const service = serviceDisplayName(r.name);
    for (const [key, v] of src) {
      if (out.length >= limit) break;
      out.push({ service, key, value: String(v) });
    }
  }
  return out;
}

/** "lat,lon" / "lat lon" -> { lat, lon } when both are in range, else null. */
export function parseCoordinates(value) {
  const m = /^\s*(-?\d+(?:\.\d+)?)\s*[,\s]\s*(-?\d+(?:\.\d+)?)\s*$/.exec(String(value ?? ''));
  if (!m) return null;
  const lat = parseFloat(m[1]); const lon = parseFloat(m[2]);
  if (Math.abs(lat) > 90 || Math.abs(lon) > 180) return null;
  return { lat, lon };
}
