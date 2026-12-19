import { useCallback, useEffect, useRef, useState } from 'react';
import useWebSocket from './useWebSocket.js';
import apiUrl from '../utils/apiUrl.js';
import { isDocumentHidden } from '../utils/visibility.js';

/**
 * Subscribe to the camera discovery stream on the server's /ws endpoint,
 * seeded with historical events from /api/data/cameras/discovery-feed so
 * the thread is never empty on cold load. When /ws is not available (the
 * default — the native server has none; see WS_ENABLED in utils/wsUrl.js)
 * it polls /api/data/cameras/run-status and re-reads the feed head instead.
 *
 * Each event carries:
 *   - ts          ISO timestamp (last_seen_at or fetched_at)
 *   - kind        'new' | 'updated' | 'historical'
 *   - channel     discovery channel name
 *   - camera      GeoJSON Feature
 *   - run_id      WS-only — null for backfill rows
 *   - isLive      true if surfaced via WS during this session (drives NEW
 *                 badge in the UI); false for backfill rows.
 *
 * Dedup rule: events are unique per camera.properties.camera_uid. A live
 * event with a uid that's already in the list *promotes* (removes the old
 * row, prepends the new one with isLive:true) instead of duplicating.
 */
// Both bounds are stated in-band (house rule 2): the hook returns
// `maxEvents` and `bufferTrimmed` (events were trimmed off the buffer) and
// `headLimit`/`headTruncated` (a post-run re-read that came back full, so
// more of that run's cameras exist than were read).
export const MAX_EVENTS = 2000;
export const SEED_LIMIT = 500;

function camUid(ev) {
  const p = ev?.camera?.properties || {};
  return p.camera_uid || p.camera_id || null;
}

export default function useCameraDiscoveryStream() {
  const [events, setEvents] = useState([]);
  const [activeRun, setActiveRun] = useState(null);
  const [lastRun, setLastRun] = useState(null);
  const [cursor, setCursor] = useState(null);
  const [loadingMore, setLoadingMore] = useState(false);
  // FollowPanel already learned this lesson: a backfill that could not be
  // fetched must not be presented as an empty corpus. Without it the thread
  // stated "No discoveries yet. The next run is scheduled hourly" — a claim
  // about the server's schedule built out of a failed request.
  const [seedError, setSeedError] = useState(null);
  const [loadMoreError, setLoadMoreError] = useState(null);
  // A failed run-status or feed-head poll; cleared by the next good one.
  const [pollError, setPollError] = useState(null);
  const [bufferTrimmed, setBufferTrimmed] = useState(false);
  const [headTruncated, setHeadTruncated] = useState(false);
  const seededRef = useRef(false);
  // Trims the buffer to MAX_EVENTS from the given end and records that it
  // did (a flag, not a count: state updaters may run twice in strict mode).
  const trim = useCallback((list, fromNewest = false) => {
    if (list.length <= MAX_EVENTS) return list;
    const over = list.length - MAX_EVENTS;
    setBufferTrimmed(true);
    return fromNewest ? list.slice(over) : list.slice(0, MAX_EVENTS);
  }, []);

  // Seed from the backfill endpoint on mount — runs once even under React
  // strict-mode double-invoke thanks to the ref guard. There is deliberately
  // no `cancelled` flag: strict-mode's first cleanup would otherwise discard
  // the only seed response (the remount is a no-op behind seededRef) and the
  // thread would stay permanently empty.
  useEffect(() => {
    if (seededRef.current) return;
    seededRef.current = true;
    (async () => {
      try {
        const res = await fetch(apiUrl(`/api/data/cameras/discovery-feed?limit=${SEED_LIMIT}`));
        if (!res.ok) { setSeedError(`HTTP ${res.status}`); return; }
        const data = await res.json();
        const seed = (data.events || []).map((ev) => ({ ...ev, isLive: false }));
        setEvents((prev) => {
          // If WS events landed before the seed finished, dedup them against
          // the seed by camera_uid and keep the live versions.
          const seen = new Set(prev.map(camUid).filter(Boolean));
          const merged = [...prev];
          for (const ev of seed) {
            const uid = camUid(ev);
            if (uid && seen.has(uid)) continue;
            merged.push(ev);
            if (uid) seen.add(uid);
          }
          merged.sort((a, b) => (b.ts || '').localeCompare(a.ts || ''));
          return trim(merged);
        });
        setCursor(data.cursor || null);
        setSeedError(null);
      } catch (e) {
        // Network error: the thread is WS-only from here, and says so.
        setSeedError(e?.message || 'request failed');
      }
    })();
  }, [trim]);

  // Tick `activeRun.elapsed_ms` once per second while a run is active.
  useEffect(() => {
    const tick = setInterval(() => {
      // A run whose start time the server did not give has no elapsed time.
      setActiveRun((r) => (r && r.started_ms != null ? { ...r, elapsed_ms: Date.now() - r.started_ms } : r));
    }, 1000);
    return () => clearInterval(tick);
  }, []);

  const onMessage = useCallback((msg) => {
    switch (msg.type) {
      case 'camera_run_start':
        setActiveRun({
          run_id: msg.run_id,
          started_ms: Date.now(),
          elapsed_ms: 0,
          run_counts: {},
          new_count: 0,
          updated_count: 0,
          channels_done: [],
        });
        break;

      case 'camera_discovered': {
        const incoming = {
          ts: new Date().toISOString(),
          kind: msg.kind,
          channel: msg.channel,
          camera: msg.camera,
          run_id: msg.run_id,
          isLive: true,
        };
        const uid = camUid(incoming);
        setEvents((prev) => {
          const filtered = uid ? prev.filter((e) => camUid(e) !== uid) : prev;
          return trim([incoming, ...filtered]);
        });
        setActiveRun((r) => {
          if (!r || r.run_id !== msg.run_id) return r;
          return {
            ...r,
            run_counts: msg.run_counts || r.run_counts,
            new_count: r.new_count + (msg.kind === 'new' ? 1 : 0),
            updated_count: r.updated_count + (msg.kind === 'updated' ? 1 : 0),
          };
        });
        break;
      }

      case 'camera_channel_done':
        setActiveRun((r) => {
          if (!r || r.run_id !== msg.run_id) return r;
          return {
            ...r,
            channels_done: [...r.channels_done, { name: msg.channel, ok: msg.ok, count: msg.count }],
          };
        });
        break;

      case 'camera_run_end':
        setLastRun(msg);
        setActiveRun(null);
        break;

      default:
        break;
    }
  }, [trim]);

  const { connected, available: wsAvailable } = useWebSocket('/ws', { onMessage });

  // ── No /ws: poll what the server does publish ─────────────────────────
  // The native server has no push channel; /api/data/cameras/run-status
  // exists for exactly this (httpd.c). It is read every 4 s while a run is
  // active and every 20 s otherwise, and whenever a run is seen to finish the
  // head of the discovery feed is re-read and merged by camera_uid, so what
  // the run ingested reaches the thread. run-status reports ONE ingested
  // count, not a new/updated split, so the run objects carry `ingested` and
  // leave new_count/updated_count null rather than inventing the split.
  useEffect(() => {
    if (wsAvailable) return undefined;
    let cancelled = false;
    let timer = null;
    let lastKey = null;

    const refreshHead = async () => {
      try {
        const res = await fetch(apiUrl(`/api/data/cameras/discovery-feed?limit=${SEED_LIMIT}`));
        if (cancelled) return;
        if (!res.ok) { setPollError(`discovery feed: HTTP ${res.status}`); return; }
        const data = await res.json();
        const head = data.events || [];
        // A full page means the run may have ingested more than was read;
        // "Load more" walks backwards from the oldest loaded event only.
        setHeadTruncated(head.length >= SEED_LIMIT);
        setEvents((prev) => {
          const byUid = new Map(prev.map((e) => [camUid(e), e]));
          const moved = new Set();
          const fresh = [];
          for (const ev of head) {
            const uid = camUid(ev);
            if (!uid) continue;
            const old = byUid.get(uid);
            if (old && (ev.ts || '') <= (old.ts || '')) continue;
            fresh.push({ ...ev, isLive: true });
            if (old) moved.add(uid);
          }
          if (!fresh.length) return prev;
          return trim([...fresh, ...prev.filter((e) => !moved.has(camUid(e)))]);
        });
      } catch (e) {
        if (!cancelled) setPollError(`discovery feed: ${e?.message || 'request failed'}`);
      }
    };

    const poll = async () => {
      let running = false;
      // Hidden tab: no request; the next tick (or the tab returning) asks.
      if (isDocumentHidden()) {
        if (!cancelled) timer = setTimeout(poll, 20000);
        return;
      }
      try {
        const res = await fetch(apiUrl('/api/data/cameras/run-status'));
        if (!res.ok && !cancelled) setPollError(`run status: HTTP ${res.status}`);
        if (res.ok && !cancelled) {
          const st = await res.json();
          setPollError(null);
          running = !!st.running;
          if (running) {
            // No start time from the server: none is shown (never "now").
            const parsed = Date.parse(st.started_at || '');
            const started = Number.isFinite(parsed) ? parsed : null;
            setActiveRun((r) => ({
              ...(r && r.run_id === st.run_id ? r : { run_counts: {}, channels_done: [] }),
              run_id: st.run_id || '',
              started_ms: started,
              elapsed_ms: started != null ? Date.now() - started : null,
              new_count: null,
              updated_count: null,
              ingested: st.cameras_ingested ?? null,
              channels_done_n: st.channels_done ?? 0,
              channels_total: st.channels_total ?? null,
            }));
          } else {
            setActiveRun(null);
            if (st.last_duration_ms != null) {
              setLastRun({
                new_count: null,
                updated_count: null,
                ingested: st.last_ingested ?? null,
                elapsed_ms: st.last_duration_ms,
              });
            }
          }
          // A finished run (or one that started and ended between two idle
          // polls) changes this key; the first poll only records it.
          const key = `${st.run_id || ''}|${st.last_duration_ms ?? ''}|${st.last_ingested ?? ''}`;
          if (lastKey !== null && key !== lastKey && !running) refreshHead();
          lastKey = key;
        }
      } catch (e) {
        // Unreachable server: keep the last state, say so, try again.
        if (!cancelled) setPollError(`run status: ${e?.message || 'request failed'}`);
      }
      if (!cancelled) timer = setTimeout(poll, running ? 4000 : 20000);
    };
    const onVis = () => {
      if (cancelled || isDocumentHidden()) return;
      if (timer) clearTimeout(timer);
      poll();
    };
    poll();
    if (typeof document !== 'undefined') document.addEventListener('visibilitychange', onVis);
    return () => {
      cancelled = true;
      if (timer) clearTimeout(timer);
      if (typeof document !== 'undefined') document.removeEventListener('visibilitychange', onVis);
    };
  }, [wsAvailable, trim]);

  const loadMore = useCallback(async () => {
    if (!cursor || loadingMore) return;
    setLoadingMore(true);
    setLoadMoreError(null);
    try {
      const res = await fetch(apiUrl(`/api/data/cameras/discovery-feed?limit=${SEED_LIMIT}&cursor=${encodeURIComponent(cursor)}`));
      if (!res.ok) { setLoadMoreError(`HTTP ${res.status}`); return; }
      const data = await res.json();
      const older = (data.events || []).map((ev) => ({ ...ev, isLive: false }));
      setEvents((prev) => {
        const seen = new Set(prev.map(camUid).filter(Boolean));
        const merged = [...prev];
        for (const ev of older) {
          const uid = camUid(ev);
          if (uid && seen.has(uid)) continue;
          merged.push(ev);
          if (uid) seen.add(uid);
        }
        merged.sort((a, b) => (b.ts || '').localeCompare(a.ts || ''));
        // "Load more" walks *backwards* in time, so when the buffer overflows
        // trim from the newest end — trimming the tail would throw away the
        // page we just fetched while the cursor still advanced past it,
        // permanently skipping those events.
        return trim(merged, true);
      });
      setCursor(data.cursor || null);
    } catch (e) {
      // Without this the rejection escaped the onClick handler entirely and
      // the button just did nothing, twice, forever.
      setLoadMoreError(e?.message || 'request failed');
    } finally {
      setLoadingMore(false);
    }
  }, [cursor, loadingMore, trim]);

  const clearEvents = () => { setEvents([]); setBufferTrimmed(false); };
  return {
    events, activeRun, lastRun, connected, wsAvailable, clearEvents, loadMore,
    hasMore: !!cursor, loadingMore, seedError, loadMoreError, pollError,
    maxEvents: MAX_EVENTS, bufferTrimmed, headLimit: SEED_LIMIT, headTruncated,
  };
}
