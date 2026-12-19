import React, { useEffect, useMemo, useState } from 'react';
import { api, errorMessage, rejectBodyError } from '../../api/client.js';
import { relativeTime, fmtAbs } from '../../utils/time.js';
import { Table, Toolbar, SearchInput, Segmented, Pill, SectionLabel, ErrorNotice, LoadingState, EmptyState, statusTone } from '../ui/kit.jsx';

const STATUS_FILTERS = [
  { value: 'all', label: 'All' },
  { value: 'online', label: 'Online' },
  { value: 'degraded', label: 'Degraded' },
  { value: 'offline', label: 'Offline' },
  { value: 'pending', label: 'Pending' },
];

/* /api/db/scheduler sends every source's row at once, so the table sorts in
 * the browser over the whole list. */
const COLUMNS = [
  { key: 'id', header: 'Source', sortable: true,
    render: (s) => <><div className="font-mono text-osint-text">{s.id}</div><div className="text-osint-muted truncate max-w-[220px]">{s.name}</div></> },
  { key: 'category', header: 'Category', sortable: true, className: 'font-mono text-osint-muted', render: (s) => s.category || '—' },
  { key: 'status', header: 'Status', sortable: true, render: (s) => <Pill tone={statusTone(s.status)}>{s.status}</Pill> },
  { key: 'last_check', header: 'Last check', sortable: true, defaultDir: 'desc', nowrap: true, className: 'font-mono', render: (s) => <span title={fmtAbs(s.last_check)}>{relativeTime(s.last_check)}</span> },
  { key: 'last_success', header: 'Last success', sortable: true, defaultDir: 'desc', nowrap: true, className: 'font-mono', render: (s) => <span title={fmtAbs(s.last_success)}>{relativeTime(s.last_success)}</span> },
  { key: 'records_count', header: 'Records', align: 'right', sortable: true, className: 'font-mono', render: (s) => (s.records_count != null ? s.records_count.toLocaleString() : '—') },
  { key: 'response_time_ms', header: 'Response ms', align: 'right', sortable: true, className: 'font-mono', render: (s) => (s.response_time_ms != null ? s.response_time_ms : '—') },
];

export default function DatabaseSchedulerTab() {
  const [state, setState] = useState(null);
  const [loading, setLoading] = useState(true);
  // Behind the same operator gate as /api/db/tables: without this the tab
  // rendered "Scheduled jobs" with nothing under it and a "0/0" source count,
  // which reads as "nothing is scheduled" rather than "we were refused".
  const [error, setError] = useState(null);
  const [filter, setFilter] = useState('all');
  const [q, setQ] = useState('');

  useEffect(() => {
    let alive = true;   // `loading` starts true: this runs once, on mount
    // Shared client: a refusal shows the server's own reason, not "HTTP 403".
    api.get('/api/db/scheduler')
      .then((j) => { rejectBodyError(j); if (alive) { setState(j); setError(null); } })
      .catch((err) => { if (alive) setError(errorMessage(err)); })
      .finally(() => { if (alive) setLoading(false); });
    return () => { alive = false; };
  }, []);

  const filteredSources = useMemo(() => {
    if (!state) return [];
    let rows = state.sources || [];
    if (filter !== 'all') rows = rows.filter((s) => s.status === filter);
    const qq = q.trim().toLowerCase();
    if (qq) {
      rows = rows.filter((s) =>
        s.id.toLowerCase().includes(qq) ||
        (s.name || '').toLowerCase().includes(qq) ||
        (s.category || '').toLowerCase().includes(qq),
      );
    }
    return rows;
  }, [state, filter, q]);

  return (
    <div className="flex flex-col h-full overflow-hidden">
      {/* Jobs */}
      <section className="p-3 border-b border-osint-border space-y-2 flex-shrink-0 max-h-[40%] overflow-y-auto" aria-label="Scheduled jobs">
        <SectionLabel>Scheduled jobs</SectionLabel>
        {loading && !state && <LoadingState label="Loading the scheduler…" className="py-2" />}
        {!loading && error && (
          <ErrorNotice error={error} title="Could not load the scheduler">Nothing below was obtained.</ErrorNotice>
        )}
        {state && (state.jobs || []).length === 0 && <EmptyState className="py-3" title="The scheduler reported no jobs." />}
        {state && (state.jobs || []).length > 0 && (
          <div className="grid grid-cols-1 md:grid-cols-3 gap-2">
            {(state.jobs || []).map((j) => (
              <div key={j.id} className="rounded-control border border-osint-border bg-osint-bg p-2 space-y-1">
                <div className="flex items-center justify-between gap-2">
                  <span className="font-mono text-xs text-osint-text truncate">{j.id}</span>
                  <code className="text-caption text-osint-muted">{j.cron}</code>
                </div>
                <div className="text-caption text-osint-muted">{j.description}</div>
                <div className="text-caption font-mono space-y-0.5">
                  <div><span className="text-osint-muted">Last:</span> <span className="text-osint-text">{relativeTime(j.last_run)}</span><span className="text-osint-muted"> · {fmtAbs(j.last_run)}</span></div>
                  <div><span className="text-osint-muted">Next:</span> <span className="text-osint-text">{relativeTime(j.next_run)}</span><span className="text-osint-muted"> · {fmtAbs(j.next_run)}</span></div>
                </div>
              </div>
            ))}
          </div>
        )}
      </section>

      {/* Source grid */}
      <Toolbar className="px-3 py-2 border-b border-osint-border flex-shrink-0">
        <Segmented size="sm" label="Filter by status" value={filter} onChange={setFilter} options={STATUS_FILTERS} />
        <SearchInput size="sm" mono aria-label="Filter sources" placeholder="Filter by id, name, category" value={q} onChange={(e) => setQ(e.target.value)} />
        <span className="text-xs font-mono text-osint-muted">
          {state ? `${filteredSources.length}/${state.sources?.length ?? 0}` : '—'}
        </span>
      </Toolbar>

      <div className="flex-1 min-h-0">
        {state && (
          <Table dense framed={false} scroll="fill" className="h-full" caption="Scheduled sources"
            columns={COLUMNS} rows={filteredSources} defaultSort={{ key: 'last_check', dir: 'desc' }}
            empty={(state.sources || []).length ? 'No source matches this filter.' : 'The scheduler reported no sources.'} />
        )}
      </div>
    </div>
  );
}
