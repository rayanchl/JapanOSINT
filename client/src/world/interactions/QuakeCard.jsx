/**
 * The earthquake card: the cross-section picture (magnitude, the focus at its
 * real depth with waves leaving it, the fault diagram when USGS has a moment
 * tensor), then shaking (ShakeMap MMI or JMA 震度), and the aftershocks.
 *
 * Ported from OSIRIS src/lib/popup-visuals.ts (quakeVisual, sequenceChart)
 * as React SVG (MIT). The JMA rows are a JapanOSINT addition.
 */
import { useMemo, useState } from 'react';
import { CardShell, Field } from './cardBits.jsx';
import { isSafeUrl } from '../../utils/safeUrl.js';
import {
  SHINDO_CLASSES, beachballDataUrl, depthClass, depthY, faultType, mmiColor, mmiRoman, mmiWord, shindoClass,
} from './quakeMath.js';

const ACCENT = '#CF7F40';

export function QuakeVisual({ mag, magType, depthKm, beachball, className }) {
  const magText = Number.isFinite(mag) ? mag.toFixed(1) : '?';
  const ground = 24;
  const right = beachball ? 222 : 288;
  const hx = 126 + (right - 126) * 0.55;
  const hy = depthY(depthKm, ground, 56);
  const depthText = Number.isFinite(depthKm) ? `${depthKm < 10 ? depthKm.toFixed(1) : Math.round(depthKm)} km` : '';
  return (
    <div className="world-visual relative h-24 overflow-hidden border-y border-white/5 bg-[#0B0907]">
      <svg viewBox="0 0 300 96" width="100%" height="96" preserveAspectRatio="xMidYMid slice" aria-hidden="true" style={{ display: 'block' }}>
        <defs>
          <linearGradient id="wq-sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stopColor="#0B0907" /><stop offset="1" stopColor="#140F0B" /></linearGradient>
          <clipPath id="wq-crust"><rect x="120" y={ground} width={right - 120 + 4} height={96 - ground} /></clipPath>
        </defs>
        <rect width="300" height="96" fill="url(#wq-sky)" />
        <text x="14" y="58" fill="#F1E7D6" fontSize="38" fontWeight="700" fontFamily="monospace">{magText}</text>
        <text x="16" y="22" fill="#8C7A66" fontSize="9" letterSpacing="1.5" fontFamily="monospace">MAGNITUDE{magType ? ` · ${String(magType).toUpperCase()}` : ''}</text>
        {className && <text x="16" y="78" fill="#CB9C55" fontSize="10" letterSpacing="1.5" fontFamily="monospace">{className.toUpperCase()}</text>}
        <g clipPath="url(#wq-crust)">
          {[38, 52, 66, 80].map((y, i) => (
            <path key={y} d={`M126 ${y} Q ${(126 + right) / 2} ${y + (i % 2 ? 3 : -3)} ${right} ${y}`} stroke="#2A231D" strokeWidth="1" fill="none" />
          ))}
          {[0, 0.8, 1.6].map((b) => (
            <circle key={b} className="world-anim" cx={hx} cy={hy} r="3" fill="none" stroke={ACCENT} strokeWidth="1.2">
              <animate attributeName="r" values="3;54" dur="2.4s" begin={`${b}s`} repeatCount="indefinite" />
              <animate attributeName="opacity" values="0.85;0" dur="2.4s" begin={`${b}s`} repeatCount="indefinite" />
            </circle>
          ))}
        </g>
        <line x1="122" y1={ground} x2={right + 2} y2={ground} stroke="#6B5A48" strokeWidth="1.2" />
        <path d={`M${hx - 4} ${ground - 7} L${hx + 4} ${ground - 7} L${hx} ${ground - 1} Z`} fill="#CB9C55" />
        <line x1={hx} y1={ground} x2={hx} y2={hy} stroke="#8C7A66" strokeWidth="1" strokeDasharray="2 2" />
        <circle cx={hx} cy={hy} r="3.5" fill="#E08A48" />
        {depthText && (
          <text x={hx + 8} y={Math.min(78, hy + 4)} fill="#C9B9A2" fontSize="10" stroke="#0B0907" strokeWidth="3" paintOrder="stroke" fontFamily="monospace">
            {depthText}
            <tspan x={hx + 8} dy="11" fill="#8C7A66" fontSize="9">{depthClass(depthKm)}</tspan>
          </text>
        )}
      </svg>
      {beachball && <img src={beachball} alt="Fault-plane solution" className="absolute right-3.5 top-1/2 h-[58px] w-[58px] -translate-y-1/2" />}
    </div>
  );
}

export function SequenceChart({ mainMag, mainTime, events, minMag, now: nowProp }) {
  const [openedAt] = useState(() => Date.now());
  const now = nowProp ?? openedAt;
  const W = 272, H = 64, top = 8, base = 56;
  const span = Math.max(60_000, now - mainTime);
  const hi = Math.max(minMag + 1, Math.ceil(Math.max(mainMag, ...events.map((e) => e.mag))));
  const x = (t) => 2 + ((t - mainTime) / span) * (W - 4);
  const y = (m) => base - ((m - minMag) / (hi - minMag)) * (base - top);
  const tone = (m) => (m >= mainMag - 1.5 ? ACCENT : m >= 4 ? '#B9925C' : '#7E7262');
  const first = Math.ceil(minMag);
  const every = hi - first > 3 ? 2 : 1;
  const grid = [];
  for (let m = first; m <= hi; m++) {
    grid.push(
      <g key={`g${m}`}>
        <line x1="0" x2={W} y1={y(m)} y2={y(m)} stroke="#1E1A16" />
        {(hi - m) % every === 0 && <text x={W - 1} y={y(m) - 2} textAnchor="end" fill="#5E554A" fontSize="8">M{m}</text>}
      </g>,
    );
  }
  const big = events.reduce((b, e) => (!b || e.mag > b.mag ? e : b), null);
  return (
    <svg viewBox={`0 0 ${W} ${H}`} width="100%" aria-hidden="true">
      {grid}
      <line x1="0" x2={W} y1={base} y2={base} stroke="#3A322A" />
      {[...events].sort((a, b) => a.mag - b.mag).map((e, i) => (
        <g key={i}>
          <line x1={x(e.t)} x2={x(e.t)} y1={base} y2={y(e.mag)} stroke={tone(e.mag)} strokeOpacity="0.55" />
          <circle cx={x(e.t)} cy={y(e.mag)} r={e.mag >= 4 ? 2 : 1.4} fill={tone(e.mag)} />
        </g>
      ))}
      <line x1="2" x2="2" y1={base} y2={y(mainMag)} stroke="#E08A48" strokeWidth="2" />
      <circle cx="2" cy={y(mainMag)} r="3" fill="#E08A48" />
      {big && (
        <text x={Math.min(W - 34, x(big.t) + 5)} y={y(big.mag) + 3} fill="#D9C8AE" fontSize="9" stroke="#0B0907" strokeWidth="3" paintOrder="stroke">
          M{big.mag.toFixed(1)}
        </text>
      )}
    </svg>
  );
}

function fmtTime(ms) {
  if (!Number.isFinite(ms)) return '—';
  return new Date(ms).toLocaleString('en-GB', { timeZone: 'UTC', dateStyle: 'medium', timeStyle: 'short' }) + ' UTC';
}

function ago(ms) {
  if (!Number.isFinite(ms)) return '';
  const s = (Date.now() - ms) / 1000;
  if (s < 3600) return `${Math.max(1, Math.round(s / 60))} min ago`;
  if (s < 172800) return `${Math.round(s / 3600)} h ago`;
  return `${Math.round(s / 86400)} d ago`;
}

const Loading = ({ children }) => <div className="px-2.5 py-1 text-[9px] font-mono tracking-[0.1em] text-osint-muted animate-pulse">{children}</div>;

export default function QuakeCard({ quake, details, onClose }) {
  const d = details || {};
  const beachball = useMemo(
    () => (d.fault ? beachballDataUrl(d.fault.strike, d.fault.dip, d.fault.rake) : ''),
    [d.fault],
  );
  const jmaEvent = d.jma?.event;
  const mag = Number.isFinite(quake.mag) ? quake.mag : jmaEvent?.magnitude;
  const depth = Number.isFinite(quake.depthKm) ? quake.depthKm : jmaEvent?.depth_km;
  const maxShindo = shindoClass(jmaEvent?.max_intensity ?? quake.maxIntensity);
  const title = quake.place || jmaEvent?.place || 'Earthquake';
  const source = quake.kind === 'usgs' ? (quake.jmaToo ? 'USGS + JMA' : 'USGS') : 'JMA';
  const className = quake.kind === 'usgs'
    ? (d.fault ? faultType(d.fault.rake) : '')
    : (maxShindo ? `Max 震度 ${maxShindo.label}` : '');

  return (
    <CardShell
      title={title}
      subtitle={`${source} · ${fmtTime(quake.time)}${quake.time ? ` · ${ago(quake.time)}` : ''}`}
      icon="◉"
      accent={ACCENT}
      onClose={onClose}
      label={`Earthquake ${title}`}
    >
      <QuakeVisual mag={mag} magType={d.magType || quake.magType} depthKm={depth} beachball={beachball} className={className} />

      <div className="grid grid-cols-2 gap-x-2.5 gap-y-2 px-2.5 py-2.5">
        <Field label="MAGNITUDE" value={Number.isFinite(mag) ? `M${Number(mag).toFixed(1)}` : '—'} color={ACCENT} />
        <Field label="DEPTH" value={Number.isFinite(depth) ? `${Math.round(depth)} km` : '—'} sub={depthClass(depth)} />
        <Field label="LATITUDE" value={Number.isFinite(quake.lat) ? `${quake.lat.toFixed(3)}°` : '—'} />
        <Field label="LONGITUDE" value={Number.isFinite(quake.lng) ? `${quake.lng.toFixed(3)}°` : '—'} />
        {quake.kind === 'usgs' && (
          <Field
            label="SHAKEMAP MAX"
            value={d.maxMmi ? `${mmiRoman(d.maxMmi)} · ${mmiWord(d.maxMmi)}` : d.recordPending ? '…' : '—'}
            color={d.maxMmi ? mmiColor(d.maxMmi) : undefined}
          />
        )}
        {quake.kind === 'usgs' && <Field label="FAULT" value={d.fault ? faultType(d.fault.rake) : d.recordPending ? '…' : '—'} sub={d.fault ? `strike ${Math.round(d.fault.strike)}° dip ${Math.round(d.fault.dip)}°` : undefined} />}
        {(quake.kind === 'jma' || quake.jmaToo) && <Field label="MAX 震度" value={maxShindo ? maxShindo.label : '—'} color={maxShindo?.color} />}
        {(quake.kind === 'jma' || quake.jmaToo) && <Field label="STATIONS" value={d.jma ? String(d.jma.stationCount) : d.jmaPending ? '…' : '—'} />}
        {quake.tsunami && <Field label="TSUNAMI" value="Flag set" color="#5E9DAE" />}
        {(d.pagerAlert || quake.alert) && <Field label="PAGER" value={String(d.pagerAlert || quake.alert).toUpperCase()} />}
      </div>

      {quake.kind === 'usgs' && (
        <div className="border-t border-white/5 px-2.5 py-2">
          <div className="text-[8px] font-mono tracking-[0.15em] text-osint-muted">SHAKEMAP (MMI CONTOURS)</div>
          {d.shakemap ? (
            <div className="mt-1 flex h-2 overflow-hidden rounded">
              {Array.from({ length: Math.max(1, (d.shakemapTop ?? 2) - 1) }, (_, i) => i + 2).map((v) => (
                <div key={v} className="flex-1" style={{ background: mmiColor(v) }} title={`MMI ${mmiRoman(v)}`} />
              ))}
            </div>
          ) : d.recordPending || d.shakemapPending ? <Loading>READING USGS EVENT RECORD…</Loading>
            : <div className="text-[10px] text-osint-muted">No ShakeMap for this event.</div>}
          {d.shakemap && <div className="mt-0.5 flex justify-between text-[8px] font-mono text-osint-muted"><span>II weak</span><span>{mmiRoman(d.shakemapTop ?? 2)} {mmiWord(d.shakemapTop ?? 2)}</span></div>}
          {d.reviewed !== undefined && <div className="mt-1 text-[8px] font-mono text-osint-muted">{d.reviewed ? 'REVIEWED SOLUTION' : 'AUTOMATIC SOLUTION'}</div>}
        </div>
      )}

      {(quake.kind === 'jma' || quake.jmaToo) && (
        <div className="border-t border-white/5 px-2.5 py-2">
          <div className="text-[8px] font-mono tracking-[0.15em] text-osint-muted">JMA OBSERVED INTENSITY (震度)</div>
          {d.jmaPending && <Loading>READING JMA REPORT…</Loading>}
          {d.jma && (
            <>
              <div className="mt-1 flex flex-wrap gap-1">
                {SHINDO_CLASSES.filter((c) => d.jma.counts?.[c.key]).reverse().map((c) => (
                  <span key={c.key} className="rounded px-1 py-[1px] text-[9px] font-mono text-black" style={{ background: c.color }}>
                    {c.label} × {d.jma.counts[c.key]}
                  </span>
                ))}
              </div>
              {jmaEvent?.headline && <div className="mt-1 text-[10px] text-osint-muted">{jmaEvent.headline}</div>}
              {isSafeUrl(jmaEvent?.url) && <a href={jmaEvent.url} target="_blank" rel="noopener noreferrer" className="mt-1 block text-[9px] font-mono text-neon-cyan/80 hover:text-accent">JMA REPORT JSON ↗</a>}
            </>
          )}
          {!d.jmaPending && !d.jma && (
            <div className="text-[10px] text-osint-muted">
              {quake.seed ? 'Sample record: no JMA report to read.' : `No station report found (${d.jmaError || 'not in JMA recent list'}).`}
            </div>
          )}
        </div>
      )}

      {quake.kind === 'usgs' && (d.sequencePending || d.sequence) && (
        <div className="border-t border-white/5 px-2.5 py-2">
          <div className="text-[8px] font-mono tracking-[0.15em] text-osint-muted">
            AFTERSHOCKS ≥ M{d.sequence?.minMag ?? 2.5} WITHIN {d.sequence?.radiusKm ?? '…'} KM
          </div>
          {d.sequencePending ? <Loading>COUNTING…</Loading> : d.sequence.events.length ? (
            <>
              <div className="text-[11px] font-mono text-osint-text">{d.sequence.events.length}{d.sequence.capped ? '+' : ''} events</div>
              <SequenceChart mainMag={mag} mainTime={quake.time} events={d.sequence.events} minMag={d.sequence.minMag} />
            </>
          ) : <div className="text-[10px] text-osint-muted">None recorded so far.</div>}
        </div>
      )}

      {(isSafeUrl(quake.url) || quake.kind === 'usgs') && (
        <a
          href={isSafeUrl(quake.url) ? quake.url : `https://earthquake.usgs.gov/earthquakes/eventpage/${encodeURIComponent(quake.id)}`}
          target="_blank"
          rel="noopener noreferrer"
          className="block border-t border-white/5 px-2.5 py-2 text-center text-[9px] font-mono tracking-[0.15em] hover:bg-osint-panel"
          style={{ color: ACCENT }}
        >
          EVENT PAGE ↗
        </a>
      )}
    </CardShell>
  );
}
