/**
 * OSIRIS camera wall: every camera the reader has open, up to eight, side by
 * side. One camera is a single viewer; a second click on the map makes it a
 * wall, each camera a numbered tile, and its marker on the map carries the
 * same number. A ninth is refused with a notice until one is closed.
 *
 * JapanOSINT: a camera marker click still opens MapPopup (its stills timeline,
 * visual search and record fields stay where they were); the popup's
 * "Add to camera wall" button and a click on a live preview tile put it here.
 * Each tile carries the camera's stills timeline (components/map/CameraStills)
 * when the record has a stills id. Escape closes the focused tile, or the last
 * opened.
 *
 * Ported from OSIRIS src/components/CameraWall.tsx and the card chrome of
 * src/components/CameraViewer.tsx (MIT). AI Analyze / Watch are not ported.
 */
import { useCallback, useEffect, useRef, useState } from 'react';
import maplibregl from '../../utils/maplibre.js';
import CameraPlayer from '../cameras/CameraPlayer.jsx';
import { WALL_MAX, wallColumns, escapeTarget, wallMarkers } from '../cameras/cameraWall.js';
import CameraStills from '../../components/map/CameraStills.jsx';
import {
  useWallState, closeCamera, closeAllCameras, focusCamera, getWallState,
} from '../cameras/wallStore.js';

const SRC = 'world-camerawall-src';
const RING = 'world-camerawall-ring';
/** The wall's width by its columns. */
const WIDTH = { 1: 480, 2: 760, 3: 960, 4: 1180 };

const iconBtn = 'flex h-5 min-w-5 items-center justify-center rounded-sm border border-osint-border bg-osint-surface/80 px-1 font-mono text-[10px] text-osint-muted hover:border-accent/40 hover:text-accent transition-colors';

function CameraTile({ camera, slot, solo, focused, pulse, fullscreen, onFlyTo }) {
  const [refreshKey, setRefreshKey] = useState(0);
  const [flash, setFlash] = useState(false);
  const ref = useRef(null);
  const place = [camera.city, camera.country].filter(Boolean).join(', ');
  const link = camera.external_url
    || (camera.stream_type === 'iframe' ? camera.stream_url : null)
    || camera.stream_url || camera.feed_url;

  useEffect(() => {
    if (!pulse || pulse.id !== camera.id) return undefined;
    ref.current?.scrollIntoView?.({ block: 'nearest' });
    const on = setTimeout(() => setFlash(true), 0);
    const t = setTimeout(() => setFlash(false), 1400);
    return () => { clearTimeout(on); clearTimeout(t); };
  }, [pulse, camera.id]);

  return (
    <div
      ref={ref}
      data-wall-tile={camera.id}
      onMouseDown={() => focusCamera(camera.id)}
      className={`relative flex min-h-0 flex-col overflow-hidden border bg-osint-bg ${
        flash ? 'border-neon-yellow' : focused && !solo ? 'border-neon-cyan/60' : 'border-osint-border'
      } transition-colors`}
    >
      <div className="flex items-center gap-2 border-b border-osint-border bg-osint-surface/90 px-2 py-1.5">
        {!solo && (
          <span className="flex h-4 min-w-4 flex-shrink-0 items-center justify-center bg-neon-cyan px-1 font-mono text-[9px] font-bold text-black">
            {slot}
          </span>
        )}
        <div className="min-w-0 flex-1">
          <h3 className="truncate font-mono text-[10px] font-bold uppercase tracking-widest text-osint-text" title={camera.name}>
            {camera.name}
          </h3>
          <p className="truncate font-mono text-[8px] uppercase tracking-wider text-neon-cyan/80">
            {place || 'Unknown location'}{camera.source ? ` • ${camera.source}` : ''}
          </p>
        </div>
        <div className="flex flex-shrink-0 items-center gap-1">
          {camera.stream_type === 'jpg' || !camera.stream_type ? (
            <button type="button" className={iconBtn} title="Refresh frame" aria-label="Refresh frame" onClick={() => setRefreshKey((n) => n + 1)}>
              ↻
            </button>
          ) : null}
          <button type="button" className={iconBtn} title="Fly to camera" aria-label="Fly to camera" onClick={() => onFlyTo(camera)}>
            ⌖
          </button>
          {link && (
            <a href={link} target="_blank" rel="noopener noreferrer" className={iconBtn} title="Open source page" aria-label="Open source page">
              ↗
            </a>
          )}
          <button
            type="button"
            onClick={() => closeCamera(camera.id)}
            className="flex h-5 min-w-5 items-center justify-center rounded-sm border border-neon-red/40 bg-neon-red/10 px-1 font-mono text-[10px] text-neon-red hover:bg-neon-red/30"
            title="Close this camera"
            aria-label={`Close ${camera.name}`}
          >
            ✕
          </button>
        </div>
      </div>
      <div className={fullscreen ? 'min-h-0 flex-1' : 'aspect-video'}>
        <CameraPlayer camera={camera} fit={fullscreen ? 'contain' : 'cover'} refreshKey={refreshKey} />
      </div>
      {!fullscreen && camera.stillsId && (
        <div className="border-t border-osint-border p-1">
          <CameraStills cameraId={camera.stillsId} />
        </div>
      )}
    </div>
  );
}

/** Ring + number on the map marker of every open camera. */
function useWallMarkers(map, cameras) {
  const markersRef = useRef([]);

  useEffect(() => {
    if (!map) return undefined;
    const data = wallMarkers(cameras);
    const ensure = () => {
      try {
        if (!map.getSource(SRC)) map.addSource(SRC, { type: 'geojson', data });
        else map.getSource(SRC).setData(data);
        if (!map.getLayer(RING)) {
          map.addLayer({
            id: RING,
            type: 'circle',
            source: SRC,
            paint: {
              'circle-radius': 13,
              'circle-color': 'rgba(0,240,255,0.12)',
              'circle-stroke-color': '#00f0ff',
              'circle-stroke-width': 2,
            },
          });
        } else {
          map.moveLayer(RING);
        }
      } catch { /* style mid-swap: style.load will retry */ }
    };
    ensure();
    map.on('style.load', ensure);

    /* The numbers are DOM markers: raster basemaps carry no glyphs, so a
       symbol layer's text would not render on every style. */
    markersRef.current.forEach((m) => m.remove());
    markersRef.current = data.features.map((f) => {
      const el = document.createElement('div');
      el.className = 'pointer-events-none flex h-4 min-w-4 items-center justify-center rounded-sm bg-neon-cyan px-1 font-mono text-[9px] font-bold text-black shadow';
      el.textContent = f.properties.label;
      return new maplibregl.Marker({ element: el, anchor: 'bottom-left', offset: [6, -6] })
        .setLngLat(f.geometry.coordinates)
        .addTo(map);
    });

    return () => { map.off('style.load', ensure); };
  }, [map, cameras]);

  // Full teardown on unmount.
  useEffect(() => () => {
    markersRef.current.forEach((m) => m.remove());
    markersRef.current = [];
    try {
      if (map?.getLayer(RING)) map.removeLayer(RING);
      if (map?.getSource(SRC)) map.removeSource(SRC);
    } catch { /* map gone */ }
  }, [map]);
}

export default function CameraWallFeature({ map }) {
  const { cameras, focused, notice, pulse } = useWallState();
  const [fullscreenWanted, setFullscreen] = useState(false);
  // An empty wall is never fullscreen.
  const fullscreen = fullscreenWanted && cameras.length > 0;
  // The notice reads for a few seconds: hidden once its timestamp is marked read.
  const [noticeRead, setNoticeRead] = useState(null);
  const noticeShown = notice && notice.ts !== noticeRead ? notice.text : null;

  // Escape closes the focused tile, or the last one opened.
  useEffect(() => {
    const onKey = (e) => {
      if (e.key !== 'Escape' || e.defaultPrevented) return;
      const t = e.target;
      if (t && (t.tagName === 'INPUT' || t.tagName === 'TEXTAREA' || t.isContentEditable)) return;
      const s = getWallState();
      const id = escapeTarget(s.cameras, s.focused);
      if (!id) return;
      if (fullscreen && s.cameras.length > 1) { setFullscreen(false); return; }
      closeCamera(id);
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [fullscreen]);

  // A notice reads for a few seconds.
  useEffect(() => {
    if (!notice) return undefined;
    const t = setTimeout(() => setNoticeRead(notice.ts), 3500);
    return () => clearTimeout(t);
  }, [notice]);

  useWallMarkers(map, cameras);

  const onFlyTo = useCallback((cam) => {
    if (!map || !Number.isFinite(cam.lng) || !Number.isFinite(cam.lat)) return;
    map.flyTo({ center: [cam.lng, cam.lat], zoom: Math.max(map.getZoom(), 15), speed: 1.4 });
  }, [map]);

  const n = cameras.length;
  if (!n) return null;
  const solo = n === 1;
  const cols = wallColumns(n);
  const rows = Math.ceil(n / cols);

  const style = fullscreen
    ? { inset: 12 }
    : {
      right: 12,
      bottom: 40,
      width: WIDTH[cols],
      maxWidth: 'calc(100% - 290px)',
      maxHeight: 'calc(100% - 110px)',
    };

  return (
    <div
      className="absolute z-[35] flex flex-col overflow-hidden border border-osint-border bg-osint-bg/90 shadow-2xl backdrop-blur-md"
      style={style}
      role="region"
      aria-label="Camera wall"
    >
      <div className="flex flex-wrap items-center gap-x-2 gap-y-1 border-b border-osint-border bg-osint-surface/90 px-3 py-1.5 font-mono">
        <span className="text-[10px] font-bold tracking-[0.3em] text-neon-cyan">{solo ? 'CAMERA' : 'CAMERA WALL'}</span>
        <span className="text-[9px] tabular-nums tracking-[0.2em] text-osint-muted">{n}/{WALL_MAX}</span>
        <span
          className={`min-w-0 flex-1 truncate text-[9px] tracking-[0.12em] ${noticeShown ? 'text-neon-yellow' : 'text-osint-muted'}`}
          aria-live="polite"
        >
          {noticeShown ?? (n < WALL_MAX ? 'Add cameras from their map popup or a live preview · Esc closes' : 'Full: close one to add another')}
        </span>
        <button type="button" className={iconBtn} onClick={() => setFullscreen((f) => !f)} title="Toggle fullscreen" aria-label="Toggle fullscreen">
          {fullscreen ? '⤡' : '⤢'}
        </button>
        {!solo && (
          <button
            type="button"
            onClick={closeAllCameras}
            className="rounded-sm border border-neon-red/40 bg-neon-red/10 px-1.5 py-0.5 text-[9px] tracking-widest text-neon-red hover:bg-neon-red/30"
            title="Close every camera"
          >
            CLOSE ALL
          </button>
        )}
      </div>
      <div
        className={`grid min-h-0 gap-1.5 overflow-y-auto p-1.5 ${fullscreen ? 'flex-1' : ''}`}
        style={{
          gridTemplateColumns: `repeat(${cols}, minmax(0, 1fr))`,
          ...(fullscreen ? { gridTemplateRows: `repeat(${rows}, minmax(0, 1fr))` } : null),
        }}
      >
        {cameras.map((c, i) => (
          <CameraTile
            key={c.id}
            camera={c}
            slot={i + 1}
            solo={solo}
            focused={focused === c.id}
            pulse={pulse}
            fullscreen={fullscreen}
            onFlyTo={onFlyTo}
          />
        ))}
      </div>
    </div>
  );
}
