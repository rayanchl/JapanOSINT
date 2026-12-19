import React from 'react';
import { fmtObtainedTime } from '../../utils/time.js';

/* The server judges every pivot result `data`, `empty` or `not_obtained`
 * (native/core/result_judge.h) and says how the answer was obtained
 * (`provenance`, native/core/osint_dispatch.c). This is the one place the web
 * client turns those into words. Only the judged `outcome` field is read:
 * never `success`, never anything a collector says about itself. A result
 * with no `outcome` (a run stored before the field existed) is shown as
 * "outcome not reported", not guessed. */

export const OUTCOMES = {
  data: { label: 'data', cls: 'text-neon-green', title: 'The source returned records about this entity.' },
  empty: { label: 'empty', cls: 'text-osint-muted', title: 'The source answered and has nothing for this entity.' },
  not_obtained: { label: 'not obtained', cls: 'text-neon-red', title: 'No answer was obtained (refused, failed, not configured, or only a link). This says nothing about the entity.' },
};
const UNREPORTED = { label: 'outcome not reported', cls: 'text-accent', title: 'The server did not report an outcome for this result.' };

/* outcome_why, as the server spells it. An unlisted reason is printed as sent. */
const WHY = {
  not_configured: 'needs a credential',
  refused: 'refused by the upstream',
  says_failed: 'the upstream reported a failure',
  link_only: 'only a link, no record',
  echo_only: 'only the query echoed back',
};

const OBTAINED = {
  live_query: 'live query',
  from_cache: 'from cache',
  model_inferred: 'inferred by the model',
  not_configured: 'not configured',
  link_only: 'link only',
  refused: 'refused',
  unknown: 'unknown',
};

export function outcomeOf(r) {
  const o = r && typeof r.outcome === 'string' ? r.outcome : null;
  return { key: o && OUTCOMES[o] ? o : null, ...(o && OUTCOMES[o] ? OUTCOMES[o] : o ? { label: o, cls: 'text-accent', title: 'An outcome this client does not know.' } : UNREPORTED) };
}

/** `· data` / `· empty` / `· not obtained (refused by the upstream)`. */
export function OutcomeText({ result }) {
  const o = outcomeOf(result);
  const why = result?.outcome_why;
  const note = why ? (WHY[why] || why) : (o.key !== 'data' && result?.error ? result.error : null);
  return (
    <span className={o.cls} title={o.title} data-testid="outcome" data-outcome={o.key || 'unreported'}>
      {o.label}{note ? ` (${note})` : ''}
    </span>
  );
}

/** How the answer was obtained. Every field the server did not know is
 *  printed as `unknown`, never left out and never filled in. */
export function ProvenanceLine({ provenance, className = '' }) {
  if (!provenance || typeof provenance !== 'object') {
    return <div className={`text-[10px] font-mono text-osint-muted ${className}`} data-testid="provenance">provenance: not reported</div>;
  }
  const p = provenance;
  const obtained = typeof p.obtained === 'string' && p.obtained ? (OBTAINED[p.obtained] || p.obtained) : 'unknown';
  const host = typeof p.host === 'string' && p.host ? p.host : 'unknown';
  const status = typeof p.http_status === 'number' ? String(p.http_status) : 'unknown';
  const at = p.observed_at ? fmtObtainedTime(p.observed_at) : 'unknown';
  const ev = p.is_evidence === true ? 'yes' : p.is_evidence === false ? 'no' : 'unknown';
  return (
    <div className={`text-[10px] font-mono text-osint-muted flex flex-wrap gap-x-2 ${className}`} data-testid="provenance">
      <span>obtained: <span className="text-osint-text">{obtained}</span></span>
      <span>host: <span className="text-osint-text">{host}</span></span>
      <span>HTTP: <span className="text-osint-text">{status}</span></span>
      <span>at: <span className="text-osint-text">{at}</span></span>
      <span>evidence: <span className={p.is_evidence === true ? 'text-neon-green' : 'text-osint-text'}>{ev}</span></span>
    </div>
  );
}
