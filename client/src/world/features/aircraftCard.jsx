// Map feature "aircraftCard" — mounted by FeatureHost with { map, mapReady, layers, layerData }.
//
// Clicking an aircraft (layers flightAdsb / unified-flights, or any feature carrying an ICAO hex) opens a card
// in place of MapPopup. The card follows the aircraft live: a fresh fix every
// ten seconds from /api/world/aviation/live, moved on between fixes from its
// ground speed and track, with a highlight marker that glides from fix to fix.
// It shows who the airframe is (/aircraft), where it is booked from and to
// (/route, drawn as origin -> aircraft -> destination), the type's family and
// size (lookupAircraftModel), and the ground below it.
//
// Ported from OSIRIS src/components/AircraftCard.tsx, src/lib/aircraft-live.ts
// and src/components/CardBits.tsx (MIT).
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import maplibregl from '../../utils/maplibre.js';
import apiUrl from '../../utils/apiUrl.js';
import {
  createGlider, fixFromFeature, isAircraftFeature, isHex, readLiveFix, routeLines, routeProgress,
} from '../interactions/aircraftLive.js';
import { CardShell, Field, LiveBadge, compass, useCardSlot } from '../interactions/cardBits.jsx';
import { Button, Pill, SectionLabel } from '../../components/ui/kit.jsx';
import ViewBelow from '../interactions/ViewBelow.jsx';
import { ensureInteractionStyles } from '../interactions/styles.js';

const POLL_MS = 10_000;
const BUSY_MS = 15_000;
const NONE_MS = 30_000;
const LIVE_WITHIN_S = 60;
const ACCENT = '#00f0ff';
const ROUTE_SRC = 'world-aircard-route';
const ROUTE_LAYERS = ['world-aircard-route-ahead', 'world-aircard-route-flown'];
const EMERGENCY = { 7500: 'HIJACK', 7600: 'RADIO FAILURE', 7700: 'EMERGENCY' };

// The aviation builder's type table, if it has landed: loaded lazily so the build works without it.
const MODEL_MODULES = import.meta.glob('../aviation/aircraftModels.js');
let modelLookupPromise = null;
function loadModelLookup() {
  if (!modelLookupPromise) {
    const loader = Object.values(MODEL_MODULES)[0];
    modelLookupPromise = loader
      ? loader().then((m) => (typeof m.lookupAircraftModel === 'function' ? m.lookupAircraftModel : null)).catch(() => null)
      : Promise.resolve(null);
  }
  return modelLookupPromise;
}

async function getJson(url, signal) {
  const r = await fetch(apiUrl(url), { signal });
  if (!r.ok) { const err = new Error(`HTTP ${r.status}`); err.status = r.status; throw err; }
  return r.json();
}

function ago(s) {
  if (!Number.isFinite(s)) return 'AGE UNKNOWN';
  if (s < 90) return `${Math.round(s)} S AGO`;
  if (s < 5400) return `${Math.round(s / 60)} MIN AGO`;
  return `${Math.round(s / 3600)} H AGO`;
}

function planeMarker() {
  const el = document.createElement('div');
  el.className = 'world-ac-marker';
  el.style.position = 'relative';
  el.innerHTML = '<span class="halo"></span><svg viewBox="0 0 24 24"><path fill="#00f0ff" stroke="#001a1c" stroke-width="0.8" d="M12 2c.8 0 1.3.9 1.3 2v5.2l7.7 4.4v2l-7.7-2.3v4.9l2.2 1.6v1.6L12 20.6l-3.5.8v-1.6l2.2-1.6v-4.9L3 15.6v-2l7.7-4.4V4c0-1.1.5-2 1.3-2z"/></svg>';
  return el;
}

function AircraftCardView({ map, sel, onClose }) {
  const first = useMemo(() => fixFromFeature(sel.props, sel.coords, { dataAt: sel.dataAt }), [sel]);
  const hex = first.hex;
  // One glider per card (the card is keyed by the selection).
  const [glider] = useState(() => createGlider(first));
  const [fix, setFix] = useState(first);
  const [missingFix, setMissing] = useState(false);
  const missing = missingFix || !isHex(hex);
  const [now, setNow] = useState(() => Date.now());
  const [identityState, setIdentity] = useState(null); // null loading | 'none' | object
  const identity = isHex(hex) ? identityState : 'none';
  const [routeState, setRoute] = useState(null); // null loading | 'none' | object
  const [modelState, setModel] = useState(null);
  const [follow, setFollow] = useState(false);
  // Per-request status, shown in the card: what each lookup actually answered.
  const [status, setStatus] = useState({ live: 'pending', aircraft: 'pending', route: 'pending' });
  const note = useCallback((k, v) => setStatus((st) => (st[k] === v ? st : { ...st, [k]: v })), []);

  // A fresh fix every ten seconds while the card is open; back off when busy.
  useEffect(() => {
    if (!isHex(hex)) return undefined;
    let gone = false;
    let timer;
    const ctrl = new AbortController();
    const ask = async () => {
      let wait = POLL_MS;
      if (!document.hidden) {
        try {
          const r = await fetch(apiUrl(`/api/world/aviation/live?hex=${encodeURIComponent(hex)}`), { signal: ctrl.signal });
          if (r.status === 503) { wait = BUSY_MS; if (!gone) note('live', 'busy (503)'); }
          else if (!r.ok) { wait = NONE_MS; if (!gone) { setMissing(true); note('live', r.status === 404 ? 'no position (404)' : `unavailable (HTTP ${r.status})`); } }
          else {
            const next = readLiveFix(await r.json());
            if (!gone) note('live', next ? 'ok' : 'unreadable answer');
            if (next && !gone && glider.setFix(next)) { setFix(glider.fix); setMissing(false); }
          }
        } catch (e) { wait = BUSY_MS; if (!gone && e.name !== 'AbortError') note('live', 'network error'); }
      }
      if (!gone) timer = setTimeout(ask, wait);
    };
    ask();
    return () => { gone = true; clearTimeout(timer); ctrl.abort(); };
  }, [hex, glider, note]);

  useEffect(() => { const t = setInterval(() => setNow(Date.now()), 1000); return () => clearInterval(t); }, []);

  // Who it is.
  useEffect(() => {
    if (!isHex(hex)) return undefined;
    const ctrl = new AbortController();
    getJson(`/api/world/aviation/aircraft?hex=${encodeURIComponent(hex)}`, ctrl.signal)
      .then((d) => { setIdentity(d && !d.error ? d : 'none'); note('aircraft', d && !d.error ? 'ok' : 'empty answer'); })
      .catch((e) => {
        if (e.name === 'AbortError') return;
        setIdentity('none');
        note('aircraft', e.status === 404 ? 'not in registry (404)' : `unavailable (${e.message})`);
      });
    return () => ctrl.abort();
  }, [hex, note]);

  // Where it is booked from and to.
  const callsign = (first.callsign || '').replace(/\s+/g, '');
  useEffect(() => {
    if (!callsign) return undefined;
    const ctrl = new AbortController();
    getJson(`/api/world/aviation/route?callsign=${encodeURIComponent(callsign)}`, ctrl.signal)
      .then((d) => {
        const found = d && (d.origin || d.destination);
        setRoute(found ? d : 'none');
        note('route', found ? 'ok' : 'no route on file');
      })
      .catch((e) => {
        if (e.name === 'AbortError') return;
        setRoute('none');
        note('route', `unavailable (${e.message})`);
      });
    return () => ctrl.abort();
  }, [callsign, note]);
  const route = callsign ? routeState : 'none';

  const typeCode = fix.typeCode || (identity && identity !== 'none' ? identity.type_code : null) || null;
  const model = typeCode ? modelState : null;
  useEffect(() => {
    let gone = false;
    if (!typeCode) return undefined;
    loadModelLookup().then((fn) => { if (!gone) setModel(fn ? (fn(typeCode) || null) : null); });
    return () => { gone = true; };
  }, [typeCode]);

  // The highlight marker, moved every frame-ish from the glider.
  useEffect(() => {
    ensureInteractionStyles();
    const el = planeMarker();
    const p0 = glider.positionAt(Date.now());
    const marker = new maplibregl.Marker({ element: el, anchor: 'center', rotationAlignment: 'map' })
      .setLngLat([p0.lng, p0.lat]).addTo(map);
    let raf = 0;
    let last = 0;
    const step = (t) => {
      if (t - last > 80) {
        last = t;
        const p = glider.positionAt(Date.now());
        marker.setLngLat([p.lng, p.lat]);
        marker.setRotation(Number.isFinite(p.trackDeg) ? p.trackDeg : 0);
      }
      raf = requestAnimationFrame(step);
    };
    raf = requestAnimationFrame(step);
    return () => { cancelAnimationFrame(raf); marker.remove(); };
  }, [map, glider]);

  // Follow: keep the map centred on the aircraft while the toggle is on.
  useEffect(() => {
    if (!follow) return undefined;
    const centre = () => {
      const p = glider.positionAt(Date.now());
      if (Number.isFinite(p.lat) && Number.isFinite(p.lng)) map.easeTo({ center: [p.lng, p.lat], duration: 900 });
    };
    centre();
    const t = setInterval(centre, 1000);
    // A drag by the reader ends following, as on any follow-cam.
    const stop = (e) => { if (e.originalEvent) setFollow(false); };
    map.on('dragstart', stop);
    return () => { clearInterval(t); map.off('dragstart', stop); };
  }, [follow, map, glider]);

  const s = glider.positionAt(now);
  const routeObj = route && route !== 'none' ? route : null;

  // The route line origin -> aircraft -> destination, redrawn each second and after a basemap change.
  const lineData = useMemo(
    () => (routeObj ? routeLines(routeObj.origin, s, routeObj.destination) : null),
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [routeObj, now],
  );
  useEffect(() => {
    const draw = () => {
      const data = lineData;
      if (!data?.features?.length) return;
      try {
        const src = map.getSource(ROUTE_SRC);
        if (src) { src.setData(data); return; }
        map.addSource(ROUTE_SRC, { type: 'geojson', data });
        map.addLayer({ id: 'world-aircard-route-flown', type: 'line', source: ROUTE_SRC, filter: ['==', ['get', 'leg'], 'flown'], paint: { 'line-color': ACCENT, 'line-width': 1.6, 'line-opacity': 0.75 } });
        map.addLayer({ id: 'world-aircard-route-ahead', type: 'line', source: ROUTE_SRC, filter: ['==', ['get', 'leg'], 'ahead'], paint: { 'line-color': ACCENT, 'line-width': 1.4, 'line-opacity': 0.6, 'line-dasharray': [2, 2] } });
      } catch { /* style loading */ }
    };
    draw();
    map.on('style.load', draw);
    return () => { map.off('style.load', draw); };
  }, [map, lineData]);
  useEffect(() => () => {
    try {
      for (const id of ROUTE_LAYERS) if (map.getLayer(id)) map.removeLayer(id);
      if (map.getSource(ROUTE_SRC)) map.removeSource(ROUTE_SRC);
    } catch { /* map gone */ }
  }, [map]);

  const id = identity && identity !== 'none' ? identity : null;
  const live = fix.source !== 'feed' && s.ageS <= LIVE_WITHIN_S;
  const reg = fix.registration || id?.registration || null;
  const title = first.callsign || reg || hex.toUpperCase() || 'Aircraft';
  const modelText = id ? [id.manufacturer, id.model].filter(Boolean).join(' ') : null;
  const squawk = fix.squawk;
  const emergency = squawk ? EMERGENCY[squawk] : undefined;
  const altKm = Math.max(0.3, ((s.altFt ?? 0) * 0.3048) / 1000);
  const vr = s.vertRateFpm;
  const progress = routeObj ? routeProgress(routeObj.origin, s, routeObj.destination) : null;
  const end = (p, fallback) => (p ? (p.iata || p.icao || p.name) : fallback) || '—';

  return (
    <CardShell
      title={title}
      subtitle={identity === null ? 'IDENTIFYING AIRFRAME…' : (modelText || model?.name || (status.aircraft.startsWith('unavailable') ? 'Registry lookup unavailable' : 'Airframe not in registry'))}
      icon="✈"
      accent={ACCENT}
      onClose={onClose}
      label={`Aircraft ${title}`}
      badge={<LiveBadge live={live} accent={ACCENT} text={fix.source !== 'feed' ? `SEEN ${ago(s.ageS)}` : missing ? 'NO LIVE POSITION' : 'LOCATING…'} />}
    >
      <div className="flex items-center gap-1.5 border-t border-osint-border px-2.5 py-1.5">
        <Button size="sm" variant={follow ? 'cyan' : 'secondary'} onClick={() => setFollow((f) => !f)} aria-pressed={follow}
          title="Keep the map centred on this aircraft (a drag stops it)">
          {follow ? 'Following' : 'Follow'}
        </Button>
        <div className="ml-auto flex flex-wrap justify-end gap-1">
          {Object.entries(status).map(([k, v]) => (
            <Pill key={k} tone={v === 'ok' ? 'success' : v === 'pending' ? 'neutral' : /unavailable|network|busy/.test(v) ? 'danger' : 'warning'} title={'/api/world/aviation/' + `${k}: ${v}`}>
              {k} · {v}
            </Pill>
          ))}
        </div>
      </div>

      <ViewBelow lat={s.lat} lng={s.lng} altKm={altKm} headingDeg={s.onGround ? null : s.trackDeg} accent={ACCENT} />

      {id?.photo_url && (
        <div className="border-t border-white/5 px-2.5 py-2">
          <img src={id.photo_url} alt={`Photo of ${reg || hex}`} className="max-h-32 w-full rounded object-cover" loading="lazy" referrerPolicy="no-referrer" />
        </div>
      )}

      <div className="grid grid-cols-2 gap-x-2.5 gap-y-2 border-t border-white/5 px-2.5 py-2.5">
        <Field label="ALTITUDE" value={s.onGround ? 'On ground' : s.altFt === null ? '—' : `${Math.round(s.altFt).toLocaleString()} ft`} sub={!s.onGround && s.altFt !== null ? `${Math.round(s.altFt * 0.3048).toLocaleString()} m` : undefined} color={ACCENT} />
        <Field label="SPEED" value={s.gsKt === null ? '—' : `${Math.round(s.gsKt)} kt`} sub={s.gsKt === null ? undefined : `${Math.round(s.gsKt * 1.852).toLocaleString()} km/h`} color={ACCENT} />
        <Field label="HEADING" value={s.trackDeg === null ? '—' : `${Math.round(s.trackDeg)}° ${compass(s.trackDeg)}`} />
        <Field label="VERTICAL" value={vr === null ? '—' : Math.abs(vr) < 100 ? 'Level' : `${vr > 0 ? '↑' : '↓'} ${Math.abs(Math.round(vr)).toLocaleString()} ft/min`} />
        <Field label="LATITUDE" value={`${s.lat.toFixed(3)}°`} />
        <Field label="LONGITUDE" value={`${s.lng.toFixed(3)}°`} />
        <Field label="TYPE" value={typeCode || '—'} sub={model ? `${model.family || ''}${model.length_m ? ` · ${Math.round(model.length_m)} m long` : ''}${model.span_m ? ` · ${Math.round(model.span_m)} m span` : ''}` : undefined} color={ACCENT} />
        <Field label="REGISTRATION" value={reg || '—'} />
        <Field label="OWNER / OPERATOR" value={id?.owner || sel.props?.airline || '—'} sub={id?.country || undefined} wide />
        <Field label="SQUAWK" value={squawk ? (emergency ? `${squawk} ${emergency}` : squawk) : '—'} color={emergency ? '#FF3B30' : undefined} />
        <Field label="ICAO24" value={hex ? hex.toUpperCase() : '—'} sub={fix.military ? 'MILITARY' : undefined} />
      </div>

      {(routeObj || first.feedOrigin || first.feedDestination) && (
        <div className="border-t border-white/5 px-2.5 py-2 font-mono">
          <div className="flex items-end justify-between gap-2">
            <div className="min-w-0">
              <SectionLabel>From</SectionLabel>
              <div className="truncate text-[12px] font-bold text-osint-text">{end(routeObj?.origin, first.feedOrigin)} <span className="text-[9px] font-normal text-osint-muted">{routeObj?.origin?.city || ''}</span></div>
            </div>
            <div className="min-w-0 text-right">
              <SectionLabel className="justify-end">To</SectionLabel>
              <div className="truncate text-[12px] font-bold text-osint-text">{end(routeObj?.destination, first.feedDestination)} <span className="text-[9px] font-normal text-osint-muted">{routeObj?.destination?.city || ''}</span></div>
            </div>
          </div>
          {progress !== null && (
            <>
              <div className="my-1.5 h-[2px] rounded bg-white/10"><div className="h-full rounded" style={{ width: `${Math.round(progress * 100)}%`, background: ACCENT }} /></div>
              <div className="text-center text-[9px] text-osint-muted">{Math.round(progress * 100)}% OF GREAT-CIRCLE DISTANCE</div>
            </>
          )}
          {!routeObj && <div className="mt-1 text-[8px] text-osint-muted">{route === null ? 'LOOKING UP ROUTE…' : 'ROUTE FROM FEED (NOT VERIFIED)'}</div>}
        </div>
      )}

      <div className="flex border-t border-white/5 text-[8px] font-mono tracking-[0.14em]">
        {[
          ['ADS-B EXCHANGE', hex ? `https://globe.adsbexchange.com/?icao=${encodeURIComponent(hex)}` : null],
          ['FLIGHTAWARE', callsign ? `https://www.flightaware.com/live/flight/${encodeURIComponent(callsign)}` : null],
        ].filter(([, href]) => href).map(([text, href]) => (
          <a key={text} href={href} target="_blank" rel="noopener noreferrer" className="flex flex-1 items-center justify-center gap-1 py-2 text-osint-muted transition-colors hover:bg-osint-panel hover:text-white">
            {text} ↗
          </a>
        ))}
      </div>
    </CardShell>
  );
}

export default function AircraftCardFeature({ map, mapReady, layerData }) {
  const [sel, setSel] = useState(null);
  const dataRef = useRef(layerData);
  useEffect(() => { dataRef.current = layerData; });
  const close = useCallback(() => setSel(null), []);

  useEffect(() => {
    if (!map || !mapReady) return undefined;
    const onClick = (e) => {
      const { feature, layerType, lngLat } = e.detail || {};
      if (!feature || !isAircraftFeature(feature.properties, layerType)) return;
      e.preventDefault();
      const coords = feature.geometry?.type === 'Point' ? feature.geometry.coordinates : lngLat;
      const fetched = Date.parse(dataRef.current?.[layerType]?._meta?.fetchedAt ?? '');
      setSel({
        key: `${layerType}:${feature.properties?.hex ?? feature.properties?.icao24 ?? ''}:${Date.now()}`,
        layerType,
        props: { ...(feature.properties || {}) },
        coords,
        dataAt: Number.isFinite(fetched) ? fetched : null,
      });
    };
    window.addEventListener('japanosint:featureclick', onClick);
    return () => window.removeEventListener('japanosint:featureclick', onClick);
  }, [map, mapReady]);

  useCardSlot('aircraftCard', !!sel, close);

  if (!sel || !map) return null;
  return <AircraftCardView key={sel.key} map={map} sel={sel} onClose={close} />;
}
