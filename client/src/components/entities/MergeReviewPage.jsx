import React, { useEffect, useRef, useState } from 'react';
import { fmtAbs } from '../../utils/time.js';
import { Link } from 'react-router-dom';
import { LuRefreshCw, LuCheck, LuX } from 'react-icons/lu';
import { api, ApiError } from '../../api/client.js';
import { useApi } from '../../hooks/useApi.js';
import { useAuthOptional } from '../../auth/AuthContext.jsx';
import {
  Page, Section, Pill, Button, Segmented, ConfirmDialog, ErrorNotice, EmptyState, LoadingState, PagedFooter, toast,
} from '../ui/kit.jsx';

/**
 * Entity merge review — GET /api/entities/merge-review?status=&limit=&offset=
 * and POST /api/entities/merge-review/approve | reject with
 * {entity_a, entity_b} (core/entity_review.h). Listing is open to any
 * workspace member (RG_TENANT); approve and reject are platform-operator
 * only (RG_OPERATOR, core/routes.c), so a non-operator sees the queue
 * read-only. A decision answers 200
 * {"ok":true,"entity_a","entity_b","status":"approved"|"rejected"}.
 *
 * The resolver merges two entities on its own only when the judge says
 * "same" AND both carry the same exact identifier; every other "same"
 * verdict waits here for a person. Approving performs the union, which
 * cannot be undone (the losing row is deleted), so it sits behind a
 * confirmation. Rejecting only closes the pair. The judge's confidence and
 * reason are shown as the judge's, for the reviewer to weigh.
 *
 * Server answers: 404 the pair is not visible to this account, 409 already
 * decided or the union was refused (with the reason), 500 database error.
 */

export const PAGE = 50;
const STATUSES = [
  { value: 'pending', label: 'Pending' },
  { value: 'approved', label: 'Approved' },
  { value: 'rejected', label: 'Rejected' },
  { value: 'all', label: 'All' },
];
const STATUS_TONE = { pending: 'warning', approved: 'accent', rejected: 'neutral' };

export function listUrl(status, offset = 0) {
  const q = new URLSearchParams({ limit: String(PAGE), offset: String(offset) });
  if (status && status !== 'all') q.set('status', status);
  return `/api/entities/merge-review?${q.toString()}`;
}

function decisionError(e) {
  if (!(e instanceof ApiError)) return 'Could not record the decision';
  if (e.status === 404) return 'The server has no such pending pair for this account (404)';
  if (e.status === 409) return 'Not applied (409): already decided, or the merge was refused';
  if (e.status === 403) return 'The server refused this account (403)';
  return 'Could not record the decision';
}

function entityLink(type, id, canonical) {
  const label = canonical || id;
  if (!type || !id) return <span>{label || '—'}</span>;
  return <Link className="text-accent hover:underline" to={`/entities/${encodeURIComponent(type)}/${encodeURIComponent(id)}`}>{label}</Link>;
}

export function ReviewRow({ r, onDecided, canDecide = false }) {
  const [busy, setBusy] = useState(null);
  const [err, setErr] = useState(null);
  const [confirm, setConfirm] = useState(false);
  const pending = r.status === 'pending';
  const decide = async (kind) => {
    setBusy(kind); setErr(null);
    try {
      const res = await api.post(`/api/entities/merge-review/${kind}`, { entity_a: r.entity_a, entity_b: r.entity_b });
      // The server names the status it recorded; fall back to the verb only
      // when an older server answers a bare {"ok":true}.
      const recorded = res?.status === 'approved' || res?.status === 'rejected'
        ? res.status : (kind === 'approve' ? 'approved' : 'rejected');
      onDecided(r, recorded);
      toast(`${r.canonical_a || r.entity_a} / ${r.canonical_b || r.entity_b}: ${recorded === 'approved' ? 'merged' : 'rejected'}`, { tone: 'success' });
    } catch (e) { setErr(e); } finally { setBusy(null); setConfirm(false); }
  };
  return (
    <li className="px-3 py-3 space-y-2" data-testid={`review-${r.entity_a}-${r.entity_b}`}>
      <div className="flex items-center gap-2 flex-wrap">
        <span className="text-sm text-osint-text">{entityLink(r.type, r.entity_a, r.canonical_a)}</span>
        <span className="text-osint-muted">↔</span>
        <span className="text-sm text-osint-text">{entityLink(r.type, r.entity_b, r.canonical_b)}</span>
        {r.type && <Pill tone="neutral">{r.type}</Pill>}
        <Pill tone="neutral" title="The judge's own confidence">judge conf {typeof r.confidence === 'number' ? r.confidence.toFixed(2) : '—'}</Pill>
        <Pill tone={STATUS_TONE[r.status] || 'neutral'}>{r.status || '—'}</Pill>
        <span className="ml-auto text-[10px] font-mono text-osint-muted">
          {r.model ? r.model : 'model not recorded'} · {fmtAbs(r.created_at)}
        </span>
      </div>
      <div className="text-[10px] font-mono text-osint-muted">{r.entity_a} · {r.entity_b}</div>
      {r.reason && <div className="text-[11px] text-osint-muted">judge: “{r.reason}”</div>}
      {r.corroboration && <div className="text-[11px] text-osint-muted">identifiers: {r.corroboration}</div>}
      {r.decided_at && <div className="text-[10px] font-mono text-osint-muted">decided {fmtAbs(r.decided_at)}{r.decided_by ? ` by ${r.decided_by}` : ''}</div>}
      {pending && !canDecide && (
        <div className="text-[10px] text-osint-muted" data-testid="review-readonly">Approving or rejecting a merge is a platform-operator action (read-only for you).</div>
      )}
      {pending && canDecide && (
        <div className="flex items-center gap-2 flex-wrap">
          <Button size="sm" variant="primary" busy={busy === 'approve'} disabled={busy !== null} onClick={() => setConfirm(true)}><LuCheck size={12} /> Approve merge</Button>
          <Button size="sm" busy={busy === 'reject'} disabled={busy !== null} onClick={() => decide('reject')}><LuX size={12} /> Reject</Button>
        </div>
      )}
      {err && <ErrorNotice error={err} title={decisionError(err)} />}
      <ConfirmDialog
        open={confirm && canDecide}
        onClose={() => setConfirm(false)}
        onConfirm={() => decide('approve')}
        busy={busy === 'approve'}
        title="Merge these two entities?"
        confirmLabel="Merge"
        message={`${r.canonical_a || r.entity_a} and ${r.canonical_b || r.entity_b} become one entity. This cannot be undone: the other row is deleted.`}
      />
    </li>
  );
}

export default function MergeReviewPage() {
  const [status, setStatus] = useState('pending');
  const auth = useAuthOptional();
  // AuthContext's isPlatformAdmin is the operator fact: true only when the
  // server answered an operator probe; null (unknown) stays read-only.
  const canDecide = auth?.isPlatformAdmin === true;
  const { data, error, loading, reload } = useApi(listUrl(status), { deps: [status] });
  const [rows, setRows] = useState([]);
  const [total, setTotal] = useState(null);
  // The server's own meta.has_more for the last page read (entity_review.c):
  // null when it did not say, and then the count decides.
  const [serverMore, setServerMore] = useState(null);
  const [moreBusy, setMoreBusy] = useState(false);
  const [moreErr, setMoreErr] = useState(null);
  const [prevData, setPrevData] = useState(null);
  if (prevData !== data) {
    setPrevData(data);
    setRows(Array.isArray(data?.data) ? data.data : []);
    setTotal(typeof data?.meta?.total === 'number' ? data.meta.total : null);
    setServerMore(typeof data?.meta?.has_more === 'boolean' ? data.meta.has_more : null);
  }

  // A decided pair leaves a status-filtered list; under "all" it is updated.
  const decided = (row, newStatus) => {
    const same = (x) => x.entity_a === row.entity_a && x.entity_b === row.entity_b;
    if (status === 'all') setRows((rs) => rs.map((x) => (same(x) ? { ...x, status: newStatus } : x)));
    else {
      setRows((rs) => rs.filter((x) => !same(x)));
      setTotal((t) => (typeof t === 'number' ? Math.max(0, t - 1) : t));
    }
  };
  // The list a "more" answer belongs to: a status change or a reload while it
  // is in flight makes its page another list's, and it is dropped.
  const latest = useRef({ data, status });
  useEffect(() => { latest.current = { data, status }; }, [data, status]);
  const more = async () => {
    if (moreBusy) return;
    const forData = data; const forStatus = status;
    const stale = () => latest.current.data !== forData || latest.current.status !== forStatus;
    setMoreBusy(true); setMoreErr(null);
    try {
      const r = await api.get(listUrl(forStatus, rows.length));
      if (stale()) return;
      setRows((rs) => [...rs, ...(Array.isArray(r?.data) ? r.data : [])]);
      if (typeof r?.meta?.total === 'number') setTotal(r.meta.total);
      setServerMore(typeof r?.meta?.has_more === 'boolean' ? r.meta.has_more : null);
    } catch (e) { if (!stale()) setMoreErr(e); } finally { setMoreBusy(false); }
  };

  // The server says whether rows remain past the page it served; a decision
  // made here since then moves rows locally, so the count is the fallback
  // and the server's word is taken when it gave one.
  const hasMore = serverMore != null
    ? serverMore || (typeof total === 'number' && rows.length < total)
    : typeof total === 'number' && rows.length < total;
  return (
    <Page title="Entity merge review" subtitle="Merges the resolver would not make on its own: the judge called the pair the same, but no shared identifier corroborates it.">
      <Section
        label={`Pairs${typeof total === 'number' ? ` · ${total}` : ''}`}
        right={<div className="flex items-center gap-2"><Segmented value={status} onChange={setStatus} options={STATUSES} /><Button size="sm" variant="ghost" onClick={() => reload()} aria-label="Reload"><LuRefreshCw size={12} /></Button></div>}
        padded={false}
      >
        {loading && !data && <LoadingState />}
        {error && <div className="p-2"><ErrorNotice error={error} title={error instanceof ApiError && error.status === 403 ? 'The server refused this account (403)' : 'Could not load the review queue'} onRetry={reload} /></div>}
        {!error && data && rows.length === 0 && <EmptyState title={`No ${status === 'all' ? '' : `${status} `}pairs.`} />}
        {rows.length > 0 && <ul className="divide-y divide-osint-border">{rows.map((r) => <ReviewRow key={`${r.entity_a}|${r.entity_b}`} r={r} onDecided={decided} canDecide={canDecide} />)}</ul>}
        {data && !error && <div className="px-3 pb-2"><PagedFooter shown={rows.length} total={total} hasMore={hasMore} busy={moreBusy} onMore={more} error={moreErr} noun="pairs" /></div>}
      </Section>
    </Page>
  );
}
