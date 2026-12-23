import React from 'react';
import { useNavigate } from 'react-router';
import { LuEye, LuSearch, LuUserRound } from 'react-icons/lu';
import { entityVisual, TAG_RADIUS } from '../../utils/entityVisuals.js';
import { cx } from '../ui/kit.jsx';
import { useLink, linkClass } from './LinkHover.jsx';
import { entityProfilePath } from './EntityChips.jsx';

// Escape a literal value for use in a RegExp (no \b — CJK has no word
// boundaries; OSINTsaas used value-literal matching for the same reason).
function esc(s) {
  return String(s).replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
}

/** One highlighted mention: a tinted tag with the pivot eye (the same eye,
 *  title and action as every EntityPill); hover opens a small card (type,
 *  value, pivot, profile) and rings the entity's tags in the site accent. */
function Mention({ text, entity, searched, onPivot }) {
  const navigate = useNavigate();
  const v = entityVisual(entity.type);
  const Icon = v.icon;
  const { state, bind } = useLink({ kind: 'entity', value: entity.value });
  return (
    <span className="group/m relative inline-block align-baseline" {...bind}>
      <span className={cx('group inline-flex items-center gap-0.5 pl-1 border transition-all', onPivot ? 'pr-0.5' : 'pr-1', TAG_RADIUS, v.color, linkClass(state))}>
        <button
          type="button"
          title={`${v.label}: ${entity.value}${searched ? ' (searched)' : ''}`}
          onClick={() => navigate(entityProfilePath(entity))}
          className="text-left"
        >
          {text}
        </button>
        {onPivot && (
          <button
            type="button"
            title="Pivot — run a new investigation on this entity"
            aria-label={`Pivot on ${entity.value}`}
            onClick={() => onPivot(entity.value)}
            className="flex-shrink-0 inline-flex items-center justify-center p-0.5 rounded-full opacity-50 group-hover:opacity-100 focus-visible:opacity-100 transition-opacity hover:bg-osint-text/10"
          >
            <LuEye size={12} aria-hidden="true" />
          </button>
        )}
      </span>
      <span className="absolute left-1/2 top-full z-40 -translate-x-1/2 pt-1 invisible opacity-0 group-hover/m:visible group-hover/m:opacity-100 group-focus-within/m:visible group-focus-within/m:opacity-100 transition-opacity delay-100">
        <span className="flex flex-col gap-1.5 min-w-[180px] rounded-md border border-osint-border bg-osint-panel p-2 shadow-xl text-xs not-italic">
          <span className="flex items-center gap-1.5 min-w-0">
            <span className={cx('inline-flex items-center gap-1 px-1.5 py-0.5 border font-mono text-[10px] uppercase', TAG_RADIUS, v.color)}>
              <Icon size={10} /> {v.label}
            </span>
            <span className="truncate text-osint-text font-medium max-w-[180px]">{entity.value}</span>
          </span>
          <span className="flex gap-1">
            {onPivot && (
              <button type="button" onClick={() => onPivot(entity.value)} className="flex-1 inline-flex items-center justify-center gap-1 rounded border border-accent/40 bg-accent/15 px-2 py-1 text-[11px] text-accent hover:bg-accent/25">
                <LuSearch size={11} /> Search entity
              </button>
            )}
            <button type="button" onClick={() => navigate(entityProfilePath(entity))} className="inline-flex items-center justify-center gap-1 rounded border border-osint-border px-2 py-1 text-[11px] text-osint-muted hover:text-osint-text">
              <LuUserRound size={11} /> Profile
            </button>
          </span>
        </span>
      </span>
    </span>
  );
}

/**
 * Port of OSINTsaas EntityHighlighter: render `text` with the run's entity
 * values wrapped in type-coloured mentions. `searched` is a Set of lower-cased
 * values some service was called for.
 */
export default function EntityHighlighter({ text, entities = [], onPivot, searched }) {
  if (!text) return null;
  const uniq = [];
  const seen = new Set();
  for (const e of entities) {
    const val = String(e?.value || '').trim();
    if (val.length < 2 || seen.has(val.toLowerCase())) continue;
    seen.add(val.toLowerCase());
    uniq.push(e);
  }
  if (uniq.length === 0) return <>{text}</>;
  uniq.sort((a, b) => String(b.value).length - String(a.value).length);

  const re = new RegExp(`(${uniq.map((e) => esc(String(e.value).trim())).join('|')})`, 'gi');
  const byVal = new Map(uniq.map((e) => [String(e.value).trim().toLowerCase(), e]));
  const parts = String(text).split(re);

  return (
    <>
      {parts.map((part, i) => {
        const e = byVal.get(part.toLowerCase());
        if (!e) return <React.Fragment key={i}>{part}</React.Fragment>;
        return <Mention key={i} text={part} entity={e} onPivot={onPivot} searched={Boolean(searched?.has(part.toLowerCase()))} />;
      })}
    </>
  );
}
