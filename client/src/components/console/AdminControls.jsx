import React, { useState } from 'react';
import { useApi } from '../../hooks/useApi.js';
import { usePagedList } from '../../hooks/usePagedList.js';
import { ServerSettings } from '../auth/OnboardingFlow.jsx';
import { ProbeActions } from './ApiKeysPage.jsx';
import {
  Section, Row, Pill, Button, Input, ErrorNotice, EmptyState, LoadingState, PagedFooter, Collapse, cx,
} from '../ui/kit.jsx';

/**
 * Controls that are the operator's, not the user's. They used to sit in
 * Settings, which every member of a workspace sees:
 *   - the sign-in provider (Supabase project) a self-hosted deployment points at;
 *   - the probe consent of keyed sources, which decides what the scheduler
 *     may spend a credential on.
 * Rendered on the Admin panel dashboard under the Scheduler / Follow log cards.
 */

/* A keyed source's probe consent, one source's status row at a time
 * (GET /api/status/:id) — the old section downloaded the whole status dump
 * to find the keyed rows. Opens on the sources the server reports as gated
 * (waiting on a credential); a search reaches any other source. */
function ProbeRow({ row }) {
  const [open, setOpen] = useState(false);
  const full = useApi(open ? `/api/status/${encodeURIComponent(row.id)}` : null);
  const [upd, setUpd] = useState(null);
  const r = upd || full.data;
  return (
    <div className="py-1.5 border-b border-osint-border last:border-0">
      <div className="flex items-center gap-2">
        <span className={cx('w-2 h-2 rounded-full flex-shrink-0', `status-${row.status || 'pending'}`)} />
        <span className="min-w-0 flex-1">
          <span className="block text-xs text-osint-text truncate">{row.name || row.id}</span>
          <span className="block text-[10px] text-osint-muted font-mono truncate">{row.id}{row.category ? ` · ${row.category}` : ''}</span>
        </span>
        {r ? <Pill tone={r.probeConsent ? 'success' : r.gated ? 'warning' : 'neutral'}>{r.probeConsent ? 'ALLOWED' : r.gated ? 'GATED' : 'MANUAL'}</Pill>
          : <Button size="sm" onClick={() => setOpen(true)} aria-label={`Open probe consent of ${row.id}`}>Open</Button>}
        {r && r.configured === false && <Pill tone="danger">NO KEY</Pill>}
      </div>
      {open && full.loading && !r && <div className="text-[10px] text-osint-muted ml-4">Loading…</div>}
      {full.error && <div className="text-[10px] text-neon-red font-mono ml-4">{full.error.message}</div>}
      {r && (r.requiresKey
        ? <ProbeActions row={r} onUpdate={(u) => setUpd({ ...r, ...u })} />
        : <div className="text-[10px] text-osint-muted ml-4">This source reports no credential requirement.</div>)}
    </div>
  );
}

export function ProbeConsentSection() {
  const [q, setQ] = useState('');
  const [qApplied, setQApplied] = useState('');
  const path = `/api/sources/search?${qApplied ? `q=${encodeURIComponent(qApplied)}` : 'health=gated'}`;
  const list = usePagedList(path, { pageSize: 40 });
  return (
    <Section label="Probe consent">
      <div className="text-[11px] text-osint-muted">Keyed sources are only auto-probed by the scheduler once you allow it here; a manual probe uses the configured key so the request actually reaches the upstream. Platform operators only. {qApplied ? `Showing a search for “${qApplied}”.` : 'Listing the sources currently waiting on a credential; search to reach any other source.'}</div>
      <form className="flex items-center gap-2 mt-2" onSubmit={(e) => { e.preventDefault(); setQApplied(q.trim()); }}>
        <Input aria-label="Search keyed sources" placeholder="Search sources (Enter)…" value={q} onChange={(e) => setQ(e.target.value)} />
        <Button type="submit" size="sm">Search</Button>
      </form>
      {list.loading && list.rows.length === 0 && <LoadingState label="Loading sources…" />}
      {list.error && <ErrorNotice error={list.error} title="Could not load sources" onRetry={list.reload} className="mt-2" />}
      {list.loaded && !list.error && (
        <div className="mt-2 max-h-[420px] overflow-auto -mx-1 px-1">
          {list.rows.length === 0 && <EmptyState title={qApplied ? 'No sources match.' : 'No source is waiting on a credential.'} />}
          {list.rows.map((r) => <ProbeRow key={r.id} row={r} />)}
          <PagedFooter className="pt-2" shown={list.rows.length} total={list.total} hasMore={list.hasMore} busy={list.loadingMore} onMore={list.loadMore} error={list.moreError} noun="sources" />
        </div>
      )}
    </Section>
  );
}


/* ------------------------------------------------------------- connection */

export function SignInProviderSection() {
  const [open, setOpen] = useState(false);
  return (
    <Section label="Sign-in provider">
      <Row label="Supabase project" hint="Only change for a self-hosted project; takes effect at the next sign-in." onClick={() => setOpen((v) => !v)}>
        <span className="text-accent">{open ? 'Hide' : 'Edit'} ›</span>
      </Row>
      <Collapse open={open}><div className="pt-3"><ServerSettings /></div></Collapse>
    </Section>
  );
}

/** The two cards, side by side on a wide screen. */
export default function AdminControls() {
  return (
    <div className="grid gap-4 md:grid-cols-2 items-start">
      <ProbeConsentSection />
      <SignInProviderSection />
    </div>
  );
}
