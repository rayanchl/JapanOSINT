/**
 * Pieces shared by the quake, aircraft, satellite and dossier cards.
 *
 * Ported from OSIRIS src/components/CardBits.tsx (MIT); CardShell and the
 * one-card-at-a-time slot are JapanOSINT additions. The frame and labels are
 * the shared UI kit's (components/ui/kit.jsx: Card, SectionLabel, Button).
 */
import { useEffect, useRef } from 'react';
import { Button, Card, SectionLabel } from '../../components/ui/kit.jsx';

/** Only a literal hex colour reaches an inline style. */
export function colorSafe(value, fallback = '#00f0ff') {
  return /^#[0-9a-fA-F]{3,8}$/.test(String(value ?? '')) ? String(value) : fallback;
}

const COMPASS = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'];
export function compass(deg) {
  return COMPASS[Math.round((((deg % 360) + 360) % 360) / 45) % 8];
}

export function Field({ label, value, sub, color, wide = false }) {
  return (
    <div className={`min-w-0 ${wide ? 'col-span-2' : ''}`}>
      <SectionLabel>{label}</SectionLabel>
      <div className="truncate text-[11px] font-mono tabular-nums text-osint-text" style={color ? { color } : undefined} title={String(value)}>
        {value}
      </div>
      {sub && <div className="truncate text-[9px] font-mono tabular-nums text-osint-muted">{sub}</div>}
    </div>
  );
}

const SLOT_EVENT = 'japanosint:worldcard';

/**
 * One interaction card at a time: opening one asks the others to close.
 * Call `claim()` when your card opens; `onRelease` runs when another opens.
 */
export function useCardSlot(owner, open, onRelease) {
  const release = useRef(onRelease);
  useEffect(() => { release.current = onRelease; });
  useEffect(() => {
    if (!open) return undefined;
    window.dispatchEvent(new CustomEvent(SLOT_EVENT, { detail: { owner } }));
    const onOther = (e) => { if (e.detail?.owner !== owner) release.current?.(); };
    const onKey = (e) => { if (e.key === 'Escape') release.current?.(); };
    window.addEventListener(SLOT_EVENT, onOther);
    window.addEventListener('keydown', onKey);
    return () => {
      window.removeEventListener(SLOT_EVENT, onOther);
      window.removeEventListener('keydown', onKey);
    };
  }, [owner, open]);
}

/** The card frame: a kit Card with an accent rule, title row with icon, badge and close button. */
export function CardShell({ title, subtitle, icon, accent = '#00f0ff', badge, onClose, children, label, width = 'w-[290px]' }) {
  const a = colorSafe(accent);
  return (
    <Card
      padded={false}
      className={`world-card pointer-events-auto absolute right-14 top-14 z-[35] ${width} max-h-[calc(100%-6.5rem)] overflow-y-auto overflow-x-hidden bg-osint-surface/95 shadow-[0_6px_20px_rgba(0,0,0,0.45)] backdrop-blur-md`}
      style={{ borderColor: `${a}44` }}
      role="dialog"
      aria-label={label || title}
      onContextMenu={(e) => e.stopPropagation()}
    >
      <div className="h-px w-full" style={{ background: `${a}99` }} />
      <div className="flex items-start gap-2 px-2.5 pt-2.5 pb-1">
        {icon && <span className="mt-[1px] flex-shrink-0 text-[13px] leading-none" style={{ color: a }}>{icon}</span>}
        <div className="min-w-0 flex-1">
          <div className="truncate text-[12px] font-bold leading-tight tracking-wide text-osint-text" title={title}>{title}</div>
          {subtitle && <div className="truncate text-[9px] font-mono tracking-[0.1em] text-osint-muted" title={subtitle}>{subtitle}</div>}
        </div>
        {badge}
        <Button size="sm" variant="ghost" onClick={onClose} aria-label="Close" title="Close (Esc)" className="-mr-1 -mt-1 flex-shrink-0">
          ×
        </Button>
      </div>
      {children}
    </Card>
  );
}

export function LiveBadge({ live, accent, text }) {
  const a = colorSafe(accent);
  if (live) {
    return (
      <span className="mt-[1px] flex flex-shrink-0 items-center gap-1 text-[8px] font-mono tracking-[0.15em]" style={{ color: a }}>
        <span className="h-1.5 w-1.5 animate-pulse rounded-full" style={{ background: a }} />
        LIVE
      </span>
    );
  }
  return text ? <span className="mt-[1px] flex-shrink-0 text-[8px] font-mono tracking-[0.12em] text-osint-muted">{text}</span> : null;
}

export function flyTo(lat, lon, zoom) {
  window.dispatchEvent(new CustomEvent('japanosint:flyto', { detail: { lat, lon, zoom } }));
}
