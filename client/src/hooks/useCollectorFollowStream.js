/**
 * Subscribe to the /ws stream and surface every collector HTTP hit.
 *
 * Hits arrive in two phases:
 *   - phase:'start' — the request is in-flight (status null, latency null)
 *   - phase:'end'   — completed (or errored, with `error` set)
 * We collapse the pair into a single row keyed by `${run_id}:${request_seq}`
 * and update its status/latency/bytes/data_type when the end phase lands.
 *
 * History: GET /api/follow/recent seeds the list on open. The native server
 * records collector RUNS (fetch_log), not requests, so it answers
 * {count, events, granularity:"run", has_more, next_before}: one event per
 * run with method/url/status null (never recorded, not empty). Those rows are
 * marked `granularity:'run'` and shown with what exists; `loadOlder()` pages
 * back with ?before=next_before while has_more is true.
 *
 * `collector_hit_annotate` events arrive after the run finishes (server
 * route handler attaches feature counts) and patch `record_count` onto the
 * matching row.
 */

import { useCallback, useEffect, useRef, useState } from 'react';
import useWebSocket from './useWebSocket.js';
import { api } from '../api/client.js';

const HIT_CAP = 1000;
const RUN_CAP = 200;
export const FOLLOW_RECENT = '/api/follow/recent';

/** One /api/follow/recent event (run granularity) as a list row. Only the
 * fields the server sent are filled; method/url/status stay null. */
export function historyRow(ev) {
  const id = ev?.event_id != null ? String(ev.event_id) : null;
  return {
    key: id ? `history:${id}` : null,
    run_id: id,
    request_seq: null,
    collector_key: ev?.collector || null,
    source_id: ev?.collector || null,
    source_name: null,
    method: ev?.method ?? null,
    url: ev?.url ?? null,
    host: null,
    path: null,
    status: ev?.status ?? null,
    latency_ms: typeof ev?.duration_ms === 'number' ? ev.duration_ms : null,
    response_bytes: null,
    data_type: null,
    record_count: typeof ev?.record_count === 'number' ? ev.record_count : null,
    error: ev?.error || null,
    phase: ev?.phase || null,
    run_status: ev?.run_status || null,
    granularity: 'run',
    start_ts: ev?.timestamp || null,
    end_ts: ev?.timestamp || null,
  };
}

export default function useCollectorFollowStream() {
  // newest first. `dropped` counts rows the HIT_CAP bound pushed out of the
  // list, so the panel can say its history is trimmed instead of silently
  // losing the oldest rows.
  const [hitState, setHitState] = useState({ list: [], dropped: 0 });
  const hits = hitState.list;
  const hitsDropped = hitState.dropped;
  const setHits = useCallback((fn, { cap = false } = {}) => {
    setHitState((s) => {
      let list = typeof fn === 'function' ? fn(s.list) : fn;
      let dropped = s.dropped;
      if (cap && list.length > HIT_CAP) { dropped += list.length - HIT_CAP; list = list.slice(0, HIT_CAP); }
      return list === s.list && dropped === s.dropped ? s : { list, dropped };
    });
  }, []);
  const [runs, setRuns] = useState([]);            // newest first
  const [paused, setPaused] = useState(false);
  const [history, setHistory] = useState({
    loading: true, error: null, count: 0, hasMore: false, nextBefore: null, note: null, granularity: null,
  });

  // ── Coalescer ─────────────────────────────────────────────────────────
  // Burst WS traffic (every collector request emits start+end frames) used
  // to fire one setHits per message. With up to 1000 buffered hits and no
  // virtualization, that pinned the main thread. We buffer events in a ref
  // and flush them once per animation frame.
  const pendingRef = useRef([]);
  const rafRef = useRef(null);

  const flush = useCallback(() => {
    rafRef.current = null;
    const batch = pendingRef.current;
    if (batch.length === 0) return;
    pendingRef.current = [];
    setHits((prev) => {
      let next = prev;
      for (const msg of batch) {
        if (msg.type === 'collector_request_hit') {
          next = upsertHit(next, msg);
        } else if (msg.type === 'collector_hit_annotate') {
          next = next.map((h) => (
            h.run_id === msg.run_id && h.request_seq === msg.request_seq
              ? {
                  ...h,
                  record_count: msg.record_count ?? h.record_count,
                  data_type: msg.data_type ?? h.data_type,
                }
              : h
          ));
        }
      }
      return next;
    }, { cap: true });
    setRuns((prev) => {
      let next = prev;
      for (const msg of batch) {
        if (msg.type === 'collector_run_start') {
          next = upsertRun(next, {
            run_id: msg.run_id,
            collector_key: msg.collector_key,
            source_id: msg.source_id,
            source_name: msg.source_name,
            trigger: msg.trigger,
            started_ms: Date.now(),
            ended_ms: null,
            status: null,
            hit_count: 0,
          });
        } else if (msg.type === 'collector_run_end') {
          next = next.map((r) => (
            r.run_id === msg.run_id
              ? {
                  ...r,
                  ended_ms: Date.now(),
                  status: msg.status,
                  hit_count: msg.hit_count,
                  error: msg.error,
                  duration_ms: msg.duration_ms,
                }
              : r
          ));
        }
      }
      return next;
    });
  }, [setHits]);

  const enqueue = useCallback((msg) => {
    pendingRef.current.push(msg);
    if (rafRef.current == null) rafRef.current = requestAnimationFrame(flush);
  }, [flush]);

  // History seed (and older pages): appended after whatever is already shown,
  // never replacing a live row with the same key.
  const fetchHistory = useCallback(async (before, signal) => {
    setHistory((h) => ({ ...h, loading: true, error: null }));
    try {
      const qs = before ? `?before=${encodeURIComponent(before)}` : '';
      const r = await api.get(`${FOLLOW_RECENT}${qs}`, signal ? { signal } : undefined);
      const rows = (Array.isArray(r?.events) ? r.events : []).map(historyRow).filter((x) => x.key);
      setHits((prev) => {
        const seen = new Set(prev.map((h) => h.key));
        return [...prev, ...rows.filter((x) => !seen.has(x.key))];
      });
      setHistory((h) => ({
        loading: false,
        error: null,
        count: h.count + (typeof r?.count === 'number' ? r.count : rows.length),
        hasMore: r?.has_more === true,
        nextBefore: r?.has_more === true ? (r?.next_before ?? null) : null,
        note: r?.note || null,
        granularity: r?.granularity || null,
      }));
    } catch (e) {
      if (e?.name === 'AbortError') return;
      setHistory((h) => ({ ...h, loading: false, error: e }));
    }
  }, [setHits]);

  useEffect(() => {
    const ac = new AbortController();
    fetchHistory(null, ac.signal);
    return () => ac.abort();
  }, [fetchHistory]);

  const loadOlder = useCallback(() => {
    if (history.nextBefore && !history.loading) fetchHistory(history.nextBefore);
  }, [history.nextBefore, history.loading, fetchHistory]);

  const onMessage = useCallback((msg) => {
    if (paused) return;
    // Only event types we actually consume — drop everything else
    // (camera_*, source_update, heartbeat, …) before queueing so the
    // buffer doesn't grow during idle bursts.
    if (
      msg.type === 'collector_request_hit'
      || msg.type === 'collector_run_start'
      || msg.type === 'collector_run_end'
      || msg.type === 'collector_hit_annotate'
    ) {
      enqueue(msg);
    }
  }, [paused, enqueue]);

  // `available` is false unless the build turned /ws on (utils/wsUrl.js) —
  // the native server has no /ws, so there the panel shows run history only
  // and must say so rather than "reconnecting…" forever.
  const { connected, available: liveAvailable } = useWebSocket('/ws', { onMessage });

  // Cleanup pending rAF when unmounting.
  useEffect(() => () => {
    if (rafRef.current != null) cancelAnimationFrame(rafRef.current);
    pendingRef.current = [];
  }, []);

  const clear = () => { setHitState({ list: [], dropped: 0 }); setRuns([]); };

  return {
    hits,
    hitsDropped,
    hitCap: HIT_CAP,
    runs,
    activeRuns: runs.filter((r) => !r.ended_ms),
    connected,
    liveAvailable,
    paused,
    setPaused,
    clear,
    history,
    loadOlder,
  };
}

// ─── Reducers ────────────────────────────────────────────────────────────

function upsertHit(prev, msg) {
  const key = `${msg.run_id}:${msg.request_seq}`;
  const idx = prev.findIndex((h) => h.key === key);
  if (idx >= 0) {
    const existing = prev[idx];
    const merged = {
      ...existing,
      // Phase 'end' fills the in-flight row
      status: msg.status ?? existing.status,
      latency_ms: msg.latency_ms ?? existing.latency_ms,
      response_bytes: msg.response_bytes ?? existing.response_bytes,
      data_type: msg.data_type ?? existing.data_type,
      error: msg.error ?? existing.error,
      phase: msg.phase,
      end_ts: msg.phase === 'end' ? msg.timestamp : existing.end_ts,
    };
    const next = prev.slice();
    next[idx] = merged;
    return next;
  }
  // New row — push newest-first
  const row = {
    key,
    run_id: msg.run_id,
    request_seq: msg.request_seq,
    collector_key: msg.collector_key,
    source_id: msg.source_id,
    source_name: msg.source_name,
    method: msg.method,
    url: msg.url,
    host: msg.host,
    path: msg.path,
    status: msg.status,
    latency_ms: msg.latency_ms,
    response_bytes: msg.response_bytes,
    data_type: msg.data_type,
    record_count: null,
    error: msg.error,
    phase: msg.phase,
    start_ts: msg.timestamp,
    end_ts: msg.phase === 'end' ? msg.timestamp : null,
  };
  // The HIT_CAP bound is applied (and counted) by the caller, setHits({cap}).
  return [row, ...prev];
}

function upsertRun(prev, run) {
  const idx = prev.findIndex((r) => r.run_id === run.run_id);
  if (idx >= 0) {
    const next = prev.slice();
    next[idx] = { ...next[idx], ...run };
    return next;
  }
  const next = [run, ...prev];
  return next.length > RUN_CAP ? next.slice(0, RUN_CAP) : next;
}
