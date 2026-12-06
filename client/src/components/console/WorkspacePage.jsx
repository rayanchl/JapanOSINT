import React, { useState } from 'react';
import { LuUsers, LuX, LuRefreshCw } from 'react-icons/lu';
import { api } from '../../api/client.js';
import { useApi } from '../../hooks/useApi.js';
import { useAuth } from '../../auth/AuthContext.jsx';
import { KeyPolicySheet } from './ApiKeysPage.jsx';
import ReportTemplateTab from './ReportTemplateTab.jsx';
import {
  Page, Section, Row, Card, Pill, Button, Input, Field, Select, Segmented,
  ConfirmDialog, ErrorNotice, EmptyState, LoadingState, Spinner, cx, toast,
} from '../ui/kit.jsx';

/**
 * Workspace — port of the iOS `WorkspaceSettingsTab` + `WorkspaceMembersView`.
 *
 *   GET    /api/members                      {members[{user_id,email,role}], invites[{id,email,role,created_at}]}
 *   POST   /api/members/invite   {email,role} → {ok,status:"invited"|"added"|"already_member",…}
 *   PATCH  /api/members/:userId/role {role}
 *   DELETE /api/members/:userId
 *   DELETE /api/members/invite/:id
 * There is no query builder here any more: full-text queries are Intel ›
 * Search, LLM investigations are Search, and both offer "Save as alert"
 * (utils/saveAsAlert.js), which was this page's only unique action.
 */
const ROLES = ['owner', 'admin', 'analyst', 'viewer'];
const ROLE_TONE = { owner: 'accent', admin: 'cyan', analyst: 'neutral', viewer: 'neutral' };

export default function WorkspacePage() {
  const auth = useAuth();
  const canManage = auth.canManageWorkspace;
  const [picked, setPicked] = useState(null);
  const [showPolicy, setShowPolicy] = useState(false);
  const isOwner = auth.role === 'owner';
  // Members is an owner/admin surface; Switch is for every member.
  // The whole page used to sit behind an owner/admin gate, which left
  // analysts and viewers with no way to change workspace at all. The report
  // template is readable by every member and editable by owner/admin — the
  // server enforces that (GET/PUT /api/reports/template) and says which.
  const tabs = canManage
    ? [{ value: 'members', label: 'Members' }, { value: 'reports', label: 'Report template' }, { value: 'switch', label: 'Switch' }]
    : [{ value: 'switch', label: 'Switch' }, { value: 'reports', label: 'Report template' }];
  const tab = tabs.some((t) => t.value === picked) ? picked : tabs[0].value;

  return (
    <Page
      title="Workspace"
      subtitle={canManage
        ? 'Invite users by email and manage their roles, edit the report template, or switch workspace.'
        : 'Switch the active workspace.'}
      actions={tabs.length > 1 ? <Segmented value={tab} onChange={setPicked} options={tabs} /> : null}
      wide
    >
      {!canManage && (
        <div className="text-[11px] text-osint-muted">Members need the owner or admin role; your role in this workspace is {auth.role || 'unknown'}.</div>
      )}
      {tab === 'members' && <MembersView />}
      {tab === 'switch' && <SwitchView />}
      {tab === 'reports' && <ReportTemplateTab />}

      {isOwner && (
        <Section label="Credentials">
          <Row label="Key-edit policy" hint="Choose who, besides owner and admins, may edit this workspace's API keys." onClick={() => setShowPolicy(true)}>
            <span className="text-accent">Edit ›</span>
          </Row>
        </Section>
      )}
      <KeyPolicySheet open={showPolicy} onClose={() => setShowPolicy(false)} />
    </Page>
  );
}

/* ---------------------------------------------------------------- members */

function MembersView() {
  const auth = useAuth();
  const { data, error, loading, reload } = useApi('/api/members');
  const [email, setEmail] = useState('');
  const [role, setRole] = useState('analyst');
  const [working, setWorking] = useState(false);
  const [busyId, setBusyId] = useState(null);
  const [actError, setActError] = useState(null);
  const [lastStatus, setLastStatus] = useState(null);
  const [removeTarget, setRemoveTarget] = useState(null);
  const members = data?.members || [];
  const invites = data?.invites || [];
  const myId = auth.me?.user?.id;

  const blurb = (s) => ({ added: 'Added to workspace.', already_member: 'Already a member.', invited: 'Invite sent — applied on first sign-in.' }[s] || 'Done.');

  const invite = async (e) => {
    e.preventDefault();
    const em = email.trim();
    if (!em.includes('@')) { setActError(new Error('Enter a valid email')); return; }
    setWorking(true); setActError(null); setLastStatus(null);
    try {
      const r = await api.post('/api/members/invite', { email: em, role });
      setLastStatus(r?.status || 'ok');
      setEmail('');
      await reload({ silent: true });
    } catch (err) { setActError(err); }
    finally { setWorking(false); }
  };

  const setMemberRole = async (m, newRole) => {
    if (newRole === m.role) return;
    setBusyId(m.user_id); setActError(null);
    try {
      await api.patch(`/api/members/${encodeURIComponent(m.user_id)}/role`, { role: newRole });
      toast(`${m.email} → ${newRole}`);
      await reload({ silent: true });
      if (m.user_id === myId) auth.refreshMe();
    } catch (err) { setActError(err); }
    finally { setBusyId(null); }
  };

  const remove = async (m) => {
    setBusyId(m.user_id); setActError(null);
    try {
      await api.del(`/api/members/${encodeURIComponent(m.user_id)}`);
      toast(`Removed ${m.email}`);
      await reload({ silent: true });
    } catch (err) { setActError(err); }
    finally { setBusyId(null); setRemoveTarget(null); }
  };

  const revoke = async (inv) => {
    setBusyId(inv.id); setActError(null);
    try {
      await api.del(`/api/members/invite/${encodeURIComponent(inv.id)}`);
      await reload({ silent: true });
    } catch (err) { setActError(err); }
    finally { setBusyId(null); }
  };

  return (
    <div className="space-y-4">
      <Section label="Invite by email">
        <form onSubmit={invite} className="flex flex-wrap gap-2 items-end">
          <Field label="Email" className="flex-1 min-w-[200px]">
            <Input type="email" mono placeholder="name@example.com" value={email} onChange={(e) => setEmail(e.target.value)} autoComplete="off" />
          </Field>
          <Field label="Role">
            <Select value={role} onChange={(e) => setRole(e.target.value)}>
              {ROLES.map((r) => <option key={r} value={r} disabled={r === 'owner' && auth.role !== 'owner'}>{r}</option>)}
            </Select>
          </Field>
          <Button type="submit" variant="primary" busy={working} disabled={!email.includes('@')}>Invite</Button>
        </form>
        {lastStatus && <div className="text-xs text-neon-green mt-2">{blurb(lastStatus)}</div>}
        <div className="text-[11px] text-osint-muted mt-2">If the address already has an account, they join immediately. Otherwise the invite is held and applied the first time they sign in. Only an owner can grant the owner role.</div>
      </Section>

      {actError && <ErrorNotice error={actError} title="Action failed" />}
      {loading && !data && <LoadingState label="Loading members…" />}
      {error && <ErrorNotice error={error} title="Could not load members" onRetry={reload} />}

      {data && (
        <>
          <Section label={`Members · ${members.length}`} right={<Button size="sm" variant="ghost" onClick={() => reload()}><LuRefreshCw size={12} /></Button>} padded={false}>
            {members.length === 0 ? (
              <EmptyState title="No members returned." />
            ) : (
              <ul className="divide-y divide-osint-border">
                {members.map((m) => (
                  <li key={m.user_id} className="flex items-center gap-3 px-3 py-2">
                    <span className="min-w-0 flex-1">
                      <span className="block font-mono text-sm text-osint-text truncate">{m.email}</span>
                      <span className="block text-[10px] text-osint-muted font-mono">{m.user_id}{m.user_id === myId ? ' · you' : ''}</span>
                    </span>
                    <Pill tone={ROLE_TONE[m.role] || 'neutral'}>{m.role}</Pill>
                    <Select value={m.role} disabled={busyId === m.user_id} onChange={(e) => setMemberRole(m, e.target.value)}>
                      {ROLES.map((r) => <option key={r} value={r}>{r}</option>)}
                    </Select>
                    {busyId === m.user_id ? <Spinner size={12} /> : (
                      <Button size="sm" variant="danger" onClick={() => setRemoveTarget(m)} title="Remove from workspace"><LuX size={12} /></Button>
                    )}
                  </li>
                ))}
              </ul>
            )}
          </Section>

          {invites.length > 0 && (
            <Section label={`Pending invites · ${invites.length}`} padded={false}>
              <ul className="divide-y divide-osint-border">
                {invites.map((inv) => (
                  <li key={inv.id} className="flex items-center gap-3 px-3 py-2">
                    <span className="min-w-0 flex-1">
                      <span className="block font-mono text-sm text-osint-text truncate">{inv.email}</span>
                      <span className="block text-[10px] text-osint-muted">invited as {inv.role}{inv.created_at ? ` · ${inv.created_at}` : ''}</span>
                    </span>
                    <Button size="sm" variant="danger" busy={busyId === inv.id} onClick={() => revoke(inv)}>Revoke</Button>
                  </li>
                ))}
              </ul>
            </Section>
          )}
        </>
      )}

      <ConfirmDialog
        open={Boolean(removeTarget)}
        onClose={() => setRemoveTarget(null)}
        onConfirm={() => remove(removeTarget)}
        busy={Boolean(removeTarget) && busyId === removeTarget?.user_id}
        title="Remove member?"
        confirmLabel="Remove"
        message={`${removeTarget?.email || ''} loses access to this workspace immediately. The server refuses to remove the last owner.`}
      />
    </div>
  );
}

/* ----------------------------------------------------------------- switch */

function SwitchView() {
  const auth = useAuth();
  const [busy, setBusy] = useState(null);
  const ms = auth.memberships;
  return (
    <Section label="Active workspace" padded={false}>
      {ms.length === 0 ? (
        <EmptyState title={auth.tenantName ? `Active workspace: ${auth.tenantName}` : 'No memberships were returned by the server.'} />
      ) : (
        <ul className="divide-y divide-osint-border">
          {ms.map((m) => {
            const active = m.id === auth.tenantId;
            return (
              <li key={m.id}>
                <button
                  type="button"
                  disabled={busy != null}
                  onClick={async () => { setBusy(m.id); await auth.switchTenant(m.id); setBusy(null); toast(`Switched to ${m.name}`); }}
                  className={cx('w-full flex items-center justify-between gap-3 px-3 py-2 text-left', active ? 'text-accent' : 'text-osint-text hover:bg-white/5')}
                >
                  <span className="flex items-center gap-2 min-w-0">
                    <LuUsers size={14} />
                    <span className="min-w-0">
                      <span className="block text-sm truncate">{m.name}</span>
                      <span className="block text-[10px] text-osint-muted font-mono">{m.slug} · {m.role || 'member'} · {m.plan || 'free'}</span>
                    </span>
                  </span>
                  {busy === m.id ? <Spinner size={12} /> : active ? <Pill tone="accent">ACTIVE</Pill> : null}
                </button>
              </li>
            );
          })}
        </ul>
      )}
    </Section>
  );
}
