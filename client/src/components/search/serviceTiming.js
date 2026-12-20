/**
 * What a service is doing, from the engine's own readings (core/progress.c,
 * 2026-12-11): each services[] row carries `started_at_ms`, `finished_at_ms`,
 * `elapsed_ms` (null when the engine has not measured it) and `querying`
 * ([{source_id, started_at_ms, elapsed_ms}], the sources in flight at the
 * snapshot). Nothing here estimates: a row without a reading shows nothing,
 * and a running row's figure only advances from the engine's elapsed_ms by
 * the time that has passed since that snapshot arrived.
 */

/** "0.4 s", "12 s", "2 min 05 s"; null for a missing reading. */
export function formatElapsed(ms) {
  const v = Number(ms);
  if (ms == null || !Number.isFinite(v) || v < 0) return null;
  if (v < 10000) return `${(v / 1000).toFixed(1)} s`;
  const s = Math.floor(v / 1000);
  if (s < 60) return `${s} s`;
  const m = Math.floor(s / 60);
  return `${m} min ${String(s % 60).padStart(2, '0')} s`;
}

/** True while the engine says the row is between "running" and its end. */
export function isTimedRunning(svc) {
  return svc?.started_at_ms != null && svc?.finished_at_ms == null && svc?.status === 'running';
}

/**
 * The row's elapsed time in ms: the engine's figure, plus — only while the row
 * is running — the time since the snapshot that carried it was received.
 * null when the engine reported none.
 */
export function serviceElapsedMs(svc, sinceSnapshotMs = 0) {
  const e = svc?.elapsed_ms;
  if (e == null || !Number.isFinite(Number(e))) return null;
  const extra = isTimedRunning(svc) ? Math.max(0, Number(sinceSnapshotMs) || 0) : 0;
  return Number(e) + extra;
}

/** The sources the row is asking right now, innermost first: a platform
 *  family lists its members, so the row's own id is dropped when a member
 *  is in flight. [] when nothing is in flight. */
export function queryingSources(svc) {
  const q = Array.isArray(svc?.querying) ? svc.querying : [];
  const ids = q.map((x) => x?.source_id).filter(Boolean);
  const inner = ids.filter((id) => id !== svc?.name);
  return inner.length ? inner : ids;
}

/** "querying SRC", "querying SRC +2 more", or '' when nothing is in flight. */
export function queryingLabel(svc) {
  const ids = queryingSources(svc);
  if (!ids.length) return '';
  return ids.length === 1 ? `querying ${ids[0]}` : `querying ${ids[0]} +${ids.length - 1} more`;
}
