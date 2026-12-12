import React from 'react';
import { isSafeUrl } from '../../../utils/safeUrl.js';
import { fmtAbs, relativeTime } from '../../../utils/time.js';
import { Table } from '../../ui/kit.jsx';

// MapLibre hands nested feature properties back as JSON strings; the layer's
// own fetch hands them back as objects. Accept both.
export function nested(v) {
  if (v == null) return null;
  if (typeof v !== 'string') return v;
  try { return JSON.parse(v); } catch { return null; }
}

const fmt = (v, d = 2) => (typeof v === 'number' && Number.isFinite(v) ? Number(v.toFixed(d)).toString() : '—');

/** A conflict zone (core/conflict_zones.h): counts, window, sources, method,
 *  and the stored news rows geotagged inside it — each with its uid. */
export function ConflictZoneDetail({ properties: p }) {
  const bySrc = nested(p.events_by_source) || {};
  const win = nested(p.window) || {};
  const heads = nested(p.headlines) || [];
  const sample = nested(p.sample_event_uids) || [];
  return (
    <div className="space-y-2 text-xs">
      <div className="flex items-baseline gap-2">
        <span className="text-2xl font-mono font-bold text-neon-red">{p.event_count ?? '—'}</span>
        <span className="text-osint-muted">events in {p.cell_count ?? '—'} grid cell{p.cell_count === 1 ? '' : 's'}</span>
      </div>
      <div className="text-osint-muted font-mono">
        {fmtAbs(p.first_event_at)} → {fmtAbs(p.last_event_at)} · window {win.days ?? '?'} d to {fmtAbs(win.to)}
      </div>
      <div className="font-mono">
        {Object.entries(bySrc).filter(([, n]) => n).map(([s, n]) => `${s} ${n}`).join(' · ') || 'no source counts'}
      </div>
      {heads.length > 0 && (
        <div>
          <div className="text-osint-muted">Stored news inside the zone ({p.headline_count ?? heads.length})</div>
          <ul className="mt-1 space-y-1">
            {heads.map((h) => (
              <li key={h.uid} className="leading-snug">
                {h.link && isSafeUrl(h.link)
                  ? <a href={h.link} target="_blank" rel="noopener noreferrer" className="text-osint-text hover:text-accent">{h.title || h.uid}</a>
                  : <span className="text-osint-text">{h.title || h.uid}</span>}
                <span className="text-osint-muted font-mono"> · {h.source_id} · {h.published_at ? relativeTime(h.published_at) : '—'}</span>
              </li>
            ))}
          </ul>
        </div>
      )}
      {sample.length > 0 && (
        <details>
          <summary className="cursor-pointer text-osint-muted">Newest event uids ({sample.length})</summary>
          <div className="font-mono break-all text-[10px] mt-1">{sample.join('\n')}</div>
        </details>
      )}
      <p className="text-[10px] text-osint-muted">{p.method}</p>
    </div>
  );
}

/** One country's published risk indicators (core/country_risk.h), each with
 *  its edition/year and source — no composite. */
const RISK_COLUMNS = [
  { key: 'label', header: 'Indicator', className: 'text-osint-muted', render: ([, o]) => o.label },
  { key: 'value', header: 'Value', align: 'right', className: 'font-mono text-osint-text', render: ([, o]) => fmt(o.value, 3) },
  { key: 'as_of', header: 'As of', className: 'font-mono text-osint-muted', render: ([, o]) => <span title={`${o.source_id} · ${o.record_uid}`}>{o.as_of}</span> },
];

export function CountryRiskDetail({ properties: p }) {
  const inds = nested(p.indicators) || {};
  const rows = Object.entries(inds);
  return (
    <div className="space-y-2 text-xs">
      <p className="text-sm font-medium text-osint-text">{p.country_name || p.country_iso2}</p>
      {rows.length === 0 && <p className="text-osint-muted">No published indicator stored for this country.</p>}
      {rows.length > 0 && (
        <Table dense framed={false} scroll="none" caption="Published risk indicators" rowKey={(r) => r[0]} rows={rows} columns={RISK_COLUMNS} />
      )}
      <p className="text-[10px] text-osint-muted">{p.composite_note}</p>
    </div>
  );
}
