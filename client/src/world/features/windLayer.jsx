/**
 * Map feature "windLayer" — the Wind layer: GFS surface-wind streamlines (or,
 * with the Particles option, particles), and the small box that holds its
 * time slider and controls.
 *
 * The slider runs from three days back to five days ahead of the newest GFS
 * run (/api/world/weather/wind), a frame every three hours. Between two
 * frames the wind is blended, so scrubbing and playing move smoothly. Frames
 * are fetched as the slider nears them, never the whole run.
 *
 * Ported from OSIRIS src/components/WindBar.tsx (MIT). Toggled by the layer
 * key worldWind (client-only def in world/layers/weather.js).
 */
import { useCallback, useEffect, useRef, useState } from 'react';
import { LuWind, LuNavigation2, LuPause, LuPlay, LuSkipForward, LuSkipBack } from 'react-icons/lu';
import {
  AtCentre, BoxShell, Choice, DockPortal, IconButton, Legend, ResetButton, TextButton, TimeReadout, TimeTrack, Tune,
} from '../weather/TimeBox.jsx';
import { DAYS, HOUR, bracketTime, clock, dayMarks, readStored, relative, writeStored } from '../weather/time.js';
import { WIND_ATTRIBUTION, WIND_BANDS, WIND_STYLE, blendWind, describeWind, sampleWind } from '../weather/windField.js';
import { WindOverlay } from '../weather/windGlLayer.js';
import { WindParticles } from '../weather/windParticles.js';
import apiUrl from '../../utils/apiUrl.js';

const RATES = [1, 3, 6, 12];
const MAX_FETCHES = 3;
const RETRY_MS = 30_000;
const STORE = 'japanosint.world.wind';
const UNITS = { 'm/s': 1, 'km/h': 3.6, kn: 1.943844 };
const DEFAULTS = { ...WIND_STYLE, rate: 3, unit: 'km/h', open: true, look: 'streamlines' };
const CENTRE_MS = 250;
const CREDIT_SOURCE = 'world-wind-credit';

function readSettings() {
  return readStored(STORE, DEFAULTS, (saved, out) => {
    if (typeof saved.speed === 'number') out.speed = saved.speed;
    if (typeof saved.trail === 'number') out.trail = saved.trail;
    if (typeof saved.density === 'number') out.density = Math.min(2, saved.density);
    if (RATES.includes(saved.rate)) out.rate = saved.rate;
    if (saved.unit in UNITS) out.unit = saved.unit;
    if (typeof saved.open === 'boolean') out.open = saved.open;
    if (saved.look === 'particles' || saved.look === 'streamlines') out.look = saved.look;
  });
}

const iso = (t) => new Date(t).toISOString();

/** An empty GeoJSON source whose only job is to put NOAA's credit in the attribution control. */
function useCredit(map, attribution) {
  useEffect(() => {
    const add = () => {
      try {
        if (map.isStyleLoaded() && !map.getSource(CREDIT_SOURCE)) {
          map.addSource(CREDIT_SOURCE, { type: 'geojson', data: { type: 'FeatureCollection', features: [] }, attribution });
        }
      } catch { /* style mid-swap */ }
    };
    add();
    map.on('style.load', add);
    return () => {
      map.off('style.load', add);
      try { if (map.getSource(CREDIT_SOURCE)) map.removeSource(CREDIT_SOURCE); } catch { /* style gone */ }
    };
  }, [map, attribution]);
}

function WindBox({ map }) {
  const overlay = useRef(null);
  const frames = useRef(new Map());
  const fetching = useRef(new Set());
  const failed = useRef(new Map());
  const blended = useRef(undefined);
  const runRef = useRef(0);

  const [timeline, setTimeline] = useState(null);
  const [unavailable, setUnavailable] = useState(null); // null, or why (e.g. 'HTTP 404')
  const [loaded, setLoaded] = useState(() => new Set());
  const [time, setTime] = useState(() => Date.now());
  const [now, setNow] = useState(() => Date.now());
  const timeRef = useRef(time);
  const [playing, setPlaying] = useState(false);
  const [tuning, setTuning] = useState(false);
  const [settings, setSettings] = useState(readSettings);
  const [glFailed, setGlFailed] = useState(false);
  const style = useRef({ speed: settings.speed, trail: settings.trail, density: settings.density });
  const [centre, setCentre] = useState(null);

  useCredit(map, WIND_ATTRIBUTION);

  const seek = useCallback((t) => { timeRef.current = t; setTime(t); }, []);
  useEffect(() => { timeRef.current = time; }, [time]);

  const particles = settings.look === 'particles' || glFailed;

  // The drawing: streamlines on a custom map layer, or particles on a canvas over the map.
  useEffect(() => {
    const wind = particles ? new WindParticles(map) : new WindOverlay(map, { onUnsupported: () => setGlFailed(true) });
    wind.setStyle(style.current);
    if (blended.current) wind.setField(blended.current);
    overlay.current = wind;
    return () => { wind.remove(); overlay.current = null; };
  }, [map, particles]);

  useEffect(() => {
    style.current = { speed: settings.speed, trail: settings.trail, density: settings.density };
    overlay.current?.setStyle(style.current);
    writeStored(STORE, settings);
  }, [settings]);

  // Which run, and so which times. A new run lands every six hours.
  useEffect(() => {
    let cancelled = false;
    const load = () => fetch(apiUrl('/api/world/weather/wind'))
      .then((r) => (r.ok ? r.json() : Promise.reject(new Error(`HTTP ${r.status}`))))
      .then((idx) => {
        if (cancelled) return;
        const run = Date.parse(idx?.run);
        if (!Number.isFinite(run) || !Array.isArray(idx?.times)) throw new Error('not a wind index');
        setUnavailable(null);
        if (run === runRef.current) return;
        runRef.current = run;
        frames.current.clear();
        failed.current.clear();
        setLoaded(new Set());
        setTimeline({ run, times: idx.times.map(Date.parse) });
      })
      .catch((e) => { if (!cancelled && !runRef.current) setUnavailable(e?.message || 'failed'); });
    load();
    const refresh = setInterval(load, 30 * 60_000);
    const tick = setInterval(() => setNow(Date.now()), 60_000);
    return () => { cancelled = true; clearInterval(refresh); clearInterval(tick); };
  }, []);

  const want = useCallback((t) => {
    if (t === undefined || frames.current.has(t) || fetching.current.has(t)) return;
    if (fetching.current.size >= MAX_FETCHES || (failed.current.get(t) ?? 0) > Date.now()) return;
    const run = runRef.current;
    fetching.current.add(t);
    fetch(apiUrl(`/api/world/weather/wind?run=${iso(run)}&time=${iso(t)}`))
      .then((r) => (r.ok ? r.json() : null))
      .then((field) => {
        if (run !== runRef.current) return;
        if (!field?.u) { failed.current.set(t, Date.now() + RETRY_MS); return; }
        frames.current.set(t, { ...field, u: Int16Array.from(field.u), v: Int16Array.from(field.v) });
        setLoaded(new Set(frames.current.keys()));
      })
      .catch(() => failed.current.set(t, Date.now() + RETRY_MS))
      .finally(() => {
        fetching.current.delete(t);
        // A slot freed: let the effect below ask for the next frame it wants.
        setLoaded((prev) => new Set(prev));
      });
  }, []);

  const first = timeline?.times[0] ?? 0;
  const last = timeline?.times.at(-1) ?? 0;
  const at = timeline ? Math.min(last, Math.max(first, time)) : time;
  const [i0, i1, w] = timeline ? bracketTime(timeline.times, at) : [0, 0, 0];

  // Draw the wind at the slider, and fetch what it needs next.
  useEffect(() => {
    if (!timeline) return;
    const { times } = timeline;
    want(times[i0]);
    want(times[i1]);
    for (let d = 1; d <= (playing ? 4 : 1); d++) {
      want(times[i1 + d]);
      if (!playing) want(times[i0 - d]);
    }
    const a = frames.current.get(times[i0]);
    const b = frames.current.get(times[i1]);
    if (!a && !b) return;
    blended.current = blendWind(a ?? b, b ?? a, a && b ? w : 0, blended.current);
    overlay.current?.setField(blended.current);
  }, [timeline, i0, i1, w, loaded, playing, want, particles]);

  // The wind at the middle of the map.
  useEffect(() => {
    const read = () => {
      const field = blended.current;
      if (!field) return;
      const { lng, lat } = map.getCenter();
      const s = sampleWind(field, lng, lat);
      const next = s ? describeWind(s) : null;
      setCentre((prev) => (prev && next && Math.abs(prev.speed - next.speed) < 0.05 && Math.abs(prev.from - next.from) < 1 ? prev : next));
    };
    const id = setInterval(read, CENTRE_MS);
    return () => clearInterval(id);
  }, [map]);

  // Play: the model clock runs at `rate` hours a second, and waits at a frame that hasn't arrived.
  useEffect(() => {
    if (!playing || !timeline) return undefined;
    const { times } = timeline;
    const end = times.at(-1);
    let raf = 0;
    let lastFrame = performance.now();
    const step = (frameAt) => {
      const dt = Math.min(frameAt - lastFrame, 100);
      lastFrame = frameAt;
      const next = Math.min(end, timeRef.current + dt * settings.rate * HOUR / 1000);
      const [a, b] = bracketTime(times, next);
      if (frames.current.has(times[a]) && frames.current.has(times[b])) {
        seek(next);
        if (next >= end) { setPlaying(false); return; }
      }
      raf = requestAnimationFrame(step);
    };
    raf = requestAnimationFrame(step);
    return () => cancelAnimationFrame(raf);
  }, [playing, timeline, settings.rate, seek]);

  const togglePlay = () => {
    if (!playing && timeline && at >= last) seek(first);
    setPlaying((p) => !p);
  };
  const stepFrame = (dir) => {
    if (!timeline) return;
    const { times } = timeline;
    const target = dir > 0 ? times.find((t) => t > at + 1) : times.findLast((t) => t < at - 1);
    if (target !== undefined) seek(target);
  };
  const update = (patch) => setSettings((s) => ({ ...s, ...patch }));

  const date = new Date(at);
  const rel = relative(at, now);
  const kind = rel === 'NOW' ? 'NOW' : at > now ? 'FORECAST' : 'PAST';
  const tone = kind === 'FORECAST' ? 'text-amber-300' : kind === 'NOW' ? 'text-neon-cyan' : 'text-osint-muted';
  const waiting = !!timeline && !(loaded.has(timeline.times[i0]) && loaded.has(timeline.times[i1]));
  const days = timeline ? dayMarks(first, last) : [];
  const centreBand = centre ? WIND_BANDS.findLast((b) => centre.speed >= b.from) ?? WIND_BANDS[0] : null;

  return (
    <BoxShell
      icon={LuWind} title="Wind" source="NOAA GFS 10 M"
      open={settings.open} playing={playing} tuning={tuning}
      onOpen={() => update({ open: true })}
      onFold={() => { setTuning(false); update({ open: false }); }}
      onTune={() => setTuning((o) => !o)}
      chip={timeline && (
        <>
          <span className="text-[10px] font-semibold tracking-wider text-neon-cyan tabular-nums">{DAYS[date.getDay()]} {clock(date)}</span>
          <span className={`text-[9px] tracking-wider tabular-nums ${tone}`}>{rel}</span>
        </>
      )}
      tune={(
        <>
          <div className="flex items-center gap-2">
            <span className="text-[8.5px] tracking-[0.16em] text-osint-muted">LOOK</span>
            <Choice label="How the wind is drawn" value={particles ? 'particles' : 'streamlines'} onChange={(look) => update({ look })}
              options={[{ value: 'streamlines', label: 'STREAMLINES' }, { value: 'particles', label: 'PARTICLES' }]} />
          </div>
          {glFailed && <span className="text-[8.5px] text-amber-300">WEBGL2 UNAVAILABLE — PARTICLES ONLY</span>}
          <Tune label="FLOW SPEED" value={settings.speed} min={0.25} max={3} step={0.05}
            format={(v) => `${v.toFixed(2)}×`} onChange={(speed) => update({ speed })} />
          <Tune label="TAIL" value={settings.trail} min={4} max={60} step={1}
            format={(v) => (v < 12 ? 'SHORT' : v < 30 ? 'MEDIUM' : 'LONG')} onChange={(trail) => update({ trail })} />
          <Tune label="DENSITY" value={settings.density} min={0.25} max={2} step={0.05}
            format={(v) => `${v.toFixed(2)}×`} onChange={(density) => update({ density })} />
          {particles && (
            <Legend title={`WIND SPEED · ${settings.unit.toUpperCase()}`} steps={WIND_BANDS.map((band) => ({
              color: `rgba(${band.rgb.join(',')},${band.alpha})`,
              value: String(Math.round(band.from * UNITS[settings.unit])),
              name: band.name,
            }))} />
          )}
          <div className="flex items-center gap-2">
            <Choice label="Wind speed unit" value={settings.unit} onChange={(unit) => update({ unit })}
              options={Object.keys(UNITS).map((unit) => ({ value: unit, label: unit.toUpperCase() }))} />
            <ResetButton onClick={() => setSettings((s) => ({ ...DEFAULTS, unit: s.unit, open: s.open, look: s.look }))} />
          </div>
        </>
      )}
    >
      {timeline ? (
        <TimeReadout at={date} rel={rel} note={rel !== 'NOW' ? kind : undefined} tone={tone} waiting={waiting} />
      ) : (
        <div className="min-h-[30px] pt-1 text-[10px] tracking-[0.16em] text-osint-muted">{unavailable ? `WIND DATA UNAVAILABLE (${unavailable}) — RETRYING` : 'LOADING NOAA GFS…'}</div>
      )}

      {timeline && (
        <AtCentre title={centreBand?.name}>
          {centre && centreBand ? (
            <>
              <LuNavigation2 className="w-3 h-3 shrink-0 text-neon-cyan"
                style={{ transform: `rotate(${centre.from + 180}deg)`, ...(particles ? { color: `rgb(${centreBand.rgb.join(',')})` } : {}) }} />
              <span className="text-neon-cyan">{Math.round(centre.speed * UNITS[settings.unit])} {settings.unit.toUpperCase()}</span>
              <span className="text-osint-muted">FROM {centre.point}</span>
            </>
          ) : <span className="text-osint-muted">—</span>}
        </AtCentre>
      )}

      <div className="mt-1 flex items-center gap-0.5">
        <IconButton label="Back three hours" onClick={() => stepFrame(-1)} disabled={!timeline || at <= first}><LuSkipBack className="w-4 h-4" /></IconButton>
        <IconButton label={playing ? 'Pause' : 'Play'} onClick={togglePlay} disabled={!timeline} active={playing}>
          {playing ? <LuPause className="w-4 h-4" /> : <LuPlay className="w-4 h-4" />}
        </IconButton>
        <IconButton label="Forward three hours" onClick={() => stepFrame(1)} disabled={!timeline || at >= last}><LuSkipForward className="w-4 h-4" /></IconButton>
        <div className="ml-auto flex items-center gap-0.5">
          {timeline && rel !== 'NOW' && <TextButton onClick={() => seek(Math.min(last, Math.max(first, Date.now())))}>NOW</TextButton>}
          <TextButton title="Playback speed: model hours per second"
            onClick={() => update({ rate: RATES[(RATES.indexOf(settings.rate) + 1) % RATES.length] })}>
            {settings.rate}H/S
          </TextButton>
        </div>
      </div>

      {timeline && (
        <TimeTrack
          first={first} last={last} now={now} at={at} step={HOUR}
          times={timeline.times} loaded={loaded}
          ticks={days.map((d) => d.at).filter((t) => t > first)}
          labels={days.filter((d) => d.label).map((d) => ({ at: d.mid, label: d.label }))}
          ariaLabel="Wind time"
          onSeek={(t) => { setPlaying(false); seek(t); }}
          onSpace={togglePlay}
        />
      )}
    </BoxShell>
  );
}

export default function WindLayer({ map, mapReady, layers }) {
  const visible = !!layers?.worldWind?.visible;
  if (!map || !mapReady || !visible) return null;
  return (
    <DockPortal map={map} order={2}>
      <WindBox map={map} />
    </DockPortal>
  );
}
