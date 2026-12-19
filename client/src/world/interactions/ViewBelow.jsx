/**
 * What the selected satellite or aircraft is over.
 *
 * A small map of Esri World Imagery looking straight down from it, the way a
 * camera underneath would. It follows it every second with the direction of
 * travel at the top, so the ground slides underneath. The width of the
 * picture is a lens: 60° from an aircraft or a low orbit, the whole Earth from
 * geostationary height, narrowed by the zoom steps. The imagery is Esri's
 * archive mosaic, not a live frame, and the picture says so.
 *
 * Ported from OSIRIS src/components/ViewBelow.tsx (MIT). OSIRIS draws it on
 * MapLibre 5's globe; MapLibre 4 here is Web Mercator, so high-orbit views
 * show a flat map rather than a disk.
 */
import { useEffect, useRef, useState } from 'react';
import maplibregl from '../../utils/maplibre.js';
import {
  ESRI_IMAGERY_CREDIT, ESRI_IMAGERY_TILES, VIEW_ZOOMS, baseFovDeg, footprintKm, fovAtZoom, zoomForWidth,
} from './satelliteView.js';

const clampLat = (lat) => Math.max(-84, Math.min(84, lat));

export default function ViewBelow({ lat, lng, altKm, headingDeg, accent = '#00f0ff', corner = null, height = 150 }) {
  const boxRef = useRef(null);
  const mapRef = useRef(null);
  const [step, setStep] = useState(0);
  const [failed, setFailed] = useState(false);
  const widthKm = footprintKm(altKm, fovAtZoom(baseFovDeg(altKm), VIEW_ZOOMS[step]));
  const bearing = Number.isFinite(headingDeg) ? headingDeg : 0;
  const startRef = useRef({ lat, lng, widthKm, bearing });

  useEffect(() => {
    const box = boxRef.current;
    if (!box) return undefined;
    const start = startRef.current;
    let map;
    try {
      map = new maplibregl.Map({
        container: box,
        style: {
          version: 8,
          sources: { esri: { type: 'raster', tiles: [ESRI_IMAGERY_TILES], tileSize: 256, maxzoom: 18 } },
          layers: [{ id: 'esri', type: 'raster', source: 'esri' }],
        },
        center: [start.lng, clampLat(start.lat)],
        zoom: zoomForWidth(start.widthKm, start.lat, box.clientWidth || 270),
        bearing: start.bearing,
        interactive: false,
        attributionControl: false,
        renderWorldCopies: true,
        fadeDuration: 0,
      });
    } catch {
      // No WebGL for a second map: report it from a task, not the effect body.
      const t = setTimeout(() => setFailed(true), 0);
      return () => clearTimeout(t);
    }
    mapRef.current = map;
    return () => {
      mapRef.current = null;
      map.remove();
    };
  }, []);

  // A new position arrives every second; easing over that second keeps the
  // ground moving continuously instead of jumping once a second.
  useEffect(() => {
    const map = mapRef.current;
    const box = boxRef.current;
    if (!map || !box || !Number.isFinite(lat) || !Number.isFinite(lng)) return;
    map.easeTo({
      center: [lng, clampLat(lat)],
      zoom: zoomForWidth(widthKm, lat, box.clientWidth || 270),
      bearing,
      duration: 1000,
      easing: (t) => t,
    });
  }, [lat, lng, widthKm, bearing]);

  const zoom = VIEW_ZOOMS[step];
  return (
    <div className="border-t border-white/5">
      <div
        className="relative w-full overflow-hidden bg-black"
        style={{ height }}
        title="Esri World Imagery under its live position. Archive imagery, not a live camera feed."
      >
        <div ref={boxRef} className="h-full w-full" />
        {failed && <div className="absolute inset-0 flex items-center justify-center text-[9px] font-mono text-osint-muted">VIEW UNAVAILABLE (WEBGL)</div>}

        <svg className="pointer-events-none absolute left-1/2 top-1/2 h-7 w-7 -translate-x-1/2 -translate-y-1/2" viewBox="0 0 28 28" aria-hidden>
          <g stroke={accent} strokeWidth="1.25" strokeLinecap="round" opacity="0.9">
            <path d="M14 2v7M14 19v7M2 14h7M19 14h7" />
          </g>
          <circle cx="14" cy="14" r="1.5" fill={accent} />
        </svg>

        <div className="pointer-events-none absolute left-1.5 top-1.5 rounded bg-black/60 px-1.5 py-0.5 text-[8px] font-mono tracking-[0.14em] text-white/85">
          VIEW BELOW · {widthKm >= 100 ? Math.round(widthKm).toLocaleString() : widthKm.toFixed(1)} KM ACROSS
        </div>

        {/* North, turned with the picture: travel is up, so north is wherever the track leaves it. */}
        <div
          className="pointer-events-none absolute right-1.5 top-1.5 flex h-5 w-5 items-center justify-center rounded-full bg-black/60 text-[9px] font-bold text-white/85"
          aria-label={`North is ${Math.round(bearing)}° to the left of up`}
          style={{ transform: `rotate(${-bearing}deg)`, transition: 'transform 1s linear' }}
        >
          <svg viewBox="0 0 12 12" className="h-3 w-3" aria-hidden><path d="M6 1 L9.5 10 L6 8 L2.5 10 Z" fill="#E53935" /></svg>
        </div>

        <div className="absolute bottom-1.5 right-1.5 flex items-center overflow-hidden rounded bg-black/60 text-white/85">
          <button onClick={() => setStep((s) => Math.max(0, s - 1))} disabled={step === 0} className="px-1.5 py-0.5 text-[10px] hover:bg-white/15 disabled:opacity-30" aria-label="Zoom the view out">−</button>
          <span className="w-6 text-center text-[8px] font-mono tabular-nums">{zoom}×</span>
          <button onClick={() => setStep((s) => Math.min(VIEW_ZOOMS.length - 1, s + 1))} disabled={step === VIEW_ZOOMS.length - 1} className="px-1.5 py-0.5 text-[10px] hover:bg-white/15 disabled:opacity-30" aria-label="Zoom the view in">+</button>
        </div>

        {corner && <div className="absolute bottom-1.5 left-1.5">{corner}</div>}
      </div>
      <div className="px-2.5 py-1 text-[7px] leading-snug text-osint-muted">{ESRI_IMAGERY_CREDIT}</div>
    </div>
  );
}
