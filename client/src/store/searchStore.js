// Lightweight search store — a module singleton + a React subscription hook.
// Behavioural port of the OSINTsaas Zustand searchStore (start search ->
// EventSource progress stream -> live snapshot updates -> completed list),
// without adding zustand as a dependency. Snapshots are the verbatim
// progress_tracker shape the backend emits (native/core/progress.c).
//
// Auth: `/api/search/analyze` goes through the global fetch interceptor
// (auth/session.js) and carries the bearer. The SSE stream is pre-auth on the
// server precisely because EventSource cannot send headers, so it is opened
// with the run's `stream_key` — returned by analyze, and by /results to the
// owning workspace only. The request_id alone (which share links carry) does
// not open it: a run belongs to the workspace that started it.

import apiUrl from '../utils/apiUrl.js';
import { isTerminal } from '../components/search/pipeline.js';

const state = {
  active: [],     // [{ request_id, query, snapshot, status }]
  completed: [],  // finished snapshots (most recent first)
  lastError: null,
};
const listeners = new Set();
const streams = new Map(); // request_id -> EventSource
// Bumped by resetSearchStore(). A request that was in flight when the account
// or workspace changed must not put its run back into the emptied store.
let epoch = 0;

function snapshotState() {
  return { active: [...state.active], completed: [...state.completed], lastError: state.lastError };
}

function emit() {
  const snap = snapshotState();
  listeners.forEach((l) => l(snap));
}

function upsertActive(requestId, patch) {
  const i = state.active.findIndex((s) => s.request_id === requestId);
  if (i >= 0) state.active[i] = { ...state.active[i], ...patch };
  else state.active.unshift({ request_id: requestId, ...patch });
  emit();
}

function finishActive(requestId, snapshot) {
  state.active = state.active.filter((s) => s.request_id !== requestId);
  state.completed = state.completed.filter((s) => s.request_id !== requestId);
  state.completed.unshift({ request_id: requestId, query: snapshot.query, snapshot, status: snapshot.phase === 'error' ? 'error' : 'completed' });
  state.completed = state.completed.slice(0, 30);
  emit();
  dropStream(requestId);
}

// A dead stream must be torn down after a bounded number of failures. The
// server's not_found path writes `event: error` and then drains *without* a
// `close` frame, and per spec the browser silently reconnects a closed 200
// text/event-stream — so without this the request id reconnect-loops every
// ~3s forever and its entry in `streams` permanently blocks a re-subscribe.
const MAX_STREAM_ERRORS = 3;

function dropStream(requestId) {
  const es = streams.get(requestId);
  if (es) { es.close(); streams.delete(requestId); }
}

/**
 * The stream ended without a terminal frame (dropped connection, server
 * drained early). Reconcile ONCE through the results endpoint — the same
 * thing the iOS store does — so a run can never wedge on "Queued" when the
 * live channel did not deliver its final state. Anything short of a terminal
 * snapshot leaves the entry marked `error`, which the UI renders as such.
 */
async function reconcile(requestId) {
  if (!state.active.some((s) => s.request_id === requestId)) return;
  const e0 = epoch;
  try {
    const res = await fetch(apiUrl(`/api/search/results/${encodeURIComponent(requestId)}`));
    if (epoch !== e0) return;
    if (res.ok) {
      const snap = await res.json();
      if (epoch !== e0) return;
      if (isTerminal(snap)) { finishActive(requestId, snap); return; }
      upsertActive(requestId, { query: snap.query, snapshot: snap, status: 'error',
        error: 'live progress stream lost; the run may still be working on the server' });
      return;
    }
    upsertActive(requestId, { status: 'error', error: `results lookup failed (HTTP ${res.status})` });
  } catch (e) {
    if (epoch !== e0) return;
    upsertActive(requestId, { status: 'error', error: e?.message || 'results lookup failed' });
  }
}

function connectStream(requestId, streamKey) {
  if (streams.has(requestId)) return;
  const q = streamKey ? `?key=${encodeURIComponent(streamKey)}` : '';
  const es = new EventSource(apiUrl(`/api/search/stream/${encodeURIComponent(requestId)}${q}`));
  streams.set(requestId, es);
  let errorCount = 0;
  es.addEventListener('progress', (ev) => {
    try {
      const snap = JSON.parse(ev.data);
      errorCount = 0; // a good frame means the stream is alive again
      if (isTerminal(snap)) {
        finishActive(requestId, snap);
      } else {
        upsertActive(requestId, { query: snap.query, snapshot: snap, status: 'running', error: null });
      }
    } catch { /* ignore malformed frame */ }
  });
  es.addEventListener('error', () => {
    errorCount += 1;
    // CLOSED = the browser gave up; otherwise it is silently reconnecting,
    // so cap the retries ourselves.
    if (es.readyState === EventSource.CLOSED || errorCount >= MAX_STREAM_ERRORS) {
      dropStream(requestId);
      // Only touch an entry that is still active — a finished run has already
      // been moved to `completed` and must not be resurrected.
      reconcile(requestId);
    }
  });
  es.addEventListener('close', () => { dropStream(requestId); reconcile(requestId); });
}

/** Start a run. `review: true` opts this run into the entity review between
 *  rounds (POST /api/search/:id/review answers it); without it the run is
 *  exactly what it always was. */
export async function startSearch(query, { review = false } = {}) {
  const q = String(query || '').trim();
  if (!q) return null;
  state.lastError = null;
  const e0 = epoch;
  let res;
  try {
    res = await fetch(apiUrl('/api/search/analyze'), {
      method: 'POST',
      headers: { 'content-type': 'application/json' },
      body: JSON.stringify(review ? { query: q, review: true } : { query: q }),
    });
  } catch (e) {
    state.lastError = `could not reach the backend (${e?.message || 'network error'})`;
    emit();
    throw new Error(state.lastError);
  }
  if (!res.ok) {
    let detail = '';
    try { const j = await res.json(); detail = j.detail || j.error || ''; } catch { /* no body */ }
    state.lastError = `analyze failed (HTTP ${res.status}${detail ? `: ${detail}` : ''})`;
    emit();
    throw new Error(state.lastError);
  }
  const { request_id, stream_key } = await res.json();
  if (epoch !== e0) return null;   // the workspace changed meanwhile; the run stays listed in its own
  upsertActive(request_id, { query: q, snapshot: null, status: 'starting', startedAt: Date.now() });
  connectStream(request_id, stream_key);
  return request_id;
}

/**
 * Answer a run paused for entity review (core/progress.h):
 * `{ action: 'continue' | 'finish' | 'cancel', entities?, skip? }` where
 * entities / skip are [{value, type}] narrowing what the round dispatches.
 * Resolves to the engine's answer; throws with its status on refusal (409:
 * the run is no longer waiting).
 */
export async function submitReview(requestId, body) {
  const res = await fetch(apiUrl(`/api/search/${encodeURIComponent(requestId)}/review`), {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify(body || {}),
  });
  let j = null;
  try { j = await res.json(); } catch { /* no body */ }
  if (!res.ok) {
    const err = new Error(`review failed (HTTP ${res.status}${j?.error ? `: ${j.error}` : ''})`);
    err.status = res.status;
    throw err;
  }
  return j;
}

/** Re-attach to a run by id (a permalink or a history row). Fetches the
 *  current snapshot; a still-running one gets its stream re-opened. A run that
 *  is already here is left alone, unless it lost its stream: then this asks
 *  the server again, which is the only way back for it. */
export async function attachRun(requestId) {
  const id = String(requestId || '').trim();
  if (!id) return null;
  if (state.completed.some((s) => s.request_id === id)) return id;
  const live = state.active.find((s) => s.request_id === id);
  if (live && (live.status !== 'error' || streams.has(id))) return id;
  const e0 = epoch;
  const res = await fetch(apiUrl(`/api/search/results/${encodeURIComponent(id)}`));
  if (!res.ok) throw new Error(`run ${id} not found (HTTP ${res.status})`);
  const snap = await res.json();
  if (epoch !== e0) return null;
  if (isTerminal(snap)) finishActive(id, snap);
  else { upsertActive(id, { query: snap.query, snapshot: snap, status: 'running', error: null }); connectStream(id, snap.stream_key); }
  return id;
}

/**
 * Pick the caller's still-running searches back up after a page reload.
 *
 * A run lives on the server, not in this tab: leaving the Search page inside
 * the app keeps this module (and its streams) alive, but a reload or a new tab
 * starts with an empty store, and the run then showed only as a row under
 * "Workspace runs" until someone pressed Open. This asks the server for the
 * caller's recent runs once per page load and re-attaches every one that is
 * still running, stream included. A failure is silent and is retried on the
 * next call — the list below still offers each run by hand.
 */
let resumed = false;
export async function resumeRunningSearches() {
  if (resumed) return;
  resumed = true;
  try {
    const res = await fetch(apiUrl('/api/search/runs?mine=1&limit=20'));
    if (!res.ok) { resumed = false; return; }
    const j = await res.json();
    const rows = Array.isArray(j?.data) ? j.data : [];
    for (const r of rows) {
      if (r?.status !== 'running' || !r.request_id) continue;
      try { await attachRun(r.request_id); } catch { /* gone since the list was built */ }
    }
  } catch { resumed = false; }
}

export async function fetchSuggestions(query) {
  try {
    const res = await fetch(apiUrl(`/api/search/suggest?q=${encodeURIComponent(query)}`));
    if (!res.ok) return [];
    const j = await res.json();
    return Array.isArray(j.suggestions) ? j.suggestions : [];
  } catch { return []; }
}

/**
 * One whole /api/search/suggest answer (core/suggest.h), or null when the
 * request failed or was aborted — a failure is not "no suggestions".
 *
 * `suggestions` is always the array of strings. `items` says where each one
 * came from (`source`: history | saved | service | llm) and `meta` is the
 * retrieval arm's own account of the list ({retrieval, candidates, shown,
 * truncated, llm}); both are absent when the server answered by generation
 * only, and `items` is then derived from `suggestions` with `source: null`.
 *
 * `expand: true` adds `&expand=1`, which also asks the suggest LLM — slow and
 * paid, so callers send it once per query on an explicit action or a long
 * typing pause, never per keystroke. Without an embedding server the server
 * ignores it (every answer is already generated). `signal` aborts it.
 */
export async function fetchSuggestionSet(query, { expand = false, signal } = {}) {
  const url = apiUrl(`/api/search/suggest?q=${encodeURIComponent(query)}${expand ? '&expand=1' : ''}`);
  try {
    const res = await (signal ? fetch(url, { signal }) : fetch(url));
    if (!res.ok) return null;
    const j = await res.json();
    const suggestions = Array.isArray(j.suggestions) ? j.suggestions.filter((s) => typeof s === 'string') : [];
    const items = Array.isArray(j.items)
      ? j.items.filter((it) => it && typeof it.text === 'string').map((it) => ({ text: it.text, source: it.source || null }))
      : suggestions.map((text) => ({ text, source: null }));
    return { suggestions, items, meta: j.meta && typeof j.meta === 'object' ? j.meta : null };
  } catch { return null; }
}

export function getRun(requestId) {
  return state.active.find((s) => s.request_id === requestId)
    || state.completed.find((s) => s.request_id === requestId) || null;
}

/**
 * Forget every run this tab knows about and close their streams. Called on
 * sign-out and on a workspace switch: the store is a module singleton, so without this the next account
 * to sign in on this tab saw the previous account's queries and results.
 */
export function resetSearchStore() {
  epoch += 1;
  for (const id of [...streams.keys()]) dropStream(id);
  state.active = [];
  state.completed = [];
  state.lastError = null;
  resumed = false;   // the next account's running searches are its own
  emit();
}

export function subscribe(listener) {
  listeners.add(listener);
  listener(snapshotState());
  return () => listeners.delete(listener);
}
