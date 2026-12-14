/**
 * Map feature "liveClouds" (toggle worldClouds):
 *
 *                 Live Clouds. World: NOAA GMGSI (every geostationary weather
 *                 satellite, hourly, via nowCOAST WMS), histogram-matched,
 *                 clear-sky-keyed and lit from the north-west in a worker
 *                 (ported from OSIRIS src/lib/live-clouds*.ts, MIT).
 *                 Asia-Pacific option: JMA Himawari-9 full-disk B13 IR,
 *                 10-minute, alpha-keyed in the same worker.
 *                 Deviation from OSIRIS: OSIRIS lifts the cloud into a 3D mesh
 *                 at altitude with cast shadows (MapLibre 5 custom layer on the
 *                 globe). Here (MapLibre 6, flat mercator) the clouds are a lit, alpha-keyed
 *                 raster layer served through a custom protocol instead.
 * Re-adds its source/layer after a basemap switch ('style.load').
 */
import { useEffect, useMemo, useState } from 'react';
import { LuCloud } from 'react-icons/lu';
import { BoxShell, Choice, DockPortal, ResetButton, TimeReadout, Tune } from '../weather/TimeBox.jsx';
import { CLOUDS_LAYER, CLOUDS_MAX_ZOOM, frameTime } from '../weather/liveClouds.js';
import { cloudOpacityExpression, cloudSourceSpec } from '../weather/cloudSources.js';
import { registerCloudsProtocol } from '../weather/cloudsProtocol.js';
import { himawariFrames } from '../weather/frames.js';
import { MIN, ago, readStored, writeStored } from '../weather/time.js';

const CLOUDS_SOURCE = 'world-clouds-source';
const CLOUD_STORE = 'japanosint.world.clouds';
const CLOUD_DEFAULTS = { source: 'gmgsi', opacity: 0.85, open: true };

function firstSymbol(map) {
  const id = map.getStyle()?.layers?.find((l) => l.type === 'symbol')?.id;
  return id && map.getLayer(id) ? id : undefined;
}

function CloudsBox({ map }) {
  const [settings, setSettings] = useState(() => readStored(CLOUD_STORE, CLOUD_DEFAULTS, (s, out) => {
    if (s.source === 'gmgsi' || s.source === 'himawari') out.source = s.source;
    if (typeof s.opacity === 'number') out.opacity = Math.min(1, Math.max(0.2, s.opacity));
    if (typeof s.open === 'boolean') out.open = s.open;
  }));
  const [tuning, setTuning] = useState(false);
  const [gmgsiTime, setGmgsiTime] = useState(() => frameTime());
  const [himawari, setHimawari] = useState(null);
  const [error, setError] = useState(null);
  const [now, setNow] = useState(() => Date.now());
  const [styleGen, setStyleGen] = useState(0);
  const update = (patch) => setSettings((s) => ({ ...s, ...patch }));

  useEffect(() => { writeStored(CLOUD_STORE, settings); }, [settings]);
  useEffect(() => { registerCloudsProtocol(); }, []);

  // New frames: GMGSI hourly, Himawari every ten minutes.
  useEffect(() => {
    let cancelled = false;
    const poll = () => {
      setNow(Date.now());
      setGmgsiTime(frameTime());
      if (settings.source !== 'himawari') return;
      himawariFrames()
        .then((body) => {
          if (cancelled || !body?.frames?.length) return;
          setError(null);
          const f = body.frames.at(-1);
          setHimawari((prev) => (prev?.validtime === f.validtime ? prev : { ...f, tiles: body.tiles, minzoom: body.minzoom, maxzoom: body.maxzoom }));
        })
        .catch((err) => { if (!cancelled) setError(err.message); });
    };
    poll();
    const id = setInterval(poll, 5 * MIN);
    return () => { cancelled = true; clearInterval(id); };
  }, [settings.source]);

  useEffect(() => {
    const onStyle = () => setStyleGen((g) => g + 1);
    map.on('style.load', onStyle);
    return () => map.off('style.load', onStyle);
  }, [map]);

  const frame = useMemo(() => (settings.source === 'himawari' ? himawari : { time: gmgsiTime }), [settings.source, himawari, gmgsiTime]);

  // (Re)build the source when the frame or imagery changes; remove when off.
  useEffect(() => {
    if (!frame) return undefined;
    const add = () => {
      try {
        if (!map.isStyleLoaded()) return;
        if (map.getLayer(CLOUDS_LAYER)) map.removeLayer(CLOUDS_LAYER);
        if (map.getSource(CLOUDS_SOURCE)) map.removeSource(CLOUDS_SOURCE);
        map.addSource(CLOUDS_SOURCE, cloudSourceSpec(settings.source, frame));
        map.addLayer({
          id: CLOUDS_LAYER, type: 'raster', source: CLOUDS_SOURCE,
          paint: { 'raster-opacity': cloudOpacityExpression(settings.opacity), 'raster-fade-duration': 300 },
        }, firstSymbol(map));
      } catch (err) {
        console.warn('[world/clouds]', err.message);
      }
    };
    add();
    return () => {
      try {
        if (map.getLayer(CLOUDS_LAYER)) map.removeLayer(CLOUDS_LAYER);
        if (map.getSource(CLOUDS_SOURCE)) map.removeSource(CLOUDS_SOURCE);
      } catch { /* style gone */ }
    };
    // opacity handled below without a rebuild
  }, [map, frame, settings.source, styleGen]); // eslint-disable-line react-hooks/exhaustive-deps

  useEffect(() => {
    try { if (map.getLayer(CLOUDS_LAYER)) map.setPaintProperty(CLOUDS_LAYER, 'raster-opacity', cloudOpacityExpression(settings.opacity)); } catch { /* style mid-swap */ }
  }, [map, settings.opacity, styleGen]);

  const at = frame ? new Date(settings.source === 'himawari' ? frame.time : Date.parse(frame.time)) : null;
  const rel = at ? ago(now - at.getTime()) : '';
  const label = settings.source === 'himawari' ? 'JMA HIMAWARI-9 B13' : 'NOAA GMGSI';

  return (
    <BoxShell
      icon={LuCloud} title="Clouds" source={label}
      open={settings.open} playing={false} tuning={tuning}
      onOpen={() => update({ open: true })}
      onFold={() => { setTuning(false); update({ open: false }); }}
      onTune={() => setTuning((o) => !o)}
      chip={at && <span className="text-[9px] tracking-wider text-osint-muted tabular-nums">{rel}</span>}
      tune={(
        <div className="flex items-end gap-2">
          <div className="flex-1"><Tune label="OPACITY" value={settings.opacity} min={0.2} max={1} step={0.05}
            format={(v) => `${Math.round(v * 100)}%`} onChange={(opacity) => update({ opacity })} /></div>
          <ResetButton onClick={() => setSettings((s) => ({ ...CLOUD_DEFAULTS, open: s.open, source: s.source }))} />
        </div>
      )}
    >
      <div className="flex items-center gap-2 mb-1">
        <Choice label="Cloud imagery" value={settings.source} onChange={(source) => update({ source })}
          options={[{ value: 'gmgsi', label: 'WORLD · GMGSI' }, { value: 'himawari', label: 'ASIA-PAC · HIMAWARI' }]} />
      </div>
      {at ? (
        <TimeReadout at={at} rel={rel} tone="text-osint-muted"
          note={settings.source === 'himawari' ? 'Z3–5 ONLY' : `HOURLY · ≤Z${CLOUDS_MAX_ZOOM}`} />
      ) : (
        <div className="min-h-[30px] pt-1 text-[10px] tracking-[0.16em] text-osint-muted">{error ? `HIMAWARI UNAVAILABLE (${error}) — RETRYING` : 'LOADING…'}</div>
      )}
    </BoxShell>
  );
}

export default function LiveClouds({ map, mapReady, layers }) {
  if (!map || !mapReady) return null;
  const clouds = !!layers?.worldClouds?.visible;
  return (
    <>
      {clouds && <DockPortal map={map} order={3}><CloudsBox map={map} /></DockPortal>}
    </>
  );
}

