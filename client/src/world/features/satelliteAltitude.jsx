// Map feature "satelliteAltitude" — mounted by FeatureHost with { map, mapReady, layers, layerData }.
//
// While the satellite-orbits layer is visible, its satellites are drawn at
// their real altitude by a deck.gl overlay of our own (positions [lng, lat,
// alt_m] propagated from each feature's TLE with satellite.js every second),
// each with a thin line down to the point beneath it. True scale is huge, so a
// vertical-scale control picks how heights are drawn (OSIRIS's compressed band
// by default). Clicking a satellite — up in the air, or its ground dot —
// opens a card with its orbit and the view below it.
//
// Ported from OSIRIS src/lib/satellite-layer.ts, src/lib/satellite-view.ts,
// src/components/SatelliteCard.tsx and src/components/ViewBelow.tsx (MIT).
// OSIRIS draws with a custom WebGL layer on MapLibre 5's globe; MapLibre 4 here
// has no globe, so this uses a non-interleaved deck.gl MapboxOverlay instead.
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { MapboxOverlay } from '@deck.gl/mapbox';
import { LineLayer, ScatterplotLayer } from '@deck.gl/layers';
import { satelliteColor } from '../../utils/satelliteColor.js';
import { useSatellitePositions } from '../../hooks/useSatelliteTracks.js';
import {
  SCALE_MODES, displayAltitudeM, hexToRgb, isSatelliteFeature, satrecFromTle,
} from '../interactions/satelliteMath.js';
import SatelliteCard from '../interactions/SatelliteCard.jsx';
import { Button, Card, SectionLabel, Select } from '../../components/ui/kit.jsx';
import { useCardSlot } from '../interactions/cardBits.jsx';

// The server layer that carries the satellite-tracking source (core/layers.def).
const LAYER_KEY = 'satellite-orbits';
const TICK_MS = 1000;
const SCALE_STORE = 'world:satelliteAltitude:scale';

function readScale() {
  try { const v = localStorage.getItem(SCALE_STORE); return SCALE_MODES.some((m) => m.id === v) ? v : 'compressed'; } catch { return 'compressed'; }
}

function buildSats(fc) {
  const out = [];
  for (const f of fc?.features || []) {
    const p = f?.properties || {};
    const rec = satrecFromTle(p.tle_line1, p.tle_line2);
    if (!rec) continue;
    const color = satelliteColor(p.norad_id);
    out.push({
      id: String(p.norad_id ?? p.id ?? out.length),
      norad: p.norad_id ?? null,
      name: p.name ?? null,
      category: p.category ?? null,
      inclination: Number(p.inclination_deg),
      color,
      rgb: hexToRgb(color),
      rec,
      lat: f.geometry?.coordinates?.[1],
      lng: f.geometry?.coordinates?.[0],
      altKm: Number(p.altitude_km),
    });
  }
  return out;
}

function satFromFeature(feature) {
  return buildSats({ features: [feature] })[0] ?? null;
}

export default function SatelliteAltitudeFeature({ map, mapReady, layers, layerData }) {
  const visible = !!layers?.[LAYER_KEY]?.visible;
  const fc = layerData?.[LAYER_KEY];
  const sats = useMemo(() => (visible ? buildSats(fc) : []), [visible, fc]);
  const [scale, setScale] = useState(readScale);
  const [selected, setSelected] = useState(null); // sat object
  const overlayRef = useRef(null);
  const close = useCallback(() => setSelected(null), []);

  useEffect(() => { try { localStorage.setItem(SCALE_STORE, scale); } catch { /* private mode */ } }, [scale]);

  // One overlay, present only while the layer is visible.
  useEffect(() => {
    if (!map || !mapReady || !visible) return undefined;
    const overlay = new MapboxOverlay({ interleaved: false, layers: [] });
    try { map.addControl(overlay); } catch { return undefined; }
    overlayRef.current = overlay;
    return () => {
      overlayRef.current = null;
      try { map.removeControl(overlay); } catch { /* map gone */ }
    };
  }, [map, mapReady, visible]);

  // Positions now, every second (SGP4 in hooks/useSatelliteTracks), lifted to the chosen scale.
  const live = useSatellitePositions(sats, { active: visible, tickMs: TICK_MS });
  const points = useMemo(() => live.map((p) => ({ ...p, z: displayAltitudeM(p.altKm, scale) })), [live, scale]);

  const selectedId = selected?.id ?? null;
  useEffect(() => {
    const overlay = overlayRef.current;
    if (!overlay) return;
    const drawn = points.filter((p) => p.z > 0);
    overlay.setProps({
      layers: [
        new LineLayer({
          id: 'world-satalt-drop',
          data: drawn,
          getSourcePosition: (d) => [d.lng, d.lat, 0],
          getTargetPosition: (d) => [d.lng, d.lat, d.z],
          getColor: (d) => [...d.sat.rgb, d.sat.id === selectedId ? 220 : 90],
          getWidth: (d) => (d.sat.id === selectedId ? 1.6 : 0.8),
          widthUnits: 'pixels',
          updateTriggers: { getColor: selectedId, getWidth: selectedId },
        }),
        new ScatterplotLayer({
          id: 'world-satalt-sats',
          data: points,
          pickable: true,
          getPosition: (d) => [d.lng, d.lat, d.z],
          getFillColor: (d) => [...d.sat.rgb, 235],
          getLineColor: (d) => (d.sat.id === selectedId ? [255, 255, 255, 255] : [10, 10, 14, 200]),
          stroked: true,
          lineWidthUnits: 'pixels',
          getLineWidth: (d) => (d.sat.id === selectedId ? 2 : 1),
          radiusUnits: 'pixels',
          getRadius: (d) => (d.sat.id === selectedId ? 9 : /ISS|ZARYA|TIANGONG|CSS/i.test(d.sat.name || '') ? 6 : 4),
          updateTriggers: { getLineColor: selectedId, getLineWidth: selectedId, getRadius: selectedId },
          onClick: (info) => { if (info.object) setSelected(info.object.sat); return true; },
        }),
      ],
    });
  }, [points, selectedId]);

  // The ground dot of a satellite (MapView's own layer) opens the same card.
  useEffect(() => {
    if (!map || !mapReady) return undefined;
    const onClick = (e) => {
      const { feature, layerType } = e.detail || {};
      if (!feature || !isSatelliteFeature(feature.properties, layerType)) return;
      const sat = satFromFeature(feature);
      if (!sat) return; // no TLE: leave it to MapPopup
      e.preventDefault();
      setSelected(sat);
    };
    window.addEventListener('japanosint:featureclick', onClick);
    return () => window.removeEventListener('japanosint:featureclick', onClick);
  }, [map, mapReady]);

  useCardSlot('satelliteAltitude', !!selected, close);

  const pitched = map && mapReady ? map.getPitch() > 5 : false;
  return (
    <>
      {visible && sats.length > 0 && (
        <Card padded={false} className="pointer-events-auto absolute bottom-10 right-3 z-[25] w-[210px] bg-osint-surface/90 px-2 py-1.5 backdrop-blur-sm">
          <SectionLabel className="mb-1" right={<span className="font-mono text-[10px] text-osint-muted" title="satellites SGP4 could place now">{points.length}/{sats.length}</span>}>
            Sat altitude
          </SectionLabel>
          <Select
            value={scale}
            onChange={(e) => setScale(e.target.value)}
            className="w-full text-[11px]"
            aria-label="Vertical scale for satellites"
          >
            {SCALE_MODES.map((m) => <option key={m.id} value={m.id}>{m.label}</option>)}
          </Select>
          {!pitched && (
            <Button size="sm" variant="cyan" className="mt-1 w-full" onClick={() => map.easeTo({ pitch: 55, duration: 800 })}
              title="Heights only show when the map is tilted">
              Tilt map to see height
            </Button>
          )}
        </Card>
      )}
      {selected && <SatelliteCard key={selected.id} sat={selected} onClose={close} />}
    </>
  );
}
