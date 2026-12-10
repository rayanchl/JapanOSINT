/**
 * Generic live-status vocabulary for anything that runs as a set of
 * requests (search services, collectors, jobs). Pure — the React side is
 * LiveStatus.jsx.
 *
 *   pending   queued, not started yet          -> soft pulsing dot
 *   running   in flight                         -> Claude-style glyph spinner
 *   completed answered with data                -> check
 *   empty     answered with nothing — not a fault -> dash
 *   gated     needs a credential, made no request -> lock
 *   failed    really failed                     -> cross
 *   skipped   not run (e.g. not implemented)    -> skip
 *
 * The five settled outcomes stay distinct on purpose: "nothing found" and
 * "needs a key" must never read as "failed".
 */

export const STATUS_VIEW = {
  pending:   { label: 'queued',    tone: 'neutral', glyph: 'dot',   live: false, settled: false },
  running:   { label: 'running',   tone: 'cyan',    glyph: 'spin',  live: true,  settled: false },
  completed: { label: 'done',      tone: 'success', glyph: 'check', live: false, settled: true },
  empty:     { label: 'empty',     tone: 'neutral', glyph: 'minus', live: false, settled: true },
  gated:     { label: 'needs key', tone: 'warning', glyph: 'lock',  live: false, settled: true },
  failed:    { label: 'failed',    tone: 'danger',  glyph: 'x',     live: false, settled: true },
  skipped:   { label: 'skipped',   tone: 'neutral', glyph: 'skip',  live: false, settled: true },
};

const ALIASES = { error: 'failed', done: 'completed', queued: 'pending', ok: 'completed' };

export function normalizeStatus(status) {
  const s = String(status || '').toLowerCase();
  if (!s) return 'pending';
  return ALIASES[s] || s;
}

/** View for any status string; unknown ones keep their own word. */
export function statusView(status) {
  const k = normalizeStatus(status);
  return { status: k, ...(STATUS_VIEW[k] || { label: k, tone: 'neutral', glyph: 'dot', live: false, settled: false }) };
}

/**
 * How long a newly arrived status must wait before it replaces the shown one
 * (OSINTsaas: every status stays up at least ~900 ms, so a fast
 * pending -> running -> completed still reads as three steps).
 */
export function heldDelay(lastChangeAt, now, minMs = 900) {
  return Math.max(0, minMs - (now - lastChangeAt));
}

/** Claude-style spinner glyphs (the tool-call indicator): forward then back. */
export const SPINNER_GLYPHS = ['·', '✢', '✳', '✶', '✻', '✽'];
export function spinnerFrame(tick) {
  const n = SPINNER_GLYPHS.length;
  const period = 2 * n - 2;
  const i = ((tick % period) + period) % period;
  return SPINNER_GLYPHS[i < n ? i : period - i];
}

/**
 * The OSINTsaas run loader (SearchCard / SearchAutocomplete `ClaudeLoader`):
 * twelve glyphs, one every 400 ms, looping, hard swap. Drawn for run-level
 * "the pipeline is working" marks (card header, synthesis, model asked); the
 * per-request marks keep the faster tool-call spinner above. Shown only
 * while the server says the run is working — never as a progress stand-in.
 */
export const LOADER_GLYPHS = ['❊', '✖', '❉', '❖', '✱', '୦', '❄', '•', '✻', '*', '+', '×'];
export const LOADER_TICK_MS = 400;
export function loaderFrame(tick) {
  const n = LOADER_GLYPHS.length;
  return LOADER_GLYPHS[((tick % n) + n) % n];
}
