/**
 * OSIRIS — live CCTV previews on the map
 *
 * Zoom in far enough on a cluster of cameras and the nearest ones stop being
 * dots and start showing what they see: a small live frame pinned above each
 * marker, captioned with the camera's name.
 *
 * Snapshot feeds cost one request per refresh. Video, embeds and server
 * stills get a tile too, but no more than MAX_HEAVY_TILES at once, because
 * decoding is what the frame budget actually goes on. Beyond that such a
 * camera stays a dot and opens on click.
 *
 * Positions are written straight to the DOM on every map `move`, so panning
 * does not re-render React 60 times a second. Which cameras are shown is
 * recomputed only when the map settles.
 *
 * Ported from OSIRIS src/components/CctvPreviews.tsx (MIT). JapanOSINT
 * changes: reads the camera layers (normalize.js CAMERA_LAYERS) from layerData
 * rather than querying a rendered layer; YouTube tiles as nocookie iframes;
 * a persisted "Live previews" toggle; a tile click opens the camera wall.
 */
import { memo, useCallback, useEffect, useRef, useState } from 'react';
import { freshen, previewMedia, refreshInterval, VIDEO_KINDS, HEAVY_KINDS } from '../cameras/cameraPreview.js';
import { layoutTile, tileHeight, pickTiles } from '../cameras/mapTileLayout.js';
import { CAMERA_LAYERS, normalizeCamera } from '../cameras/normalize.js';
import { openCamera } from '../cameras/wallStore.js';
import { ensureDetails } from '../cameras/details.js';
import { canPlayHlsNatively } from '../cameras/hls.js';
import AuthedImg from '../cameras/AuthedImg.jsx';
import { Button } from '../../components/ui/kit.jsx';

/** How many slim cameras nearest the centre get their details fetched per view. */
const DETAILS_PER_VIEW = 60;

const MIN_ZOOM = 13;
const MAX_TILES = 8;
/** Simultaneously decoding / embedding tiles. Snapshots fill the rest. */
const MAX_HEAVY_TILES = 4;
const STORAGE_KEY = 'japanosint.cameraPreviews';

/** 16:9 frame, so nothing is letterboxed. */
const GEOM = { width: 176, imageHeight: 99, labelHeight: 20, gap: 26 };
const TILE_W = GEOM.width;
const IMG_H = GEOM.imageHeight;
const LABEL_H = GEOM.labelHeight;
const GAP = GEOM.gap;
const TILE_H = tileHeight(GEOM);

/** This app's chrome: search box on top, info bar + toggle at the bottom. */
const BASE_INSETS = { left: 12, right: 56, top: 60, bottom: 52 };

const CAM = '#00f0ff';
const cam = (a) => `rgba(0, 240, 255, ${a})`;

/** The layer panel draws over the map on the left; keep tiles clear of it. */
function insetsFor(container) {
  let left = BASE_INSETS.left;
  try {
    const panel = container?.parentElement?.querySelector?.('.layer-panel')
      || document.querySelector('.layer-panel');
    if (panel && container) {
      const p = panel.getBoundingClientRect();
      const c = container.getBoundingClientRect();
      left = Math.max(left, p.right - c.left + 12);
    }
  } catch { /* no DOM */ }
  return { ...BASE_INSETS, left };
}

function readToggle() {
  try {
    const v = window.localStorage.getItem(STORAGE_KEY);
    return v == null ? true : v === '1';
  } catch {
    return true;
  }
}

const FIT = 'h-full w-full object-cover';

function ImageMedia({ camera, onReady, onFail }) {
  const { kind, url } = camera.media;
  const every = refreshInterval(kind);
  const [src, setSrc] = useState(() => (every ? freshen(url) : url));

  useEffect(() => {
    if (!every) return undefined;
    /* Staggered, so eight tiles do not all hit their origin on the same tick. */
    let interval;
    const first = setTimeout(() => {
      setSrc(freshen(url));
      interval = setInterval(() => setSrc(freshen(url)), every);
    }, every + Math.random() * 2000);
    return () => {
      clearTimeout(first);
      if (interval) clearInterval(interval);
    };
  }, [url, every]);

  return (
    <AuthedImg src={src} alt={camera.name} width={TILE_W} height={IMG_H} className={FIT} onLoad={onReady} onError={onFail} draggable={false} />
  );
}

/** MP4 clips and HLS streams: muted and inline, hls.js loaded only when needed. */
function VideoMedia({ camera, onReady, onFail }) {
  const { kind, url } = camera.media;
  const ref = useRef(null);
  const [cacheBust, setCacheBust] = useState(0);
  const every = refreshInterval(kind);

  useEffect(() => {
    if (!every) return undefined;
    const t = setInterval(() => setCacheBust((n) => n + 1), every + Math.random() * 4000);
    return () => clearInterval(t);
  }, [every]);

  useEffect(() => {
    const el = ref.current;
    if (!el) return undefined;

    if (kind === 'mp4') {
      el.src = cacheBust ? freshen(url) : url;
      el.play().catch(() => { /* autoplay refused: the frame still shows */ });
      return undefined;
    }

    /* HLS: native playback only (no hls.js bundled); elsewhere the tile
       withdraws and the camera stays a dot that opens on click. */
    if (!canPlayHlsNatively(el)) { onFail(); return undefined; }
    el.src = url;
    el.play().catch(() => {});
    return undefined;
  }, [kind, url, cacheBust, onFail]);

  return (
    <video ref={ref} className={FIT} muted playsInline loop autoPlay preload="auto" onLoadedData={onReady} onError={onFail} />
  );
}

function IframeMedia({ camera, onReady }) {
  return (
    <iframe
      src={camera.media.url}
      title={camera.name}
      className="pointer-events-none h-full w-full border-0"
      allow="autoplay; encrypted-media"
      referrerPolicy="strict-origin-when-cross-origin"
      onLoad={onReady}
      tabIndex={-1}
    />
  );
}

function Tile({ camera }) {
  const [failed, setFailed] = useState(false);
  const [loaded, setLoaded] = useState(false);
  const onReady = useCallback(() => setLoaded(true), []);
  const onFail = useCallback(() => setFailed(true), []);

  /* A camera that will not load is worse than no tile. */
  if (failed) return null;

  const kind = camera.media.kind;
  return (
    <button
      type="button"
      onClick={() => openCamera(camera)}
      title={`${camera.name} — open in camera wall`}
      className="group block w-full text-left focus:outline-none"
      style={{ width: TILE_W }}
    >
      <div
        className="relative overflow-hidden bg-black"
        style={{ height: IMG_H, border: `1px solid ${cam(0.4)}`, boxShadow: '0 6px 20px rgba(0,0,0,0.65)' }}
      >
        <div className="h-full w-full transition-opacity duration-500" style={{ opacity: loaded ? 1 : 0 }}>
          {VIDEO_KINDS.has(kind)
            ? <VideoMedia camera={camera} onReady={onReady} onFail={onFail} />
            : kind === 'iframe'
              ? <IframeMedia camera={camera} onReady={onReady} />
              : <ImageMedia camera={camera} onReady={onReady} onFail={onFail} />}
        </div>
        {/* Scanlines and a vignette, so a bright frame does not bleed into the map. */}
        <div
          className="pointer-events-none absolute inset-0"
          style={{ backgroundImage: 'repeating-linear-gradient(0deg, rgba(0,0,0,0.22) 0px, rgba(0,0,0,0.22) 1px, transparent 1px, transparent 3px)' }}
        />
        <div className="pointer-events-none absolute inset-0 shadow-[inset_0_0_22px_rgba(0,0,0,0.85)]" />
        {['left-0 top-0 border-l border-t', 'right-0 top-0 border-r border-t', 'left-0 bottom-0 border-l border-b', 'right-0 bottom-0 border-r border-b'].map((pos) => (
          <span key={pos} className={`pointer-events-none absolute h-2.5 w-2.5 ${pos}`} style={{ borderColor: cam(0.8) }} />
        ))}
        <div className="pointer-events-none absolute left-1.5 top-1.5 flex items-center gap-1 bg-black/70 px-1 py-[1px]">
          <span className="h-1 w-1 animate-pulse rounded-full bg-neon-red" />
          <span className="font-mono text-[7px] tracking-[0.18em] text-white/75">{kind === 'still' ? 'SNAP' : 'LIVE'}</span>
        </div>
        <div
          className="pointer-events-none absolute right-1.5 top-1.5 bg-black/70 px-1 py-[1px] font-mono text-[7px] tracking-[0.18em] opacity-0 transition-opacity duration-200 group-hover:opacity-100"
          style={{ color: CAM }}
        >
          OPEN
        </div>
        {!loaded && (
          <div className="absolute inset-0 flex items-center justify-center bg-black font-mono text-[7px] tracking-[0.25em] text-white/30">
            LINKING
          </div>
        )}
      </div>
      <div
        className="flex items-center gap-1.5 truncate bg-black/90 px-1.5 font-mono text-[8px] uppercase tracking-[0.12em]"
        style={{ height: LABEL_H, border: `1px solid ${cam(0.4)}`, borderTop: 'none', color: CAM }}
      >
        <span className="h-1 w-1 shrink-0 rounded-full" style={{ background: CAM, boxShadow: `0 0 5px ${CAM}` }} />
        <span className="truncate">{camera.name}</span>
      </div>
    </button>
  );
}

/** The line from a tile to its marker; place() shows the end that applies. */
function Connector() {
  return (
    <>
      <span
        data-stem="down"
        className="pointer-events-none absolute left-1/2 w-px"
        style={{ top: TILE_H, height: GAP - 5, background: `linear-gradient(to bottom, ${cam(0.7)}, ${cam(0.1)})` }}
      />
      <span
        data-stem="up"
        className="pointer-events-none absolute left-1/2 w-px"
        style={{ bottom: TILE_H, height: GAP - 5, display: 'none', background: `linear-gradient(to top, ${cam(0.7)}, ${cam(0.1)})` }}
      />
    </>
  );
}

function CameraPreviews({ map, layers, layerData }) {
  const [enabled, setEnabled] = useState(readToggle);
  const [cams, setCams] = useState([]);
  const nodes = useRef(new Map());

  const sourceKeys = CAMERA_LAYERS.filter((k) => layers?.[k]?.visible);
  const anyVisible = sourceKeys.length > 0;
  const active = enabled && anyVisible;
  // Said on the toggle: previews only start at MIN_ZOOM.
  const [zoomLow, setZoomLow] = useState(() => !map || map.getZoom() < MIN_ZOOM);
  const dataRef = useRef(layerData);
  useEffect(() => { dataRef.current = layerData; });
  const keysSig = sourceKeys.join(',');

  const toggle = () => {
    setEnabled((v) => {
      const next = !v;
      try { window.localStorage.setItem(STORAGE_KEY, next ? '1' : '0'); } catch { /* private mode */ }
      return next;
    });
  };

  const recomputeRef = useRef(null);
  const recompute = useCallback(() => {
    if (map) setZoomLow(map.getZoom() < MIN_ZOOM);
    if (!map || !active || map.getZoom() < MIN_ZOOM) {
      setCams((prev) => (prev.length ? [] : prev));
      return;
    }
    const canvas = map.getCanvas();
    const w = canvas.clientWidth;
    const h = canvas.clientHeight;
    const cx = w / 2;
    const cy = h / 2;
    const insets = insetsFor(map.getContainer());
    const bounds = map.getBounds();

    const seen = new Set();
    const candidates = [];
    const lacking = []; // slim cameras in view whose details are not cached yet
    for (const key of keysSig.split(',')) {
      const feats = dataRef.current?.[key]?.features;
      if (!Array.isArray(feats)) continue;
      for (const f of feats) {
        const c = f?.geometry?.coordinates;
        if (!Array.isArray(c) || !bounds.contains([+c[0], +c[1]])) continue;
        const camera = normalizeCamera(f, key);
        if (!camera || seen.has(camera.id)) continue;
        if (camera.needsDetails) {
          const pt = map.project([camera.lng, camera.lat]);
          lacking.push({ id: camera.detailsId, d: (pt.x - cx) ** 2 + (pt.y - cy) ** 2 });
          continue;
        }
        /* Null means it has nothing a tile can show: it stays a dot. */
        const media = previewMedia(camera);
        if (!media) continue;
        seen.add(camera.id);
        const pt = map.project([camera.lng, camera.lat]);
        candidates.push({
          cam: { ...camera, media },
          box: layoutTile(pt, { width: w, height: h }, GEOM, insets),
          d: (pt.x - cx) ** 2 + (pt.y - cy) ** 2,
        });
      }
    }
    const picked = pickTiles(candidates, GEOM, {
      maxTiles: MAX_TILES,
      maxHeavy: MAX_HEAVY_TILES,
      isHeavy: (c) => HEAVY_KINDS.has(c.cam.media.kind),
    });
    setCams((prev) => {
      const same = prev.length === picked.length && prev.every((p, i) => p.id === picked[i].cam.id);
      return same ? prev : picked.map((p) => p.cam);
    });
    // Fetch details for the slim cameras nearest the centre; redraw when they land.
    if (lacking.length) {
      lacking.sort((a, b) => a.d - b.d);
      ensureDetails(lacking.slice(0, DETAILS_PER_VIEW).map((x) => x.id))
        .then((changed) => { if (changed) recomputeRef.current?.(); });
    }
  }, [map, active, keysSig, setZoomLow]);
  useEffect(() => { recomputeRef.current = recompute; });

  useEffect(() => {
    if (!map) return undefined;
    // First pass on the next frame (a map event handler, not the effect body, sets state).
    const first = requestAnimationFrame(recompute);
    map.on('moveend', recompute);
    map.on('resize', recompute);
    return () => {
      cancelAnimationFrame(first);
      map.off('moveend', recompute);
      map.off('resize', recompute);
    };
  }, [map, recompute]);

  // The camera lists refreshing under a stationary map.
  useEffect(() => {
    const f = requestAnimationFrame(recompute);
    return () => cancelAnimationFrame(f);
  }, [layerData, recompute]);

  /* Keep tiles glued to their markers without re-rendering during a pan. */
  useEffect(() => {
    if (!map || !cams.length) return undefined;
    const place = () => {
      const canvas = map.getCanvas();
      const insets = insetsFor(map.getContainer());
      for (const c of cams) {
        const el = nodes.current.get(c.id);
        if (!el) continue;
        const box = layoutTile(map.project([c.lng, c.lat]), { width: canvas.clientWidth, height: canvas.clientHeight }, GEOM, insets);
        /* A tile pushed back inside the viewport is off its marker: no line. */
        const flip = !box.anchored ? 'none' : box.flipped ? 'below' : 'above';
        const down = el.querySelector('[data-stem="down"]');
        const up = el.querySelector('[data-stem="up"]');
        if (down) down.style.display = flip === 'above' ? '' : 'none';
        if (up) up.style.display = flip === 'below' ? '' : 'none';
        el.style.transform = `translate3d(${Math.round(box.x)}px, ${Math.round(box.y)}px, 0)`;
      }
    };
    place();
    map.on('move', place);
    return () => { map.off('move', place); };
  }, [map, cams]);

  return (
    <>
      {anyVisible && (
        <Button
          size="sm"
          variant={enabled ? 'cyan' : 'secondary'}
          onClick={toggle}
          aria-pressed={enabled}
          title={enabled ? 'Hide live camera previews (shown from zoom 13)' : 'Show live camera previews (from zoom 13)'}
          className="absolute z-[25] font-mono backdrop-blur-sm bg-osint-surface/80"
          style={{ left: 270, bottom: 34 }}
        >
          <span className={`h-1.5 w-1.5 rounded-full ${enabled ? 'animate-pulse bg-neon-red' : 'bg-osint-muted/50'}`} />
          Live previews{active && zoomLow ? ' · zoom in' : ''}
        </Button>
      )}
      {active && cams.length > 0 && (
        <div className="pointer-events-none absolute inset-0 z-[25] overflow-hidden">
          {cams.map((c) => (
            <div
              key={c.id}
              ref={(el) => { if (el) nodes.current.set(c.id, el); else nodes.current.delete(c.id); }}
              className="pointer-events-auto absolute left-0 top-0 will-change-transform"
              style={{ width: TILE_W }}
            >
              <Tile camera={c} />
              <Connector />
            </div>
          ))}
        </div>
      )}
    </>
  );
}

export default memo(CameraPreviews);
