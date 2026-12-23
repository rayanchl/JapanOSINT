// Pure helpers for the server-driven layer catalogue (GET /api/layers, v2).
//
// The server is the source of truth for WHAT a layer is: its id, name,
// category, data_type, modality, kind, member sources and geocoded count.
// The client keeps a presentation table (colour, icon, per-layer paint
// overrides, "hidden because fused into a unified layer") that is merged in
// as decoration, never as the record of truth. `null` from the server means
// "undeclared" and is carried through as null — nothing here guesses a
// modality, a data_type or a category on the server's behalf.

export const MODALITIES = ['point', 'heatmap', 'line', 'polygon', 'raster'];

// Presentation colour for a server-only layer (one the client has no
// hand-written style for). Keyed on category so a group reads as a group.
const CATEGORY_COLORS = {
  crime: '#ef5350', safety: '#ff7043', seismic: '#ff4444', hazard: '#ff8a65',
  environment: '#66bb6a', weather: '#4fc3f7', ocean: '#29b6f6',
  transport: '#66bb6a', health: '#ec407a', economy: '#aed581',
  statistics: '#9575cd', government: '#78909c', defense: '#8d6e63',
  industry: '#ffa726', infrastructure: '#90a4ae', telecom: '#26c6da',
  satellite: '#7e57c2', cameras: '#ce93d8', cyber: '#00bcd4',
  tourism: '#26a69a', culture: '#d4e157', food: '#ffca28',
  agriculture: '#9ccc65', wildlife: '#8bc34a', social: '#42a5f5',
  marketplace: '#ff9800', classifieds: '#ff9800', commercial: '#ffb300',
  geospatial: '#5c6bc0', mapping: '#5c6bc0', intelligence: '#ab47bc',
  // Every category core/layers.def uses has an entry (a missing one draws grey).
  media: '#ffa000', space: '#3949ab', research: '#8e24aa', finance: '#43a047',
  legal: '#6d4c41', police: '#1e88e5', threat: '#e53935', investigation: '#7cb342',
  politics: '#5e35b1', disaster: '#f4511e', aviation: '#039be5', maritime: '#0277bd',
  labour: '#a1887f', commerce: '#fb8c00', registry: '#546e7a', aid: '#d81b60',
  demographics: '#4dd0e1', internet: '#00acc1', regulatory: '#8d6e63',
  construction: '#fdd835', webcam: '#ba68c8', technology: '#26a69a',
  archive: '#bcaaa4', library: '#a1887f', business: '#ffb300',
  // Generated catch-alls (rt-*, unassigned-geocoded): deliberately neutral.
  uncurated: '#b0bec5',
};
const DEFAULT_COLOR = '#9e9e9e';

export function endpointSlug(endpoint) {
  if (!endpoint) return null;
  const seg = String(endpoint).split('?')[0].split('/').filter(Boolean).pop();
  return seg || null;
}

export function normaliseCategory(cat) {
  if (cat == null || cat === '') return 'uncategorised';
  return String(cat).trim().toLowerCase();
}

export function categoryLabel(cat) {
  const s = normaliseCategory(cat);
  return s.charAt(0).toUpperCase() + s.slice(1);
}

// Country scope as the server states it (GET /api/layers `countries`,
// `global`, `countries_basis`). Absent keys stay absent: "no claim" is a
// different fact from "no countries" (layerCountryScope.js reads the gap).
function countryFields(srv) {
  if (!srv) return {};
  const out = {};
  if (Array.isArray(srv.countries)) out.countries = srv.countries.filter((c) => typeof c === 'string');
  if (typeof srv.global === 'boolean') out.global = srv.global;
  if (typeof srv.countries_basis === 'string') out.countries_basis = srv.countries_basis;
  return out;
}

function pickModality(v) {
  return MODALITIES.includes(v) ? v : null;
}

/**
 * Merge the server's layer list with the client's presentation table.
 *
 * @param {Array|null} serverLayers  bare array from GET /api/layers (null =
 *                                   not fetched / failed; catalogue is then
 *                                   client-only and says so via `serverId`)
 * @param {Object} clientDefs        the LAYER_DEFINITIONS presentation table
 * @returns {Object} id -> entry
 *
 * Entry shape:
 *   { id, serverId, name, category, modality, data_type, kind, sources,
 *     records_geocoded, counts_as_of, temporal, color, icon, endpoint, hidden, sensitive,
 *     subtitle, clientOnly, temporalKey, serverOrder }
 *
 * `serverOrder` is the layer's index in the server's response (null for a
 * client-only entry); groupByCategory orders categories by it.
 *
 * Client ids (camelCase) are kept as the map-layer id when a client entry
 * matches a server layer on its endpoint slug, so the existing per-layer
 * paint overrides, icon table and popup renderers keep working. Server-only
 * layers use the server id verbatim.
 */
export function buildCatalog(serverLayers, clientDefs) {
  const server = new Map();
  const order = new Map();
  if (Array.isArray(serverLayers)) {
    serverLayers.forEach((l, i) => {
      if (l && typeof l.id === 'string' && l.id && !server.has(l.id)) { server.set(l.id, l); order.set(l.id, i); }
    });
  }
  const catalog = {};
  const claimed = new Set();

  for (const [id, def] of Object.entries(clientDefs || {})) {
    const slug = endpointSlug(def?.endpoint);
    const srv = slug ? server.get(slug) : null;
    if (srv) claimed.add(srv.id);
    catalog[id] = {
      id,
      serverId: srv ? srv.id : null,
      serverOrder: srv ? order.get(srv.id) : null,
      name: srv?.name || def.name || id,
      category: normaliseCategory(srv ? srv.category : def.category),
      modality: srv ? pickModality(srv.modality) : null,
      data_type: srv && typeof srv.data_type === 'string' ? srv.data_type : null,
      kind: srv ? (srv.kind || null) : 'client',
      sources: srv && Array.isArray(srv.sources) ? srv.sources : [],
      records_geocoded: srv && Number.isFinite(srv.records_geocoded) ? srv.records_geocoded : null,
      // when the server measured that count (its /api/layers listing is cached)
      counts_as_of: srv && typeof srv.counts_as_of === 'string' ? srv.counts_as_of : null,
      ...countryFields(srv),
      temporal: srv?.temporal || (def.temporal ? { field: def.temporalKey || 'year_month' } : null),
      // The temporal WINDOW selector in the panel filters on year_month-style
      // strings and only for layers the client table declared temporal; the
      // server's temporal object names a timestamp field, not a month bucket.
      temporalKey: def.temporal ? (def.temporalKey || 'year_month') : null,
      clientTemporal: !!def.temporal,
      color: def.color || CATEGORY_COLORS[normaliseCategory(srv ? srv.category : def.category)] || DEFAULT_COLOR,
      icon: def.icon || null,
      endpoint: def.endpoint || null,
      hidden: !!def.hidden,
      sensitive: !!def.sensitive,
      subtitle: def.subtitle || null,
      clientOnly: !srv,
    };
  }

  for (const [sid, srv] of server) {
    if (claimed.has(sid)) continue;
    const category = normaliseCategory(srv.category);
    catalog[sid] = {
      id: sid,
      serverId: sid,
      serverOrder: order.get(sid),
      name: srv.name || sid,
      category,
      modality: pickModality(srv.modality),
      data_type: typeof srv.data_type === 'string' ? srv.data_type : null,
      kind: srv.kind || null,
      sources: Array.isArray(srv.sources) ? srv.sources : [],
      records_geocoded: Number.isFinite(srv.records_geocoded) ? srv.records_geocoded : null,
      counts_as_of: typeof srv.counts_as_of === 'string' ? srv.counts_as_of : null,
      ...countryFields(srv),
      temporal: srv.temporal || null,
      temporalKey: null,
      clientTemporal: false,
      color: CATEGORY_COLORS[category] || DEFAULT_COLOR,
      icon: null,
      endpoint: null,
      hidden: false,
      sensitive: false,
      subtitle: null,
      clientOnly: false,
    };
  }
  return catalog;
}

/**
 * Group visible catalogue entries by category, in the SERVER's order: a
 * category is placed where it first appears in the GET /api/layers response
 * (curated layers in core/layers.def table order, then declared, then
 * generated ones — miscapi_list_layers). No category name is listed here.
 * A category only client-only entries carry (or every category, while the
 * server has not answered) follows, in first-seen catalogue order. A hidden
 * entry still places its category; it is just not listed in it.
 * Categories are compared case-insensitively (normaliseCategory).
 * Returns [[category, [ids...]], ...]. Never drops a category.
 */
export function groupByCategory(catalog) {
  const groups = new Map();   // category -> { first, seen, ids }
  let seen = 0;
  for (const [id, entry] of Object.entries(catalog || {})) {
    if (!entry) continue;
    const cat = normaliseCategory(entry.category);
    let g = groups.get(cat);
    if (!g) { g = { first: Infinity, seen: seen++, ids: [] }; groups.set(cat, g); }
    if (Number.isFinite(entry.serverOrder) && entry.serverOrder < g.first) g.first = entry.serverOrder;
    if (!entry.hidden) g.ids.push(id);
  }
  return [...groups.entries()]
    .filter(([, g]) => g.ids.length > 0)
    .sort(([, a], [, b]) => (a.first === b.first ? a.seen - b.seen : a.first - b.first))
    .map(([cat, g]) => [cat, g.ids]);
}

/**
 * Classify a loaded collection for the panel: which of the four states it
 * is in. These are distinct facts and must not collapse into one another —
 * a 404 is "the server has no such layer", an error is "we do not know",
 * empty is "the server answered and holds zero records".
 */
export function classifyLayerData(fc) {
  if (!fc) return { state: 'unloaded' };
  if (fc._notFound || fc._status === 404) return { state: 'not_found', status: 404, message: fc._error || 'HTTP 404' };
  if (fc._error) return { state: 'error', status: fc._status ?? null, message: fc._error };
  const n = Array.isArray(fc.features) ? fc.features.length : 0;
  const meta = fc._meta || {};
  const available = Number.isFinite(meta.records_available) ? meta.records_available : null;
  const truncated = !!meta.truncated;
  if (n === 0) return { state: 'empty', count: 0, available: available ?? 0 };
  return { state: 'loaded', count: n, available: available ?? n, truncated };
}

/** In-band statement of a bounded view: "showing N of M". */
export function truncationNotice(fc) {
  const c = classifyLayerData(fc);
  if (c.state !== 'loaded' || !c.truncated) return null;
  const total = Number.isFinite(c.available) ? c.available.toLocaleString() : 'unknown';
  return `Showing ${c.count.toLocaleString()} of ${total} records`;
}

/**
 * In-band statement of a TIME-WINDOWED view (server `_meta.window`, from a
 * layer's declared default window in core/layers.def, e.g. GDELT's last 24
 * hours): what the window is and how many stored records it leaves out.
 * Null when the layer was served whole. An unknown count is said, not
 * guessed.
 */
export function windowNotice(fc) {
  const w = fc?._meta?.window;
  if (!w || !Number.isFinite(w.seconds) || w.seconds <= 0) return null;
  const s = w.seconds;
  const span = s % 86400 === 0 ? `${s / 86400} day${s === 86400 ? '' : 's'}`
    : s % 3600 === 0 ? `${s / 3600} h` : `${s} s`;
  const outside = Number.isFinite(w.records_outside)
    ? `${w.records_outside.toLocaleString()} older stored record${w.records_outside === 1 ? '' : 's'} not loaded`
    : 'older stored records not counted';
  return `Last ${span} only (by publication time, from ${w.from || 'unknown'}); ${outside}`;
}

/**
 * Per-layer loading progress from the collection's own `_meta` (written by
 * fetchLayerGeojsonPaged while pages are still arriving): "Loading 5,000 of
 * 123,456 records (page 1)". Null once the load is finished or not paged.
 * The total is the server's `records_available`; when it did not publish one
 * the line says so instead of inventing a denominator.
 */
export function loadProgress(fc) {
  const meta = fc?._meta;
  if (!meta?.client_loading) return null;
  const used = Number.isFinite(meta.records_used) ? meta.records_used : (Array.isArray(fc.features) ? fc.features.length : 0);
  const total = Number.isFinite(meta.records_available) ? meta.records_available.toLocaleString() : 'an unreported total';
  const page = Number.isFinite(meta.pages) ? ` (page ${meta.pages})` : '';
  return `Loading ${used.toLocaleString()} of ${total} records${page}`;
}
