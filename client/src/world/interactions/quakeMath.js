/**
 * The seismology behind the earthquake click card: shaking scales, the
 * fault-plane diagram, cross-section geometry, and the shape of a clicked
 * quake whichever layer it came from.
 *
 * Ported from OSIRIS src/lib/popup-visuals.ts and depthClass from
 * src/lib/map-popup.ts (MIT). JMA 震度 colours and normalizeQuake are
 * JapanOSINT additions.
 */

/* ── Modified Mercalli (USGS ShakeMap) ──────────────────────────────────── */

const ROMAN = ['I', 'II', 'III', 'IV', 'V', 'VI', 'VII', 'VIII', 'IX', 'X'];

/** Modified Mercalli intensity as a numeral: 6.75 -> VII. */
export function mmiRoman(mmi) {
  if (!Number.isFinite(mmi) || mmi < 0.5) return '';
  return ROMAN[Math.min(10, Math.max(1, Math.round(mmi))) - 1];
}

/** ShakeMap's words for perceived shaking. */
export function mmiWord(mmi) {
  if (!Number.isFinite(mmi) || mmi < 0.5) return '';
  const i = Math.round(mmi);
  if (i <= 1) return 'not felt';
  if (i <= 3) return 'weak';
  return ['light', 'moderate', 'strong', 'very strong', 'severe', 'violent', 'extreme'][Math.min(i, 10) - 4];
}

/** Shaking colours for the card and the ShakeMap contours: sage to oxblood, no neon. */
export const MMI_COLORS = [
  [2, '#7F8A7C'], [3, '#9A9C78'], [4, '#B9AE74'], [5, '#CB9C55'], [6, '#CF7F40'],
  [7, '#C45F30'], [8, '#AA4428'], [9, '#8C2F20'], [10, '#701F17'],
];

export function mmiColor(mmi) {
  let c = MMI_COLORS[0][1];
  for (const [v, col] of MMI_COLORS) if (mmi >= v - 0.25) c = col;
  return c;
}

/** The highest whole-number MMI among ShakeMap contours; undefined if none. */
export function topContour(geojson) {
  const features = geojson?.features ?? [];
  const whole = features.map((f) => Number(f?.properties?.value)).filter((v) => Number.isFinite(v) && v >= 1 && v % 1 === 0);
  return whole.length ? Math.min(10, Math.max(...whole)) : undefined;
}

/* ── JMA seismic intensity (震度) ───────────────────────────────────────── */

/** JMA's ten classes, with the muted palette used for MMI above. */
export const SHINDO_CLASSES = [
  { key: '1', label: '1', rank: 1, color: '#7F8A7C' },
  { key: '2', label: '2', rank: 2, color: '#9A9C78' },
  { key: '3', label: '3', rank: 3, color: '#B9AE74' },
  { key: '4', label: '4', rank: 4, color: '#CB9C55' },
  { key: '5-', label: '5弱', rank: 5, color: '#CF7F40' },
  { key: '5+', label: '5強', rank: 6, color: '#C45F30' },
  { key: '6-', label: '6弱', rank: 7, color: '#AA4428' },
  { key: '6+', label: '6強', rank: 8, color: '#8C2F20' },
  { key: '7', label: '7', rank: 9, color: '#701F17' },
];

/** '5-', '5弱', '5 lower', 5.5 … -> the class, or null. */
export function shindoClass(v) {
  if (v == null || v === '') return null;
  let s = String(v).trim().replace('弱', '-').replace('強', '+').replace(/\s*lower/i, '-').replace(/\s*upper/i, '+');
  if (typeof v === 'number') {
    if (v >= 6.75) s = '7'; else if (v >= 6.25) s = '6+'; else if (v >= 5.75) s = '6-';
    else if (v >= 5.25) s = '5+'; else if (v >= 4.75) s = '5-'; else s = String(Math.max(1, Math.round(v)));
  }
  return SHINDO_CLASSES.find((c) => c.key === s) ?? null;
}

export function shindoColor(v) {
  return shindoClass(v)?.color ?? '#6B5A48';
}

/* ── Fault and cross-section ────────────────────────────────────────────── */

export function depthClass(km) {
  if (!Number.isFinite(km)) return '';
  if (km < 70) return 'shallow';
  if (km < 300) return 'intermediate';
  return 'deep';
}

/** The fault's sense of motion from its rake. */
export function faultType(rake) {
  if (!Number.isFinite(rake)) return '';
  const r = ((((rake + 180) % 360) + 360) % 360) - 180;
  if (Math.abs(r) <= 30 || Math.abs(r) >= 150) return 'Strike-slip';
  return r > 0 ? 'Reverse (thrust)' : 'Normal';
}

/**
 * The fault-plane diagram ("beachball"): lower-hemisphere equal-area
 * projection of the P-wave first motion for a double-couple source.
 * Returns size×size cells: 1 compressional, -1 dilatational, 0 outside.
 * Aki & Richards convention, north up and east right.
 */
export function beachballMask(strike, dip, rake, size) {
  const rad = Math.PI / 180;
  const [f, d, l] = [strike * rad, dip * rad, rake * rad];
  const n = [-Math.sin(d) * Math.sin(f), Math.sin(d) * Math.cos(f), -Math.cos(d)];
  const s = [
    Math.cos(l) * Math.cos(f) + Math.cos(d) * Math.sin(l) * Math.sin(f),
    Math.cos(l) * Math.sin(f) - Math.cos(d) * Math.sin(l) * Math.cos(f),
    -Math.sin(l) * Math.sin(d),
  ];
  const out = new Int8Array(size * size);
  const h = size / 2;
  for (let py = 0; py < size; py++) {
    for (let px = 0; px < size; px++) {
      const x = (px + 0.5 - h) / h; // east
      const y = (h - py - 0.5) / h; // north
      const rho = Math.hypot(x, y);
      if (rho > 1) continue;
      const inc = 2 * Math.asin(Math.min(1, rho / Math.SQRT2));
      const az = Math.atan2(x, y);
      const r = [Math.sin(inc) * Math.cos(az), Math.sin(inc) * Math.sin(az), Math.cos(inc)];
      const a = (n[0] * r[0] + n[1] * r[1] + n[2] * r[2]) * (s[0] * r[0] + s[1] * r[1] + s[2] * r[2]);
      out[py * size + px] = a >= 0 ? 1 : -1;
    }
  }
  return out;
}

/** The beachball as a PNG data URL (browser only). */
export function beachballDataUrl(strike, dip, rake, size = 112) {
  if (typeof document === 'undefined') return '';
  const mask = beachballMask(strike, dip, rake, size);
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = size;
  const ctx = canvas.getContext?.('2d');
  if (!ctx) return '';
  const img = ctx.createImageData(size, size);
  const fill = [196, 110, 58];
  const empty = [16, 13, 11];
  for (let i = 0; i < mask.length; i++) {
    if (!mask[i]) continue;
    const c = mask[i] > 0 ? fill : empty;
    img.data.set([c[0], c[1], c[2], 255], i * 4);
  }
  ctx.putImageData(img, 0, 0);
  ctx.beginPath();
  ctx.arc(size / 2, size / 2, size / 2 - 1, 0, Math.PI * 2);
  ctx.lineWidth = 2;
  ctx.strokeStyle = '#8C7A66';
  ctx.stroke();
  return canvas.toDataURL('image/png');
}

/** Hypocentre depth on the cross-section: square-root scale, so shallow quakes still sit below the line. */
export function depthY(km, top, span) {
  const d = Math.max(0, Math.min(700, Number.isFinite(km) ? km : 0));
  return top + span * Math.sqrt(d / 700);
}

/**
 * How far to look for aftershocks: one and a half times the rupture length
 * Wells & Coppersmith (1994) give for the magnitude, kept between 15 and 250 km.
 */
export function aftershockRadiusKm(mag) {
  const m = Number.isFinite(mag) ? mag : 4;
  return Math.round(Math.min(250, Math.max(15, 1.5 * 10 ** (0.59 * m - 2.44))));
}

/** The map shake amplitude in px for a magnitude (OSIRIS map-click-fx). */
export function shakePx(mag) {
  const m = Number.isFinite(mag) ? mag : 3;
  return Math.max(1.5, Math.min(9, (m - 2) * 1.6));
}

/** Diameter of the seismic rings in px. */
export function rippleSizePx(mag) {
  const m = Number.isFinite(mag) ? mag : 3;
  return Math.max(90, Math.min(280, 30 + m * 30));
}

/* ── Which quake was clicked ────────────────────────────────────────────── */


/** Layer keys whose features are earthquakes. */
export const QUAKE_LAYERS = new Set(['earthquakes', 'jmaIntensity', 'worldQuakes', 'p2pquake', 'p2pquakeJma', 'wolfxEqlist', 'wolfxEew']);

export function isQuakeLayer(layerType) {
  return QUAKE_LAYERS.has(layerType) || /quake/i.test(String(layerType ?? ''));
}

/**
 * Whether a clicked feature is an earthquake, by its properties first (USGS
 * and JMA records may be merged into other layers), else by its layer.
 *   USGS: usgs_id, or a detail_url on earthquake.usgs.gov
 *   JMA:  earthquake_id / JMA intensity fields with a magnitude
 */
export function isQuakeFeature(props = {}, layerType = '') {
  const p = props || {};
  if (p.mmsi != null || p.icao24 != null || p.hex != null || p.norad_id != null) return false;
  if (p.usgs_id || (typeof p.detail_url === 'string' && USGS_RE.test(p.detail_url))) return true;
  const hasMag = [p.mag, p.magnitude].some((v) => v !== null && v !== undefined && v !== '' && Number.isFinite(Number(v)));
  if (hasMag && (/seismic/i.test(String(layerType ?? '')) || p.earthquake_id != null || p.max_intensity != null || p.intensity != null || p.depth_km != null || /jma|usgs|quake|p2p|wolfx/i.test(String(p.source ?? '')))) return true;
  return isQuakeLayer(layerType);
}

const num = (v) => {
  if (v === null || v === undefined || v === '') return NaN;
  const n = typeof v === 'number' ? v : Number(v);
  return Number.isFinite(n) ? n : NaN;
};

function timeMs(v) {
  if (v == null || v === '') return null;
  if (typeof v === 'number' || /^\d+$/.test(String(v))) {
    const n = Number(v);
    return n < 1e12 ? n * 1000 : n;
  }
  const t = Date.parse(String(v));
  return Number.isFinite(t) ? t : null;
}

const USGS_RE = /^https:\/\/earthquake\.usgs\.gov\//;

/**
 * The clicked feature as one shape:
 *   { kind: 'usgs'|'jma', id, lng, lat, mag, depthKm, time (ms|null), timeRaw, place,
 *     maxIntensity, detailUrl, url, tsunami, alert, magType }
 */
export function normalizeQuake(feature, layerType, lngLat) {
  const p = feature?.properties ?? {};
  const c = feature?.geometry?.type === 'Point' ? feature.geometry.coordinates : null;
  const lng = Number.isFinite(num(c?.[0])) ? num(c[0]) : num(lngLat?.[0]);
  const lat = Number.isFinite(num(c?.[1])) ? num(c[1]) : num(lngLat?.[1]);
  const detail = typeof p.detail_url === 'string' && USGS_RE.test(p.detail_url) ? p.detail_url : null;
  const usgs = layerType === 'worldQuakes' || !!p.usgs_id || !!detail || /usgs/i.test(String(p.source ?? ''));
  const mag = [p.mag, p.magnitude, p.Magnitude].map(num).find(Number.isFinite);
  const depth = [p.depth_km, p.depth, p.dep].map(num).find(Number.isFinite);
  const timeRaw = p.time ?? p.timestamp ?? p.origin_time ?? p.at ?? p.published_at ?? null;
  // A USGS event folded into a JMA record keeps both: ShakeMap and JMA stations.
  const jmaShaped = p.earthquake_id != null || p.max_intensity != null || p.intensity != null || /^jma/i.test(String(p.source ?? ''));
  const jmaTimeRaw = p.timestamp ?? p.at ?? p.origin_time ?? p.time ?? null;
  return {
    kind: usgs ? 'usgs' : 'jma',
    id: String(p.usgs_id ?? p.earthquake_id ?? p.event_id ?? p.id ?? ''),
    eid: /^\d{14}$/.test(String(p.eid ?? p.earthquake_id ?? '')) ? String(p.eid ?? p.earthquake_id) : null,
    lng,
    lat,
    mag: Number.isFinite(mag) ? mag : NaN,
    depthKm: Number.isFinite(depth) ? depth : NaN,
    time: timeMs(timeRaw),
    timeRaw,
    jmaToo: usgs && jmaShaped,
    jmaTimeRaw,
    place: p.place ?? p.name ?? p.anm ?? p.title ?? null,
    maxIntensity: p.max_intensity ?? p.intensity ?? p.maxi ?? null,
    detailUrl: detail,
    url: typeof p.url === 'string' ? p.url : null,
    tsunami: p.tsunami === true || p.tsunami === 1 || p.tsunami === '1' || p.tsunami_warning === true,
    alert: p.alert ?? null,
    magType: p.magType ?? p.mag_type ?? null,
    seed: /seed/i.test(String(p.source ?? '')) && !usgs,
  };
}
