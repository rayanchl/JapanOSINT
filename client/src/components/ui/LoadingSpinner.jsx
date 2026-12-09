import React from 'react';
import { Spinner } from './kit.jsx';

/** Kept for existing importers (LayerPanel, SourcesPanel): the one spinner
 *  is kit.jsx `Spinner`; this only maps the old size names onto it. The old
 *  `color` prop (cyan/green/orange) is ignored: progress is always accent. */
const SIZES = { sm: 14, md: 20, lg: 32 };

export default function LoadingSpinner({ size = 'md' }) {
  return (
    <span role="status" aria-label="Loading" className="inline-flex">
      <Spinner size={SIZES[size] || SIZES.md} />
    </span>
  );
}
