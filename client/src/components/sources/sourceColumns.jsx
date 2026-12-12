import React from 'react';
import { Link } from 'react-router-dom';
import { Pill } from '../ui/kit.jsx';
import { relativeTime } from '../../utils/time.js';
import { fmtCount, fmtInterval, statusTone, gradeTone } from '../../utils/sourceFormat.js';

/* The registered-source columns shared by the Sources list and a collector's
 * page (one row shape, one table). `sortKey` names the server's sort for the
 * column (sourceapi.c hit_cmp: name, id, items, fetched, grade, collector,
 * interval): these lists are paged, so a header click asks the server. */

function StatusCell({ s, withHealth }) {
  return (
    <>
      <Pill tone={statusTone(s.status)}>{s.status || 'pending'}</Pill>
      {/* WHY it is not working, next to the fact that it is not. The engine
          records the reason and the remedy. */}
      {withHealth && s.health && !s.health.working && (
        <div className="mt-1 text-caption text-osint-muted max-w-[180px]">
          <span className="font-mono">{s.health.state}</span>
          {s.health.http_status ? <span className="font-mono"> · {s.health.http_status}</span> : null}
          {s.health.credentials_required?.length ? (
            <div className="font-mono truncate" title={s.health.credentials_required.join(', ')}>
              needs {s.health.credentials_required.join(', ')}
            </div>
          ) : null}
          {s.health.remedy && <div className="truncate" title={s.health.remedy}>{s.health.remedy}</div>}
        </div>
      )}
    </>
  );
}

export function sourceColumns({ withCollector = false, withHealth = false } = {}) {
  return [
    { key: 'status', header: 'Status', render: (s) => <StatusCell s={s} withHealth={withHealth} /> },
    {
      key: 'name', header: 'Source', sortable: true, className: 'min-w-[220px]',
      render: (s) => (
        <>
          <Link to={`/console/sources/${encodeURIComponent(s.id)}`} className="text-osint-text hover:text-accent">{s.name || s.id}</Link>
          {s.name_ja && s.name_ja !== s.name && <span className="ml-2 text-osint-muted">{s.name_ja}</span>}
          <div className="font-mono text-caption text-osint-muted truncate max-w-[360px]" title={s.id}>{s.id}{s.category ? ` · ${s.category}` : ''}{s.host ? ` · ${s.host}` : ''}</div>
        </>
      ),
    },
    withCollector && {
      key: 'collector', header: 'Collector', sortable: true,
      render: (s) => (
        <>
          <Link to={`/console/collectors/${encodeURIComponent(s.collector)}`} className="font-mono text-osint-muted hover:text-accent" title={s.collector_label || s.collector}>{s.collector}</Link>
          {s.group && <div><Link to={`/console/collectors/${encodeURIComponent(s.group)}`} className="text-caption text-osint-muted hover:text-accent" title={s.group}>{s.group_label || s.group}</Link></div>}
        </>
      ),
    },
    { key: 'engine', header: 'Engine · kind', className: 'font-mono text-osint-muted', render: (s) => `${s.engine} · ${s.kind}` },
    {
      key: 'interval', header: 'Interval', sortable: true, className: 'font-mono text-osint-muted', nowrap: true,
      render: (s) => `${fmtInterval(s.interval)}${s.sched?.effectiveInterval && s.sched.effectiveInterval !== s.interval ? ` → ${fmtInterval(s.sched.effectiveInterval)}` : ''}`,
    },
    {
      key: 'items', header: 'Items', align: 'right', sortable: true, className: 'font-mono text-neon-green',
      render: (s) => <>{fmtCount(s.item_count)}{s.notices > 0 && <span className="text-osint-muted" title="engine notices stored"> +{s.notices}n</span>}</>,
    },
    {
      key: 'fetched', header: 'Last fetched', sortable: true, defaultDir: 'desc', className: 'font-mono text-osint-muted', nowrap: true,
      render: (s) => <span title={s.last_fetched || 'never'}>{s.last_fetched ? relativeTime(s.last_fetched) : 'never'}</span>,
    },
    {
      key: 'grade', header: 'Grade', sortable: true, defaultDir: 'desc',
      render: (s) => (s.trust?.rated ? <Pill tone={gradeTone(s.trust.grade)}>{s.trust.grade}</Pill> : <span className="text-osint-muted">unrated</span>),
    },
  ].filter(Boolean);
}

/** The URL's `sort` + `desc` as the Table's sort, and back. */
export function tableSort(sort, desc) {
  return { key: sort || 'name', dir: desc ? 'desc' : 'asc' };
}
