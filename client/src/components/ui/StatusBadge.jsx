import React from 'react';
import { typeLabel } from '../../utils/normalizeSource.js';
import { Pill, StatusDot, statusTone } from './kit.jsx';

// Keyed on the wire values — schema.sql constrains `type` to lowercase
// 'api' | 'dataset' | 'scraped' | 'web_request'. The display label is
// derived separately via typeLabel().
const TYPE_TONES = {
  api: 'cyan',
  dataset: 'accent',
  scraped: 'warning',
  web_request: 'purple',
};

/** Source status / type badge, drawn with the shared Pill + StatusDot so a
 *  status reads the same here, on the Sources page and on iOS. */
export default function StatusBadge({ type, value }) {
  if (type === 'status') {
    const tone = statusTone(value);
    return (
      <Pill tone={tone} mono={false} className="text-xs gap-1.5">
        <StatusDot status={value} />
        {value}
      </Pill>
    );
  }
  if (type === 'type') {
    return <Pill tone={TYPE_TONES[String(value || '').toLowerCase()] || 'neutral'} mono={false} className="text-xs">{typeLabel(value)}</Pill>;
  }
  return <Pill mono={false} className="text-xs">{value}</Pill>;
}
