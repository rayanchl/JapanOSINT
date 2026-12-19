// "Reported by N sources": the popup half of the engine's entity fusion
// (native/core/entity_fusion.h, core/fusion_keys.def). When several sources
// report one aircraft, ship, port or camera the server serves ONE feature
// whose top level is one member's record and which carries every member in
// `members`, the agreeing keys in `fusion_keys`, the disagreements in
// `conflicts`, and the member the point came from in `position_from`. This
// section shows all of it — each source with its own values — so a merged
// feature never reads as if one source had said everything.
import React, { useState } from 'react';
import { Section, Pill, KV, Mono } from '../../ui/kit.jsx';

const BASIS_LABEL = {
  id: 'shared identifier',
  url: 'same feed URL',
  'proximity+name': 'same name, same place',
};

// Keys every member carries for bookkeeping; they say nothing about the
// entity and would bury the values that do.
const QUIET_KEYS = new Set([
  'uid', 'source_id', 'sub_source_id', 'record_type', 'tags', 'language',
  'fetched_at', 'published_at', 'members', 'sources', 'fused_count',
  'fusion_basis', 'fusion_keys', 'position_from', 'conflicts',
]);

/** True when the feature stands for several stored records. */
export function isFused(properties) {
  return Number(properties?.fused_count) > 1 && Array.isArray(properties?.members);
}

/** Members grouped by source, each source's records newest first. */
export function membersBySource(properties) {
  const out = new Map();
  for (const m of properties?.members || []) {
    const sid = m?.source_id || 'unknown source';
    if (!out.has(sid)) out.set(sid, []);
    out.get(sid).push(m);
  }
  const at = (m) => Date.parse(m?.fetched_at || m?.published_at || '') || 0;
  for (const list of out.values()) list.sort((a, b) => at(b) - at(a));
  return out;
}

function show(v) {
  if (v === null || v === undefined || v === '') return null;
  if (typeof v === 'object') return JSON.stringify(v);
  return String(v);
}

function SourceBlock({ sourceId, records }) {
  const [open, setOpen] = useState(false);
  const latest = records[0];
  const pairs = Object.entries(latest?.properties || {})
    .filter(([k, v]) => !QUIET_KEYS.has(k) && show(v) !== null)
    .map(([k, v]) => [k, show(v)]);
  return (
    <div className="py-1.5 border-b border-osint-border last:border-0" data-testid="fused-source">
      <div className="flex items-center justify-between gap-2">
        <Mono className="text-xs">{sourceId}</Mono>
        <span className="text-[10px] text-osint-muted">
          {records.length === 1 ? '1 record' : `${records.length} records`}
          {latest?.fetched_at ? ` · ${latest.fetched_at}` : ''}
        </span>
      </div>
      <KV className="mt-1" pairs={pairs.slice(0, open ? pairs.length : 8)} />
      {(pairs.length > 8 || records.length > 1) && (
        <button
          type="button"
          className="mt-1 text-[10px] text-neon-cyan hover:underline"
          onClick={() => setOpen((o) => !o)}
        >
          {open ? 'Show less' : `Show all ${pairs.length} values${records.length > 1 ? ` and ${records.length - 1} earlier record${records.length > 2 ? 's' : ''}` : ''}`}
        </button>
      )}
      {open && records.length > 1 && (
        <ul className="mt-1 space-y-0.5 max-h-32 overflow-y-auto pr-1">
          {records.slice(1).map((r) => (
            <li key={r.uid} className="text-[10px] text-osint-muted font-mono break-all">
              {r.fetched_at || r.published_at || '—'}
              {Array.isArray(r?.geometry?.coordinates) && typeof r.geometry.coordinates[0] === 'number'
                ? ` · ${Number(r.geometry.coordinates[1]).toFixed(4)}, ${Number(r.geometry.coordinates[0]).toFixed(4)}`
                : ''}
              {' · '}{r.uid}
            </li>
          ))}
        </ul>
      )}
    </div>
  );
}

export default function FusedSources({ properties }) {
  if (!isFused(properties)) return null;
  const bySource = membersBySource(properties);
  const n = bySource.size;
  const total = Number(properties.fused_count);
  const basis = String(properties.fusion_basis || '')
    .split(',').filter(Boolean).map((b) => BASIS_LABEL[b] || b);
  const keys = Array.isArray(properties.fusion_keys) ? properties.fusion_keys : [];
  const conflicts = properties.conflicts && typeof properties.conflicts === 'object' ? properties.conflicts : {};
  const conflictKeys = Object.keys(conflicts);
  const pos = properties.position_from || null;

  return (
    <Section
      className="mt-2"
      label={`Reported by ${n} source${n === 1 ? '' : 's'}`}
      right={<Pill tone="cyan" title="How these records were matched">{basis.join(' + ') || 'merged'}</Pill>}
    >
      <p className="text-[11px] text-osint-muted" data-testid="fused-summary">
        {total} stored records shown as one.
        {pos?.source_id ? ` Position from ${pos.source_id}${pos.rule ? ` (${pos.rule}${pos.at ? `, ${pos.at}` : ''})` : ''}.` : ''}
      </p>
      {keys.length > 0 && (
        <div className="mt-1 flex flex-wrap gap-1">
          {keys.slice(0, 6).map((k) => <Pill key={k} tone="neutral">{k}</Pill>)}
          {keys.length > 6 && <Pill tone="neutral">+{keys.length - 6}</Pill>}
        </div>
      )}
      {conflictKeys.length > 0 && (
        <div className="mt-2" data-testid="fused-conflicts">
          <div className="text-[10px] uppercase tracking-wider text-accent">
            Sources disagree on {conflictKeys.length} value{conflictKeys.length === 1 ? '' : 's'}
          </div>
          <dl className="mt-1 space-y-1">
            {conflictKeys.map((k) => (
              <div key={k}>
                <dt className="text-[11px] text-osint-text">{k}</dt>
                {(conflicts[k] || []).map((c) => (
                  <dd key={`${k}-${c.uid}`} className="text-[11px] font-mono text-osint-muted pl-2 break-all">
                    {c.source_id}: {show(c.value)}
                  </dd>
                ))}
              </div>
            ))}
          </dl>
        </div>
      )}
      <div className="mt-2 max-h-[260px] overflow-y-auto pr-1">
        {[...bySource.entries()].map(([sid, recs]) => (
          <SourceBlock key={sid} sourceId={sid} records={recs} />
        ))}
      </div>
    </Section>
  );
}
