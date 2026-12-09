/**
 * Rain radar logic shared by the Rain box: tile addresses, the colour scales,
 * what a radar pixel means, and which frames may be shown (the tile budget).
 *
 * Ported from OSIRIS src/components/RainBar.tsx (MIT), plus a JMA 高解像度降水
 * ナウキャスト source for Japan.
 *
 * Tile budget (OSIRIS): RainViewer lets a viewer have 500 tiles a minute, 300
 * in a burst, so its 512 px tiles are used (a quarter as many), capped at
 * zoom 7, only the frames the slider needs are shown, at most two loading at
 * once, and a refusal (429) stops the loop and parks on the newest frame for a
 * minute. The same budget is applied to JMA as a courtesy.
 */

export const RAIN_PREFIX = 'world-rainradar-';
export const MAX_LOADING = 2;
export const BUSY_MS = 60_000;

export const SOURCES = {
  rainviewer: {
    label: 'RAINVIEWER',
    attribution: 'Rain: <a href="https://www.rainviewer.com/" target="_blank" rel="noopener">RainViewer</a>',
    tileSize: 512,
    maxzoom: 7,
  },
  jma: {
    label: 'JMA',
    attribution: '降水ナウキャスト: <a href="https://www.jma.go.jp/bosai/nowc/" target="_blank" rel="noopener">気象庁</a>',
    tileSize: 256,
    maxzoom: 10,
    minzoom: 4,
    // hrpns covers Japan and its seas only; MapLibre requests no tiles outside.
    bounds: [118, 20, 150, 48],
  },
};

export function rainViewerTileUrl(host, path, snow) {
  return `${host}${path}/512/{z}/{x}/{y}/2/1_${snow ? 1 : 0}.png`;
}

export function jmaTileUrl(template, frame) {
  return template.replace('{basetime}', frame.basetime).replace('{validtime}', frame.validtime);
}

/** One radar source's frames, normalised: [{ time, tiles }] oldest first. */
export function framesOf(index, source, snow) {
  if (source === 'jma') {
    const j = index?.jma;
    return (j?.frames ?? []).map((f) => ({ time: f.time, tiles: jmaTileUrl(j.tiles, f) }));
  }
  const r = index?.rainviewer;
  return (r?.frames ?? []).map((f) => ({ time: f.time, tiles: rainViewerTileUrl(r.host, f.path, snow) }));
}

/** RainViewer's Universal Blue scale, the only one its free tiles come in, by dBZ. */
export const RAIN_SCALE = [
  { value: '10', color: 'rgba(206,192,135,0.6)', name: 'Drizzle' },
  { value: '15', color: '#88ddee', name: 'Light rain' },
  { value: '20', color: '#00a3e0', name: 'Light rain' },
  { value: '25', color: '#0077aa', name: 'Moderate rain' },
  { value: '30', color: '#005588', name: 'Moderate rain' },
  { value: '35', color: '#ffee00', name: 'Heavy rain' },
  { value: '40', color: '#ffaa00', name: 'Heavy rain' },
  { value: '45', color: '#ff4400', name: 'Very heavy rain' },
  { value: '50', color: '#c10000', name: 'Storm' },
  { value: '55', color: '#ffaaff', name: 'Hail' },
  { value: '60', color: '#ff77ff', name: 'Hail' },
  { value: '65', color: '#ffffff', name: 'Large hail' },
];
export const SNOW_SCALE = [
  { value: '10', color: '#bfffff', name: 'Light snow' },
  { value: '20', color: '#7fbfff', name: 'Light snow' },
  { value: '30', color: '#4f8fff', name: 'Moderate snow' },
  { value: '40', color: '#2f6fff', name: 'Heavy snow' },
  { value: '50', color: '#0f4fff', name: 'Heavy snow' },
  { value: '60', color: '#002fff', name: 'Very heavy snow' },
];
/** JMA's nowcast legend, mm/h — the hrpns tiles' own PNG palette (checked live). */
export const JMA_SCALE = [
  { value: '1', color: '#f2f2ff', name: '1–5 mm/h' },
  { value: '5', color: '#a0d2ff', name: '5–10 mm/h' },
  { value: '10', color: '#218cff', name: '10–20 mm/h' },
  { value: '20', color: '#0041ff', name: '20–30 mm/h' },
  { value: '30', color: '#faf500', name: '30–50 mm/h' },
  { value: '50', color: '#ff9900', name: '50–80 mm/h' },
  { value: '80', color: '#ff2800', name: '80–100 mm/h' },
  { value: '100', color: '#b40068', name: '≥100 mm/h' },
];

const rgbOf = (color) =>
  (color.startsWith('#') ? [1, 3, 5].map((i) => parseInt(color.slice(i, i + 2), 16)) : color.slice(5).split(',').slice(0, 3).map(Number));
const RV_SCALE = [...RAIN_SCALE.map((s) => ({ ...s, unit: 'dBZ' })), ...SNOW_SCALE.map((s) => ({ ...s, unit: 'dBZ' }))].map((s) => ({ ...s, rgb: rgbOf(s.color) }));
const JMA_RGB = JMA_SCALE.map((s) => ({ ...s, unit: 'mm/h', rgb: rgbOf(s.color) }));

/** What the radar shows at a pixel: the nearest step of its scale, or 'none'. */
export function classify([r, g, b, a], source = 'rainviewer') {
  if (a < 24) return 'none';
  const scale = source === 'jma' ? JMA_RGB : RV_SCALE;
  let best = scale[0];
  let bestD = Infinity;
  for (const s of scale) {
    const d = (r - s.rgb[0]) ** 2 + (g - s.rgb[1]) ** 2 + (b - s.rgb[2]) ** 2;
    if (d < bestD) { bestD = d; best = s; }
  }
  return { name: best.name, value: best.value, unit: best.unit, color: best.color };
}

/** The tile (and fractional position in it) holding a point at zoom z. */
export function tileAt(lng, lat, z) {
  const n = 2 ** z;
  const x = ((lng + 180) / 360) * n;
  const rad = (Math.max(-85.05, Math.min(85.05, lat)) * Math.PI) / 180;
  const y = ((1 - Math.log(Math.tan(rad) + 1 / Math.cos(rad)) / Math.PI) / 2) * n;
  return {
    tx: ((Math.floor(x) % n) + n) % n,
    ty: Math.min(n - 1, Math.max(0, Math.floor(y))),
    fx: x - Math.floor(x),
    fy: y - Math.floor(y),
  };
}

/**
 * Which frames' layers should be visible: the ones either side of the slider,
 * and while playing the ones it is heading for (wrapping), never more than
 * MAX_LOADING still loading. Until one of them is loaded, whatever is painted
 * now stays up. Busy (429) or no controls: only the newest.
 */
export function framesToShow({ times, i0, i1, w, playing, busy, controls = true, loaded, painted = new Set(), added }) {
  const n = times.length;
  if (!n) return new Set();
  const order = !controls || busy ? [n - 1]
    : playing ? [i0, i1, i1 + 1, i1 + 2].map((i) => i % n)
      : w <= 0 ? [i0] : w >= 1 ? [i1] : [i0, i1];
  const next = new Set();
  let loading = 0;
  for (const i of order) {
    const t = times[i];
    if (t === undefined || next.has(t) || (added && !added.has(t))) continue;
    const ready = loaded.has(t);
    if (!ready && loading >= MAX_LOADING) continue;
    if (!ready) loading++;
    next.add(t);
  }
  if (![...next].some((t) => loaded.has(t))) for (const t of painted) next.add(t);
  return next;
}

/** Opacity for each frame: crossfade between the two either side of the slider. */
export function frameOpacities({ times, i0, i1, w, loaded, opacity }) {
  const a = times[i0];
  const b = times[i1];
  const hasA = loaded.has(a);
  const hasB = loaded.has(b);
  if (!hasA && !hasB) return null; // keep what's up
  const mix = hasA && hasB ? w : hasB ? 1 : 0;
  const out = new Map();
  for (const t of times) {
    const v = t === a ? opacity * (1 - mix) : t === b ? opacity * mix : 0;
    out.set(t, Math.round(v * 1000) / 1000);
  }
  return out;
}
