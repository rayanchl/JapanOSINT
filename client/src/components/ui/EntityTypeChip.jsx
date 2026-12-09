import React from 'react';
import { entityVisual } from '../../utils/entityVisuals.js';
import { cx } from './kit.jsx';

/** Entity type chip: the type's colour and glyph (same glyph as iOS), then
 *  its label. One chip for lists, profiles, watchlists and search. */
export default function EntityTypeChip({ type, className, showLabel = true }) {
  const v = entityVisual(type);
  const Icon = v.icon;
  return (
    <span className={cx('inline-flex items-center gap-1 px-1.5 h-5 rounded-control border text-[11px] font-medium whitespace-nowrap flex-shrink-0', v.color, className)}
      title={showLabel ? undefined : v.label}>
      {Icon && <Icon size={12} aria-hidden="true" />}
      {showLabel && v.label}
    </span>
  );
}
