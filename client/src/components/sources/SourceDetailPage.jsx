import React, { useMemo, useState } from 'react';
import { Link, useParams } from 'react-router';
import { LuRefreshCw, LuExternalLink } from 'react-icons/lu';
import { api, errorMessage } from '../../api/client.js';
import { useApi } from '../../hooks/useApi.js';
import { usePagedList } from '../../hooks/usePagedList.js';
import RunControl from './RunControl.jsx';
import { useAuthOptional } from '../../auth/AuthContext.jsx';
import { Page, Card, Section, Pill, Button, KV, ErrorNotice, LoadingState, BoundNote, PagedFooter, Mono, Toggle, Input, Field, Segmented, LinkButton, Table, cx, toast } from '../ui/kit.jsx';
import { isSafeUrl } from '../../utils/safeUrl.js';
import { relativeTime, fmtAbs } from '../../utils/time.js';
import {
  measured, fmtInterval, fmtBytes, fmtCount, fmtPct, kindLabel, engineLabel,
  statusTone, gradeTone, splitTemplate, policyLabel, isNoticeType, noticeTone, NOT_MEASURED,
} from '../../utils/sourceFormat.js';

/* /console/sources/:id — one source, in the order the audit asked for: what
 * it is (small-model summary), engine and mechanism, parsing, frequency,
 * address, obtained data and its form, testing, status, size. Everything on
 * the page is one GET /api/sources/:id/detail plus the summary route; a value
 * the server did not measure says so. */

function when(iso) {
  if (!iso) return NOT_MEASURED;
  return `${fmtAbs(iso)} (${relativeTime(iso)})`;
}

/* ── Settings: the per-source operator knobs (GET/PUT /api/sources/:id/settings,
 * core/source_settings.c).
 *
 * Every bound, default and explanation shown here comes from the server with
 * the values, so this component holds no second opinion about what a knob
 * accepts — a range duplicated in the client is a range that drifts, and the
 * one in C is the one enforced.
 *
 * Writing is operator-only. A non-operator gets 403 on the PUT, so the reason
 * is stated up front and the controls are disabled rather than offered and
 * then refused. */
/* A knob's unit decides how its numbers read: bytes as MB, seconds as an
 * interval, anything else as the plain number the server sent. */
export function fmtSetting(unit, v) {
  if (v == null) return NOT_MEASURED;
  if (unit === 'bytes') return fmtBytes(v);
  if (unit === 'seconds') return fmtInterval(v);
  return String(v);
}

/* ── Schedule mode: map cron (pre-collected on the schedule) or search only
 * (skipped by the schedule, fetched live from Search). PUT
 * /api/sources/:id/schedule {mode} — platform operators only, so it is only
 * rendered for one. This is the single place the mode is edited; Settings
 * used to carry a second, searchable list of every source for it. */
const SCHEDULE_MODES = [{ value: 'map_cron', label: 'Map cron' }, { value: 'search_only', label: 'Search only' }];

export function ScheduleModeControl({ sourceId, mode, onSaved }) {
  const [saved, setSaved] = useState(null);
  const [busy, setBusy] = useState(false);
  /* A source with no stored mode runs on the schedule (the server's default). */
  const current = saved || mode || 'map_cron';
  const choose = async (m) => {
    if (m === current || busy) return;
    setBusy(true);
    try {
      await api.put(`/api/sources/${encodeURIComponent(sourceId)}/schedule`, { mode: m });
      setSaved(m);
      if (onSaved) onSaved(m);
      toast('Schedule mode saved', { tone: 'ok' });
    } catch (e) { toast(errorMessage(e), { tone: 'danger', ttl: 6000 }); }
    finally { setBusy(false); }
  };
  return (
    <div className="flex flex-wrap items-center gap-2 mt-2" data-testid="schedule-mode">
      <span className="text-xs font-medium">Schedule mode</span>
      <Segmented value={current} onChange={choose} options={SCHEDULE_MODES} />
      <span className="text-[11px] text-osint-muted">Map cron pre-collects on the schedule so the map is ready; search only skips the schedule and fetches live from Search. Both feed Intel. Server-wide.</span>
    </div>
  );
}

export function SettingsSection({ sourceId, onSaved }) {
  const { data, error, loading, reload } = useApi(`/api/sources/${encodeURIComponent(sourceId)}/settings`);
  const [draft, setDraft] = useState({});      /* key -> {value, enabled} */
  const [busy, setBusy] = useState(null);

  const rows = data?.settings || [];
  /* The route that enforces the gate is the one that reports it. */
  const canWrite = !!data?.can_write;
  const stateOf = (s) => draft[s.key] ?? { value: s.value, enabled: s.enabled };
  const dirty = (s) => {
    const d = draft[s.key];
    return d && (Number(d.value) !== Number(s.value) || !!d.enabled !== !!s.enabled);
  };

  async function save(s) {
    const d = stateOf(s);
    setBusy(s.key);
    try {
      await api.put(`/api/sources/${encodeURIComponent(sourceId)}/settings`,
                    { key: s.key, value: Number(d.value), enabled: !!d.enabled });
      setDraft((p) => { const n = { ...p }; delete n[s.key]; return n; });
      await reload();
      /* interval_sec moves the Frequency card's effective interval, which
       * comes from /detail, not /settings — so the page re-reads that too
       * (2026-11-07: it used to reload /settings only, and the card kept
       * showing the old interval until a manual refresh). */
      if (onSaved) onSaved(s);
      toast(`${s.label} saved`, { tone: 'ok' });
    } catch (e) {
      /* The server's own refusal, verbatim — value_out_of_range and
       * operator_required both mean something specific and neither is
       * improved by being restated as "could not save". */
      toast(errorMessage(e), { tone: 'danger' });
    } finally {
      setBusy(null);
    }
  }

  if (loading) return <Section label="Settings"><Card><LoadingState label="Loading settings…" /></Card></Section>;
  if (error) return <Section label="Settings"><ErrorNotice error={error} title="Could not read this source's settings" onRetry={reload} /></Section>;
  if (!rows.length) return null;

  return (
    <Section label="Settings">
      <Card>
        {!canWrite && (
          <p className="text-[11px] text-osint-muted mb-2">
            Read-only: changing a source setting is an operator action, and it is audited.
          </p>
        )}
        <ul className="space-y-3">
          {rows.map((s) => {
            const d = stateOf(s);
            const changed = dirty(s);
            return (
              <li key={s.key} className="border-t border-osint-border/40 pt-3 first:border-0 first:pt-0">
                <div className="flex items-start justify-between gap-3">
                  <div className="min-w-0">
                    <div className="text-xs font-medium">{s.label}</div>
                    <Mono className="text-[10px] text-osint-muted">{s.key}</Mono>
                  </div>
                  <Toggle
                    on={!!d.enabled}
                    disabled={!canWrite}
                    label={d.enabled ? 'active' : 'off'}
                    onChange={(on) => setDraft((p) => ({ ...p, [s.key]: { ...d, enabled: on } }))}
                  />
                </div>
                <p className="text-[11px] text-osint-muted mt-1">{s.help}</p>
                <div className="flex items-end gap-2 mt-2">
                  <Field label={`value (${s.unit})`} hint={`${fmtSetting(s.unit, s.min)} – ${fmtSetting(s.unit, s.max)}, default ${fmtSetting(s.unit, s.default)}${s.default_basis ? ` (${s.default_basis})` : ''}`}>
                    <Input
                      mono
                      type="number"
                      min={s.min}
                      max={s.max}
                      value={d.value}
                      disabled={!canWrite}
                      onChange={(e) => setDraft((p) => ({ ...p, [s.key]: { ...d, value: e.target.value } }))}
                    />
                  </Field>
                  <Button
                    size="sm"
                    variant={changed ? 'primary' : 'secondary'}
                    disabled={!canWrite || !changed}
                    busy={busy === s.key}
                    onClick={() => save(s)}
                  >Save</Button>
                </div>
                <KV pairs={[
                  /* What the collector will actually use. The toggle and the
                   * number do not say this between them: a disabled knob with
                   * a tuned value in the box resolves to the default, and that
                   * is the thing an operator needs to read off the page. */
                  ['in effect', <span key="v" className={cx(s.enabled && s.effective !== s.default && 'text-accent')}>
                    {fmtSetting(s.unit, s.effective)}{!s.enabled && ' — the default, because this setting is off'}
                  </span>],
                  s.configured && ['last changed', `${when(s.updated_at)}${s.updated_by ? ` by ${s.updated_by}` : ''}`],
                ].filter(Boolean)} className="mt-2" />
              </li>
            );
          })}
        </ul>
      </Card>
    </Section>
  );
}

/** A URL/body template with its {tokens} highlighted. */
export function Template({ value }) {
  if (!value) return <span className="text-osint-muted">{NOT_MEASURED}</span>;
  return (
    <code className="font-mono text-[11px] break-all">
      {splitTemplate(value).map((p, i) => (
        <span key={i} className={cx(p.token && 'text-accent bg-accent/10 rounded px-0.5')}>{p.text}</span>
      ))}
    </code>
  );
}

/** Rendering of the summary route's two shapes: a generated summary, or the
 * llm status plus the facts it would have been given. */
export function SummaryCard({ summary, loading, error, onRegenerate, busy }) {
  if (loading) return <Card><LoadingState label="Asking the summary model…" /></Card>;
  if (error) return <ErrorNotice error={error} title="Could not reach the summary route" />;
  if (!summary) return null;
  if (summary.error) {
    return (
      <Card className="border-accent/30">
        <div className="flex items-start justify-between gap-2">
          <div className="text-xs">
            <span className="text-accent font-medium">No summary: model unreachable</span>
            <span className="text-osint-muted"> · {summary.error}{summary.http_status ? ` (HTTP ${summary.http_status})` : ''} · {summary.llm_base_url}</span>
            <p className="text-osint-muted mt-1">Nothing was generated, so nothing is shown as prose. These are the {summary.facts_used} facts the model would have been given:</p>
          </div>
          {onRegenerate && <Button size="sm" busy={busy} onClick={onRegenerate}><LuRefreshCw size={12} /> Retry</Button>}
        </div>
        <pre className="mt-2 text-[10px] font-mono text-osint-muted whitespace-pre-wrap break-all max-h-56 overflow-auto">{JSON.stringify(summary.facts, null, 1)}</pre>
      </Card>
    );
  }
  return (
    <Card>
      <div className="flex items-start justify-between gap-2">
        <div className="min-w-0">
          {summary.result_type && <Pill tone="accent" mono={false}>yields: {summary.result_type}</Pill>}
          <p className="text-sm text-osint-text mt-2">{summary.summary}</p>
          {Array.isArray(summary.caveats) && summary.caveats.length > 0 && (
            <ul className="mt-2 text-xs text-osint-muted list-disc pl-4 space-y-0.5">
              {summary.caveats.map((c, i) => <li key={i}>{c}</li>)}
            </ul>
          )}
        </div>
        {onRegenerate && <Button size="sm" busy={busy} onClick={onRegenerate} title="Ask the model again, ignoring the cache" aria-label="Regenerate summary"><LuRefreshCw size={12} /></Button>}
      </div>
      <div className="mt-2 text-[10px] font-mono text-osint-muted">
        model {summary.model} · {summary.facts_used} facts · {summary.cached ? 'cached' : 'generated'} {summary.generated_at ? relativeTime(summary.generated_at) : ''} · written from measured facts only
      </div>
    </Card>
  );
}

function Hist({ values, keyName, shown, total, noun }) {
  if (!values || values.length === 0) return <span className="text-xs text-osint-muted">none stored</span>;
  const max = Math.max(...values.map((v) => v.count || 0), 1);
  return (
    <div className="space-y-1">
      {values.map((v) => (
        <div key={v[keyName]} className="flex items-center gap-2 text-[11px]">
          <span className="font-mono w-56 truncate text-osint-text" title={v[keyName]}>{v[keyName]}</span>
          <div className="flex-1 h-2 bg-osint-border/40 rounded overflow-hidden"><div className="h-2 bg-accent/60" style={{ width: `${Math.max(2, (100 * (v.count || 0)) / max)}%` }} /></div>
          <span className="font-mono text-osint-muted w-16 text-right">{fmtCount(v.count)}</span>
        </div>
      ))}
      {total != null && <BoundNote shown={shown ?? values.length} total={total} noun={noun} />}
    </div>
  );
}

/**
 * What the Frequency card says about the effective interval.
 *
 * It printed "as declared" whenever `effectiveInterval` was null — which it is
 * for every row the scheduler has not stored a state for — even under the
 * default global 6 h policy, i.e. it asserted the opposite of what runs
 * (2026-11-07). The server sends the basis it decided on (`cadenceBasis`:
 * override | realtime | pod | policy | measured | declared | on demand — a
 * realtime row or a pod runs at its own cadence, outside the policy) and the inputs, so
 * this states that rather than inferring one. When the stored effective
 * interval is absent the value is the one the basis names, and it says the
 * scheduler has not yet recorded one.
 */
export function describeEffective(sch) {
  if (!sch) return NOT_MEASURED;
  const basis = sch.cadenceBasis || null;
  /* runInterval is what the scheduler will space attempts by NOW;
   * effectiveInterval is what the last run stored and is stale after a policy
   * or override change (sourceapi.c sched_json). Prefer the first. */
  const live = sch.runInterval ?? sch.effectiveInterval;
  if (live != null) return `${fmtInterval(live)}${basis ? ` (${basis})` : ''}`;
  if (basis === 'on demand' || (sch.declaredInterval != null && sch.declaredInterval <= 0)) return 'on demand (entity pivot — never scheduled)';
  const v = basis === 'override' ? sch.overrideInterval
    : basis === 'declared' ? sch.declaredInterval
    : basis === 'measured' ? (sch.policyInterval ?? sch.measuredInterval)
    : basis === 'policy' ? sch.policyInterval
    : (sch.overrideInterval ?? sch.policyInterval);
  if (v == null) return basis ? `${basis} — interval not reported` : 'not reported';
  return `${fmtInterval(v)}${basis ? ` (${basis})` : ''} — the scheduler has not recorded a state for this source yet`;
}

/** Paging described as the engine declares it, cycles included. */
export function describePaging(pg) {
  if (!pg) return NOT_MEASURED;
  if (pg.strategy === 'single_request' && !(pg.window_days > 0)) return 'single request';
  let out = pg.strategy === 'single_request' ? 'single request per window' : `${pg.strategy}${pg.next_path ? ` ${pg.next_path}` : ''}${pg.page_param ? ` ${pg.page_param}` : ''}${pg.page_size ? `, ${pg.page_size}/page` : ''}${pg.page_zero_based ? ', 0-based' : ''}`;
  /* A cycling row's page_max is ONE SLICE, not the size of what it reads
   * (hp_describe_json says so in its own comment): "up to 50 pages" alone
   * described a row that reads its whole collection over a cycle as one that
   * stops at page 50. */
  if (pg.page_max) out += pg.page_resume ? `, ${pg.page_max} pages per run` : `, up to ${pg.page_max} pages`;
  return out;
}

/* The run table, shared by the latest-runs block and the paged full history. */
/* Paged newest-first from the server, so no column sorts in the browser. */
const RUN_COLUMNS = [
  { key: 'timestamp', header: 'When', className: 'font-mono', nowrap: true, render: (r) => <span title={r.timestamp}>{relativeTime(r.timestamp)}</span> },
  { key: 'status', header: 'Status', render: (r) => <Pill tone={r.status === 'ok' ? 'success' : 'danger'}>{r.status}</Pill> },
  { key: 'records_fetched', header: 'Fetched', align: 'right', className: 'font-mono', render: (r) => fmtCount(r.records_fetched) },
  { key: 'stored', header: 'Stored', align: 'right', className: 'font-mono', render: (r) => (r.stored == null ? NOT_MEASURED : fmtCount(r.stored)) },
  { key: 'duration_ms', header: 'ms', align: 'right', className: 'font-mono', render: (r) => (r.duration_ms == null ? '—' : r.duration_ms) },
  { key: 'bytes_fetched', header: 'Bytes', align: 'right', className: 'font-mono',
    render: (r) => <span title={r.bytes_fetched == null ? 'run predates byte accounting' : `${r.bytes_fetched} bytes`}>{r.bytes_fetched == null ? NOT_MEASURED : fmtBytes(r.bytes_fetched)}</span> },
  { key: 'error', header: 'Error', className: 'text-osint-muted break-all', render: (r) => r.error || '' },
];

function RunsTable({ runs }) {
  return <Table dense caption="Fetch runs, newest first" rows={runs} columns={RUN_COLUMNS} empty="This source has never run." />;
}

/* Every run of the source, paged in place through the API client (the route
 * is bearer-gated, so a plain link to it could never have worked). */
export function RunHistory({ sourceId }) {
  const list = usePagedList(`/api/sources/${encodeURIComponent(sourceId)}/logs`, { pageSize: 50 });
  if (list.loading && list.rows.length === 0) return <LoadingState label="Loading run history…" />;
  if (list.error) return <ErrorNotice error={list.error} title="Could not load the run history" onRetry={list.reload} />;
  return (
    <>
      <RunsTable runs={list.rows} />
      <PagedFooter className="mt-1" shown={list.rows.length} total={list.total} hasMore={list.hasMore} busy={list.loadingMore} onMore={list.loadMore} error={list.moreError} noun="runs" />
    </>
  );
}

/* Which map layer this source feeds, from the server's resolved layer id, and
 * the plain fact that a source with no geocoded record can never be on the map. */
export function MapLayerNote({ layerId, geocoded, itemCount }) {
  if (geocoded == null) return <span>{NOT_MEASURED}</span>;
  if (geocoded === 0) {
    // 0 geocoded of 0 stored says nothing about the source: it has not produced rows to judge
    if (!itemCount) return <span>nothing stored yet, so whether it has coordinates is not known{layerId ? ` (it would feed layer ${layerId})` : ''}</span>;
    return <span>none of its {fmtCount(itemCount)} stored records has coordinates: it cannot appear on the map{layerId ? ` (layer ${layerId})` : ''}</span>;
  }
  if (layerId) return <Link to={`/?layer=${encodeURIComponent(layerId)}`} className="text-accent hover:underline">{layerId} → open on the map ({fmtCount(geocoded)} geocoded)</Link>;
  return <span>{fmtCount(geocoded)} geocoded records, served by the catch-all layer (no curated layer names this source)</span>;
}

/* Where a missing credential is set (the Keys page, App.jsx route). */
function KeysLink() {
  return <Link to="/console/api-keys" className="text-accent hover:underline">set it on the Keys page</Link>;
}

export default function SourceDetailPage() {
  const { id } = useParams();
  const detail = useApi(`/api/sources/${encodeURIComponent(id)}/detail`);
  const summary = useApi(`/api/sources/${encodeURIComponent(id)}/summary`);
  const samples = useApi(`/api/intel/items?source=${encodeURIComponent(id)}&limit=3`);
  const auth = useAuthOptional();
  const isOperator = Boolean(auth?.isPlatformAdmin);
  const [allRuns, setAllRuns] = useState(false);
  const [regen, setRegen] = useState(false);
  /* After a write, re-read the detail past the server's 10 s snapshot cache:
   * `fresh=1` asks it to skip the cache, and a server that does not know the
   * parameter ignores it. */
  const reloadDetailFresh = () => detail.reload({ silent: true, query: { fresh: 1 } });
  const d = detail.data;

  const regenerate = async () => {
    setRegen(true);
    try { summary.setData(await api.get(`/api/sources/${encodeURIComponent(id)}/summary?refresh=1`)); }
    catch (e) { toast(errorMessage(e), { tone: 'danger', ttl: 5000 }); }
    finally { setRegen(false); }
  };

  const reg = d?.registry, eng = d?.engine, sch = d?.schedule, st = d?.status, data = d?.data;
  const isHp = eng?.engine === 'hpengine';
  const sampleItems = useMemo(() => (Array.isArray(samples.data?.data) ? samples.data.data : Array.isArray(samples.data?.items) ? samples.data.items : []), [samples.data]);

  if (detail.loading && !d) return <Page back={{ to: '/console/sources', label: 'All sources' }} title={id}><LoadingState label="Loading source…" /></Page>;
  if (detail.error) {
    return (
      <Page back={{ to: '/console/sources', label: 'All sources' }} title={id}>
        <ErrorNotice error={detail.error} title={detail.error.status === 404 ? 'No registered source has this id' : 'Could not load the source'} onRetry={detail.reload} />
      </Page>
    );
  }
  if (!d) return null;
  // A 200 that carries no registry block is not a source detail: say so
  // instead of rendering fields of a row nobody sent.
  if (!reg) {
    return (
      <Page back={{ to: '/console/sources', label: 'All sources' }} title={id}>
        <ErrorNotice error={new Error('The server answered without the source\u2019s registry row.')} title="Could not read the source" onRetry={detail.reload} />
      </Page>
    );
  }

  return (
    <Page
      title={<span className="flex items-center gap-2 flex-wrap">{reg.name || reg.id}{reg.name_ja && reg.name_ja !== reg.name && <span className="text-sm text-osint-muted font-normal">{reg.name_ja}</span>}
        <Pill tone={statusTone(st.status)}>{st.status || 'never run'}</Pill>
        {st.trust?.rated && <Pill tone={gradeTone(st.trust.grade)} title={`reliability ${fmtPct(st.trust.reliability)}`}>grade {st.trust.grade}</Pill>}
      </span>}
      back={{ to: '/console/sources', label: 'All sources' }}
      subtitle={reg.description || null}
      meta={<span className="flex flex-wrap items-center gap-x-2 gap-y-1">
        <Mono>{reg.id}</Mono>
        <span>·</span>{reg.collector_meta?.parent && <><Link to={`/console/collectors/${encodeURIComponent(reg.collector_meta.parent)}`} className="hover:text-accent" title="group">{reg.collector_meta.parent}</Link><span>›</span></>}<Link to={`/console/collectors/${encodeURIComponent(reg.collector)}`} className="hover:text-accent" title="collector">{reg.collector_meta?.label || reg.collector}</Link>
        {reg.category && <Pill>{reg.category}</Pill>}
        {reg.type && <Pill>{reg.type}</Pill>}
        <Pill tone="cyan" mono={false}>{engineLabel(reg.engine)}</Pill>
      </span>}
      actions={<div className="flex flex-wrap items-center gap-2">
        {reg.url && isSafeUrl(reg.url) && <LinkButton href={reg.url}><LuExternalLink size={12} aria-hidden="true" /> Upstream</LinkButton>}
        <LinkButton to={`/intel/sources/${encodeURIComponent(reg.id)}`}>Stored items</LinkButton>
        <RunControl source={{ id: reg.id, kind: reg.kind, is_entity_pivot: reg.is_entity_pivot }} onDone={() => { reloadDetailFresh(); samples.reload({ silent: true }); }} />
      </div>}
    >
      {Array.isArray(d.also_listed_under) && d.also_listed_under.length > 0 && (
        <p className="text-xs text-osint-muted -mt-1" data-testid="also-listed-under">
          Also listed under:{' '}
          {d.also_listed_under.map((x, i) => (
            <span key={x.collector}>{i > 0 && '; '}<Link to={`/console/collectors/${encodeURIComponent(x.collector)}`} className="text-accent hover:underline">{x.label || x.collector}</Link> ({x.basis})</span>
          ))}
        </p>
      )}

      <Section label="What it is">
        <SummaryCard summary={summary.data} loading={summary.loading && !summary.data} error={summary.error} onRegenerate={isOperator ? regenerate : null} busy={regen} />
        {!isOperator && <p className="text-[10px] text-osint-muted mt-1">Regenerating the summary is an operator action (read-only for you).</p>}
      </Section>

      {isOperator && (
        <Section label="Engine and mechanism" right={<span className="text-[10px] font-mono text-osint-muted">{kindLabel(reg.kind)}</span>}>
          <Card>
            <KV pairs={[
              ['engine', engineLabel(reg.engine)],
              ['kind', kindLabel(reg.kind)],
              ['entity pivot', reg.is_entity_pivot ? 'yes — routable by the OSINT dispatcher' : 'no'],
              isHp && ['mode', eng.mode],
              isHp && ['entity shape wanted', eng.want],
              isHp && ['entity tokens', (eng.entity_tokens || []).length ? eng.entity_tokens.join(' ') : 'none (fixed endpoint)'],
              isHp && ['request', eng.request?.method],
              isHp && ['url template', <Template key="v" value={eng.request?.url} />],
              isHp && eng.request?.post_body && ['POST body', <Template key="v" value={eng.request.post_body} />],
              isHp && eng.request?.content_type && ['content type', eng.request.content_type],
              isHp && (eng.request?.headers || []).length > 0 && ['headers (templates)', eng.request.headers.join(' | ')],
              isHp && ['credential', eng.request?.key_env ? `env ${eng.request.key_env}` : 'none required'],
              isHp && eng.request?.index_url && ['index page followed each run', <Template key="v" value={eng.request.index_url} />],
              isHp && eng.request?.index_href_must && ['index link must contain', eng.request.index_href_must],
              isHp && eng.request?.charset && ['declared charset', eng.request.charset],
              isHp && eng.request?.timeout_ms && ['timeout', `${eng.request.timeout_ms} ms`],
              isHp && eng.uses_date_tokens && ['date tokens', `rendered each run (tz +${eng.request?.tz_minutes || 0} min${eng.request?.date_back ? `, steps back up to ${eng.request.date_back} ${eng.request.date_step || 'd'}` : ''})`],
              isHp && eng.request?.page_delay_ms && ['pacing between pages', `${eng.request.page_delay_ms} ms`],
              isHp && eng.request?.filter_query && ['keeps only records mentioning the query', 'yes'],
              !isHp && ['registered url', reg.url || NOT_MEASURED],
              !isHp && eng.note && ['note', eng.note],
              ['host', reg.host || NOT_MEASURED],
              ['host pacing', d.pacing?.min_gap_ms != null ? `≥ ${d.pacing.min_gap_ms} ms between requests` : NOT_MEASURED],
            ].filter(Boolean)} />
          </Card>
        </Section>
      )}

      {isOperator && isHp && (
        <Section label="Parsing">
          <Card>
            <KV pairs={[
              ['array path', eng.parsing?.array_path || 'auto-detected (densest array of objects)'],
              ['title keys', eng.parsing?.title_keys || 'default list (name / title / …)'],
              ['id keys', eng.parsing?.id_keys ? <span>{eng.parsing.id_keys} <span className="text-osint-muted">(+ composes, , chooses)</span></span> : 'default list (id / uid / guid / …)'],
              eng.parsing?.link_keys && ['link keys', eng.parsing.link_keys],
              eng.parsing?.link_tmpl && ['link template', <Template key="v" value={eng.parsing.link_tmpl} />],
              eng.parsing?.date_keys && ['date keys', eng.parsing.date_keys],
              eng.parsing?.body_keys && ['body keys', eng.parsing.body_keys],
              (eng.parsing?.lat_key || eng.parsing?.latlon_key || eng.parsing?.lonlat_key) && ['coordinates', eng.parsing.latlon_key ? `${eng.parsing.latlon_key} (lat,lon)` : eng.parsing.lonlat_key ? `${eng.parsing.lonlat_key} (lon,lat)` : `${eng.parsing.lat_key} / ${eng.parsing.lon_key}`],
              eng.mode === 'csv' && ['csv', `${eng.parsing?.csv_delim ? `delimiter ${eng.parsing.csv_delim}` : 'comma'}${eng.parsing?.csv_no_header ? ', no header row' : ''}${eng.parsing?.csv_comment ? `, comments ${eng.parsing.csv_comment}` : ''}${eng.parsing?.csv_skip_lines ? `, skips ${eng.parsing.csv_skip_lines} lines` : ''}`],
              eng.mode === 'xlsx' && ['worksheet', eng.parsing?.xlsx_sheet || `index ${eng.parsing?.xlsx_sheet_index || 0}`],
              eng.mode === 'html' && ['html', eng.parsing?.table_must ? `table containing "${eng.parsing.table_must}"${eng.parsing.table_skip_rows ? `, skips ${eng.parsing.table_skip_rows} rows` : ''}` : `anchors${eng.parsing?.href_must ? ` whose href contains "${eng.parsing.href_must}"` : ''}`],
              eng.parsing?.base && ['relative links resolved against', eng.parsing.base],
              ['record type stamped', eng.parsing?.record_type || NOT_MEASURED],
              ['language stamped', eng.parsing?.lang || 'en (default)'],
              eng.parsing?.max_items && ['max items', eng.parsing.max_items],
              ['detail hop', eng.detail_hop?.declared ? <span><Template value={eng.detail_hop.detail_url} /> <span className="text-osint-muted">via {eng.detail_hop.detail_key}{eng.detail_hop.detail_path ? ` → ${eng.detail_hop.detail_path}` : ''}{eng.detail_hop.detail_max ? `, at most ${eng.detail_hop.detail_max}` : ', every record (bounded by JO_HP_DETAIL_MAX)'}</span></span> : 'none'],
              ['paging', describePaging(eng.paging)],
              eng.paging?.next_tmpl && ['next page template', <Template key="v" value={eng.paging.next_tmpl} />],
              eng.paging?.page_resume ? ['cycle', eng.paging.page_resume_note || 'reads the collection over a cycle, resuming where the previous run stopped'] : null,
              eng.paging?.window_days > 0 ? ['date window', `${eng.paging.window_days} day${eng.paging.window_days === 1 ? '' : 's'} per run${eng.paging.window_from ? `, from ${eng.paging.window_from}` : ''}${eng.paging.window_resume_note ? ` — ${eng.paging.window_resume_note}` : ''}`] : null,
            ].filter(Boolean)} />
          </Card>
        </Section>
      )}

      {isOperator && (
        <Section label="Frequency">
          <Card>
            <KV pairs={[
              ['declared interval', fmtInterval(sch.declaredInterval)],
              ['measured interval', sch.adaptive ? (sch.measuredInterval != null ? `${fmtInterval(sch.measuredInterval)} (from the newest stored item)` : 'adaptive — no dated item yet') : 'not adaptive'],
              ['policy interval', sch.policyInterval != null ? `${fmtInterval(sch.policyInterval)} (${policyLabel(sch.policy)})` : 'not reported'],
              ['set for this source', sch.overrideInterval != null ? `${fmtInterval(sch.overrideInterval)} (outranks the policy)` : 'no'],
              ['effective interval', describeEffective(sch)],
              ['next due', sch.next_due ? `${when(sch.next_due)}${sch.overdue ? ' — overdue' : ''}` : (sch.declaredInterval > 0 ? 'not yet run' : 'on demand')],
              ['schedule mode', sch.schedule_mode || 'default'],
              ['backed off', sch.backedOff ? `until ${when(sch.backoffUntil)}` : 'no'],
              ['quarantined (health)', sch.quarantined ? 'yes' : 'no'],
              ['consecutive failures / empties', `${sch.consecutiveFailures} / ${sch.consecutiveEmpties}`],
              ['runs in 30 days', sch.stats_30d ? `${fmtCount(sch.stats_30d.runs_30d)} (${fmtPct(sch.stats_30d.success_rate_30d)} ok)` : NOT_MEASURED],
              /* The server writes avg_duration_ms_30d (sourceapi.c); this read
               * avg_duration_ms and printed "not measured" for a measured
               * value. The old spelling is still accepted. */
              ['average duration (30 d)', (() => { const v = sch.stats_30d?.avg_duration_ms_30d ?? sch.stats_30d?.avg_duration_ms; return v != null ? `${Math.round(v)} ms` : NOT_MEASURED; })()],
              ['last run', when(sch.stats_30d?.last_run_at)],
            ]} />
            {isOperator && <ScheduleModeControl sourceId={id} mode={sch.schedule_mode} onSaved={reloadDetailFresh} />}
          </Card>
        </Section>
      )}

      <Section label="Address and location">
        <Card>
          <KV pairs={[
            ['portal', reg.url && isSafeUrl(reg.url) ? <a href={reg.url} target="_blank" rel="noreferrer" className="text-accent hover:underline">{reg.url}</a> : (reg.url || NOT_MEASURED)],
            ['fetch host', reg.host || NOT_MEASURED],
            ['license', reg.license || NOT_MEASURED],
            ['map layer', <MapLayerNote key="v" layerId={d.layer_id ?? reg.layer ?? null} geocoded={d.records_geocoded ?? data.geocoded} itemCount={data.item_count} />],
            ['geocoded records', `${fmtCount(data.geocoded)} of ${fmtCount(data.item_count)}`],
            ['bounding box', data.bbox ? `${data.bbox.min_lat.toFixed(3)},${data.bbox.min_lon.toFixed(3)} → ${data.bbox.max_lat.toFixed(3)},${data.bbox.max_lon.toFixed(3)}` : 'no geocoded records'],
          ]} />
        </Card>
      </Section>

      <Section label="Obtained data and its form" right={<Link to={`/intel/sources/${encodeURIComponent(reg.id)}`} className="text-[10px] text-accent hover:underline">browse and search all items →</Link>}>
        <div className="grid grid-cols-1 lg:grid-cols-2 gap-3">
          <Card>
            <KV pairs={[
              ['records stored', fmtCount(data.item_count)],
              ['of which notices', fmtCount(data.notices)],
              ['geocoded / awaiting geo', `${fmtCount(data.geocoded)} / ${measured(data.awaiting_geo, fmtCount)}`],
              ['first / last fetched', `${when(data.first_fetched)} · ${when(data.last_fetched)}`],
              ['published range', data.first_published || data.last_published ? `${data.first_published || '?'} → ${data.last_published || '?'}` : NOT_MEASURED],
              ['languages', (data.languages || []).map((l) => `${l.language} (${fmtCount(l.count)})`).join(', ') || 'none stored'],
              isOperator && ['DB text size', `${fmtBytes(data.db_text_bytes)} (title + body + properties; not transfer size)`],
              // Which rows the record types, languages and fields were read from
              // (sourceapi.c rows_scope): your workspace's searches can see rows
              // another workspace cannot, and an operator sees all of them.
              ['measured over', data.rows_scope == null ? NOT_MEASURED
                : data.rows_scope === 'all' ? 'every row (operator view)'
                  : data.rows_scope === 'workspace_and_shared' ? 'shared corpus + this workspace’s search rows'
                    : data.rows_scope === 'shared_corpus' ? 'shared corpus only'
                      : String(data.rows_scope)],
            ]} />
          </Card>
          <Card>
            <div className="text-[10px] uppercase tracking-wider text-osint-muted mb-1">record types</div>
            <Hist values={data.record_types?.values} keyName="record_type" shown={data.record_types?.shown} total={data.record_types?.total} noun="record types" />
          </Card>
          <Card>
            <div className="text-[10px] uppercase tracking-wider text-osint-muted mb-1">fields present (sample of {data.field_inventory?.sample_size ?? 0} most recent records)</div>
            <Hist values={data.field_inventory?.fields?.values} keyName="key" shown={data.field_inventory?.fields?.shown} total={data.field_inventory?.fields?.total} noun="fields" />
          </Card>
          <Card>
            <div className="text-[10px] uppercase tracking-wider text-osint-muted mb-1">sample records (3 most recent)</div>
            {samples.loading && <LoadingState label="Loading sample…" />}
            {samples.error && <ErrorNotice error={samples.error} title="Could not load sample records" onRetry={samples.reload} />}
            {!samples.loading && !samples.error && sampleItems.length === 0 && <span className="text-xs text-osint-muted">nothing stored yet</span>}
            <ul className="space-y-1">
              {sampleItems.map((it) => (
                <li key={it.uid} className="text-[11px]">
                  <Link to={`/intel/items/${encodeURIComponent(it.uid)}`} className="text-osint-text hover:text-accent">{it.title || it.uid}</Link>
                  {isNoticeType(it.record_type) && <Pill tone={noticeTone(it.record_type)} className="ml-2" title="The engine's own note about this source's fetch, not a finding">notice</Pill>}
                  <span className="text-osint-muted font-mono ml-2">{it.record_type}{it.published_at ? ` · ${it.published_at}` : ''}</span>
                </li>
              ))}
            </ul>
          </Card>
        </div>
      </Section>

      {isOperator && (
        <Section label="Testing" right={!allRuns && <button type="button" className="text-[10px] text-accent hover:underline" onClick={() => setAllRuns(true)}>full run history →</button>}>
          <Card>
            <div className="text-[10px] uppercase tracking-wider text-osint-muted mb-1">recent runs</div>
            {allRuns
              ? <RunHistory sourceId={reg.id} />
              : <>
                  <RunsTable runs={d.runs?.recent || []} />
                  <BoundNote shown={d.runs?.shown ?? 0} total={d.runs?.total} noun="runs" className="mt-1" />
                </>}
          </Card>
          <Card className="mt-3">
            <div className="text-[10px] uppercase tracking-wider text-osint-muted mb-1">engine notices (latest of each kind)</div>
            {(d.notices?.latest || []).length === 0 ? <span className="text-xs text-osint-muted">no notices stored — no fetch failure, shape surprise or truncation has been recorded for this source</span> : (
              <ul className="space-y-2">
                {d.notices.latest.map((n) => (
                  <li key={n.uid || n.kind} className="text-[11px]">
                    <Pill tone={noticeTone(n.kind)}>{n.kind}</Pill>
                    <span className="ml-2 text-osint-text">{n.title}</span>
                    <span className="ml-2 text-osint-muted font-mono">{relativeTime(n.fetched_at)}</span>
                    {n.properties && <pre className="mt-1 text-[10px] font-mono text-osint-muted whitespace-pre-wrap break-all max-h-32 overflow-auto">{JSON.stringify(n.properties, null, 1)}</pre>}
                  </li>
                ))}
              </ul>
            )}
            {(d.notices?.counts || []).length > 0 && <div className="mt-2 text-[10px] font-mono text-osint-muted">{d.notices.counts.map((c) => `${c.kind}: ${fmtCount(c.count)}`).join(' · ')}</div>}
          </Card>
          <Card className="mt-3">
            <div className="text-[10px] uppercase tracking-wider text-osint-muted mb-1">provenance — rows in docs/ naming this id</div>
            {d.provenance?.note && <div className="text-xs text-osint-muted">{d.provenance.note}</div>}
            {(d.provenance?.rows || []).length === 0 && !d.provenance?.note && <span className="text-xs text-osint-muted">none — this id does not appear in any manifest, probe or verification table ({fmtCount(d.provenance?.files_scanned)} files scanned)</span>}
            <ul className="space-y-1">
              {(d.provenance?.rows || []).map((r, i) => (
                <li key={i} className="text-[10px] font-mono break-all"><span className="text-accent">{r.file}:{r.line}</span> <span className="text-osint-muted">{r.text}</span></li>
              ))}
            </ul>
            {d.provenance?.total > 0 && <BoundNote shown={d.provenance.shown} total={d.provenance.total} noun="rows" className="mt-1" />}
          </Card>
        </Section>
      )}

      <Section label="Status">
        {/* WHY it is not working, and what to do — stated before the run
            numbers rather than left in a notice's properties blob below. The
            same object the Sources list shows, from the same builder, so the
            reason a reader arrived with is the reason this page confirms. */}
        {st.health && !st.health.working && (
          <Card>
            <KV pairs={[
              ['not working', <Pill key="v" tone="danger">{st.health.state}</Pill>],
              st.health.http_status && ['upstream answered', `HTTP ${st.health.http_status}${st.health.body_parsed === false ? ' · the body did not parse' : ''}`],
              st.health.outcome && ['the engine read it as', st.health.outcome],
              st.health.credentials_required?.length && ['needs a credential', <span key="c">{st.health.credentials_required.join(', ')} · <KeysLink /></span>],
              st.health.note && ['what happened', st.health.note],
              st.health.remedy && ['remedy', st.health.remedy],
              st.health.since && ['recorded', when(st.health.since)],
            ].filter(Boolean)} />
          </Card>
        )}
        <Card>
          <KV pairs={[
            ['status', <Pill key="v" tone={statusTone(st.status)}>{st.status || 'pending — never run'}</Pill>],
            ['last check / last success', `${when(st.last_check)} · ${when(st.last_success)}`],
            ['last run', st.records_last_run != null ? `${fmtCount(st.records_last_run)} records in ${st.response_time_ms ?? '?'} ms` : NOT_MEASURED],
            st.error_message && ['last error', st.error_message],
            ['trust', st.trust?.rated ? `grade ${st.trust.grade} · reliability ${fmtPct(st.trust.reliability)} · success ${fmtPct(st.trust.success_rate)} · freshness ${fmtPct(st.trust.freshness)} · anomalies ${fmtCount(st.trust.anomalies_30d)} in 30 d` : 'unrated — no runs in the trust window'],
            isOperator && ['credential', d.credentials?.requiresKey == null ? 'no credential table entry' : d.credentials.requiresKey ? (d.credentials.configured ? `configured (${(d.credentials.envVars || []).map((v) => v.name).join(', ')})` : <span key="m">{`MISSING: ${(d.credentials.missingVars || []).join(', ')}`} · <KeysLink /></span>) : 'none required'],
            isOperator && ['quarantined', sch.quarantined ? 'yes (health)' : 'no'],
          ].filter(Boolean)} />
        </Card>
      </Section>

      <Section label="Size">
        <Card>
          <KV pairs={[
            ['records stored', fmtCount(data.item_count)],
            ['records last run (distinct uids)', measured(st.records_last_run, fmtCount)],
            ['records in 30 days of runs', measured(sch.stats_30d?.records_30d, fmtCount)],
            isOperator && ['DB text size', fmtBytes(data.db_text_bytes)],
            isOperator && ['transfer, last run', (() => { const r = (d.runs?.recent || [])[0]; return r ? (r.bytes_fetched == null ? `${NOT_MEASURED} (run predates byte accounting)` : `${fmtBytes(r.bytes_fetched)} received`) : 'never run'; })()],
            isOperator && ['transfer, 30 days', sch.stats_30d?.bytes_30d != null ? `${fmtBytes(sch.stats_30d.bytes_30d)} over ${fmtCount(sch.stats_30d.runs_with_bytes_30d)} run${sch.stats_30d.runs_with_bytes_30d === 1 ? '' : 's'}` : (sch.stats_30d?.runs_30d > 0 ? `${NOT_MEASURED} (runs predate byte accounting)` : 'no runs in 30 days')],
          ]} />
        </Card>
      </Section>
      {isOperator && <SettingsSection sourceId={id} onSaved={reloadDetailFresh} />}

      <div className="text-[10px] font-mono text-osint-muted">detail fetched {relativeTime(d.meta?.fetched_at)}</div>
    </Page>
  );
}
