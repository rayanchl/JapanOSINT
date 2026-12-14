import React, { useMemo, useState } from 'react';
import apiUrl from '../../utils/apiUrl.js';
import { useApi } from '../../hooks/useApi.js';
import { usePagedList } from '../../hooks/usePagedList.js';
import { useAuthOptional } from '../../auth/AuthContext.jsx';
import { PagedFooter } from '../ui/kit.jsx';
import { relativeTime } from '../../utils/time.js';
import { isSafeUrl } from '../../utils/safeUrl.js';
import StatusBadge from '../ui/StatusBadge';
import LoadingSpinner from '../ui/LoadingSpinner';
import CameraDiscoveryThread from './CameraDiscoveryThread';
import FollowPanel from './FollowPanel';
import DatabaseExplorerTab from './DatabaseExplorerTab';
import DatabaseSchedulerTab from './DatabaseSchedulerTab';

const FILTERS = [
  { key: 'all', label: 'All' },
  { key: 'working', label: 'Working' },
  { key: 'online', label: 'Online' },
  { key: 'degraded', label: 'Degraded' },
  { key: 'offline', label: 'Offline' },
  { key: 'pending', label: 'Pending' },
  { key: 'gated', label: 'Gated / needs key' },
];

/* The panel pages through the server's own search instead of downloading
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

function KeyPills({ api }) {
  if (!api.requiresKey) {
    return (
      <span className="px-1.5 py-0.5 rounded text-[9px] bg-osint-border/40 text-osint-muted border border-osint-border/30">
        No key
      </span>
    );
  }
  if (api.configured) {
    return (
      <span
        className="px-1.5 py-0.5 rounded text-[9px] bg-status-online/15 text-status-online border border-status-online/30"
        title={api.envVars.filter((v) => v.set).map((v) => v.name).join(', ')}
      >
        ✓ Configured
      </span>
    );
  }
  return (
    <span
      className="px-1.5 py-0.5 rounded text-[9px] bg-status-offline/15 text-status-offline border border-status-offline/30"
      title={`Missing: ${api.missingVars.join(', ')}`}
    >
      ✗ Missing key
    </span>
  );
}

function ProbeDetail({ api }) {
  if (api.status === 'pending') {
    return (
      <div className="mt-2 px-2 py-1.5 rounded border border-osint-border/40 bg-osint-bg/40 text-[10px] text-osint-muted italic">
        Awaiting first probe…
      </div>
    );
  }

  const hasRequest = api.probeRequestUrl || api.probeRequestMethod;
  const hasResponse =
    api.probeResponseStatus != null ||
    api.probeResponseBody ||
    api.probeResponseHeaders;

  if (!hasRequest && !hasResponse) return null;

  return (
    <div className="mt-2 space-y-2">
      {hasRequest && (
        <div className="rounded border border-osint-border/40 bg-black/40 p-2">
          <div className="text-[9px] uppercase tracking-wider text-neon-cyan mb-1">
            Request
          </div>
          <div className="font-mono text-[10px] text-osint-text break-all">
            <span className="text-neon-green">
              {api.probeRequestMethod || 'GET'}
            </span>{' '}
            {api.probeRequestUrl}
          </div>
          {api.probeRequestHeaders && (
            <pre className="mt-1 font-mono text-[9.5px] text-osint-muted whitespace-pre-wrap break-all">
              {prettyJson(api.probeRequestHeaders)}
            </pre>
          )}
        </div>
      )}
      {hasResponse && (
        <div className="rounded border border-osint-border/40 bg-black/40 p-2">
          <div className="text-[9px] uppercase tracking-wider text-neon-cyan mb-1 flex items-center gap-2">
            <span>Response</span>
            {api.probeResponseStatus != null && (
              <span
                className={`font-mono ${
                  api.probeResponseStatus >= 200 && api.probeResponseStatus < 300
                    ? 'text-status-online'
                    : api.probeResponseStatus >= 400
                    ? 'text-status-offline'
                    : 'text-status-degraded'
                }`}
              >
                HTTP {api.probeResponseStatus}
              </span>
            )}
          </div>
          {api.probeResponseHeaders && (
            <pre className="font-mono text-[9.5px] text-osint-muted whitespace-pre-wrap break-all max-h-32 overflow-y-auto">
              {prettyJson(api.probeResponseHeaders)}
            </pre>
          )}
          {api.probeResponseBody && (
            <pre className="mt-1 font-mono text-[9.5px] text-osint-text whitespace-pre-wrap break-all max-h-64 overflow-y-auto border-t border-osint-border/30 pt-1">
              {api.probeResponseBody}
            </pre>
          )}
        </div>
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

  const pingNow = async (e) => {
    e.stopPropagation();
    setActionError(null);
    setPinging(true);
    try {
      const res = await fetch(apiUrl(`/api/status/${encodeURIComponent(api.id)}/probe`), {
        method: 'POST',
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const updated = await res.json();
      onApiUpdate?.(updated);
    } catch (err) {
      setActionError(err.message || 'Ping failed');
    } finally {
      setPinging(false);
    }
  };

  const toggleConsent = async (e) => {
    e.stopPropagation();
    setActionError(null);
    setConsentBusy(true);
    try {
      const res = await fetch(apiUrl(`/api/status/${encodeURIComponent(api.id)}/consent`), {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        // The server reads `consent` (httpd.c) and 400s anything else.
        body: JSON.stringify({ consent: !api.probeConsent }),
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const updated = await res.json();
      onApiUpdate?.(updated);
    } catch (err) {
      setActionError(err.message || 'Consent update failed');
    } finally {
      setConsentBusy(false);
    }
  };

  return (
    <div className="border border-osint-border/40 rounded bg-osint-bg/40">
      <button
        type="button"
        onClick={onToggle}
        className="w-full grid grid-cols-12 gap-2 items-center px-2 py-1.5 text-left hover:bg-white/5 transition-colors"
      >
        <div className="col-span-5 truncate">
          <div className="text-[11px] text-osint-text font-medium truncate">
            {api.name}
          </div>
          {api.nameJa && (
            <div className="text-[9px] text-osint-muted truncate">{api.nameJa}</div>
          )}
          {api.gated && (
            <div className="mt-0.5">
              <span
                className="px-1.5 py-0.5 rounded text-[9px] bg-status-degraded/15 text-status-degraded border border-status-degraded/30"
                title="Open the card and use Ping / Allow scheduled probing"
              >
                Probing needs API credentials — manual ping in card settings
              </span>
            </div>
          )}
        </div>
        <div className="col-span-3">
          <StatusBadge type="status" value={api.gated ? 'gated' : api.status} />
        </div>
        <div className="col-span-3 flex justify-end">
          <KeyPills api={api} />
        </div>
        <div className="col-span-1 text-osint-muted text-xs text-right">
          {expanded ? '▾' : '▸'}
        </div>
      </button>

      {expanded && (
        <div className="px-3 pb-2 pt-1 text-[10px] text-osint-muted border-t border-osint-border/40 space-y-1">
          {api.description && (
            <div className="text-osint-text">{api.description}</div>
          )}
          <div className="grid grid-cols-2 gap-x-4 gap-y-0.5 font-mono">
            <div>
              Category: <span className="text-osint-text">{api.category}</span>
            </div>
            <div>
              Type: <span className="text-osint-text">{api.type}</span>
            </div>
            <div>
              Last check:{' '}
              <span className="text-osint-text">{relativeTime(api.lastCheck)}</span>
            </div>
            <div>
              Last success:{' '}
              <span className="text-osint-text">
                {relativeTime(api.lastSuccess)}
              </span>
            </div>
            {api.responseTimeMs != null && (
              <div>
                Response:{' '}
                <span className="text-osint-text">{api.responseTimeMs} ms</span>
              </div>
            )}
            {api.recordsCount != null && (
              <div>
                Records:{' '}
                <span className="text-osint-text">{api.recordsCount}</span>
              </div>
            )}
            {(api.intelTotal ?? 0) > 0 && (
              <div className="col-span-2 pt-0.5 mt-0.5 border-t border-osint-border/30">
                <span className="text-osint-muted">Intel master:</span>{' '}
                <span className="text-osint-text">{api.intelTotal.toLocaleString()}</span>
                {' · '}
                <span className="text-status-online">{api.intelGeocoded.toLocaleString()} geocoded</span>
                {api.intelUngeocoded > 0 && (
                  <>
                    {' · '}
                    <span className="text-osint-muted">
                      {api.intelUngeocoded.toLocaleString()} ungeocoded
                    </span>
                  </>
                )}
                {api.intelAwaitingGeo > 0 && (
                  <>
                    {' · '}
                    <span className="text-status-pending" title="Awaiting LLM geocoder">
                      {api.intelAwaitingGeo.toLocaleString()} awaiting geo
                    </span>
                  </>
                )}
              </div>
            )}
          </div>
          {api.errorMessage && (
            <div className="text-status-offline break-words">
              Error: {api.errorMessage}
            </div>
          )}
          {api.envVars && api.envVars.length > 0 && (
            <div className="pt-1">
              <div className="text-osint-muted uppercase tracking-wider text-[9px] mb-0.5">
                Environment variables
              </div>
              <div className="flex flex-wrap gap-1">
                {api.envVars.map((v) => (
                  <span
                    key={v.name}
                    className={`px-1.5 py-0.5 rounded border font-mono text-[9px] ${
                      v.set
                        ? 'bg-status-online/10 text-status-online border-status-online/30'
                        : v.role === 'optional'
                        ? 'bg-osint-border/40 text-osint-muted border-osint-border/30'
                        : 'bg-status-offline/10 text-status-offline border-status-offline/30'
                    }`}
                    title={`${v.role}${v.set ? ' · set' : ' · not set'}`}
                  >
                    {v.set ? '✓ ' : '✗ '}
                    {v.name}
                  </span>
                ))}
              </div>
            </div>
          )}
          {api.requiresKey && !isOperator && (
            <div className="pt-1 text-[10px] text-osint-muted">Ping and scheduled probing are operator actions (read-only for you).</div>
          )}
          {api.requiresKey && isOperator && (
            <div className="pt-1 flex flex-wrap items-center gap-2">
              <button
                type="button"
                onClick={pingNow}
                disabled={pinging || !api.configured}
                title={!api.configured ? `Set ${api.missingVars.join(', ')} first` : 'Probe once with your credentials'}
                className="px-2 py-0.5 rounded text-[10px] border bg-neon-cyan/10 text-neon-cyan border-neon-cyan/40 hover:bg-neon-cyan/20 disabled:opacity-40 disabled:cursor-not-allowed transition-colors"
              >
                {pinging ? 'Pinging…' : 'Ping now'}
              </button>
              <button
                type="button"
                onClick={toggleConsent}
                disabled={consentBusy || (!api.probeConsent && !api.configured)}
                title={
                  !api.configured && !api.probeConsent
                    ? `Set ${api.missingVars.join(', ')} first`
                    : api.probeConsent
                    ? 'Stop the scheduler from probing this source'
                    : 'Allow the scheduler to probe this source every 2h'
                }
                className={`px-2 py-0.5 rounded text-[10px] border transition-colors disabled:opacity-40 disabled:cursor-not-allowed ${
                  api.probeConsent
                    ? 'bg-status-online/10 text-status-online border-status-online/40 hover:bg-status-online/20'
                    : 'bg-osint-border/40 text-osint-text border-osint-border/40 hover:bg-gray-600/40'
                }`}
              >
                {consentBusy
                  ? '…'
                  : api.probeConsent
                  ? '✓ Scheduled probing on'
                  : 'Allow scheduled probing'}
              </button>
              {actionError && (
                <span className="text-[9px] text-status-offline">{actionError}</span>
              )}
            </div>
          )}
          {api.url && (
            <div className="truncate">
              {/* Only http(s) becomes a link; anything else is shown as text. */}
              {isSafeUrl(api.url) ? (
                <a
                  href={api.url}
                  target="_blank"
                  rel="noopener noreferrer"
                  className="text-neon-cyan hover:underline"
                >
                  {api.url}
                </a>
              ) : <span className="text-osint-muted font-mono">{api.url}</span>}
            </div>
          )}
          <ProbeDetail api={api} />
        </div>
      )}
    </div>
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
        <div className="text-[10px] text-osint-muted px-2 pb-1">
          {full.error ? `Could not load this source's status row: ${full.error.message}` : 'Loading this source…'}
        </div>
      )}
    </>
  );
}

export default function SourcesPanel({ onClose }) {
  const [filter, setFilter] = useState('all');
  const [search, setSearch] = useState('');
  const [searchApplied, setSearchApplied] = useState('');
  const [expandedId, setExpandedId] = useState(null);
  // Tabs: sources | discovery | follow | tables | scheduler
  const [tab, setTab] = useState('sources');

  // Counters only (?summary=1): the whole catalogue is never downloaded.
  const sum = useApi('/api/status?summary=1', { poll: 30_000 });
  const data = sum.data;
  const loading = sum.loading;
  const error = sum.error ? (sum.error.message || 'Failed to load') : null;
  const path = useMemo(() => {
    const parts = [];
    if (FILTER_QUERY[filter]) parts.push(FILTER_QUERY[filter]);
    if (searchApplied) parts.push(`q=${encodeURIComponent(searchApplied)}`);
    return `/api/sources/search${parts.length ? `?${parts.join('&')}` : ''}`;
  }, [filter, searchApplied]);
  const list = usePagedList(path, { pageSize: 50, enabled: tab === 'sources' });
  const filtered = list.rows;

  const summary = data?.summary;

  return (
    <div className="glass-panel flex flex-col w-[720px] max-w-[95vw] max-h-[80vh] shadow-xl">
      <div className="flex items-center justify-between px-4 py-2 border-b border-osint-border/50 flex-shrink-0">
        <div className="flex items-center gap-3 flex-wrap">
          {[
            { id: 'sources',   label: 'Sources' },
            { id: 'discovery', label: 'Camera Discovery' },
            { id: 'follow',    label: 'Follow' },
            { id: 'tables',    label: 'DB Tables' },
            { id: 'scheduler', label: 'Scheduler' },
          ].map((t) => (
            <button
              key={t.id}
              type="button"
              onClick={() => setTab(t.id)}
              className={`text-sm font-bold transition-colors ${
                tab === t.id ? 'text-neon-cyan' : 'text-osint-muted hover:text-osint-text'
              }`}
            >
              {t.label}
            </button>
          ))}
          {tab === 'sources' && summary && (
            <span className="text-[10px] text-osint-muted font-mono">
              {summary.working}/{summary.total} working
            </span>
          )}
        </div>
        <button
          type="button"
          onClick={onClose}
          className="text-osint-muted hover:text-neon-cyan text-sm leading-none"
          aria-label="Close"
        >
          ✕
        </button>
      </div>

      {tab === 'discovery' && (
        <div className="flex-1 flex flex-col min-h-0">
          <CameraDiscoveryThread />
        </div>
      )}

      {tab === 'follow' && (
        <div className="flex-1 flex flex-col min-h-0">
          <FollowPanel embedded />
        </div>
      )}

      {tab === 'tables' && (
        <div className="flex-1 flex flex-col min-h-0">
          <DatabaseExplorerTab />
        </div>
      )}

      {tab === 'scheduler' && (
        <div className="flex-1 flex flex-col min-h-0">
          <DatabaseSchedulerTab />
        </div>
      )}

      {tab === 'sources' && (
      <>


      {summary && (
        <div className="grid grid-cols-6 gap-2 px-4 py-2 text-[10px] border-b border-osint-border/40 flex-shrink-0">
          <div>
            <div className="text-osint-muted">Online</div>
            <div className="font-mono text-status-online">{summary.online}</div>
          </div>
          <div>
            <div className="text-osint-muted">Degraded</div>
            <div className="font-mono text-status-degraded">
              {summary.degraded}
            </div>
          </div>
          <div>
            <div className="text-osint-muted">Offline</div>
            <div className="font-mono text-status-offline">
              {summary.offline}
            </div>
          </div>
          <div>
            <div className="text-osint-muted">Pending</div>
            <div className="font-mono text-osint-muted">
              {summary.pending ?? 0}
            </div>
          </div>
          <div>
            <div className="text-osint-muted">Gated</div>
            <div className="font-mono text-osint-text">
              {summary.gated ?? 0}
            </div>
          </div>
          <div>
            <div className="text-osint-muted">Keys set</div>
            <div className="font-mono text-neon-cyan">
              {summary.configured}/{summary.requiresKey}
            </div>
          </div>
        </div>
      )}

      <div className="px-3 py-2 border-b border-osint-border/40 space-y-2 flex-shrink-0">
        <input
          type="search"
          aria-label="Search sources"
          placeholder="Search sources (press Enter)…"
          value={search}
          onChange={(e) => setSearch(e.target.value)}
          onKeyDown={(e) => { if (e.key === 'Enter') setSearchApplied(search.trim()); }}
          className="w-full bg-osint-bg/60 border border-osint-border rounded px-2 py-1 text-xs text-osint-text placeholder:text-osint-muted/70 focus:outline-none focus:border-neon-cyan/50"
        />
        <div className="flex flex-wrap gap-1">
          {FILTERS.map((f) => (
            <button
              key={f.key}
              type="button"
              aria-pressed={filter === f.key}
              onClick={() => setFilter(f.key)}
              className={`px-2 py-0.5 rounded text-[10px] border transition-colors ${
                filter === f.key
                  ? 'bg-neon-cyan/15 text-neon-cyan border-neon-cyan/40'
                  : 'bg-osint-bg/40 text-osint-muted border-osint-border hover:text-osint-text'
              }`}
            >
              {f.label}
            </button>
          ))}
        </div>
      </div>

      <div className="flex-1 overflow-y-auto px-3 py-2 space-y-1">
        {loading && !data && (
          <div className="flex items-center justify-center py-6">
            <LoadingSpinner />
          </div>
        )}
        {/* Gating this on `!data` hid every failed 30s refresh: the rows below
         *  stayed on screen with their status badges asserting a health we had
         *  stopped being able to confirm. State it in-band instead. */}
        {error && (
          <div className="text-status-offline text-xs px-2 py-3">
            Failed to load sources: {error}
            {data && ' — the rows below are the last successful fetch, not current.'}
          </div>
        )}
        {list.loading && filtered.length === 0 && (
          <div className="flex items-center justify-center py-6"><LoadingSpinner /></div>
        )}
        {list.error && (
          <div className="text-status-offline text-xs px-2 py-3">Failed to search sources: {list.error.message}</div>
        )}
        {list.loaded && !list.error && filtered.length === 0 && (
          <div className="text-osint-muted text-xs px-2 py-4 text-center">
            No sources match the current filter.
          </div>
        )}
        {filtered.map((row) => (
          <ApiRow
            key={row.id}
            row={row}
            expanded={expandedId === row.id}
            onToggle={() => setExpandedId((id) => (id === row.id ? null : row.id))}
          />
        ))}
        {filtered.length > 0 && (
          <PagedFooter shown={filtered.length} total={list.total} hasMore={list.hasMore} busy={list.loadingMore} onMore={list.loadMore} error={list.moreError} noun="sources" />
        )}
      </div>

      {data && (
        <div className="px-3 py-1.5 border-t border-osint-border/40 text-[10px] text-osint-muted flex items-center justify-between flex-shrink-0">
          <span>Counters refresh every 30 s</span>
          <span className="font-mono">
            Updated {relativeTime(data.timestamp)}
          </span>
        </div>
      )}
      </>
      )}
    </div>
  );
}
