/**
 * What the map does when an earthquake is clicked.
 *
 * The map gives a short shake sized to the magnitude and seismic rings leave
 * the epicentre. For a USGS event, the event record is read for its ShakeMap
 * (drawn as shaking-intensity contours), its moment tensor (the fault diagram)
 * and the aftershocks so far. For a JMA event, JMA's own observed station
 * intensities (震度) are drawn instead, through /api/world/dossier/jma-quake.
 *
 * Returns stop(), which the caller runs when the card closes: it cancels the
 * requests and the animation and takes everything back off the map. Effect
 * layers are drawn again after a basemap change ('style.load').
 *
 * Ported from OSIRIS src/lib/map-click-fx.ts (MIT). The JMA branch and the
 * style-change redraw are JapanOSINT additions.
 */
import maplibregl from '../../utils/maplibre.js';
import apiUrl from '../../utils/apiUrl.js';
import { MMI_COLORS, SHINDO_CLASSES, aftershockRadiusKm, rippleSizePx, shakePx, topContour } from './quakeMath.js';
import { ensureInteractionStyles, reducedMotion } from './styles.js';

const SHAKEMAP_SRC = 'world-quakefx-shakemap';
const SEQ_SRC = 'world-quakefx-seq';
const JMA_SRC = 'world-quakefx-jma';
const FX_LAYERS = ['world-quakefx-jma-label', 'world-quakefx-jma', 'world-quakefx-seq', 'world-quakefx-shakemap-label', 'world-quakefx-shakemap-line'];
const FX_SOURCES = [SHAKEMAP_SRC, SEQ_SRC, JMA_SRC];
const ROMAN = ['', 'I', 'II', 'III', 'IV', 'V', 'VI', 'VII', 'VIII', 'IX', 'X'];
const USGS_RE = /^https:\/\/earthquake\.usgs\.gov\//;
const SEQUENCE_MIN_MAG = 2.5;
const SEQUENCE_LIMIT = 2000;

function clearFx(map) {
  for (const id of FX_LAYERS) if (map.getLayer(id)) map.removeLayer(id);
  for (const id of FX_SOURCES) if (map.getSource(id)) map.removeSource(id);
}

/** Rings leaving a point, as a DOM marker that never takes a click. */
function ripple(map, lngLat, color, sizePx) {
  const el = document.createElement('div');
  el.className = 'world-ripple';
  el.style.setProperty('--world-ripple-size', `${Math.round(sizePx)}px`);
  el.style.setProperty('--world-ripple-color', color);
  el.innerHTML = '<i></i><i></i><i></i>';
  return new maplibregl.Marker({ element: el, anchor: 'center' }).setLngLat(lngLat).addTo(map);
}

function boundsOf(geojson) {
  let b = null;
  const walk = (c) => {
    if (!Array.isArray(c)) return;
    if (typeof c[0] === 'number' && typeof c[1] === 'number') {
      const p = [c[0], c[1]];
      b = b ? b.extend(p) : new maplibregl.LngLatBounds(p, p);
      return;
    }
    c.forEach(walk);
  };
  if (geojson?.features) geojson.features.forEach((f) => walk(f.geometry?.coordinates));
  else if (geojson?.geometry) walk(geojson.geometry.coordinates);
  else walk(geojson?.coordinates);
  return b;
}

/** Frames an area while leaving room on the right for the card. */
function frame(map, b, maxZoom) {
  const c = map.getContainer();
  const h = c.clientHeight;
  const w = c.clientWidth;
  const right = Math.min(360, Math.round(w * 0.4));
  if (h < 240 || w - right - 80 < 160) return;
  try {
    map.fitBounds(b, { padding: { top: 70, bottom: 50, left: 60, right }, maxZoom, duration: reducedMotion() ? 0 : 1600 });
  } catch { /* degenerate bounds */ }
}

const hasGlyphs = (map) => { try { return !!map.getStyle()?.glyphs; } catch { return false; } };

/**
 * map: maplibregl.Map; q: normalizeQuake(...) output;
 * onDetails(state) receives { shakemap, recordPending, shakemapPending, maxMmi, shakemapTop, fault,
 *   reviewed, sequence, sequencePending, jma, jmaPending, jmaError }.
 */
export function startQuakeFx(map, q, onDetails, { fetchImpl = (...a) => fetch(...a) } = {}) {
  ensureInteractionStyles();
  const abort = new AbortController();
  const timers = [];
  const frames = new Set();
  let stopped = false;
  clearFx(map);

  const mag = Number.isFinite(q.mag) ? q.mag : 3;
  const marker = Number.isFinite(q.lng) && Number.isFinite(q.lat)
    ? ripple(map, [q.lng, q.lat], '#CF7F40', rippleSizePx(mag))
    : null;

  // A shake sized to the magnitude: the canvas moves, the card does not.
  if (!reducedMotion()) {
    const canvas = map.getCanvasContainer();
    canvas.style.setProperty('--world-shake', `${shakePx(mag).toFixed(1)}px`);
    canvas.classList.remove('world-shake');
    void canvas.offsetWidth;
    canvas.classList.add('world-shake');
    timers.push(setTimeout(() => canvas.classList.remove('world-shake'), 900));
  }

  const fadeIn = (layer, props, to, ms = 900) => {
    const start = performance.now();
    const step = (now) => {
      if (stopped || !map.getLayer(layer)) return;
      const t = Math.max(0, Math.min(1, (now - start) / ms));
      for (const p of props) map.setPaintProperty(layer, p, to * t);
      if (t < 1) frames.add(requestAnimationFrame(step));
    };
    frames.add(requestAnimationFrame(step));
  };

  const usgs = q.kind === 'usgs';
  const wantRecord = usgs && !!(q.detailUrl || q.id);
  const wantSequence = usgs && wantRecord && Number.isFinite(q.time) && q.time > 0 && mag >= 3.5;
  const wantJma = (!usgs || q.jmaToo) && !q.seed && (!!q.eid || !!(q.jmaTimeRaw ?? q.timeRaw));
  let state = {
    shakemap: false,
    recordPending: wantRecord,
    sequencePending: wantSequence,
    jmaPending: wantJma,
  };
  const emit = (patch) => {
    state = { ...state, ...patch };
    if (!stopped) onDetails(state);
  };
  onDetails(state);

  // What is on the map, kept so a basemap change can draw it again.
  const drawn = { shakemap: null, seq: null, jma: null };

  let framed = false;
  let shakeBounds = null;
  let seqBounds = null;
  let jmaBounds = null;
  const tryFrame = () => {
    if (framed || stopped) return;
    if (shakeBounds) { framed = true; frame(map, shakeBounds, 8.5); return; }
    if (jmaBounds) { framed = true; frame(map, jmaBounds, 9); return; }
    if (!state.recordPending && !state.shakemapPending && seqBounds) { framed = true; frame(map, seqBounds, 9); }
  };

  const addShakemap = (cont, fade) => {
    if (map.getSource(SHAKEMAP_SRC)) return;
    map.addSource(SHAKEMAP_SRC, { type: 'geojson', data: cont });
    const before = map.getLayer('world-quakefx-seq') ? 'world-quakefx-seq' : undefined;
    const whole = ['==', ['%', ['to-number', ['get', 'value']], 1], 0];
    const colors = ['interpolate', ['linear'], ['to-number', ['get', 'value']], ...MMI_COLORS.flat()];
    map.addLayer({
      id: 'world-quakefx-shakemap-line', type: 'line', source: SHAKEMAP_SRC,
      layout: { 'line-join': 'round', 'line-cap': 'round' },
      paint: { 'line-color': colors, 'line-width': ['case', whole, 1.8, 0.9], 'line-opacity': fade ? 0 : 0.9 },
    }, before);
    if (hasGlyphs(map)) {
      map.addLayer({
        id: 'world-quakefx-shakemap-label', type: 'symbol', source: SHAKEMAP_SRC,
        filter: whole,
        layout: {
          'symbol-placement': 'line', 'symbol-spacing': 260,
          'text-field': ['match', ['to-number', ['get', 'value']], ...ROMAN.flatMap((r, i) => (i ? [i, r] : [])), ''],
          'text-font': ['Noto Sans Regular'], 'text-size': 11, 'text-keep-upright': true,
        },
        paint: { 'text-color': colors, 'text-halo-color': '#000', 'text-halo-width': 1.4, 'text-opacity': fade ? 0 : 1 },
      }, before);
    }
    if (fade) {
      fadeIn('world-quakefx-shakemap-line', ['line-opacity'], 0.9);
      fadeIn('world-quakefx-shakemap-label', ['text-opacity'], 1);
    }
  };

  const addSeq = (data, fade) => {
    if (map.getSource(SEQ_SRC)) return;
    map.addSource(SEQ_SRC, { type: 'geojson', data });
    map.addLayer({
      id: 'world-quakefx-seq', type: 'circle', source: SEQ_SRC,
      paint: {
        'circle-radius': ['interpolate', ['linear'], ['get', 'mag'], 2.5, 2, 5, 4.5, 7, 8],
        'circle-color': ['step', ['get', 'mag'], '#9A8C78', 4, '#CB9C55', 5.5, '#CF7F40'],
        'circle-opacity': fade ? 0 : 0.85,
        'circle-stroke-color': '#0B0907',
        'circle-stroke-width': 0.8,
        'circle-stroke-opacity': fade ? 0 : 0.85,
      },
    });
    if (fade) fadeIn('world-quakefx-seq', ['circle-opacity', 'circle-stroke-opacity'], 0.85, 700);
  };

  const addJma = (data, fade) => {
    if (map.getSource(JMA_SRC)) return;
    map.addSource(JMA_SRC, { type: 'geojson', data });
    const color = ['match', ['get', 'int'], ...SHINDO_CLASSES.flatMap((c) => [c.key, c.color]), '#6B5A48'];
    const rank = ['match', ['get', 'int'], ...SHINDO_CLASSES.flatMap((c) => [c.key, c.rank]), 0];
    map.addLayer({
      id: 'world-quakefx-jma', type: 'circle', source: JMA_SRC,
      layout: { 'circle-sort-key': rank },
      paint: {
        'circle-radius': ['interpolate', ['linear'], ['zoom'], 4, ['+', 2, ['*', 0.6, rank]], 9, ['+', 5, ['*', 1.2, rank]]],
        'circle-color': color,
        'circle-opacity': fade ? 0 : 0.92,
        'circle-stroke-color': '#0B0907',
        'circle-stroke-width': 1,
        'circle-stroke-opacity': fade ? 0 : 0.9,
      },
    });
    if (hasGlyphs(map)) {
      map.addLayer({
        id: 'world-quakefx-jma-label', type: 'symbol', source: JMA_SRC,
        minzoom: 6.5,
        layout: {
          'text-field': ['get', 'label'], 'text-font': ['Noto Sans Regular'], 'text-size': 10,
          'symbol-sort-key': ['-', 0, rank], 'text-allow-overlap': false,
        },
        paint: { 'text-color': '#F1E7D6', 'text-halo-color': '#000', 'text-halo-width': 1.2 },
      });
    }
    if (fade) fadeIn('world-quakefx-jma', ['circle-opacity', 'circle-stroke-opacity'], 0.92, 700);
  };

  const redraw = () => {
    if (stopped) return;
    try {
      if (drawn.seq) addSeq(drawn.seq, false);
      if (drawn.shakemap) addShakemap(drawn.shakemap, false);
      if (drawn.jma) addJma(drawn.jma, false);
    } catch { /* style not ready */ }
  };
  map.on('style.load', redraw);

  const detailUrl = q.detailUrl && USGS_RE.test(q.detailUrl)
    ? q.detailUrl
    : `https://earthquake.usgs.gov/earthquakes/feed/v1.0/detail/${encodeURIComponent(q.id)}.geojson`;

  if (wantRecord) (async () => {
    const res = await fetchImpl(detailUrl, { signal: abort.signal });
    if (!res.ok) { emit({ recordPending: false }); tryFrame(); return; }
    const ev = await res.json();
    const products = ev?.properties?.products ?? {};
    const shakemap = products.shakemap?.[0];
    const mt = products['moment-tensor']?.[0] ?? products['focal-mechanism']?.[0];
    const np = (k) => Number(mt?.properties?.[`nodal-plane-1-${k}`]);
    const fault = mt && [np('strike'), np('dip'), np('rake')].every(Number.isFinite)
      ? { strike: np('strike'), dip: np('dip'), rake: np('rake') } : undefined;
    const contUrl = shakemap?.contents?.['download/cont_mmi.json']?.url;
    const maxMmi = Number(shakemap?.properties?.maxmmi);
    if (stopped) return;
    const drawable = !!contUrl && USGS_RE.test(contUrl);
    emit({
      recordPending: false,
      maxMmi: Number.isFinite(maxMmi) && maxMmi > 0 ? maxMmi : undefined,
      fault,
      shakemapPending: drawable,
      reviewed: ev?.properties?.status === 'reviewed',
      magType: ev?.properties?.magType,
      felt: Number(ev?.properties?.felt) || undefined,
      pagerAlert: ev?.properties?.alert || undefined,
    });
    if (!drawable) { tryFrame(); return; }

    const cont = await fetchImpl(contUrl, { signal: abort.signal }).then((r) => (r.ok ? r.json() : null)).catch(() => null);
    if (stopped) return;
    if (!cont?.features?.length) { emit({ shakemapPending: false }); tryFrame(); return; }
    drawn.shakemap = cont;
    addShakemap(cont, true);
    shakeBounds = boundsOf(cont);
    emit({ shakemap: true, shakemapPending: false, shakemapTop: topContour(cont) });
    tryFrame();
  })().catch(() => {
    if (!stopped) emit({ recordPending: false, shakemapPending: false });
  });

  if (wantSequence) (async () => {
    const radiusKm = aftershockRadiusKm(mag);
    const params = new URLSearchParams({
      format: 'geojson', starttime: new Date(q.time).toISOString(),
      latitude: q.lat.toFixed(4), longitude: q.lng.toFixed(4), maxradiuskm: String(radiusKm),
      minmagnitude: String(SEQUENCE_MIN_MAG), orderby: 'time-asc', limit: String(SEQUENCE_LIMIT),
    });
    const res = await fetchImpl(`https://earthquake.usgs.gov/fdsnws/event/1/query?${params}`, { signal: abort.signal });
    const j = res.status === 204 ? { features: [] } : res.ok ? await res.json() : null;
    if (stopped) return;
    if (!Array.isArray(j?.features)) { emit({ sequencePending: false }); return; }
    const events = j.features
      .map((f) => ({ id: f.id, t: Number(f.properties?.time), mag: Number(f.properties?.mag), lng: Number(f.geometry?.coordinates?.[0]), lat: Number(f.geometry?.coordinates?.[1]) }))
      .filter((e) => e.id !== q.id && [e.t, e.mag, e.lng, e.lat].every(Number.isFinite) && !(Math.abs(e.t - q.time) < 5000 && Math.abs(e.mag - mag) < 0.4))
      .map(({ t, mag: m, lng, lat }) => ({ t, mag: m, lng, lat }));
    const sequence = { radiusKm, minMag: SEQUENCE_MIN_MAG, events, capped: j.features.length >= SEQUENCE_LIMIT };
    if (events.length) {
      drawn.seq = { type: 'FeatureCollection', features: events.map((e) => ({ type: 'Feature', geometry: { type: 'Point', coordinates: [e.lng, e.lat] }, properties: { mag: e.mag } })) };
      addSeq(drawn.seq, true);
      if (events.length >= 3) seqBounds = boundsOf({ type: 'MultiPoint', coordinates: [[q.lng, q.lat], ...events.map((e) => [e.lng, e.lat])] });
    }
    emit({ sequence, sequencePending: false });
    tryFrame();
  })().catch(() => {
    if (!stopped) emit({ sequencePending: false });
  });

  if (wantJma) (async () => {
    const params = new URLSearchParams();
    if (q.eid) params.set('eid', q.eid);
    const jt = q.jmaTimeRaw ?? q.timeRaw;
    if (jt) params.set('at', typeof jt === 'number' || /^\d+$/.test(String(jt)) ? new Date(Number(jt) < 1e12 ? Number(jt) * 1000 : Number(jt)).toISOString() : String(jt));
    if (Number.isFinite(q.lat)) params.set('lat', String(q.lat));
    if (Number.isFinite(q.lng)) params.set('lon', String(q.lng));
    const res = await fetchImpl(apiUrl(`/api/world/dossier/jma-quake?${params}`), { signal: abort.signal });
    const j = res.ok ? await res.json() : null;
    if (stopped) return;
    if (!j?.event) { emit({ jmaPending: false, jmaError: j?.reason || (res.ok ? 'not found' : `HTTP ${res.status}`) }); return; }
    const stations = Array.isArray(j.stations) ? j.stations : [];
    const label = (s) => (SHINDO_CLASSES.find((c) => c.key === s.int)?.label ?? s.int ?? '');
    drawn.jma = {
      type: 'FeatureCollection',
      features: stations.map((s) => ({ type: 'Feature', geometry: { type: 'Point', coordinates: [s.lon, s.lat] }, properties: { int: String(s.int ?? ''), label: label(s), name: s.name } })),
    };
    if (stations.length) {
      addJma(drawn.jma, true);
      jmaBounds = stations.length >= 2 ? boundsOf(drawn.jma) : null;
    }
    const counts = {};
    for (const s of stations) counts[s.int] = (counts[s.int] || 0) + 1;
    emit({ jmaPending: false, jma: { event: j.event, stationCount: stations.length, counts } });
    tryFrame();
  })().catch(() => {
    if (!stopped) emit({ jmaPending: false, jmaError: 'unavailable' });
  });

  return {
    stop() {
      stopped = true;
      abort.abort();
      timers.forEach(clearTimeout);
      frames.forEach(cancelAnimationFrame);
      marker?.remove();
      map.off('style.load', redraw);
      try { map.getCanvasContainer().classList.remove('world-shake'); } catch { /* gone */ }
      try { clearFx(map); } catch { /* map already gone */ }
    },
  };
}
