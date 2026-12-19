import React, { useMemo, useState } from 'react';
import { useApi } from '../../hooks/useApi.js';
import { usePagedList } from '../../hooks/usePagedList.js';
import { useAuthOptional } from '../../auth/AuthContext.jsx';
import { errorMessage } from '../../api/client.js';
import { probeSource, setProbeConsent } from '../../api/probe.js';
import {
  Drawer, StatTile, SearchInput, Segmented, Toolbar, Pill, Button, LinkButton, KV,
  ErrorNotice, EmptyState, LoadingState, PagedFooter, statusTone, cx,
} from '../ui/kit.jsx';
import { relativeTime } from '../../utils/time.js';
import { fmtCount } from '../../utils/sourceFormat.js';
import { isSafeUrl } from '../../utils/safeUrl.js';

/* Probe detail: the last live probe of each registered source (request,
 * response, credentials, scheduled-probing consent), opened from the Sources
 * page as a drawer. It used to be a 720px floating glass box with its own
 * tab strip re-hosting the camera, follow and database tools; those are pages
 * now (/console/cameras, /console/follow, /console/database), linked from the
 * drawer's footer, so the drawer holds only what the Sources page lacks. */

const FILTERS = [
  { value: 'all', label: 'All' },
  { value: 'working', label: 'Working' },
  { value: 'online', label: 'Online' },
  { value: 'degraded', label: 'Degraded' },
  { value: 'offline', label: 'Offline' },
  { value: 'pending', label: 'Pending' },
  { value: 'gated', label: 'Gated / needs key' },
];

/* The drawer pages through the server's own search instead of downloading
 * every registered source: each filter is a query the server answers. */
const FILTER_QUERY = {
  working: 'health=ok&status=online',
  online: 'status=online',
  degraded: 'status=degraded',
  offline: 'status=offline',
  pending: 'status=pending',
  gated: 'health=gated',
};

function prettyJson(str) {
  if (!str) return '';
  try {
    return JSON.stringify(JSON.parse(str), null, 2);
  } catch {
    return str;
  }
}

function KeyPill({ api }) {
  if (!api.requiresKey) return <Pill>no key</Pill>;
  if (api.configured) {
    return <Pill tone="online" title={(api.envVars || []).filter((v) => v.set).map((v) => v.name).join(', ')}>key configured</Pill>;
  }
  return <Pill tone="offline" title={`Missing: ${(api.missingVars || []).join(', ')}`}>missing key</Pill>;
}

function httpTone(code) {
  if (code >= 200 && code < 300) return 'online';
  if (code >= 400) return 'offline';
  return 'degraded';
}

function Block({ label, right, children }) {
  return (
    <div className="rounded-control border border-osint-border bg-osint-bg p-2 space-y-1">
      <div className="flex items-center gap-2 text-caption font-medium text-osint-muted">{label}{right}</div>
      {children}
    </div>
  );
}

function ProbeDetail({ api }) {
  if (api.status === 'pending') {
    return <div className="text-xs text-osint-muted">Not probed yet: the first probe has not run.</div>;
  }
  const hasRequest = api.probeRequestUrl || api.probeRequestMethod;
  const hasResponse = api.probeResponseStatus != null || api.probeResponseBody || api.probeResponseHeaders;
  if (!hasRequest && !hasResponse) return null;
  return (
    <div className="space-y-2">
      {hasRequest && (
        <Block label="Request">
          <div className="font-mono text-xs text-osint-text break-all">
            <span className="text-neon-green">{api.probeRequestMethod || 'GET'}</span> {api.probeRequestUrl}
          </div>
          {api.probeRequestHeaders && (
            <pre className="font-mono text-caption text-osint-muted whitespace-pre-wrap break-all">{prettyJson(api.probeRequestHeaders)}</pre>
          )}
        </Block>
      )}
      {hasResponse && (
        <Block label="Response" right={api.probeResponseStatus != null && <Pill tone={httpTone(api.probeResponseStatus)}>HTTP {api.probeResponseStatus}</Pill>}>
          {api.probeResponseHeaders && (
            <pre className="font-mono text-caption text-osint-muted whitespace-pre-wrap break-all max-h-32 overflow-y-auto">{prettyJson(api.probeResponseHeaders)}</pre>
          )}
          {api.probeResponseBody && (
            <pre className="font-mono text-caption text-osint-text whitespace-pre-wrap break-all max-h-64 overflow-y-auto border-t border-osint-border pt-1">{api.probeResponseBody}</pre>
          )}
        </Block>
      )}
    </div>
  );
}

function ApiRowBody({ api, expanded, onToggle, onApiUpdate }) {
  const auth = useAuthOptional();
  const isOperator = Boolean(auth?.isPlatformAdmin);
  const [pinging, setPinging] = useState(false);
  const [consentBusy, setConsentBusy] = useState(false);
  const [actionError, setActionError] = useState(null);

  // Through the shared client (api/probe.js): a refusal carries the server's
  // own reason instead of a bare "HTTP 403".
  const pingNow = async () => {
    setActionError(null);
    setPinging(true);
    try { onApiUpdate?.(await probeSource(api.id)); }
    catch (err) { setActionError(errorMessage(err)); }
    finally { setPinging(false); }
  };
  const toggleConsent = async () => {
    setActionError(null);
    setConsentBusy(true);
    try { onApiUpdate?.(await setProbeConsent(api.id, !api.probeConsent)); }
    catch (err) { setActionError(errorMessage(err)); }
    finally { setConsentBusy(false); }
  };
  const missing = (api.missingVars || []).join(', ');

  return (
    <li className={cx('border-b border-osint-border', expanded && 'bg-osint-panel')}>
      <button type="button" onClick={onToggle} aria-expanded={expanded}
        className="w-full flex items-start gap-3 px-4 py-2 text-left hover:bg-osint-panel transition-colors">
        <div className="min-w-0 flex-1">
          <div className="text-sm text-osint-text truncate">{api.name}</div>
          <div className="font-mono text-caption text-osint-muted truncate">{api.id}{api.nameJa ? ` · ${api.nameJa}` : ''}</div>
          {api.gated && <div className="text-caption text-osint-muted mt-0.5">Probing needs credentials: open the row to ping by hand.</div>}
        </div>
        <div className="flex items-center gap-1.5 flex-shrink-0">
          <Pill tone={statusTone(api.gated ? 'gated' : api.status)}>{api.gated ? 'gated' : api.status}</Pill>
          <KeyPill api={api} />
        </div>
      </button>

      {expanded && (
        <div className="px-4 pb-3 space-y-2 text-xs">
          {api.description && <div className="text-osint-text">{api.description}</div>}
          <KV pairs={[
            ['category', api.category],
            ['type', api.type],
            ['last check', api.lastCheck ? relativeTime(api.lastCheck) : 'never'],
            ['last success', api.lastSuccess ? relativeTime(api.lastSuccess) : 'never'],
            api.responseTimeMs != null && ['response', `${api.responseTimeMs} ms`],
            api.recordsCount != null && ['records', api.recordsCount],
            (api.intelTotal ?? 0) > 0 && ['intel master', `${api.intelTotal.toLocaleString()} · ${(api.intelGeocoded ?? 0).toLocaleString()} geocoded${api.intelUngeocoded > 0 ? ` · ${api.intelUngeocoded.toLocaleString()} ungeocoded` : ''}${api.intelAwaitingGeo > 0 ? ` · ${api.intelAwaitingGeo.toLocaleString()} awaiting geo` : ''}`],
          ].filter(Boolean)} />
          {api.errorMessage && <div className="text-neon-red break-words font-mono">Error: {api.errorMessage}</div>}
          {api.envVars?.length > 0 && (
            <div className="space-y-1">
              <div className="text-caption font-medium text-osint-muted">Environment variables</div>
              <div className="flex flex-wrap gap-1">
                {api.envVars.map((v) => (
                  <Pill key={v.name} tone={v.set ? 'online' : v.role === 'optional' ? 'neutral' : 'offline'} title={`${v.role}${v.set ? ' · set' : ' · not set'}`}>
                    {v.name}{v.set ? ' set' : ' not set'}
                  </Pill>
                ))}
              </div>
            </div>
          )}
          {api.requiresKey && !isOperator && (
            <div className="text-osint-muted">Ping and scheduled probing are operator actions (read-only for you).</div>
          )}
          {api.requiresKey && isOperator && (
            <div className="flex flex-wrap items-center gap-2">
              <Button size="sm" variant="primary" busy={pinging} disabled={!api.configured}
                title={!api.configured ? `Set ${missing} first` : 'Probe once with your credentials'} onClick={pingNow}>
                Ping now
              </Button>
              <Button size="sm" busy={consentBusy} disabled={!api.probeConsent && !api.configured} aria-pressed={Boolean(api.probeConsent)}
                className={cx(api.probeConsent && 'border-status-online/40 text-status-online')}
                title={!api.configured && !api.probeConsent ? `Set ${missing} first`
                  : api.probeConsent ? 'Stop the scheduler from probing this source' : 'Allow the scheduler to probe this source every 2h'}
                onClick={toggleConsent}>
                {api.probeConsent ? 'Scheduled probing on' : 'Allow scheduled probing'}
              </Button>
              {actionError && <span className="text-neon-red font-mono">{actionError}</span>}
            </div>
          )}
          {api.url && (
            <div className="truncate">
              {/* Only http(s) becomes a link; anything else is shown as text. */}
              {isSafeUrl(api.url)
                ? <a href={api.url} target="_blank" rel="noopener noreferrer" className="text-neon-cyan hover:underline font-mono">{api.url}</a>
                : <span className="text-osint-muted font-mono">{api.url}</span>}
            </div>
          )}
          <ProbeDetail api={api} />
        </div>
      )}
    </li>
  );
}

/* One search-result row. Collapsed it shows what the search carries; opening
 * it reads that ONE source's status row (GET /api/status/:id) — the probe
 * request/response, env vars and consent that the list never needed. */
function adaptRow(row) {
  const need = row.health?.credentials_required || [];
  return {
    id: row.id, name: row.name || row.id, nameJa: row.name_ja, status: row.status || 'pending',
    gated: row.health?.state === 'gated', requiresKey: need.length > 0, configured: false,
    envVars: [], missingVars: need, category: row.category, type: row.type, description: row.description,
  };
}

function ApiRow({ row, expanded, onToggle }) {
  const full = useApi(expanded ? `/api/status/${encodeURIComponent(row.id)}` : null);
  const [upd, setUpd] = useState(null);
  const api = upd || full.data || adaptRow(row);
  const have = Boolean(upd || full.data);
  return (
    <>
      <ApiRowBody api={api} expanded={expanded && have} onToggle={onToggle} onApiUpdate={(u) => setUpd({ ...(full.data || adaptRow(row)), ...u })} />
      {expanded && !have && (
        <li className="px-4 py-2 border-b border-osint-border">
          {full.error ? <ErrorNotice error={full.error} title="Could not load this source's status row" onRetry={full.reload} />
            : <LoadingState label="Loading this source…" className="py-2 justify-start" />}
        </li>
      )}
    </>
  );
}

export default function SourcesPanel({ open, onClose }) {
  const [filter, setFilter] = useState('all');
  const [search, setSearch] = useState('');
  const [searchApplied, setSearchApplied] = useState('');
  const [expandedId, setExpandedId] = useState(null);

  // Counters only (?summary=1): the whole catalogue is never downloaded.
  const sum = useApi(open ? '/api/status?summary=1' : null, { poll: 30_000 });
  const path = useMemo(() => {
    const parts = [];
    if (FILTER_QUERY[filter]) parts.push(FILTER_QUERY[filter]);
    if (searchApplied) parts.push(`q=${encodeURIComponent(searchApplied)}`);
    return `/api/sources/search${parts.length ? `?${parts.join('&')}` : ''}`;
  }, [filter, searchApplied]);
  const list = usePagedList(path, { pageSize: 50, enabled: Boolean(open) });
  const rows = list.rows;
  const summary = sum.data?.summary;
  // A count the server did not send is not measured, never 0.
  const n = (v) => (v == null ? null : fmtCount(v));

  return (
    <Drawer open={open} onClose={onClose} title="Probe detail"
      subtitle="The last live probe of each source: request, response, credentials and scheduled-probing consent."
      footer={(
        <div className="flex items-center gap-2 flex-wrap text-caption text-osint-muted">
          <span className="font-mono">{sum.data ? `counters refresh every 30 s · updated ${relativeTime(sum.data.timestamp)}` : 'counters not loaded'}</span>
          <span className="ml-auto flex items-center gap-1.5 flex-wrap">
            <LinkButton size="sm" variant="ghost" to="/console/cameras">Camera discovery</LinkButton>
            <LinkButton size="sm" variant="ghost" to="/console/follow">Follow log</LinkButton>
            <LinkButton size="sm" variant="ghost" to="/console/database">Database</LinkButton>
          </span>
        </div>
      )}>
      <div className="px-4 py-3 space-y-3 border-b border-osint-border">
        {/* Failed refresh with counters still on screen: say they are old. */}
        {sum.error && (
          <ErrorNotice error={sum.error} title="Could not load the probe counters" onRetry={sum.reload}>
            {summary ? 'The counters below are the last successful fetch, not current.' : null}
          </ErrorNotice>
        )}
        {sum.loading && !summary && <LoadingState label="Loading counters…" className="py-2" />}
        {summary && (
          <div className="grid grid-cols-3 gap-2">
            <StatTile label="Online" value={n(summary.online)} tone="success" />
            <StatTile label="Degraded" value={n(summary.degraded)} tone="warning" />
            <StatTile label="Offline" value={n(summary.offline)} tone="danger" />
            <StatTile label="Pending" value={n(summary.pending)} />
            <StatTile label="Gated" value={n(summary.gated)} />
            <StatTile label="Keys set" value={summary.configured != null && summary.requiresKey != null ? `${summary.configured}/${summary.requiresKey}` : null} tone="cyan" />
          </div>
        )}
        <Toolbar>
          <SearchInput size="sm" aria-label="Search sources" placeholder="Search sources, then press Enter"
            value={search} onChange={(e) => setSearch(e.target.value)}
            onKeyDown={(e) => { if (e.key === 'Enter') setSearchApplied(search.trim()); }} />
        </Toolbar>
        <Segmented size="sm" label="Filter by health" value={filter} onChange={setFilter} options={FILTERS} />
      </div>

      {list.loading && rows.length === 0 && <LoadingState label="Searching the registry…" />}
      {list.error && <div className="px-4 py-3"><ErrorNotice error={list.error} title="Could not search sources" onRetry={list.reload} /></div>}
      {list.loaded && !list.error && rows.length === 0 && <EmptyState title="No source matches this filter." />}
      {rows.length > 0 && (
        <ul aria-label="Sources">
          {rows.map((row) => (
            <ApiRow key={row.id} row={row} expanded={expandedId === row.id}
              onToggle={() => setExpandedId((id) => (id === row.id ? null : row.id))} />
          ))}
        </ul>
      )}
      {rows.length > 0 && (
        <PagedFooter className="px-4 py-2" shown={rows.length} total={list.total} hasMore={list.hasMore} busy={list.loadingMore} onMore={list.loadMore} error={list.moreError} noun="sources" />
      )}
    </Drawer>
  );
}
