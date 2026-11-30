import React, { useCallback, useState } from 'react';
import useLoadOnChange from '../../hooks/useLoadOnChange.js';
import { Link } from 'react-router-dom';
import { LuRefreshCw, LuShieldPlus, LuTrash2, LuShieldCheck, LuShieldAlert, LuLock } from 'react-icons/lu';
import { api, errorMessage, ApiError } from '../../api/client.js';
import { useApi } from '../../hooks/useApi.js';
import { usePaged } from '../../hooks/useCases.js';
import { relativeTime, fmtAbs } from '../../utils/time.js';
import { useAuth } from '../../auth/AuthContext.jsx';
import { canWriteWorkspace, isWorkspaceAdmin, readOnlyNote } from '../../auth/roles.js';
import { useMemberNames, authorLabel } from '../../hooks/useMembers.js';
import {
  Page, Section, Card, Pill, Button, Input, Field, Select, Sheet, ConfirmDialog, ErrorNotice, EmptyState,
  LoadingState, BoundNote, CopyButton, KV, toast, 
} from '../ui/kit.jsx';

/**
 * Breach exposure monitors — port of iOS `BreachMonitorsView`.
 *   GET  /api/breach-monitors?limit&cursor → {data:[{id,kind,label,rule_id,value_domain,created_by,created_at,last_checked_at,hash_prefix,delivers}], page}
 *   POST /api/breach-monitors {kind: email|domain|username|phone, value, label?}
 *        403 {error:"domain_not_verified", remedy} · 409 {error:"already_monitored", id}
 *   GET  /api/breach-monitors/:id/hits?limit&cursor → {data:[{uid,type,breach_id,has_secret,count,first_seen,breach:{…}}], page:{next_cursor,limit}, meta:{count}}
 *        meta.count is the size of THIS page, not a total — the server reports none.
 *   DELETE /api/breach-monitors/:id
 *   GET/POST /api/breach-monitors/domains {domain} → TXT token · POST /domains/verify {domain}
 * Only a hash of the identifier is stored; the server never returns the value.
 *
 * Monitors belong to the workspace: every member sees all of them, each naming
 * who added it. breach_monitor.c gates on the ROLE, not the author: delete,
 * rescan and the domain proofs need analyst or above (any monitor); adding one
 * needs owner/admin, or an analyst whose identifier sits under a domain this
 * workspace has verified (the server's 403 says which).
 */
const KINDS = [
  { value: 'email', label: 'Email address' },
  { value: 'domain', label: 'Domain' },
  { value: 'username', label: 'Username' },
  { value: 'phone', label: 'Phone number' },
];

export default function BreachMonitorsPage() {
  const auth = useAuth();
  const names = useMemberNames();
  const myId = auth.me?.user?.id;
  const canWrite = canWriteWorkspace(auth.role);
  const roNote = readOnlyNote(auth.role, 'monitor');
  // The one keyset hook (usePaged, 2026-11-07). The hand-rolled loader it
  // replaces had no request-sequence guard, so a slow first page could land
  // after a reload and overwrite it, and a failed "load more" replaced the
  // list's own error.
  const list = usePaged('/api/breach-monitors', { limit: 100 });
  const { rows, setRows, error, moreError, loading, loadingMore, hasMore, total, reload, loadMore } = list;
  const [adding, setAdding] = useState(false);
  const [confirmDel, setConfirmDel] = useState(null);
  const [open, setOpen] = useState(null);
  const [busy, setBusy] = useState(null);


  const del = async () => {
    const m = confirmDel; setConfirmDel(null); setBusy(m.id);
    try {
      await api.del(`/api/breach-monitors/${encodeURIComponent(m.id)}`);
      toast('Monitor deleted', { tone: 'accent' });
      setRows((xs) => xs.filter((x) => x.id !== m.id));
      if (open?.id === m.id) setOpen(null);
    } catch (e) { toast(errorMessage(e), { tone: 'danger', ttl: 6000 }); }
    finally { setBusy(null); }
  };

  return (
    <Page
      title="Breach monitors"
      subtitle="Watch an address, domain, username or phone number against the breach corpus. Only a hash is stored."
      actions={(
        <>
          <Button onClick={() => reload()} title="Reload"><LuRefreshCw size={13} /></Button>
          {canWrite && <Button variant="primary" onClick={() => setAdding(true)}><LuShieldPlus size={13} /> Add monitor</Button>}
        </>
      )}
    >
      {roNote && <div className="text-[11px] text-osint-muted">{roNote}</div>}
      {error && <ErrorNotice error={error} title="Could not load monitors" onRetry={() => reload()} />}
      {loading && rows.length === 0 && !error && <LoadingState label="Loading monitors…" />}
      {!loading && !error && rows.length === 0 && (
        <EmptyState title="No monitors yet" action={canWrite ? <Button variant="primary" onClick={() => setAdding(true)}>Watch an identifier</Button> : null}>
          Add an email, domain, username or phone. New breach records that contain it raise an inbox event; the identifier itself is stored as a hash.
        </EmptyState>
      )}

      {rows.length > 0 && (
        <div className="space-y-1.5">
          {rows.map((m) => (
            <Card key={m.id} padded={false}>
              <button type="button" onClick={() => setOpen(open?.id === m.id ? null : m)} className="w-full text-left p-3 flex items-start gap-3 flex-wrap hover:bg-white/[0.02]">
                <div className="min-w-0 flex-1">
                  <div className="flex items-center gap-2 flex-wrap">
                    <Pill tone="cyan">{m.kind}</Pill>
                    <span className="text-sm font-medium text-osint-text truncate">{m.label || (m.value_domain ? `@${m.value_domain}` : `hash ${m.hash_prefix || '…'}`)}</span>
                    {m.delivers ? <Pill tone="success" title={m.rule_id}>delivers</Pill> : <Pill tone="neutral" title="No channel set — matches land in the inbox only">inbox only</Pill>}
                  </div>
                  <div className="text-[11px] text-osint-muted font-mono mt-0.5 flex items-center gap-1">
                    <LuLock size={10} /> only a hash is stored{m.hash_prefix ? ` · ${m.hash_prefix}` : ''}{m.value_domain ? ` · ${m.value_domain}` : ''}
                  </div>
                  <div className="text-[11px] text-osint-muted mt-0.5" title={fmtAbs(m.last_checked_at)}>
                    WATCHING since {relativeTime(m.created_at)} · added by <span title={m.created_by || undefined}>{authorLabel(m, names, { userId: myId })}</span> · last checked {m.last_checked_at ? relativeTime(m.last_checked_at) : 'never'}
                  </div>
                </div>
                <div className="flex items-center gap-1" onClick={(e) => e.stopPropagation()}>
                  <CopyButton text={m.id} label="Copy id" />
                  {canWrite && <Button size="sm" variant="ghost" busy={busy === m.id} onClick={() => setConfirmDel(m)} title="Delete"><LuTrash2 size={12} /></Button>}
                </div>
              </button>
              {open?.id === m.id && <MonitorHits monitor={m} />}
            </Card>
          ))}
          <div className="flex items-center justify-between">
            <BoundNote shown={rows.length} total={total ?? (hasMore ? null : rows.length)} more={hasMore} noun="monitors" />
            {hasMore && <Button size="sm" busy={loadingMore} onClick={loadMore}>Load more</Button>}
            {moreError && <span className="text-[11px] text-neon-red font-mono">next page failed — {errorMessage(moreError)}</span>}
          </div>
        </div>
      )}

      <DomainsSection canWrite={canWrite} />

      <AddMonitorSheet open={adding} adminRole={isWorkspaceAdmin(auth.role)} onClose={() => setAdding(false)} onCreated={(row) => { setAdding(false); setRows((xs) => [row, ...xs]); }} />

      <ConfirmDialog
        open={confirmDel != null}
        onClose={() => setConfirmDel(null)}
        onConfirm={del}
        title="Delete this monitor?"
        confirmLabel="Delete"
        message="Stops watching this identifier. Inbox events already raised are kept."
      />
    </Page>
  );
}

function MonitorHits({ monitor }) {
  // Keyset-paged: meta.count is the size of one page, so it used to be shown
  // as "N matches" for a monitor that may have many more.
  const { rows: hits, hasMore, error, moreError, loading, loadingMore, reload, loadMore } = usePaged(`/api/breach-monitors/${encodeURIComponent(monitor.id)}/hits`, { limit: 100 });
  const loaded = !loading || hits.length > 0;
  return (
    <div className="border-t border-osint-border p-3 space-y-2 bg-osint-bg/40">
      <div className="flex items-center justify-between">
        <div className="font-mono text-[10px] uppercase tracking-[0.12em] text-osint-muted">
          {!loaded || error ? 'Matches' : hasMore ? `${hits.length} matches loaded · more on the server` : `${hits.length} match${hits.length === 1 ? '' : 'es'}`}
        </div>
        <Button size="sm" onClick={() => reload()} busy={loading} title="Reload matches"><LuRefreshCw size={11} /> Check again</Button>
      </div>
      {error && <ErrorNotice error={error} title="Could not load matches" onRetry={reload} />}
      {loading && hits.length === 0 && <LoadingState label="Loading matches…" />}
      {!loading && !error && hits.length === 0 && <div className="text-xs text-osint-muted">No matches. The identifier has not been seen in the breach corpus this workspace has loaded.</div>}
      {hits.length > 0 && (
        <ul className="divide-y divide-osint-border">
          {hits.map((h) => {
            const b = h.breach || {};
            return (
              <li key={h.uid} className="py-2 text-xs space-y-1">
                <div className="flex items-center gap-2 flex-wrap">
                  <Link to={`/intel/items/${encodeURIComponent(h.uid)}`} className="text-osint-text font-medium hover:text-accent">{b.title || b.name || h.breach_id || h.uid}</Link>
                  {b.domain && <span className="font-mono text-osint-muted">{b.domain}</span>}
                  {b.breach_date && <span className="font-mono text-osint-muted">{b.breach_date}</span>}
                  {b.pwn_count != null && <span className="text-osint-muted">· {Number(b.pwn_count).toLocaleString()} accounts</span>}
                  {h.count != null && h.count > 1 && <Pill>{h.count} records</Pill>}
                  {b.verified && <Pill tone="success">verified</Pill>}
                  {b.sensitive && <Pill tone="warning">sensitive</Pill>}
                  {h.has_secret && <Pill tone="danger" title="A secret is stored for this record and stays redacted."><LuLock size={9} /> secret redacted</Pill>}
                </div>
                {Array.isArray(b.data_classes) && b.data_classes.length > 0 && (
                  <div className="flex flex-wrap gap-1">{b.data_classes.map((c) => <Pill key={c} tone="neutral" mono={false}>{c}</Pill>)}</div>
                )}
                {h.first_seen && <div className="text-[11px] text-osint-muted font-mono">first seen {relativeTime(h.first_seen)}</div>}
              </li>
            );
          })}
        </ul>
      )}
      {hasMore && (
        <div className="flex items-center justify-between">
          <BoundNote shown={hits.length} more noun="matches" />
          {moreError && <span className="text-[11px] text-neon-red font-mono">next page failed — {errorMessage(moreError)}</span>}
          <Button size="sm" busy={loadingMore} onClick={loadMore}>Load more</Button>
        </div>
      )}
    </div>
  );
}

/** Domain ownership proofs — prerequisite for monitoring identifiers under a domain. */
function DomainsSection({ canWrite }) {
  const { data, error, loading, reload } = useApi('/api/breach-monitors/domains');
  const domains = Array.isArray(data?.data) ? data.data : [];
  const [domain, setDomain] = useState('');
  const [busy, setBusy] = useState(null);
  const [issued, setIssued] = useState(null);
  const [actErr, setActErr] = useState(null);

  const claim = async () => {
    setBusy('claim'); setActErr(null); setIssued(null);
    try {
      const r = await api.post('/api/breach-monitors/domains', { domain: domain.trim() });
      setIssued(r);
      setDomain('');
      await reload({ silent: true });
    } catch (e) { setActErr(e); }
    finally { setBusy(null); }
  };
  const verify = async (d) => {
    setBusy(d); setActErr(null);
    try {
      await api.post('/api/breach-monitors/domains/verify', { domain: d });
      toast(`${d} verified`, { tone: 'accent' });
      await reload({ silent: true });
    } catch (e) {
      const body = e instanceof ApiError ? e.body : null;
      setActErr(body?.detail ? new Error(`${d}: ${body.detail}`) : e);
      await reload({ silent: true });
    } finally { setBusy(null); }
  };

  return (
    <Section label="Verified domains" right={<Button size="sm" variant="ghost" onClick={() => reload()}><LuRefreshCw size={11} /></Button>}>
      <div className="space-y-2 text-xs">
        <div className="text-osint-muted">An analyst may monitor an email or a domain once this workspace has proved control of the domain: publish the TXT record the server issues, then verify. Owners and admins may monitor without it; every creation is audited.</div>
        {error && <ErrorNotice error={error} title="Could not load domains" onRetry={reload} />}
        {loading && !data && <LoadingState label="Loading domains…" />}
        {domains.length > 0 && (
          <ul className="divide-y divide-osint-border rounded-md border border-osint-border">
            {domains.map((d) => (
              <li key={d.domain} className="px-2 py-1.5 flex items-center gap-2 flex-wrap">
                {d.verified ? <LuShieldCheck size={13} className="text-neon-green" /> : <LuShieldAlert size={13} className="text-accent" />}
                <span className="font-mono text-osint-text">{d.domain}</span>
                {d.verified ? <Pill tone="success">verified {relativeTime(d.verified_at)}</Pill> : <Pill tone="warning">pending</Pill>}
                {d.last_error && !d.verified && <span className="text-neon-red truncate max-w-[40%]" title={d.last_error}>{d.last_error}</span>}
                <span className="flex-1" />
                {!d.verified && d.txt_record && <CopyButton text={d.txt_record} label="Copy TXT" />}
                {!d.verified && canWrite && <Button size="sm" busy={busy === d.domain} onClick={() => verify(d.domain)}>Verify now</Button>}
              </li>
            ))}
          </ul>
        )}
        {canWrite && (
          <div className="flex gap-2">
            <Input mono value={domain} onChange={(e) => setDomain(e.target.value)} placeholder="example.co.jp" onKeyDown={(e) => { if (e.key === 'Enter') claim(); }} />
            <Button busy={busy === 'claim'} disabled={!domain.trim()} onClick={claim}>Claim domain</Button>
          </div>
        )}
        {issued && (
          <div className="rounded-md border border-accent/40 bg-accent/10 p-2 space-y-1">
            <div className="text-accent font-medium">Publish this TXT record for {issued.domain}, then verify.</div>
            <div className="font-mono break-all text-osint-text">{issued.txt_record}</div>
            {issued.instructions && <div className="text-osint-muted">{issued.instructions}</div>}
            <CopyButton text={issued.txt_record} label="Copy TXT record" />
          </div>
        )}
        {actErr && <ErrorNotice error={actErr} title="Domain action failed" />}
      </div>
    </Section>
  );
}

function AddMonitorSheet({ open, adminRole, onClose, onCreated }) {
  const [kind, setKind] = useState('email');
  const [value, setValue] = useState('');
  const [label, setLabel] = useState('');
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState(null);
  const [remedy, setRemedy] = useState(null);
  const [wasOpen, setWasOpen] = useState(open);
  if (wasOpen !== open) { setWasOpen(open); if (open) { setError(null); setRemedy(null); } }

  const save = async () => {
    setError(null); setRemedy(null);
    if (!value.trim()) { setError(new Error('Enter the identifier to watch.')); return; }
    setSaving(true);
    try {
      const body = { kind, value: value.trim() };
      if (label.trim()) body.label = label.trim().slice(0, 200);
      const r = await api.post('/api/breach-monitors', body);
      toast('Monitor added', { tone: 'accent' });
      setValue(''); setLabel('');
      onCreated(r?.data ?? r);
    } catch (e) {
      const b = e instanceof ApiError ? e.body : null;
      if (b?.error === 'domain_not_verified') setRemedy(b.remedy || `Verify ownership of ${b.domain || 'the domain'} first (see Verified domains below).`);
      else if (b?.error === 'already_monitored') setRemedy(`This identifier is already monitored (id ${b.id}).`);
      setError(e);
    } finally { setSaving(false); }
  };

  return (
    <Sheet open={open} onClose={onClose} title="Add monitor" width="max-w-md"
      footer={<><Button onClick={onClose}>Cancel</Button><Button variant="primary" busy={saving} onClick={save}>Watch</Button></>}
    >
      <div className="space-y-3">
        <Field label="Kind">
          <Select className="w-full" value={kind} onChange={(e) => setKind(e.target.value)}>{KINDS.map((k) => <option key={k.value} value={k.value}>{k.label}</option>)}</Select>
        </Field>
        <Field label="Identifier" hint="Hashed before storage; the server never returns it.">
          <Input mono value={value} onChange={(e) => setValue(e.target.value)} placeholder={kind === 'email' ? 'ceo@example.co.jp' : kind === 'domain' ? 'example.co.jp' : kind === 'phone' ? '+81 90 …' : 'handle'} />
        </Field>
        <Field label="Label (optional)"><Input value={label} onChange={(e) => setLabel(e.target.value)} placeholder="e.g. CEO personal address" maxLength={200} /></Field>
        {!adminRole && <div className="text-[11px] text-osint-muted">As an analyst you can watch an email address or domain under a domain this workspace has verified. A username, a phone number or an unverified domain needs a workspace owner or admin.</div>}
        {remedy && <div className="rounded-md border border-accent/40 bg-accent/10 px-3 py-2 text-xs text-accent">{remedy}</div>}
        {error && <ErrorNotice error={error} title="Could not add monitor" />}
        <KV pairs={[['stored', 'SHA-1 hash + 10-char prefix'], ['matches', 'raise an inbox event; add a channel via the rule to deliver']]} />
      </div>
    </Sheet>
  );
}
