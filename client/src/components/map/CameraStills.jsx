import React, { useCallback, useEffect, useState } from 'react';
import {
  fetchStills, fetchStillObjectUrl,
} from '../../utils/cameraStills.js';
import { SimilarCameras } from '../panels/CameraVisualSearch.jsx';

/**
 * Stills timeline for one camera record (native/core/camera_stills.c).
 *
 * Collapsed by default so opening a camera popup costs no request; expanding
 * lists the frames newest first (every view of the record, each labelled) and
 * the capture state. Clicking a frame fetches its raw bytes — an
 * operator-gated route — and a refusal is shown as the reason, not as a
 * broken image. `scene_changed` is tri-state: null means nobody could tell
 * (no decoder on the server), which is NOT "no change".
 */
function sceneBadge(v) {
  if (v === true) return { t: 'changed', c: 'text-amber-300' };
  if (v === false) return { t: 'same', c: 'text-osint-muted' };
  return { t: 'unknown', c: 'text-osint-muted' };
}

function StillFrame({ still, onClose }) {
  // The answer carries the still it belongs to; another still reads as loading (no reset effect).
  const [answer, setAnswer] = useState({ id: null, status: 'loading', src: null, why: null });
  const img = answer.id === still.id ? answer : { status: 'loading', src: null, why: null };
  const [similar, setSimilar] = useState(false);   // image→image, on demand
  useEffect(() => {
    let cancelled = false;
    let objectUrl = null;
    fetchStillObjectUrl(still.id)
      .then((u) => {
        if (cancelled) { URL.revokeObjectURL(u); return; }
        objectUrl = u;
        setAnswer({ id: still.id, status: 'ok', src: u, why: null });
      })
      .catch((e) => {
        if (!cancelled) setAnswer({ id: still.id, status: 'failed', src: null, why: e?.message || 'failed' });
      });
    return () => {
      cancelled = true;
      if (objectUrl) URL.revokeObjectURL(objectUrl);
    };
  }, [still.id]);
  return (
    <div className="space-y-1">
      <div className="relative w-full aspect-video rounded border border-osint-border overflow-hidden bg-osint-panel">
        {img.status === 'ok' && (
          <img src={img.src} alt={`still ${still.captured_at}`} className="w-full h-full object-contain" />
        )}
        {img.status === 'loading' && (
          <div className="absolute inset-0 flex items-center justify-center text-[11px] text-osint-muted">
            Loading frame…
          </div>
        )}
        {img.status === 'failed' && (
          <div role="alert" className="absolute inset-0 flex items-center justify-center text-[11px] text-osint-muted px-3 text-center">
            {img.why}
          </div>
        )}
      </div>
      <div className="flex justify-between text-[10px] text-osint-muted font-mono">
        <span>{still.captured_at} UTC{still.view ? ` · ${still.view}` : ''}</span>
        <span className="flex gap-2">
          <button type="button" onClick={() => setSimilar((v) => !v)} className="text-neon-cyan hover:underline">
            find similar cameras
          </button>
          <button type="button" onClick={onClose} className="text-neon-cyan hover:underline">close</button>
        </span>
      </div>
      {still.ocr_text && (
        <p className="text-[11px] text-osint-muted whitespace-pre-wrap">OCR: {still.ocr_text}</p>
      )}
      {similar && (
        <SimilarCameras stillId={still.id} label={`the ${still.captured_at} frame`} onClose={() => setSimilar(false)} />
      )}
    </div>
  );
}

export default function CameraStills({ cameraId }) {
  const [open, setOpen] = useState(false);
  const [state, setState] = useState({ status: 'idle', rows: [], meta: null, cursor: null, why: null });
  const [sel, setSel] = useState(null);

  const load = useCallback(async (cursor) => {
    setState((s) => ({ ...s, status: 'loading', why: null }));
    try {
      const r = await fetchStills(cameraId, { cursor });
      setState((s) => ({
        status: 'ok',
        rows: cursor ? [...s.rows, ...(r?.data || [])] : (r?.data || []),
        meta: r?.meta || s.meta,
        // The stills route spells it `page.cursor`; everything else uses
        // `page.next_cursor`. Accept both until the server has one name.
        cursor: r?.page?.next_cursor || r?.page?.cursor || null,
        why: null,
      }));
    } catch (e) {
      setState((s) => ({ ...s, status: 'failed', why: e?.message || 'failed' }));
    }
  }, [cameraId]);

  useEffect(() => {
    setState({ status: 'idle', rows: [], meta: null, cursor: null, why: null });
    setSel(null);
  }, [cameraId]);

  useEffect(() => {
    if (open && state.status === 'idle') load(null);
  }, [open, state.status, load]);

  const m = state.meta;
  const targets = Array.isArray(m?.targets) ? m.targets : [];
  const failing = targets.filter((t) => t.last_error);
  return (
    <div className="rounded border border-osint-border">
      <button
        type="button"
        onClick={() => setOpen((v) => !v)}
        aria-expanded={open}
        className="w-full flex items-center justify-between px-2 py-1 text-xs text-osint-text hover:bg-osint-panel"
      >
        <span>Stills timeline</span>
        <span className="text-osint-muted">{open ? '▾' : '▸'}</span>
      </button>
      {open && (
        <div className="px-2 pb-2 space-y-2">
          {state.status === 'failed' && (
            <p role="alert" className="text-[11px] text-red-300">Could not load stills: {state.why}</p>
          )}
          {m && (
            <div className="text-[11px] text-osint-muted space-y-0.5">
              <p>
                {m.total} frame{m.total === 1 ? '' : 's'}
                {m.changed ? ` · ${m.changed} scene change${m.changed === 1 ? '' : 's'}` : ''}
                {m.unknown ? ` · ${m.unknown} undetermined` : ''}
                {m.oldest ? ` · ${m.oldest} → ${m.newest} UTC` : ''}
              </p>
              <p>
                Capture {m.capture_stills ? 'ON' : 'OFF'}
                {targets.length > 1 ? ` · ${targets.length} views` : ''}
                {m.targets_total > targets.length ? ` (of ${m.targets_total}; ${m.targets_total - targets.length} beyond the per-record limit are not captured)` : ''}
                {m.capture_stills === false ? ' — an operator enables it per camera' : ''}
              </p>
              {failing.length > 0 && (
                <p className="text-amber-300/80">
                  {failing.length} view{failing.length === 1 ? '' : 's'} failing: {failing.slice(0, 3).map((t) => `${t.view || 'main'} (${t.last_error})`).join(', ')}
                  {failing.length > 3 ? ` and ${failing.length - 3} more` : ''}
                </p>
              )}
            </div>
          )}
          {sel && <StillFrame still={sel} onClose={() => setSel(null)} />}
          {state.status === 'ok' && state.rows.length === 0 && (
            <p className="text-[11px] text-osint-muted">No stills captured for this camera.</p>
          )}
          {state.rows.length > 0 && (
            <ul className="max-h-48 overflow-y-auto divide-y divide-osint-border">
              {state.rows.map((s) => {
                const b = sceneBadge(s.scene_changed);
                return (
                  <li key={s.id}>
                    <button
                      type="button"
                      onClick={() => setSel(s)}
                      className={`w-full text-left px-1 py-0.5 text-[11px] font-mono hover:bg-osint-panel ${sel?.id === s.id ? 'bg-osint-panel' : ''}`}
                    >
                      <span className="text-osint-text">{s.captured_at}</span>
                      {s.view && <span className="text-osint-muted"> · {s.view}</span>}
                      <span className={`${b.c}`}> · {b.t}</span>
                      {s.blob_present === false && <span className="text-osint-muted"> · no bytes</span>}
                    </button>
                  </li>
                );
              })}
            </ul>
          )}
          {state.cursor && (
            <button
              type="button"
              disabled={state.status === 'loading'}
              onClick={() => load(state.cursor)}
              className="text-[11px] text-neon-cyan hover:underline disabled:opacity-50"
            >
              {state.status === 'loading' ? 'Loading…' : `Load older (showing ${state.rows.length} of ${m?.total ?? '?'})`}
            </button>
          )}
          {state.status === 'loading' && !state.cursor && (
            <p className="text-[11px] text-osint-muted">Loading…</p>
          )}
        </div>
      )}
    </div>
  );
}
