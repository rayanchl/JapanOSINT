/**
 * OSIRIS — the wind data the Wind layer draws: the grid it reads from, and
 * how to read it. It is drawn as streamlines (windGlLayer, whose curves are
 * made in windStreamlines) or, with the layer's Particles option, as
 * particles (windParticles).
 *
 * A wind grid: { ni, nj, la1, lo1, dx, dy, u, v } — rows north to south,
 * `u` east and `v` north.
 *
 * Ported from OSIRIS src/lib/wind-layer.ts (MIT).
 */

export const WIND_ATTRIBUTION = 'Wind: <a href="https://www.nco.ncep.noaa.gov/pmb/products/gfs/" target="_blank" rel="noopener">NOAA GFS</a>';

/**
 * Speed bands, on the Beaufort scale's boundaries (m/s where each starts), the
 * name each goes by, and the colour a particle's tail takes in it (the
 * Particles look; streamlines are one colour).
 */
export const WIND_BANDS = [
  { from: 0, name: 'Calm to light breeze', rgb: [255, 255, 255], alpha: 0.3 },
  { from: 3.4, name: 'Gentle breeze', rgb: [255, 255, 255], alpha: 0.55 },
  { from: 5.5, name: 'Moderate breeze', rgb: [242, 232, 205], alpha: 0.72 },
  { from: 8, name: 'Fresh breeze', rgb: [230, 211, 163], alpha: 0.82 },
  { from: 10.8, name: 'Strong breeze', rgb: [224, 192, 100], alpha: 0.9 },
  { from: 13.9, name: 'Near gale', rgb: [212, 175, 55], alpha: 0.95 },
  { from: 17.2, name: 'Gale', rgb: [235, 135, 45], alpha: 1 },
  { from: 24.5, name: 'Storm', rgb: [228, 80, 50], alpha: 1 },
];

/** speed: comet/particle speed multiplier; trail: tail length in 60 fps frames; density: curve/particle count multiplier. */
export const WIND_STYLE = { speed: 1, trail: 28, density: 1 };

/** Wind at a point, read bilinearly off the grid, in the grid's units; null beyond the poles. */
export function sampleWind(field, lng, lat) {
  const x = ((((lng - field.lo1) % 360) + 360) % 360) / field.dx;
  const y = (field.la1 - lat) / field.dy;
  if (y < 0 || y > field.nj - 1) return null;
  const i0 = Math.floor(x) % field.ni;
  const j0 = Math.min(Math.floor(y), field.nj - 2);
  const i1 = (i0 + 1) % field.ni;
  const fx = x - Math.floor(x);
  const fy = y - j0;
  const ni = field.ni;
  const mix = (arr) =>
    (arr[j0 * ni + i0] * (1 - fx) + arr[j0 * ni + i1] * fx) * (1 - fy)
    + (arr[(j0 + 1) * ni + i0] * (1 - fx) + arr[(j0 + 1) * ni + i1] * fx) * fy;
  return [mix(field.u), mix(field.v)];
}

/**
 * The wind `w` of the way from frame `a` to frame `b`, in m/s. The frames are
 * in tenths, as the server sends them. Pass the last result back as `into` to
 * reuse its arrays.
 */
export function blendWind(a, b, w, into) {
  const n = a.u.length;
  const reuse = into && into.u.length === n && into.u instanceof Float32Array && into.v instanceof Float32Array;
  const u = reuse ? into.u : new Float32Array(n);
  const v = reuse ? into.v : new Float32Array(n);
  const to = b.u.length === n ? b : a;
  for (let i = 0; i < n; i++) {
    u[i] = (a.u[i] + (to.u[i] - a.u[i]) * w) / 10;
    v[i] = (a.v[i] + (to.v[i] - a.v[i]) * w) / 10;
  }
  return { ni: a.ni, nj: a.nj, la1: a.la1, lo1: a.lo1, dx: a.dx, dy: a.dy, u, v };
}

const POINTS = ['N', 'NNE', 'NE', 'ENE', 'E', 'ESE', 'SE', 'SSE', 'S', 'SSW', 'SW', 'WSW', 'W', 'WNW', 'NW', 'NNW'];

/** { speed m/s, from° (meteorological: where it blows from), point: 'NNE' } for a u/v pair. */
export function describeWind([u, v]) {
  const from = (Math.atan2(-u, -v) * 180 / Math.PI + 360) % 360;
  return { speed: Math.hypot(u, v), from, point: POINTS[Math.round(from / 22.5) % 16] };
}

export function bandOf(speed) {
  for (let b = WIND_BANDS.length - 1; b > 0; b--) if (speed >= WIND_BANDS[b].from) return b;
  return 0;
}
