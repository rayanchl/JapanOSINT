import React from 'react';
import { entityVisual, TAG_RADIUS } from '../../utils/entityVisuals.js';
import { cx } from './kit.jsx';

/**
 * Entity type chip: the type's colour and glyph (same glyph as iOS
 * `EntityStyle`), then its label. One chip for lists, profiles, watchlists
 * and search.
 *
 *   <EntityTypeChip type="ip" />                       tag: glyph + "IP"
 *   <EntityTypeChip type="ip" shape="pill">…</EntityTypeChip>
 *                                                      pill: glyph + your content
 *                                                      (Search's "Type: value" + pivot eye)
 *
 * Extra props (event handlers, title, data-*) go to the outer span.
 */
export default function EntityTypeChip({ type, className, showLabel = true, shape = 'tag', children, ...rest }) {
  const v = entityVisual(type);
  const Icon = v.icon;
  const pill = shape === 'pill';
  return (
    <span
      title={!pill && !showLabel ? v.label : undefined}
      {...rest}
      className={cx(
        'inline-flex items-center border font-medium whitespace-nowrap',
        pill ? 'gap-1.5 pl-2 pr-1 py-0.5 text-xs min-w-0 max-w-full' : 'gap-1 px-1.5 h-5 text-[11px] flex-shrink-0',
        TAG_RADIUS,
        v.color,
        className,
      )}
    >
      {Icon && <Icon size={12} className="flex-shrink-0" aria-hidden="true" />}
      {children ?? (showLabel && v.label)}
    </span>
  );
}
