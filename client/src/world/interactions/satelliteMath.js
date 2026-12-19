/**
 * Satellites at their real altitude: SGP4 state each second and the vertical
 * scale they are drawn at.
 *
 * True scale is huge next to a map of a country: the ISS sits 400 km up and a
 * geostationary bird 35,786 km, which leaves the camera's view at any zoom
 * that also shows the ground. So the drawn height is a display transform,
 * chosen by the operator; the card always shows the real altitude.
 *
 * The "compressed" curve is OSIRIS's displayElevation (src/lib/satellite-layer.ts,
 * MIT): real altitude mapped onto a 620–2,500 km band by square root, which
 * spreads the crowded LEO shell while keeping MEO and GEO distinguishable.
 * Regime and period are from OSIRIS src/components/SatelliteCard.tsx (MIT).
 */
import * as satjs from 'satellite.js';

const FLOOR_KM = 620;
const CEILING_KM = 2500;
const MIN_ALT_KM = 150;
const MAX_ALT_KM = 36000;

/** OSIRIS displayElevation, in metres. */
export function compressedElevationM(altKm, exaggeration = 1) {
  if (!Number.isFinite(altKm) || altKm <= 0) return 0;
  const clamped = Math.min(Math.max(altKm, MIN_ALT_KM), MAX_ALT_KM);
  const t = (Math.sqrt(clamped) - Math.sqrt(MIN_ALT_KM)) / (Math.sqrt(MAX_ALT_KM) - Math.sqrt(MIN_ALT_KM));
  return (FLOOR_KM + (CEILING_KM - FLOOR_KM) * t) * exaggeration * 1000;
}

export const SCALE_MODES = [
  { id: 'compressed', label: 'Compressed (√ band 620–2,500 km)' },
  { id: 'true', label: 'True scale (×1)', factor: 1 },
  { id: 'x0.25', label: 'Compressed ×0.25', factor: 0.25 },
  { id: 'x0.05', label: 'Compressed ×0.05', factor: 0.05 },
  { id: 'ground', label: 'On the ground (×0)', factor: 0 },
];

/** Height to draw a satellite at, metres, for a scale mode. */
export function displayAltitudeM(altKm, mode = 'compressed') {
  if (!Number.isFinite(altKm) || altKm <= 0) return 0;
  const m = SCALE_MODES.find((s) => s.id === mode) ?? SCALE_MODES[0];
  if (m.id === 'compressed') return compressedElevationM(altKm);
  if (m.id === 'true') return altKm * 1000;
  return altKm * 1000 * m.factor;
}

export function satrecFromTle(l1, l2) {
  if (!/^1 /.test(String(l1 ?? '')) || !/^2 /.test(String(l2 ?? ''))) return null;
  try {
    const rec = satjs.twoline2satrec(String(l1), String(l2));
    return rec && !rec.error && Number.isFinite(rec.no) && rec.no > 0 ? rec : null;
  } catch { return null; }
}

const toRad = Math.PI / 180;

/** Initial great-circle bearing from a to b, degrees from north. */
export function bearingDeg(lat1, lon1, lat2, lon2) {
  const p1 = lat1 * toRad, p2 = lat2 * toRad, dl = (lon2 - lon1) * toRad;
  const y = Math.sin(dl) * Math.cos(p2);
  const x = Math.cos(p1) * Math.sin(p2) - Math.sin(p1) * Math.cos(p2) * Math.cos(dl);
  return ((Math.atan2(y, x) / toRad) + 360) % 360;
}

function geodetic(rec, date) {
  const pv = satjs.propagate(rec, date);
  if (!pv?.position || typeof pv.position === 'boolean') return null;
  const gmst = satjs.gstime(date);
  const g = satjs.eciToGeodetic(pv.position, gmst);
  const lat = satjs.degreesLat(g.latitude);
  const lng = satjs.degreesLong(g.longitude);
  if (![lat, lng, g.height].every(Number.isFinite)) return null;
  return { lat, lng, altKm: g.height, velocity: pv.velocity };
}

/**
 * State at `date`: { lat, lng, altKm, speedKmS, headingDeg|null }.
 * Heading is the ground track's direction over the next second; a satellite
 * whose sub-point barely moves (geostationary) has none.
 */
export function satState(rec, date = new Date()) {
  if (!rec) return null;
  const a = geodetic(rec, date);
  if (!a) return null;
  const b = geodetic(rec, new Date(date.getTime() + 1000));
  const v = a.velocity;
  const speedKmS = v && typeof v !== 'boolean' ? Math.hypot(v.x, v.y, v.z) : null;
  let headingDeg = null;
  if (b) {
    const moved = Math.hypot(b.lat - a.lat, ((b.lng - a.lng + 540) % 360) - 180);
    if (moved > 1e-4) headingDeg = bearingDeg(a.lat, a.lng, b.lat, b.lng);
  }
  return { lat: a.lat, lng: a.lng, altKm: a.altKm, speedKmS, headingDeg };
}

/** Orbital period in minutes from the mean motion (rad/min). */
export function periodMinutes(rec) {
  const n = rec?.no;
  return Number.isFinite(n) && n > 0 ? (2 * Math.PI) / n : null;
}

export function inclinationDeg(rec) {
  return Number.isFinite(rec?.inclo) ? rec.inclo / toRad : null;
}

export function formatPeriod(minutes) {
  if (!Number.isFinite(minutes)) return '—';
  if (minutes < 100) return `${minutes.toFixed(1)} min`;
  const h = Math.floor(minutes / 60);
  const m = Math.round(minutes - h * 60);
  return `${h}h ${String(m).padStart(2, '0')}m`;
}

/** The orbital shell, by the usual boundaries. */
export function regime(altKm) {
  if (altKm < 2000) return { label: 'LEO', note: 'Low Earth orbit' };
  if (altKm < 35000) return { label: 'MEO', note: 'Medium Earth orbit' };
  if (altKm <= 36500) return { label: 'GEO', note: 'Geostationary belt' };
  return { label: 'HEO', note: 'High / highly elliptical' };
}

export function hexToRgb(hex, fallback = [186, 104, 200]) {
  const m = /^#?([0-9a-f]{6})$/i.exec(String(hex ?? ''));
  if (!m) return fallback;
  const n = parseInt(m[1], 16);
  return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
}

/** Whether a clicked feature is a satellite with TLE lines. */
export function isSatelliteFeature(props = {}, layerType = '') {
  return !!(props?.tle_line1 && props?.tle_line2) || layerType === 'satelliteTracking';
}
