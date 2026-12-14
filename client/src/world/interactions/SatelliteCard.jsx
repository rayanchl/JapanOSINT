/**
 * Selected satellite readout: name, NORAD id, real altitude, speed, heading,
 * period, inclination and orbital shell, with the ground below it, refreshed
 * every second from SGP4.
 *
 * Ported from OSIRIS src/components/SatelliteCard.tsx (MIT). OSIRIS follows
 * server-sampled ephemerides; here the TLE in the feature is propagated in the
 * browser with satellite.js. The 3D-model toggle is not ported.
 */
import { useEffect, useMemo, useState } from 'react';
import { CardShell, Field, LiveBadge, colorSafe, compass } from './cardBits.jsx';
import ViewBelow from './ViewBelow.jsx';
import { formatPeriod, inclinationDeg, periodMinutes, regime, satState } from './satelliteMath.js';

export default function SatelliteCard({ sat, onClose, onLive }) {
  const accent = colorSafe(sat.color, '#ba68c8');
  const [live, setLive] = useState(() => satState(sat.rec));
  useEffect(() => {
    const tick = () => {
      const s = satState(sat.rec, new Date());
      setLive(s);
      if (s) onLive?.(s);
    };
    tick();
    const t = setInterval(tick, 1000);
    return () => clearInterval(t);
  }, [sat.rec, onLive]);

  const period = useMemo(() => periodMinutes(sat.rec), [sat.rec]);
  const inc = useMemo(() => inclinationDeg(sat.rec) ?? sat.inclination, [sat.rec, sat.inclination]);
  const lat = live?.lat ?? sat.lat;
  const lng = live?.lng ?? sat.lng;
  const alt = live?.altKm ?? sat.altKm ?? 400;
  const shell = regime(alt);

  return (
    <CardShell
      title={sat.name || `NORAD ${sat.norad}`}
      subtitle={sat.category ? String(sat.category).toUpperCase() : 'SATELLITE'}
      icon="🛰"
      accent={accent}
      onClose={onClose}
      label={`Satellite ${sat.name}`}
      badge={<LiveBadge live={!!live} accent={accent} text="NO ORBIT" />}
    >
      <ViewBelow lat={lat} lng={lng} altKm={alt} headingDeg={live?.headingDeg ?? null} accent={accent} />
      <div className="grid grid-cols-2 gap-x-2.5 gap-y-2 border-t border-white/5 px-2.5 py-2.5">
        <Field label="ALTITUDE" value={`${Math.round(alt).toLocaleString()} km`} color={accent} />
        <Field
          label="VELOCITY"
          value={live?.speedKmS ? `${live.speedKmS.toFixed(2)} km/s` : '—'}
          sub={live?.speedKmS ? `${Math.round(live.speedKmS * 3600).toLocaleString()} km/h` : undefined}
          color={accent}
        />
        <Field label="HEADING" value={live ? (live.headingDeg === null ? 'Holds station' : `${Math.round(live.headingDeg)}° ${compass(live.headingDeg)}`) : '—'} />
        <Field label="PERIOD" value={formatPeriod(period)} />
        <Field label="INCLINATION" value={Number.isFinite(inc) ? `${inc.toFixed(2)}°` : '—'} />
        <Field label="ORBIT" value={shell.label} sub={shell.note} color={accent} />
        <Field label="LATITUDE" value={`${lat.toFixed(3)}°`} />
        <Field label="LONGITUDE" value={`${lng.toFixed(3)}°`} />
        <Field label="NORAD ID" value={sat.norad ? String(sat.norad) : '—'} wide />
      </div>
      {sat.norad && (
        <a
          href={`https://www.n2yo.com/satellite/?s=${encodeURIComponent(sat.norad)}`}
          target="_blank"
          rel="noopener noreferrer"
          className="block border-t border-white/5 px-2.5 py-2 text-center text-[9px] font-mono tracking-[0.15em] hover:bg-osint-panel"
          style={{ color: accent }}
        >
          TRACK ON N2YO ↗
        </a>
      )}
    </CardShell>
  );
}
