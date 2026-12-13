import React, { useEffect, useRef, useState } from 'react';
import { LuRefreshCw } from 'react-icons/lu';
import { api, ApiError } from '../../api/client.js';
import { useApi } from '../../hooks/useApi.js';
import { Section, Pill, Button, ConfirmDialog, ErrorNotice, EmptyState, LoadingState, Spinner, toast } from '../ui/kit.jsx';

/**
 * Model picker — GET /api/admin/models and
 * PUT /api/admin/models/:role?model=<file> (core/modelsapi.c).
 *
 * Every .gguf file in the server's models directory is offered for the two
 * generating roles (main, suggest). Choosing one restarts that one llama pod:
 * the server answers 202 and the pod is unreachable until the new file has
 * loaded (minutes for a large one), so this tab polls while a switch runs.
 * If the new model does not load the server goes back to the previous one and
 * says so. The embedding model is shown and locked — the stored vectors were
 * made by it.
 */

const POLL_MS = 3000;

/** "15.7 GB", "986 MB" — decimal units, the way file managers show them. */
export function fileSize(bytes) {
  const b = Number(bytes);
  if (!Number.isFinite(b) || b < 0) return '—';
  if (b >= 1e9) return `${(b / 1e9).toFixed(1)} GB`;
  if (b >= 1e6) return `${Math.round(b / 1e6)} MB`;
  return `${Math.max(1, Math.round(b / 1e3))} kB`;
}

/** Files a role may be switched to: not the embedding model's file. */
export function choicesFor(role, models) {
  if (!role?.switchable) return [];
  return (models || []).filter((m) => !(m.used_by || []).includes('embed'));
}

function elapsed(s) {
  const n = Math.max(0, Math.round(Number(s) || 0));
  return n >= 60 ? `${Math.floor(n / 60)} min ${n % 60} s` : `${n} s`;
}

function modelsError(e) {
  if (e instanceof ApiError && e.status === 403) return 'The server refused this account (platform-operator allowlist)';
  if (e instanceof ApiError && e.status === 409) return 'A model is still loading — wait for it to finish';
  return 'Could not switch the model';
}

export function RoleCard({ role, models, sw, onPick }) {
  const choices = choicesFor(role, models);
  const switchingThis = sw?.state === 'switching' && sw.role === role.role;
  const anySwitching = sw?.state === 'switching';
  const [draft, setDraft] = useState(role.selected || '');
  // The server's selection drives the picker: re-seed the draft when it changes (derived while rendering).
  const [seenSelected, setSeenSelected] = useState(role.selected || '');
  if (seenSelected !== (role.selected || '')) { setSeenSelected(role.selected || ''); setDraft(role.selected || ''); }
  const size = (file) => fileSize(models.find((m) => m.file === file)?.size_bytes);
  const dirty = draft && draft !== role.active;

  return (
    <li className="px-3 py-3 space-y-2" data-testid={`model-role-${role.role}`}>
      <div className="flex items-center gap-2 flex-wrap">
        <span className="text-xs font-semibold text-osint-text">{role.label}</span>
        {switchingThis && <Pill tone="accent"><Spinner size={10} /> loading {sw.model} · {elapsed(sw.elapsed_s)}</Pill>}
        {!role.switchable && <Pill tone="neutral">locked</Pill>}
        <span className="ml-auto text-[10px] font-mono text-osint-muted">
          {role.active ? `running ${role.active} · ${size(role.active)}` : 'not running'}
        </span>
      </div>
      <div className="text-[11px] text-osint-muted">{role.purpose}</div>
      {role.switchable ? (
        <div className="flex items-center gap-2 flex-wrap">
          <select
            aria-label={`${role.label} file`}
            className="flex-1 min-w-[14rem] bg-osint-bg border border-osint-border rounded px-2 py-1.5 text-xs font-mono text-osint-text"
            value={draft} disabled={anySwitching}
            onChange={(e) => setDraft(e.target.value)}
          >
            {!draft && <option value="">Choose a model…</option>}
            {choices.map((m) => (
              <option key={m.file} value={m.file}>{m.file} — {fileSize(m.size_bytes)}{m.file === role.active ? ' (running)' : ''}</option>
            ))}
          </select>
          <Button size="sm" variant="primary" disabled={!dirty || anySwitching} onClick={() => onPick(role, draft)}>Switch</Button>
        </div>
      ) : (
        <div className="text-[11px] text-osint-muted">Not switchable: {role.locked_reason}.</div>
      )}
      {role.switchable && role.selected && role.active && role.selected !== role.active && !switchingThis && (
        <div className="text-[11px] text-osint-muted"><Pill tone="warning">pending</Pill> {role.selected} is chosen for the next start; {role.active} is what is running now.</div>
      )}
    </li>
  );
}

export default function ModelsTab() {
  const { data: loaded, error, loading, reload } = useApi('/api/admin/models');
  const [data, setData] = useState(null);
  const [pending, setPending] = useState(null);      // { role, file }
  const [busy, setBusy] = useState(false);
  const [err, setErr] = useState(null);
  const wasSwitching = useRef(false);
  // Each fresh load replaces the local copy (derived while rendering, not in an effect).
  const [seenLoaded, setSeenLoaded] = useState(null);
  if (loaded && loaded !== seenLoaded) { setSeenLoaded(loaded); setData(loaded); }

  const sw = data?.switch;
  const switching = sw?.state === 'switching';
  // While a pod reloads, ask again every few seconds; say how it ended once.
  useEffect(() => {
    if (wasSwitching.current && !switching && sw) {
      if (sw.state === 'failed') toast(sw.detail || 'The model did not load', { tone: 'danger' });
      else toast(`${sw.model} is loaded`, { tone: 'success' });
    }
    wasSwitching.current = switching;
    if (!switching) return undefined;
    const t = setInterval(() => {
      api.get('/api/admin/models').then((d) => { if (d) setData(d); }).catch(() => {});
    }, POLL_MS);
    return () => clearInterval(t);
  }, [switching, sw]);

  const confirm = async () => {
    if (!pending) return;
    setBusy(true); setErr(null);
    try {
      const d = await api.put(`/api/admin/models/${encodeURIComponent(pending.role.role)}?model=${encodeURIComponent(pending.file)}`, {});
      if (d) setData(d);
      setPending(null);
    } catch (e) { setErr(e); setPending(null); }
    finally { setBusy(false); }
  };

  const roles = data?.roles || [];
  const models = data?.models || [];

  return (
    <div className="space-y-4">
      <Section label={`Models · ${models.length} file${models.length === 1 ? '' : 's'}`} right={<Button size="sm" variant="ghost" onClick={() => reload()}><LuRefreshCw size={12} /></Button>} padded={false}>
        <div className="px-3 pt-2 text-[11px] text-osint-muted">
          Which model file each llama pod runs. Every .gguf file in {data?.models_dir ? <span className="font-mono">{data.models_dir}</span> : 'the models directory'} is offered. Switching restarts that one pod: it answers nothing until the new file has loaded (about two minutes for a 16 GB file), and a search running at that moment comes back degraded. The choice is kept for the next start of the stack and written to the audit log. A model that fits entirely in the graphics card&apos;s memory generates several times faster than one that does not.
        </div>
        {loading && !data && <LoadingState />}
        {error && !data && <div className="p-2"><ErrorNotice error={error} title={error instanceof ApiError && error.status === 403 ? 'The server refused this account (platform-operator allowlist)' : 'Could not load the models'} onRetry={reload} /></div>}
        {data && data.switchable === false && <div className="p-2"><ErrorNotice title="Models cannot be switched on this server">{data.reason}</ErrorNotice></div>}
        {sw?.state === 'failed' && <div className="p-2"><ErrorNotice title={`Switching the ${sw.role} model to ${sw.model} failed`}>{sw.detail}</ErrorNotice></div>}
        {err && <div className="p-2"><ErrorNotice error={err} title={modelsError(err)} /></div>}
        {data && models.length === 0 && <EmptyState title="No .gguf files in the models directory." />}
        {roles.length > 0 && (
          <ul className="divide-y divide-osint-border">
            {roles.map((r) => <RoleCard key={r.role} role={r} models={models} sw={sw} onPick={(role, file) => setPending({ role, file })} />)}
          </ul>
        )}
      </Section>
      <ConfirmDialog
        open={!!pending} busy={busy} danger
        title={pending ? `Switch the ${pending.role.label.toLowerCase()}?` : ''}
        message={pending ? `${pending.role.label} will stop and reload with ${pending.file} (${fileSize(models.find((m) => m.file === pending.file)?.size_bytes)}). Until it has loaded, everything that uses it fails; a search running now will come back degraded. If the file does not load, the server goes back to ${pending.role.active || 'the previous model'}.` : ''}
        confirmLabel="Switch model"
        onClose={() => setPending(null)} onConfirm={confirm}
      />
    </div>
  );
}
