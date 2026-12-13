import React, { useCallback, useEffect, useMemo, useState } from 'react';
import { useSearchParams } from 'react-router-dom';
import { api } from '../../api/client.js';
import { relativeTime, fmtAbs } from '../../utils/time.js';
import { isSafeUrl } from '../../utils/safeUrl.js';
import { lastActiveCountry } from '../../hooks/useActiveCountry.js';
import {
  Page, Toolbar, Segmented, Select, Section, StatTile, Pill, Mono, CopyButton,
  ErrorNotice, EmptyState, LoadingState, RefreshButton, cx,
} from '../ui/kit.jsx';

/**
 * Alert digest — GET /api/world/digest (core/world_digest.h): per section
 * (alerts, hazards, conflict, news), the stored rows of the named map layers
 * that fall in the country (or the country and its neighbours) inside the
 * window, counted, bucketed by hour or day, with the newest rows and the uids
 * every count was made from. It is COMPUTED from stored records — the page
 * says how many — and classifies nothing by keyword.
 *
 * The country defaults to `?country=`, else the country the map last stood
 * over (the layer panel's active country), else none: the page asks rather
 * than picking one.
 */
export const WINDOWS = [
  { value: '24h', label: '24 h' },
  { value: '7d', label: '7 days' },
];
export const SCOPES = [
  { value: 'country', label: 'Country' },
  { value: 'neighbours', label: '+ neighbours' },
];

export function digestUrl(country, scope, windowKey) {
  const q = new URLSearchParams({ country, scope, window: windowKey, per_section: '8' });
  return `/api/world/digest?${q.toString()}`;
}

/** Bar strip for one section's buckets; heights relative to the section max. */
export function BucketStrip({ buckets, unit }) {
  const list = Array.isArray(buckets) ? buckets : [];
  const max = list.reduce((m, b) => Math.max(m, Number(b.count) || 0), 0);
  if (!list.length) return null;
  return (
    <div className="flex items-end gap-px h-8" role="img"
      aria-label={`records per ${unit}: ${list.map((b) => b.count).join(', ')}`}>
      {list.map((b) => {
        const n = Number(b.count) || 0;
        return (
          <div key={b.start} title={`${fmtAbs(b.start)} · ${n}`}
            className={cx('flex-1 rounded-sm', n ? 'bg-accent/70' : 'bg-osint-border/40')}
            style={{ height: max ? `${Math.max(8, (n / max) * 100)}%` : '8%' }} />
        );
      })}
    </div>
  );
}

function DigestSection({ section, unit }) {
  const layers = Array.isArray(section.layers) ? section.layers : [];
  const items = Array.isArray(section.items) ? section.items : [];
  return (
    <Section label={`${section.label} · ${section.count}`}>
      <BucketStrip buckets={section.buckets} unit={unit} />
      <div className="mt-3 space-y-1">
        {layers.map((l) => (
          <div key={l.layer} className="flex items-baseline justify-between gap-3 text-xs">
            <span className={cx('truncate', l.count ? 'text-osint-text' : 'text-osint-muted')}>{l.name}</span>
            <span className="font-mono text-osint-muted shrink-0">
              {l.count}{l.newest_at ? ` · newest ${relativeTime(l.newest_at)}` : ''}
            </span>
          </div>
        ))}
      </div>
      {items.length > 0 && (
        <ul className="mt-3 divide-y divide-osint-border/40 border-t border-osint-border/40">
          {items.map((it) => (
            <li key={it.uid} className="py-1.5 text-xs">
              <div className="flex items-baseline justify-between gap-2">
                {it.link && isSafeUrl(it.link) ? (
                  <a href={it.link} target="_blank" rel="noopener noreferrer"
                    className="text-osint-text hover:text-accent truncate">{it.title || it.uid}</a>
                ) : (
                  <span className="text-osint-text truncate">{it.title || it.uid}</span>
                )}
                <span className="font-mono text-osint-muted shrink-0" title={it.published_at || ''}>
                  {it.published_at ? relativeTime(it.published_at) : '—'}
                </span>
              </div>
              <div className="flex items-center gap-2 mt-0.5">
                <Pill tone="neutral">{it.layer}</Pill>
                <Mono className="truncate text-[10px]">{it.uid}</Mono>
                <CopyButton text={it.uid} label="uid" />
              </div>
            </li>
          ))}
        </ul>
      )}
    </Section>
  );
}

export default function AlertDigestPage() {
  const [params, setParams] = useSearchParams();
  const remembered = useMemo(() => lastActiveCountry(), []);
  const country = (params.get('country') || remembered?.country || '').toUpperCase();
  const scope = params.get('scope') === 'neighbours' ? 'neighbours' : 'country';
  const windowKey = params.get('window') === '7d' ? '7d' : '24h';
  const [countries, setCountries] = useState([]);
  const [tick, setTick] = useState(0);
  const [result, setResult] = useState({ key: null, data: null, error: null });

  const setParam = useCallback((k, v) => {
    const next = new URLSearchParams(params);
    if (v) next.set(k, v); else next.delete(k);
    setParams(next, { replace: true });
  }, [params, setParams]);

  useEffect(() => {
    let alive = true;
    api.get('/api/countries').then((rows) => {
      if (alive && Array.isArray(rows)) setCountries(rows.filter((r) => r.has_polygon));
    }).catch(() => { /* the selector then lists only the current choice */ });
    return () => { alive = false; };
  }, []);

  // The request is keyed by its inputs plus a refresh counter. State is only
  // set from the response callbacks, and `loading` is derived from whether
  // the stored result answers the current key.
  const reqKey = country ? `${digestUrl(country, scope, windowKey)}#${tick}` : null;
  useEffect(() => {
    if (!reqKey) return undefined;
    let alive = true;
    api.get(digestUrl(country, scope, windowKey))
      .then((d) => { if (alive) setResult({ key: reqKey, data: d, error: null }); })
      .catch((e) => { if (alive) setResult({ key: reqKey, data: null, error: e }); });
    return () => { alive = false; };
  }, [reqKey, country, scope, windowKey]);
  const load = () => setTick((t) => t + 1);
  const loading = !!reqKey && result.key !== reqKey;
  // Keep the last answer on screen while a refresh for the same inputs runs.
  const sameInputs = !!result.key && !!reqKey && result.key.split("#")[0] === reqKey.split("#")[0];
  const state = { loading, data: sameInputs ? result.data : null, error: sameInputs && !loading ? result.error : null };

  const d = state.data;
  const sections = Array.isArray(d?.sections) ? d.sections : [];
  const unit = d?.window?.bucket || (windowKey === '7d' ? 'day' : 'hour');
  const options = countries.length ? countries : (country ? [{ cc: country, name: country }] : []);

  return (
    <Page
      title="Digest"
      subtitle="Counts of stored alert, hazard, conflict and news records for one country over a window"
      actions={<RefreshButton onClick={load} busy={state.loading} />}
    >
      <Toolbar>
        <Select aria-label="Country" value={country} onChange={(e) => setParam('country', e.target.value)}>
          {!country && <option value="">Choose a country…</option>}
          {options.map((c) => <option key={c.cc} value={c.cc}>{c.name} ({c.cc})</option>)}
        </Select>
        <Segmented label="Scope" value={scope} onChange={(v) => setParam('scope', v === 'country' ? '' : v)} options={SCOPES} />
        <Segmented label="Window" value={windowKey} onChange={(v) => setParam('window', v === '24h' ? '' : v)} options={WINDOWS} />
      </Toolbar>

      {!country && (
        <EmptyState title="No country chosen">
          Open the map to set the active country, or choose one above. The digest
          is never computed for a country nobody picked.
        </EmptyState>
      )}
      {country && state.error && <ErrorNotice error={state.error} onRetry={load} title="Digest unavailable" />}
      {country && state.loading && !d && <LoadingState label="Counting stored records…" />}
      {d && (
        <>
          <div className="text-xs text-osint-muted" data-testid="digest-basis">
            {d.country_name} · {d.scope_mode === 'neighbours' ? `with ${Math.max(0, (d.scope || []).length - 1)} neighbours` : 'country only'}
            {' · '}{fmtAbs(d.window?.from)} → {fmtAbs(d.window?.to)}
            {' · '}<span className="font-mono text-osint-text">{d.basis}</span>
            {d.scan_truncated && <span className="text-neon-red"> · {d.note}</span>}
          </div>
          <div className="grid grid-cols-2 md:grid-cols-4 gap-2">
            {sections.map((s) => (
              <StatTile key={s.id} label={s.label} value={s.count}
                hint={`${(s.layers || []).filter((l) => l.count).length} of ${(s.layers || []).length} layers`} />
            ))}
          </div>
          {d.derived_from === 0 ? (
            <EmptyState title="Nothing stored in this window">
              No stored record of these layers falls in {d.country_name} in this window.
              That is a count of what the engine holds, not a statement that nothing happened.
            </EmptyState>
          ) : (
            <div className="grid md:grid-cols-2 gap-3">
              {sections.map((s) => <DigestSection key={s.id} section={s} unit={unit} />)}
            </div>
          )}
          <p className="text-[11px] text-osint-muted">{d.method}</p>
        </>
      )}
    </Page>
  );
}
