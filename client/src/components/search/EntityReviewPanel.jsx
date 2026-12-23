import React, { useMemo, useState } from 'react';
import { LuArrowRight, LuCheck, LuForward, LuX } from 'react-icons/lu';
import { Button, Card, Pill, SectionLabel, cx } from '../ui/kit.jsx';
import { entityVisual, TAG_RADIUS } from '../../utils/entityVisuals.js';
import { submitReview } from '../../store/searchStore.js';
import { formatElapsed } from './serviceTiming.js';
import { useSinceSnapshot } from './RunPanels.jsx';

/**
 * The entity review between rounds (OSINTsaas EntityReviewPanel), for a run
 * started with review on. The engine pauses after a follow-up round has
 * proposed its entities and before it dispatches them (core/progress.h);
 * `snap.review` lists them, each with the services it would go to. The owner
 * keeps a subset and continues, ends the investigation with what it has, or
 * cancels the run. Nothing can be added here: an entity is dispatched only
 * with a service the round proposed for it.
 */
const ekey = (e) => `${e.type}\u001f${String(e.value).toLowerCase()}`;

export default function EntityReviewPanel({ requestId, snap }) {
  const review = snap?.review;
  const ents = useMemo(() => (Array.isArray(review?.entities) ? review.entities : []), [review]);
  const [off, setOff] = useState(() => new Set());
  const [busy, setBusy] = useState(null);
  const [error, setError] = useState(null);
  const since = useSinceSnapshot(snap);
  if (!review || !snap?.awaiting_user_action) return null;

  const kept = ents.filter((e) => !off.has(ekey(e)));
  const toggle = (e) => setOff((prev) => {
    const n = new Set(prev);
    const k = ekey(e);
    if (n.has(k)) n.delete(k); else n.add(k);
    return n;
  });
  const send = async (action) => {
    setBusy(action); setError(null);
    try {
      const body = { action };
      if (action === 'continue' && kept.length < ents.length) {
        body.entities = kept.map((e) => ({ value: e.value, type: e.type }));
      }
      await submitReview(requestId, body);
    } catch (e) {
      setError(e.status === 409 ? 'The run is no longer waiting for a review.' : e.message);
    } finally {
      setBusy(null);
    }
  };
  // The deadline is the engine's; the remaining time is counted from the
  // snapshot that carried it.
  const left = review.deadline_at_ms && snap.snapshot_at_ms
    ? review.deadline_at_ms - snap.snapshot_at_ms - since : null;

  return (
    <Card className="border-accent/40 bg-accent/5" data-testid="entity-review">
      <SectionLabel right={left != null && left > 0 ? <span className="font-mono text-[10px] text-osint-muted">runs as proposed in {formatElapsed(left)}</span> : null}>
        Review before round {review.round}
      </SectionLabel>
      <p className="mt-1 text-xs text-osint-muted">
        The round proposed {ents.length} entit{ents.length === 1 ? 'y' : 'ies'} to pivot on. Untick the ones not worth a query, then continue.
      </p>
      <div className="mt-2 flex flex-wrap gap-1.5">
        {ents.map((e) => {
          const v = entityVisual(e.type || 'keyword');
          const Icon = v.icon;
          const on = !off.has(ekey(e));
          const svcs = Array.isArray(e.services) ? e.services : [];
          return (
            <button key={ekey(e)} type="button" onClick={() => toggle(e)} aria-pressed={on}
              title={`${svcs.length ? `services: ${svcs.join(', ')}` : ''}${e.discovered_by ? ` · found by ${e.discovered_by}` : ''}`}
              className={cx('inline-flex items-center gap-1.5 border px-2 py-1 text-xs transition-all', TAG_RADIUS,
                on ? v.color : 'border-osint-border text-osint-muted opacity-60 line-through')}>
              <Icon size={12} className="flex-shrink-0" />
              <span className="font-mono text-[10px] uppercase opacity-70">{v.label}</span>
              <span className="max-w-[220px] truncate">{e.value}</span>
              {svcs.length > 0 && <Pill tone="neutral">{svcs.length} svc</Pill>}
              {on ? <LuCheck size={12} /> : <LuX size={12} />}
            </button>
          );
        })}
      </div>
      {error && <p className="mt-2 text-xs text-neon-red">{error}</p>}
      <div className="mt-3 flex flex-wrap items-center gap-2">
        <span className="mr-auto font-mono text-[10px] text-osint-muted">{kept.length} of {ents.length} selected</span>
        <Button variant="ghost" size="sm" busy={busy === 'cancel'} disabled={!!busy} onClick={() => send('cancel')}>
          <LuX size={13} />Cancel run
        </Button>
        <Button variant="secondary" size="sm" busy={busy === 'finish'} disabled={!!busy} onClick={() => send('finish')}>
          <LuForward size={13} />Finish now
        </Button>
        <Button variant="primary" size="sm" busy={busy === 'continue'} disabled={!!busy || kept.length === 0} onClick={() => send('continue')}>
          Continue with {kept.length}<LuArrowRight size={13} />
        </Button>
      </div>
    </Card>
  );
}
