import React, { useMemo, useState } from 'react';
import { Link, useNavigate, useSearchParams } from 'react-router';
import { LuKey, LuKeyRound, LuLock } from 'react-icons/lu';
import { api, ApiError, isForbidden, errorMessage } from '../../api/client.js';
import { probeSource, setProbeConsent, mergeStatusRow, probeSummary } from '../../api/probe.js';
import { useApi } from '../../hooks/useApi.js';
import { usePagedList } from '../../hooks/usePagedList.js';
import { useAuth } from '../../auth/AuthContext.jsx';
import {
  Page, Section, Row, Card, Pill, Button, Input, Field, Select, Segmented, Sheet,
  ConfirmDialog, ErrorNotice, EmptyState, LoadingState, CopyButton, PagedFooter, cx, toast, RefreshButton, Tabs } from '../ui/kit.jsx';

/**
 * API keys — port of the iOS `ApiKeysView` / `ApiKeyDetailView` /
 * `KeyPolicySettingsView`.
 *
 * Two scopes:
 *   workspace  GET /api/tenant-keys            {items[{name,role,byok,set,source}],canManage,policy,policyMemberId}
 *              GET /api/tenant-keys/:name      {name,value|null}  (owner/admin only — reveal)
 *              PUT /api/tenant-keys/:name      {value}  ("" clears)  → {name,byok,set,source}
 *              GET/PUT /api/tenant-keys/policy {policy,memberId,members[]}
 *   platform   GET /api/keys                   [{name,role,set,hasOverlay}]   (platform operator + admin role)
 *              GET/PUT /api/keys/:name
 * "Used by" in the key sheet is the server's own answer: GET
 * /api/sources/search?key=<NAME> returns every source that needs the
 * credential (an hpengine key_env, the credential table, a recorded gated
 * notice), paged, with page.total stating how many exist. The per-key
 * "waiting" tag in the list still comes from the paged search of sources that
 * are gated right now (health=gated → health.credentials_required).
 * The whole /api/status registry dump is no longer downloaded for either.
 */

const ROLE_TONE = { required: 'accent', anyOf: 'warning', optional: 'neutral' };
const ROLE_RANK = { required: 0, anyOf: 1, optional: 2 };

function normalizeRow(raw, scope) {
  if (scope === 'platform') {
    return {
      name: raw.name, role: raw.role, set: Boolean(raw.set), byok: Boolean(raw.hasOverlay),
      source: raw.set ? (raw.hasOverlay ? 'tenant' : 'platform') : null,
    };
  }
  return { name: raw.name, role: raw.role, set: Boolean(raw.set), byok: Boolean(raw.byok), source: raw.source ?? null };
}

export default function ApiKeysPage({ embedded = false, initialScope = null } = {}) {
  const auth = useAuth();
  const [params, setParams] = useSearchParams();
  const scopeParam = embedded
    ? (initialScope === 'platform' ? 'platform' : 'workspace')
    : (params.get('scope') === 'platform' ? 'platform' : 'workspace');
  const [scope, setScopeState] = useState(scopeParam);
  const setScope = (s) => {
    setScopeState(s);
    if (!embedded) setParams(s === 'platform' ? { scope: 'platform' } : {}, { replace: true });
  };

  const listPath = scope === 'platform' ? '/api/keys' : '/api/tenant-keys';
  const { data, error, loading, reload, setData } = useApi(listPath, { deps: [scope] });
  // Sources the server reports as waiting on a credential, paged. This is NOT
  // every keyed source (a source whose key is already set is healthy and is not
  // listed by any cheap route), and the page says so where it is shown.
  const gated = usePagedList('/api/sources/search?health=gated', { pageSize: 200 });
  const statusRows = useMemo(() => gated.rows.map(gatedAsStatusRow), [gated.rows]);

  const [q, setQ] = useState('');
  const [statusFilter, setStatusFilter] = useState('all');
  const [roleFilter, setRoleFilter] = useState('');
  const [selected, setSelected] = useState(embedded ? null : (params.get('key') || null));
  const [showPolicy, setShowPolicy] = useState(false);

  const rows = useMemo(() => {
    if (!data) return [];
    const raw = scope === 'platform' ? (Array.isArray(data) ? data : []) : (data.items || []);
    return raw.map((r) => normalizeRow(r, scope));
  }, [data, scope]);
  const canManage = scope === 'platform' ? true : (data?.canManage ?? true);
  const policy = scope === 'platform' ? null : data?.policy;

  const roles = useMemo(() => [...new Set(rows.map((r) => r.role))].sort((a, b) => (ROLE_RANK[a] ?? 9) - (ROLE_RANK[b] ?? 9)), [rows]);
  const filtered = useMemo(() => {
    const qq = q.trim().toLowerCase();
    return rows.filter((r) => {
      if (statusFilter === 'set' && !r.set) return false;
      if (statusFilter === 'unset' && r.set) return false;
      if (statusFilter === 'mine' && !r.byok) return false;
      if (roleFilter && r.role !== roleFilter) return false;
      if (qq && !r.name.toLowerCase().includes(qq)) return false;
      return true;
    });
  }, [rows, q, statusFilter, roleFilter]);

  const counts = useMemo(() => ({
    all: rows.length, set: rows.filter((r) => r.set).length,
    unset: rows.filter((r) => !r.set).length, mine: rows.filter((r) => r.byok).length,
  }), [rows]);

  const onUpdated = (updated) => {
    setData((d) => {
      if (!d) return d;
      if (scope === 'platform') return (Array.isArray(d) ? d : []).map((r) => (r.name === updated.name ? { ...r, set: updated.set, hasOverlay: updated.byok } : r));
      return { ...d, items: (d.items || []).map((r) => (r.name === updated.name ? { ...r, ...updated } : r)) };
    });
  };

  const selectedRow = selected ? rows.find((r) => r.name === selected) : null;

  const reloadAll = () => { reload(); gated.reload(); };
  const content = (
    <>
      {scope === 'workspace' && data && (
        <Card className="flex flex-wrap items-center justify-between gap-2">
          <div className="text-xs text-osint-muted flex items-center gap-2">
            {canManage ? <LuKeyRound size={14} className="text-accent" /> : <LuLock size={14} />}
            {canManage
              ? <span>You can edit this workspace&apos;s keys. Policy: <span className="font-mono text-osint-text">{policy || '—'}</span></span>
              : <span>Read-only — your workspace owner restricts who can edit keys (policy <span className="font-mono">{policy}</span>).</span>}
          </div>
          {auth.role === 'owner' && <Button size="sm" onClick={() => setShowPolicy(true)}>Key-edit policy</Button>}
        </Card>
      )}

      <div className="flex flex-wrap items-center gap-2">
        <Input placeholder="Search keys…" value={q} onChange={(e) => setQ(e.target.value)} className="max-w-xs" mono />
        <Segmented
          value={statusFilter}
          onChange={setStatusFilter}
          options={[
            { value: 'all', label: 'All', count: counts.all },
            { value: 'set', label: 'Set', count: counts.set },
            { value: 'unset', label: 'Unset', count: counts.unset },
            { value: 'mine', label: scope === 'platform' ? 'Overlay' : 'Custom', count: counts.mine },
          ]}
        />
        <Select value={roleFilter} onChange={(e) => setRoleFilter(e.target.value)}>
          <option value="">Any role</option>
          {roles.map((r) => <option key={r} value={r}>{r}</option>)}
        </Select>
      </div>

      {loading && <LoadingState label="Loading keys…" />}
      {error && (
        <ErrorNotice error={error} title={isForbidden(error) ? 'The server refused this account' : 'Could not load keys'} onRetry={reload}>
          {isForbidden(error) && scope === 'platform' && 'Platform keys need the platform-operator allowlist AND an owner/admin role in the active workspace.'}
        </ErrorNotice>
      )}
      {gated.error && <ErrorNotice error={gated.error} title="Source list unavailable (the “used by” lists will be empty)" onRetry={gated.reload} />}

      {!loading && !error && (
        filtered.length === 0 ? (
          <EmptyState title={rows.length === 0 ? 'The server lists no keys.' : `No keys match${q ? ` “${q}”` : ' the current filters'}.`} />
        ) : (
          <Card padded={false}>
            <ul className="divide-y divide-osint-border">
              {filtered.map((r) => {
                const usedBy = statusRows.filter((s) => (s.envVars || []).some((v) => v.name === r.name)).length;
                return (
                  <li key={r.name}>
                    <button type="button" onClick={() => setSelected(r.name)} className="w-full flex items-center gap-3 px-3 py-2.5 text-left hover:bg-osint-panel">
                      <LuKey size={15} className={r.set ? 'text-neon-green' : 'text-osint-muted'} />
                      <span className="min-w-0 flex-1">
                        <span className="block font-mono text-sm text-osint-text truncate">{r.name}</span>
                        <span className="flex items-center gap-1 mt-0.5">
                          <Pill tone={ROLE_TONE[r.role] || 'neutral'}>{String(r.role).toUpperCase()}</Pill>
                          {scope === 'workspace' && r.byok && <Pill tone="accent">YOUR KEY</Pill>}
                          {scope === 'workspace' && !r.byok && r.source === 'platform' && <Pill>ADMIN</Pill>}
                          {scope === 'platform' && r.byok && <Pill tone="accent">OVERLAY</Pill>}
                          {usedBy > 0 && <span className="text-[10px] text-osint-muted font-mono ml-1">{usedBy} source{usedBy === 1 ? '' : 's'} waiting</span>}
                        </span>
                      </span>
                      <Pill tone={r.set ? 'success' : 'warning'}>{r.set ? 'SET' : 'UNSET'}</Pill>
                      <span className="text-osint-muted">›</span>
                    </button>
                  </li>
                );
              })}
            </ul>
          </Card>
        )
      )}

      <KeyDetailSheet
        row={selectedRow}
        scope={scope}
        canManage={canManage}
        statusRows={statusRows}
        gatedPaging={gated}
        onClose={() => setSelected(null)}
        onUpdated={onUpdated}
      />
      <KeyPolicySheet open={showPolicy} onClose={() => setShowPolicy(false)} onSaved={() => reload({ silent: true })} />
    </>
  );
  if (embedded) {
    return (
      <div className="h-full overflow-auto">
        <div className="p-4 md:p-5 space-y-4">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <div className="text-[11px] text-osint-muted">
              {scope === 'platform'
                ? 'The credentials collectors actually use (the server process environment, plus any overlay set here). Platform operators only.'
                : "Workspace keys are stored encrypted and used for this workspace's on-demand pivots."}
            </div>
            <RefreshButton onClick={reloadAll} label="Reload keys" />
          </div>
          {content}
        </div>
      </div>
    );
  }
  return (
    <Page
      title={scope === 'platform' ? 'Platform keys' : 'API keys'}
      subtitle={scope === 'platform'
        /* Stated as it is (2026-11-12): a workspace key is used for THIS
         * workspace's on-demand pivots (an entity lookup run from its searches),
         * resolved before the platform key, and scrubbed from what the run
         * stores (core/osint_dispatch.c, core/keysapi.c). Scheduled collection
         * into the shared corpus still uses the platform keys, and so do the
         * hand-written collectors that read their key outside the declarative
         * engine. Until 2026-11-12 nothing read workspace keys at all, which is
         * what this line used to say. */
        ? 'The credentials collectors actually use (the server process environment, plus any overlay set here). Platform operators only.'
        : "Workspace keys are stored encrypted and used for this workspace's on-demand pivots (entity lookups run from its searches), before the platform key. Scheduled collection still uses the platform keys (Platform keys / PUT /api/keys)."}
      actions={<RefreshButton onClick={reloadAll} label="Reload keys" />}
      tabs={auth.isPlatformAdmin ? (
        <Tabs label="Key scope" value={scope} onChange={setScope} options={[{ value: 'workspace', label: 'Workspace' }, { value: 'platform', label: 'Platform' }]} />
      ) : null}
    >
      {content}
    </Page>
  );
}

/* ------------------------------------------------------------------------ */

function KeyDetailSheet({ row, scope, canManage, statusRows, gatedPaging, onClose, onUpdated }) {
  const auth = useAuth();
  const navigate = useNavigate();
  const [working, setWorking] = useState(row);
  const [revealed, setRevealed] = useState(null);
  const [newValue, setNewValue] = useState('');
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState(null);
  const [saved, setSaved] = useState(false);
  const [confirmClear, setConfirmClear] = useState(false);
  const rowName = row?.name;
  // Every source that needs this key, whether or not it is waiting on it now.
  const needs = usePagedList(rowName ? `/api/sources/search?key=${encodeURIComponent(rowName)}&sort=id` : '',
    { pageSize: 25, enabled: Boolean(rowName), deps: [rowName] });

  // A different (or refreshed) row resets the working copy: derived while rendering.
  const [workingOf, setWorkingOf] = useState(row);
  if (workingOf !== row) { setWorkingOf(row); setWorking(row); setRevealed(null); setNewValue(''); setError(null); setSaved(false); }

  if (!row || !working) return null;
  const canReveal = auth?.isPlatformAdmin === true && (scope === 'platform' || Boolean(auth?.canManageWorkspace));
  const base = scope === 'platform' ? '/api/keys' : '/api/tenant-keys';
  const usedBy = statusRows.filter((s) => (s.envVars || []).some((v) => v.name === row.name));
  const roleFor = (s) => (s.envVars || []).find((v) => v.name === row.name)?.role;

  const sourceLabel = working.source === 'tenant'
    ? (scope === 'workspace' ? 'Your key' : 'Overlay')
    : working.source === 'platform' ? (scope === 'workspace' ? 'Set by admin' : 'Platform default') : 'Not set';
  const revealEmpty = scope === 'workspace'
    ? (working.source === 'platform' ? '(provided by admin — value hidden)' : '(no key set for this workspace)')
    : '(no value set)';

  const reveal = async () => {
    setBusy(true); setError(null);
    try {
      const v = await api.get(`${base}/${encodeURIComponent(row.name)}`);
      setRevealed(v?.value ?? '');
      setNewValue(v?.value ?? '');
    } catch (e) { setError(e); }
    finally { setBusy(false); }
  };

  const write = async (value) => {
    setBusy(true); setError(null); setSaved(false);
    try {
      const w = await api.put(`${base}/${encodeURIComponent(row.name)}`, { value });
      const updated = scope === 'platform'
        ? normalizeRow(w, 'platform')
        : { name: w.name, role: working.role, set: Boolean(w.set), byok: Boolean(w.byok), source: w.source ?? null };
      setWorking(updated);
      onUpdated(updated);
      setSaved(true);
      if (value) { setRevealed(value); toast('Key saved', { tone: 'success' }); }
      else { setRevealed(null); setNewValue(''); toast('Key cleared'); }
    } catch (e) { setError(e); }
    finally { setBusy(false); }
  };

  return (
    <Sheet open onClose={onClose} title={row.name} width="max-w-xl" footer={<Button onClick={onClose}>Done</Button>}>
      <div className="space-y-4">
        <Section label="Key">
          <Row label="Name"><span className="text-osint-text">{working.name}</span></Row>
          <Row label="Role">{working.role}</Row>
          <Row label="Status"><span className={working.set ? 'text-neon-green' : 'text-accent'}>{working.set ? 'Set' : 'Unset'}</span></Row>
          <Row label="Source"><span className={working.byok ? 'text-accent' : ''}>{sourceLabel}</span></Row>
          {scope === 'workspace' && <div className="text-[11px] text-osint-muted pt-2">Your key is stored encrypted for this workspace and used for this workspace&apos;s on-demand pivots, in place of the platform key; it is redacted from everything those runs store. Scheduled collection uses the platform keys, and a source whose collector is hand-written (not a declarative row) still reads the platform key.</div>}
        </Section>

        <Section label="Current value">
          {revealed === null ? (
            <div className="space-y-1.5">
              {/* GET /api/tenant-keys/:name returns the decrypted key and the
                * server requires a PLATFORM OPERATOR for it (httpd.c, the
                * tenant-keys block) on top of keysapi.c's owner/admin check.
                * The button was offered to everyone with "Owner or admin role
                * required", so a workspace owner clicked it and got 403
                * (2026-11-07). /api/keys (platform scope) is operator-only
                * already. */}
              {canReveal
                ? <Button variant="primary" busy={busy} onClick={reveal}>Reveal value</Button>
                : <div className="text-xs text-osint-muted italic">Hidden.</div>}
              <div className="text-[11px] text-osint-muted">
                {scope === 'workspace'
                  ? "Reveals this workspace's own stored key only (never the platform key). Requires a platform operator who is also an owner or admin of this workspace; every reveal is audited."
                  : 'Reveals the overlay value; the .env-baked value is never returned. Platform operators only.'}
              </div>
            </div>
          ) : revealed === '' ? (
            <div className="text-sm text-osint-muted italic">{revealEmpty}</div>
          ) : (
            <div className="flex items-start gap-2">
              <code className="flex-1 font-mono text-xs break-all bg-osint-bg border border-osint-border rounded-md p-2 text-osint-text">{revealed}</code>
              <CopyButton text={revealed} />
            </div>
          )}
        </Section>

        {canManage ? (
          <Section label="Modify">
            <form className="flex gap-2" onSubmit={(e) => { e.preventDefault(); if (newValue) write(newValue); }}>
              <Input type="password" mono placeholder="New value" value={newValue} onChange={(e) => setNewValue(e.target.value)} autoComplete="off" />
              <Button type="submit" variant="primary" busy={busy} disabled={!newValue}>Save</Button>
            </form>
            <div className="text-[11px] text-osint-muted pt-2">Empty values aren&apos;t accepted here — use Clear to drop back to the {scope === 'workspace' ? 'platform default' : '.env-baked value'}.</div>
            {working.byok && (
              <div className="pt-2">
                <Button variant="danger" size="sm" busy={busy} onClick={() => setConfirmClear(true)}>Clear</Button>
              </div>
            )}
          </Section>
        ) : (
          <Card className="text-xs text-osint-muted flex items-center gap-2"><LuLock size={13} /> Editing is restricted by your workspace owner.</Card>
        )}

        {error && <ErrorNotice error={error} title={error instanceof ApiError && error.status === 403 ? 'The server refused this account' : 'Request failed'} />}
        {saved && !error && <div className="text-xs text-neon-green">Saved.</div>}

        <Section label={`Used by · ${needs.total != null ? needs.total : needs.rows.length} source${needs.total === 1 ? '' : 's'}`}>
          <div className="text-[11px] text-osint-muted mb-1" data-testid="key-used-by">
            {needs.error ? 'The source list for this key could not be loaded.'
              : needs.loading && !needs.loaded ? 'Loading…'
              : `${needs.total != null ? needs.total : needs.rows.length} source${needs.total === 1 ? '' : 's'} need this key (declared by the source or recorded when it was refused), showing ${needs.rows.length}.`}
            {' '}<Link className="text-accent hover:underline" to={`/console/sources?key=${encodeURIComponent(row.name)}`} onClick={onClose}>Open in Sources</Link>
          </div>
          {needs.error && <ErrorNotice error={needs.error} title="Could not list the sources that use this key" onRetry={needs.reload} />}
          {needs.loaded && needs.rows.length === 0 && <div className="text-xs text-osint-muted">No registered source declares or reports a need for this key.</div>}
          <ul className="divide-y divide-osint-border -my-1">
            {needs.rows.map((s) => (
              <li key={s.id} className="py-1.5">
                <button type="button" onClick={() => { onClose(); navigate(`/console/sources?source=${encodeURIComponent(s.id)}`); }} className="w-full flex items-center gap-2 text-left hover:text-accent">
                  <span className={cx('w-2 h-2 rounded-full flex-shrink-0', `status-${s.status || 'pending'}`)} />
                  <span className="min-w-0 flex-1">
                    <span className="block text-xs text-osint-text truncate">{s.name || s.id}</span>
                    <span className="block text-[10px] text-osint-muted">{s.category}{s.health?.state && s.health.state !== 'ok' ? ` · ${s.health.state}` : ''}</span>
                  </span>
                </button>
              </li>
            ))}
          </ul>
          <PagedFooter className="mt-2" shown={needs.rows.length} total={needs.total} hasMore={needs.hasMore} busy={needs.loadingMore} onMore={needs.loadMore} error={needs.moreError} noun="sources" />
        </Section>

        <Section label={`Waiting on this key · ${usedBy.length}`}>
          <div className="text-[11px] text-osint-muted mb-1">Sources the server reports as waiting on a credential. Sources whose key is already set are not listed here (a set key says nothing about whether the upstream accepts it).</div>
          {usedBy.length === 0 ? (
            <div className="text-xs text-osint-muted">No loaded source is waiting on this key{gatedPaging?.hasMore ? ' — more sources are still unloaded, use Load more below' : ''}.</div>
          ) : (
            <ul className="divide-y divide-osint-border -my-1">
              {usedBy.map((s) => (
                <li key={s.id} className="py-1.5">
                  <div className="flex items-center gap-2">
                    <span className={cx('w-2 h-2 rounded-full flex-shrink-0', `status-${s.status || 'pending'}`)} />
                    <button type="button" onClick={() => { onClose(); navigate(`/console/sources?source=${encodeURIComponent(s.id)}`); }} className="min-w-0 flex-1 text-left hover:text-accent">
                      <span className="block text-xs text-osint-text truncate">{s.name || s.id}</span>
                      <span className="block text-[10px] text-osint-muted">{s.category}{s.gated ? ' · gated' : ''}{s.configured === false ? ' · not configured' : ''}</span>
                    </button>
                    {roleFor(s) && <Pill tone={ROLE_TONE[roleFor(s)] || 'neutral'}>{String(roleFor(s)).toUpperCase()}</Pill>}
                  </div>
                  <LazyProbeActions id={s.id} />
                </li>
              ))}
            </ul>
          )}
          {gatedPaging && <PagedFooter className="mt-2" shown={gatedPaging.rows.length} total={gatedPaging.total} hasMore={gatedPaging.hasMore} busy={gatedPaging.loadingMore} onMore={gatedPaging.loadMore} error={gatedPaging.moreError} noun="gated sources" />}
        </Section>
      </div>

      <ConfirmDialog
        open={confirmClear}
        onClose={() => setConfirmClear(false)}
        onConfirm={() => { setConfirmClear(false); write(''); }}
        title="Clear this key?"
        confirmLabel="Clear"
        message={scope === 'workspace' ? "Removes your workspace's stored key. Collectors are unaffected: they use the platform keys, not workspace keys." : 'Removes the overlay value. The server falls back to the .env-baked value if any.'}
      />
    </Sheet>
  );
}

/** Probe / consent controls for a keyed source (iOS `ProbeActionsView`).
 *  POST /api/status/:id/probe · POST /api/status/:id/consent {consent} — both
 *  operator-gated. The calls and the row merge live in api/probe.js, the one
 *  copy SourcesPanel uses too; re-exported here for existing importers. */
export { mergeStatusRow, probeSummary };

/** A search row (health.credentials_required) in the shape the key sheet reads. */
export function gatedAsStatusRow(r) {
  const need = r.health?.credentials_required || [];
  return {
    id: r.id, name: r.name || r.id, category: r.category, status: r.status || 'pending', gated: true,
    requiresKey: true, configured: false, missingVars: need,
    envVars: need.map((name) => ({ name, role: 'required', set: false })),
  };
}

/** Probe controls load ONE source's status row on demand (GET /api/status/:id),
 *  and only an operator is offered them (the server refuses anyone else). */
export function LazyProbeActions({ id }) {
  const auth = useAuth();
  const [open, setOpen] = useState(false);
  const full = useApi(open ? `/api/status/${encodeURIComponent(id)}` : null);
  const [upd, setUpd] = useState(null);
  if (!auth.isPlatformAdmin) return <div className="mt-1 ml-4 text-[10px] text-osint-muted">Probe controls are an operator action (read-only for you).</div>;
  const row = upd || full.data;
  if (!open) return <div className="mt-1 ml-4"><Button size="sm" onClick={() => setOpen(true)}>Probe controls…</Button></div>;
  if (full.error) return <div className="mt-1 ml-4 text-[10px] text-neon-red font-mono">{full.error.message}</div>;
  if (!row) return <div className="mt-1 ml-4 text-[10px] text-osint-muted">Loading…</div>;
  if (!row.requiresKey) return <div className="mt-1 ml-4 text-[10px] text-osint-muted">This source reports no credential requirement.</div>;
  return <ProbeActions row={row} onUpdate={(u) => setUpd({ ...row, ...u })} />;
}

export function ProbeActions({ row, onUpdate }) {
  const [busy, setBusy] = useState(null);
  const [error, setError] = useState(null);
  const run = async (kind) => {
    setBusy(kind); setError(null);
    try {
      const r = kind === 'probe' ? await probeSource(row.id) : await setProbeConsent(row.id, !row.probeConsent);
      if (r && r.id) onUpdate?.(r);
      if (kind === 'probe') toast(probeSummary(r), { tone: r?.reachable === false ? 'danger' : 'accent', ttl: 5000 });
      else toast(r?.probeConsent ? 'Auto-probe allowed' : 'Auto-probe disabled');
    } catch (e) { setError(e); }
    finally { setBusy(null); }
  };
  return (
    <div className="mt-1 ml-4 flex flex-wrap items-center gap-1.5">
      <Button size="sm" busy={busy === 'probe'} onClick={() => run('probe')}>Probe now</Button>
      <Button size="sm" busy={busy === 'consent'} onClick={() => run('consent')}>{row.probeConsent ? 'Disallow auto-probe' : 'Allow auto-probe'}</Button>
      {row.missingVars?.length > 0 && <span className="text-[10px] text-accent font-mono">missing: {row.missingVars.join(', ')}</span>}
      {error && <span className="text-[10px] text-neon-red font-mono">{errorMessage(error)}</span>}
    </div>
  );
}

/* ------------------------------------------------------------------------ */

const POLICY_CHOICES = [
  { value: 'owner_only', label: 'Owner only', help: 'Only you (owner) and workspace admins can edit keys.' },
  { value: 'selected_member', label: 'A chosen member', help: 'One delegate you pick, plus owner/admins, can edit keys.' },
  { value: 'all_members', label: 'All members', help: 'Anyone in the workspace can edit this workspace’s keys.' },
];

export function KeyPolicySheet({ open, onClose, onSaved }) {
  const { data, error, loading, reload } = useApi(open ? '/api/tenant-keys/policy' : null, { deps: [open] });
  const [policy, setPolicy] = useState(null);
  const [memberId, setMemberId] = useState(null);
  const [busy, setBusy] = useState(false);
  const [saveError, setSaveError] = useState(null);
  // Fetched policy seeds the editable copy (derived while rendering, so a reload re-seeds it).
  const [seededFrom, setSeededFrom] = useState(null);
  if (data && seededFrom !== data) { setSeededFrom(data); setPolicy(data.policy); setMemberId(data.memberId ?? null); }
  const members = data?.members || [];
  const cur = policy ?? data?.policy ?? 'owner_only';

  const save = async () => {
    setBusy(true); setSaveError(null);
    try {
      const body = { policy: cur };
      if (cur === 'selected_member' && memberId) body.memberId = memberId;
      const r = await api.put('/api/tenant-keys/policy', body);
      setPolicy(r.policy); setMemberId(r.memberId ?? null);
      toast('Policy saved', { tone: 'success' });
      onSaved?.();
    } catch (e) { setSaveError(e); }
    finally { setBusy(false); }
  };

  return (
    <Sheet open={open} onClose={onClose} title="Key-edit policy" width="max-w-md"
      footer={(
        <>
          <Button onClick={onClose}>Close</Button>
          <Button variant="primary" busy={busy} disabled={!data || (cur === 'selected_member' && !memberId)} onClick={save}>Save policy</Button>
        </>
      )}
    >
      {loading && <LoadingState />}
      {error && <ErrorNotice error={error} title="Could not load the policy" onRetry={reload} />}
      {data && (
        <div className="space-y-3">
          <div className="space-y-1">
            {POLICY_CHOICES.map((c) => (
              <label key={c.value} className={cx('flex items-start gap-2 rounded-md border px-3 py-2 cursor-pointer', cur === c.value ? 'border-accent/50 bg-accent/5' : 'border-osint-border')}>
                <input type="radio" name="policy" className="mt-0.5 accent-[rgb(var(--accent))]" checked={cur === c.value} onChange={() => setPolicy(c.value)} />
                <span>
                  <span className="block text-sm text-osint-text">{c.label}</span>
                  <span className="block text-[11px] text-osint-muted">{c.help}</span>
                </span>
              </label>
            ))}
          </div>
          {cur === 'selected_member' && (
            <Field label="Delegate">
              {members.length === 0 ? (
                <div className="text-xs text-osint-muted">No other members in this workspace yet.</div>
              ) : (
                <Select className="w-full" value={memberId || ''} onChange={(e) => setMemberId(e.target.value || null)}>
                  <option value="">None</option>
                  {members.map((m) => <option key={m.id} value={m.id}>{m.email} · {m.role}</option>)}
                </Select>
              )}
            </Field>
          )}
          {saveError && <ErrorNotice error={saveError} title="Save failed" />}
          <div className="text-[11px] text-osint-muted">Owner and admins can always edit keys regardless of this setting.</div>
        </div>
      )}
    </Sheet>
  );
}

/** Small link used by other pages. */
export function KeyPolicyLink() {
  return <Link to="/console/api-keys" className="text-accent hover:underline text-xs">Open API keys</Link>;
}
