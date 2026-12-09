// Map feature "regionDossier" — mounted by FeatureHost with { map, mapReady, layers, layerData }.
//
// Double right-click anywhere (two within 400 ms) opens a side panel about that
// point: nearest named place and its country's facts, the prefecture and
// municipality when in Japan, and the nearest items the server already has
// cached (shelters, hospitals, police, cameras, quakes, nuclear facilities,
// fires, GDACS alerts), each with its distance and a fly-to button.
// Served by GET /api/world/dossier?lat=&lon= (server/src/world/dossier).
//
// Ported from OSIRIS src/components/OsirisMap.tsx (double right-click) and
// src/app/api/region-dossier/route.ts (MIT).
import { useCallback, useEffect, useRef, useState } from 'react';
import maplibregl from '../../utils/maplibre.js';
import apiUrl from '../../utils/apiUrl.js';
import { CardShell, flyTo, useCardSlot } from '../interactions/cardBits.jsx';
import {
  countryRows, createDoubleRightDetector, formatCoord, formatDistance, formatPopulation, rowDetail,
} from '../interactions/dossier.js';
import { ensureInteractionStyles } from '../interactions/styles.js';
import { Button, ErrorNotice, LoadingState, Pill, SectionLabel } from '../../components/ui/kit.jsx';

const ACCENT = '#00f0ff';

function pinMarker(map, lngLat) {
  ensureInteractionStyles();
  const el = document.createElement('div');
  el.className = 'world-ripple';
  el.style.setProperty('--world-ripple-size', '70px');
  el.style.setProperty('--world-ripple-color', ACCENT);
  el.innerHTML = '<i></i><i></i><i></i>';
  return new maplibregl.Marker({ element: el, anchor: 'center' }).setLngLat(lngLat).addTo(map);
}

function Section({ title, children, note }) {
  return (
    <div className="border-t border-osint-border px-2.5 py-2">
      <SectionLabel className="mb-1" right={note}>{title}</SectionLabel>
      {children}
    </div>
  );
}

function ItemRow({ item }) {
  // Engine rows (core/worldapi.c) are { uid, source_id, title, record_type,
  // lat, lon, distance_km, published_at, link }; the OSIRIS shape is
  // { name, props, ... }. Read either.
  const name = item.name ?? item.title ?? item.uid ?? 'Unnamed';
  const detail = rowDetail(item.props ?? { ...item, time: item.published_at, type: item.record_type });
  return (
    <div className="flex items-center gap-2 py-[3px]">
      <div className="min-w-0 flex-1">
        <div className="truncate text-[11px] text-osint-text" title={name}>{name}</div>
        {detail && <div className="truncate text-[9px] font-mono text-osint-muted">{detail}</div>}
      </div>
      <span className="flex-shrink-0 text-[10px] font-mono tabular-nums text-neon-cyan/80">{formatDistance(item.distance_km)}</span>
      <button
        onClick={() => flyTo(item.lat, item.lon, 15)}
        className="flex-shrink-0 rounded border border-osint-border px-1 text-[10px] text-osint-muted hover:border-accent/40 hover:text-accent"
        title="Fly to"
        aria-label={`Fly to ${name}`}
      >
        ⌖
      </button>
    </div>
  );
}

function DossierPanel({ point, onClose }) {
  const [state, setState] = useState({ loading: true, data: null, error: null, status: null });
  const [raw, setRaw] = useState(false);

  useEffect(() => {
    // The panel is keyed by the point, so it starts in the loading state.
    const ctrl = new AbortController();
    fetch(apiUrl(`/api/world/dossier?lat=${point.lat.toFixed(5)}&lon=${point.lon.toFixed(5)}`), { signal: ctrl.signal })
      .then(async (r) => {
        const body = await r.json().catch(() => null);
        if (!r.ok) {
          const e = new Error(r.status === 404 ? 'the engine has no /api/world/dossier route (404)' : (body?.error || `HTTP ${r.status}`));
          e.status = r.status;
          throw e;
        }
        setState({ loading: false, data: body, error: null, status: r.status });
      })
      .catch((e) => { if (e.name !== 'AbortError') setState({ loading: false, data: null, error: e, status: e.status ?? null }); });
    return () => ctrl.abort();
  }, [point]);

  const d = state.data;
  const place = d?.place;
  const jp = d?.japan;
  const facts = countryRows(d?.country);
  const title = [
    jp?.municipality?.name || place?.name,
    jp?.prefecture?.en ? `${jp.prefecture.en}${jp.prefecture.ja ? ` (${jp.prefecture.ja})` : ''}` : place?.admin1,
    place?.country || (jp ? 'Japan' : null),
  ].filter(Boolean);
  // Engine sections: { layer, name, total, returned, items } (present only
  // where the layer has rows). OSIRIS sections: { id, title, available, maxKm, items }.
  const sections = (d?.sections || [])
    .map((s) => ({
      ...s,
      id: s.id ?? s.layer,
      title: s.title ?? s.name ?? s.layer ?? 'Section',
      available: s.available ?? true,
      items: Array.isArray(s.items) ? s.items : [],
    }))
    .filter((s) => s.available || s.scope === 'japan');

  return (
    <CardShell
      title={state.loading ? 'Region dossier' : (title[0] || 'Open water / unnamed')}
      subtitle={formatCoord(point.lat, point.lon)}
      icon="◎"
      accent={ACCENT}
      onClose={onClose}
      label="Region dossier"
      width="w-[330px]"
    >
      {state.loading && <LoadingState label="Compiling dossier…" className="py-3" />}
      {state.error && <ErrorNotice error={state.error} title="Dossier unavailable" className="mx-2.5 my-2" />}

      {d && (
        <>
          <Section title="Location">
            {title.length > 1 && <div className="text-[11px] text-osint-text">{title.slice(1).join(', ')}</div>}
            {jp?.locality && <div className="text-[10px] text-osint-muted">{jp.locality}</div>}
            {jp?.municipality?.code && <div className="text-[9px] font-mono text-osint-muted">JIS {jp.municipality.code}{jp.geocoder ? ' · GSI' : ''}</div>}
            {place && (
              <div className="mt-1 flex items-center gap-2 text-[10px] text-osint-muted">
                <span className="min-w-0 flex-1 truncate">
                  Nearest place: <span className="text-osint-text">{place.name}</span>
                  {formatPopulation(place.population) ? ` · pop ${formatPopulation(place.population)}` : ''}
                </span>
                {Number.isFinite(place.distance_km) && <span className="font-mono text-neon-cyan/80">{formatDistance(place.distance_km)}</span>}
                {Number.isFinite(place.lat) && (
                  <button onClick={() => flyTo(place.lat, place.lon, 11)} className="rounded border border-osint-border px-1 text-osint-muted hover:text-accent" aria-label="Fly to place">⌖</button>
                )}
              </div>
            )}
            {!place && !jp && <div className="text-[10px] text-osint-muted">No named place nearby.</div>}
            {jp?.geocoderError && <div className="text-[9px] text-osint-muted">GSI reverse geocoder unavailable.</div>}
          </Section>

          {facts.length > 0 && (
            <Section title={`Country${place?.country ? ` · ${place.country}` : ''}`}>
              {(d.country?.flag_url || d.country?.flag) && (
                <img src={d.country.flag_url || d.country.flag} alt="" className="mb-1 h-4 rounded-sm" referrerPolicy="no-referrer" />
              )}
              <div className="grid grid-cols-[auto_1fr] gap-x-2 gap-y-[2px] text-[10px]">
                {facts.map(([k, v]) => (
                  <div key={k} className="contents">
                    <span className="text-osint-muted">{k}</span>
                    <span className="truncate text-osint-text" title={v}>{v}</span>
                  </div>
                ))}
              </div>
            </Section>
          )}

          {sections.map((s) => (
            <Section
              key={s.id}
              title={s.title}
              note={!s.available ? <Pill tone="neutral">not cached yet</Pill>
                : Number.isFinite(s.total) && Number.isFinite(s.returned)
                  ? <Pill tone={s.returned < s.total ? 'warning' : 'success'} title="nearest shown of all within the radius">{s.returned} of {s.total}</Pill>
                  : <Pill tone="success" title={s.fetchedAt ? `cached ${s.fetchedAt}` : undefined}>≤ {formatDistance(s.maxKm)}</Pill>}
            >
              {s.items.length
                ? s.items.map((it, i) => <ItemRow key={`${s.id}-${i}`} item={it} />)
                : <div className="text-[10px] text-osint-muted">{s.available ? 'None within range.' : 'Turn the layer on to load it.'}</div>}
            </Section>
          ))}

          {(d.scan_truncated || d.note) && (
            <div className="border-t border-osint-border px-2.5 py-1.5 text-[10px] text-accent">{d.note || 'The scan was bounded; farther rows were not read.'}</div>
          )}

          <div className="border-t border-osint-border px-2.5 py-1.5">
            <Button size="sm" variant="ghost" onClick={() => setRaw((v) => !v)} aria-expanded={raw}>
              {raw ? 'Hide raw response' : 'Raw response'}
            </Button>
            {raw && (
              <pre className="mt-1 max-h-48 overflow-auto rounded border border-osint-border bg-osint-bg p-1.5 text-[9px] leading-snug text-osint-muted">
                {JSON.stringify(d, null, 2)}
              </pre>
            )}
          </div>

          {d.attribution?.length > 0 && (
            <div className="border-t border-white/5 px-2.5 py-1.5 text-[8px] leading-snug text-osint-muted">{d.attribution.join(' · ')}</div>
          )}
        </>
      )}
    </CardShell>
  );
}

export default function RegionDossierFeature({ map, mapReady }) {
  const [point, setPoint] = useState(null);
  const markerRef = useRef(null);
  const close = useCallback(() => setPoint(null), []);

  useEffect(() => {
    if (!map || !mapReady) return undefined;
    const feed = createDoubleRightDetector();
    const onContext = (e) => {
      e.preventDefault?.();
      const touch = e.originalEvent?.pointerType === 'touch';
      if (feed({ at: performance.now(), x: e.point.x, y: e.point.y, touch })) {
        setPoint({ lat: e.lngLat.lat, lon: e.lngLat.lng, at: Date.now() });
      }
    };
    map.on('contextmenu', onContext);
    return () => map.off('contextmenu', onContext);
  }, [map, mapReady]);

  useEffect(() => {
    markerRef.current?.remove();
    markerRef.current = null;
    if (point && map) markerRef.current = pinMarker(map, [point.lon, point.lat]);
    return () => { markerRef.current?.remove(); markerRef.current = null; };
  }, [map, point]);

  useCardSlot('regionDossier', !!point, close);

  if (!point) return null;
  return <DossierPanel key={point.at} point={point} onClose={close} />;
}
