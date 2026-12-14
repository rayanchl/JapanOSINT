/**
 * Region dossier helpers: the double right-click that opens it, and display
 * formatting.
 *
 * The double right-click detector is ported from OSIRIS
 * src/components/OsirisMap.tsx ('contextmenu' handler) (MIT): two right-clicks
 * within DOUBLE_RIGHT_MS and a few pixels of each other. A single right-click
 * is too easy to make by accident. A touch long-press is already deliberate,
 * so one opens it.
 */

export const DOUBLE_RIGHT_MS = 400;
export const DOUBLE_RIGHT_SLOP_PX = 12;

/** Returns feed({at, x, y, touch}) -> true when this event completes a double right-click. */
export function createDoubleRightDetector({ ms = DOUBLE_RIGHT_MS, slopPx = DOUBLE_RIGHT_SLOP_PX } = {}) {
  let last = null;
  return function feed({ at, x, y, touch = false }) {
    if (touch) { last = null; return true; }
    const isSecond = last !== null && at - last.at < ms && Math.hypot(x - last.x, y - last.y) < slopPx;
    if (isSecond) { last = null; return true; }
    last = { at, x, y };
    return false;
  };
}

export function formatDistance(km) {
  if (!Number.isFinite(km)) return '—';
  if (km < 1) return `${Math.round(km * 1000)} m`;
  if (km < 10) return `${km.toFixed(1)} km`;
  return `${Math.round(km).toLocaleString('en-US')} km`;
}

export function formatCoord(lat, lon) {
  if (!Number.isFinite(lat) || !Number.isFinite(lon)) return '';
  return `${Math.abs(lat).toFixed(4)}°${lat >= 0 ? 'N' : 'S'} ${Math.abs(lon).toFixed(4)}°${lon >= 0 ? 'E' : 'W'}`;
}

export function formatPopulation(n) {
  const v = Number(n);
  if (!Number.isFinite(v) || v <= 0) return null;
  if (v >= 1e9) return `${(v / 1e9).toFixed(2)} B`;
  if (v >= 1e6) return `${(v / 1e6).toFixed(1)} M`;
  if (v >= 1e3) return `${Math.round(v / 1e3)} k`;
  return String(Math.round(v));
}

/** A short secondary line for a dossier row from its kept properties. */
export function rowDetail(props = {}) {
  const bits = [];
  const mag = props.mag ?? props.magnitude;
  if (mag != null && mag !== '') bits.push(`M${Number(mag).toFixed(1)}`);
  const t = props.time ?? props.timestamp ?? props.acq_date;
  if (t != null && t !== '') {
    const ms = typeof t === 'number' ? (t < 1e12 ? t * 1000 : t) : Date.parse(String(t));
    if (Number.isFinite(ms)) bits.push(new Date(ms).toISOString().slice(0, 16).replace('T', ' ') + 'Z');
  }
  for (const k of ['alertlevel', 'alert', 'severity', 'category', 'type', 'operator', 'status', 'city', 'country']) {
    if (props[k] != null && props[k] !== '' && bits.length < 3) bits.push(String(props[k]));
  }
  return bits.join(' · ');
}

/** Facts from countryFacts(), whatever shape the places builder settles on. */
export function countryRows(country) {
  if (!country || typeof country !== 'object') return [];
  const c = country.country && typeof country.country === 'object' ? { ...country, ...country.country } : country;
  const list = (v) => (Array.isArray(v) ? v.filter(Boolean).join(', ') : v);
  const head = c.head_of_state ?? c.headOfState;
  const rows = [
    ['Capital', c.capital],
    ['Population', formatPopulation(c.population)],
    ['Area', Number.isFinite(Number(c.area ?? c.area_km2)) && Number(c.area ?? c.area_km2) > 0 ? `${Math.round(Number(c.area ?? c.area_km2)).toLocaleString('en-US')} km²` : null],
    ['Continent', c.continent ?? c.region],
    ['Languages', list(c.languages)],
    ['Currency', list(c.currencies ?? c.currency)],
    ['Head of state', head ? (typeof head === 'string' ? head : [head.name, head.position ? `(${head.position})` : ''].filter(Boolean).join(' ')) : null],
    ['Head of government', typeof c.head_of_government === 'string' ? c.head_of_government : c.head_of_government?.name],
  ];
  return rows.filter(([, v]) => v != null && v !== '').map(([k, v]) => [k, String(v)]);
}
