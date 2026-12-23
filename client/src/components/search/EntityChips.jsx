import React from 'react';
import { useNavigate } from 'react-router';
import { AnimatePresence, motion } from 'motion/react';
import { LuEye, LuSparkles } from 'react-icons/lu';
import { entityVisual } from '../../utils/entityVisuals.js';
import { cx } from '../ui/kit.jsx';
import EntityTypeChip from '../ui/EntityTypeChip.jsx';
import { useLink, linkClass } from './LinkHover.jsx';
import { entityKey } from './links.js';
import { chipPop } from './motionPresets.js';

export function entityProfilePath(e) {
  return `/entities/${encodeURIComponent(String(e.type).toLowerCase())}/lookup?q=${encodeURIComponent(e.value)}`;
}

/**
 * One entity pill (OSINTsaas entity chip): type icon, "Type: value", and the
 * pivot eye. Type-tinted; a discovered entity carries a dashed ring and a
 * spark. Inside a run card, hovering it rings this entity's tags in the
 * site accent (never the services linked to it).
 */
export function EntityPill({ entity, onPivot, discovered = false, compact = false, className }) {
  // `compact` is the folded run summary: the services strip's type there
  // (mono, 11 px, regular weight), so the two sections read as one.
  const navigate = useNavigate();
  const v = entityVisual(entity.type);
  const { state, bind } = useLink({ kind: 'entity', value: entity.value });
  return (
    <EntityTypeChip
      type={entity.type}
      shape="pill"
      {...bind}
      className={cx('group font-normal transition-all', compact && 'font-mono !text-[11px]', discovered && 'border-dashed', linkClass(state), className)}
      title={discovered && entity.discovered_by ? `discovered by ${entity.discovered_by}` : undefined}
    >
      <button
        type="button"
        title={`Open ${v.label} profile`}
        onClick={() => navigate(entityProfilePath(entity))}
        className={cx('hover:underline truncate text-left', compact ? 'font-normal max-w-[160px]' : 'font-medium max-w-[240px]')}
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
          className="flex-shrink-0 inline-flex items-center justify-center p-0.5 rounded-full opacity-50 group-hover:opacity-100 focus-visible:opacity-100 transition-opacity hover:bg-osint-text/10"
        >
          <LuEye size={12} aria-hidden="true" />
        </button>
      )}
    </EntityTypeChip>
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
    <div className="space-y-1">
      {/* The same heading as the services strip below it (ServiceStrip). */}
      {title && (
        <div className="search-serif text-sm font-medium text-osint-text">{title} <span className="font-sans text-xs text-osint-muted tabular-nums">({uniq.length})</span></div>
      )}
      <div className="flex flex-wrap gap-1.5">
        {/* An entity the server discovers mid-run pops in (OSINTsaas
          * EntityReviewPanel chips); the ones already there sit still. */}
        <AnimatePresence initial={false}>
          {uniq.map((e) => (
            <motion.span key={`${e.type}|${e.value}`} className="inline-flex" layout="position" {...chipPop}>
              <EntityPill entity={e} discovered={e._disc} onPivot={onPivot} compact />
            </motion.span>
          ))}
        </AnimatePresence>
      </div>
    </div>
  );
}
