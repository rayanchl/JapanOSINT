import React, { useCallback, useMemo, useRef, useState } from 'react';
import useLoadOnChange from '../../hooks/useLoadOnChange.js';
import { Link, useNavigate, useSearchParams } from 'react-router-dom';
import { BarChart, Bar, XAxis, YAxis, Tooltip, ResponsiveContainer, Cell } from 'recharts';
import { LuRefreshCw, LuMapPin, LuFileText, LuAtSign, LuBell, LuX } from 'react-icons/lu';
import { api } from '../../api/client.js';
import { Page, Card, Button, Input, Field, Segmented, ErrorNotice, EmptyState, LoadingState, CopyButton, cx } from '../ui/kit.jsx';
import Typeahead from '../ui/Typeahead.jsx';
import { fmtAbs } from '../../utils/time.js';
import { useT } from '../../i18n/index.js';

/**
 * Timeline — the iOS `TimelineScreen`. One temporal stream merged from intel
 * items, entity mentions and alert events (GET /api/timeline), a stacked
 * histogram per bucket, and a keyset-paged event list. Tapping a bucket
 * narrows the LIST to that bucket; the histogram deliberately keeps the
 * whole window (the server ignores cursor/limit for buckets).
 */
const WINDOWS = [
  { value: 86_400, label: '24h' },
  { value: 604_800, label: '7d' },
  { value: 2_592_000, label: '30d' },
  { value: 'custom', label: 'Custom' },
];
const MAX_WINDOW_DAYS = 366;
const PAGE = 100;

const KIND = {
  intel: { label: 'INTEL', icon: LuFileText, css: '--accent' },
  mention: { label: 'MENTION', icon: LuAtSign, css: '--accent-alt' },
  alert: { label: 'ALERT', icon: LuBell, css: '--neon-red-rgb' },
};

function cssRgb(varName, alpha) {
  if (typeof window === 'undefined') return '#888';
  const v = getComputedStyle(document.documentElement).getPropertyValue(varName).trim();
  if (!v) return '#888';
  return alpha != null ? `rgb(${v} / ${alpha})` : `rgb(${v})`;
}

function iso(d) { return new Date(d).toISOString().replace(/\.\d{3}Z$/, 'Z'); }
/* The custom window is typed and read in UTC, like every time on the page:
 * a datetime-local value is a wall clock with no zone, and this one is UTC. */
function toUtcInput(d) { return new Date(d).toISOString().slice(0, 16); }
function fromUtcInput(v) { return new Date(v ? `${v}${v.length === 16 ? ':00' : ''}Z` : NaN); }
function bucketLabel(t, size) {
  const d = new Date(t);
  if (Number.isNaN(d.getTime())) return t;
  const s = d.toISOString();   // UTC
  return size === 'hour' ? `${s.slice(5, 10)} ${s.slice(11, 16)}` : s.slice(5, 10);
}

export default function TimelinePage() {
  const { t: tr } = useT();
  const [params, setParams] = useSearchParams();
  const caseId = params.get('case_id') || '';
  const [windowSel, setWindowSel] = useState(604_800);
  const [customSince, setCustomSince] = useState(() => toUtcInput(Date.now() - 7 * 86_400_000));
  const [customUntil, setCustomUntil] = useState(() => toUtcInput(Date.now()));
  const [bucket, setBucket] = useState('day');
  const [source, setSource] = useState('');
  // ?q= on /api/timeline: a SEMANTIC timeline — the events of the k nearest
  // intel items to q (timelineapi.c). The route existed with no UI.
  const [semDraft, setSemDraft] = useState('');
  const [semQ, setSemQ] = useState('');
  const [focused, setFocused] = useState(null); // { t } — a histogram bucket

  // Resolved request window.
  const win = useMemo(() => {
    if (windowSel === 'custom') {
      const s = fromUtcInput(customSince), u = fromUtcInput(customUntil);
      if (Number.isNaN(s.getTime()) || Number.isNaN(u.getTime()) || s >= u) return null;
      return { since: iso(s), until: iso(u), seconds: (u - s) / 1000 };
    }
    const u = new Date(); const s = new Date(u.getTime() - windowSel * 1000);
    return { since: iso(s), until: iso(u), seconds: windowSel };
  }, [windowSel, customSince, customUntil]);
  const tooWide = win ? win.seconds > MAX_WINDOW_DAYS * 86_400 : false;

  const [buckets, setBuckets] = useState([]);
  const [events, setEvents] = useState([]);
  const [meta, setMeta] = useState(null);
  const [cursor, setCursor] = useState(null);
  const [loading, setLoading] = useState(false);
  const [loadingMore, setLoadingMore] = useState(false);
  const [error, setError] = useState(null);
  const seq = useRef(0);

  const buildQuery = useCallback((cur) => {
    const q = { bucket, limit: PAGE };
    if (focused) {
      const start = new Date(focused.t);
      const end = new Date(start.getTime() + (bucket === 'hour' ? 3600 : 86_400) * 1000 - 1000);
      q.since = iso(start); q.until = iso(end);
    } else { q.since = win.since; q.until = win.until; }
    if (source) q.source = source;
    if (caseId) q.case_id = caseId;
    if (semQ) q.q = semQ;
    if (cur) q.cursor = cur;
    return q;
  }, [bucket, focused, win, source, caseId, semQ]);

  const load = useCallback(async () => {
    if (!win || tooWide) return;
    const my = ++seq.current;
    setLoading(true);
    try {
      // The histogram always covers the full window even when the list is
      // narrowed to one bucket, so two requests are needed in that state.
      const listQ = buildQuery(null);
      const [listRes, histRes] = await Promise.all([
        api.get('/api/timeline', { query: listQ }),
        focused ? api.get('/api/timeline', { query: { ...listQ, since: win.since, until: win.until, limit: 1 } }) : null,
      ]);
      if (my !== seq.current) return;
      const hist = histRes || listRes;
      setBuckets(Array.isArray(hist?.data?.buckets) ? hist.data.buckets : []);
      setEvents(Array.isArray(listRes?.data?.events) ? listRes.data.events : []);
      setMeta({ ...(hist?.meta || {}), listNotes: listRes?.meta?.notes || [], listFilters: listRes?.meta?.filters });
      setCursor(listRes?.page?.next_cursor || null);
      setError(null);
    } catch (e) {
      if (my === seq.current) {
        // The buckets and events on show answered an earlier query; a failed
        // reload must not leave them standing as this query's answer.
        setBuckets([]); setEvents([]); setMeta(null); setCursor(null);
        setError(e);
      }
    } finally { if (my === seq.current) setLoading(false); }
  }, [win, tooWide, buildQuery, focused]);

  useLoadOnChange(load);

  const loadMore = async () => {
    if (!cursor || loadingMore) return;
    const my = seq.current;
    setLoadingMore(true);
    try {
      const j = await api.get('/api/timeline', { query: buildQuery(cursor) });
      if (my !== seq.current) return;
      setEvents((xs) => [...xs, ...(Array.isArray(j?.data?.events) ? j.data.events : [])]);
      setCursor(j?.page?.next_cursor || null);
    } catch (e) { if (my === seq.current) setError(e); }
    finally { setLoadingMore(false); }
  };

  // The source filter is a typeahead on the server's search: the catalogue is
  // never loaded (it was /api/intel/sources, every source, to fill a <select>).
  const [sourceLabel, setSourceLabel] = useState('');

  const totals = meta?.totals || buckets.reduce((a, b) => ({ intel: a.intel + (b.intel || 0), mentions: a.mentions + (b.mentions || 0), alerts: a.alerts + (b.alerts || 0) }), { intel: 0, mentions: 0, alerts: 0 });
  const notes = [...(meta?.notes || []), ...(meta?.listNotes || [])].filter((v, i, a) => a.indexOf(v) === i);
  const caseFilterDropped = caseId && notes.some((n) => n === 'case_items_table_missing' || n === 'cases_table_missing');

  const colors = useMemo(() => ({ intel: cssRgb('--accent'), mention: cssRgb('--accent-alt'), alert: cssRgb('--neon-red-rgb'), grid: cssRgb('--osint-border'), text: cssRgb('--osint-text-muted') }), []);

  const chartData = buckets.map((b) => ({ ...b, total: (b.intel || 0) + (b.mentions || 0) + (b.alerts || 0), label: bucketLabel(b.t, meta?.bucket || bucket) }));
  const focusedBucket = focused ? chartData.find((b) => b.t === focused.t) : null;

  return (
    <Page
      wide
      title={tr('timeline.title')}
      subtitle={tr('timeline.subtitle')}
      actions={<Button onClick={load} title={tr('timeline.reload')}><LuRefreshCw size={13} /></Button>}
    >
      <Card className="space-y-3">
        <div className="flex flex-wrap items-end gap-3">
          <Field label={tr('timeline.window')}><Segmented value={windowSel} onChange={(v) => { setWindowSel(v); setFocused(null); }} options={WINDOWS} /></Field>
          <Field label={tr('timeline.histogram')}><Segmented value={bucket} onChange={(v) => { setBucket(v); setFocused(null); }} options={[{ value: 'hour', label: tr('timeline.hourly') }, { value: 'day', label: tr('timeline.daily') }]} /></Field>
          <Field label={tr('timeline.source')}>
            <Typeahead label="Source" value={source} valueLabel={sourceLabel} clearLabel="All sources" placeholder="All sources — type to search"
              onChange={(v, o) => { setSource(v); setSourceLabel(o?.label || ''); }}
              pathFor={(t) => `/api/sources/search?limit=20&has_items=1${t ? `&q=${encodeURIComponent(t)}` : '&sort=items&desc=1'}`}
              pick={(j) => (Array.isArray(j?.data) ? j.data : []).map((r) => ({ value: r.id, label: r.name || r.id, sub: r.id }))} />
          </Field>
          <Field label={tr('timeline.semantic')}>
            <form className="inline-flex gap-1" onSubmit={(e) => { e.preventDefault(); setSemQ(semDraft.trim()); setFocused(null); }}>
              <Input className="w-[220px]" placeholder={tr('timeline.semanticPh')} value={semDraft} onChange={(e) => setSemDraft(e.target.value)} />
              <Button type="submit" size="sm">{tr('common.apply')}</Button>
              {semQ && <Button size="sm" variant="ghost" onClick={() => { setSemDraft(''); setSemQ(''); }}>{tr('common.clear')}</Button>}
            </form>
          </Field>
          {caseId && (
            <Field label={tr('timeline.caseScope')}>
              <span className="inline-flex items-center gap-1">
                <Link to={`/cases/${encodeURIComponent(caseId)}`} className="font-mono text-xs text-accent hover:underline">{caseId}</Link>
                <button type="button" className="text-osint-muted hover:text-osint-text" title="Clear case scope" onClick={() => { params.delete('case_id'); setParams(params); }}><LuX size={12} /></button>
              </span>
            </Field>
          )}
        </div>
        {windowSel === 'custom' && (
          <div className="flex flex-wrap items-end gap-3">
            <Field label={tr('timeline.since')}><Input type="datetime-local" value={customSince} onChange={(e) => { setCustomSince(e.target.value); setFocused(null); }} mono /></Field>
            <span className="text-osint-muted pb-2">→</span>
            <Field label={tr('timeline.until')}><Input type="datetime-local" value={customUntil} onChange={(e) => { setCustomUntil(e.target.value); setFocused(null); }} mono /></Field>
            {!win && <span className="text-xs text-neon-red pb-2">{tr('timeline.sinceBeforeUntil')}</span>}
          </div>
        )}
        {semQ && meta?.semantic && (
          <div className="text-[11px] text-accent">
            Semantic scope: the {Number(meta.semantic.vector_hits ?? 0).toLocaleString()} nearest of k={meta.semantic.k} intel items to “{meta.semantic.q}”{meta.semantic.coverage?.embedded_count != null && meta.semantic.coverage?.eligible_count ? ` (index holds ${Number(meta.semantic.coverage.embedded_count).toLocaleString()} of ${Number(meta.semantic.coverage.eligible_count).toLocaleString()} eligible items)` : ''}. {meta.semantic.note}
          </div>
        )}
        {win && (
          <div className="text-[11px] text-osint-muted font-mono">
            {fmtAbs(win.since)} → {fmtAbs(win.until)}
            {meta?.since && meta?.until && !focused && <> · server resolved {meta.since} → {meta.until}</>}
          </div>
        )}
      </Card>

      {tooWide && (
        <ErrorNotice title="Window too wide">
          That range is wider than the {MAX_WINDOW_DAYS} days this server will scan.
          <div className="mt-1"><Button size="sm" variant="danger" onClick={() => { setWindowSel(2_592_000); setFocused(null); }}>Narrow to 30 days</Button></div>
        </ErrorNotice>
      )}
      {error && <ErrorNotice error={error} title={tr('timeline.failed')} onRetry={load} />}
      {caseFilterDropped && (
        <ErrorNotice title="Case scope not applied">
          The server could not apply the case filter on this deployment ({notes.join(', ')}), so it answered with the unscoped window. This is not the same as “the case is empty”.
        </ErrorNotice>
      )}
      {notes.filter((n) => n === 'cursor_ignored').length > 0 && <div className="text-[11px] text-accent">Note from server: a malformed cursor was ignored and page 1 returned.</div>}

      {/* Histogram */}
      <Card>
        <div className="flex flex-wrap items-center gap-3 mb-2">
          {[['intel', totals.intel], ['mention', totals.mentions], ['alert', totals.alerts]].map(([k, n]) => (
            <span key={k} className="inline-flex items-center gap-1.5 text-[11px] font-mono" style={{ color: colors[k] }}>
              <span className="w-2 h-2 rounded-sm" style={{ background: colors[k] }} />{KIND[k].label} <span className="text-osint-text">{error ? '—' : n}</span>
            </span>
          ))}
          <span className="ml-auto text-[11px] text-osint-muted font-mono">{buckets.length} buckets · {meta?.bucket || bucket}</span>
        </div>
        {loading && buckets.length === 0 && <LoadingState label={tr('timeline.loadingHistogram')} />}
        {!loading && !error && buckets.length === 0 && <div className="text-xs text-osint-muted text-center py-6">{tr('timeline.noHistogram')}</div>}
        {chartData.length > 0 && (
          <div className="h-40">
            <ResponsiveContainer width="100%" height="100%">
              <BarChart data={chartData} margin={{ top: 4, right: 4, left: -20, bottom: 0 }} onClick={(s) => { const p = s?.activePayload?.[0]?.payload; if (p) setFocused(focused?.t === p.t ? null : { t: p.t }); }}>
                <XAxis dataKey="label" tick={{ fontSize: 10, fill: colors.text, fontFamily: 'JetBrains Mono, monospace' }} interval="preserveStartEnd" axisLine={{ stroke: colors.grid }} tickLine={false} />
                <YAxis tick={{ fontSize: 10, fill: colors.text, fontFamily: 'JetBrains Mono, monospace' }} axisLine={false} tickLine={false} allowDecimals={false} />
                <Tooltip cursor={{ fill: cssRgb('--accent', 0.08) }} contentStyle={{ background: cssRgb('--osint-surface'), border: `1px solid ${colors.grid}`, borderRadius: 6, fontSize: 11, fontFamily: 'JetBrains Mono, monospace', color: cssRgb('--osint-text') }} labelStyle={{ color: cssRgb('--osint-text') }} />
                <Bar dataKey="intel" stackId="a" fill={colors.intel} name="intel" isAnimationActive={false}>
                  {chartData.map((b) => <Cell key={b.t} fillOpacity={focused && focused.t !== b.t ? 0.3 : 1} />)}
                </Bar>
                <Bar dataKey="mentions" stackId="a" fill={colors.mention} name="mentions" isAnimationActive={false}>
                  {chartData.map((b) => <Cell key={b.t} fillOpacity={focused && focused.t !== b.t ? 0.3 : 1} />)}
                </Bar>
                <Bar dataKey="alerts" stackId="a" fill={colors.alert} name="alerts" isAnimationActive={false} radius={[2, 2, 0, 0]}>
                  {chartData.map((b) => <Cell key={b.t} fillOpacity={focused && focused.t !== b.t ? 0.3 : 1} />)}
                </Bar>
              </BarChart>
            </ResponsiveContainer>
          </div>
        )}
        <div className="text-[11px] text-osint-muted mt-1">{tr('timeline.clickHint')}</div>
        {focusedBucket && (
          <div className="mt-2 flex items-center gap-2 text-xs text-accent">
            Showing {bucketLabel(focusedBucket.t, meta?.bucket || bucket)} only · {focusedBucket.total} events in that bucket
            <Button size="sm" onClick={() => setFocused(null)}>Show whole window</Button>
          </div>
        )}
      </Card>

      {/* Events */}
      {loading && events.length === 0 && buckets.length > 0 && <LoadingState label={tr('timeline.loadingEvents')} />}
      {!loading && !error && events.length === 0 && (
        <EmptyState title={focused ? tr('timeline.bucketEmpty') : tr('timeline.noEvents')}
          action={!focused && windowSel !== 2_592_000 && <Button size="sm" onClick={() => setWindowSel(2_592_000)}>{tr('timeline.widen30')}</Button>} />
      )}
      {events.length > 0 && (
        <Card padded={false}>
          <ul className="divide-y divide-osint-border">
            {events.map((ev) => <EventRow key={ev.key || `${ev.kind}:${ev.uid}:${ev.ts}`} ev={ev} colors={colors} />)}
          </ul>
        </Card>
      )}
      {events.length > 0 && (
        <div className="flex items-center justify-between">
          <span className={cx('text-[11px] font-mono', cursor ? 'text-accent' : 'text-osint-muted')}>
            {cursor ? `showing ${events.length} loaded · older events on the server (keyset paging, no total)` : `${events.length} events · end of window`}
          </span>
          {cursor && <Button busy={loadingMore} onClick={loadMore}>{tr('timeline.loadOlder')}</Button>}
        </div>
      )}
    </Page>
  );
}

function EventRow({ ev, colors }) {
  const navigate = useNavigate();
  const k = KIND[ev.kind] || { label: (ev.kind || 'EVENT').toUpperCase(), icon: LuFileText, css: '--osint-text-muted' };
  const Icon = k.icon;
  const color = colors[ev.kind] || cssRgb('--osint-text-muted');
  const hasCoord = Number.isFinite(Number(ev.lat)) && Number.isFinite(Number(ev.lon));
  const itemLink = ev.uid ? `/intel/items/${encodeURIComponent(ev.uid)}` : null;
  return (
    <li className="px-3 py-2 flex items-start gap-3">
      <span className="flex items-center justify-center w-7 h-7 rounded-md flex-shrink-0 mt-0.5" style={{ color, background: `color-mix(in srgb, ${color} 14%, transparent)` }} title={ev.kind}>
        <Icon size={14} />
      </span>
      <div className="min-w-0 flex-1">
        {itemLink
          ? <Link to={itemLink} className="text-sm text-osint-text hover:text-accent block truncate">{ev.title || ev.uid}</Link>
          : <div className="text-sm text-osint-text truncate">{ev.title || '(untitled)'}</div>}
        <div className="flex flex-wrap items-center gap-x-2 gap-y-0.5 text-[11px] font-mono mt-0.5">
          <span style={{ color }}>{k.label}</span>
          {ev.source_id && <span className="text-osint-muted">· {ev.source_id}</span>}
          <span className="text-osint-muted">· {fmtAbs(ev.ts)}</span>
          {ev.kind === 'mention' && ev.ref && <span className="text-osint-muted">· entity {ev.ref}</span>}
          {ev.kind === 'alert' && ev.ref && <Link to="/console/alerts?tab=rules" className="text-osint-muted hover:text-accent">· rule {ev.ref}</Link>}
        </div>
      </div>
      <div className="flex items-center gap-1 flex-shrink-0">
        {hasCoord && (
          <Button size="sm" title="Show on map" onClick={() => { navigate('/'); setTimeout(() => window.dispatchEvent(new CustomEvent('japanosint:flyto', { detail: { lat: Number(ev.lat), lon: Number(ev.lon), zoom: 14 } })), 150); }}>
            <LuMapPin size={12} />
          </Button>
        )}
        {ev.uid && <CopyButton text={ev.uid} label="uid" />}
      </div>
    </li>
  );
}

