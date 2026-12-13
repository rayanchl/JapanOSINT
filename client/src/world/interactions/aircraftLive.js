/**
 * Following one aircraft live.
 *
 * The aircraft layers are snapshots refreshed every so often, which is fine
 * for a map of thousands of aircraft and no good for following one. The card
 * asks /api/world/aviation/live for the selected aircraft's latest fix every
 * ten seconds and moves it between fixes from its ground speed, track and
 * climb rate, so it glides instead of jumping; when a new fix lands, the
 * marker eases from where it was drawn to where the fix puts it.
 *
 * Ported from OSIRIS src/lib/aircraft-live.ts (MIT). fixFromFeature (our two
 * layer shapes), the glider and the route-line helpers are JapanOSINT additions.
 */

const EARTH_RADIUS_M = 6_371_008.8;
const KT_TO_MS = 1852 / 3600;
/** Past this, a fix is too old to move on from: a turn or a landing would have been missed. */
export const MAX_DEAD_RECKON_S = 90;
/** How long the marker takes to ease onto a new fix. */
export const GLIDE_MS = 2000;

const isNum = (v) => typeof v === 'number' && Number.isFinite(v);
const toNum = (v) => {
  if (v === null || v === undefined || v === '') return null;
  const n = typeof v === 'number' ? v : Number(v);
  return Number.isFinite(n) ? n : null;
};
const strOrNull = (v) => (typeof v === 'string' && v.trim() ? v.trim() : null);
const wrap = (deg) => ((((deg + 180) % 360) + 360) % 360) - 180;
const boolish = (v) => v === true || v === 'true' || v === 1;

export const isHex = (v) => /^[0-9a-f]{6}$/i.test(String(v ?? '').trim());

/** Layer keys whose features are aircraft. */
export const AIRCRAFT_LAYERS = new Set(['flightAdsb', 'unified-flights']);

/**
 * Whether a clicked feature is an aircraft: from an aircraft layer, or (when
 * aircraft are merged into another layer) carrying an ICAO 24-bit address
 * plus an aircraft-only field. Ships (mmsi) and satellites (norad_id) never are.
 */
export function isAircraftFeature(props = {}, layerType = '') {
  const p = props || {};
  if (p.mmsi != null || p.norad_id != null || p.tle_line1) return false;
  if (AIRCRAFT_LAYERS.has(layerType)) return true;
  const hex = p.hex ?? p.icao24;
  if (!isHex(hex)) return false;
  return ['callsign', 'alt_ft', 'altitude_ft', 'gs_kt', 'ground_speed_knots', 'squawk', 'on_ground', 'track', 'true_track', 'reg', 'aircraft_type']
    .some((k) => p[k] !== undefined && p[k] !== null);
}

/**
 * The /live answer, checked; null if it is not a usable fix. Accepts the
 * aviation builder's shape ({hex, lat, lon, alt_ft, gs_kt, track, seen_s…})
 * and OSIRIS's ({icao24, lat, lng, altFt, gsKt, trackDeg, at…}).
 */
export function readLiveFix(raw, receivedAt = Date.now()) {
  if (!raw || typeof raw !== 'object') return null;
  const hex = strOrNull(raw.hex) ?? strOrNull(raw.icao24);
  const lat = toNum(raw.lat);
  const lng = toNum(raw.lon ?? raw.lng);
  if (!hex || lat === null || lng === null || Math.abs(lat) > 90 || Math.abs(lng) > 180) return null;
  const seen = toNum(raw.seen_s ?? raw.seen);
  const at = toNum(raw.at) ?? (seen !== null ? receivedAt - seen * 1000 : receivedAt);
  return {
    hex: hex.toLowerCase(),
    callsign: strOrNull(raw.callsign),
    registration: strOrNull(raw.registration ?? raw.reg),
    typeCode: strOrNull(raw.typeCode ?? raw.type_code ?? raw.type),
    lat,
    lng,
    altFt: toNum(raw.alt_ft ?? raw.altFt),
    onGround: boolish(raw.on_ground ?? raw.onGround),
    gsKt: toNum(raw.gs_kt ?? raw.gsKt),
    trackDeg: toNum(raw.track ?? raw.trackDeg),
    vertRateFpm: toNum(raw.vert_rate_fpm ?? raw.baro_rate ?? raw.vertRateFpm),
    squawk: strOrNull(raw.squawk),
    at,
    source: typeof raw.source === 'string' && raw.source ? raw.source : 'live',
  };
}

function timeOf(v) {
  if (v === null || v === undefined || v === '') return null;
  if (typeof v === 'number' || /^\d+(\.\d+)?$/.test(String(v))) {
    const n = Number(v);
    return n < 1e12 ? n * 1000 : n;
  }
  const t = Date.parse(String(v));
  return Number.isFinite(t) ? t : null;
}

/**
 * The clicked feature as the first fix, before a live one lands.
 * worldAircraft: {hex, callsign, type, reg, alt_ft, gs_kt, track, on_ground, seen_s}
 * flightAdsb:    {icao24, callsign, aircraft_type, altitude_ft, ground_speed_knots, true_track|heading,
 *                 vertical_rate_fpm, on_ground, squawk, last_contact|last_update, origin, destination}
 * `dataAt` is when the layer was fetched, if known (ms); seen_s counts back from it.
 */
export function fixFromFeature(props = {}, coords, { now = Date.now(), dataAt = null } = {}) {
  const lng = toNum(coords?.[0]);
  const lat = toNum(coords?.[1]);
  const hex = (strOrNull(props.hex) ?? strOrNull(props.icao24) ?? '').toLowerCase();
  const seen = toNum(props.seen_s);
  const explicit = timeOf(props.last_contact ?? props.time_position ?? props.last_update ?? props.timestamp);
  // Unknown age: 0, so the feed position is held where it is, never moved on.
  const at = explicit ?? (seen !== null && dataAt ? dataAt - seen * 1000 : 0);
  return {
    hex,
    callsign: strOrNull(props.callsign),
    registration: strOrNull(props.reg ?? props.registration),
    typeCode: strOrNull(props.type ?? props.type_code ?? props.aircraft_type),
    lat: lat ?? 0,
    lng: lng ?? 0,
    altFt: toNum(props.alt_ft ?? props.altitude_ft ?? props.geo_altitude_ft),
    onGround: boolish(props.on_ground),
    gsKt: toNum(props.gs_kt ?? props.ground_speed_knots),
    trackDeg: toNum(props.track ?? props.true_track ?? props.heading),
    vertRateFpm: toNum(props.vertical_rate_fpm ?? props.vert_rate_fpm),
    squawk: strOrNull(props.squawk),
    at,
    source: 'feed',
    military: boolish(props.military),
    category: strOrNull(props.category),
    feedOrigin: strOrNull(props.origin),
    feedDestination: strOrNull(props.destination),
  };
}

/** The point `distM` along a great circle from (lat, lng) on bearing `deg`. */
export function travel(lat, lng, deg, distM) {
  const toRad = Math.PI / 180;
  const d = distM / EARTH_RADIUS_M, th = deg * toRad, p1 = lat * toRad, l1 = lng * toRad;
  const p2 = Math.asin(Math.sin(p1) * Math.cos(d) + Math.cos(p1) * Math.sin(d) * Math.cos(th));
  const l2 = l1 + Math.atan2(Math.sin(th) * Math.sin(d) * Math.cos(p1), Math.cos(d) - Math.sin(p1) * Math.sin(p2));
  return { lat: p2 / toRad, lng: wrap(l2 / toRad) };
}

/**
 * The aircraft at `ms`, moved on from its fix along its track. A fix older
 * than MAX_DEAD_RECKON_S (or of unknown age) is held where it was reported
 * rather than moved on into a guess; an aircraft on the ground is not moved.
 */
export function deadReckon(fix, ms) {
  const ageS = fix.at > 0 ? Math.max(0, (ms - fix.at) / 1000) : Infinity;
  const dt = ageS <= MAX_DEAD_RECKON_S ? ageS : 0;
  let { lat, lng } = fix;
  let altFt = fix.altFt;
  if (dt > 0 && !fix.onGround && isNum(fix.gsKt) && isNum(fix.trackDeg) && fix.gsKt > 0) {
    ({ lat, lng } = travel(fix.lat, fix.lng, fix.trackDeg, fix.gsKt * KT_TO_MS * dt));
    if (isNum(altFt) && isNum(fix.vertRateFpm)) altFt = Math.max(0, altFt + (fix.vertRateFpm * dt) / 60);
  }
  return {
    lat, lng, altFt,
    onGround: fix.onGround,
    gsKt: fix.gsKt,
    trackDeg: fix.trackDeg,
    vertRateFpm: fix.vertRateFpm,
    ageS,
  };
}

/** Linear blend of two positions, the short way round the antimeridian. */
export function blend(a, b, k) {
  const t = Math.max(0, Math.min(1, k));
  let dl = b.lng - a.lng;
  if (dl > 180) dl -= 360;
  if (dl < -180) dl += 360;
  return { lat: a.lat + (b.lat - a.lat) * t, lng: wrap(a.lng + dl * t) };
}

const ease = (t) => (t < 0.5 ? 2 * t * t : 1 - (-2 * t + 2) ** 2 / 2);

/**
 * Keeps the drawn position continuous across fixes: positionAt(now) is the
 * dead-reckoned fix, eased in from wherever the marker was when it landed.
 */
export function createGlider(firstFix, now = Date.now()) {
  let fix = firstFix;
  let from = null;
  let since = now;
  const positionAt = (t) => {
    const target = deadReckon(fix, t);
    if (!from) return target;
    const k = (t - since) / GLIDE_MS;
    if (k >= 1) { from = null; return target; }
    return { ...target, ...blend(from, target, ease(k)) };
  };
  return {
    positionAt,
    get fix() { return fix; },
    setFix(next, t = Date.now()) {
      if (!next || next.at < fix.at) return false;
      const cur = positionAt(t);
      from = { lat: cur.lat, lng: cur.lng };
      since = t;
      fix = { ...fix, ...Object.fromEntries(Object.entries(next).filter(([, v]) => v !== null && v !== undefined)) };
      return true;
    },
  };
}

/** Points along the great circle a -> b ([lng, lat] pairs), unwrapped so the line never jumps across the map. */
export function greatCircle(a, b, n = 48) {
  const toRad = Math.PI / 180;
  const p1 = a[1] * toRad, l1 = a[0] * toRad, p2 = b[1] * toRad, l2 = b[0] * toRad;
  const d = 2 * Math.asin(Math.sqrt(Math.sin((p2 - p1) / 2) ** 2 + Math.cos(p1) * Math.cos(p2) * Math.sin((l2 - l1) / 2) ** 2));
  if (!(d > 1e-9)) return [a, b];
  const out = [];
  let prev = null;
  for (let i = 0; i <= n; i++) {
    const f = i / n;
    const A = Math.sin((1 - f) * d) / Math.sin(d);
    const B = Math.sin(f * d) / Math.sin(d);
    const x = A * Math.cos(p1) * Math.cos(l1) + B * Math.cos(p2) * Math.cos(l2);
    const y = A * Math.cos(p1) * Math.sin(l1) + B * Math.cos(p2) * Math.sin(l2);
    const z = A * Math.sin(p1) + B * Math.sin(p2);
    let lng = Math.atan2(y, x) / toRad;
    const lat = Math.atan2(z, Math.hypot(x, y)) / toRad;
    if (prev !== null) {
      while (lng - prev > 180) lng -= 360;
      while (lng - prev < -180) lng += 360;
    }
    prev = lng;
    out.push([lng, lat]);
  }
  return out;
}

/** The route line origin -> aircraft -> destination, as two LineStrings (flown, to go). */
export function routeLines(origin, here, destination) {
  const features = [];
  const ok = (p) => p && isNum(p.lat) && isNum(p.lon);
  const h = [here.lng, here.lat];
  if (ok(origin)) features.push({ type: 'Feature', properties: { leg: 'flown' }, geometry: { type: 'LineString', coordinates: shiftNear(greatCircle([origin.lon, origin.lat], h), h, true) } });
  if (ok(destination)) features.push({ type: 'Feature', properties: { leg: 'ahead' }, geometry: { type: 'LineString', coordinates: shiftNear(greatCircle(h, [destination.lon, destination.lat]), h, false) } });
  return { type: 'FeatureCollection', features };
}

/** Shift a whole line by 360° so its aircraft end sits at the aircraft's own longitude. */
function shiftNear(coords, here, hereIsLast) {
  const end = hereIsLast ? coords[coords.length - 1] : coords[0];
  const k = Math.round((here[0] - end[0]) / 360) * 360;
  return k ? coords.map(([x, y]) => [x + k, y]) : coords;
}

/** Share of the route flown, 0..1, by great-circle distance; null without both ends. */
export function routeProgress(origin, here, destination) {
  const ok = (p) => p && isNum(p.lat) && isNum(p.lon);
  if (!ok(origin) || !ok(destination)) return null;
  const a = distKm(origin.lat, origin.lon, here.lat, here.lng);
  const b = distKm(here.lat, here.lng, destination.lat, destination.lon);
  return a + b > 0 ? a / (a + b) : null;
}

export function distKm(lat1, lon1, lat2, lon2) {
  const toRad = Math.PI / 180;
  const h = Math.sin(((lat2 - lat1) * toRad) / 2) ** 2
    + Math.cos(lat1 * toRad) * Math.cos(lat2 * toRad) * Math.sin(((lon2 - lon1) * toRad) / 2) ** 2;
  return 2 * 6371.0088 * Math.asin(Math.min(1, Math.sqrt(h)));
}
