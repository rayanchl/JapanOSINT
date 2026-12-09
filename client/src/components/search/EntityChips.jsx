import React from 'react';
import { useNavigate } from 'react-router-dom';
import { LuSparkles } from 'react-icons/lu';
import { entityVisual } from '../../utils/entityVisuals.js';
import { cx } from '../ui/kit.jsx';
import { useLink, linkClass } from './LinkHover.jsx';
import { entityKey } from './links.js';

export function entityProfilePath(e) {
  return `/entities/${encodeURIComponent(String(e.type).toLowerCase())}/lookup?q=${encodeURIComponent(e.value)}`;
}

/**
 * One entity pill (OSINTsaas entity chip): type icon, "Type: value", and the
 * pivot arrow. Type-tinted; a discovered entity carries a dashed ring and a
 * spark. Inside a run card, hovering it lights the services linked to it.
 */
export function EntityPill({ entity, onPivot, discovered = false, compact = false, className }) {
  const navigate = useNavigate();
  const v = entityVisual(entity.type);
  const Icon = v.icon;
  const { state, bind } = useLink({ kind: 'entity', value: entity.value });
  return (
    <span
      {...bind}
      className={cx(
        'group inline-flex items-center gap-1.5 pl-2 pr-1 py-0.5 rounded-full border text-xs transition-all min-w-0 max-w-full',
        v.color,
        discovered && 'border-dashed',
        linkClass(state),
        className,
      )}
      title={discovered && entity.discovered_by ? `discovered by ${entity.discovered_by}` : undefined}
    >
      <Icon size={12} className="flex-shrink-0" aria-hidden="true" />
      <button
        type="button"
        title={`Open ${v.label} profile`}
        onClick={() => navigate(entityProfilePath(entity))}
        className={cx('font-medium hover:underline truncate text-left', compact ? 'max-w-[160px]' : 'max-w-[240px]')}
      >
        <span className="opacity-70">{v.label}:</span> {entity.value}
      </button>
      {discovered && <LuSparkles size={10} className="flex-shrink-0 opacity-70" aria-label="discovered during the run" />}
      {onPivot && (
        <button
          type="button"
          title="Pivot — run a new investigation on this entity"
          aria-label={`Pivot on ${entity.value}`}
          onClick={() => onPivot(entity.value)}
          className="flex-shrink-0 opacity-50 group-hover:opacity-100 transition-opacity px-1 rounded-full hover:bg-white/10"
        >
          ⤳
        </button>
      )}
    </span>
  );
}

/**
 * Entity chips for query + discovered entities. Click -> entity profile;
 * the pivot arrow starts a fresh search on that entity (the multi-round
 * investigation flow).
 */
export default function EntityChips({ entities = [], discovered = [], onPivot, title }) {
  const all = [
    ...(entities || []).map((e) => ({ ...e, _disc: false })),
    ...(discovered || []).map((e) => ({ ...e, _disc: true })),
  ];
  if (all.length === 0) return null;
  const seen = new Set();
  const uniq = all.filter((e) => {
    const k = `${String(e.type).toLowerCase()}|${entityKey(e.value)}`;
    if (seen.has(k)) return false;
    seen.add(k);
    return true;
  });
  return (
    <div className="space-y-1.5">
      {title && (
        <div className="flex items-center gap-2 font-mono text-[10px] font-semibold uppercase tracking-[0.12em] text-osint-muted">
          {title}<span className="font-normal tabular-nums">{uniq.length}</span>
        </div>
      )}
      <div className="flex flex-wrap gap-1.5">
        {uniq.map((e) => (
          <EntityPill key={`${e.type}|${e.value}`} entity={e} discovered={e._disc} onPivot={onPivot} compact />
        ))}
      </div>
    </div>
  );
}
