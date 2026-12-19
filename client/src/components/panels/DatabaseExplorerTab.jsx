import React, { useEffect, useMemo, useState } from 'react';
import { api, errorMessage, rejectBodyError } from '../../api/client.js';
import { Table, Toolbar, SearchInput, Select, Button, ErrorNotice, cx } from '../ui/kit.jsx';

const PAGE_SIZES = [25, 50, 100, 200];

function fmtCell(v) {
  if (v === null || v === undefined) return <span className="text-osint-muted">—</span>;
  if (typeof v === 'number') return String(v);
  if (typeof v === 'boolean') return v ? 'true' : 'false';
  const s = String(v);
  if (s.length <= 60) return s;
  return s.slice(0, 57) + '…';
}

export default function DatabaseExplorerTab() {
  const [tables, setTables] = useState([]);
  const [selected, setSelected] = useState(null);
  const [q, setQ] = useState('');
  const [limit, setLimit] = useState(50);
  const [offset, setOffset] = useState(0);
  const [orderBy, setOrderBy] = useState(null);
  const [orderDir, setOrderDir] = useState('DESC');
  const [data, setData] = useState(null);
  const [loading, setLoading] = useState(false);
  const [expandedRow, setExpandedRow] = useState(null);
  // /api/db/* sits behind the operator gate (native/core/httpd.c opgate_check):
  // the session's bearer rides along (auth/session.js), but a session that is
  // not an operator is refused. Swallowing that rendered "no tables"/"No
  // rows." — an assertion that the database is empty, manufactured out of a
  // request we were refused.
  const [tablesError, setTablesError] = useState(null);
  const [rowsError, setRowsError] = useState(null);

  // Load the table list once.
  useEffect(() => {
    // Through the shared client (2026-11-07): the raw fetch turned a refusal
    // into a bare "HTTP 403" and dropped the server's reason.
    api.get('/api/db/tables')
      .then((j) => {
        // Server returns a bare array; older code returned { tables: [...] }.
        const list = Array.isArray(j) ? j : (rejectBodyError(j)?.tables || []);
        setTables(list);
        setTablesError(null);
        if (list.length && !selected) setSelected(list[0].name);
      })
      .catch((err) => { setTables([]); setTablesError(errorMessage(err)); });
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  // Reload rows whenever the query changes. An in-flight request is dropped
  // on cleanup so a slow response can't overwrite a newer table's rows.
  // A changed query marks the rows as loading while rendering (not in the effect).
  const queryKey = selected ? `${selected}|${q}|${limit}|${offset}|${orderBy}|${orderDir}` : null;
  const [prevQueryKey, setPrevQueryKey] = useState(null);
  if (prevQueryKey !== queryKey) { setPrevQueryKey(queryKey); if (queryKey) setLoading(true); }
  useEffect(() => {
    if (!selected) return undefined;
    let ignore = false;
    const params = new URLSearchParams();
    params.set('limit', String(limit));
    params.set('offset', String(offset));
    if (q) params.set('q', q);
    if (orderBy) {
      params.set('orderBy', orderBy);
      params.set('orderDir', orderDir);
    }
    // dbexplorerapi.c answers some refusals (an unknown column, a bad
    // filter) with HTTP 200, `error` and an empty `rows` — read as "No rows."
    // that was a claim about the table made out of a refused query. A body
    // error is a failure here whatever the status (2026-11-07).
    api.get(`/api/db/tables/${encodeURIComponent(selected)}?${params}`)
      .then((j) => { rejectBodyError(j); if (!ignore) { setData({ ...j, rows: Array.isArray(j?.rows) ? j.rows : [] }); setRowsError(null); } })
      .catch((err) => { if (!ignore) { setData(null); setRowsError(errorMessage(err)); } })
      .finally(() => { if (!ignore) setLoading(false); });
    return () => { ignore = true; };
  }, [selected, q, limit, offset, orderBy, orderDir]);

  const pageCount = data && data.total > 0 ? Math.ceil(data.total / limit) : 1;
  const pageIndex = Math.floor(offset / limit) + 1;

  // The server sorts the whole table (dbexplorerapi.c orderBy/orderDir);
  // the Table reports the header click, the query re-runs from offset 0.
  const handleSort = ({ key, dir }) => {
    setOrderBy(key);
    setOrderDir(dir === 'asc' ? 'ASC' : 'DESC');
    setOffset(0);
  };
  const selectedMeta = useMemo(
    () => tables.find((t) => t.name === selected),
    [tables, selected],
  );

  const columns = useMemo(() => (selectedMeta?.columns || []).map((c) => ({
    key: c.name,
    header: c.name,
    title: `${c.name} · ${c.type}`,
    sortable: true,
    defaultDir: 'desc',
    className: 'font-mono text-osint-text',
    render: (row) => <span title={row[c.name] != null ? String(row[c.name]) : ''}>{fmtCell(row[c.name])}</span>,
  })), [selectedMeta]);

  return (
    <div className="flex h-full">
      {/* Left: table list */}
      <nav aria-label="Tables" className="w-44 flex-shrink-0 border-r border-osint-border overflow-y-auto">
        {tablesError && (
          <ErrorNotice className="m-2" error={tablesError} title="Could not load the table list">
            This endpoint is operator-gated: an empty list here is not a statement about the database.
          </ErrorNotice>
        )}
        {tables.map((t) => (
          <button
            key={t.name}
            type="button"
            aria-current={selected === t.name ? 'true' : undefined}
            onClick={() => {
              if (selected === t.name) return;
              // Reset filter/pagination synchronously with the switch so the
              // rows effect only ever fires once, with the new table's params.
              setQ('');
              setOffset(0);
              setOrderBy(null);
              setExpandedRow(null);
              setSelected(t.name);
            }}
            className={cx('w-full text-left px-3 py-1.5 border-b border-osint-border/50 hover:bg-osint-panel transition-colors',
              selected === t.name ? 'bg-accent/10 text-accent' : 'text-osint-text')}
          >
            <div className="font-mono text-xs truncate">{t.name}</div>
            <div className="text-caption text-osint-muted">{t.row_count.toLocaleString()} rows</div>
          </button>
        ))}
      </nav>

      {/* Right: rows */}
      <div className="flex-1 min-w-0 flex flex-col overflow-hidden">
        <Toolbar className="px-3 py-2 border-b border-osint-border">
          <SearchInput size="sm" mono aria-label="Filter text columns" placeholder="Filter text columns"
            value={q} onChange={(e) => { setQ(e.target.value); setOffset(0); }} />
          <Select size="sm" aria-label="Rows per page" value={limit} onChange={(e) => { setLimit(parseInt(e.target.value, 10)); setOffset(0); }}>
            {PAGE_SIZES.map((n) => <option key={n} value={n}>{n} per page</option>)}
          </Select>
        </Toolbar>

        <div className="flex-1 min-h-0">
          {selected && (
            <Table
              dense framed={false} scroll="fill" className="h-full"
              caption={`Rows of ${selected}`}
              columns={columns}
              rows={data && selectedMeta ? data.rows : []}
              rowKey={(r, i) => i}
              loading={loading}
              loadingLabel={`Reading ${selected}…`}
              error={rowsError}
              errorTitle={`Could not read ${selected}: no rows were obtained (a failed request, not an empty table)`}
              empty={q ? 'No row matches this filter.' : 'This table has no rows.'}
              sort={orderBy ? { key: orderBy, dir: orderDir === 'ASC' ? 'asc' : 'desc' } : null}
              onSortChange={handleSort}
              onRowClick={(_, idx) => setExpandedRow(expandedRow === idx ? null : idx)}
              renderExpanded={(row, idx) => (expandedRow === idx ? (
                <pre className="text-caption font-mono text-osint-text whitespace-pre-wrap break-all max-h-64 overflow-auto">{JSON.stringify(row, null, 2)}</pre>
              ) : null)}
            />
          )}
        </div>

        {/* Pagination */}
        {data && data.total > 0 && (
          <div className="flex items-center justify-between gap-2 px-3 py-1.5 border-t border-osint-border text-xs text-osint-muted">
            <div className="font-mono">
              {offset + 1}–{Math.min(offset + data.rows.length, data.total)} of{' '}
              <span className="text-osint-text">{data.total.toLocaleString()}</span>
            </div>
            <div className="flex items-center gap-2">
              <Button size="sm" disabled={offset <= 0} onClick={() => setOffset(Math.max(0, offset - limit))}>Previous</Button>
              <span className="font-mono">Page {pageIndex} / {pageCount}</span>
              <Button size="sm" disabled={offset + limit >= data.total} onClick={() => setOffset(offset + limit)}>Next</Button>
            </div>
          </div>
        )}
      </div>
    </div>
  );
}
