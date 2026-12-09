/**
 * OSIRIS — the small boxes that hold a weather layer's time and controls
 * (rain, wind, clouds, terrain). They stack in one dock at the bottom left of
 * the map, above the status bar and the cursor readout. Each folds to a chip
 * that still shows the time its layer is drawn at.
 *
 * Ported from OSIRIS src/components/TimeBox.tsx (MIT). The chrome is built on
 * the shared UI kit (components/ui/kit.jsx: Card, SectionLabel, Segmented,
 * Button) so the boxes read like every other panel of the site; react-icons
 * instead of lucide + framer-motion (not dependencies here).
 */
import { useState } from 'react';
import { createPortal } from 'react-dom';
import { LuChevronUp, LuChevronDown, LuSlidersHorizontal } from 'react-icons/lu';
import { DAYS, MONTHS, clock, zulu } from './time.js';
import { Button, Card, SectionLabel, Segmented, cx } from '../../components/ui/kit.jsx';

const DOCK_CLASS = 'world-weather-dock';

/** One dock per map container, shared by every weather feature; created on first use. */
function dockFor(map) {
  const host = map?.getContainer?.()?.parentElement;
  if (!host) return null;
  let dock = host.querySelector(`:scope > .${DOCK_CLASS}`);
  if (!dock) {
    dock = document.createElement('div');
    dock.className = `${DOCK_CLASS} absolute z-20 left-2 bottom-14 flex flex-col-reverse items-start gap-1.5 pointer-events-none font-mono`;
    host.appendChild(dock);
  }
  return dock;
}

export function useWeatherDock(map) {
  // Found (or made, idempotently) once per mount; the map never changes under a feature.
  const [node] = useState(() => dockFor(map));
  return node;
}

/** Render `children` into the weather dock, at a stable position (`order`, lowest first). */
export function DockPortal({ map, order, children }) {
  const dock = useWeatherDock(map);
  if (!dock) return null;
  return createPortal(<div style={{ order }} className="pointer-events-auto">{children}</div>, dock);
}

export function BoxShell({ icon: Icon, title, source, open, playing, tuning, chip, tune, onOpen, onFold, onTune, children }) {
  if (!open) {
    return (
      <button type="button" onClick={onOpen} title={`Show the ${title.toLowerCase()} controls`} className="group block text-left">
        <Card as="span" padded={false} className="flex items-center gap-2 h-7 pl-2 pr-1 bg-osint-surface/90 backdrop-blur-sm shadow-lg group-hover:border-accent/40 transition-colors">
          <Icon className={cx('w-3.5 h-3.5 text-neon-cyan', playing && 'animate-pulse')} />
          <SectionLabel>{title}</SectionLabel>
          {chip}
          <LuChevronUp className="w-3.5 h-3.5 text-osint-muted" />
        </Card>
      </button>
    );
  }
  return (
    <Card padded={false} className="w-[272px] bg-osint-surface/90 backdrop-blur-sm shadow-lg text-osint-text" role="group" aria-label={`${title} time and controls`}>
      <div className="flex items-center gap-1.5 h-7 pl-2 pr-1 border-b border-osint-border">
        <Icon className="w-3.5 h-3.5 text-neon-cyan" />
        <SectionLabel className="min-w-0 flex-1" right={<span className="truncate font-mono text-[9px] text-osint-muted">{source}</span>}>
          <span className="text-neon-cyan">{title}</span>
        </SectionLabel>
        <div className="flex items-center">
          {tune && (
            <IconButton label="Tune" onClick={onTune} active={tuning}><LuSlidersHorizontal className="w-3.5 h-3.5" /></IconButton>
          )}
          <IconButton label={`Hide the ${title.toLowerCase()} controls`} onClick={onFold}><LuChevronDown className="w-3.5 h-3.5" /></IconButton>
        </div>
      </div>
      {tuning && tune && <div className="px-2.5 py-2 flex flex-col gap-2 border-b border-osint-border">{tune}</div>}
      <div className="px-2.5 pt-1.5 pb-1 font-mono">{children}</div>
    </Card>
  );
}

/** The time in large type, and under it UTC, how far it is from now, and whether it's still loading. */
export function TimeReadout({ at, rel, note, tone = 'text-osint-muted', waiting, live }) {
  return (
    <div className="min-h-[30px]">
      <div className="text-[12px] leading-tight font-semibold tracking-wider text-neon-cyan tabular-nums">
        {DAYS[at.getDay()]} {at.getDate()} {MONTHS[at.getMonth()]} {clock(at)}
      </div>
      <div className="mt-0.5 flex items-baseline gap-1.5 whitespace-nowrap text-[9px] tracking-[0.12em] tabular-nums">
        <span className="text-osint-muted">{zulu(at)}</span>
        <span className={`flex items-center gap-1 ${tone}`}>
          {live && <span className="w-[5px] h-[5px] rounded-full bg-neon-cyan animate-pulse self-center" />}
          {rel}{note && ` · ${note}`}
        </span>
        {waiting && <span className="text-osint-muted animate-pulse">LOADING</span>}
      </div>
    </div>
  );
}

/** What the layer says at the middle of the map, at the slider's time. */
export function AtCentre({ title, children }) {
  return (
    <div className="mt-1 flex items-center gap-1.5 h-4 whitespace-nowrap text-[9px] tracking-[0.12em] tabular-nums overflow-hidden" title={title}>
      <span className="text-osint-muted">MAP CENTRE</span>
      {children}
    </div>
  );
}

/** Track: frames as dots (lit once loaded), ticks + labels under, a "now" mark, and a range input over the lot. */
export function TimeTrack({ first, last, now, at, step, times, loaded, ticks = [], labels = [], ariaLabel, onSeek, onSpace }) {
  const pct = (t) => (last > first ? ((t - first) / (last - first)) * 100 : 0);
  return (
    <div className="relative h-[30px] mx-1 mt-0.5">
      <div className="absolute inset-x-0 top-[10px] h-[3px] rounded-full overflow-hidden bg-osint-border">
        {now < last && (
          <div className="absolute inset-y-0 right-0"
            style={{ left: `${pct(Math.max(now, first))}%`, background: 'repeating-linear-gradient(90deg, rgba(0,240,255,0.35) 0 5px, transparent 5px 8px)' }} />
        )}
        <div className="absolute inset-y-0 bg-neon-cyan/50"
          style={{ left: `${Math.min(pct(at), pct(Math.min(now, last)))}%`, width: `${Math.abs(pct(at) - pct(Math.min(now, last)))}%` }} />
      </div>
      {times.map((t) => (
        <span key={t} className={`absolute top-[4px] w-[2px] h-[2px] -ml-px rounded-full ${loaded.has(t) ? 'bg-osint-text/70' : 'bg-osint-border'}`}
          style={{ left: `${pct(t)}%` }} />
      ))}
      {ticks.map((t) => <span key={t} className="absolute top-[8px] h-[8px] w-px bg-osint-muted/50" style={{ left: `${pct(t)}%` }} />)}
      {labels.map((l) => (
        <span key={l.at} className="absolute top-[17px] -translate-x-1/2 text-[8px] tracking-[0.08em] text-osint-muted whitespace-nowrap" style={{ left: `${pct(l.at)}%` }}>{l.label}</span>
      ))}
      {now >= first && now <= last && <span className="absolute top-[3px] h-[16px] w-px bg-neon-cyan/80" style={{ left: `${pct(now)}%` }} />}
      <input
        type="range" min={first} max={last} step={step} value={at}
        onChange={(e) => onSeek(Number(e.target.value))}
        onKeyDown={(e) => { if (e.key === ' ') { e.preventDefault(); onSpace?.(); } }}
        aria-label={ariaLabel}
        className="absolute inset-x-0 top-0 h-[22px] w-full opacity-0 cursor-pointer"
      />
      <span className="pointer-events-none absolute top-[5px] -ml-[6px] w-[12px] h-[12px] rounded-full bg-neon-cyan border-2 border-black/60"
        style={{ left: `${pct(at)}%` }} />
    </div>
  );
}

export function TextButton({ title, onClick, active, children }) {
  return (
    <Button size="sm" variant={active ? 'cyan' : 'ghost'} onClick={onClick} title={title} className="font-mono tabular-nums">
      {children}
    </Button>
  );
}

export function IconButton({ label, onClick, disabled, active, children }) {
  return (
    <button type="button" title={label} aria-label={label} onClick={onClick} disabled={disabled} aria-pressed={active}
      className={`flex w-6 h-6 shrink-0 rounded items-center justify-center transition-colors disabled:opacity-25 ${active ? 'text-neon-cyan bg-neon-cyan/15' : 'text-osint-muted hover:text-osint-text hover:bg-osint-panel'}`}>
      {children}
    </button>
  );
}

export function Tune({ label, value, min, max, step, format, onChange }) {
  return (
    <label className="flex flex-col gap-1 min-w-0">
      <SectionLabel right={<span className="font-mono text-[10px] text-neon-cyan tabular-nums">{format(value)}</span>}>{label}</SectionLabel>
      <input type="range" min={min} max={max} step={step} value={value}
        onChange={(e) => onChange(Number(e.target.value))} className="w-full h-1 cursor-pointer accent-cyan-400" />
    </label>
  );
}

/** A row of choices, one picked: the kit's Segmented control. */
export function Choice({ label, value, options, onChange }) {
  return (
    <div role="radiogroup" aria-label={label}>
      <Segmented size="sm" value={value} onChange={onChange} options={options} />
    </div>
  );
}

/** A colour scale: a swatch per step, and the value it starts at under it. */
export function Legend({ title, steps }) {
  return (
    <div className="flex flex-col gap-1">
      <SectionLabel>{title}</SectionLabel>
      <div className="flex">
        {steps.map((s) => (
          <div key={s.value + s.name} className="flex flex-col items-start gap-0.5 flex-1 min-w-0" title={s.name}>
            <span className="h-[5px] w-full" style={{ background: s.color }} />
            <span className="text-[8px] tabular-nums text-osint-muted">{s.value}</span>
          </div>
        ))}
      </div>
    </div>
  );
}

export function ResetButton({ onClick }) {
  return <Button size="sm" variant="ghost" onClick={onClick} className="ml-auto">Reset</Button>;
}
