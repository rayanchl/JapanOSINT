// Country scope for the layer panel (owner decision 2026-12-09).
//
// The server gives every layer `countries` (ISO 3166-1 alpha-2, derived from
// where its geocoded records actually fall — or from declared id prefixes when
// it has none) and `global` (records span many countries / the high seas).
// GET /api/countries/at gives the ACTIVE country under the map centre and its
// `scope` = the country ∪ its land + maritime neighbours ∪ its sovereign.
//
// The panel lists a layer when:
//   - "show all countries" is on, or
//   - the active country is not known yet / could not be obtained (we cannot
//     scope against something we do not have, so nothing is hidden), or
//   - the layer is global, or
//   - its countries intersect the scope, or
//   - the server never described its countries at all (a client-only layer,
//     or an older server): there is no claim to filter on, so it is shown.
// A layer the server DID describe with no countries (basis "none": no located
// record, no declared prefix) is out of every country's scope.
//
// An ENABLED layer that falls out of scope is never dropped silently: it is
// returned in `elsewhere` so the panel can keep it visible ("active
// elsewhere") — nothing drawn on the map goes unexplained.

/** True when the server described this entry's countries (vs. no claim). */
export function hasCountryClaim(entry) {
  return !!entry && (Array.isArray(entry.countries) || typeof entry.global === 'boolean');
}

/**
 * @param {Object} entry  a catalogue entry (buildCatalog)
 * @param {Set<string>|null} scopeSet  active scope; null = unknown
 */
export function layerInScope(entry, scopeSet) {
  if (!entry) return false;
  if (scopeSet == null) return true;
  if (!hasCountryClaim(entry)) return true;
  if (entry.global === true) return true;
  const cs = Array.isArray(entry.countries) ? entry.countries : [];
  return cs.some((c) => scopeSet.has(String(c).toUpperCase()));
}

/**
 * Build the scope set from a GET /api/countries/at answer.
 * Returns null when no answer was obtained (status not 'ready'); an empty Set
 * when the centre is on the high seas (only global layers then).
 */
export function scopeSetFrom(active) {
  if (!active || active.status !== 'ready' || !active.data) return null;
  const s = Array.isArray(active.data.scope) ? active.data.scope : [];
  return new Set(s.map((c) => String(c).toUpperCase()));
}

/**
 * Partition catalogue ids for the panel.
 *
 * @param {Object} catalog  id -> entry
 * @param {Object} layers   id -> { visible, ... } (map state)
 * @param {Set<string>|null} scopeSet
 * @param {{showAll?: boolean}} opts
 * @returns {{ inScope: Set<string>, elsewhere: string[], outOfScope: number }}
 *   inScope   ids to list in their category groups
 *   elsewhere ENABLED ids that are out of scope (listed in their own group)
 *   outOfScope count of non-hidden ids not listed in the groups
 */
export function partitionByScope(catalog, layers, scopeSet, { showAll = false } = {}) {
  const inScope = new Set();
  const elsewhere = [];
  let outOfScope = 0;
  for (const [id, entry] of Object.entries(catalog || {})) {
    if (!entry || entry.hidden) continue;
    if (showAll || layerInScope(entry, scopeSet)) { inScope.add(id); continue; }
    outOfScope += 1;
    if (layers?.[id]?.visible) elsewhere.push(id);
  }
  return { inScope, elsewhere, outOfScope };
}

/** Short header text: "Japan (JP) · 8 neighbours", or the honest unknowns. */
export function activeCountryLabel(active) {
  if (!active || active.status === 'idle') return 'Locating map centre…';
  if (active.status === 'loading' && !active.data) return 'Locating map centre…';
  if (active.status === 'error' && !active.data) return 'Country not obtained — showing every layer';
  const d = active.data || {};
  if (!d.country) return 'High seas — no country within 200 nmi';
  const n = Array.isArray(d.neighbours) ? d.neighbours.length : 0;
  const name = d.name ? `${d.name} (${d.country})` : d.country;
  const how = d.method === 'nearest' ? ' · offshore' : '';
  return `${name}${how} · ${n} neighbour${n === 1 ? '' : 's'}`;
}
