/**
 * Map feature "rainRadar" — the Rain layer: RainViewer's global radar mosaic
 * (or JMA's 高解像度降水ナウキャスト over Japan), and the small box that plays
 * its last two hours as a loop.
 *
 * Every frame (one each ten minutes; the frame lists are read straight from RainViewer / JMA by weather/frames.js) is its own
 * raster layer. Tile budget, as OSIRIS: RainViewer's 512 px tiles capped at
 * z7, only the frames the slider needs are shown, two loading at once, and a
 * refusal (429) stops the loop and parks on the newest frame for a minute.
 * Between two frames the radar crossfades; playing waits at a frame that
 * hasn't arrived, and rests on the newest before going round again.
 *
 * Ported from OSIRIS src/components/RainBar.tsx (MIT). Toggled by the layer
 * key worldRainRadar (client-only layer def in world/layers/weather.js).
 */
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { LuPause, LuPlay, LuSkipForward, LuSkipBack, LuUmbrella } from 'react-icons/lu';
import {
  AtCentre, BoxShell, Choice, DockPortal, IconButton, Legend, ResetButton, TextButton, TimeReadout, TimeTrack, Tune,
} from '../weather/TimeBox.jsx';
import { MIN, ago, bracketTime, clock, halfHours, readStored, writeStored } from '../weather/time.js';
import {
  BUSY_MS, JMA_SCALE, RAIN_PREFIX, RAIN_SCALE, SNOW_SCALE, SOURCES, classify, frameOpacities, framesOf, framesToShow, tileAt,
} from '../weather/rain.js';
import { CLOUDS_LAYER } from '../weather/liveClouds.js';
import { rainIndex } from '../weather/frames.js';

const RATES = [10, 20, 40];
const HOLD_MS = 1200;
const STORE = 'japanosint.world.rain';
const DEFAULTS = { opacity: 0.75, snow: true, rate: 20, open: true, source: 'rainviewer' };

function readSettings() {
  return readStored(STORE, DEFAULTS, (saved, out) => {
    if (typeof saved.opacity === 'number') out.opacity = Math.min(1, Math.max(0.2, saved.opacity));
    if (typeof saved.snow === 'boolean') out.snow = saved.snow;
    if (RATES.includes(saved.rate)) out.rate = saved.rate;
    if (typeof saved.open === 'boolean') out.open = saved.open;
    if (saved.source in SOURCES) out.source = saved.source;
  });
}

/** Under the clouds (which hang above the rain), else under the first label layer. */
function beneath(map) {
  if (map.getLayer(CLOUDS_LAYER)) return CLOUDS_LAYER;
  const firstSymbol = map.getStyle()?.layers?.find((l) => l.type === 'symbol')?.id;
  return firstSymbol && map.getLayer(firstSymbol) ? firstSymbol : undefined;
}

/** Radar tiles read for the map-centre line, a few kept: the map has most of them cached already. */
const tileImages = new Map();
function tileImage(url) {
  let image = tileImages.get(url);
  if (!image) {
    image = new Promise((resolve, reject) => {
      const img = new Image();
      img.crossOrigin = 'anonymous';
      img.onload = () => resolve(img);
      img.onerror = reject;
      img.src = url;
    });
    image.catch(() => tileImages.delete(url));
    tileImages.set(url, image);
    if (tileImages.size > 16) tileImages.delete(tileImages.keys().next().value);
  }
  return image;
}
let probe = null;
function pixelAt(img, x, y) {
  probe ??= Object.assign(document.createElement('canvas'), { width: 1, height: 1 }).getContext('2d', { willReadFrequently: true });
  if (!probe) return [0, 0, 0, 0];
  probe.imageSmoothingEnabled = false;
  probe.clearRect(0, 0, 1, 1);
  probe.drawImage(img, x, y, 1, 1, 0, 0, 1, 1);
  return [...probe.getImageData(0, 0, 1, 1).data];
}

const same = (a, b) => a.size === b.size && [...a].every((t) => b.has(t));

function RainBox({ map }) {
  const [index, setIndex] = useState(null);
  const [unavailable, setUnavailable] = useState(null); // null, or why
  const [loaded, setLoaded] = useState(() => new Set());
  const loadedRef = useRef(loaded);
  /** The slider; Infinity follows the newest frame. */
  const [time, setTime] = useState(Infinity);
  const timeRef = useRef(time);
  const [now, setNow] = useState(() => Date.now());
  const [playing, setPlaying] = useState(false);
  const [tuning, setTuning] = useState(false);
  const [settings, setSettings] = useState(readSettings);
  const [busyUntil, setBusyUntil] = useState(0);
  const busy = busyUntil > now;
  const [centre, setCentre] = useState(null);
  /** Bumped when the basemap style is swapped: every frame layer must be added again. */
  const [styleGen, setStyleGen] = useState(0);

  const added = useRef(new Set());
  const addedKey = useRef(null);
  const shown = useRef(new Set());
  const rendered = useRef(new Set());
  const painted = useRef(new Map());
  const checkTimer = useRef(undefined);

  const seek = useCallback((t) => { timeRef.current = t; setTime(t); }, []);
  useEffect(() => { loadedRef.current = loaded; }, [loaded]);
  useEffect(() => { writeStored(STORE, settings); }, [settings]);
  useEffect(() => { timeRef.current = time; }, [time]);

  const source = settings.source;
  const frames = useMemo(() => framesOf(index, source, settings.snow), [index, source, settings.snow]);
  const times = useMemo(() => frames.map((f) => f.time), [frames]);

  // The frame lists. A new frame lands every five to ten minutes.
  useEffect(() => {
    let cancelled = false;
    const load = () => rainIndex()
      .then((body) => {
        if (cancelled) return;
        setUnavailable(null);
        setIndex((prev) => (JSON.stringify(prev) === JSON.stringify(body) ? prev : body));
      })
      .catch((e) => {
        if (cancelled) return;
        const errs = e?.body?.errors;
        setUnavailable(errs ? Object.entries(errs).map(([k, v]) => `${k}: ${v}`).join('; ') : (e?.message || 'failed'));
      });
    load();
    const refresh = setInterval(load, 2 * MIN);
    const tick = setInterval(() => setNow(Date.now()), 30_000);
    return () => { cancelled = true; clearInterval(refresh); clearInterval(tick); };
  }, []);

  const checkLoaded = useCallback(() => {
    if (checkTimer.current) return;
    checkTimer.current = setTimeout(() => {
      checkTimer.current = undefined;
      const ready = new Set();
      for (const t of shown.current) {
        const id = RAIN_PREFIX + t;
        try {
          if (rendered.current.has(t) && map.getSource(id) && map.isSourceLoaded(id)) ready.add(t);
        } catch { /* style mid-swap */ }
      }
      setLoaded((prev) => (same(prev, ready) ? prev : ready));
    }, 80);
  }, [map]);

  const removeAll = useCallback(() => {
    for (const t of added.current) {
      try {
        if (map.getLayer(RAIN_PREFIX + t)) map.removeLayer(RAIN_PREFIX + t);
        if (map.getSource(RAIN_PREFIX + t)) map.removeSource(RAIN_PREFIX + t);
      } catch { /* style gone */ }
    }
    added.current.clear();
    addedKey.current = null;
    shown.current = new Set();
    rendered.current.clear();
    painted.current.clear();
  }, [map]);

  useEffect(() => {
    const onData = (e) => { if (e.sourceId?.startsWith(RAIN_PREFIX)) checkLoaded(); };
    const onError = (e) => {
      if (!e.sourceId?.startsWith(RAIN_PREFIX)) return;
      if (e.error?.status !== 429) return;
      setBusyUntil(Date.now() + BUSY_MS);
      setNow(Date.now());
      setPlaying(false);
      seek(Infinity);
      setTimeout(() => setNow(Date.now()), BUSY_MS + 100);
    };
    const onRender = () => {
      if (shown.current.size === rendered.current.size) return;
      for (const t of shown.current) rendered.current.add(t);
      checkLoaded();
    };
    // setStyle() drops every source: forget ours and add them again on the new style.
    const onStyle = () => {
      added.current.clear();
      addedKey.current = null;
      shown.current = new Set();
      rendered.current.clear();
      painted.current.clear();
      setLoaded(new Set());
      setStyleGen((g) => g + 1);
    };
    map.on('sourcedata', onData);
    map.on('error', onError);
    map.on('render', onRender);
    map.on('idle', checkLoaded);
    map.on('style.load', onStyle);
    return () => {
      map.off('sourcedata', onData);
      map.off('error', onError);
      map.off('render', onRender);
      map.off('idle', checkLoaded);
      map.off('style.load', onStyle);
      clearTimeout(checkTimer.current);
      checkTimer.current = undefined;
      removeAll();
    };
  }, [map, checkLoaded, seek, removeAll]);

  // A source and a hidden layer per frame; frames that left the run go.
  useEffect(() => {
    if (!frames.length) return;
    try { if (!map.isStyleLoaded()) return; } catch { return; }
    const key = `${source}|${settings.snow}`;
    if (addedKey.current !== key) removeAll();
    addedKey.current = key;
    const keep = new Set(times);
    for (const t of [...added.current]) {
      if (keep.has(t)) continue;
      if (map.getLayer(RAIN_PREFIX + t)) map.removeLayer(RAIN_PREFIX + t);
      if (map.getSource(RAIN_PREFIX + t)) map.removeSource(RAIN_PREFIX + t);
      added.current.delete(t);
      shown.current.delete(t);
      rendered.current.delete(t);
      painted.current.delete(t);
    }
    const spec = SOURCES[source];
    const before = beneath(map);
    for (const f of frames) {
      if (added.current.has(f.time)) continue;
      const id = RAIN_PREFIX + f.time;
      map.addSource(id, {
        type: 'raster', tileSize: spec.tileSize, maxzoom: spec.maxzoom, attribution: spec.attribution,
        ...(spec.minzoom ? { minzoom: spec.minzoom } : {}),
        ...(spec.bounds ? { bounds: spec.bounds } : {}),
        tiles: [f.tiles],
      });
      map.addLayer({
        id, type: 'raster', source: id, layout: { visibility: 'none' },
        paint: { 'raster-opacity': 0, 'raster-fade-duration': 0, 'raster-opacity-transition': { duration: 0, delay: 0 } },
      }, before);
      added.current.add(f.time);
    }
    checkLoaded();
  }, [map, frames, times, source, settings.snow, styleGen, checkLoaded, removeAll]);

  const first = times[0] ?? 0;
  const last = times.at(-1) ?? 0;
  const at = times.length ? Math.min(last, Math.max(first, time)) : 0;
  const [i0, i1, w] = times.length ? bracketTime(times, at) : [0, 0, 0];

  // Show the frames on screen, and while it plays the ones it's heading for. Two load at a time.
  useEffect(() => {
    if (!times.length) return;
    const painting = new Set([...painted.current].filter(([, v]) => v > 0).map(([t]) => t));
    const next = framesToShow({ times, i0, i1, w, playing, busy, loaded: loadedRef.current, painted: painting, added: added.current });
    for (const t of added.current) {
      const on = next.has(t);
      if (on === shown.current.has(t)) continue;
      try { map.setLayoutProperty(RAIN_PREFIX + t, 'visibility', on ? 'visible' : 'none'); } catch { /* style mid-swap */ }
      rendered.current.delete(t);
    }
    shown.current = next;
    if (next.size && [...next].every((t) => rendered.current.has(t))) checkLoaded();
    else map.triggerRepaint();
  }, [map, times, i0, i1, w, playing, loaded, busy, styleGen, checkLoaded]);

  // Paint the two frames either side of the slider, crossfading between them.
  useEffect(() => {
    if (!times.length) return;
    const ops = frameOpacities({ times, i0, i1, w, loaded, opacity: settings.opacity });
    if (!ops) return;
    for (const t of added.current) {
      const value = ops.get(t) ?? 0;
      if (painted.current.get(t) === value) continue;
      try { map.setPaintProperty(RAIN_PREFIX + t, 'raster-opacity', value); } catch { continue; }
      painted.current.set(t, value);
    }
  }, [map, times, settings.opacity, i0, i1, w, loaded, styleGen]);

  // The radar at the middle of the map: the pixel there in the frame on screen.
  const centreFrame = frames[w < 0.5 ? i0 : i1];
  useEffect(() => {
    if (!centreFrame || busy) return undefined;
    let cancelled = false;
    let timer;
    const spec = SOURCES[source];
    const sample = () => {
      const { lng, lat } = map.getCenter();
      const z = Math.max(spec.minzoom ?? 0, Math.min(spec.maxzoom, Math.floor(map.getZoom())));
      if (spec.bounds && (lng < spec.bounds[0] || lng > spec.bounds[2] || lat < spec.bounds[1] || lat > spec.bounds[3])) {
        setCentre('outside');
        return;
      }
      const { tx, ty, fx, fy } = tileAt(lng, lat, z);
      tileImage(centreFrame.tiles.replace('{z}', z).replace('{x}', tx).replace('{y}', ty))
        .then((img) => {
          if (cancelled) return;
          const size = img.naturalWidth || spec.tileSize;
          const next = classify(pixelAt(img, Math.min(size - 1, Math.floor(fx * size)), Math.min(size - 1, Math.floor(fy * size))), source);
          setCentre((prev) => (prev && typeof prev === 'object' && typeof next === 'object' && prev.value === next.value && prev.name === next.name ? prev : next));
        })
        .catch(() => { /* refused or offline: keep the last reading */ });
    };
    const soon = () => { clearTimeout(timer); timer = setTimeout(sample, 250); };
    soon();
    map.on('moveend', soon);
    return () => { cancelled = true; clearTimeout(timer); map.off('moveend', soon); };
  }, [map, centreFrame, busy, source]);

  // Play: radar time runs at `rate` minutes a second, waits at frames that
  // haven't arrived, rests on the newest, then goes round again.
  useEffect(() => {
    if (!playing || times.length < 2) return undefined;
    const start = times[0];
    const end = times.at(-1);
    let raf = 0;
    let lastFrame = performance.now();
    let held = 0;
    const step = (frameAt) => {
      const dt = Math.min(frameAt - lastFrame, 100);
      lastFrame = frameAt;
      const cur = Math.min(end, Math.max(start, timeRef.current));
      if (cur >= end) {
        held += dt;
        if (held >= HOLD_MS && loadedRef.current.has(start)) { held = 0; seek(start); }
      } else {
        const next = Math.min(end, cur + dt * settings.rate * MIN / 1000);
        const [a, b] = bracketTime(times, next);
        if (loadedRef.current.has(times[a]) && loadedRef.current.has(times[b])) seek(next);
      }
      raf = requestAnimationFrame(step);
    };
    raf = requestAnimationFrame(step);
    return () => cancelAnimationFrame(raf);
  }, [playing, times, settings.rate, seek]);

  const live = time === Infinity;
  const place = (t) => seek(t >= last ? Infinity : t);
  const togglePlay = () => {
    if (!playing && at >= last) seek(first);
    if (playing && at >= last) seek(Infinity);
    setPlaying((p) => !p);
  };
  const stepFrame = (dir) => {
    const target = dir > 0 ? times.find((t) => t > at + 1) : times.findLast((t) => t < at - 1);
    if (target !== undefined) place(target);
  };
  const update = (patch) => setSettings((s) => ({ ...s, ...patch }));
  const switchSource = (next) => { setPlaying(false); seek(Infinity); update({ source: next }); };

  const date = new Date(at);
  const rel = live || (!playing && at >= last) ? 'LIVE' : ago(now - at);
  const tone = rel === 'LIVE' ? 'text-neon-cyan' : 'text-osint-muted';
  const waiting = times.length > 0 && !((w >= 1 || loaded.has(times[i0])) && (w <= 0 || loaded.has(times[i1])));
  const marks = times.length ? halfHours(first, last) : [];
  const sourceError = index?.errors?.[source];

  return (
    <BoxShell
      icon={LuUmbrella} title="Rain" source={SOURCES[source].label}
      open={settings.open} playing={playing} tuning={tuning}
      onOpen={() => update({ open: true })}
      onFold={() => { setTuning(false); update({ open: false }); }}
      onTune={() => setTuning((o) => !o)}
      chip={times.length > 0 && (
        <>
          <span className="text-[10px] font-semibold tracking-wider text-neon-cyan tabular-nums">{clock(date)}</span>
          <span className={`text-[9px] tracking-wider tabular-nums ${tone}`}>{rel}</span>
        </>
      )}
      tune={(
        <>
          <Tune label="OPACITY" value={settings.opacity} min={0.2} max={1} step={0.05}
            format={(v) => `${Math.round(v * 100)}%`} onChange={(opacity) => update({ opacity })} />
          {source === 'jma' ? (
            <Legend title="JMA NOWCAST · mm/h" steps={JMA_SCALE} />
          ) : (
            <>
              <Legend title="RAIN · dBZ · LIGHT → HEAVY → HAIL" steps={RAIN_SCALE} />
              {settings.snow && <Legend title="SNOW · dBZ" steps={SNOW_SCALE} />}
            </>
          )}
          <div className="flex items-center gap-2">
            {source === 'rainviewer' && (
              <>
                <span className="text-[8.5px] tracking-[0.16em] text-osint-muted">SNOW</span>
                <Choice label="How snow is drawn" value={settings.snow ? 'own' : 'rain'} onChange={(v) => update({ snow: v === 'own' })}
                  options={[{ value: 'own', label: 'IN BLUE' }, { value: 'rain', label: 'AS RAIN' }]} />
              </>
            )}
            <ResetButton onClick={() => setSettings((s) => ({ ...DEFAULTS, open: s.open, source: s.source }))} />
          </div>
        </>
      )}
    >
      <div className="flex items-center gap-2 mb-1">
        <Choice label="Radar source" value={source} onChange={switchSource}
          options={[{ value: 'rainviewer', label: 'WORLD · RAINVIEWER' }, { value: 'jma', label: 'JAPAN · JMA' }]} />
      </div>
      {times.length > 0 ? (
        <TimeReadout at={date} rel={rel} note={busy ? 'LOOP BACK IN 1 MIN' : undefined} tone={tone} waiting={waiting} live={rel === 'LIVE'} />
      ) : (
        <div className="min-h-[30px] pt-1 text-[10px] tracking-[0.16em] text-osint-muted">
          {unavailable || sourceError ? `RADAR UNAVAILABLE (${sourceError || unavailable}) — RETRYING` : 'LOADING RADAR…'}
        </div>
      )}

      {times.length > 0 && (
        <AtCentre title={centre && typeof centre === 'object' ? `About ${centre.value} ${centre.unit} on radar` : undefined}>
          {!centre ? <span className="text-osint-muted">—</span>
            : centre === 'outside' ? <span className="text-osint-muted">OUTSIDE JMA COVERAGE</span>
              : centre === 'none' ? <span className="text-osint-muted">NO RAIN ON RADAR</span>
                : (
                  <>
                    <span className="w-2 h-2 rounded-[2px] shrink-0" style={{ background: centre.color }} />
                    <span className="text-neon-cyan">{centre.name.toUpperCase()}</span>
                    <span className="text-osint-muted">~{centre.value} {centre.unit}</span>
                  </>
                )}
        </AtCentre>
      )}

      <div className="mt-1 flex items-center gap-0.5">
        <IconButton label="Back ten minutes" onClick={() => stepFrame(-1)} disabled={!times.length || busy || at <= first}><LuSkipBack className="w-4 h-4" /></IconButton>
        <IconButton label={playing ? 'Pause' : 'Play the last two hours'} onClick={togglePlay} disabled={busy || times.length < 2} active={playing}>
          {playing ? <LuPause className="w-4 h-4" /> : <LuPlay className="w-4 h-4" />}
        </IconButton>
        <IconButton label="Forward ten minutes" onClick={() => stepFrame(1)} disabled={!times.length || busy || at >= last}><LuSkipForward className="w-4 h-4" /></IconButton>
        <div className="ml-auto flex items-center gap-0.5">
          {times.length > 0 && rel !== 'LIVE' && <TextButton onClick={() => { setPlaying(false); seek(Infinity); }}>LIVE</TextButton>}
          <TextButton title="Loop speed: radar minutes per second"
            onClick={() => update({ rate: RATES[(RATES.indexOf(settings.rate) + 1) % RATES.length] })}>
            {settings.rate}MIN/S
          </TextButton>
        </div>
      </div>

      {times.length > 0 && (
        <TimeTrack
          first={first} last={last} now={now} at={at} step={MIN}
          times={times} loaded={loaded}
          ticks={marks} labels={marks.filter((_, k) => k % 2 === 0).map((t) => ({ at: t, label: clock(new Date(t)) }))}
          ariaLabel="Rain time"
          onSeek={(t) => { if (busy) return; setPlaying(false); place(t); }}
          onSpace={togglePlay}
        />
      )}
    </BoxShell>
  );
}

export default function RainRadar({ map, mapReady, layers }) {
  const visible = !!layers?.worldRainRadar?.visible;
  if (!map || !mapReady || !visible) return null;
  return (
    <DockPortal map={map} order={1}>
      <RainBox map={map} />
    </DockPortal>
  );
}
