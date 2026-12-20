/**
 * Search-run statuses, the way the engine reports them, on top of the
 * generic live-status vocabulary (components/ui/liveStatus.js).
 *
 * services[].status is progress.c's (pending | running | completed | empty |
 * gated | failed | skipped); a results.services[] call's status follows
 * pipeline.c pipeline_service_status (success -> completed, no_data ->
 * empty, needs_credential -> gated, anything else -> failed). OSINTsaas
 * labelled `skipped` "cached"; here it means "not implemented", so it says
 * that.
 */
import { STATUS_VIEW, normalizeStatus, statusView } from '../ui/liveStatus.js';

export { STATUS_VIEW, normalizeStatus };

// Codes pipeline.c / osint_dispatch put in status_message / error.
const MESSAGE_TEXT = {
  no_data: 'nothing found',
  needs_credential: 'needs an API key',
  not_implemented: 'not implemented',
  service_error: 'service error',
  fetch_failed: 'fetch failed',
  done: '',
};

export function messageText(msg) {
  if (msg == null) return '';
  const m = String(msg).trim();
  if (m in MESSAGE_TEXT) return MESSAGE_TEXT[m];
  return m.replace(/_/g, ' ');
}

/** View of one services[] row: { status, label, tone, glyph, live, settled, note }. */
export function serviceStatusView(svc) {
  const v = statusView(svc?.status);
  const n = Number(svc?.results_count) || 0;
  let note;
  if (v.status === 'completed') note = n > 0 ? `${n.toLocaleString()} result${n === 1 ? '' : 's'}` : '';
  else if (v.status === 'empty') note = messageText(svc?.status_message) || 'nothing found';
  else if (v.status === 'gated') note = 'needs an API key';
  else if (v.status === 'pending') note = 'waiting';
  else note = messageText(svc?.status_message);
  return { ...v, note };
}

/** Status of one results.services[] call — pipeline.c pipeline_service_status.
 *  The server's judged `outcome` (result_judge.h) decides when it is present:
 *  data -> completed, empty -> empty, not_obtained -> gated when the reason
 *  is a missing credential, else failed. A call stored before `outcome`
 *  existed falls back to the older success/error fields. */
export function callStatus(call) {
  if (!call) return 'pending';
  if (call.outcome === 'data') return 'completed';
  if (call.outcome === 'empty') return call.error === 'needs_credential' ? 'gated' : 'empty';
  if (call.outcome === 'not_obtained') {
    return call.outcome_why === 'not_configured' || call.error === 'needs_credential' ? 'gated' : 'failed';
  }
  if (call.success) return 'completed';
  if (call.error === 'no_data') return 'empty';
  if (call.error === 'needs_credential') return 'gated';
  return 'failed';
}

/** Counts per normalized status over services[]. */
export function statusCounts(services) {
  const out = { pending: 0, running: 0, completed: 0, empty: 0, gated: 0, failed: 0, skipped: 0, other: 0 };
  for (const s of services || []) {
    const k = normalizeStatus(s?.status);
    if (k in out) out[k] += 1; else out.other += 1;
  }
  return out;
}
