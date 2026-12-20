import React, { useState } from 'react';
import { LuPlay } from 'react-icons/lu';
import { api, errorMessage } from '../../api/client.js';
import { Button, Input, toast } from '../ui/kit.jsx';
import { useAuthOptional } from '../../auth/AuthContext.jsx';

/* One place that knows how a source is run.
 *
 * A scheduled feed runs with no input. An ENTITY PIVOT answers a question
 * about one entity, so running it without one fetches nothing — the server
 * answers 422 needs_entity, and this client never sends that request in the
 * first place: the Run button stays disabled until an entity is typed, and a
 * pivot run is never reported as "ran: 0 new rows". */

/* Entity pivot = the server's registry_is_entity_pivot(): an entity is accepted
 * ONLY there (interval 0). `scheduled-pivot` rows (interval > 0 with a {q}
 * token) run on schedule with no entity and the server refuses one with 400, so
 * they are not pivots here. Rows carry the server's own verdict as
 * `is_entity_pivot` (search rows, detail registry); a row without it (the
 * semantic finder) falls back to its kind word, which is exactly 'pivot'. */
export function isEntityPivot(source) {
  if (typeof source?.is_entity_pivot === 'boolean') return source.is_entity_pivot;
  return source?.kind === 'pivot';
}
export function isPivotKind(kind) { return kind === 'pivot'; }

/** Who the server lets run a source: platform operator, or workspace owner/admin. */
export function useCanRun() {
  const auth = useAuthOptional();
  return Boolean(auth?.isPlatformAdmin || auth?.canManageWorkspace);
}

/** A gated run (POST /run answers 200 {ran, state:"gated", outcome:
 * "not_obtained", needs_credential:[name], detail}): a missing credential,
 * nothing fetched — never "0 ingested". Returns the line to show, or null
 * when the body is not a gated answer. */
export function gatedRunMessage(r) {
  if (!r || r.state !== 'gated') return null;
  const names = Array.isArray(r.needs_credential) ? r.needs_credential.filter(Boolean) : [];
  return `needs credential: ${names.length ? names.join(', ') : 'unnamed'}`;
}

/** POST the run. Returns {ok, message, tone}; never throws. */
export async function runSource(id, { kind, entity, is_entity_pivot } = {}) {
  const pivot = isEntityPivot({ kind, is_entity_pivot });
  const ent = (entity || '').trim();
  if (pivot && !ent) {
    return { ok: false, needsEntity: true, tone: 'danger', message: 'This source is an entity pivot: it answers for one entity and fetches nothing without one. Enter an entity to run it.' };
  }
  try {
    const r = await api.post(`/api/intel/sources/${encodeURIComponent(id)}/run`, pivot ? { entity: ent } : undefined);
    const gated = gatedRunMessage(r);
    if (gated) {
      return { ok: false, gated: true, tone: 'danger', message: pivot ? `not run for "${ent}": ${gated}` : gated, detail: r?.detail || null, result: r };
    }
    const n = `${r?.ingested ?? '?'} new rows in ${r?.duration_ms ?? '?'} ms`;
    return { ok: true, tone: 'accent', message: pivot ? `ran for "${ent}": ${n}` : `ran: ${n}`, result: r };
  } catch (e) {
    if (e?.status === 422 && (e?.body?.error === 'needs_entity' || e?.detail === 'needs_entity')) {
      return { ok: false, needsEntity: true, tone: 'danger', message: 'The server says this source needs an entity (needs_entity). Enter one and run again; nothing was fetched.' };
    }
    if (e?.status === 409) return { ok: false, tone: 'danger', message: 'a run is already in flight' };
    if (e?.status === 429) return { ok: false, tone: 'danger', message: `Run budget used up; try again in ${e?.body?.retry_after_sec ?? 'a few'} s.` };
    /* The server holds the request open until the collector finishes (no job to
     * poll: POST /run answers once, from a detached thread). A run that outlasts
     * a proxy or the connection ends in a gateway timeout or dropped socket,
     * which says nothing about whether the RUN failed: outcome unknown. */
    if (e?.status === -1 || e?.status === 502 || e?.status === 503 || e?.status === 504 || e?.status === 524) {
      return { ok: false, unknown: true, tone: 'accent', message: 'The connection ended before the server answered. A long run may still be going: nothing says it failed. Check the source\'s run history and notices in a minute.' };
    }
    if (e?.status === 403) return { ok: false, tone: 'danger', message: 'Not allowed: running a source needs the platform-operator role or workspace owner/admin (a maintenance pod: platform operator).' };
    return { ok: false, tone: 'danger', message: errorMessage(e) };
  }
}

/**
 * Run control for one source. `source` = {id, kind, is_entity_pivot}. A pod or
 * probe ('internal') is run like a feed, by an operator: the server gates it
 * (platform operator only, no entity) and its 403 is shown as is. For a viewer
 * who may not run sources it renders a read-only note instead of a button that
 * would 403.
 */
export default function RunControl({ source, onDone, compact = false, label }) {
  const auth = useAuthOptional();
  const pod = source?.kind === 'internal';
  /* a maintenance pod is platform-operator only (httpd.c collector_run_gate) */
  const canRun = useCanRun() && (!pod || Boolean(auth?.isPlatformAdmin));
  const [entity, setEntity] = useState('');
  const [busy, setBusy] = useState(false);
  const [note, setNote] = useState(null);
  if (!source) return null;
  const pivot = isEntityPivot(source);
  const id = source.id;

  if (!canRun) {
    return <span className="text-[10px] text-osint-muted" data-testid="run-readonly">{pod ? 'Running a maintenance pod needs the platform-operator role (read-only for you).' : compact ? 'Run: operator or workspace owner/admin only (read-only for you).' : `${pivot ? 'Running a pivot' : 'Running a source'} needs the operator role or workspace owner/admin (read-only for you).`}</span>;
  }

  const go = async (e) => {
    e?.preventDefault();
    if (busy) return;
    if (pivot && !entity.trim()) { setNote((await runSource(id, { kind: source.kind, is_entity_pivot: source.is_entity_pivot, entity })).message); return; }
    setBusy(true); setNote(null);
    const r = await runSource(id, { kind: source.kind, is_entity_pivot: source.is_entity_pivot, entity });
    setBusy(false);
    if (r.needsEntity || r.gated) setNote(r.message);
    else if (r.unknown) { setNote(r.message); if (onDone) onDone(r); }
    else toast(`${compact ? `${id}: ` : ''}${r.message}`, { tone: r.tone, ttl: 5000 });
    if ((r.ok || r.gated) && onDone) onDone(r);
  };

  if (!pivot) {
    return (
      <span className="inline-flex flex-wrap items-center gap-2">
        <Button variant="primary" size={compact ? 'sm' : undefined} busy={busy} onClick={go} aria-label={`Run ${id} now`}><LuPlay size={13} /> {label || 'Run now'}</Button>
        {busy && <span className="text-[10px] text-osint-muted" role="status">running on the server; a long run keeps this open until it finishes</span>}
        {note && <span role="status" className="text-[11px] text-accent basis-full" data-testid="run-note">{note}</span>}
      </span>
    );
  }
  return (
    <form onSubmit={go} className="flex flex-wrap items-center gap-2" aria-label={`Run pivot ${id}`}>
      <Input className={compact ? 'w-[180px]' : 'w-[240px]'} placeholder="entity (name, id, domain…)" aria-label={`Entity for ${id}`} value={entity} onChange={(e) => { setEntity(e.target.value); setNote(null); }} />
      <Button type="submit" variant="primary" size={compact ? 'sm' : undefined} busy={busy} disabled={!entity.trim()} aria-label={`Run pivot ${id}`}><LuPlay size={13} /> Run</Button>
      {note && <span role="alert" className="text-[11px] text-neon-red basis-full" data-testid="run-note">{note}</span>}
    </form>
  );
}
